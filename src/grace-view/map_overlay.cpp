// SPDX-License-Identifier: MIT
// map_overlay.cpp: a map's layers over its relief in game (map_overlay.h).
#include "grace/view/map_overlay.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace grace::view {
namespace {

using protocol::MapLayerKind;

constexpr float kMargin = 24;         // a point this far off the frame is still placed (a mark's disc, a label's start)
constexpr std::uint32_t kDrapeMax = 8;  // a segment's steps over the land, at most
constexpr float kDrapeEvery = 24;     // display pixels a step, at scale 1
constexpr float kThinUnder = 3;       // a line's points closer than this to the last kept are left out (D316)
constexpr float kLineMargin = 16;     // a line's segment this near the frame is drawn, at scale 1

bool inside(const MapScreenPoint& p, const Rect& f, float margin) noexcept {
  return p.x >= f.x - margin && p.y >= f.y - margin && p.x <= f.right() + margin && p.y <= f.bottom() + margin;
}

bool meets(const Rect& a, const Rect& b) noexcept {
  return a.x < b.right() && b.x < a.right() && a.y < b.bottom() && b.y < a.bottom();
}

// The vertices a disc costs, as the tessellator draws it (grace-draw: a point every pixel of its diameter, 12 at least,
// and its fringe).
std::uint32_t disc_cost(float radius) noexcept {
  return 2 * static_cast<std::uint32_t>(std::max(12.0f, std::ceil(radius * 2)));
}

constexpr std::uint32_t kSegmentCost = 24;   // a joined segment: its quad (8) and one round end of 8 sides (16)
constexpr std::uint32_t kGlyphCost = 4;      // a glyph's quad
constexpr std::uint32_t kHaloCost = 4;       // a label's halo, a square quad
constexpr std::uint32_t kSpriteCost = 4;     // a sprite of the atlas, a quad (D313)
constexpr std::uint32_t kPolylineCost = 8;   // a line's point: four vertices of its stroke and four of its glow (D316)

}  // namespace

protocol::MapTone default_tone(MapLayerKind kind) noexcept {
  switch (kind) {
    case MapLayerKind::marks: return protocol::MapTone::mark;
    case MapLayerKind::lines: return protocol::MapTone::thread;
    case MapLayerKind::areas: return protocol::MapTone::area;
    case MapLayerKind::labels: return protocol::MapTone::label;
  }
  return protocol::MapTone::mark;
}

float map_mark_radius(MapItemSize size, float scale) noexcept {
  const float r = size == MapItemSize::little ? 8.0f : size == MapItemSize::large ? 14.0f : 11.0f;
  return std::round(r * scale);
}

float map_label_height(MapItemSize size, float scale) noexcept {
  // The line height of the role its words are drawn in: ui.sm, ui or title (tokens/grace.toml).
  const float h = size == MapItemSize::little ? 20.0f : size == MapItemSize::large ? 26.0f : 22.0f;
  return std::round(h * scale);
}

