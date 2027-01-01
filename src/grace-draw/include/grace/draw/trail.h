// SPDX-License-Identifier: MIT
// trail.h: when a panel that stands in the world is seen (D522). The picture on the display shows the game as it stood a
// little before, and one that an upscaler makes shows a moment between two of the game's. A panel put where its mod's
// newest place has it would stand still in some pictures and jump in others, wherever the game's step and the display's
// fall out of time. So the last few places are kept, and the panel is drawn as it was a moment ago, between the two places
// on either side of that moment: as short a moment as lets the next place come in time. Pure, the present thread's own:
// it waits for nothing and allocates nothing (invariant 10).
//
// A mod that reads the game on a beat of its own (D526) says a camera that is up to one of the game's frames old, now
// more, now less, and nothing here can tell how old: the more often it looks, and the sooner it says a change, the
// evener and the less late its panel glides (docs/modders/world.md).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "grace/draw/places.h"
#include "grace/draw/world.h"

namespace grace::draw {

inline constexpr std::int64_t kTrailGapUs = 100'000;  // two places further apart are a hitch, no measure of a frame
inline constexpr float kTrailFirstUs = 25'000;        // the first of a panel's beats counts for no more than this
inline constexpr float kTrailCutTurn = 0.643f;        // a camera that turns by more than 50 degrees (this is their cosine)
inline constexpr float kTrailCutMove = 3.5f;          // or anything that moves this far from one place to the next: a cut

// `a` to `b`, `t` of the way: the camera's three vectors stay of length 1 and at right angles.
WorldPlace between(const WorldPlace& a, const WorldPlace& b, float t) noexcept;
// Whether nothing moved from `a` to `b`, to the last bit.
bool same_place(const WorldPlace& a, const WorldPlace& b) noexcept;
// Whether the camera, the person or whom the panel faces jumps from `a` to `b`, so that nothing lies between them.
bool is_cut(const WorldPlace& a, const WorldPlace& b) noexcept;

class Trail {
 public:
  // The newest place as read for this picture; the same one again changes nothing.
  void take(const PlacedPanel& newest) noexcept;
  // The place for the picture at `now_us`, on the same clock as the places' own. False if there is none.
  bool at(std::int64_t now_us, WorldPlace& out) noexcept;

  // The panel it follows, 0 for none, and when its mod last said where that stands: also when it said so again for a
  // frame it had told of, as in a pause.
  std::uint64_t panel() const noexcept { return count_ != 0 ? kept_[newest_].panel : 0; }
  std::int64_t heard_us() const noexcept { return heard_us_; }
  // How far apart the places come, in microseconds, 0 until there are two.
  float gap_us() const noexcept { return gap_us_; }
  // How long ago the panel is drawn as it stood, as of the last at().
  float delay_us() const noexcept { return delay_us_; }

 private:
  void keep(const PlacedPanel& place) noexcept;

  std::array<PlacedPanel, 4> kept_{};
  std::size_t count_ = 0;
  std::size_t newest_ = 0;
  std::int64_t heard_us_ = 0;
  float gap_us_ = 0;
  float need_us_ = 0;  // the longest wait of late from one place to the next
  float delay_us_ = 0;
  std::int64_t shown_us_ = 0;  // the last picture
};

}  // namespace grace::draw
