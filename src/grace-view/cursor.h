// SPDX-License-Identifier: MIT
// cursor.h: grace-view's pen, for its own files alone: what a layout draws with, each shape an item of the display list in
// a colour named by its role. The menu's pages (page_view.cpp) and a mod's list (list_view.cpp) draw with the same one,
// so that they look alike.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "grace/icons.h"
#include "grace/protocol/messages.h"
#include "grace/tokens.h"
#include "grace/view/display.h"
#include "grace/view/map_overlay.h"
#include "grace/view/map_sprites.h"
#include "grace/view/text.h"

namespace grace::view {

using tokens::Colour;
using tokens::TypeRole;

// The layout's running state: where the next row goes, and the focused element's rectangle once it is placed.
struct Cursor {
  DisplayList& out;
  const Fonts& fonts;
  float s;
  std::uint16_t clip = 0;
  Rect focus{};
  bool focus_found = false;

  void fill(Rect r, Colour c, float radius = 0, std::uint8_t alpha = 255) {
    Item item;
    item.shape = Shape::fill;
    item.colour = c;
    item.alpha = alpha;
    item.clip = clip;
    item.rect = r;
    item.radius = radius;
    out.items.push_back(item);
  }
  // A line from (x0, y0) to (x1, y1), `width` wide with round ends (D277); `joined`: it starts where the segment drawn
  // before it ends, whose end's disc it shares.
  void segment(float x0, float y0, float x1, float y1, Colour c, float width, std::uint8_t alpha = 255,
               bool joined = false) {
    Item item;
    item.shape = Shape::segment;
    item.colour = c;
    item.alpha = alpha;
    item.clip = clip;
    // Its bounding box, and which of its diagonals it is: from top-left to bottom-right (down) or bottom-left to top-right.
    const bool left_first = x0 <= x1;
    const float lx = left_first ? x0 : x1;
    const float ly = left_first ? y0 : y1;
    const float rx = left_first ? x1 : x0;
    const float ry = left_first ? y1 : y0;
    item.rect = Rect{lx, std::min(ly, ry), rx - lx, std::fabs(ry - ly)};
    item.facing = ry >= ly ? Facing::down : Facing::up;
    item.width = width;
    item.radius = joined ? 1.0f : 0.0f;
    out.items.push_back(item);
  }
  // One of GraceUI's line icons (tokens/icons.toml, D277), `size` square at (x, y): its segments and rings, the stroke
  // scaled with it.
  void icon(protocol::Icon which, float x, float y, float size, Colour c, std::uint8_t alpha = 255) {
    namespace icons = tokens::icons;
    const auto index = static_cast<std::size_t>(which);
    if (index >= icons::kIcons.size()) {
      return;
    }
    const icons::Icon& icon = icons::kIcons[index];
    const float k = size / icons::kSize;
    const float width = icons::kStroke * k;
    for (std::size_t i = icon.segment_first; i < icon.segment_first + icon.segment_count; ++i) {
      const icons::Segment& seg = icons::kSegments[i];
      // A polyline's or an arc's next segment starts where the last ended: one disc at the joint, not two.
      const bool joined = i > icon.segment_first && icons::kSegments[i - 1].x1 == seg.x0 &&
                          icons::kSegments[i - 1].y1 == seg.y0;
      segment(x + seg.x0 * k, y + seg.y0 * k, x + seg.x1 * k, y + seg.y1 * k, c, width, alpha, joined);
    }
    for (std::size_t i = icon.ring_first; i < icon.ring_first + icon.ring_count; ++i) {
      const icons::Ring& ring = icons::kRings[i];
      const float outer = (ring.r + icons::kStroke / 2) * k;  // the stroke is drawn inside its rectangle
      stroke(Rect{x + ring.cx * k - outer, y + ring.cy * k - outer, 2 * outer, 2 * outer}, c, width, outer, alpha);
    }
  }
  // A chevron about (cx, cy) as the browser's icon draws it, 6 by 3 with the icons' stroke, its point the way it faces:
  // a fold's and a drawer's mark (down while there is more to open, up while it is open), a choice's ends (D399).
  void chevron(float cx, float cy, Facing facing, Colour c, std::uint8_t alpha = 255) {
    const float broad = 3 * s;
    const float deep = 1.5f * s;
    const float width = tokens::icons::kStroke * s;
    const bool flat = facing == Facing::left || facing == Facing::right;
    const float to = facing == Facing::right || facing == Facing::down ? deep : -deep;
    const float x0 = flat ? cx - to : cx - broad;
    const float y0 = flat ? cy - broad : cy - to;
    const float x1 = flat ? cx + to : cx;
    const float y1 = flat ? cy : cy + to;
    segment(x0, y0, x1, y1, c, width, alpha);
    segment(x1, y1, flat ? x0 : cx + broad, flat ? cy + broad : y0, c, width, alpha, true);
  }
  // The arrow of a link to another page, about (cx, cy), as the browser's icon draws it: 11 by 8 (D399).
  void link_arrow(float cx, float cy, Colour c) {
    const float width = tokens::icons::kStroke * s;
    const float tip = cx + 5.5f * s;
    segment(cx - 5.5f * s, cy, tip, cy, c, width);
    segment(tip - 4 * s, cy - 4 * s, tip, cy, c, width);
    segment(tip, cy, tip - 4 * s, cy + 4 * s, c, width, 255, true);
  }
  void stroke(Rect r, Colour c, float width, float radius = 0, std::uint8_t alpha = 255) {
    Item item;
    item.shape = Shape::stroke;
    item.colour = c;
    item.alpha = alpha;
    item.clip = clip;
    item.rect = r;
    item.radius = radius;
    item.width = width;
    out.items.push_back(item);
  }
  void line(float x, float y, float w, Colour c) {
    Item item;
    item.shape = Shape::line;
    item.colour = c;
    item.clip = clip;
    item.rect = Rect{x, y, w, 1};
    out.items.push_back(item);
  }
  void circle(Rect r, Colour c, std::uint8_t alpha = 255) {
    Item item;
    item.shape = Shape::circle;
    item.colour = c;
    item.alpha = alpha;
    item.clip = clip;
    item.rect = r;
    out.items.push_back(item);
  }
  // A switch in `r`: gold with its knob at the right while it is on; dark, its knob a plain grey at the left, while it is
  // off (D480).
  void toggle(Rect r, bool on, float scale, std::uint8_t alpha = 255) {
    if (on) {
      fill(r, Colour::gold, r.h / 2, alpha);
    } else {
      fill(r, Colour::ground_well, r.h / 2, alpha);
      stroke(r, Colour::edge, std::round(tokens::kGrace.size.edge_width * scale), r.h / 2, alpha);
    }
    const float knob = std::round(16 * scale);
    const float in = std::round(3 * scale);
    circle(Rect{on ? r.right() - knob - in : r.x + in, r.y + std::round((r.h - knob) / 2), knob, knob},
           on ? Colour::on_gold : Colour::switch_off, alpha);
  }
  // A sprite of the shared atlas (D313) about (x, y), drawn for `extent` (a disc's radius, or half an icon's side)
  // as it was baked for its own: the same proportions at any scale.
  void sprite(const MapSpriteUv& s, std::uint64_t texture, float x, float y, float extent, Colour c,
              std::uint8_t alpha = 255) {
    if (s.nominal <= 0) {
      return;
    }
    const float half = s.half * extent / s.nominal;
    Item item;
    item.shape = Shape::sprite;
    item.colour = c;
    item.alpha = alpha;
    item.clip = clip;
    item.rect = Rect{x - half, y - half, 2 * half, 2 * half};
    item.texture = texture;
    item.uv = s.uv;
    out.items.push_back(item);
  }
  // A texture of GraceUI's own over `r`, from its part `uv` (D304): the in-game map; with a radius, cut to a rounded
  // rectangle, a disc at half its side (a graph's picture, D371).
  void image(Rect r, std::uint64_t texture, Rect uv, std::uint8_t alpha = 255, float radius = 0) {
    Item item;
    item.shape = Shape::image;
    item.colour = Colour::ink_hi;
    item.alpha = alpha;
    item.clip = clip;
    item.rect = r;
    item.radius = radius;
    item.texture = texture;
    item.uv = uv;
    out.items.push_back(item);
  }
  // Filled triangles of `points` (a map layer's area, D312), `indices` three a triangle, in `c`.
  void polygon(const std::vector<MapScreenPoint>& points, const std::vector<std::uint16_t>& indices, Rect bounds,
               Colour c, std::uint8_t alpha = 255) {
    if (points.empty() || indices.empty()) {
      return;
    }
    Item item;
    item.shape = Shape::polygon;
    item.colour = c;
    item.alpha = alpha;
    item.clip = clip;
    item.rect = bounds;
    item.mesh_first = static_cast<std::uint32_t>(out.mesh_vertices.size());
    item.index_first = static_cast<std::uint32_t>(out.mesh_indices.size());
    for (const MapScreenPoint& p : points) {
      out.mesh_vertices.push_back(MeshVertex{p.x, p.y, 0, 0});
    }
    out.mesh_indices.insert(out.mesh_indices.end(), indices.begin(), indices.end());
    item.mesh_count = static_cast<std::uint32_t>(points.size());
    item.index_count = static_cast<std::uint32_t>(indices.size());
    out.items.push_back(item);
  }
  // A line through `points` (D316), `width` wide, its older points fainter with `fade` (from a third of `alpha` to
  // whole along it), a point with `lift` starting a new run.
  // With `shade`, each point's alpha is scaled by its own (a graph's thread in its fog, D367), not by a fade.
  void polyline(const MapScreenPoint* points, std::uint32_t count, float width, Colour c, std::uint8_t alpha,
                bool fade, const float* shade = nullptr) {
    if (count < 2) {
      return;
    }
    Item item;
    item.shape = Shape::polyline;
    item.colour = c;
    item.alpha = alpha;
    item.clip = clip;
    item.width = width;
    item.mesh_first = static_cast<std::uint32_t>(out.mesh_vertices.size());
    float x0 = points[0].x;
    float y0 = points[0].y;
    float x1 = x0;
    float y1 = y0;
    for (std::uint32_t k = 0; k < count; ++k) {
      const MapScreenPoint& p = points[k];
      const float a = shade != nullptr ? shade[k]
                      : fade   ? (90.0f + 165.0f * static_cast<float>(k) / static_cast<float>(count - 1)) / 255.0f
                               : 1.0f;
      out.mesh_vertices.push_back(MeshVertex{p.x, p.y, a, p.lift ? 1.0f : 0.0f});
      x0 = std::min(x0, p.x);
      y0 = std::min(y0, p.y);
      x1 = std::max(x1, p.x);
      y1 = std::max(y1, p.y);
    }
    item.mesh_count = count;
    item.rect = Rect{x0 - width, y0 - width, x1 - x0 + 2 * width, y1 - y0 + 2 * width};
    out.items.push_back(item);
  }
  void diamond(Rect r, Colour c) {
    Item item;
    item.shape = Shape::diamond;
    item.colour = c;
    item.clip = clip;
    item.rect = r;
    item.width = std::max(1.0f, std::round(s));
    out.items.push_back(item);
  }
  void triangle(Rect r, Facing facing, Colour c) {
    Item item;
    item.shape = Shape::triangle;
    item.colour = c;
    item.clip = clip;
    item.rect = r;
    item.facing = facing;
    out.items.push_back(item);
  }
  float text(std::string_view t, TypeRole role, float x, float y, float max_width, Colour c, std::uint8_t alpha = 255) {
    return place_text(out, fonts, role, s, t, x, y, max_width, c, alpha, clip);
  }
  // A summary on one line, cut on purpose: what it sums up is shown whole beside it (a master list's second line, whose
  // detail is open beside the list, D215), so it is not among the words cut short (Item::text_width, D380).
  void summary(std::string_view t, TypeRole role, float x, float y, float max_width, Colour c) {
    const std::size_t before = out.items.size();
    text(t, role, x, y, max_width, c);
    if (out.items.size() > before) {
      out.items.back().text_width = 0;
    }
  }
  float width(std::string_view t, TypeRole role) const { return measure(fonts, role, s, t); }
  // Words blurred past reading: a bell of faint copies, close enough together to melt into one, wider than it is high
  // as a line of words is, so that no letter's strokes show (D492). For words that say nothing: what is hidden is never
  // drawn.
  void blurred(std::string_view t, TypeRole role, float x, float y, Colour c) {
    constexpr int kAcross = 4;  // copies each way
    constexpr int kDown = 2;
    const float apart = 1.1f * s;
    for (int j = -kDown; j <= kDown; ++j) {
      for (int i = -kAcross; i <= kAcross; ++i) {
        const float across = static_cast<float>(i) / 2.4f;
        const float down = static_cast<float>(j) / 1.4f;
        const float share = std::exp(-0.5f * (across * across + down * down));
        const std::size_t before = out.items.size();
        text(t, role, x + static_cast<float>(i) * apart, y + static_cast<float>(j) * apart, width(t, role) + 1, c,
             static_cast<std::uint8_t>(std::lround(28.0f * share)));
        if (out.items.size() > before) {
          out.items.back().text_width = 0;  // not among the page's words (D380)
        }
      }
    }
  }
  void focused(Rect r) {
    focus = r;
    focus_found = true;
  }
};

}  // namespace grace::view
