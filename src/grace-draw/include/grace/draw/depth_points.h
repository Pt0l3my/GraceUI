// SPDX-License-Identifier: MIT
// Where the depth test reads the game's depth picture, and what the few numbers it reads say (D560, G60 (a)). Some of
// the points lie on somebody whose distance GraceUI knows already, from the place a mod gives a screen in the world: the
// rods of the player's figure, and the person the screen stands beside. If the picture's numbers there fit those
// distances, by one rule for all of them, then it is the scene's own, of this frame and seen through this camera, and a
// later menu can be hidden by it. The rest are a coarse grid, which tells whether there is a scene in it at all.
//
// The game's picture holds 0 to 1 for a point's depth z, the metres along the camera's view: near / z where the nearest
// is 1 ("reversed"), or 1 - near / z where it is 0. The far end hardly counts within a few dozen metres. Pure.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "grace/draw/world.h"

namespace grace::draw {

inline constexpr std::size_t kDepthAcross = 16;  // the grid
inline constexpr std::size_t kDepthDown = 9;
inline constexpr std::size_t kDepthAlong = 3;    // on each rod
inline constexpr std::size_t kDepthUp = 5;       // on the person, one above another
inline constexpr std::size_t kDepthPoints = 256;
static_assert(kDepthAcross * kDepthDown + kDepthAlong * kFrontMost + kDepthUp <= kDepthPoints);

struct DepthPoint {
  enum class On : std::uint32_t { grid, figure, person };
  float x = 0;     // on the picture, 0 to 1 across...
  float y = 0;     // ... and down
  float away = 0;  // the depth it should have, in metres; 0 for the grid's
  On on = On::grid;
};

struct DepthPoints {
  std::array<DepthPoint, kDepthPoints> at{};
  std::uint32_t count = 0;
};

// The points for a screen as it stands in this frame, on a display of this size. A point of a rod or of the person is
// left out where it lies off the display, near its edge, or behind something nearer that is known.
DepthPoints depth_points(const WorldScreen& screen, float display_width, float display_height) noexcept;

inline constexpr float kDepthAgree = 0.35f;  // metres: a rod is not the body, nor the person their middle
struct DepthFit {
  bool any = false;       // enough is known to say anything: what follows is then worked out
  bool reversed = false;  // the nearest is 1
  float near_m = 0;       // the camera's near distance that fits the most of them...
  float near_figure = 0;  // ... and by the figure's points alone, and the person's; 0 with fewer than three
  float near_person = 0;
  float off_m = 0;        // how far the known points lie from where they should, at the middle of them
  std::uint32_t known = 0;
  std::uint32_t agree = 0;         // within kDepthAgree
  std::uint32_t person = 0;
  std::uint32_t person_agree = 0;
  // The grid: a picture with a scene in it has many different depths.
  float least = 0;
  float most = 0;
  float nearest_m = 0;    // by the fit
  float middle_m = 0;
  std::uint32_t different = 0;
  std::uint32_t unusable = 0;      // no number, or none of 0 to 1
};

// What was read at `points`, one number for each.
DepthFit depth_fit(const DepthPoints& points, std::span<const float> read) noexcept;

// It is the scene's own picture of this frame: known points in plenty, nine in ten of them where they should be.
bool depth_fits(const DepthFit& fit) noexcept;

// In words, for the log, of at most `size` bytes with the end; answers the length. "a scene, 0.0004 to 0.0312 with 139
// different depths of 144; the nearest is 1; near distance 0.050 m (the figure's 0.050, the person's 0.051); 40 of 42
// known points within 35 cm, 4 cm off at the middle of them, the person's 4 of 5"
std::size_t depth_fit_words(const DepthFit& fit, char* out, std::size_t size) noexcept;

}  // namespace grace::draw
