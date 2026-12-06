// SPDX-License-Identifier: MIT
// map_sprites.cpp: the in-game map's marks as sprites of the shared atlas (D313); see map_sprites.h.
#include "grace/view/map_sprites.h"

#include <algorithm>
#include <cmath>

#include "grace/view/map_overlay.h"

namespace grace::view {

namespace {

namespace icons = tokens::icons;

MapItemSize size_of(std::size_t index) noexcept {
  return index == 0 ? MapItemSize::little : index == 2 ? MapItemSize::large : MapItemSize::normal;
}

// A pixel's coverage from its centre's distance to the shape's edge, negative inside: one pixel of edge between.
std::uint8_t coverage(float distance) noexcept {
  const float c = std::clamp(0.5f - distance, 0.0f, 1.0f);
  return static_cast<std::uint8_t>(std::lround(c * 255.0f));
}

// The distance from (px, py) to the segment from (x0, y0) to (x1, y1).
float to_segment(float px, float py, float x0, float y0, float x1, float y1) noexcept {
  const float dx = x1 - x0;
  const float dy = y1 - y0;
  const float length2 = dx * dx + dy * dy;
  const float t = length2 == 0 ? 0 : std::clamp(((px - x0) * dx + (py - y0) * dy) / length2, 0.0f, 1.0f);
  return std::hypot(px - (x0 + t * dx), py - (y0 + t * dy));
}

// A graph's orb (D362): a sphere of radius `extent` seen from the front, lit by a key light from the upper left and the
// viewer's side, and by a fill from the lower right at its rim; its glow, of reach `extent`, strongest at the middle.
void orb_raster(const MapSpriteShape& shape, int side, float middle, std::span<std::uint8_t> out) {
  const auto which = static_cast<GraphOrb>(shape.which);
  const float r = shape.extent;
  constexpr float kKey[3] = {-0.45f, -0.55f, 0.70f};   // normalised below
  constexpr float kFill[3] = {0.55f, 0.65f, 0.25f};
  const auto unit = [](const float (&v)[3], float (&o)[3]) {
    const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    o[0] = v[0] / l;
    o[1] = v[1] / l;
    o[2] = v[2] / l;
  };
  float key[3];
  float fill[3];
  unit(kKey, key);
  unit(kFill, fill);
  const float half_raw[3] = {key[0], key[1], key[2] + 1};
  float half[3];
  unit(half_raw, half);
  for (int y = 0; y < side; ++y) {
    for (int x = 0; x < side; ++x) {
      const float dx = static_cast<float>(x) + 0.5f - middle;
      const float dy = static_cast<float>(y) + 0.5f - middle;
      const float d = std::hypot(dx, dy);
      float value = 0;
      if (which == GraphOrb::glow) {
        const float q = d / r;
        const float g = std::clamp((1 - q) / 0.75f, 0.0f, 1.0f);
        value = std::pow(g, 2.2f);
      } else {
        const float edge = std::clamp(0.5f - (d - r), 0.0f, 1.0f);
        const float u = dx / r;
        const float v = dy / r;
        const float nz = std::sqrt(std::max(0.0f, 1 - u * u - v * v));
        switch (which) {
          case GraphOrb::body: value = edge; break;
          case GraphOrb::lit: {
            const float lambert = std::max(0.0f, u * key[0] + v * key[1] + nz * key[2]);
            value = edge * std::pow(lambert, 1.3f);
            break;
          }
          case GraphOrb::spec:
            value = edge * std::pow(std::max(0.0f, u * half[0] + v * half[1] + nz * half[2]), 28.0f);
            break;
          case GraphOrb::rim: {
            const float facing = std::max(0.0f, u * fill[0] + v * fill[1] + nz * fill[2]);
            value = edge * std::pow(1 - nz, 2.5f) * (0.35f + 0.65f * facing);
            break;
          }
          case GraphOrb::glow: break;
        }
      }
      out[static_cast<std::size_t>(y) * static_cast<std::size_t>(side) + static_cast<std::size_t>(x)] =
          static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
    }
  }
}

}  // namespace

float map_disc_radius(MapDisc disc, MapItemSize size, float scale) noexcept {
  const float r = map_mark_radius(size, scale);
  switch (disc) {
    case MapDisc::tone: return r;
    case MapDisc::halo: return r - std::max(1.0f, std::round(1.5f * scale));
    case MapDisc::dot: return std::max(1.0f, std::round(r * 0.3f));
    case MapDisc::fresh: return r + std::round(3 * scale);  // a new thing's ring, behind the mark (D310)
    case MapDisc::glow: return r + std::round(4 * scale);   // the still glow (G22 (a)), as the browser's
    case MapDisc::glow_lit: return r + std::round(6 * scale);
  }
  return r;
}

float map_icon_side(MapItemSize size, float scale) noexcept { return std::round(map_mark_radius(size, scale) * 1.3f); }

float graph_orb_radius(std::size_t size, float scale) noexcept {
  return std::max(4.0f, std::round((size == 0 ? 10.0f : 28.0f) * scale));
}

std::vector<MapSpriteShape> map_sprite_shapes(float scale) {
  std::vector<MapSpriteShape> out;
  out.reserve(kMapSizes * (kMapDiscs + kMapIcons) + kGraphOrbSizes * kGraphOrbs);
  for (std::size_t size = 0; size < kMapSizes; ++size) {
    for (std::size_t disc = 0; disc < kMapDiscs; ++disc) {
      out.push_back({false, size, disc, map_disc_radius(static_cast<MapDisc>(disc), size_of(size), scale)});
    }
  }
  for (std::size_t size = 0; size < kMapSizes; ++size) {
    for (std::size_t icon = 0; icon < kMapIcons; ++icon) {
      out.push_back({true, size, icon, map_icon_side(size_of(size), scale)});
    }
  }
  for (std::size_t size = 0; size < kGraphOrbSizes; ++size) {
    const float r = graph_orb_radius(size, scale);
    for (std::size_t orb = 0; orb < kGraphOrbs; ++orb) {
      out.push_back({false, size, orb, static_cast<GraphOrb>(orb) == GraphOrb::glow ? 2 * r : r, true});
    }
  }
  return out;
}

int map_sprite_side(const MapSpriteShape& shape) noexcept {
  const float extent = shape.icon ? shape.extent : 2 * shape.extent;
  return static_cast<int>(std::ceil(std::max(1.0f, extent))) + 2;
}

void map_sprite_raster(const MapSpriteShape& shape, int side, std::span<std::uint8_t> out) {
  const auto n = static_cast<std::size_t>(side) * static_cast<std::size_t>(side);
  if (side <= 0 || out.size() < n) {
    return;
  }
  const float middle = static_cast<float>(side) / 2;
  if (shape.orb) {
    orb_raster(shape, side, middle, out);
    return;
  }
  if (!shape.icon) {
    for (int y = 0; y < side; ++y) {
      for (int x = 0; x < side; ++x) {
        const float d = std::hypot(static_cast<float>(x) + 0.5f - middle, static_cast<float>(y) + 0.5f - middle);
        out[static_cast<std::size_t>(y) * static_cast<std::size_t>(side) + static_cast<std::size_t>(x)] =
            coverage(d - shape.extent);
      }
    }
    return;
  }
  std::fill(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(n), std::uint8_t{0});
  if (shape.which >= icons::kIcons.size()) {
    return;
  }
  // The icon's square of `extent` about the middle, in its own units of kSize, its stroke scaled with it (D277).
  const icons::Icon& icon = icons::kIcons[shape.which];
  const float k = shape.extent / icons::kSize;
  const float origin = middle - shape.extent / 2;
  const float half_stroke = icons::kStroke * k / 2;
  for (int y = 0; y < side; ++y) {
    for (int x = 0; x < side; ++x) {
      const float px = (static_cast<float>(x) + 0.5f - origin) / k;
      const float py = (static_cast<float>(y) + 0.5f - origin) / k;
      float d = 1e9f;
      for (std::size_t i = icon.segment_first; i < icon.segment_first + icon.segment_count; ++i) {
        const icons::Segment& s = icons::kSegments[i];
        d = std::min(d, to_segment(px, py, s.x0, s.y0, s.x1, s.y1));
      }
      for (std::size_t i = icon.ring_first; i < icon.ring_first + icon.ring_count; ++i) {
        const icons::Ring& r = icons::kRings[i];
        d = std::min(d, std::fabs(std::hypot(px - r.cx, py - r.cy) - r.r));
      }
      out[static_cast<std::size_t>(y) * static_cast<std::size_t>(side) + static_cast<std::size_t>(x)] =
          coverage(d * k - half_stroke);
    }
  }
}

MapSpriteUv map_sprite_uv(const MapSpriteShape& shape, int side, Rect uv) noexcept {
  return MapSpriteUv{uv, static_cast<float>(side) / 2, shape.icon ? shape.extent / 2 : shape.extent};
}

}  // namespace grace::view