void place_map_layers(const std::vector<MapLayerDrawn>& layers, const ReliefProjection& projection, float per_pixel_x,
                      float per_pixel_y, double time, float scale,
                      const std::function<float(std::string_view, MapItemSize)>& measure, std::uint32_t budget,
                      MapPlacement& out, bool sprites) {
  out.clear();
  const Rect& frame = projection.frame;
  const float margin = kMargin * scale;
  std::vector<Rect> boxes;
  std::vector<MapPoint> at;
  std::vector<MapScreenPoint> ends;
  std::vector<MapScreenPoint> draped;  // a line's points draped, before its runs on the frame are kept (D316)
  const auto onto = [&](const MapPoint& p, MapScreenPoint& s) {
    return projection.project(static_cast<float>(p.x) * per_pixel_x, static_cast<float>(p.y) * per_pixel_y, s.x, s.y);
  };
  // One pass places every item, a line's points thinned to `thin` pixels apart.
  const auto pass = [&](float thin) {
    out.clear();
    boxes.clear();
    for (std::size_t li = 0; li < layers.size(); ++li) {
      const MapLayerDrawn& layer = layers[li];
      for (std::size_t ii = 0; ii < layer.items.size(); ++ii) {
        const MapItem& item = layer.items[ii];
        if (!map_item_at(item, layer.kind, time, at)) {
          continue;
        }
        MapPlaced placed;
        placed.layer = static_cast<std::uint16_t>(li);
        placed.item = static_cast<std::uint32_t>(ii);
        placed.first = static_cast<std::uint32_t>(out.points.size());
        if (layer.kind == MapLayerKind::marks || layer.kind == MapLayerKind::labels) {
          MapScreenPoint p;
          if (!onto(at.front(), p) || !inside(p, frame, margin)) {
            continue;
          }
          placed.anchor = p;
          if (layer.kind == MapLayerKind::labels) {
            const float h = map_label_height(item.size, scale);
            const float w = measure(item.text, item.size);
            const float pad = std::round(4 * scale);
            const Rect box{p.x - w / 2 - pad, p.y - h / 2 - pad / 2, w + 2 * pad, h + pad};
            if (std::any_of(boxes.begin(), boxes.end(), [&](const Rect& b) { return meets(b, box); })) {
              continue;  // the later one is left out where they would meet
            }
            boxes.push_back(box);
            placed.box = box;
            placed.cost = kHaloCost + kGlyphCost * static_cast<std::uint32_t>(item.text.size());
          } else {
            const float r = map_mark_radius(item.size, scale);
            boxes.push_back(Rect{p.x - r, p.y - r, 2 * r, 2 * r});
            // Its disc, its halo and its middle or icon, and a new thing's ring: with sprites, those and its glow as
            // quads (D313); as shapes, the walk's item's icon and glow kept aside.
            placed.cost = sprites ? kSpriteCost * (item.fresh ? 5 : 4)
                                  : disc_cost(r) + disc_cost(r - 1.5f * scale) + disc_cost(r * 0.3f) +
                                        (item.fresh ? disc_cost(r + 3 * scale) : 0);
            if (!item.text.empty()) {
              const float h = map_label_height(MapItemSize::little, scale);
              const float w = measure(item.text, MapItemSize::little);
              const float pad = std::round(4 * scale);
              const Rect box{p.x + r + std::round(3 * scale), p.y - h / 2 - pad / 2, w + 2 * pad, h + pad};
              placed.labelled = std::none_of(boxes.begin(), boxes.end(), [&](const Rect& b) { return meets(b, box); });
              if (placed.labelled) {
                boxes.push_back(box);
                placed.box = box;
                placed.cost += kHaloCost + kGlyphCost * static_cast<std::uint32_t>(item.text.size());
              }
            }
          }
          out.points.push_back(p);
          placed.count = 1;
          out.placed.push_back(placed);
          continue;
        }
        // A line or an area: its points onto the frame, each segment draped over the land in steps of about 24 pixels;
        // a line's then kept in runs on the frame and thinned (D316).
        const bool closed = layer.kind == MapLayerKind::areas;
        std::vector<MapScreenPoint>& onto_frame = closed ? out.points : draped;
        draped.clear();
        ends.resize(at.size());
        bool behind = false;
        for (std::size_t k = 0; k < at.size() && !behind; ++k) {
          behind = !onto(at[k], ends[k]);
        }
        if (behind) {
          continue;  // behind the eye: left out whole rather than drawn torn
        }
        const std::size_t n = at.size();
        const std::size_t segments = closed ? n : n - 1;
        bool any_inside = false;
        for (std::size_t k = 0; k < segments && !behind; ++k) {
          const MapPoint& a = at[k];
          const MapPoint& b = at[(k + 1) % n];
          const float length = std::hypot(ends[(k + 1) % n].x - ends[k].x, ends[(k + 1) % n].y - ends[k].y);
          // A line is draped over the land between its points; an area's corners alone sit on it, its fill flat
          // between them (an area's outline draped would cost more than the page has to give).
          const auto steps = closed ? 1u
                                    : std::clamp<std::uint32_t>(
                                          static_cast<std::uint32_t>(std::ceil(length / (kDrapeEvery * scale))), 1,
                                          kDrapeMax);
          for (std::uint32_t s = 0; s < steps; ++s) {
            const double f = static_cast<double>(s) / steps;
            MapScreenPoint q = ends[k];
            if (s > 0 && !onto(MapPoint{a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f, std::nullopt}, q)) {
              behind = true;
              break;
            }
            any_inside = any_inside || inside(q, frame, 0);
            onto_frame.push_back(q);
          }
        }
        if (!closed && !behind) {
          onto_frame.push_back(ends[n - 1]);
          any_inside = any_inside || inside(ends[n - 1], frame, 0);
        }
        if (!closed && !behind) {
          // Its runs on the frame (D316): a point is kept where a segment beside it comes near the frame, each run's
          // first and last always, the others only past kThinUnder pixels from the last kept; a run after a gap starts
          // with a lift, so nothing is drawn across the gap.
          const Rect near{frame.x - kLineMargin * scale, frame.y - kLineMargin * scale,
                          frame.w + 2 * kLineMargin * scale, frame.h + 2 * kLineMargin * scale};
          const auto shown = [&](const MapScreenPoint& a, const MapScreenPoint& b) {
            return std::max(a.x, b.x) >= near.x && std::min(a.x, b.x) <= near.right() &&
                   std::max(a.y, b.y) >= near.y && std::min(a.y, b.y) <= near.bottom();
          };
          const std::size_t m = draped.size();
          for (std::size_t k = 0; k < m; ++k) {
            const bool before = k > 0 && shown(draped[k - 1], draped[k]);
            const bool after = k + 1 < m && shown(draped[k], draped[k + 1]);
            if (!before && !after) {
              continue;
            }
            const bool ends_run = !before || !after;
            const bool has = out.points.size() > placed.first;
            if (!ends_run && has && std::hypot(draped[k].x - out.points.back().x, draped[k].y - out.points.back().y) <
                                        thin) {
              continue;
            }
            MapScreenPoint q = draped[k];
            q.lift = !before && has;
            out.points.push_back(q);
          }
          any_inside = out.points.size() >= placed.first + 2;
        }
        if (behind || !any_inside) {
          out.points.resize(placed.first);
          continue;
        }
        placed.count = static_cast<std::uint32_t>(out.points.size()) - placed.first;
        if (closed) {
          float sx = 0;
          float sy = 0;
          for (std::uint32_t k = placed.first; k < placed.first + placed.count; ++k) {
            sx += out.points[k].x;
            sy += out.points[k].y;
          }
          placed.anchor = MapScreenPoint{sx / static_cast<float>(placed.count), sy / static_cast<float>(placed.count)};
          // Its fill, and its outline where it has at most 64 corners.
          placed.cost = placed.count + (placed.count <= kMapAreaOutline ? placed.count * kSegmentCost : 0);
        } else {
          placed.anchor = out.points[placed.first + (placed.count - 1) / 2];
          placed.cost = kPolylineCost * placed.count;  // its stroke and its glow, each four vertices a point (D316)
        }
        out.placed.push_back(placed);
      }
    }
  };
  // A line set past the budget is drawn coarser before anything is left out (D316): its points thinned further, by
  // the share of the budget it overruns, twice at most; a trail is never torn where it could be drawn whole.
  float thin = kThinUnder * scale;
  std::uint32_t total = 0;
  for (int attempt = 0; attempt < 3; ++attempt) {
    pass(thin);
    total = 0;
    std::uint32_t lines = 0;
    for (const MapPlaced& p : out.placed) {
      total += p.cost;
      if (p.layer < layers.size() && layers[p.layer].kind == MapLayerKind::lines) {
        lines += p.cost;
      }
    }
    const std::uint32_t others = total - lines;
    if (total <= budget || lines == 0 || others >= budget) {
      break;
    }
    thin *= std::min(8.0f, 1.25f * static_cast<float>(lines) / static_cast<float>(budget - others));
  }
  // The budget: past it, the items nearest the frame's middle are kept, the farthest left out, the order unchanged.
  if (total <= budget) {
    return;
  }
  const float cx = frame.x + frame.w / 2;
  const float cy = frame.y + frame.h / 2;
  std::vector<std::size_t> order(out.placed.size());
  std::iota(order.begin(), order.end(), std::size_t{0});
  std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
    const MapPlaced& pa = out.placed[a];
    const MapPlaced& pb = out.placed[b];
    return std::hypot(pa.anchor.x - cx, pa.anchor.y - cy) < std::hypot(pb.anchor.x - cx, pb.anchor.y - cy);
  });
  std::vector<std::uint8_t> keep(out.placed.size(), 0);
  std::uint32_t spent = 0;
  for (const std::size_t i : order) {
    if (spent + out.placed[i].cost <= budget) {
      spent += out.placed[i].cost;
      keep[i] = 1;
    }
  }
  std::size_t w = 0;
  for (std::size_t i = 0; i < out.placed.size(); ++i) {
    if (keep[i] != 0) {
      out.placed[w++] = out.placed[i];
    }
  }
  out.placed.resize(w);
}

