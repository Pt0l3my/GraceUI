// SPDX-License-Identifier: MIT
// trail.h: when a panel that stands in the world is seen (D522). The picture on the display shows the game as it stood a
// little before, and one that an upscaler makes shows a moment between two of the game's. A panel put where its mod's
// newest place has it would stand still in some pictures and jump in others, wherever the game's step and the display's
// fall out of time. So the last few places are kept, and the panel is drawn as it was a moment ago, between the two places
// on either side of that moment: as short a moment as lets the next place come in time. Pure, the present thread's own:
// it waits for nothing and allocates nothing (invariant 10).
//
// A mod may read the game on a beat of its own (D526), some thirty times a second, while the game's camera moves once in
// each of the game's frames: what it reads is then up to a frame old, now more, now less, and a steady turn would come
// out in steps of two frames and of three. Where the mod says which of the game's frames it read, and passes some by, the
// places are set as far apart as those frames are. One that reads each frame says it in time, and is taken at its word.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "grace/draw/places.h"
#include "grace/draw/world.h"

namespace grace::draw {

inline constexpr std::int64_t kTrailGapUs = 100'000;  // two places further apart are a hitch, no measure of a frame
inline constexpr float kTrailCutTurn = 0.643f;        // a camera that turns by more than 50 degrees (this is their cosine)
inline constexpr float kTrailSkips = 1.2f;            // so many of the game's frames to a reading: a beat of the mod's own
inline constexpr float kTrailCutMove = 3.5f;          // or anything that moves this far from one place to the next: a cut

// `a` to `b`, `t` of the way: the camera's three vectors stay of length 1 and at right angles.
WorldPlace between(const WorldPlace& a, const WorldPlace& b, float t) noexcept;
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
  std::array<PlacedPanel, 4> kept_{};  // each at the moment it is taken to have stood there
  std::size_t count_ = 0;
  std::size_t newest_ = 0;
  std::int64_t heard_us_ = 0;
  std::int64_t said_us_ = 0;  // when the newest kept was said, however its moment was set
  float gap_us_ = 0;
  float frame_us_ = 0;  // one of the game's frames, as the mod counts them; 0 until it is known
  float frames_ = 0;    // and how many of them go by from one reading to the next
  float need_us_ = 0;   // the longest wait of late from a place's moment to the next place's coming
  float delay_us_ = 0;
  std::int64_t shown_us_ = 0;  // the last picture
};

}  // namespace grace::draw
