// SPDX-License-Identifier: MIT
// front.h: what stands before a screen in the world (G59 (b), D551): the figure of the player's character, as its mod gives
// it with each place, a few rods with round ends. The screen leaves their outline free, so that the figure is seen before
// it. Worked out in the display's pixels from the same camera the screen is seen through, here for
// the tests and for the choice of the better side, and by the pixel shader below in the picture, by the same sums. Pure.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "grace/draw/world.h"

namespace grace::draw {

// The screen comes back within this many of the display's pixels, half of them on each side of the outline: a smooth edge,
// and no band of half a screen round the figure (D559, which took 3 cm of its own away).
inline constexpr float kFrontEdge = 1.5f;
inline constexpr float kFrontNearer = 0.02f;  // how much nearer than the screen, of its distance, counts as wholly before it

// One rod as the display sees it. A rod's distance, as 1 by its depth, runs evenly along it on the display, and its
// radius with that.
struct FrontRod {
  float ax = 0;
  float ay = 0;
  float bx = 0;
  float by = 0;
  float radius = 0;  // in the display's pixels at a depth of 1
  float near_a = 0;  // 1 by the depth of each end
  float near_b = 0;
  float unused = 0;
};

// As the pixel shader reads it: every member's place counts.
struct FrontSeen {
  std::array<FrontRod, kFrontMost> rods{};
  float plane[3] = {};  // 1 by the screen's own depth at a point of the display: plane[0] * x + plane[1] * y + plane[2]
  float edge = 0;       // the edge, in the display's pixels
  std::uint32_t count = 0;
  std::uint32_t unused[3] = {};
};
static_assert(sizeof(FrontRod) == 32 && sizeof(FrontSeen) == 32 * kFrontMost + 32);

// What of the place's figure lies before `screen` and over it, on the display: none of a rod wholly behind the screen, the
// camera or the picture's part that the screen takes. count 0: the screen is drawn as it is.
FrontSeen front_seen(const WorldScreen& screen) noexcept;

// How much of the screen is left at a point of the display, 0 to 1. The pixel shader's own sums.
float left_of_it(const FrontSeen& front, float x, float y) noexcept;

// How much of the screen its figure takes, 0 to 1, by a few points of it.
float taken(const WorldScreen& screen) noexcept;

// The pixel shader that draws a screen with its front (ps_main), with Dear ImGui's own vertex shader (vs_main): b0 the
// projection, b1 a FrontSeen, t0 the command's texture, s0 a linear sampler.
extern const char kFrontHlsl[];
extern const std::size_t kFrontHlslLength;

}  // namespace grace::draw