namespace {

float to_segment(float px, float py, const MapScreenPoint& a, const MapScreenPoint& b) noexcept {
  const float dx = b.x - a.x;
  const float dy = b.y - a.y;
  const float length2 = dx * dx + dy * dy;
  const float t = length2 == 0 ? 0 : std::clamp(((px - a.x) * dx + (py - a.y) * dy) / length2, 0.0f, 1.0f);
  return std::hypot(px - (a.x + t * dx), py - (a.y + t * dy));
}

bool within(float x, float y, const MapScreenPoint* poly, std::uint32_t n) noexcept {
  bool odd = false;
  for (std::uint32_t i = 0, j = n - 1; i < n; j = i++) {
    const MapScreenPoint& a = poly[i];
    const MapScreenPoint& b = poly[j];
    if ((a.y > y) != (b.y > y) && x < (b.x - a.x) * (y - a.y) / (b.y - a.y) + a.x) {
      odd = !odd;
    }
  }
  return odd;
}

}  // namespace

int map_hit(const MapPlacement& placement, const std::vector<MapLayerDrawn>& layers, float x, float y,
            float scale) noexcept {
  for (std::size_t i = placement.placed.size(); i-- > 0;) {
    const MapPlaced& it = placement.placed[i];
    if (it.layer >= layers.size()) {
      continue;
    }
    const MapLayerDrawn& layer = layers[it.layer];
    const MapItem& item = layer.items[it.item];
    if (layer.kind == MapLayerKind::marks &&
        std::hypot(x - it.anchor.x, y - it.anchor.y) <= map_mark_radius(item.size, scale) + 3 * scale) {
      return static_cast<int>(i);
    }
    if (layer.kind == MapLayerKind::labels && x >= it.box.x && y >= it.box.y && x <= it.box.right() &&
        y <= it.box.bottom()) {
      return static_cast<int>(i);
    }
    if (layer.kind == MapLayerKind::lines) {
      for (std::uint32_t k = it.first + 1; k < it.first + it.count; ++k) {
        if (!placement.points[k].lift &&
            to_segment(x, y, placement.points[k - 1], placement.points[k]) <= 6 * scale) {
          return static_cast<int>(i);
        }
      }
    }
  }
  for (std::size_t i = placement.placed.size(); i-- > 0;) {
    const MapPlaced& it = placement.placed[i];
    if (it.layer < layers.size() && layers[it.layer].kind == MapLayerKind::areas && it.count >= 3 &&
        within(x, y, &placement.points[it.first], it.count)) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

int map_nearest(const MapPlacement& placement, float x, float y) noexcept {
  int best = -1;
  float best_distance = std::numeric_limits<float>::infinity();
  for (std::size_t i = 0; i < placement.placed.size(); ++i) {
    const MapScreenPoint& a = placement.placed[i].anchor;
    const float d = std::hypot(a.x - x, a.y - y);
    if (d < best_distance) {
      best = static_cast<int>(i);
      best_distance = d;
    }
  }
  return best;
}

int map_step(const MapPlacement& placement, int from, float dx, float dy) noexcept {
  if (from < 0 || static_cast<std::size_t>(from) >= placement.placed.size()) {
    return -1;
  }
  const MapScreenPoint a = placement.placed[static_cast<std::size_t>(from)].anchor;
  for (std::size_t i = static_cast<std::size_t>(from) + 1; i < placement.placed.size(); ++i) {
    const MapScreenPoint& b = placement.placed[i].anchor;
    if (std::hypot(b.x - a.x, b.y - a.y) < 2) {
      return static_cast<int>(i);  // at its own place: walked in turn, in the order they are drawn
    }
  }
  int best = -1;
  float best_score = std::numeric_limits<float>::infinity();
  for (std::size_t i = 0; i < placement.placed.size(); ++i) {
    const MapScreenPoint& b = placement.placed[i].anchor;
    const float vx = b.x - a.x;
    const float vy = b.y - a.y;
    const float along = vx * dx + vy * dy;
    const float distance = std::hypot(vx, vy);
    if (static_cast<int>(i) == from || along <= 0 || distance < 2) {
      continue;
    }
    const float score = distance * (1 + 2 * (1 - along / distance));
    if (score < best_score) {
      best = static_cast<int>(i);
      best_score = score;
    }
  }
  return best;
}

std::vector<std::uint16_t> map_triangulate(const std::vector<MapScreenPoint>& points) {
  std::vector<std::uint16_t> out;
  const std::size_t n = points.size();
  if (n < 3 || n > 0xFFFF) {
    return out;
  }
  // Its winding, by its signed area: the ears are the corners that turn the same way as the whole.
  double area = 0;
  for (std::size_t i = 0, j = n - 1; i < n; j = i++) {
    area += static_cast<double>(points[j].x) * points[i].y - static_cast<double>(points[i].x) * points[j].y;
  }
  const float sign = area >= 0 ? 1.0f : -1.0f;
  std::vector<std::uint16_t> left(n);
  std::iota(left.begin(), left.end(), std::uint16_t{0});
  const auto cross = [&](std::uint16_t a, std::uint16_t b, std::uint16_t c) {
    const MapScreenPoint& p = points[a];
    const MapScreenPoint& q = points[b];
    const MapScreenPoint& r = points[c];
    return ((q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x)) * sign;
  };
  const auto contains = [&](std::uint16_t a, std::uint16_t b, std::uint16_t c, std::uint16_t p) {
    return cross(a, b, p) >= 0 && cross(b, c, p) >= 0 && cross(c, a, p) >= 0;
  };
  std::size_t guard = 0;
  while (left.size() > 3 && guard < n * n) {
    ++guard;
    bool clipped = false;
    for (std::size_t i = 0; i < left.size() && !clipped; ++i) {
      const std::uint16_t a = left[(i + left.size() - 1) % left.size()];
      const std::uint16_t b = left[i];
      const std::uint16_t c = left[(i + 1) % left.size()];
      if (cross(a, b, c) <= 0) {
        continue;  // a reflex corner (or a straight one) is no ear
      }
      bool ear = true;
      for (const std::uint16_t p : left) {
        if (p != a && p != b && p != c && contains(a, b, c, p)) {
          ear = false;
          break;
        }
      }
      if (ear) {
        out.insert(out.end(), {a, b, c});
        left.erase(left.begin() + static_cast<std::ptrdiff_t>(i));
        clipped = true;
      }
    }
    if (!clipped) {
      break;  // what is left is not simple on the display (a projection's rounding): drawn no further
    }
  }
  if (left.size() == 3 && cross(left[0], left[1], left[2]) > 0) {
    out.insert(out.end(), {left[0], left[1], left[2]});
  }
  return out;
}

}  // namespace grace::view
