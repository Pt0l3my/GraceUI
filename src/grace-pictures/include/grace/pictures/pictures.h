// SPDX-License-Identifier: MIT
// pictures.h: a mod's pictures, pure (proposal 0021 §3, G47; D369). A mod asks GraceUI to capture the game's frame, or
// a crop of it, under a key of its own; GraceUI takes it at a later frame, before its own overlay draws, and keeps it
// in its own store, Game\GraceUI\user\pictures\<mod id>\<key>.jpg with <key>.thumb beside it. This file holds what
// decides without the GPU or the disk: the key's and the crop's checks, the crop in pixels and the picture's size, the
// queue of captures asked (one in flight in the session, a mod's next two waiting), and each mod's store's room (256
// MiB) and its forget by prefix. No Win32, no Direct3D: the host (grace-host's capture.cpp) does the rest.
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace grace::pictures {

inline constexpr std::uint32_t kPictureSide = 512;           // the picture's longer side, at most (§3.2)
inline constexpr std::uint32_t kThumbSide = 96;              // a thumbnail's side, square (§3.2, §3.5)
inline constexpr std::uint64_t kStoreLimit = 256ull << 20;   // a mod's pictures, in bytes (EST, §3.3)
inline constexpr std::size_t kKeyMax = 64;                   // a key's length, in bytes
inline constexpr std::uint32_t kWaitingMax = 2;              // a mod's captures waiting behind its one in flight
inline constexpr float kCropMin = 1.0f / 16.0f;              // a crop's side, at least, of the frame's
// A capture for its bytes (ABI 1.18, D373): handed to the mod that asked it, never kept. Its longer side, at most.
inline constexpr std::uint32_t kBytesSideMax = 2048;
inline constexpr std::uint32_t kBytesSideMin = 64;
inline constexpr std::int64_t kBytesHoldMs = 10000;          // its bytes, held for the mod to take after their end

// A picture's key: 1 to 64 of a-z, 0-9, '.', '_' and '-', and not a name Windows keeps for a device before its first
// '.' (con, prn, aux, nul, com0-9, lpt0-9), for it names files of the store.
bool valid_key(std::string_view key) noexcept;
// forget_pictures' prefix: empty (all the mod's pictures), or 1 to 64 of a key's characters.
bool valid_prefix(std::string_view prefix) noexcept;

// A crop of the frame, in fractions of its size: its top left and its size.
struct Crop {
  float x = 0.0f;
  float y = 0.0f;
  float w = 1.0f;
  float h = 1.0f;
};

// Whether a crop is whole: every number finite, x and y from 0, w and h at least 1/16, and x + w and y + h at most 1
// (a thousandth's leeway for a mod's own arithmetic, held to the frame by crop_rect).
bool valid_crop(const Crop& crop) noexcept;

struct Rect {
  std::uint32_t x = 0;
  std::uint32_t y = 0;
  std::uint32_t w = 0;
  std::uint32_t h = 0;
};

struct Size {
  std::uint32_t w = 0;
  std::uint32_t h = 0;
};

// A valid crop in a frame of `width` by `height` pixels: its edges rounded to the nearest pixel and held to the frame,
// at least one pixel each way. A frame with no pixels gives none.
Rect crop_rect(const Crop& crop, std::uint32_t width, std::uint32_t height) noexcept;

// The picture's size for a crop of `w` by `h` pixels: as it is when its longer side is `longest` or less (512 for a
// kept picture), else scaled so that it is `longest`, the other side rounded and at least 1.
Size picture_size(std::uint32_t w, std::uint32_t h, std::uint32_t longest = kPictureSide) noexcept;

// ---- The queue (§3.1): capture answers at once, and the host takes one capture at a time, at a later frame.

enum class Ask : std::uint8_t { ok, busy, refused };

struct Job {
  std::uint64_t ticket = 0;
  std::uint64_t mod = 0;  // the mod's handle
  Crop crop;
  bool cropped = false;
  std::string key;               // a kept picture's; empty for bytes
  bool panel = false;            // kept for the mod's own panels too (ABI 1.23, D434)
  bool bytes = false;            // for its bytes, handed to the mod and never kept (ABI 1.18, D373)
  std::uint32_t side = kPictureSide;  // its longer side, at most
};

// A bytes capture's longer side as asked: 0 for none given (1,280, as a vision model's default), else 64 to 2,048;
// false for any other.
bool bytes_side(std::uint32_t asked, std::uint32_t& side) noexcept;

class Queue {
 public:
  // A mod's ask: ok with a ticket (from 1, never reused in the session); busy when the mod's captures in flight,
  // waiting and ended but not yet told (`unread`, the host's) are three; refused for a key or a crop that is not valid
  // (null: the whole frame). `panel`: kept for the mod's own panels too.
  Ask ask(std::uint64_t mod, std::string_view key, const Crop* crop, std::uint64_t& ticket, std::uint32_t unread = 0,
          bool panel = false);
  // A capture for its bytes (ABI 1.18, D373): no key, its longer side `side` (bytes_side's); busy and refused as
  // ask's, `unread` counting the mod's bytes held and not yet taken too.
  Ask ask_bytes(std::uint64_t mod, std::uint32_t side, const Crop* crop, std::uint64_t& ticket, std::uint32_t unread = 0);
  // A mod's captures waiting or in flight.
  [[nodiscard]] std::uint32_t count_of(std::uint64_t mod) const noexcept;
  // The waiting captures whose keys start with `prefix`, dropped, their tickets answered (forget_pictures); a bytes
  // capture keeps nothing to forget and stays.
  std::vector<std::uint64_t> drop_prefix(std::uint64_t mod, std::string_view prefix);
  // The next capture to take, once none is in flight: the oldest waiting, of any mod; false if none waits or one is in
  // flight.
  bool start(Job& out);
  // The capture in flight has ended, its ticket's: false for any other ticket.
  bool finish(std::uint64_t ticket) noexcept;
  // A mod gone: its waiting captures are dropped, and answered nowhere; one in flight runs to its end.
  void drop_mod(std::uint64_t mod);
  [[nodiscard]] bool in_flight() const noexcept { return flight_.ticket != 0; }
  [[nodiscard]] const Job& flight() const noexcept { return flight_; }
  [[nodiscard]] std::size_t waiting() const noexcept { return waiting_.size(); }

 private:
  std::deque<Job> waiting_;
  Job flight_;
  std::uint64_t next_ticket_ = 1;
};

// ---- Bytes held for their mods (ABI 1.18, D373): a bytes capture's JPEG, from its end until the mod takes it, 10 s at
// most, or until the mod goes. Never written anywhere; let go once taken.
enum class Take : std::uint8_t { ok, too_small, none };

class Held {
 public:
  // A capture's bytes, held from `now_ms` (its end's).
  void put(std::uint64_t mod, std::uint64_t ticket, std::vector<std::uint8_t> bytes, std::int64_t now_ms);
  // The mod's capture's bytes into `out` (`capacity` bytes): ok, `length` their size, and let go; too_small, `length`
  // their size, and kept; none, `length` 0, for a ticket not the mod's or not held (taken, let go, or never bytes).
  Take take(std::uint64_t mod, std::uint64_t ticket, std::uint8_t* out, std::size_t capacity, std::size_t& length);
  // Those held past kBytesHoldMs, let go; answers how many.
  std::size_t expire(std::int64_t now_ms);
  // A mod gone: all its bytes let go.
  void drop_mod(std::uint64_t mod);
  // The mod's bytes held now.
  [[nodiscard]] std::uint32_t count_of(std::uint64_t mod) const noexcept;
  // Whether the mod's capture `ticket` has its bytes held: its end, if not yet told, counts once with them.
  [[nodiscard]] bool holds(std::uint64_t mod, std::uint64_t ticket) const noexcept;
  [[nodiscard]] std::size_t count() const noexcept { return held_.size(); }

 private:
  struct Entry {
    std::uint64_t mod = 0;
    std::uint64_t ticket = 0;
    std::int64_t since_ms = 0;
    std::vector<std::uint8_t> bytes;
  };
  std::vector<Entry> held_;
};

// ---- A mod's store's room (§3.3): its pictures' keys and their bytes (the JPEG and the thumbnail together).

class Store {
 public:
  // A picture written under `key`: it replaces any of the key's.
  void put(std::string_view key, std::uint64_t bytes);
  // The keys starting with `prefix` (all of them for an empty one), let go of and answered in their order, so that the
  // host deletes their files.
  std::vector<std::string> forget(std::string_view prefix);
  // One key alone let go of, whatever keys it is a prefix of: its files could not be written whole. False if not held.
  bool drop(std::string_view key) noexcept;
  [[nodiscard]] bool has(std::string_view key) const;
  // The key's picture's stamp: a number its every put gives it anew, never one an earlier picture of the store had; 0
  // for none. The menu's batch of a graph's pictures is composed again only when one of its stamps moved (G47, D371).
  [[nodiscard]] std::uint64_t stamp(std::string_view key) const;
  [[nodiscard]] std::uint64_t bytes() const noexcept { return bytes_; }
  [[nodiscard]] std::size_t count() const noexcept { return sizes_.size(); }
  // Past its 256 MiB: capture answers refused until the mod forgets some.
  [[nodiscard]] bool full() const noexcept { return bytes_ >= kStoreLimit; }

 private:
  struct Kept {
    std::uint64_t bytes = 0;
    std::uint64_t stamp = 0;
  };
  std::map<std::string, Kept, std::less<>> sizes_;
  std::uint64_t bytes_ = 0;
  std::uint64_t stamped_ = 0;
};

}  // namespace grace::pictures
