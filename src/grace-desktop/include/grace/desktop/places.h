// SPDX-License-Identifier: MIT
// places.h: where the player left GraceUI's windowed area and each mod's window (G46, proposal 0019 §6), as
// user\windows.toml keeps them: ids, keys and numbers only (PV3). A place is the window's content's top-left as
// fractions of GraceUI's area's content, and its size in pixels at scale 1, so that it comes back alike at another
// display size or Menu size, clamped into the area. Pure; the host reads and writes the file.
#ifndef GRACE_DESKTOP_PLACES_H
#define GRACE_DESKTOP_PLACES_H

#include <array>
#include <cstddef>
#include <string>
#include <string_view>

#include "grace/desktop/desktop.h"

namespace grace::desktop {

struct Place {
  float x = 0;  // fractions of the area's content, 0 to 1
  float y = 0;
  float w = 0;  // pixels at scale 1, 1 to 16384
  float h = 0;
};

inline constexpr std::size_t kMaxPlaces = 256;
inline constexpr std::size_t kModIdBytes = 64;
inline constexpr std::size_t kMaxPlacesFile = 64 * 1024;

// A mod's id as GraceUI takes it at connect: 1 to 64 bytes of a-z 0-9 -.
bool valid_mod_id(std::string_view id) noexcept;

class Places {
 public:
  // Reads a file GraceUI wrote: a line it cannot read is skipped, the rest kept; more than kMaxPlaces windows, or a
  // file over kMaxPlacesFile, keeps none. False when nothing was kept for that reason.
  bool parse(std::string_view text) noexcept;
  std::string write() const;
  void clear() noexcept;

  bool find(std::string_view mod, std::string_view key, Place& out) const noexcept;
  bool set(std::string_view mod, std::string_view key, const Place& place) noexcept;  // false when full or not valid
  bool area(Place& out) const noexcept;
  void set_area(const Place& place) noexcept;
  std::size_t size() const noexcept { return count_; }

 private:
  struct Entry {
    std::array<char, kModIdBytes> mod{};
    std::size_t mod_length = 0;
    std::array<char, kKeyBytes> key{};
    std::size_t key_length = 0;
    Place place;
  };
  std::array<Entry, kMaxPlaces> entries_{};
  std::size_t count_ = 0;
  Place area_;
  bool has_area_ = false;
};

bool valid_place(const Place& place) noexcept;

// A window's place from where it is: its content relative to the area's content, at a scale.
Place place_of(const Rect& content_of_area, const Rect& client, float scale) noexcept;
// And back: where Desktop::open puts it.
Desktop::Placed placed_from(const Place& place, const Rect& content_of_area, float scale) noexcept;
// The windowed area's place, as fractions of the display and its size at scale 1; and back.
Place area_place_of(const Rect& area, float display_w, float display_h, float scale) noexcept;
Rect area_from(const Place& place, float display_w, float display_h, float scale) noexcept;

}  // namespace grace::desktop

#endif  // GRACE_DESKTOP_PLACES_H
