// SPDX-License-Identifier: MIT
// map_relief.h: the in-game map in 3D (D305), pure. The heights the map's texture was composed with are kept as a
// relief field; an orbit camera, the browser's own (web/src/map/camera.ts, D300), looks at it; and each layout projects
// a grid of the ground under the camera's view onto the frame, its cells ordered from the farthest to the nearest, so
// that the menu's two-dimensional draw path paints the land over what it hides, as a depth buffer would (the painter's
// order holds for a height field, which never overhangs). The texture, already lit from the north-west in the world, is
// drawn on it.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "grace/view/display.h"

namespace grace::view {

inline constexpr float kReliefFovY = 0.785398163f;        // 45°, as the browser's
inline constexpr float kReliefPitchMax = 1.047197551f;    // 60° from straight down: never to the horizon
// The grid's cells along the longer side of the ground seen: 65 × 65 vertices at most, so that a page with a map stays
// within a mod's own bounds for a submission (D76: 13,107 vertices), as GraceUI's menu always does (D256).
inline constexpr std::uint32_t kReliefCells = 64;
inline constexpr std::uint32_t kReliefSamplesMax = 1025;  // a field's samples a side at most, kept for the relief

// The heights a map's texture was composed with (MapImage), in metres, NaN where none was shown.
struct ReliefField {
  std::uint32_t columns = 0;
  std::uint32_t rows = 0;
  float span_x = 1;    // the fraction of level 0's grid its grid covers (1 or more)
  float span_y = 1;
  float metres_w = 1;  // the ground level 0's grid covers
  float metres_h = 1;
  float top = 0;       // the highest sample
  std::vector<float> samples;
  // The height at a fraction of the map, bilinear; NaN where a sample is missing.
  float at(float u, float v) const noexcept;
};

// The camera: a target on the ground, the eye's distance from it, its yaw (0 looks north) and its pitch from straight
// down, in metres and radians, X east and Z south, as the browser's Orbit.
struct Orbit {
  float x = 0;
  float z = 0;
  float distance = 1;
  float yaw = 0;
  float pitch = 0;
  bool operator==(const Orbit&) const = default;
};

// The view a map opens on, for a frame of `aspect` (width over height): its whole land from straight above, north up.
Orbit relief_home(const ReliefField& field, float aspect) noexcept;
// An orbit kept to the map: the target on the land, the distance from close by to the whole land, the pitch bounded,
// the yaw within a turn.
Orbit relief_clamp(const Orbit& o, const ReliefField& field) noexcept;
// A step across the screen: right and ahead as the eye sees them, a tenth of the distance each.
Orbit relief_pan(const Orbit& o, float right, float ahead) noexcept;
// How far it is zoomed against its home view, 1 at the whole map.
float relief_zoom(const Orbit& o, const ReliefField& field, float aspect) noexcept;
// The view's status in words: "Facing north, from straight above." or "Facing east, tilted 40°."
std::string relief_status(const Orbit& o);

// The ground point under a point of the frame (its pixels), at the target's height; false if the ray meets none.
bool relief_ground_at(const Orbit& o, const ReliefField& field, Rect frame, float px, float py, float& x,
                      float& z) noexcept;

// The camera's view and projection for a frame, as the relief is drawn with it: a point of the map at the height the
// field gives under it (the datum, flat, where the field shows none: EldenNet's answer (f) to proposal 0018) onto the
// frame's pixels (D312).
struct ReliefProjection {
  std::array<float, 16> m{};  // column-major, as the browser's
  Rect frame{};
  const ReliefField* field = nullptr;
  // A point of the ground, in metres east and south; false behind the eye.
  bool project(float x, float z, float& px, float& py) const noexcept;
};
ReliefProjection relief_projection(const ReliefField& field, const Orbit& o, Rect frame) noexcept;

// Writes the relief's mesh for `frame` into `out`: its vertices (on the display, with the texture's uv) appended to
// out.mesh_vertices and its triangles' indices, farthest first, to out.mesh_indices; answers the item that draws them
// with `texture`, its first vertex and index and their counts set (clip and alpha are the caller's).
Item relief_mesh(const ReliefField& field, const Orbit& o, Rect frame, std::uint64_t texture, DisplayList& out);

}  // namespace grace::view
