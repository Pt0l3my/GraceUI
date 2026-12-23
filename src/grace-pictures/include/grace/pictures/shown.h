// SPDX-License-Identifier: MIT
// shown.h: the kept picture each mod shows in its own panels, pure (proposal 0022, D434; ABI 1.23). A mod asks for one of
// its pictures by its key; GraceUI's thread reads its pixels and hands them to the present thread, which copies them
// into the mod's texture slot; the mod is told once they are drawn. This file holds what decides: who has which of the
// few slots, which ask is a slot's newest, and what the mod is told. The host does the reading and the copying, and
// calls everything here under one lock of its own.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

#include "grace/pictures/pictures.h"

namespace grace::pictures {

inline constexpr std::uint32_t kShownSlots = 4;   // mods that show a picture at once, in the session (EST)
inline constexpr std::uint32_t kShownSideMin = 16;  // a picture's longer side as asked, at least; at most kPictureSide

// What a mod is told of its ask: the picture is drawn from now; it is not there (no such key, not kept for a panel, or
// its file not whole); the player has turned the mod's pictures off; or it was drawn, and has gone (forgotten, or
// turned off).
enum class ShownEnd : std::uint8_t { none, ready, not_there, off, gone };

struct ShownEvent {
  ShownEnd how = ShownEnd::none;
  std::uint32_t width = 0;  // with ready: the texture's size, in pixels
  std::uint32_t height = 0;
};

// A picture for GraceUI's thread to read and hand over: `serial` says which ask it answers.
struct ShownJob {
  std::uint32_t slot = 0;
  std::uint32_t serial = 0;
  std::string id;
  std::string key;
  std::uint32_t side = kPictureSide;
};

class Shown {
 public:
  // The mod's slot, its own from its first ask until it goes: kShownSlots for none.
  [[nodiscard]] std::uint32_t slot_of(std::uint64_t mod) const noexcept;
  // The mod (its handle, its id) asks for the picture `key`, `side` pixels on its longer side at most; the one before
  // goes at once, and what the mod had not been told of it is never told. Answers its slot, or kShownSlots when every
  // slot is another mod's.
  std::uint32_t ask(std::uint64_t mod, std::string_view id, std::string_view key, std::uint32_t side);
  // The mod's picture let go, untold; its slot stays its own.
  void let_go(std::uint64_t mod) noexcept;
  // The mod has gone: its slot is free, and nothing is told.
  void drop_mod(std::uint64_t mod) noexcept;
  // The mod's pictures under `prefix` were forgotten: one of them shown is gone, one on its way is not there. Answers
  // whether the mod has something to be told.
  bool forgotten(std::uint64_t mod, std::string_view prefix) noexcept;
  // The player turned the pictures of the mod `id` off: as forgotten, for whatever it shows, with `off` for one on its
  // way. Answers the mod to be told, 0 for none.
  std::uint64_t turned_off(std::string_view id) noexcept;

  // ---- GraceUI's thread.
  // The next picture to read, once each ask; false for none.
  bool next(ShownJob& out);
  // The ask's pixels are read, `width` by `height`, and are being handed over; false when a newer ask came meanwhile.
  bool coming(std::uint32_t slot, std::uint32_t serial, std::uint32_t width, std::uint32_t height) noexcept;
  // It could not be read. Answers the mod to be told, 0 for none.
  std::uint64_t failed(std::uint32_t slot, std::uint32_t serial, ShownEnd how) noexcept;
  // Whether the ask's pixels are still wanted, and not drawn yet.
  [[nodiscard]] bool on_its_way(std::uint32_t slot, std::uint32_t serial) const noexcept;
  // What the present thread draws in the slot now is `serial` (0, nothing): a picture on its way is ready once it is
  // that. Answers the mod to be told, 0 for none.
  std::uint64_t drawn(std::uint32_t slot, std::uint32_t serial) noexcept;
  // The graphics device went, and every texture with it: each picture drawn or on its way is read and handed over
  // again, without a word to its mod.
  void device_lost() noexcept;
  // The serial the present thread may draw in the slot: 0 for none.
  [[nodiscard]] std::uint32_t wanted(std::uint32_t slot) const noexcept;

  // What the mod is to be told next, once: false for nothing.
  bool take(std::uint64_t mod, ShownEvent& out) noexcept;

 private:
  enum class Phase : std::uint8_t { idle, asked, reading, coming, shown };
  struct Entry {
    std::uint64_t mod = 0;  // whose the slot is; 0, nobody's
    std::string id;
    std::string key;
    std::uint32_t side = kPictureSide;
    std::uint32_t serial = 0;  // the newest ask's; 0, nothing asked
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    Phase phase = Phase::idle;
    bool told_ready = false;  // the mod was told, or is to be told, that it is drawn
    ShownEvent event;         // what it has not yet been told
  };
  Entry* of(std::uint64_t mod) noexcept;
  void end(Entry& e, ShownEnd before, ShownEnd after) noexcept;
  std::array<Entry, kShownSlots> slots_{};
  std::uint32_t last_ = 0;  // the last serial given
};

}  // namespace grace::pictures
