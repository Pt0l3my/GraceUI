// SPDX-License-Identifier: MIT
// pointer.h: the Grace pointer (G31, D178), GraceUI's own, which the host draws in Dear ImGui's place for every holder
// that takes the mouse (§5.5): a notched arrowhead with rounded corners, a gold edge on a dark fill over a soft dark
// halo, still (no animation: invariant 14), its tip at the hotspot; a text beam over a text field; and, in the same
// style, four arrows for a move and a two-headed arrow for a diagonal resize (D374). Our own geometry.
//
// Pure geometry, built at compile time, in the pointer's own units: 1 unit is 1 px at an effective scale of 1 (§3.13),
// y downwards, the hotspot at 0,0. The host scales it and draws it in the active variant's colours; nothing here
// allocates or runs at start-up.
#pragma once

#include <array>
#include <cstddef>

namespace grace::draw {

struct PointerPoint {
  float x;
  float y;
};

// The arrowhead's corners before rounding, from the tip, and each corner's radius.
struct PointerCorner {
  PointerPoint at;
  float radius;
};
inline constexpr std::array<PointerCorner, 4> kPointerCorners{{
    {{0.0f, 0.0f}, 1.1f},    // the tip, the hotspot
    {{0.0f, 19.0f}, 1.8f},   // the left wing
    {{5.4f, 13.4f}, 1.6f},   // the notch
    {{14.2f, 14.6f}, 1.8f},  // the right wing
}};
inline constexpr std::size_t kPointerArcPoints = 9;  // points along each rounded corner, both ends included
inline constexpr std::size_t kPointerPoints = kPointerCorners.size() * kPointerArcPoints;

// Sizes in units: the edge (Grace; Grace Clear's is thicker, as its borders are) and the halo under it.
inline constexpr float kPointerEdge = 1.5f;
inline constexpr float kPointerEdgeClear = 2.0f;
inline constexpr float kPointerHalo = 3.6f;
inline constexpr float kPointerHaloAlpha = 0.6f;  // the halo's opacity over the scene
inline constexpr float kPointerFillAlpha = 0.88f; // the fill's

// The text beam: a stem centred on the hotspot with a bar at each end, drawn as rounded rectangles.
inline constexpr float kBeamHeight = 18.0f;
inline constexpr float kBeamStem = 1.5f;
inline constexpr float kBeamBar = 6.0f;  // the end bars' width

namespace detail {

constexpr float root(float v) noexcept {  // Newton's method: std::sqrt is not constexpr in C++20
  if (v <= 0.0f) {
    return 0.0f;
  }
  float x = v > 1.0f ? v : 1.0f;
  for (int i = 0; i < 32; ++i) {
    x = 0.5f * (x + v / x);
  }
  return x;
}

constexpr PointerPoint toward(PointerPoint from, PointerPoint to, float distance) noexcept {
  const float dx = to.x - from.x;
  const float dy = to.y - from.y;
  const float length = root(dx * dx + dy * dy);
  return PointerPoint{from.x + dx * distance / length, from.y + dy * distance / length};
}

// Each corner replaced by a quadratic curve from `radius` before it to `radius` after it, the corner its control point,
// in `Arc` points, both ends included.
template <std::size_t Arc, std::size_t N>
constexpr std::array<PointerPoint, N * Arc> rounded(const std::array<PointerCorner, N>& corners) noexcept {
  std::array<PointerPoint, N * Arc> out{};
  std::size_t n = 0;
  for (std::size_t i = 0; i < N; ++i) {
    const PointerCorner& corner = corners[i];
    const PointerPoint before = corners[(i + N - 1) % N].at;
    const PointerPoint after = corners[(i + 1) % N].at;
    const PointerPoint a = toward(corner.at, before, corner.radius);
    const PointerPoint b = toward(corner.at, after, corner.radius);
    for (std::size_t k = 0; k < Arc; ++k) {
      const float t = static_cast<float>(k) / static_cast<float>(Arc - 1);
      const float u = 1.0f - t;
      out[n++] = PointerPoint{u * u * a.x + 2.0f * u * t * corner.at.x + t * t * b.x,
                              u * u * a.y + 2.0f * u * t * corner.at.y + t * t * b.y};
    }
  }
  return out;
}

// Every point turned about the hotspot by the angle whose cosine and sine are `c` and `s` (y downwards: a positive
// angle turns towards +y).
template <std::size_t N>
constexpr std::array<PointerPoint, N> turned(const std::array<PointerPoint, N>& points, float c, float s) noexcept {
  std::array<PointerPoint, N> out{};
  for (std::size_t i = 0; i < N; ++i) {
    out[i] = PointerPoint{points[i].x * c - points[i].y * s, points[i].x * s + points[i].y * c};
  }
  return out;
}

}  // namespace detail

// The arrowhead's outline, from the tip's curve, round the left wing, the notch and the right wing.
inline constexpr std::array<PointerPoint, kPointerPoints> kPointerOutline =
    detail::rounded<kPointerArcPoints>(kPointerCorners);

// ---- The shapes a holder may ask for (ABI 1.19, D374), each round its hotspot at 0,0 and wound as the arrowhead is:
// the same edge, fill and halo, the corners rounded less (their edges are shorter).
inline constexpr std::size_t kShapeArcPoints = 3;
inline constexpr float kShapeTip = 0.8f;    // an arrow's tip and its wings' corners
inline constexpr float kShapeInner = 0.4f;  // where a head meets its stem, and the stems meet

// A two-headed arrow along x, centred on the hotspot; the resize shapes turn it to a diagonal.
inline constexpr float kResizeHalf = 10.5f;  // the hotspot to a tip
inline constexpr float kResizeHead = 6.0f;   // a head's length
inline constexpr float kResizeWing = 5.0f;   // a head's half width
inline constexpr float kResizeStem = 1.4f;   // the stem's half width
inline constexpr std::array<PointerCorner, 10> kResizeCorners{{
    {{kResizeHalf, 0.0f}, kShapeTip},
    {{kResizeHalf - kResizeHead, -kResizeWing}, kShapeTip},
    {{kResizeHalf - kResizeHead, -kResizeStem}, kShapeInner},
    {{-(kResizeHalf - kResizeHead), -kResizeStem}, kShapeInner},
    {{-(kResizeHalf - kResizeHead), -kResizeWing}, kShapeTip},
    {{-kResizeHalf, 0.0f}, kShapeTip},
    {{-(kResizeHalf - kResizeHead), kResizeWing}, kShapeTip},
    {{-(kResizeHalf - kResizeHead), kResizeStem}, kShapeInner},
    {{kResizeHalf - kResizeHead, kResizeStem}, kShapeInner},
    {{kResizeHalf - kResizeHead, kResizeWing}, kShapeTip},
}};
inline constexpr std::size_t kResizePoints = kResizeCorners.size() * kShapeArcPoints;
inline constexpr float kHalfRoot2 = 0.70710678f;
// From top left to bottom right, and from top right to bottom left.
inline constexpr std::array<PointerPoint, kResizePoints> kResizeNwseOutline =
    detail::turned(detail::rounded<kShapeArcPoints>(kResizeCorners), kHalfRoot2, kHalfRoot2);
inline constexpr std::array<PointerPoint, kResizePoints> kResizeNeswOutline =
    detail::turned(detail::rounded<kShapeArcPoints>(kResizeCorners), kHalfRoot2, -kHalfRoot2);

// Four arrows from the hotspot, along both axes: the move shape.
inline constexpr float kMoveHalf = 11.0f;  // the hotspot to a tip
inline constexpr float kMoveHead = 5.0f;
inline constexpr float kMoveWing = 4.5f;
inline constexpr float kMoveStem = 1.4f;
namespace detail {
// One quarter, from the right arrow's tip to the corner where its stem meets the next arm's, turned to each arm.
constexpr std::array<PointerCorner, 24> move_corners() noexcept {
  constexpr float base = kMoveHalf - kMoveHead;
  const std::array<PointerPoint, 6> quarter{{{kMoveHalf, 0.0f},
                                             {base, -kMoveWing},
                                             {base, -kMoveStem},
                                             {kMoveStem, -kMoveStem},
                                             {kMoveStem, -base},
                                             {kMoveWing, -base}}};
  constexpr float radii[6] = {kShapeTip, kShapeTip, kShapeInner, kShapeInner, kShapeInner, kShapeTip};
  std::array<PointerCorner, 24> out{};
  // A quarter turn the way the corners run: +x to -y, -y to -x, -x to +y, +y to +x.
  for (std::size_t arm = 0; arm < 4; ++arm) {
    for (std::size_t i = 0; i < 6; ++i) {
      PointerPoint p = quarter[i];
      for (std::size_t k = 0; k < arm; ++k) {
        p = PointerPoint{p.y, -p.x};
      }
      out[arm * 6 + i] = PointerCorner{p, radii[i]};
    }
  }
  return out;
}
}  // namespace detail
inline constexpr std::array<PointerCorner, 24> kMoveCorners = detail::move_corners();
inline constexpr std::size_t kMovePoints = kMoveCorners.size() * kShapeArcPoints;
inline constexpr std::array<PointerPoint, kMovePoints> kMoveOutline = detail::rounded<kShapeArcPoints>(kMoveCorners);

}  // namespace grace::draw
