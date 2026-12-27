// SPDX-License-Identifier: MIT
// page_view.cpp: one space's menu in game (page_view.h).
#include "grace/view/page_view.h"

#include "grace/icons.h"
#include "grace/view/fold.h"
#include "grace/view/member.h"
#include "grace/view/place.h"
#include "grace/view/transcript.h"
#include "grace/view/typed.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <limits>
#include <cstdio>
#include <functional>
#include <numeric>
#include <optional>
#include <unordered_map>

namespace grace::view {
namespace {

using protocol::Json;
using protocol::Setting;
using protocol::SettingType;
using tokens::Colour;
using tokens::TypeRole;
namespace size = tokens::size;

// A picker (D193): a text setting whose choices a topic publishes.
bool picks(const Setting& s) {
  return s.type == SettingType::text && s.choices_from.has_value();
}

bool numeric(SettingType type) {
  return type == SettingType::integer || type == SettingType::number || type == SettingType::duration_s;
}

// A tri-state's three values, its third auto or inherit (D163), and their labels.
constexpr std::size_t kNone = static_cast<std::size_t>(-1);  // no focus index: nothing the pointer can act on

// The most bytes a row's words may take (D511): the window stands whole on every screen with them.
constexpr std::uint32_t kRowWordsMax = 1000;

// §3.12's least mouse target, 32 by 32 px at scale 1 (D288): a press beside a control drawn smaller, within that, reaches
// it, and a press on what is drawn always takes what is drawn there.
constexpr float kLeastTarget = 32;
// A greyed page's link to the setting behind its words (D389), as the browser view's.
constexpr const char* kOpenSetting = "Open the setting";

// A name's first character, whole (UTF-8): a collapsed rail's mark for a category without an icon (D294), as the browser's.
std::string first_letter(std::string_view name) {
  std::size_t n = name.empty() ? 0 : 1;
  while (n < name.size() && (static_cast<unsigned char>(name[n]) & 0xC0u) == 0x80u) {
    ++n;
  }
  return std::string(name.substr(0, n));
}

// A rectangle grown about its centre to at least `least` across and down; one as large already is itself.
Rect reach_of(Rect r, float least) {
  const float dw = std::max(0.0f, least - r.w);
  const float dh = std::max(0.0f, least - r.h);
  return Rect{r.x - std::floor(dw / 2), r.y - std::floor(dh / 2), r.w + dw, r.h + dh};
}

const char* tri_value(const Setting& s, int i) {
  if (i < 2) {
    return i == 0 ? "on" : "off";
  }
  return s.third.value_or(protocol::TriThird::auto_) == protocol::TriThird::inherit ? "inherit" : "auto";
}
const char* tri_label(const Setting& s, int i) {
  if (i < 2) {
    return i == 0 ? "On" : "Off";
  }
  return s.third.value_or(protocol::TriThird::auto_) == protocol::TriThird::inherit ? "Inherit" : "Auto";
}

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

// ---- A choice's segments (D380, D421), as the browser's flex row lays them: in a row while their needs fit it, each
// its own need and an equal part of what is left; those that do not fit go to a row of their own below. The rectangles
// from the control's top left corner.
std::vector<Rect> place_segments(const std::vector<float>& need, float width, float row_h) {
  std::vector<Rect> out;
  float y = 0;
  for (std::size_t first = 0; first < need.size();) {
    std::size_t end = first;
    for (float taken = 0; end < need.size() && (end == first || taken + need[end] <= width + 0.5f); ++end) {
      taken += need[end];
    }
    float taken = 0;
    for (std::size_t i = first; i < end; ++i) {
      taken += std::min(need[i], width);
    }
    const float more = std::max(0.0f, width - taken) / static_cast<float>(end - first);
    float x = 0;
    for (std::size_t i = first; i < end; ++i) {
      const float one = std::min(need[i], width) + more;
      const float left = std::round(x);
      x += one;
      out.push_back(Rect{left, y, std::round(x) - left, row_h});  // to where the next begins, and never past the control
    }
    y += row_h;
    first = end;
  }
  return out;
}

// ---- Pad mode's key hints (§3.8, §5.4, D242). The keyboard's hints are the one source of the words: each "keys
// label" entry, four spaces apart, is drawn in pad mode with the pad's button for its keys, as the host maps them.

enum class PadGlyph : std::uint8_t { none, a, b, x, y, dpad_lr, dpad_ud, dpad_right, dpad_down };

struct HintPart {
  PadGlyph button = PadGlyph::none;
  std::string_view keys;  // the keyboard's keys, drawn as they are when no button stands for them
  std::string_view label;
};

// The button the menu maps to a hint's keys (the host's pad_inputs): A for Enter, B for Esc, X for R, the D-pad for the
// arrows. `dropped` for keys a pad has no button for (Shift+← →, Ctrl+V, Backspace): pad mode leaves those hints out.
PadGlyph pad_button_of(std::string_view keys, bool& dropped) noexcept {
  dropped = false;
  if (keys == "Esc") {
    return PadGlyph::b;
  }
  if (keys == "Enter") {
    return PadGlyph::a;
  }
  if (keys == "R") {
    return PadGlyph::x;
  }
  if (keys == "← →") {
    return PadGlyph::dpad_lr;
  }
  if (keys == "↑ ↓") {
    return PadGlyph::dpad_ud;
  }
  if (keys == "→") {
    return PadGlyph::dpad_right;
  }
  if (keys == "↓") {
    return PadGlyph::dpad_down;
  }
  dropped = keys == "Shift+← →" || keys == "Ctrl+V" || keys == "Backspace";
  return PadGlyph::none;
}

// A hints line's parts; an entry with no two spaces in it is words alone ("Not available now"). For a pad, the hints it
// has no button for are left out.
std::vector<HintPart> hint_parts(std::string_view hints, bool pad) {
  std::vector<HintPart> parts;
  while (!hints.empty()) {
    const std::size_t end = hints.find("    ");
    const std::string_view entry = hints.substr(0, end);
    hints = end == std::string_view::npos ? std::string_view() : hints.substr(end + 4);
    HintPart part;
    const std::size_t gap = entry.find("  ");
    if (gap == std::string_view::npos) {
      part.label = entry;
    } else {
      part.keys = entry.substr(0, gap);
      part.label = entry.substr(gap + 2);
      bool dropped = false;
      part.button = pad ? pad_button_of(part.keys, dropped) : PadGlyph::none;
      if (dropped) {
        continue;
      }
    }
    parts.push_back(part);
  }
  return parts;
}

std::string_view letter_of(PadGlyph button) noexcept {
  switch (button) {
    case PadGlyph::a: return "A";
    case PadGlyph::b: return "B";
    case PadGlyph::x: return "X";
    case PadGlyph::y: return "Y";
    default: return {};
  }
}

std::string_view dpad_words(PadGlyph button) noexcept {
  switch (button) {
    case PadGlyph::dpad_lr: return "D-pad ← →";
    case PadGlyph::dpad_ud: return "D-pad ↑ ↓";
    case PadGlyph::dpad_right: return "D-pad →";
    case PadGlyph::dpad_down: return "D-pad ↓";
    default: return {};
  }
}

// The words pad mode's footer stands for, as the tests and the dump read it: "A  Toggle    X  Reset    B  Back".
std::string pad_words(std::string_view hints) {
  std::string out;
  for (const HintPart& part : hint_parts(hints, true)) {
    out += out.empty() ? "" : "    ";
    const std::string_view name = !letter_of(part.button).empty() ? letter_of(part.button)
                                  : !dpad_words(part.button).empty() ? dpad_words(part.button)
                                                                     : part.keys;
    if (!name.empty()) {
      out.append(name).append("  ");
    }
    out.append(part.label);
  }
  return out;
}

// A face button (§3.8): a diamond of four dots, the button's own filled, the others rings.
void face_button(Cursor& c, Rect r, PadGlyph button) {
  const float d = std::max(3.0f, std::round(r.w * 0.36f));
  const float ring = std::max(1.0f, std::round(c.s));
  const float cx = std::round(r.x + r.w / 2 - d / 2);
  const float cy = std::round(r.y + r.h / 2 - d / 2);
  const struct {
    PadGlyph button;
    float x, y;
  } dots[] = {{PadGlyph::y, cx, r.y}, {PadGlyph::b, r.right() - d, cy}, {PadGlyph::a, cx, r.bottom() - d},
              {PadGlyph::x, r.x, cy}};
  for (const auto& dot : dots) {
    const Rect at{dot.x, dot.y, d, d};
    if (dot.button == button) {
      c.circle(at, Colour::ink_hi);
    } else {
      c.stroke(at, Colour::ink_faint, ring, d / 2);
    }
  }
}

// The D-pad: a cross, dim, with the arms of the hint's directions marked.
void dpad(Cursor& c, Rect r, PadGlyph button) {
  const float t = std::floor(r.w / 3);  // within the glyph's square
  const float corner = std::max(1.0f, std::round(c.s));
  c.fill(Rect{r.x, r.y + t, 3 * t, t}, Colour::ink_faint, corner, 110);
  c.fill(Rect{r.x + t, r.y, t, 3 * t}, Colour::ink_faint, corner, 110);
  const auto arm = [&](float x, float y) { c.fill(Rect{x, y, t, t}, Colour::ink_hi, corner); };
  if (button == PadGlyph::dpad_lr) {
    arm(r.x, r.y + t);
  }
  if (button == PadGlyph::dpad_lr || button == PadGlyph::dpad_right) {
    arm(r.x + 2 * t, r.y + t);
  }
  if (button == PadGlyph::dpad_ud) {
    arm(r.x + t, r.y);
  }
  if (button == PadGlyph::dpad_ud || button == PadGlyph::dpad_down) {
    arm(r.x + t, r.y + 2 * t);
  }
}

// The arrow a key's name starts with at `at` (← ↑ → ↓, U+2190 to U+2193, three bytes in UTF-8), or none.
std::optional<Facing> arrow_at(std::string_view keys, std::size_t at) noexcept {
  if (at + 3 > keys.size() || keys[at] != '\xE2' || keys[at + 1] != '\x86') {
    return std::nullopt;
  }
  switch (keys[at + 2]) {
    case '\x90': return Facing::left;
    case '\x91': return Facing::up;
    case '\x92': return Facing::right;
    case '\x93': return Facing::down;
    default: return std::nullopt;
  }
}

// A drawn arrow's shaft, as thick as the mono face's strokes about.
float arrow_shaft(float s) noexcept { return std::max(1.0f, std::round(1.5f * s)); }

// A drawn arrow's box (D247): 12 by 10 at a scale of 1 for ← and →, 10 by 12 for ↑ and ↓; its breadth a pixel more
// where that centres the shaft on the head's point.
Rect arrow_box(Facing facing, float s) noexcept {
  const float along = std::round(12 * s);
  float across = std::round(10 * s);
  if (std::fmod(across - arrow_shaft(s), 2.0f) != 0) {
    across += 1;
  }
  return facing == Facing::left || facing == Facing::right ? Rect{0, 0, along, across} : Rect{0, 0, across, along};
}

// An arrow (D247): a shaft and a head, the head as long as half the box is broad, its point a right angle.
void arrow(Cursor& c, Rect r, Facing facing, Colour ink) {
  const bool flat = facing == Facing::left || facing == Facing::right;
  const float broad = flat ? r.h : r.w;
  const float head = std::round(broad / 2);
  const float t = arrow_shaft(c.s);
  const float mid = std::round((broad - t) / 2);
  const float shaft = (flat ? r.w : r.h) - head + 1;  // into the head by a pixel, so no seam shows between them
  switch (facing) {
    case Facing::right:
      c.fill(Rect{r.x, r.y + mid, shaft, t}, ink);
      c.triangle(Rect{r.right() - head, r.y, head, r.h}, facing, ink);
      break;
    case Facing::left:
      c.fill(Rect{r.x + head - 1, r.y + mid, shaft, t}, ink);
      c.triangle(Rect{r.x, r.y, head, r.h}, facing, ink);
      break;
    case Facing::down:
      c.fill(Rect{r.x + mid, r.y, t, shaft}, ink);
      c.triangle(Rect{r.x, r.bottom() - head, r.w, head}, facing, ink);
      break;
    case Facing::up:
      c.fill(Rect{r.x + mid, r.y + head - 1, t, shaft}, ink);
      c.triangle(Rect{r.x, r.y, r.w, head}, facing, ink);
      break;
  }
}

// The keys' names as a cap draws them (D247): runs of text in the mono face, and each arrow drawn in its box. Calls
// `run(text, x)` and `drawn(facing, x)` from `x` left to right, if given; answers the width.
template <typename Run, typename Drawn>
float key_names(Cursor& c, std::string_view keys, float x, Run&& run, Drawn&& drawn) {
  const float x0 = x;
  const float join = std::round(2 * c.s);  // between an arrow and text with no space between them ("Shift+←")
  std::size_t from = 0;
  bool after_arrow = false;
  for (std::size_t i = 0; i <= keys.size(); ++i) {
    const std::optional<Facing> facing = i < keys.size() ? arrow_at(keys, i) : std::nullopt;
    if (!facing && i < keys.size()) {
      continue;
    }
    if (i > from) {
      const std::string_view text = keys.substr(from, i - from);
      x += after_arrow && text.front() != ' ' ? join : 0.0f;
      run(text, x);
      x += c.width(text, TypeRole::num);
      after_arrow = false;
    }
    if (facing) {
      x += i > from && keys[i - 1] != ' ' ? join : 0.0f;
      after_arrow = true;
      drawn(*facing, x);
      x += arrow_box(*facing, c.s).w;
      i += 2;
      from = i + 1;
    }
  }
  return x - x0;
}

float key_names_width(Cursor& c, std::string_view keys) {
  return key_names(c, keys, 0, [](std::string_view, float) {}, [](Facing, float) {});
}

// A key cap (§3.8, D246): the keys' names in the mono face, its arrows drawn (D247), on ground.well in an edge border
// with the control's radius, `h` high from `y`; answers its width.
float key_cap(Cursor& c, std::string_view keys, float x, float y, float h) {
  const float s = c.s;
  const float pad = std::round(6 * s);
  const float w = key_names_width(c, keys) + 2 * pad;
  const Rect cap{x, y, w, h};
  const float radius = std::round(tokens::radius::control * s);
  c.fill(cap, Colour::ground_well, radius);
  c.stroke(cap, Colour::edge, std::max(1.0f, std::round(tokens::kGrace.size.edge_width * s)), radius);
  const float ty = y + std::round((h - line_height(TypeRole::num, s)) / 2);
  key_names(
      c, keys, x + pad, [&](std::string_view text, float at) { c.text(text, TypeRole::num, at, ty, w, Colour::ink_body); },
      [&](Facing facing, float at) {
        Rect box = arrow_box(facing, s);
        box.x = at;
        box.y = y + std::round((h - box.h) / 2);
        arrow(c, box, facing, Colour::ink_body);
      });
  return w;
}

// The key hints, left to right from `x` within `max_w`, centred in `height` from `top` (§3.8): each part's keys in a key
// cap, or in pad mode its glyph (and a face button's letter, D242), then its label in the hints' ink; words alone as
// they are. A part that would not fit is left out, with those after it.
void hints_line(Cursor& c, std::string_view hints, bool pad, float x, float top, float height, float max_w) {
  const float s = c.s;
  const float g = std::round(16 * s);
  const float cap_h = std::round(22 * s);
  const float gy = top + std::round((height - g) / 2);
  const float cy = top + std::round((height - cap_h) / 2);
  const float ty = top + std::round((height - line_height(TypeRole::ui_sm, s)) / 2);
  const float right = x + max_w;
  const float gap = std::round(6 * s);
  for (const HintPart& part : hint_parts(hints, pad)) {
    const std::string_view letter = letter_of(part.button);
    const bool cross = !dpad_words(part.button).empty();
    const float lead = !letter.empty() ? g + std::round(3 * s) + c.width(letter, TypeRole::ui_sm) + gap
                       : cross         ? g + gap
                       : !part.keys.empty() ? key_names_width(c, part.keys) + std::round(12 * s) + gap
                                            : 0.0f;
    if (x + lead + c.width(part.label, TypeRole::ui_sm) > right) {
      break;
    }
    if (!letter.empty()) {
      face_button(c, Rect{x, gy, g, g}, part.button);
      c.text(letter, TypeRole::ui_sm, x + g + std::round(3 * s), ty, right - x, Colour::ink_mute);
    } else if (cross) {
      dpad(c, Rect{x, gy, g, g}, part.button);
    } else if (!part.keys.empty()) {
      key_cap(c, part.keys, x, cy, cap_h);
    }
    x += lead;
    x += c.text(part.label, TypeRole::ui_sm, x, ty, right - x, Colour::ink_faint) + std::round(20 * s);
  }
}

// What a page follows (1.36, D429 to D432), checked at registration as the page lint checks it: a family's `of`, on a
// family alone, drawn by blocks and tabs of pages with what it names; a master list's `unscoped`, a plain topic in place
// of a scoped page's family; and a tab's `shown_with`, or a section's (1.37, D443), a state topic a block of the page
// could draw, on a tab or a section that is no setting's home.
template <typename OwnState, typename NameOk>
bool check_follows(const protocol::SpacePages& pages, const OwnState& own_state, const NameOk& name_ok,
                   std::string& why) {
  using protocol::Naming;
  const auto topic_of = [&](std::string_view id) -> const protocol::TopicInfo* {
    const auto at = std::find_if(pages.topics.begin(), pages.topics.end(), [&](const auto& t) { return t.id == id; });
    return at != pages.topics.end() ? &*at : nullptr;
  };
  for (const protocol::TopicInfo& topic : pages.topics) {
    if (topic.of && !topic.family.value_or(false)) {
      why = "topic " + topic.id + " says what names a family's members, and is no family (D429)";
      return false;
    }
  }
  // A family whose members a row, a map or a graph names by itself says nothing of it.
  const auto named_alone = [&](const std::optional<std::string>& id, const std::string& where) {
    const protocol::TopicInfo* topic = id ? topic_of(*id) : nullptr;
    if (topic != nullptr && topic->of) {
      why = where + ": family " + topic->id + " says what names its members, which here are named by a row, a map or a "
            "graph (D429)";
    }
    return topic != nullptr && topic->of;
  };
  for (const protocol::MapInfo& map : pages.maps.value_or(std::vector<protocol::MapInfo>{})) {
    for (const protocol::MapLayer& layer : map.layers.value_or(std::vector<protocol::MapLayer>{})) {
      if (named_alone(layer.family, "map " + map.id) || named_alone(layer.detail_family, "map " + map.id)) {
        return false;
      }
    }
  }
  for (const protocol::GraphInfo& graph : pages.graphs.value_or(std::vector<protocol::GraphInfo>{})) {
    if (named_alone(graph.family, "graph " + graph.id) || named_alone(graph.detail_family, "graph " + graph.id)) {
      return false;
    }
  }
  // Whether a map or a graph on a page chooses the family's member by an item of its own (D307, D361).
  const auto chosen_there = [&](const protocol::Page& page, std::string_view family) {
    const auto named = [](const protocol::PageBlock& block, const char* prop, const std::string& id) {
      return block.props && block.props->is_object() && block.props->contains(prop) && (*block.props)[prop] == id;
    };
    const auto by = [&](const protocol::PageBlock& block) {
      for (const protocol::MapInfo& map : pages.maps.value_or(std::vector<protocol::MapInfo>{})) {
        for (const protocol::MapLayer& layer : map.layers.value_or(std::vector<protocol::MapLayer>{})) {
          if (block.component == protocol::Component::map && named(block, "map", map.id) &&
              layer.detail_family == family) {
            return true;
          }
        }
      }
      for (const protocol::GraphInfo& graph : pages.graphs.value_or(std::vector<protocol::GraphInfo>{})) {
        if (block.component == protocol::Component::graph && named(block, "graph", graph.id) &&
            graph.detail_family == family) {
          return true;
        }
      }
      return false;
    };
    const auto in = [&](const std::vector<protocol::PageSection>& sections) {
      return std::any_of(sections.begin(), sections.end(), [&](const protocol::PageSection& section) {
        return std::any_of(section.blocks.begin(), section.blocks.end(), by) ||
               (section.advanced && std::any_of(section.advanced->begin(), section.advanced->end(), by));
      });
    };
    const auto& tabs = page.tabs;
    return (page.sections && in(*page.sections)) ||
           (tabs && std::any_of(tabs->begin(), tabs->end(), [&](const protocol::PageTab& t) { return in(t.sections); }));
  };
  for (const protocol::Page& page : pages.pages) {
    // Whether what names a family's members is on this page: a list to choose a row in, a scope to follow.
    const auto here = [&](const protocol::TopicInfo* topic, const std::string& where) {
      const bool row = topic != nullptr && topic->of && topic->of != Naming::scope && !page.master;
      const bool scope = topic != nullptr && topic->of && topic->of != Naming::row && !page.scoped.value_or(false);
      if (row || scope) {
        why = where + ": family " + topic->id + (row ? " follows the chosen row, on a page with no master list (D429)"
                                                     : " follows the scope, on a page that is not scoped (D429)");
      }
      return !row && !scope;
    };
    if (page.master) {
      const protocol::PageMaster& m = *page.master;
      const protocol::TopicInfo* list = m.topic ? topic_of(*m.topic) : nullptr;
      const protocol::TopicInfo* detail = topic_of(m.detail);
      if ((list != nullptr && list->of && list->of != Naming::scope) ||
          (detail != nullptr && detail->of == Naming::scope) || !here(detail, page.id)) {
        why = page.id + ": its master list is the scope's member of its family, and its detail follows the chosen row, "
              "alone or with the scope of a scoped page (D429)";
        return false;
      }
      if (m.unscoped && (!page.scoped.value_or(false) || list == nullptr || !list->family.value_or(false) ||
                         !own_state(*m.unscoped))) {
        why = page.id + ": its master list's unscoped is a plain state topic of the space's own, in place of a scoped "
              "page's family while no scope is in view (D431)";
        return false;
      }
    }
    // What a tab or a section is shown with: a state topic, or a member of its body by name, as a block could draw it.
    const auto shown_ok = [&](const protocol::TabShownWith& with, const std::string& where, bool may_be,
                              const std::string& entry) {
      const protocol::TopicInfo* topic = topic_of(with.topic);
      if (topic != nullptr && chosen_there(page, topic->id)) {
        why = where + " is shown with family " + topic->id + ", whose member a map or a graph on the page chooses, not the "
              "page (" + entry + ")";
        return false;
      }
      if (!may_be || topic == nullptr || topic->shape != protocol::TopicShape::state || topic->id == "settings" ||
          topic->id == "space.state" || (topic->family.value_or(false) && !names_member(*topic, page)) ||
          (with.field && !name_ok(*with.field))) {
        why = where + " is shown with a state topic of the space's a block of the page could draw, or a member of it by "
              "name" + (may_be ? "" : ", and is no flow's step") + " (" + entry + ")";
        return false;
      }
      return here(topic, where);
    };
    const auto sections_ok = [&](const std::vector<protocol::PageSection>& sections, bool may_go) {
      for (const protocol::PageSection& section : sections) {
        if (section.shown_with && !shown_ok(*section.shown_with, page.id + ": section " + section.id, true, "D443")) {
          return false;
        }
        for (const auto* blocks : {&section.blocks, section.advanced ? &*section.advanced : nullptr}) {
          for (std::size_t b = 0; blocks != nullptr && b < blocks->size(); ++b) {
            const protocol::PageBlock& block = (*blocks)[b];
            const protocol::TopicInfo* topic = block.topic ? topic_of(*block.topic) : nullptr;
            if (!here(topic, page.id) ||
                (block.row_detail && named_alone(block.row_detail->family, page.id))) {
              return false;
            }
            if (topic != nullptr && topic->of && block.component == protocol::Component::graph &&
                topic->of != Naming::scope) {
              why = page.id + ": a graph draws its scope's member of a family, never the chosen row's (D365, D429)";
              return false;
            }
            if ((may_go || section.shown_with) && block.kind == protocol::BlockKind::settings) {
              why = page.id + ": section " + section.id + " is a setting's home" +
                    (may_go ? " on a tab that may not be shown (D432)" : ", and may not be shown (D443)");
              return false;
            }
          }
        }
      }
      return true;
    };
    if (page.sections && !sections_ok(*page.sections, false)) {
      return false;
    }
    for (const protocol::PageTab& tab : page.tabs.value_or(std::vector<protocol::PageTab>{})) {
      if (tab.shown_with && !shown_ok(*tab.shown_with, page.id + ": tab " + tab.id, !page.flow.has_value(), "D432")) {
        return false;
      }
      if (!sections_ok(tab.sections, tab.shown_with.has_value())) {
        return false;
      }
    }
  }
  return true;
}

// The parts protocol 1.2 adds (G34, D192 to D195), checked at registration as the page lint checks them: a table's row
// actions and row secret, a form block, a text setting's choices from a topic.
bool check_parts(const protocol::SpacePages& pages, const std::vector<protocol::Setting>& settings, std::string& why) {
  const auto declared = [&](const std::string& command) {
    return std::find(pages.commands.begin(), pages.commands.end(), command) != pages.commands.end();
  };
  // A file command is sent only by an upload block (D229): never by an action, a row's, a form or an editor.
  const std::vector<std::string>& files = pages.file_commands.value_or(std::vector<std::string>{});
  const auto is_file = [&](const std::string& command) {
    return std::find(files.begin(), files.end(), command) != files.end();
  };
  // A download command's answer may give the browser a file (1.39, D464): an action's alone, a page's, a section's or a
  // row's. The menu sends it as any other, and the space, told the view, does what suits the game.
  const std::vector<std::string>& downloads = pages.download_commands.value_or(std::vector<std::string>{});
  const auto is_download = [&](const std::string& command) {
    return std::find(downloads.begin(), downloads.end(), command) != downloads.end();
  };
  const auto acts = [&](const std::string& command) { return declared(command) && !is_file(command); };
  const auto usable = [&](const std::string& command) { return acts(command) && !is_download(command); };
  const auto file_sent = [&](const std::string& where, const std::string& command, bool action = false) {
    if (!action && is_download(command)) {
      why = where + command + " is a download command, which only a page's, a section's or a row's action sends";
      return true;
    }
    if (!is_file(command)) {
      return false;
    }
    why = where + command + " is a file command, which only an upload block sends";
    return true;
  };
  // A file command (D226): the space's own, not a settings command, sensitive (never from a paired device). It may be
  // slow since 1.40 (D500): its bytes are the space's once it has polled them, and the wait is for its answer.
  const std::vector<std::string>& sensitive = pages.sensitive_commands.value_or(std::vector<std::string>{});
  const std::vector<std::string>& slow = pages.slow_commands.value_or(std::vector<std::string>{});
  for (const std::string& name : pages.file_commands.value_or(std::vector<std::string>{})) {
    if (!declared(name) || name == "settings.set" || name == "settings.reset" ||
        std::find(sensitive.begin(), sensitive.end(), name) == sensitive.end()) {
      why = "file command " + name + " is a declared command of the space's own, marked sensitive";
      return false;
    }
  }
  for (const std::string& name : downloads) {
    if (!acts(name) || name == "settings.set" || name == "settings.reset" ||
        std::find(sensitive.begin(), sensitive.end(), name) == sensitive.end()) {
      why = "download command " + name + " is a declared command of the space's own, marked sensitive, and takes no "
            "file itself (D464)";
      return false;
    }
  }
  // A filter bar (G43, D250), as the page lint checks it: a part at least; columns, keys and search columns names.
  const auto name_ok = [](const std::string& n) {
    return !n.empty() && n.size() <= 32 &&
           std::all_of(n.begin(), n.end(), [](char ch) { return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_'; });
  };
  const auto bar_ok = [&](const protocol::FilterBar& bar, const std::string& where, bool paged) {
    const bool parts = (bar.filters && !bar.filters->empty()) || (bar.sort && !bar.sort->empty()) || bar.search;
    bool names = true;
    for (const protocol::FilterOption& f : bar.filters.value_or(std::vector<protocol::FilterOption>{})) {
      names = names && name_ok(f.column) && !f.label.empty();
      // Its own choices on rows read a page at a time, one source of them (D254); anywhere else its own choices or
      // none, never a state topic's (D262: the choices word the values the rows hold).
      const int sources = static_cast<int>(f.choices.has_value()) + static_cast<int>(f.choices_from.has_value());
      names = names && (paged ? sources == 1 : !f.choices_from.has_value());
    }
    for (const protocol::SortOption& o : bar.sort.value_or(std::vector<protocol::SortOption>{})) {
      names = names && name_ok(o.key) && !o.label.empty();
    }
    if (bar.search) {
      names = names && !bar.search->columns.empty() && !bar.search->label.empty() &&
              std::all_of(bar.search->columns.begin(), bar.search->columns.end(), name_ok);
    }
    if (!parts || !names) {
      why = where + "a filter bar has a filter, a sort option or a search, each naming its columns, and its filters "
            "their own choices where its rows come a page at a time, and a state topic's nowhere else";
      return false;
    }
    return true;
  };
  // A state topic of the space's own, not a family (the quick switches', the scope's, a page source's changes).
  const auto own_state = [&](const std::string& id) {
    return id != "settings" && id != "space.state" &&
           std::any_of(pages.topics.begin(), pages.topics.end(), [&](const protocol::TopicInfo& t) {
             return t.id == id && t.shape == protocol::TopicShape::state && !t.family.value_or(false);
           });
  };
  // A space's scope and its scoped pages, and rows read a page at a time (G45, D254), as the page lint checks them.
  if (pages.scope && (pages.scope->label.empty() || !own_state(pages.scope->topic) ||
                      (pages.scope->field && !name_ok(*pages.scope->field)))) {
    why = "the space's scope has a label and is on a state topic of its own, not a family";
    return false;
  }
  // What the search finds of the space's own (1.43, D508): a state topic of its own that no page draws, which every view
  // may watch and GraceUI may search.
  if (pages.finds) {
    const auto topic = std::find_if(pages.topics.begin(), pages.topics.end(),
                                    [&](const protocol::TopicInfo& t) { return t.id == pages.finds->topic; });
    const std::function<bool(const Json&)> names_it = [&](const Json& node) {
      if (node.is_object()) {
        return std::any_of(node.begin(), node.end(), names_it);
      }
      return node.is_array() ? std::any_of(node.begin(), node.end(), names_it) : node == Json(pages.finds->topic);
    };
    const bool drawn = std::any_of(pages.pages.begin(), pages.pages.end(), [&](const protocol::Page& page) {
      return names_it(protocol::encode(page));
    });
    if (!own_state(pages.finds->topic) || topic->private_.value_or(false) || topic->pc_only.value_or(false) || drawn ||
        pages.finds->hint.empty()) {
      why = "what the search finds is on a state topic of the space's own, neither a family, private nor on this PC "
            "alone, that no page draws, with words for the empty search (D508)";
      return false;
    }
  }
  const auto source_ok = [&](const protocol::PageSource& src) {
    return usable(src.command) && src.command != "settings.set" && src.command != "settings.reset" &&
           std::find(slow.begin(), slow.end(), src.command) == slow.end() && (!src.changes || own_state(*src.changes));
  };
  for (const protocol::Page& page : pages.pages) {
    if (page.scoped.value_or(false) && !pages.scope) {
      why = page.id + " follows the space's scope, which the space does not declare";
      return false;
    }
    if (page.master && page.master->topic.has_value() == page.master->page.has_value()) {
      why = page.id + ": its master list reads a topic or a page source, one of the two";
      return false;
    }
    if (page.master && page.master->page && !source_ok(*page.master->page)) {
      why = page.id + ": its master list's rows come from a command of the space's own, neither a settings, a file nor "
            "a slow command, and its changes topic is a state topic of its own";
      return false;
    }
    if (page.master && page.master->group &&
        (page.master->page || !name_ok(*page.master->group) || *page.master->group == page.master->key)) {
      why = page.id + ": its master list's group is a member of its rows (a name), not their key, and only of a list "
            "that comes whole (D409)";
      return false;
    }
    if (page.master && page.master->filter_bar &&
        !bar_ok(*page.master->filter_bar, page.id + ": its master list: ", page.master->page.has_value())) {
      return false;
    }
  }
  if (!check_follows(pages, own_state, name_ok, why)) {
    return false;
  }
  // The top bar's Quick switches (G45, D252), as the page lint checks them: a shortcut to a switch or a choice of the
  // space's, by its key alone; or a session switch of the space's own, its command neither a settings, a file nor a slow
  // command, its state a member of a state topic of the space's own, its home a page of the space's.
  for (const protocol::QuickSwitch& q : pages.quick.value_or(std::vector<protocol::QuickSwitch>{})) {
    if (q.key) {
      const auto setting = std::find_if(settings.begin(), settings.end(),
                                        [&](const protocol::Setting& one) { return one.key == *q.key; });
      if (q.id || q.label || q.command || q.state || q.home || setting == settings.end() ||
          (setting->type != protocol::SettingType::bool_ && setting->type != protocol::SettingType::choice)) {
        why = "quick switch " + *q.key + " is a shortcut to a switch or a choice of the space's, by its key alone";
        return false;
      }
      continue;
    }
    const bool session = q.id && q.label && !q.label->empty() && q.command && q.state && q.home &&
                         usable(*q.command) && *q.command != "settings.set" && *q.command != "settings.reset" &&
                         std::find(slow.begin(), slow.end(), *q.command) == slow.end() && own_state(q.state->topic) &&
                         name_ok(q.state->field) &&
                         std::any_of(pages.pages.begin(), pages.pages.end(), [&](const protocol::Page& p) {
                           return p.id == *q.home && !p.browser_only.value_or(false);  // a home in game too (D258)
                         });
    if (!session) {
      why = "quick switch " + q.id.value_or("") + " is a session switch: an id, a label, a command of the space's own "
            "(not a settings, file or slow command), its state a member of a state topic of the space's and its home a "
            "page of the space's";
      return false;
    }
  }
  // A page in the browser alone, shown with a setting, gated, with a ribbon (D258), as the page lint checks them.
  for (const protocol::Page& page : pages.pages) {
    const auto setting = page.shown_with ? std::find_if(settings.begin(), settings.end(),
                                                        [&](const protocol::Setting& one) { return one.key == *page.shown_with; })
                                         : settings.end();
    if (page.shown_with && (setting == settings.end() || setting->type != protocol::SettingType::bool_)) {
      why = page.id + " is shown with a switch of the space's settings";
      return false;
    }
    if (page.gate && (!page.browser_only.value_or(false) || page.gate->words.empty() || page.gate->confirm.empty())) {
      why = page.id + ": a gate is a browser-only page's, with its words and a confirm label";
      return false;
    }
    if (page.ribbon && page.ribbon->empty()) {
      why = page.id + ": its ribbon has words";
      return false;
    }
  }
  // A header switch (D256): a session switch's form, as a quick switch's, drawn in the page's header; never on a
  // section and never destructive. One with words to confirm asks them before it is turned on (1.34, D410).
  for (const protocol::Page& page : pages.pages) {
    for (const protocol::PageAction& a : page.actions.value_or(std::vector<protocol::PageAction>{})) {
      if (a.state && (!usable(a.command) || a.command == "settings.set" || a.command == "settings.reset" ||
                      std::find(slow.begin(), slow.end(), a.command) != slow.end() || !own_state(a.state->topic) ||
                      !name_ok(a.state->field) || a.tone == protocol::ActionTone::destructive ||
                      (a.confirm && a.confirm->empty()))) {
        why = page.id + ": action " + a.id + " is a switch: a command of the space's own (not a settings, file or slow "
              "command), its state a member of a state topic of the space's, not destructive, its confirm with words";
        return false;
      }
    }
    const auto sections = [&](const std::vector<protocol::PageSection>& list) {
      return std::any_of(list.begin(), list.end(), [](const protocol::PageSection& sec) {
        const auto& acts = sec.actions.value_or(std::vector<protocol::PageAction>{});
        return std::any_of(acts.begin(), acts.end(), [](const protocol::PageAction& a) { return a.state.has_value(); });
      });
    };
    bool on_section = sections(page.sections.value_or(std::vector<protocol::PageSection>{}));
    for (const protocol::PageTab& tab : page.tabs.value_or(std::vector<protocol::PageTab>{})) {
      on_section = on_section || sections(tab.sections);
    }
    if (on_section) {
      why = page.id + ": a section's action has a state; a switch is a header action's alone";
      return false;
    }
  }
  // An action that asks for one of a topic's choices first (1.41, D502): its window's OK is its second press, so that it
  // asks nothing else; and the chosen row's id with a page's action (D503).
  const auto choice_ok = [&](const std::string& where, const protocol::PageAction& a, const protocol::Page& page) {
    const bool named = !a.chosen || std::any_of(pages.topics.begin(), pages.topics.end(), [&](const protocol::TopicInfo& t) {
      return t.id == a.chosen->topic && t.shape == protocol::TopicShape::state && t.id != "settings" && t.id != "space.state";
    });
    if ((a.choices_from && (!own_state(*a.choices_from) || a.state || a.confirm || a.opens ||
                            a.tone == protocol::ActionTone::destructive)) ||
        (a.chosen && (!a.choices_from || !named || !name_ok(a.chosen->member)))) {
      why = where + "action " + a.id + " takes a choice from a state topic of the space's own, neither a switch, nor "
            "destructive, nor with a confirm or an opens, its chosen a member of a state topic of the space's (D502)";
      return false;
    }
    if (a.key && (!page.master || a.state || *a.key == "value" || *a.key == "confirm")) {
      why = where + "action " + a.id + "'s key is on a page with a master list, and is neither value nor confirm (D503)";
      return false;
    }
    if (a.place) {
      // Two numbers moved on the screen (1.42, D506): each between two bounds, by a step, and set as any setting is.
      const auto named_setting = [&](const std::string& key) -> const Setting* {
        const auto at = std::find_if(settings.begin(), settings.end(), [&](const Setting& s) { return s.key == key; });
        return at != settings.end() ? &*at : nullptr;
      };
      const auto moves = [&](const std::string& key) {
        const Setting* s = named_setting(key);
        return s != nullptr && (s->type == SettingType::integer || s->type == SettingType::number) && s->min_ && s->max_ &&
               *s->min_ < *s->max_ && s->step.value_or(1.0) > 0;
      };
      const Setting* with = a.place->shown_with ? named_setting(*a.place->shown_with) : nullptr;
      if (a.command != "settings.set" || a.state || a.confirm || a.opens || a.choices_from || a.key ||
          a.tone == protocol::ActionTone::destructive || a.place->x == a.place->y || !moves(a.place->x) ||
          !moves(a.place->y) || (a.place->shown_with && (with == nullptr || with->type != SettingType::bool_))) {
        why = where + "action " + a.id + " moves two numbers of the space's settings with settings.set, each between its "
              "min and max, shown with a switch of its own if any, and does nothing else (D506)";
        return false;
      }
    }
    return true;
  };
  const auto block_ok = [&](const protocol::Page& page, const protocol::PageBlock& block) {
    const std::string where = page.id + ": ";
    const bool table = block.kind == protocol::BlockKind::component && block.component == protocol::Component::table;
    if ((block.row_actions || block.row_secret) && !table) {
      why = where + "row actions and a row secret go on a table";
      return false;
    }
    if (block.page && (!table || block.topic || !source_ok(*block.page))) {
      why = where + "a page source belongs to a table with no topic, its rows from a command of the space's own, "
            "neither a settings, a file nor a slow command, and its changes topic a state topic of its own";
      return false;
    }
    // A stream's bar (D257): its filters and a search over the rows it holds, never a sort (its order is time's).
    const bool stream = block.kind == protocol::BlockKind::component &&
                        (block.component == protocol::Component::log_tail ||
                         block.component == protocol::Component::live_feed);
    if (block.filter_bar && stream && block.filter_bar->sort && !block.filter_bar->sort->empty()) {
      why = where + "a stream's filter bar has filters and a search, and no sort: its rows come in time's order";
      return false;
    }
    if (block.filter_bar && ((!table && !stream) || !bar_ok(*block.filter_bar, where, block.page.has_value()))) {
      why = table || stream ? why : where + "a filter bar goes on a table, a stream or a page's master list";
      return false;
    }
    if (block.kind == protocol::BlockKind::component && block.component == protocol::Component::filter_bar) {
      why = where + "a filter bar is a table's own field, filter_bar, not a block of its own";
      return false;
    }
    std::vector<std::string> ids;
    for (const protocol::RowAction& action : block.row_actions.value_or(std::vector<protocol::RowAction>{})) {
      if (file_sent(where, action.command, !action.capture)) {
        return false;
      }
      if (action.label.empty() || !acts(action.command) ||
          std::find(ids.begin(), ids.end(), action.id) != ids.end()) {
        why = where + "row action " + action.id + " has no label, a command the space does not declare, or a twin";
        return false;
      }
      if (action.tone == protocol::ActionTone::destructive && (!action.confirm || action.confirm->empty())) {
        why = where + "a destructive row action without its confirm text";  // §7.3, D173, D192
        return false;
      }
      if ((action.choices_from && (!own_state(*action.choices_from) || action.capture || action.confirm ||
                                   action.key == "value" || action.tone == protocol::ActionTone::destructive)) ||
          (action.chosen && !action.choices_from)) {
        why = where + "row action " + action.id + " takes a choice from a state topic of the space's own, and neither "
              "captures, nor confirms, nor is destructive, its chosen one of the row's columns (D502)";
        return false;
      }
      if (action.words && (action.capture || action.choices_from || action.confirm || action.key == "value" ||
                           action.tone == protocol::ActionTone::destructive || !name_ok(action.words->member) ||
                           action.words->label.empty() || action.words->max_ == 0 || action.words->max_ > kRowWordsMax)) {
        why = where + "row action " + action.id + " asks for words of 1 to 1000 bytes under a label, from a member of its "
              "row, and nothing else: no capture, choices_from or confirm, and it is not destructive (D511)";
        return false;
      }
      ids.push_back(action.id);
    }
    if (block.row_detail) {
      // What a table's row opens under it (1.33, D400): a family the space declares, by one of the row's columns.
      const bool family = std::any_of(pages.topics.begin(), pages.topics.end(), [&](const protocol::TopicInfo& tp) {
        return tp.id == block.row_detail->family && tp.family.value_or(false);
      });
      if (!table || !family) {
        why = where + "a row's detail goes on a table and is a family the space declares (D400)";
        return false;
      }
    }
    if (block.row_secret && file_sent(where, block.row_secret->command)) {
      return false;
    }
    if (block.row_secret && !usable(block.row_secret->command)) {
      why = where + "a row secret's command is not one the space declares";
      return false;
    }
    const bool form = block.kind == protocol::BlockKind::form;
    const bool upload = block.kind == protocol::BlockKind::upload;
    if (block.key) {
      // The chosen row's id with a form's command or a file (1.40, D499): on a page that has rows to choose, under a name
      // that none of the form's own fields has.
      const auto& fields = block.fields.value_or(std::vector<protocol::FormField>{});
      if ((!form && !upload) || !page.master ||
          std::any_of(fields.begin(), fields.end(), [&](const auto& f) { return f.id == *block.key; })) {
        why = where + "key belongs to a form or an upload block on a page with a master list, and is no field's id (D499)";
        return false;
      }
    }
    if (block.file_name && (!upload || block.file_name == block.key)) {
      why = where + "file_name belongs to an upload block, and is not its key (D504)";
      return false;
    }
    if (block.several && !upload) {
      why = where + "several belongs to an upload block (D499)";
      return false;
    }
    if (upload) {
      // An upload block (D226): one file command of the space's, sensitive, with its button's label; nothing else.
      if (!block.command || std::find(files.begin(), files.end(), *block.command) == files.end() || !block.submit ||
          block.submit->empty() || block.fields || block.keys || block.component || block.topic || block.props ||
          block.editor) {
        why = where + "an upload block has a file command of the space's and a submit label, and nothing else";
        return false;
      }
      return true;
    }
    if (block.accept) {
      why = where + "accept belongs to an upload block";
      return false;
    }
    if (block.editor) {
      const protocol::EditorBlock& ed = *block.editor;
      for (const std::optional<std::string>& name : {std::optional<std::string>(ed.save), ed.check, ed.reset, ed.restore,
                                                     ed.draft}) {
        if (name && file_sent(where, *name)) {
          return false;
        }
      }
    }
    // A document (G44, D251): a family the space declares, on a page with a master list, and nothing else.
    if (block.kind == protocol::BlockKind::document) {
      const bool family = block.topic && std::any_of(pages.topics.begin(), pages.topics.end(), [&](const auto& tp) {
        return tp.id == *block.topic && tp.family.value_or(false);
      });
      if (!family || !page.master || block.keys || block.component || block.props || block.row_actions ||
          block.row_secret || block.editor || block.command || block.fields || block.submit || block.filter_bar ||
          block.row_detail) {
        why = where + "a document block draws a family on a page with a master list, and has nothing else";
        return false;
      }
      return true;
    }
    // A report preview's switches send its command (D251): the space's own, not a file command.
    const bool preview = block.kind == protocol::BlockKind::component &&
                         block.component == protocol::Component::report_preview;
    if (block.share) {
      // A report preview's Copy and Save (D263): one or both; its Save the space's own command, sensitive (never from a
      // paired device, D221) and not a file command.
      const protocol::ReportShare& share = *block.share;
      const bool save_ok = !share.save || (usable(*share.save) && share.save->rfind("settings.", 0) != 0 &&
                                           std::find(sensitive.begin(), sensitive.end(), *share.save) != sensitive.end());
      const bool family = block.topic && std::any_of(pages.topics.begin(), pages.topics.end(), [&](const protocol::TopicInfo& t) {
        return t.id == *block.topic && t.family.value_or(false);
      });
      if (!preview || (!share.copy.value_or(false) && !share.save) || !save_ok || family) {
        why = where + "a report preview's share offers Copy, Save or both, its Save a sensitive command of the "
              "space's own and not a file command, on a topic of its own and not a family (D263)";
        return false;
      }
    }
    if (preview && block.command) {
      if (block.fields || block.submit || !usable(*block.command)) {
        why = where + "a report preview's command is one the space declares, and not a file command";
        return false;
      }
      return true;
    }
    if (form != (block.command.has_value() || block.fields.has_value() || block.submit.has_value())) {
      why = where + "a form block, and only a form block, has a command, fields and a submit label";
      return false;
    }
    if (form && block.command && file_sent(where, *block.command)) {
      return false;
    }
    if (form) {
      const std::vector<protocol::FormField>& fields = block.fields.value_or(std::vector<protocol::FormField>{});
      if (!block.command || !usable(*block.command) || fields.empty() || !block.submit || block.submit->empty() ||
          block.keys || block.component || block.topic) {
        why = where + "a form block has a declared command, one to four fields and a submit label, and nothing else";
        return false;
      }
      std::vector<std::string> names;
      for (const protocol::FormField& field : fields) {
        const std::uint32_t most = field.prose.value_or(false) ? 2000 : 200;  // a prose field's several lines (D251)
        if (field.label.empty() || field.max_ < 1 || field.max_ > most ||
            std::find(names.begin(), names.end(), field.id) != names.end()) {
          why = where + "form field " + field.id + " has no label, a twin, or a max outside 1 to " + std::to_string(most);
          return false;
        }
        names.push_back(field.id);
      }
    }
    return true;
  };
  for (const protocol::Page& page : pages.pages) {
    for (const protocol::PageAction& action : page.actions.value_or(std::vector<protocol::PageAction>{})) {
      if (file_sent(page.id + ": ", action.command, !action.state) || !choice_ok(page.id + ": ", action, page)) {
        return false;
      }
    }
    std::vector<const protocol::PageSection*> sections;
    if (page.sections) {
      for (const protocol::PageSection& section : *page.sections) {
        sections.push_back(&section);
      }
    }
    if (page.tabs) {
      for (const protocol::PageTab& tab : *page.tabs) {
        for (const protocol::PageSection& section : tab.sections) {
          sections.push_back(&section);
        }
      }
    }
    for (const protocol::PageSection* section : sections) {
      // A section's own actions and status (D202), held as header actions and components are.
      std::vector<std::string> action_ids;
      for (const protocol::PageAction& action : section->actions.value_or(std::vector<protocol::PageAction>{})) {
        if (file_sent(page.id + ": ", action.command, true)) {
          return false;
        }
        if (action.label.empty() || !acts(action.command) ||
            std::find(action_ids.begin(), action_ids.end(), action.id) != action_ids.end()) {
          why = page.id + ": section " + section->id + "'s action " + action.id +
                " has no label, a command the space does not declare, or a twin";
          return false;
        }
        if (action.tone == protocol::ActionTone::destructive && (!action.confirm || action.confirm->empty())) {
          why = page.id + ": a destructive section action without its confirm text";
          return false;
        }
        if (!choice_ok(page.id + ": section " + section->id + ": ", action, page)) {
          return false;
        }
        action_ids.push_back(action.id);
      }
      if (section->chip && section->chip->empty()) {
        why = page.id + ": section " + section->id + "'s chip is empty";
        return false;
      }
      if (section->status) {
        const std::string& topic = section->status->topic;
        const auto found = std::find_if(pages.topics.begin(), pages.topics.end(),
                                        [&](const protocol::TopicInfo& t) { return t.id == topic; });
        if (found == pages.topics.end() || found->shape != protocol::TopicShape::state || topic == "settings" ||
            topic == "space.state") {
          why = page.id + ": section " + section->id + "'s status names no state topic of the space's own";
          return false;
        }
      }
      for (const protocol::PageBlock& block : section->blocks) {
        if (!block_ok(page, block)) {
          return false;
        }
      }
      for (const protocol::PageBlock& block : section->advanced.value_or(std::vector<protocol::PageBlock>{})) {
        if (!block_ok(page, block)) {
          return false;
        }
      }
    }
  }
  for (const protocol::Setting& setting : settings) {
    if (!setting.choices_from) {
      continue;
    }
    const std::string& topic = *setting.choices_from;
    const auto found = std::find_if(pages.topics.begin(), pages.topics.end(),
                                    [&](const protocol::TopicInfo& t) { return t.id == topic; });
    if (setting.type != protocol::SettingType::text || setting.choices || found == pages.topics.end() ||
        found->shape != protocol::TopicShape::state || topic == "settings" || topic == "space.state") {
      why = setting.key + ": choices_from is on a text setting, naming a state topic of the space's own (D193)";
      return false;
    }
  }
  // This PC alone (D264), as the page lint checks it: a pc_only topic drawn on pc_only pages alone, never on a page,
  // the scope or a quick switch a paired device sees; a setting homed on a pc_only page sensitive.
  std::set<std::string, std::less<>> pc_topics;
  std::set<std::string, std::less<>> pc_pages;
  for (const protocol::TopicInfo& t : pages.topics) {
    if (t.pc_only.value_or(false)) {
      pc_topics.insert(t.id);
    }
  }
  for (const protocol::Page& page : pages.pages) {
    if (page.pc_only.value_or(false)) {
      pc_pages.insert(page.id);
    }
  }
  // Whether a part of page data names a pc_only topic: as a "topic" or "changes" id, or a "choices_from" id or topic.
  const std::function<bool(const Json&)> names_pc = [&](const Json& node) {
    if (node.is_object()) {
      for (const auto& [key, value] : node.items()) {
        if ((key == "topic" || key == "changes" || key == "choices_from" || key == "unscoped") && value.is_string() &&
            pc_topics.contains(value.get_ref<const std::string&>())) {
          return true;
        }
        if (names_pc(value)) {
          return true;
        }
      }
    } else if (node.is_array()) {
      return std::any_of(node.begin(), node.end(), names_pc);
    }
    return false;
  };
  if (!pc_topics.empty()) {
    for (const protocol::Page& page : pages.pages) {
      if (!page.pc_only.value_or(false) && names_pc(protocol::encode(page))) {
        why = page.id + " draws a topic on this PC alone: such a topic is drawn on pc_only pages alone (D264)";
        return false;
      }
    }
    if ((pages.scope && names_pc(protocol::encode(*pages.scope))) ||
        (pages.quick && std::any_of(pages.quick->begin(), pages.quick->end(),
                                    [&](const protocol::QuickSwitch& q) { return names_pc(protocol::encode(q)); }))) {
      why = "the top bar names a topic on this PC alone, which a paired device sees (D264)";
      return false;
    }
  }
  // A setting homed on a pc_only page is shown on no page, and by no quick switch, a paired device sees.
  std::set<std::string, std::less<>> pc_keys;
  for (const protocol::Setting& setting : settings) {
    if (pc_pages.contains(setting.home)) {
      pc_keys.insert(setting.key);
    }
  }
  const std::function<bool(const Json&)> shows_pc = [&](const Json& node) {
    if (node.is_object()) {
      for (const auto& [key, value] : node.items()) {
        if (key == "keys" && value.is_array() &&
            std::any_of(value.begin(), value.end(), [&](const Json& k) {
              return k.is_string() && pc_keys.contains(k.get_ref<const std::string&>());
            })) {
          return true;
        }
        if (shows_pc(value)) {
          return true;
        }
      }
    } else if (node.is_array()) {
      return std::any_of(node.begin(), node.end(), shows_pc);
    }
    return false;
  };
  if (!pc_keys.empty() || !pc_pages.empty()) {
    for (const protocol::Page& page : pages.pages) {
      if (!page.pc_only.value_or(false) && shows_pc(protocol::encode(page))) {
        why = page.id + " shows a setting that lives on a pc_only page a paired device never sees (D264)";
        return false;
      }
    }
    for (const protocol::QuickSwitch& q : pages.quick.value_or(std::vector<protocol::QuickSwitch>{})) {
      if ((q.key && pc_keys.contains(*q.key)) || (q.home && pc_pages.contains(*q.home))) {
        why = "a quick switch is a pc_only page's, which a paired device's top bar would show (D264)";
        return false;
      }
    }
  }
  for (const protocol::Setting& setting : settings) {
    const bool pc_home = pc_pages.contains(setting.home);
    if (setting.choices_from && pc_topics.contains(*setting.choices_from) && !pc_home) {
      why = setting.key + " takes its choices from a topic on this PC alone, on a page a paired device sees (D264)";
      return false;
    }
    if (pc_home && !setting.sensitive.value_or(false) && setting.type != protocol::SettingType::secret) {
      why = setting.key + " lives on a pc_only page: it is sensitive too, so that no paired device changes it (D264)";
      return false;
    }
  }
  return true;
}

}  // namespace

// ---- Loading and focus.

bool PageView::load(const protocol::SpacePages& pages, const protocol::SettingsDescription& settings, std::string& why) {
  hits_.clear();
  row_families_.clear();
  pages_ = std::make_shared<const protocol::SpacePages>(pages);
  settings_ = settings.settings;
  by_key_.clear();
  for (std::size_t i = 0; i < settings_.size(); ++i) {
    by_key_.emplace(settings_[i].key, i);
  }
  if (pages_->pages.empty()) {
    why = "the space has no page";
    return false;
  }
  for (const protocol::Page& page : pages_->pages) {
    const auto check_sections = [&](const std::vector<protocol::PageSection>& list) {
      for (const protocol::PageSection& section : list) {
        if (section.collapsed.value_or(false)) {
          collapsed_.insert(page.id + "/" + section.id);
        }
        for (const auto* blocks : {&section.blocks, section.advanced ? &*section.advanced : nullptr}) {
          if (blocks == nullptr) {
            continue;
          }
          for (const protocol::PageBlock& block : *blocks) {
            if (block.row_detail && std::find(row_families_.begin(), row_families_.end(), block.row_detail->family) ==
                                        row_families_.end()) {
              row_families_.push_back(block.row_detail->family);
            }
            for (const std::string& key : block.keys.value_or(std::vector<std::string>{})) {
              if (by_key_.find(key) == by_key_.end()) {
                why = page.id + " names " + key + ", which is not a setting of the space";
                return false;
              }
            }
          }
        }
      }
      return true;
    };
    if (page.sections && !check_sections(*page.sections)) {
      return false;
    }
    for (const protocol::PageTab& tab : page.tabs.value_or(std::vector<protocol::PageTab>{})) {
      if (!check_sections(tab.sections)) {
        return false;
      }
    }
  }
  // The rail's foot (D248): its categories after every other, so that the order given is the order drawn.
  const std::string* foot = nullptr;
  for (const protocol::Category& category : pages_->categories) {
    if (category.foot.value_or(false)) {
      foot = &category.id;
    } else if (foot != nullptr) {
      why = "category " + category.id + " follows " + *foot + ", at the rail's foot; the foot's categories come last";
      return false;
    }
  }
  if (!check_parts(*pages_, settings_, why)) {
    return false;
  }
  page_ = 0;
  tab_ = tab_wanted_ = 0;
  scope_ = Scope::page;
  rebuild();
  focus_first_control();
  return true;
}

void PageView::set_changed(const std::vector<std::string>& keys) {
  changed_.clear();
  changed_.insert(keys.begin(), keys.end());
  changed_known_ = true;
}

void PageView::set_inherited(const std::vector<protocol::InheritedValue>& inherited) {
  inherited_.clear();
  for (const protocol::InheritedValue& one : inherited) {
    inherited_[one.key] = one;
  }
}

void PageView::set_values(const Json& values) {
  if (values.is_object()) {
    for (auto it = values.begin(); it != values.end(); ++it) {
      if (const auto chosen = changes_.find(it.key()); chosen != changes_.end()) {
        if (chosen->second.waiting > 0) {
          chosen->second.stored = it.value();  // of an earlier choice, or another's: the player's newest stays shown (D440)
          continue;
        }
        changes_.erase(chosen);
      }
      values_[it.key()] = it.value();
    }
  }
  follow_values();
}

// A page shown with a setting comes and goes with it (D258).
void PageView::follow_values() {
  if (std::any_of(pages_->pages.begin(), pages_->pages.end(), [](const protocol::Page& p) { return p.shown_with.has_value(); })) {
    leave_absent_page();
    rebuild();
  }
}

namespace {

// "0.6" as (0, 6); false for anything else.
bool parse_increment(std::string_view text, std::pair<unsigned, unsigned>& out) {
  const std::size_t dot = text.find('.');
  if (dot == std::string_view::npos || dot == 0 || dot + 1 >= text.size() || text.size() > 16) {
    return false;
  }
  unsigned parts[2] = {0, 0};
  for (int part = 0; part < 2; ++part) {
    const std::string_view digits = part == 0 ? text.substr(0, dot) : text.substr(dot + 1);
    for (const char ch : digits) {
      if (ch < '0' || ch > '9') {
        return false;
      }
      parts[part] = parts[part] * 10 + static_cast<unsigned>(ch - '0');
    }
  }
  out = {parts[0], parts[1]};
  return true;
}

}  // namespace

void PageView::set_increment(std::string_view increment) {
  absent_.clear();
  std::pair<unsigned, unsigned> running{};
  if (parse_increment(increment, running)) {
    for (const protocol::Page& page : pages_->pages) {
      std::pair<unsigned, unsigned> ships{};
      if (page.increment && parse_increment(*page.increment, ships) && ships > running) {
        absent_.insert(page.id);
      }
    }
  }
  leave_absent_page();
  rebuild();
}

bool PageView::present(std::string_view page_id) const {
  if (absent_.find(page_id) != absent_.end()) {
    return false;  // of a later increment (D173)
  }
  // In the browser alone, or shown with a switch that is off (D258): absent in game, from the rail, search and Related.
  for (const protocol::Page& page : pages_->pages) {
    if (page.id != page_id) {
      continue;
    }
    if (page.browser_only.value_or(false)) {
      return false;
    }
    if (page.shown_with) {
      const auto value = values_.find(*page.shown_with);
      return value != values_.end() && *value == true;
    }
    return true;
  }
  return true;
}

// The page a Related link leads to: one of this space's by its id, another space's by "<space>/<page>" (D497), and none
// where the menu does not have it, which is then not offered (invariant 2), as in the browser.
PageView::LinkTo PageView::link_to(std::string_view link) const {
  const std::size_t slash = link.rfind('/');
  const std::string_view space = slash == std::string_view::npos ? std::string_view{} : link.substr(0, slash);
  const std::string_view id = slash == std::string_view::npos ? link : link.substr(slash + 1);
  const PageView* view = space.empty() || space == pages_->space ? this : nullptr;
  for (std::size_t i = 0; view == nullptr && i < search_others_.size(); ++i) {
    view = search_others_[i].id == space ? search_others_[i].view : nullptr;
  }
  if (view == nullptr || !view->present(id)) {
    return {};
  }
  const auto& pages = view->pages_->pages;
  const auto to = std::find_if(pages.begin(), pages.end(), [&](const protocol::Page& p) { return p.id == id; });
  return to == pages.end() ? LinkTo{} : LinkTo{&*to, view == this ? std::string_view{} : space};
}

bool PageView::has_page(std::string_view page_id) const {
  return std::any_of(pages_->pages.begin(), pages_->pages.end(),
                     [&](const protocol::Page& page) { return page.id == page_id; });
}

std::vector<std::string> PageView::page_ids() const {
  std::vector<std::string> out;
  out.reserve(pages_->pages.size());
  for (const protocol::Page& page : pages_->pages) {
    out.push_back(page.id);
  }
  return out;
}

void PageView::leave_absent_page() {
  if (!pages_->pages.empty() && !present(pages_->pages[page_].id)) {
    for (std::size_t p = 0; p < pages_->pages.size(); ++p) {
      if (present(pages_->pages[p].id)) {
        page_ = p;  // the open page has gone: the first present one
        tab_ = tab_wanted_ = 0;
        page_focus_ = 0;
        break;
      }
    }
  }
}

bool PageView::open(std::string_view page_id) {
  for (std::size_t i = 0; i < pages_->pages.size(); ++i) {
    if (pages_->pages[i].id == page_id && present(page_id)) {
      map_focus_pending_ = false;  // a page key's landing is for the page it opened (D306)
      release_held();  // what the last page held is applied (D252)
      quick_open_ = false;
      paged_.clear();  // nothing a page answered is kept past leaving it (D254)
  drawer_open_.clear();  // nor an open row drawer (D256)
      page_ = i;
      arrive();
      page_focus_ = 0;
      scroll_ = 0;
      confirming_.clear();
      rebuild();
      focus_first_control();
      await_picture();
      focus_master_on_open();
      settle_expected();
      follow_master();  // a master list's first row, chosen once the list has one (D215)
      await_tab();
      return true;
    }
  }
  return false;
}

std::string_view PageView::page() const noexcept {
  return pages_->pages.empty() ? std::string_view() : std::string_view(pages_->pages[page_].id);
}

std::string_view PageView::tab() const noexcept {
  const auto* tabs = !pages_->pages.empty() && pages_->pages[page_].tabs ? &*pages_->pages[page_].tabs : nullptr;
  return tabs != nullptr && tab_ < tabs->size() ? std::string_view((*tabs)[tab_].id) : std::string_view();
}

bool PageView::tab_there(std::string_view id) const {
  const protocol::Page& page = current();
  for (std::size_t t = 0; page.tabs && t < page.tabs->size(); ++t) {
    if ((*page.tabs)[t].id == id) {
      return tab_shows(t);
    }
  }
  return false;
}

const std::vector<protocol::PageSection>& PageView::sections() const {
  const protocol::Page& page = current();
  if (page.tabs && tab_ < page.tabs->size()) {
    return (*page.tabs)[tab_].sections;
  }
  return page.sections ? *page.sections : no_sections_;
}

// Whether what a tab or a section is shown with, read here as `topic`, holds something (D432, D443); nullopt while that
// is on its way: the member itself, waited for until `due`, or the scope that names it.
std::optional<bool> PageView::has_something(const protocol::TabShownWith& with, const std::string& topic,
                                            std::int64_t due) const {
  if (topic.empty()) {
    return scope_due_ != 0 && by_scope(with.topic) ? std::nullopt : std::optional<bool>(false);
  }
  const auto body = topics_.find(topic);
  if (body == topics_.end()) {
    return due != 0 ? std::nullopt : std::optional<bool>(false);  // nothing published of it
  }
  if (!with.field) {
    return holds_something(&body->second);
  }
  const auto member = body->second.is_object() ? body->second.find(*with.field) : body->second.end();
  return member != body->second.end() && holds_something(&*member);
}

// Which of the open page's tabs are there, and the one shown (D432): one shown with a topic, while that holds something,
// as a block of the page's reads it.
void PageView::settle_tabs() {
  const protocol::Page& page = current();
  const std::size_t n = page.tabs ? page.tabs->size() : 0;
  tab_there_.assign(n, true);
  if (tabs_page_ != page.id) {
    tabs_page_ = page.id;
    tabs_were_.clear();
  }
  if (page.flow || n == 0) {
    tabs_wait_.clear();
    tabs_due_ = 0;
    return;  // no tabs, or a flow's steps, which its space moves
  }
  std::vector<std::string> topics(n);
  std::string all;
  bool coming = false;
  for (std::size_t t = 0; t < n; ++t) {
    if (const auto& with = (*page.tabs)[t].shown_with; with) {
      topics[t] = topic_here(with->topic);
      all += topics[t] + "\n";
      coming = coming || (!topics[t].empty() && topics_.find(topics[t]) == topics_.end());
    }
  }
  if (!coming) {
    tabs_wait_.clear();
    tabs_due_ = 0;
  } else if (tabs_wait_ != all) {
    tabs_wait_ = all;
    tabs_due_ = wait_from_now();
  }
  std::vector<bool> unknown(n, false);
  const bool chosen_row = master() == nullptr || !chosen().empty();
  for (std::size_t t = 0; t < n; ++t) {
    const protocol::PageTab& tab = (*page.tabs)[t];
    if (!tab.shown_with) {
      continue;
    }
    const std::optional<bool> here = has_something(*tab.shown_with, topics[t], tabs_due_);
    if (!here) {
      const auto was = tabs_were_.find(tab.id);
      unknown[t] = was == tabs_were_.end();
      tab_there_[t] = was != tabs_were_.end() && was->second;
      continue;
    }
    tab_there_[t] = *here;
    if (chosen_row) {
      tabs_were_[tab.id] = *here;
    }
  }
  // The one wanted, else the first there; none yet if that one, or one before it, may still turn out to be there.
  if (tab_wanted_ < n && (tab_there_[tab_wanted_] || unknown[tab_wanted_])) {
    tab_ = tab_there_[tab_wanted_] ? tab_wanted_ : n;
  } else {
    tab_ = 0;
    while (tab_ < n && !tab_there_[tab_] && !unknown[tab_]) {
      ++tab_;
    }
    tab_ = tab_ < n && unknown[tab_] ? n : tab_;
  }
  if (tab_ == n) {
    tab_there_.assign(n, false);  // and no strip without one of it shown
  }
}

// Which of the shown sections are there (D443): one shown with a topic, as a tab is (D432), in a flow's step too. While
// it is not known of one, the page ends above it for that moment, so that nothing comes in over what is being read.
void PageView::settle_sections() {
  const protocol::Page& page = current();
  const std::vector<protocol::PageSection>& list = sections();
  const std::string at = page.id + "/" + std::string(tab());
  const std::vector<bool> before = at == sections_at_ ? section_there_ : std::vector<bool>();
  if (sections_at_.rfind(page.id + "/", 0) != 0) {
    sections_were_.clear();  // another page's
  }
  sections_at_ = at;
  section_there_.assign(list.size(), true);
  section_went_ = false;
  sections_unknown_ = false;
  std::vector<std::string> topics(list.size());
  std::string all;
  bool coming = false;
  for (std::size_t i = 0; i < list.size(); ++i) {
    if (list[i].shown_with) {
      topics[i] = topic_here(list[i].shown_with->topic);
      all += topics[i] + "\n";
      coming = coming || (!topics[i].empty() && topics_.find(topics[i]) == topics_.end());
    }
  }
  if (!coming) {
    sections_wait_.clear();
    sections_due_ = 0;
  } else if (sections_wait_ != at + "\n" + all) {
    sections_wait_ = at + "\n" + all;
    sections_due_ = wait_from_now();
  }
  const bool chosen_row = master() == nullptr || !chosen().empty();
  for (std::size_t i = 0; i < list.size(); ++i) {
    bool shows = true;
    if (list[i].shown_with) {
      const std::string name = at + "/" + list[i].id;
      const std::optional<bool> here = has_something(*list[i].shown_with, topics[i], sections_due_);
      const auto was = sections_were_.find(name);
      sections_unknown_ = sections_unknown_ || (!here && was == sections_were_.end());
      shows = here.value_or(was != sections_were_.end() && was->second);
      if (here && chosen_row) {
        sections_were_[name] = *here;
      }
    }
    section_there_[i] = shows && !sections_unknown_;
    section_went_ = section_went_ || (i < before.size() && before[i] && !section_there_[i]);
  }
}

// Whether a section of the shown ones is drawn: there (D443), and neither a map's chosen item's detail with none chosen
// yet (D312) nor a sentence there is not (D419).
bool PageView::draws(const protocol::PageSection& section) const {
  return section_there(section) && !map_detail_waiting(section) && !says_nothing(section);
}

bool PageView::section_there(const protocol::PageSection& section) const {
  const std::vector<protocol::PageSection>& list = sections();
  const std::less<const protocol::PageSection*> before;
  if (list.empty() || before(&section, list.data()) || !before(&section, list.data() + list.size())) {
    return true;  // none of the shown ones
  }
  const std::size_t i = static_cast<std::size_t>(&section - list.data());
  return i >= section_there_.size() || section_there_[i];
}

std::size_t PageView::tabs_shown() const {
  return static_cast<std::size_t>(std::count(tab_there_.begin(), tab_there_.end(), true));
}

// A page, or a flow's step, opened before it is known whether its tab (D432) or its first sections (D443) are there: its
// first control once it is, if no key has moved focus since, as a list's first row is (D215).
void PageView::await_tab() {
  tab_focus_pending_ = master() == nullptr && !opens_settled();
}

bool PageView::tab_known() const {
  const protocol::Page& page = current();
  return page.flow || !page.tabs || page.tabs->empty() || tab_shows(tab_);
}

bool PageView::opens_settled() const {
  if (!tab_known()) {
    return false;
  }
  return !sections_unknown_ || (page_focus_ < focus_.size() && in_detail(focus_[page_focus_]) &&
                                focus_[page_focus_].kind != FocusKind::section);
}

void PageView::show_tab(std::size_t t) {
  tab_ = tab_wanted_ = t;
}

// A wait of a page's has ended (D431, D432): its tabs without what has not come, its plain list; focus as set_topic keeps
// it.
void PageView::settle_waited() {
  const std::string was = name_of(Scope::page, page_focus_);
  const std::size_t tab_was = tab_;
  rebuild();
  keep_focus(was, tab_was, false);
  if (master_body() != nullptr) {
    master_changed();  // (a list that is slower than its moment keeps the row chosen for when it comes)
  }
}

// Focus on the element it was on, wherever that now is, or on the one a new row's choice took it from, once the new member
// draws it (D218); as rows come and go (D181, D192), scopes change (D430, D431) and tabs come and go (D432).
void PageView::keep_focus(const std::string& was, std::size_t tab_was, bool scope_moved) {
  if (tab_focus_pending_ && !sections_unknown_ && tab_known()) {
    tab_focus_pending_ = false;
    focus_first_control();  // the page's first control, as an open with its tab there gives, or its picture (D381)
    await_picture();
    return;
  }
  const bool waited = !refocus_name_.empty();
  stands_ill_ = stands_ill_ && waited;
  if (scope_ != Scope::page && !waited) {
    return;  // focus is elsewhere, and nothing of the page's was left to go back to
  }
  if (tab_ != tab_was) {
    confirming_.clear();  // what asked for its second press went with its tab
  }
  const auto land = [&](const std::string& name) {
    for (std::size_t i = 0; i < focus_.size(); ++i) {
      if (name_of(Scope::page, i) == name) {
        page_focus_ = i;
        return true;
      }
    }
    return false;
  };
  const std::string want = waited ? refocus_name_ : was;
  if (land(want)) {
    if (scope_ == Scope::page) {
      refocus_name_.clear();  // (from the top bar it stands until a key: the scope's topics come one by one)
    }
    return;
  }
  const bool row = want.rfind("item:", 0) == 0 && master() != nullptr;
  if (row && waited && master_body() != nullptr) {
    // The list is here, and has not the row focus was on: its first, as the choice is.
    refocus_name_.clear();
    const auto first = std::find_if(focus_.begin(), focus_.end(),
                                    [](const Focus& f) { return f.kind == FocusKind::master_row; });
    page_focus_ = first != focus_.end() ? static_cast<std::size_t>(first - focus_.begin()) : page_focus_;
    return;
  }
  if (scope_moved || tab_ != tab_was || want.rfind("tab:", 0) == 0 || (row && master_body() == nullptr)) {
    refocus_name_ = want;  // it may come back, with the scope's members, its list or its tab: until a key, or another page
  }
  if (section_went_ && want == was) {
    // Its section went (D443): the next stop of the page's own, or the one before; and back in it if it comes back
    // before a key.
    refocus_name_ = want;
    const std::size_t from = std::min(page_focus_, focus_.size());
    const auto own = [&](const Focus& f) { return in_detail(f); };
    const auto next = std::find_if(focus_.begin() + static_cast<std::ptrdiff_t>(from), focus_.end(), own);
    const auto last = std::find_if(focus_.rbegin() + static_cast<std::ptrdiff_t>(focus_.size() - from), focus_.rend(), own);
    if (next != focus_.end()) {
      page_focus_ = static_cast<std::size_t>(next - focus_.begin());
    } else if (last != focus_.rend()) {
      page_focus_ = static_cast<std::size_t>(focus_.rend() - last) - 1;
    } else {
      focus_first_control();
    }
    return;
  }
  if (refocus_name_.empty()) {
    return;  // a row or a control of the page's own went: the one in its place, as ever
  }
  // Meanwhile focus stands somewhere by name, never by a place among stops that come and go: a row that came to that
  // place would be the row chosen.
  if (want == was || stands_ill_ || !land(was)) {
    stands_ill_ = !focus_tab();
  }
}

// A stop of the shown tab's own: past the header, the list and the strip, and before Related.
bool PageView::in_detail(const Focus& f) const {
  switch (f.kind) {
    case FocusKind::action:
    case FocusKind::greyed:
    case FocusKind::master_row:
    case FocusKind::tab:
    case FocusKind::flow:
    case FocusKind::related: return false;
    case FocusKind::filter:
    case FocusKind::paging: return f.block != nullptr;  // a table's, not the list's
    default: return true;
  }
}

// The tab the player's focus is in is the one they chose (D432): another that comes later takes nothing from them.
void PageView::go_into_tab() {
  if (scope_ == Scope::page && page_focus_ < focus_.size() && !current().flow && tab_shows(tab_)) {
    const Focus& f = focus_[page_focus_];
    if (in_detail(f) || (f.kind == FocusKind::tab && f.index == tab_)) {
      tab_wanted_ = tab_;
    }
  }
}

// The tab focus was in, or its name, is gone (D432): focus on the one shown now, in the strip; without a strip on the
// first stop of the one shown; and with none on the list's chosen row, or the page's first control.
bool PageView::focus_tab() {
  const auto at = [&](const auto& is) {
    const auto found = std::find_if(focus_.begin(), focus_.end(), is);
    if (found != focus_.end()) {
      page_focus_ = static_cast<std::size_t>(found - focus_.begin());
    }
    return found != focus_.end();
  };
  const protocol::PageMaster* m = master();
  const std::string row = m != nullptr ? master_name(*m) + "/" + chosen() : std::string();
  if (!at([&](const Focus& f) { return f.kind == FocusKind::tab && f.index == tab_; }) &&
      !at([&](const Focus& f) { return in_detail(f); }) &&
      !at([&](const Focus& f) { return f.kind == FocusKind::master_row && f.id == row; })) {
    focus_first_control();
    return false;
  }
  return true;
}

// The field being typed in is drawn no longer: its tab went (D432), its row (D215), or its page, as a mod's open_page
// does (D375). What was typed is kept already, at each key (edited()), but for a setting's own words and a secret, which
// are sent by Enter alone; the keys are the page's again.
void PageView::let_edit_go() {
  const bool editor = edit_.kind == EditKind::editor_text || edit_.kind == EditKind::editor_notes;
  const FocusKind kind = editor                                 ? FocusKind::editor
                         : edit_.kind == EditKind::form_field    ? FocusKind::form_field
                         : edit_.kind == EditKind::row_secret    ? FocusKind::row_secret
                         : edit_.kind == EditKind::filter_search ? FocusKind::filter
                                                                 : FocusKind::setting;
  if (edit_.kind == EditKind::none || edit_.kind == EditKind::search || edit_.kind == EditKind::choice ||
      edit_.kind == EditKind::words) {
    return;
  }
  const bool drawn = std::any_of(focus_.begin(), focus_.end(), [&](const Focus& f) {
    return (f.kind == kind || (kind == FocusKind::setting && f.kind == FocusKind::shortcut)) &&
           (editor ? f.block == edit_.block && topic_of(*f.block) == edit_.topic : f.id == edit_.id);
  });
  if (!drawn) {
    if (edit_.kind == EditKind::editor_text) {
      drop_empty_item();
    }
    end_edit();
  }
}

const Setting* PageView::setting(std::string_view key) const {
  const auto it = by_key_.find(key);
  return it == by_key_.end() ? nullptr : &settings_[it->second];
}

const Json& PageView::value(std::string_view key) const {
  const auto it = values_.find(key);
  if (it != values_.end()) {
    return *it;
  }
  const Setting* s = setting(key);
  return s != nullptr ? s->default_ : null_;
}

void PageView::set_rail(RailContext context) {
  keep_aim();
  context_ = std::move(context);
  rebuild();
  rail_focus_ = rail_index_of_page();
}

namespace {

// A table body's switch column (D181): {command, key, on, off}; null if it has none, or one not whole.
const Json* switch_of(const Json& column) {
  const auto found = column.find("switch");
  if (found == column.end() || !found->is_object()) {
    return nullptr;
  }
  const Json& sw = *found;
  const auto is_text = [&](const char* name) { return sw.contains(name) && sw[name].is_string(); };
  return is_text("command") && is_text("key") && is_text("on") && is_text("off") ? &sw : nullptr;
}

// A cell's words: a string as it is, a number as JSON writes it, anything else nothing.
std::string cell_words(const Json& row, const std::string& column) {
  const auto found = row.find(column);
  if (found == row.end()) {
    return {};
  }
  if (found->is_string()) {
    return found->get<std::string>();
  }
  return found->is_number() ? found->dump() : std::string();
}

// A cell's tag (protocol 1.27, D360): the row's member the column's `tag` names, its words cut to 24 characters (the
// 24th an ellipsis when cut), as web/src/model/tag.ts cuts them; none when the column names none or the row holds
// none, so that nothing is drawn (invariant 2).
std::string tag_words(const Json& row, const Json& column) {
  if (!row.is_object() || !column.is_object() || !column.contains("tag") || !column["tag"].is_string()) {
    return {};
  }
  std::string words = cell_words(row, column["tag"].get<std::string>());
  std::size_t chars = 0;
  for (std::size_t i = 0; i < words.size(); ++i) {
    if ((static_cast<unsigned char>(words[i]) & 0xC0) != 0x80 && ++chars == 24) {
      std::size_t end = i + 1;
      while (end < words.size() && (static_cast<unsigned char>(words[end]) & 0xC0) == 0x80) {
        ++end;
      }
      if (end < words.size()) {
        return words.substr(0, i) + "\u2026";  // its first 23, then the ellipsis
      }
      break;
    }
  }
  return words;
}

// A row's name, as the browser view names its controls by it (web/src/ui/components.tsx): the words of the table's
// first column that is not only in the drawer, not a switch and not numeric; none if the row holds no string or number
// there (U6, D336).
std::optional<std::string> row_name(const Json& table, const Json& row) {
  if (!table.is_object() || !table.contains("columns") || !table["columns"].is_array() || !row.is_object()) {
    return std::nullopt;
  }
  for (const Json& column : table["columns"]) {
    if (!column.is_object() || !column.contains("id") || !column["id"].is_string() || !column.contains("label") ||
        !column["label"].is_string() || (column.contains("drawer") && column["drawer"] == true)) {
      continue;
    }
    if (switch_of(column) != nullptr || (column.contains("numeric") && column["numeric"] == true)) {
      continue;
    }
    const auto found = row.find(column["id"].get<std::string>());
    if (found == row.end() || !(found->is_string() || found->is_number())) {
      return std::nullopt;
    }
    return cell_words(row, column["id"].get<std::string>());
  }
  return std::nullopt;
}

// A timeline's time as both views write it (D309): "1 h 05 min of play", "12 min of play" or "40 s of play".
// A play time on a graph's axis, as the browser's playTime: "2 h 05 min", "40 min" or "30 s".
std::string graph_time_words(double at) {
  char said[40];
  const auto secs = static_cast<long long>(at);
  const long long hours = secs / 3600;
  const long long mins = (secs % 3600) / 60;
  if (hours > 0) {
    std::snprintf(said, sizeof said, "%lld h %02lld min", hours, mins);
  } else if (mins > 0) {
    std::snprintf(said, sizeof said, "%lld min", mins);
  } else {
    std::snprintf(said, sizeof said, "%lld s", secs);
  }
  return said;
}

std::string play_words(double at) {
  char said[48];
  const auto secs = static_cast<long long>(at);
  const long long hours = secs / 3600;
  const long long mins = (secs % 3600) / 60;
  if (hours > 0) {
    std::snprintf(said, sizeof said, "%lld h %02lld min of play", hours, mins);
  } else if (mins > 0) {
    std::snprintf(said, sizeof said, "%lld min of play", mins);
  } else {
    std::snprintf(said, sizeof said, "%lld s of play", secs);
  }
  return said;
}

// A control's words and its row's name, "<words>: <name>", as the browser view's aria-label (U6, D336).
std::string named_by_row(const std::string& words, const Json* table, const Json& row) {
  const std::optional<std::string> name = table != nullptr ? row_name(*table, row) : std::nullopt;
  return name ? words + ": " + *name : words;
}

// A column's label in a table's body, by its id.
std::string column_label(const Json& table, std::string_view id) {
  if (!table.is_object() || !table.contains("columns") || !table["columns"].is_array()) {
    return {};
  }
  for (const Json& column : table["columns"]) {
    if (column.is_object() && column.contains("id") && column["id"].is_string() && column["id"] == id) {
      return cell_words(column, "label");
    }
  }
  return {};
}

}  // namespace

void PageView::set_topic(std::string_view topic, const Json& body) {
  if (topic == "space.state") {
    // The space's greyed pages (D188): a page named in `greyed` with its words, every other page with `inactive`'s if
    // it has some; each text as the space wrote it, at most 200 bytes.
    const protocol::Setting* const link_before = greyed_setting(current().id);
    greyed_.clear();
    inactive_.clear();
    greyed_by_.clear();
    const auto words = [](const Json& value) {
      return value.is_string() && !value.get_ref<const std::string&>().empty() &&
                     value.get_ref<const std::string&>().size() <= 200
                 ? value.get<std::string>()
                 : std::string();
    };
    if (body.is_object() && body.contains("greyed") && body["greyed"].is_object()) {
      for (const auto& [page, text] : body["greyed"].items()) {
        if (const std::string w = words(text); !w.empty()) {
          greyed_[page] = w;
        }
      }
    }
    if (body.is_object() && body.contains("inactive")) {
      inactive_ = words(body["inactive"]);
    }
    if (body.is_object() && body.contains("settings") && body["settings"].is_object()) {
      for (const auto& [page, key] : body["settings"].items()) {
        if (key.is_string()) {
          greyed_by_[page] = key.get<std::string>();  // the setting behind the page's words (D389)
        }
      }
    }
    if (!confirming_.empty() && !greyed_words(current().id).empty()) {
      confirming_.clear();  // a destructive action asking for its second press goes inert with its page
    }
    if (greyed_setting(current().id) != link_before) {
      // The band's link came, went or changed: focus stays on its element, or moves to the page's first control if it
      // was on a link that is gone.
      const std::string was = name_of(Scope::page, page_focus_);
      rebuild();
      std::size_t at = 0;
      while (at < focus_.size() && name_of(Scope::page, at) != was) {
        ++at;
      }
      if (at < focus_.size()) {
        page_focus_ = at;
      } else {
        focus_first_control();
      }
    }
    return;
  }
  if (hold(topic)) {
    pending_[std::string(topic)] = body;  // held by Live updates (D252): the newest of each topic
    ++held_new_;
    return;
  }
  const std::string was = name_of(Scope::page, page_focus_);
  const std::size_t tab_was = tab_;
  const std::string scope_was = scope_id();
  if (pages_->scope && topic == pages_->scope->topic) {
    scope_due_ = 0;  // the scope is here: its list, or the plain one if there is none to choose (D431)
  }
  const bool had = topics_.find(topic) != topics_.end();
  topics_[std::string(topic)] = body;
  topic_serials_[std::string(topic)] = ++topic_serial_;  // a map layer's items are read again (D312)
  // A block of a family's names its rows by the family, whichever member it draws.
  const std::string_view family = topic.substr(0, topic.rfind('/'));
  const std::string named(is_family(family) ? family : topic);
  for (const std::string& prefix : std::array<std::string, 2>{named + "/", named + "#"}) {
    for (auto at = refusals_.lower_bound(prefix); at != refusals_.end() && at->first.rfind(prefix, 0) == 0;) {
      at = refusals_.erase(at);  // a new body answers what was refused of its rows
    }
  }
  const bool stepped = flow_follow(topic);  // the open flow's step, as its space publishes it (D278)
  const bool landing = map_focus_pending_;
  rebuild();
  if (stepped) {
    if (scope_ == Scope::page) {
      focus_first_control();  // a new step: its first control, as a page's
      await_tab();
    }
  } else if (landing && !map_focus_pending_) {
    // A page key's map came, and focus landed on it (D306): where focus was before is not kept.
  } else {
    const bool moved = current().scoped.value_or(false) && scope_id() != scope_was;
    if (moved) {
      confirming_.clear();  // what asked for its second press was the last scope's
    }
    keep_focus(was, tab_was, moved);
  }
  // A page source's changes topic (D254): new rows. A list showing its first page asks for it again; one showing more
  // says so at its top and moves nothing until asked. (Its first body is the topic's own, not a change.)
  if (had) {
    for (const Source& src : page_sources()) {
      if (src.source->changes && *src.source->changes == topic) {
        Paged& p = paged_[src.key];
        if (p.answered && p.pages <= 1) {
          p.signature.clear();
        } else if (p.answered) {
          p.fresh = true;
        }
      }
    }
  }
  if (const protocol::PageMaster* m = master(); m != nullptr && !master_topic().empty() && topic == master_topic()) {
    master_changed();
  }
}

void PageView::master_changed() {
  if (const protocol::PageMaster* m = master(); m != nullptr) {
    // The list changed: a chosen row it no longer has is let go, and the first row chosen if none is (D215).
    const auto rows = master_rows();
    const auto at = chosen_.find(current().id);
    if (at != chosen_.end() &&
        std::none_of(rows.begin(), rows.end(), [&](const auto& row) { return row.first == at->second; })) {
      chosen_.erase(at);  // its member goes with the next layout (forget_members)
    }
    if (master_focus_pending_ && scope_ == Scope::page) {
      // Opened before the list had a row, and no key has moved focus since: the row it chose last time, or the first, as
      // an open with rows gives.
      focus_master_on_open();
    } else if (scope_ != Scope::page && page_focus_ < focus_.size() &&
               focus_[page_focus_].kind == FocusKind::master_row) {
      focus_master_on_open();  // gone into later, at the row chosen
    }
    settle_expected();  // a save's choice, once the list has its row (D218)
    follow_master();
  }
}

bool PageView::drawn_in_game(protocol::Component component) {
  switch (component) {
    case protocol::Component::table:
    case protocol::Component::key_value_list:
    case protocol::Component::check_list:
    case protocol::Component::stat_tiles:
    case protocol::Component::computed_sentence:
    case protocol::Component::report_preview:  // D251
    case protocol::Component::live_feed:       // the streams, their newest rows (D257)
    case protocol::Component::log_tail:
    case protocol::Component::map:  // from a texture the host composes (D301, D303)
    case protocol::Component::graph:  // its nodes as lit sprites of the atlas, its links as lines (D362)
    case protocol::Component::transcript:  // who said what (D427)
      return true;
    default:
      return false;  // anything newer: the browser view's for now
  }
}

namespace {

// A string prop of a block, or empty.
std::string prop_text(const protocol::PageBlock& block, const char* name) {
  if (!block.props || !block.props->is_object()) {
    return {};
  }
  const auto found = block.props->find(name);
  return found != block.props->end() && found->is_string() ? found->get<std::string>() : std::string();
}

}  // namespace

PageView::Drawn PageView::drawn(const protocol::PageBlock& block) const {
  Drawn out;
  if (block.page) {
    // Rows read a page at a time (D254): what the space has answered, once it has.
    if (const Paged* p = paged_of(cell_base(block)); p != nullptr && p->answered) {
      out.published = true;
      out.body = &p->body;
    }
    return out;
  }
  if (!block.topic) {
    return out;
  }
  const std::string topic = topic_of(block);  // a family's block: the chosen row's member (D215)
  if (topic.empty()) {
    return out;
  }
  const auto found = topics_.find(topic);
  if (found == topics_.end() || !found->second.is_object()) {
    return out;
  }
  out.published = true;
  const std::string field = prop_text(block, "field");
  if (field.empty()) {
    out.body = &found->second;
  } else if (const auto member = found->second.find(field); member != found->second.end() && member->is_object()) {
    out.body = &*member;  // one topic feeding several blocks (D185)
  }
  return out;
}

// Whether nothing is said yet of `topic`, drawn and not published: its mod answers a frame or two after the page asks, and
// "Nothing to show." for that long is a flicker at every opening (D437). For kWithinMs from its first drawing, once the
// host's clock runs; said then, for as long as the page stays open.
bool PageView::unsaid(const std::string& topic) {
  if (now_ms_ == 0 || topic.empty() || topics_.find(topic) != topics_.end()) {
    return false;
  }
  return unsaid_.try_emplace(topic, now_ms_ + kWithinMs).first->second != 0;
}

std::string PageView::empty_words(const protocol::PageBlock& block, bool published) const {
  const std::string own = prop_text(block, "empty");
  return published && !own.empty() ? own : std::string("Nothing to show.");  // the space's words once it spoke (D186)
}

// A row secret's status in words (D194, D197): set, refused (the key was sent but the provider refused it), none (none
// is needed), or else missing.
static const char* secret_status_words(const std::string& status) {
  return status == "set" ? "Set" : status == "refused" ? "Refused" : status == "none" ? "Not needed" : "Missing";
}

// What a button answers (§3.9, D501), in ms.
namespace {

constexpr std::int64_t kPressedMs = 140;  // a press is seen at least so long, however short it was
constexpr std::int64_t kAtWorkMs = 150;   // a command is shown at work from then on
constexpr std::int64_t kSaidMs = 1000;    // what was said to a button stands so long
constexpr std::int64_t kAtWorkMostMs = 100000;  // longer than any command is waited for: its answer is lost
constexpr std::string_view kNoRow = "Choose one in the list first.";  // an action about the chosen row, and none is (D503)

}  // namespace

// ---- Capture (G37, D209).

namespace {

// XInput's fourteen buttons as a chord's pickers offer them, in the order a player reads the pad.
struct PadButton {
  std::uint16_t bit;
  std::string_view name;
};
constexpr PadButton kPadButtons[] = {
    {0x0001, "D-pad Up"}, {0x0002, "D-pad Down"}, {0x0004, "D-pad Left"}, {0x0008, "D-pad Right"},
    {0x1000, "A"},        {0x2000, "B"},          {0x4000, "X"},          {0x8000, "Y"},
    {0x0100, "LB"},       {0x0200, "RB"},         {0x0040, "LS"},         {0x0080, "RS"},
    {0x0020, "View"},     {0x0010, "Menu"},
};
constexpr std::size_t kPadButtonCount = sizeof kPadButtons / sizeof kPadButtons[0];

}  // namespace

Action PageView::capture_command(bool confirm) const {
  Action action;
  action.kind = Action::Kind::command;
  action.command.space = pages_->space;
  action.command.name = capture_.command;
  action.command.args = Json::object();
  if (!capture_.key_field.empty()) {
    action.command.args[capture_.key_field] = capture_.key_value;
  }
  action.command.args["value"] = capture_.value;
  if (confirm) {
    action.command.args["confirm"] = true;  // the space asked first: move it (D208)
  }
  return action;
}

Action PageView::captured(std::string_view key) {
  if (!awaiting_key()) {
    return {};
  }
  capture_.value = capture_.row && key == "Backspace" ? std::string() : std::string(key);
  capture_.words.clear();
  capture_.stage = CaptureStage::sent;
  return capture_command(false);
}

void PageView::capture_answered(bool ok, bool confirm_required, std::string_view words) {
  if (!capture_open() || capture_.stage != CaptureStage::sent) {
    return;
  }
  if (ok) {
    close_capture();
    return;
  }
  capture_.words = words.empty() ? std::string("Not possible right now.") : std::string(words);
  capture_.stage = confirm_required ? CaptureStage::asking : CaptureStage::waiting;
  if (capture_.kind == CaptureKind::words && !confirm_required) {
    type_words();  // refused: what was typed is there to be mended (D511)
  }
}

Action PageView::capture_input(const Input& in) {
  if (in.key == Key::back) {
    close_capture();  // Escape, or B: nothing changes
    return {};
  }
  if (capture_.stage == CaptureStage::asking) {
    if (in.key != Key::activate) {
      return {};
    }
    capture_.stage = CaptureStage::sent;
    capture_.words.clear();
    return capture_command(true);
  }
  if (capture_.stage == CaptureStage::sent || capture_.kind == CaptureKind::key) {
    return {};  // a key capture's key comes through captured(), not as the menu's own keys
  }
  if (capture_.kind == CaptureKind::words) {
    // A pad's buttons: A is OK, the d-pad moves the caret (§5.4). The keyboard's keys come through edit().
    switch (in.key) {
      case Key::activate: return in.repeat ? Action{} : take_words();
      case Key::up: return edit(EditInput{EditKey::up});
      case Key::down: return edit(EditInput{EditKey::down});
      case Key::left: return edit(EditInput{EditKey::left});
      case Key::right: return edit(EditInput{EditKey::right});
      default: return {};
    }
  }
  if (capture_.kind == CaptureKind::choice) {
    switch (in.key) {
      case Key::up:
      case Key::previous: move_pick(-1); return {};
      case Key::down:
      case Key::next: move_pick(1); return {};
      case Key::previous_page: move_pick(-8); return {};
      case Key::next_page: move_pick(8); return {};
      case Key::search: search_choices(); return {};
      case Key::activate: return in.repeat ? Action{} : take_pick();
      default: return {};
    }
  }
  switch (in.key) {
    case Key::up:
    case Key::previous:
      capture_.picker = 0;
      return {};
    case Key::down:
    case Key::next:
      capture_.picker = 1;
      return {};
    case Key::left:
    case Key::right: {
      std::size_t& index = capture_.picker == 0 ? capture_.anchor : capture_.key;
      index = (index + (in.key == Key::right ? 1 : kPadButtonCount - 1)) % kPadButtonCount;
      capture_.words.clear();
      return {};
    }
    case Key::reset:
      capture_.value = 0;  // no pad chord
      capture_.stage = CaptureStage::sent;
      return capture_command(false);
    case Key::activate:
      if (capture_.anchor == capture_.key) {
        capture_.words = "Choose two different buttons.";
        return {};
      }
      capture_.value = (std::uint32_t{kPadButtons[capture_.anchor].bit} << 16) | kPadButtons[capture_.key].bit;
      capture_.words.clear();
      capture_.stage = CaptureStage::sent;
      return capture_command(false);
    default:
      return {};
  }
}

// ---- A window to choose from (protocol 1.41, D502).

namespace {

constexpr std::size_t kPickSearchOver = 10;  // a list longer than this has a search over it
constexpr std::size_t kPicksMost = 256;      // as a picker's (D193)

}  // namespace

std::vector<PageView::Pick> PageView::all_choices(bool& published) const {
  std::vector<Pick> out;
  const auto found = topics_.find(capture_.topic);
  published = found != topics_.end() && found->second.is_object();
  if (!published || !found->second.contains("choices") || !found->second["choices"].is_array()) {
    return out;
  }
  for (const Json& choice : found->second["choices"]) {
    Pick pick;
    pick.value = choice.is_object() ? cell_words(choice, "value") : std::string();
    if (pick.value.empty() || pick.value.size() > 200) {
      continue;  // as a picker's (D193)
    }
    pick.label = cell_words(choice, "label");
    if (pick.label.empty()) {
      pick.label = pick.value;
    }
    pick.note = cell_words(choice, "note");
    if (std::count_if(pick.note.begin(), pick.note.end(), [](char ch) { return (ch & 0xC0) != 0x80; }) > 120) {
      pick.note.clear();
    }
    out.push_back(std::move(pick));
    if (out.size() >= kPicksMost) {
      break;
    }
  }
  return out;
}

std::vector<PageView::Pick> PageView::found_choices(const std::vector<Pick>& all) const {
  const std::string query = fold(capture_.query);
  if (query.empty()) {
    return all;
  }
  std::vector<Pick> out;
  for (const Pick& pick : all) {
    if (fold(pick.label + "\n" + pick.note).find(query) != std::string::npos) {
      out.push_back(pick);
    }
  }
  return out;
}

void PageView::open_choice(const std::string& command, const std::string& topic, std::string in_use, std::string title,
                           std::string key_field, Json key_value) {
  confirming_.clear();
  capture_ = Capture{};
  capture_.kind = CaptureKind::choice;
  capture_.command = command;
  capture_.topic = topic;
  capture_.in_use = std::move(in_use);
  capture_.title = std::move(title);
  capture_.key_field = std::move(key_field);
  capture_.key_value = std::move(key_value);
  capture_.sender = sender_name(focused());
  opened("capture");
  // The one in use is chosen already; nothing is where it is none of them, and OK waits.
  bool published = false;
  const std::vector<Pick> all = all_choices(published);
  if (std::any_of(all.begin(), all.end(), [&](const Pick& pick) { return pick.value == capture_.in_use; })) {
    capture_.picked = capture_.in_use;
  }
  if (!pad_mode_) {
    search_choices();
  }
}

// ---- A window to change a row's words in (protocol 1.44, D511).

// One paragraph, as a field holds it: a line break or another control character is a space, and none stands at an end.
static std::string one_paragraph(std::string_view text) {
  std::string out;
  for (const char ch : text) {
    const auto byte = static_cast<unsigned char>(ch);
    const bool blank = byte < 0x20 || byte == 0x7F;
    if (!(blank && out.ends_with(' '))) {
      out += blank ? ' ' : ch;
    }
  }
  const std::size_t first = out.find_first_not_of(' ');
  return first == std::string::npos ? std::string() : out.substr(first, out.find_last_not_of(' ') - first + 1);
}

void PageView::open_words(const protocol::RowAction& a, const Json& row, std::string title, Json key_value) {
  confirming_.clear();
  capture_ = Capture{};
  capture_.kind = CaptureKind::words;
  capture_.command = a.command;
  capture_.title = std::move(title);
  capture_.key_field = a.key;
  capture_.key_value = std::move(key_value);
  capture_.sender = sender_name(focused());
  capture_.in_use = one_paragraph(cell_words(row, a.words->member));
  capture_.query = capture_.in_use;
  capture_.label = a.words->label;
  // A text longer than the space takes is shown whole, never cut unasked; nothing is added to it until it is short enough.
  capture_.max = std::max<std::size_t>(a.words->max_, capture_.in_use.size());
  capture_.prose = a.words->prose.value_or(false);
  opened("capture");
  type_words();
}

void PageView::type_words() {
  start_edit(EditKind::words, "words-field", capture_.query, capture_.max, false);
  edit_.prose = capture_.prose;
}

Action PageView::take_words() {
  if (capture_.stage == CaptureStage::asking) {
    capture_.stage = CaptureStage::sent;
    capture_.words.clear();
    return capture_command(true);
  }
  const std::string typed = one_paragraph(capture_.query);
  if (capture_.stage != CaptureStage::waiting || typed.empty()) {
    return {};
  }
  if (typed == capture_.in_use) {
    close_capture();  // as it was: nothing to send
    return {};
  }
  capture_.value = typed;
  capture_.words.clear();
  capture_.stage = CaptureStage::sent;
  end_edit();  // nothing is typed into what is on its way
  return capture_command(false);
}

void PageView::close_capture() {
  if (edit_.kind == EditKind::choice || edit_.kind == EditKind::words) {
    end_edit();
  }
  capture_ = Capture{};
  if (held_bar_ == Held::choice) {
    held_bar_ = Held::none;
  }
  choice_bar_ = ScrollBar{};
  pick_rects_.clear();
}

void PageView::search_choices() {
  bool published = false;
  if (capture_.kind == CaptureKind::choice && edit_.kind != EditKind::choice && all_choices(published).size() > kPickSearchOver) {
    start_edit(EditKind::choice, "pick-search", capture_.query, 64, false);
  }
}

void PageView::move_pick(int by) {
  if (capture_.stage != CaptureStage::waiting) {
    return;
  }
  bool published = false;
  const std::vector<Pick> shown = found_choices(all_choices(published));
  if (shown.empty()) {
    return;
  }
  const auto at = std::find_if(shown.begin(), shown.end(), [&](const Pick& pick) { return pick.value == capture_.picked; });
  std::ptrdiff_t to = at == shown.end() ? (by > 0 ? 0 : static_cast<std::ptrdiff_t>(shown.size()) - 1)
                                        : (at - shown.begin()) + by;
  to = std::clamp<std::ptrdiff_t>(to, 0, static_cast<std::ptrdiff_t>(shown.size()) - 1);
  capture_.picked = shown[static_cast<std::size_t>(to)].value;
  capture_.follow = true;
  capture_.words.clear();
}

void PageView::choices_searched() {
  bool published = false;
  const std::vector<Pick> shown = found_choices(all_choices(published));
  capture_.scroll = 0;
  capture_.follow = true;
  if (!capture_.query.empty() &&
      std::none_of(shown.begin(), shown.end(), [&](const Pick& pick) { return pick.value == capture_.picked; })) {
    capture_.picked = shown.empty() ? std::string() : shown.front().value;  // so that Enter takes what was typed for
  }
}

Action PageView::take_pick() {
  if (capture_.stage == CaptureStage::asking) {
    capture_.stage = CaptureStage::sent;
    capture_.words.clear();
    return capture_command(true);
  }
  bool published = false;
  const std::vector<Pick> shown = found_choices(all_choices(published));
  if (capture_.stage != CaptureStage::waiting ||
      std::none_of(shown.begin(), shown.end(), [&](const Pick& pick) { return pick.value == capture_.picked; })) {
    return {};  // nothing chosen, or what was chosen has gone since
  }
  if (capture_.picked == capture_.in_use) {
    close_capture();  // it is in use already: nothing to send
    return {};
  }
  capture_.value = capture_.picked;
  capture_.words.clear();
  capture_.stage = CaptureStage::sent;
  return capture_command(false);
}

Action PageView::pick_pointer(const Pointer& in) {
  const auto inside = [&](const Rect& r) { return in.x >= r.x && in.x < r.right() && in.y >= r.y && in.y < r.bottom(); };
  switch (in.kind) {
    case Pointer::Kind::leave:
    case Pointer::Kind::release:
      held_bar_ = Held::none;
      return {};
    case Pointer::Kind::wheel:
      capture_.scroll = std::max(0.0f, std::round(capture_.scroll - in.wheel * 120.0f * scale_));  // layout bounds it
      capture_.follow = false;
      return {};
    case Pointer::Kind::move:
      if (held_bar_ == Held::choice) {
        move_bar(in.y);
      }
      return {};
    case Pointer::Kind::press:
      break;
  }
  held_bar_ = Held::none;
  if (in.button != 0 || take_bar(in)) {
    return {};
  }
  for (std::size_t i = pick_rects_.size(); i-- > 0;) {
    if (!inside(pick_rects_[i].second)) {
      continue;
    }
    const std::string name = pick_rects_[i].first;
    pressed(name, true);  // (D501)
    if (name == "pick-cancel") {
      close_capture();
    } else if (name == "pick-ok") {
      return capture_.kind == CaptureKind::words ? take_words() : take_pick();
    } else if (name == "words-field") {
      if (edit_.kind == EditKind::words) {
        caret_to(in);
      }
    } else if (name == "pick-search") {
      if (edit_.kind == EditKind::choice) {
        caret_to(in);
      } else {
        search_choices();
      }
    } else if (capture_.stage == CaptureStage::waiting) {
      capture_.picked = name.substr(std::string_view("pick:").size());
      capture_.follow = true;
      capture_.words.clear();
    }
    return {};
  }
  return {};  // the page under the window does nothing
}

std::string PageView::row_action_id(const protocol::PageBlock& block, const Json& row, std::size_t r,
                                    const protocol::RowAction& action) {
  const std::string key = row.is_object() ? cell_words(row, action.key) : std::string();
  return cell_base(block) + "/" + (key.empty() ? std::to_string(r) : key) + "/" + action.id;
}

Action PageView::row_action(const Focus& f) {
  if (f.block == nullptr || !f.block->row_actions || f.sub >= f.block->row_actions->size() ||
      block_greyed(f.block)) {
    return {};  // a greyed page's row actions are inert, as its header's (D188)
  }
  const protocol::RowAction& a = (*f.block->row_actions)[f.sub];
  const Json* table = table_of(*f.block);
  if (table == nullptr || f.index >= (*table)["rows"].size()) {
    return {};
  }
  const Json& row = (*table)["rows"][f.index];
  if (a.capture || a.choices_from || a.words) {
    std::string name;
    for (const Json& column : (*table)["columns"]) {
      if (a.words && (!name.empty() || (column.is_object() && column.contains("id") && column["id"] == a.words->member))) {
        break;  // its first column names it, unless that is what the field holds
      }
      const std::string words = column.is_object() && column.contains("id") && column["id"].is_string()
                                    ? cell_words(row, column["id"].get<std::string>()) : std::string();
      if (!words.empty() && !column.contains("switch") && !(column.contains("numeric") && column["numeric"] == true)) {
        name += (name.empty() ? "" : ", ") + words;
        if (name.find(", ") != std::string::npos) {
          break;  // the first two columns name it
        }
      }
    }
    const std::string title = a.label + (name.empty() ? "" : ": " + name);
    const Json key = row.is_object() && row.contains(a.key) ? row[a.key] : Json();
    refusals_.erase(f.id);
    if (a.words) {
      open_words(a, row, title, key);  // its words first (D511)
      return {};
    }
    if (a.choices_from) {
      // One of a topic's choices first (D502), the row's own column saying which is in use.
      open_choice(a.command, *a.choices_from, a.chosen ? cell_words(row, *a.chosen) : std::string(), title, a.key, key);
      return {};
    }
    // A key or a pad chord first (D209): the modal takes it, then sends the row's key with it as "value".
    capture_ = Capture{};
    capture_.kind = *a.capture == protocol::RowCapture::key ? CaptureKind::key : CaptureKind::chord;
    opened("capture");
    capture_.row = true;
    capture_.command = a.command;
    capture_.key_field = a.key;
    capture_.key_value = key;
    capture_.title = title;
    confirming_.clear();
    return {};
  }
  const std::string asking = "row:" + f.id;
  if ((a.confirm || a.tone == protocol::ActionTone::destructive) && confirming_ != asking) {
    ask(asking, a.confirm_after_ms);  // its second press, as a header action's (§7.3, D173, D192)
    return {};
  }
  if (confirming_ == asking && !armed()) {
    return {};  // its confirmation waits (D274): a press before it counts does nothing, and lets nothing go
  }
  confirming_.clear();
  refusals_.erase(f.id);
  Action action;
  action.kind = Action::Kind::command;
  action.command.space = pages_->space;
  action.command.name = a.command;
  action.command.args = Json::object({{a.key, row.is_object() && row.contains(a.key) ? row[a.key] : Json()}});
  if (a.tone == protocol::ActionTone::destructive) {
    action.command.args["confirm"] = true;
  }
  return action;
}

std::vector<protocol::Choice> PageView::live_choices(const protocol::Setting& s, bool& published) const {
  std::vector<protocol::Choice> out;
  published = false;
  if (!s.choices_from) {
    return out;
  }
  const auto found = topics_.find(*s.choices_from);
  if (found == topics_.end() || !found->second.is_object()) {
    return out;
  }
  published = true;
  const Json& body = found->second;
  if (!body.contains("choices") || !body["choices"].is_array()) {
    return out;
  }
  for (const Json& choice : body["choices"]) {
    const std::string value = choice.is_object() ? cell_words(choice, "value") : std::string();
    if (value.empty() || value.size() > 200) {
      continue;  // a value the store would refuse (D193)
    }
    const std::string label = cell_words(choice, "label");
    out.push_back(protocol::Choice{value, label.empty() ? value : label});
    if (out.size() >= 256) {
      break;
    }
  }
  return out;
}

// What a picker with nothing to choose from says of it: its topic's own words, if it has any (1.37, D445); empty while
// it has choices, or while they are on their way (D437).
std::string PageView::nothing_to_choose(const protocol::Setting& s) {
  bool published = false;
  if (!live_choices(s, published).empty() || (!published && unsaid(s.choices_from.value_or(std::string())))) {
    return {};
  }
  if (published) {
    const Json& body = topics_.find(*s.choices_from)->second;
    const std::string own = body.contains("empty") && body["empty"].is_string() ? body["empty"].get<std::string>()
                                                                               : std::string();
    const auto characters = std::count_if(own.begin(), own.end(), [](char ch) { return (ch & 0xC0) != 0x80; });
    if (characters > 0 && characters <= 120) {
      return own;
    }
  }
  return "Nothing to choose from yet";
}

bool PageView::waits_for_row(const protocol::PageAction& a) const {
  return a.key.has_value() && chosen().empty();
}

bool PageView::opens_choice(const protocol::PageAction& a, const std::string& refusal) {
  if (!a.choices_from) {
    return false;
  }
  std::string in_use;
  if (a.chosen) {
    if (const auto body = topics_.find(topic_here(a.chosen->topic)); body != topics_.end() && body->second.is_object()) {
      in_use = cell_words(body->second, a.chosen->member);
    }
  }
  refusals_.erase(refusal);
  open_choice(a.command, *a.choices_from, std::move(in_use), a.label, a.key.value_or(std::string()), Json(chosen()));
  return true;
}

// ---- Two numbers moved on the screen (protocol 1.42, D506).

namespace {

constexpr std::int64_t kPlaceSendMs = 33;  // between two changes sent, and between the steps of an arrow the mouse holds

}  // namespace

std::string PageView::idle_words(const protocol::PageAction& a) const {
  if (waits_for_row(a)) {
    return std::string(kNoRow);
  }
  if (!a.place) {
    return {};
  }
  for (const std::string& key : {a.place->x, a.place->y}) {
    if (const Setting* s = setting(key); s == nullptr || s->locked || greyed(*s) || s->availability == "later") {
      return "Not available now.";
    }
  }
  if (const Setting* with = a.place->shown_with ? setting(*a.place->shown_with) : nullptr;
      with != nullptr && value(with->key) != Json(true)) {
    return "Turn on \u201C" + with->label + "\u201D first.";  // there is nothing to see move
  }
  return {};
}

bool PageView::opens_place(const protocol::PageAction& a, const std::string& refusal) {
  if (!a.place) {
    return false;
  }
  refusals_.erase(refusal);
  confirming_.clear();
  place_left_.clear();
  place_ = Place{};
  place_.open = true;
  place_.title = a.label;
  for (std::size_t i = 0; i < 2; ++i) {
    PlaceAxis& axis = place_.axis[i];
    axis.key = i == 0 ? a.place->x : a.place->y;
    refusals_.erase(axis.key);
    const Json& now = value(axis.key);
    axis.from = axis.at = axis.sent = now.is_number() ? now.get<double>() : 0.0;
  }
  pick_rects_.clear();
  opened("place");
  return true;
}

void PageView::end_placing(bool keep) {
  if (!place_.open) {
    return;
  }
  for (const PlaceAxis& axis : place_.axis) {
    if (const double to = keep ? axis.at : axis.from; axis.told || to != axis.sent) {
      place_left_.emplace_back(axis.key, to);  // the last of it, for its space to store
    }
  }
  place_ = Place{};
  pick_rects_.clear();
}

void PageView::place_step(int arrow, std::int64_t steps) {
  PlaceAxis& axis = place_.axis[arrow < 2 ? 1 : 0];
  const Setting* s = setting(axis.key);
  if (s == nullptr || steps <= 0) {
    return;
  }
  const double by = s->step.value_or(1.0) * static_cast<double>(steps) * (arrow == 0 || arrow == 2 ? -1.0 : 1.0);
  const double scale = std::pow(10.0, grid_decimals(*s));  // on the store's grid (D266)
  axis.at = std::clamp(std::round((axis.at + by) * scale) / scale, s->min_.value_or(0), s->max_.value_or(1));
}

void PageView::place_press(int arrow, bool by_mouse) {
  place_.held = arrow;
  place_.by_mouse = by_mouse;
  place_.pressed_ms = now_ms_;
  place_.made = 1;
  place_step(arrow, 1);
}

bool PageView::place_held() {
  if (!place_.open || place_.held < 0) {
    return false;
  }
  const Setting* s = setting(place_.axis[place_.held < 2 ? 1 : 0].key);
  if (s == nullptr) {
    return false;
  }
  const std::int64_t steps = place_steps(now_ms_ - place_.pressed_ms,
                                         place_fastest(s->min_.value_or(0), s->max_.value_or(1), s->step.value_or(1.0)));
  if (steps <= place_.made) {
    return false;
  }
  place_step(place_.held, steps - place_.made);
  place_.made = steps;
  return true;
}

void PageView::place_usual() {
  place_.held = -1;
  for (PlaceAxis& axis : place_.axis) {
    if (const Setting* s = setting(axis.key); s != nullptr && s->default_.is_number()) {
      axis.at = s->default_.get<double>();
    }
  }
}

Action PageView::place_input(const Input& in) {
  const int arrow = in.key == Key::up ? 0 : in.key == Key::down ? 1 : in.key == Key::left ? 2 : in.key == Key::right ? 3 : -1;
  if (arrow >= 0) {
    static constexpr std::array<const char*, 4> kNames{"place:up", "place:down", "place:left", "place:right"};
    if (!in.repeat) {
      place_press(arrow, false);
    } else if (place_.held == arrow && !place_.by_mouse) {
      place_held();
    } else {
      return {};  // of a press that was not this card's, such as the one that opened it
    }
    pressed(kNames[static_cast<std::size_t>(arrow)], false);  // its button is seen to act (D501)
    return {};
  }
  if (in.repeat) {
    return {};
  }
  switch (in.key) {
    case Key::activate: end_placing(true); break;
    case Key::back: end_placing(false); break;
    case Key::reset: place_usual(); break;
    default: break;
  }
  return {};
}

Action PageView::place_pointer(const Pointer& in) {
  if (in.kind == Pointer::Kind::release || in.kind == Pointer::Kind::leave) {
    if (place_.by_mouse) {
      place_.held = -1;
    }
    return {};
  }
  if (in.kind != Pointer::Kind::press || in.button != 0) {
    return {};
  }
  for (const auto& [name, at] : pick_rects_) {
    if (in.x < at.x || in.x >= at.right() || in.y < at.y || in.y >= at.bottom()) {
      continue;
    }
    const std::string which = name;
    pressed(which, true);  // (D501)
    if (which == "place:done" || which == "place:back") {
      end_placing(which == "place:done");
    } else if (which == "place:usual") {
      place_usual();
    } else {
      place_press(which == "place:up" ? 0 : which == "place:down" ? 1 : which == "place:left" ? 2 : 3, true);
    }
    return {};
  }
  return {};
}

bool PageView::place_command(const std::string& key, double to, bool moving, protocol::Cmd& out) {
  const Setting* s = setting(key);
  if (s == nullptr) {
    return false;
  }
  Action action = set(*s, s->type == SettingType::integer ? Json(static_cast<std::int64_t>(std::llround(to))) : Json(to));
  if (action.kind != Action::Kind::command) {
    return false;  // locked, or its page greyed, meanwhile
  }
  out = std::move(action.command);
  if (moving) {
    out.args["moving"] = true;
  }
  return true;
}

bool PageView::take_place(protocol::Cmd& out) {
  while (!place_left_.empty()) {
    const auto [key, to] = place_left_.front();
    place_left_.erase(place_left_.begin());
    if (place_command(key, to, false, out)) {
      return true;
    }
  }
  if (!place_.open) {
    return false;
  }
  const auto unanswered = [&](const std::string& key) {
    const auto sent = changes_.find(key);
    return sent != changes_.end() && sent->second.waiting > 0;
  };
  for (std::size_t i = 0; i < 2; ++i) {
    PlaceAxis& axis = place_.axis[(place_.next + i) % 2];
    if (unanswered(axis.key)) {
      continue;
    }
    const Json& stored = value(axis.key);
    if (stored.is_number() && stored.get<double>() != axis.sent) {
      // Refused, or changed elsewhere (a browser beside the game): what the space has is where it goes on from.
      axis.at = axis.sent = stored.get<double>();
    }
    if (axis.at == axis.sent || (now_ms_ != 0 && now_ms_ - place_.sent_ms < kPlaceSendMs)) {
      continue;
    }
    if (!place_command(axis.key, axis.at, true, out)) {
      axis.at = axis.sent;
      continue;
    }
    axis.sent = axis.at;
    axis.told = true;
    place_.sent_ms = now_ms_;
    place_.next = (place_.next + i + 1) % 2;
    return true;
  }
  return false;
}

Json PageView::action_args(const protocol::PageAction& a) const {
  Json args = a.tone == protocol::ActionTone::destructive ? Json::object({{"confirm", true}}) : Json::object();
  if (a.key) {
    args[*a.key] = chosen();  // the row it is about (D503)
  }
  return args;
}

Action PageView::section_action(const Focus& f) {
  const auto& list = sections();
  if (f.index >= list.size() || !list[f.index].actions || f.sub >= list[f.index].actions->size() ||
      !greyed_words(current().id).empty()) {
    return {};  // a greyed page's section actions are inert, as its header's (D188)
  }
  const protocol::PageAction& a = (*list[f.index].actions)[f.sub];
  if (!idle_words(a).empty() || opens_choice(a, f.id) || opens_place(a, f.id)) {
    return {};
  }
  const std::string asking = "section:" + f.id;
  if ((a.confirm || a.tone == protocol::ActionTone::destructive) && confirming_ != asking) {
    ask(asking, a.confirm_after_ms);  // its second press, as a header action's (§7.3, D173, D202)
    return {};
  }
  if (confirming_ == asking && !armed()) {
    return {};  // its confirmation waits (D274)
  }
  confirming_.clear();
  refusals_.erase(f.id);
  if (a.opens) {
    opens_[of_page(f.id, current().id)] = Opening{current().id, *a.opens};  // opened once answered ok (D278)
  }
  Action action;
  action.kind = Action::Kind::command;
  action.command.space = pages_->space;
  action.command.name = a.command;
  action.command.args = action_args(a);
  return action;
}

// ---- Flows (D278).

void PageView::arrive() {
  // A page opened, by open() or by the rail, Page Up and Down, a Related link, a search hit or a shortcut: a flow's
  // step is the one its space publishes, any other page's its first tab; a header action's or a flow's refusal, and a
  // flow's press waiting for its answer, stay with the visit they belonged to.
  if (capture_.kind == CaptureKind::choice || capture_.kind == CaptureKind::words) {
    close_capture();  // a window over the page that was left (D502, D511)
  }
  end_placing(true);  // and what its action was moving stays where it is (D506)
  master_scroll_ = 0;  // a list at its top, or at the row it chose last (D382)
  master_follow_ = true;
  detail_offset_ = 0;
  tab_ = tab_wanted_ = flow_step();
  refocus_name_.clear();  // what the last page's focus waited for stays with it
  unsaid_.clear();
  // A scope still on its way is waited for a moment, where the page would be drawn otherwise without one: its plain list
  // (D431), or a tab or a section shown with a member the scope names (D432, D443).
  const protocol::PageMaster* m = master();
  const auto& tabs = current().tabs;
  const auto by_it = [&](const auto& one) { return one.shown_with && by_scope(one.shown_with->topic); };
  const auto held = [&](const std::vector<protocol::PageSection>& list) {
    return std::any_of(list.begin(), list.end(), by_it);  // (D443)
  };
  const bool needs = (m != nullptr && m->unscoped) || (current().sections && held(*current().sections)) ||
                     (tabs && std::any_of(tabs->begin(), tabs->end(), [&](const protocol::PageTab& tab) {
                        return by_it(tab) || held(tab.sections);
                      }));
  scope_due_ = needs && current().scoped.value_or(false) && pages_->scope && latest(pages_->scope->topic) == nullptr
                   ? wait_from_now()
                   : 0;
  flow_sent_.clear();  // an answer to a press of the last visit frees nothing, says nothing and opens nothing here
  for (const char* prefix : {"action:", "flow:"}) {
    for (auto at = refusals_.lower_bound(prefix); at != refusals_.end() && at->first.rfind(prefix, 0) == 0;) {
      at = refusals_.erase(at);
    }
  }
  for (const std::string& id : visit_refusals_) {
    refusals_.erase(id);  // a form's and a section action's as well: another page may use the same names (D438)
  }
  visit_refusals_.clear();
}

std::string PageView::of_page(std::string_view id, std::string_view page) {
  return std::string(id) + '\n' + std::string(page);
}

std::pair<std::string_view, std::string_view> PageView::page_of(std::string_view where) const {
  const std::size_t at = where.rfind('\n');
  const std::string_view page = at == std::string_view::npos ? std::string_view() : where.substr(at + 1);
  const bool named = std::any_of(pages_->pages.begin(), pages_->pages.end(),
                                 [&](const protocol::Page& p) { return p.id == page; });
  return named ? std::pair(where.substr(0, at), page)  // else a row's, whose key may hold anything
               : std::pair(where, std::string_view(current().id));
}

// An element as a slow command's sender is kept: a header's, a section's and a form's button with its page, whose names
// another page may use too (D438); a table's row or an editor's as it is, which its topic names wherever it is drawn.
std::string PageView::sender_name(std::string_view element) const {
  for (const char* prefix : {"action:", "section-action:", "submit:"}) {
    if (element.rfind(prefix, 0) == 0) {
      return of_page(element, current().id);
    }
  }
  return std::string(element);
}

namespace {

// A flow's state topic's body, or null.
const Json* flow_state(const std::map<std::string, Json, std::less<>>& topics, const protocol::Page& page) {
  if (!page.flow) {
    return nullptr;
  }
  const auto at = topics.find(page.flow->topic);
  return at != topics.end() && at->second.is_object() ? &at->second : nullptr;
}

}  // namespace

std::size_t PageView::flow_step() const {
  const protocol::Page& page = current();
  const Json* state = flow_state(topics_, page);
  if (state == nullptr || !page.tabs || !state->contains("step") || !(*state)["step"].is_string()) {
    return 0;
  }
  const std::string& step = (*state)["step"].get_ref<const std::string&>();
  for (std::size_t i = 0; i < page.tabs->size(); ++i) {
    if ((*page.tabs)[i].id == step) {
      return i;
    }
  }
  return 0;  // an unknown step: the first
}

bool PageView::flow_waiting() const {
  // The newest press not yet answered was on the step shown: its buttons wait for it.
  const protocol::Page& page = current();
  return !flow_sent_.empty() && page.flow && page.tabs && tab_ < page.tabs->size() &&
         flow_sent_.back().page == page.id && flow_sent_.back().step == (*page.tabs)[tab_].id;
}

std::optional<PageView::FlowPress> PageView::flow_answered(std::string_view where) {
  // An answer names its button ("flow:next"): it is for the oldest press of that button still waiting.
  const std::string_view go = where.substr(5);
  for (auto at = flow_sent_.begin(); at != flow_sent_.end(); ++at) {
    if (at->go == go) {
      FlowPress press = *at;
      flow_sent_.erase(at);
      return press;
    }
  }
  return std::nullopt;
}

bool PageView::flow_optional(std::size_t step) const {
  const protocol::Page& page = current();
  if (!page.flow || !page.flow->optional || !page.tabs || step + 1 >= page.tabs->size()) {
    return false;  // the last step is never skipped: its button is Done
  }
  const auto& optional = *page.flow->optional;
  return std::find(optional.begin(), optional.end(), (*page.tabs)[step].id) != optional.end();
}

std::string PageView::flow_blocked() const {
  const Json* state = flow_state(topics_, current());
  if (state == nullptr || !state->contains("blocked") || !(*state)["blocked"].is_string()) {
    return std::string();
  }
  const std::string& words = (*state)["blocked"].get_ref<const std::string&>();
  return words.size() <= 160 ? words : std::string();  // the space's words, as the lint holds them
}

bool PageView::flow_follow(std::string_view topic) {
  const protocol::Page& page = current();
  if (!page.flow || page.flow->topic != topic) {
    return false;
  }
  const std::size_t step = flow_step();
  if (step == tab_) {
    return false;
  }
  tab_ = tab_wanted_ = step;  // the space moved it: its answer, or another view's press; a press on the last step waits no more
  scroll_ = 0;
  confirming_.clear();
  for (auto at = refusals_.lower_bound("flow:"); at != refusals_.end() && at->first.rfind("flow:", 0) == 0;) {
    at = refusals_.erase(at);
  }
  return true;
}

Action PageView::flow_press(const Focus& f) {
  const protocol::Page& page = current();
  if (!page.flow || !page.tabs || tab_ >= page.tabs->size() || flow_waiting() || !greyed_words(page.id).empty()) {
    return {};  // one press at a time; a greyed flow is inert (D188)
  }
  if (f.index == 2 && !flow_blocked().empty()) {
    return {};  // Next waits for what the space's words say
  }
  for (auto at = refusals_.lower_bound("flow:"); at != refusals_.end() && at->first.rfind("flow:", 0) == 0;) {
    at = refusals_.erase(at);  // a new try: the last refusal's words go
  }
  flow_sent_.push_back(FlowPress{page.id, (*page.tabs)[tab_].id, f.id});
  Action action;
  action.kind = Action::Kind::command;
  action.command.space = pages_->space;
  action.command.name = page.flow->command;
  action.command.args = Json::object({{"step", Json((*page.tabs)[tab_].id)}, {"go", Json(f.id)}});
  return action;
}

void PageView::flow_done() {
  const protocol::Page& page = current();
  if (page.flow && page.flow->then && present(*page.flow->then) && open(*page.flow->then)) {
    return;
  }
  for (const protocol::Category& category : pages_->categories) {
    for (const std::string& id : category.pages) {
      if (present(id) && open(id)) {
        return;  // the space's first page on the rail
      }
    }
  }
}

std::string PageView::flow_to_land() const {
  for (const protocol::Page& p : pages_->pages) {
    if (!p.flow || !present(p.id)) {
      continue;
    }
    const auto at = topics_.find(p.flow->topic);
    if (at != topics_.end() && at->second.is_object() && at->second.contains("start") &&
        at->second["start"].is_boolean() && at->second["start"].get<bool>()) {
      return p.id;
    }
  }
  return std::string();
}

std::pair<std::string, std::string> PageView::section_status(const protocol::PageSection& section) const {
  if (!section.status) {
    return {};
  }
  const auto found = topics_.find(section.status->topic);
  if (found == topics_.end() || !found->second.is_object()) {
    return {};  // nothing published: nothing drawn (invariant 2)
  }
  const Json* body = &found->second;
  if (section.status->field) {
    const auto member = body->find(*section.status->field);
    if (member == body->end() || !member->is_object()) {
      return {};
    }
    body = &*member;
  }
  std::string word = cell_words(*body, "word");
  std::string tone = cell_words(*body, "tone");
  if (word.empty() || word.size() > 64) {
    return {};
  }
  if (tone != "moss" && tone != "ember" && tone != "glint" && tone != "rot") {
    tone = "glint";  // as the lamp's
  }
  return {word, tone};
}

std::string PageView::cell_base(const protocol::PageBlock& block) {
  if (block.page) {
    // A table read a page at a time (D254): its command, and its args' view if they name one.
    const auto& args = block.page->args;
    const std::string view = args && args->is_object() && args->contains("view") && (*args)["view"].is_string()
                                 ? (*args)["view"].get<std::string>()
                                 : std::string();
    return "page." + block.page->command + (view.empty() ? std::string() : "." + view);
  }
  const std::string field = prop_text(block, "field");
  return *block.topic + (field.empty() ? std::string() : "#" + field);
}

std::string PageView::greyed_words(std::string_view page_id) const {
  if (const auto found = greyed_.find(page_id); found != greyed_.end()) {
    return found->second;
  }
  if (inactive_.empty() && pages_->scope) {
    // A scoped page on a scope marked read only (D254): its writing controls greyed, the scope's words.
    for (const protocol::Page& p : pages_->pages) {
      if (p.id == page_id && p.scoped.value_or(false)) {
        const std::string id = scope_id();
        for (const ScopeChoice& c : scope_choices()) {
          if (c.id == id && c.read_only) {
            return c.label + " is read only.";
          }
        }
      }
    }
  }
  return inactive_;
}

bool PageView::block_greyed(const protocol::PageBlock* block) const {
  if (greyed_words(current().id).empty()) {
    return false;
  }
  if (greyed_.find(current().id) != greyed_.end() || !inactive_.empty()) {
    return true;  // by its space, every block of it
  }
  const protocol::TopicInfo* family = block != nullptr && block->topic ? family_of(*block->topic) : nullptr;
  return family == nullptr || family->of != protocol::Naming::row;
}

bool PageView::greyed(const protocol::Setting& setting) const {
  return !greyed_words(current().id).empty() || !greyed_words(setting.home).empty();
}

const Setting* PageView::greyed_setting(std::string_view page_id) const {
  if (greyed_.find(page_id) == greyed_.end() && inactive_.empty()) {
    return nullptr;  // usable, or greyed by its scope alone (D254)
  }
  const auto by = greyed_by_.find(page_id);
  const Setting* st = by != greyed_by_.end() ? setting(by->second) : nullptr;
  return st != nullptr && st->home != page_id && present(st->home) ? st : nullptr;
}

std::vector<std::string> PageView::component_topics() const {
  std::vector<std::string> out;
  for (const protocol::TopicInfo& topic : pages_->topics) {
    if (topic.id == "space.state" && topic.shape == protocol::TopicShape::state) {
      out.push_back(topic.id);  // its greyed pages (D188), watched with every page
    }
  }
  for (const protocol::QuickSwitch& q : pages_->quick.value_or(std::vector<protocol::QuickSwitch>{})) {
    if (q.state && std::find(out.begin(), out.end(), q.state->topic) == out.end()) {
      out.push_back(q.state->topic);  // a session switch's state (D252), on every page: Start opens them anywhere
    }
  }
  for (const protocol::PageAction& a : current().actions.value_or(std::vector<protocol::PageAction>{})) {
    if (a.state && std::find(out.begin(), out.end(), a.state->topic) == out.end()) {
      out.push_back(a.state->topic);  // a header switch's state (D256)
    }
  }
  for (const protocol::Page& p : pages_->pages) {
    if (p.flow && present(p.id) && std::find(out.begin(), out.end(), p.flow->topic) == out.end()) {
      out.push_back(p.flow->topic);  // a flow's state, on every page: its step, and whether it asks to be shown (D278)
    }
  }
  const auto want = [&](const std::string& topic) {
    if (!topic.empty() && std::find(out.begin(), out.end(), topic) == out.end()) {
      out.push_back(topic);
    }
  };
  if (pages_->scope && current().scoped.value_or(false)) {
    want(pages_->scope->topic);  // the scope's choices, on a page that follows it (D254)
  }
  for (const protocol::PageTab& tab : current().tabs.value_or(std::vector<protocol::PageTab>{})) {
    if (tab.shown_with) {
      want(topic_here(tab.shown_with->topic));  // whether the tab is there (D432)
    }
  }
  for (const Source& src : page_sources()) {
    // A page source's changes topic, and the topics its filters take their choices from (D254).
    want(src.source->changes.value_or(std::string()));
    for (const protocol::FilterOption& f :
         src.bar != nullptr ? src.bar->filters.value_or(std::vector<protocol::FilterOption>{})
                            : std::vector<protocol::FilterOption>{}) {
      if (f.choices_from) {
        want(f.choices_from->topic);
      }
    }
  }
  if (const protocol::PageMaster* m = master(); m != nullptr) {
    if (const std::string list = master_topic(); !list.empty()) {
      out.push_back(list);  // its list (D215); the chosen row's member comes with the blocks that draw it
    }
  }
  const auto add = [&](const std::vector<protocol::PageBlock>& blocks) {
    for (const protocol::PageBlock& block : blocks) {
      if (block.kind == protocol::BlockKind::component && block.topic && block.component && drawn_in_game(*block.component)) {
        const std::string topic = topic_of(block);
        if (!topic.empty() && std::find(out.begin(), out.end(), topic) == out.end()) {
          out.push_back(topic);
        }
        // A graph's parts (D364): the members its body names, once it has come, as a map's trail's (D308); on a
        // scoped page its body is the scope's member's (D365).
        const protocol::GraphInfo* info = *block.component == protocol::Component::graph
                                              ? graph_info(prop_text(block, "graph")) : nullptr;
        const auto body = info != nullptr && !topic.empty() ? topics_.find(topic) : topics_.end();
        if (const std::string* family = info != nullptr ? graph_family(*info) : nullptr;
            family != nullptr && body != topics_.end()) {
          std::vector<std::string_view> keys;
          graph_part_keys(*info, body->second, keys);
          for (const std::string_view key : keys) {
            want(*family + "/" + std::string(key));
          }
        }
      }
      if (const std::string member = open_member(block); !member.empty()) {
        want(member);  // what a table's open row shows under it (D400), while it is open
      }
      if (block.kind == protocol::BlockKind::document && block.topic) {
        // A document block's chosen member (D251): the reader's body, watched as any member is.
        if (const std::string topic = topic_of(block); !topic.empty() &&
                                                       std::find(out.begin(), out.end(), topic) == out.end()) {
          out.push_back(topic);
        }
      }
      if (block.kind == protocol::BlockKind::editor && block.topic) {
        // An editor's document (D217), and the topics its fields take their choices from, once it has come.
        const std::string topic = topic_of(block);
        if (topic.empty()) {
          continue;
        }
        if (std::find(out.begin(), out.end(), topic) == out.end()) {
          out.push_back(topic);
        }
        EditorDocument doc;
        if (const auto body = topics_.find(topic); body != topics_.end() && EditorDocument::parse(body->second, doc)) {
          for (const EditorField& field : doc.fields) {
            if (!field.choices_from.empty() && std::find(out.begin(), out.end(), field.choices_from) == out.end()) {
              out.push_back(field.choices_from);
            }
          }
        }
      }
    }
  };
  for (const protocol::PageSection& section : sections()) {
    if (section.shown_with) {
      want(topic_here(section.shown_with->topic));  // whether it is there (D443); what it draws comes with it
    }
    add(section.blocks);
    if (section.advanced) {
      add(*section.advanced);
    }
  }
  // What an action asks to choose from, and which of it is in use (D502): here before its window opens.
  const auto asked = [&](const std::vector<protocol::PageAction>& actions) {
    for (const protocol::PageAction& action : actions) {
      if (action.choices_from) {
        want(*action.choices_from);
      }
      if (action.chosen) {
        want(topic_here(action.chosen->topic));
      }
    }
  };
  const auto rows_ask = [&](const std::vector<protocol::PageBlock>& blocks) {
    for (const protocol::PageBlock& block : blocks) {
      for (const protocol::RowAction& action : block.row_actions.value_or(std::vector<protocol::RowAction>{})) {
        if (action.choices_from) {
          want(*action.choices_from);
        }
      }
    }
  };
  asked(current().actions.value_or(std::vector<protocol::PageAction>{}));
  for (const protocol::PageSection& section : sections()) {
    asked(section.actions.value_or(std::vector<protocol::PageAction>{}));
    rows_ask(section.blocks);
    rows_ask(section.advanced.value_or(std::vector<protocol::PageBlock>{}));
  }
  for (const protocol::PageSection& section : sections()) {  // a section's live status (D202)
    if (section.status && std::find(out.begin(), out.end(), section.status->topic) == out.end()) {
      out.push_back(section.status->topic);
    }
  }
  // A shown map's layers (D312): each layer's topic, the members a lines layer's parts name, and its time now.
  for (const MapWant& w : map_wants()) {
    const protocol::MapInfo* info = map_info(w.map);
    if (info == nullptr) {
      continue;
    }
    for (const protocol::MapLayer& layer : info->layers.value_or(std::vector<protocol::MapLayer>{})) {
      want(layer.topic);
      const MapLayerRules rules = map_layer_rules(*info, layer);
      if (rules.parts && topics_.find(layer.topic) != topics_.end()) {
        for (const std::string& part : map_body(layer.topic, rules, true).parts) {
          want(*layer.family + "/" + part);
        }
      }
    }
    if (info->now_topic) {
      want(*info->now_topic);
    }
  }
  // A picker's choices (D193), for every setting the page shows, homed here or a shortcut.
  const auto pickers = [&](const std::vector<protocol::PageBlock>& blocks) {
    for (const protocol::PageBlock& block : blocks) {
      for (const std::string& key : block.keys.value_or(std::vector<std::string>{})) {
        const auto at = by_key_.find(key);
        if (at != by_key_.end() && settings_[at->second].choices_from &&
            std::find(out.begin(), out.end(), *settings_[at->second].choices_from) == out.end()) {
          out.push_back(*settings_[at->second].choices_from);
        }
      }
    }
  };
  for (const protocol::PageSection& section : sections()) {
    pickers(section.blocks);
    if (section.advanced) {
      pickers(*section.advanced);
    }
  }
  return out;
}

const Json* PageView::table_of(const protocol::PageBlock& block) const {
  if (block.kind != protocol::BlockKind::component || block.component != protocol::Component::table ||
      (!block.topic && !block.page)) {
    return nullptr;
  }
  const Json* body = drawn(block).body;
  return body != nullptr && body->contains("columns") && (*body)["columns"].is_array() && body->contains("rows") &&
                 (*body)["rows"].is_array()
             ? body
             : nullptr;
}

// ---- Filter bars (G43, D250): done here on the rows the space published, never sent to it.

namespace {
// A bar's rows before any come: made once, never freed.
const Json* no_rows() {
  static const Json* const rows = new Json(Json::array());
  return rows;
}
}  // namespace

PageView::Bar PageView::bar_of_table(const protocol::PageBlock& block) const {
  Bar out;
  if (block.filter_bar && is_stream(block)) {
    // A stream's bar (D257): over the rows the menu holds of it; drawn with none yet too (D262), so that a page's
    // focus does not depend on whether another view already watched the stream.
    const Json* body = drawn(block).body;
    out.key = cell_base(block);
    out.bar = &*block.filter_bar;
    out.rows = body != nullptr && body->contains("rows") && (*body)["rows"].is_array() ? &(*body)["rows"] : no_rows();
    return out;
  }
  const Json* table = block.filter_bar ? table_of(block) : nullptr;
  if (table == nullptr && block.filter_bar && block.page && block.kind == protocol::BlockKind::component &&
      block.component == protocol::Component::table) {
    // A table read a page at a time keeps its bar before its first page too, as a stream's (D262, D333): the
    // space filters, and a page's focus does not wait on the space's answer.
    out.key = cell_base(block);
    out.bar = &*block.filter_bar;
    out.rows = no_rows();
    return out;
  }
  if (table == nullptr || ((*table)["rows"].empty() && !block.page)) {
    return out;  // (a table read a page at a time keeps its bar with no rows: its filters chose none, D254)
  }
  out.key = cell_base(block);
  out.bar = &*block.filter_bar;
  out.rows = &(*table)["rows"];
  return out;
}

PageView::Bar PageView::bar_of_master() const {
  Bar out;
  const protocol::PageMaster* m = master();
  if (m == nullptr || !m->filter_bar) {
    return out;
  }
  const Json* body = master_body();
  const bool listed = body != nullptr && body->is_object() && body->contains("rows") && (*body)["rows"].is_array();
  if (!m->page && (!listed || (*body)["rows"].empty())) {
    return out;
  }
  // A list read a page at a time keeps its bar with no rows, and before its first page (D254, D333).
  out.key = "master:" + master_name(*m);
  out.bar = &*m->filter_bar;
  out.rows = listed ? &(*body)["rows"] : no_rows();
  return out;
}

std::vector<std::pair<std::string, std::string>> PageView::bar_choices(const Bar& bar, std::size_t i) const {
  std::vector<std::pair<std::string, std::string>> out;
  const protocol::FilterOption& f = (*bar.bar->filters)[i];
  if (f.choices) {
    for (const protocol::Choice& c : *f.choices) {
      out.emplace_back(c.value, c.label.empty() ? c.value : c.label);
    }
    return out;
  }
  if (f.choices_from) {
    const Json* body = latest(f.choices_from->topic);
    if (body != nullptr && f.choices_from->field) {
      body = body->is_object() && body->contains(*f.choices_from->field) ? &(*body)[*f.choices_from->field] : nullptr;
    }
    for (std::size_t k = 0; body != nullptr && body->is_array() && k < body->size() && out.size() < 32; ++k) {
      const Json& v = (*body)[k];
      if (v.is_string() && !v.get_ref<const std::string&>().empty()) {
        out.emplace_back(v.get<std::string>(), v.get<std::string>());
      } else if (v.is_object() && !cell_words(v, "value").empty()) {
        out.emplace_back(cell_words(v, "value"), cell_words(v, "label").empty() ? cell_words(v, "value") : cell_words(v, "label"));
      }
    }
    return out;
  }
  for (const std::string& v : filter_choices(*bar.rows, f.column)) {
    out.emplace_back(v, v);
  }
  return out;
}

PageView::Bar PageView::bar_of(const Focus& f) const {
  return f.block != nullptr ? bar_of_table(*f.block) : bar_of_master();
}

std::vector<std::size_t> PageView::shown_rows(const protocol::PageBlock& block, const Json& rows) const {
  if (const Bar bar = bar_of_table(block); bar && !block.page) {  // a page at a time: the space filtered (D254)
    const auto state = filters_.find(bar.key);
    return visible_rows(rows, *bar.bar, state != filters_.end() ? state->second : FilterState{});
  }
  std::vector<std::size_t> all;
  for (std::size_t r = 0; r < rows.size(); ++r) {
    all.push_back(r);
  }
  return all;
}

std::vector<std::string> PageView::bar_parts(const Bar& bar) const {
  std::vector<std::string> parts;
  const std::size_t filters = bar.bar->filters ? bar.bar->filters->size() : 0;
  for (std::size_t i = 0; i < filters; ++i) {
    parts.push_back("f" + std::to_string(i));
  }
  if (bar.bar->sort && !bar.bar->sort->empty()) {
    parts.emplace_back("sort");
    parts.emplace_back("dir");
  }
  if (bar.bar->search) {
    parts.emplace_back("search");
  }
  const auto state = filters_.find(bar.key);
  const FilterState none;
  const FilterState& st = state != filters_.end() ? state->second : none;
  if (narrowed(*bar.bar, st) && visible_rows(*bar.rows, *bar.bar, st).empty()) {
    parts.emplace_back("clear");
  }
  return parts;
}

void PageView::push_bar(const Bar& bar, const protocol::PageBlock* block) {
  if (!bar) {
    return;
  }
  const std::vector<std::string> parts = bar_parts(bar);
  for (std::size_t i = 0; i < parts.size(); ++i) {
    focus_.push_back({FocusKind::filter, bar.key + "/" + parts[i], i, block});
  }
}

void PageView::refocus(const std::string& id) {
  for (std::size_t i = 0; i < focus_.size(); ++i) {
    if (focus_[i].id == id) {
      page_focus_ = i;
      return;
    }
  }
}

Action PageView::filter_input(const Focus& f, Key key) {
  const Bar bar = bar_of(f);
  if (!bar) {
    return {};
  }
  const std::string part = f.id.substr(f.id.rfind('/') + 1);
  FilterState& st = filters_[bar.key];
  const int step = key == Key::left ? -1 : 1;
  const bool sideways = key == Key::left || key == Key::right;
  if (part[0] == 'f' && sideways) {
    // A filter's choices: All, then the values its rows hold, and the player's own though no row holds it now.
    const std::size_t i = static_cast<std::size_t>(std::stoul(part.substr(1)));
    std::vector<std::string> values;
    for (const auto& [value, words] : bar_choices(bar, i)) {
      values.push_back(value);
    }
    if (st.chosen.size() <= i) {
      st.chosen.resize(i + 1);
    }
    if (st.chosen[i] && std::find(values.begin(), values.end(), *st.chosen[i]) == values.end()) {
      values.push_back(*st.chosen[i]);
    }
    const std::ptrdiff_t at = st.chosen[i] ? std::find(values.begin(), values.end(), *st.chosen[i]) - values.begin() + 1
                                           : 0;
    const std::ptrdiff_t next = std::clamp<std::ptrdiff_t>(at + step, 0, static_cast<std::ptrdiff_t>(values.size()));
    st.chosen[i] = next == 0 ? std::nullopt : std::optional<std::string>(values[static_cast<std::size_t>(next - 1)]);
  } else if (part == "sort" && sideways) {
    const std::ptrdiff_t next = std::clamp<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(st.sort) + step, 0,
                                                           static_cast<std::ptrdiff_t>(bar.bar->sort->size()) - 1);
    if (static_cast<std::size_t>(next) != st.sort) {
      st.sort = static_cast<std::size_t>(next);
      st.reversed = false;
    }
  } else if (part == "dir" && (sideways || key == Key::activate)) {
    st.reversed = !st.reversed;
  } else if (part == "search" && key == Key::activate) {
    start_edit(EditKind::filter_search, f.id, st.search, 64, false, f.block);
    return {};
  } else if (part == "clear" && key == Key::activate) {
    st.chosen.clear();
    st.search.clear();
    const std::string to = bar.key + "/" + bar_parts(bar).front();
    rebuild();
    refocus(to);
    return {};
  } else {
    return {};
  }
  const std::string id = f.id;
  rebuild();
  refocus(id);
  return {};
}

// ---- Documents and report previews (G44, D251).

namespace {
std::optional<Colour> cell_tone(const Json& row, const Json& column, const char* part);  // below, with the drawers'
}  // namespace

bool PageView::listed(const std::string& key) const {
  // A document the page's list holds, as published, whatever its filter bar shows (invariant 2).
  const protocol::PageMaster* m = master();
  if (m == nullptr) {
    return false;
  }
  const Json* body = master_body();
  if (body == nullptr || !body->is_object() || !body->contains("rows") || !(*body)["rows"].is_array()) {
    return false;
  }
  for (const Json& row : (*body)["rows"]) {
    if (row.is_object() && cell_words(row, m->key) == key && member_key(m->detail, key)) {
      return true;
    }
  }
  return false;
}

// Whether a document's link leads somewhere here: to a row of the page's own list, or, with a page of its own (1.34,
// D409), to a page of the space this view shows, one with a list; whether the row is there only that list knows.
bool PageView::leads(const DocSpan& span) const {
  if (span.style != DocSpan::Style::link) {
    return false;
  }
  if (span.page.empty() || span.page == current().id) {
    return listed(span.doc);
  }
  return std::any_of(pages_->pages.begin(), pages_->pages.end(), [&](const protocol::Page& page) {
    return page.id == span.page && page.master && present(page.id);
  });
}

void PageView::push_doc_links(const protocol::PageBlock& block) {
  const std::string topic = topic_of(block);
  const auto found = topics_.find(topic);
  if (found == topics_.end()) {
    return;
  }
  const DocumentView doc = parse_document(found->second);
  std::size_t n = 0;
  const auto spans = [&](const std::vector<DocSpan>& list) {
    for (const DocSpan& sp : list) {
      if (leads(sp)) {
        doc_links_.push_back({sp.doc, sp.heading, sp.text, sp.page == current().id ? std::string() : sp.page});
        focus_.push_back({FocusKind::link, topic + "/" + std::to_string(n++), doc_links_.size() - 1, &block});
      }
    }
  };
  for (const DocBlock& b : doc.blocks) {
    spans(b.spans);
    for (const auto& item : b.items) {
      spans(item);
    }
  }
}

void PageView::push_parts(const protocol::PageBlock& block) {
  const Json* body = drawn(block).body;
  if (body == nullptr || !body->contains("parts") || !(*body)["parts"].is_array()) {
    return;
  }
  const Json& parts = (*body)["parts"];
  for (std::size_t i = 0; i < parts.size(); ++i) {
    const Json& part = parts[i];
    if (part.is_object() && part.contains("optional") && part["optional"] == true &&
        !cell_words(part, "id").empty() && !cell_words(part, "label").empty()) {
      focus_.push_back({FocusKind::part, *block.topic + "/" + cell_words(part, "id"), i, &block});
    }
  }
}

Action PageView::follow_link(const Focus& f) {
  if (f.index >= doc_links_.size()) {
    return {};
  }
  const DocLink to = doc_links_[f.index];
  if (!to.page.empty()) {
    // A row of another page's list (1.34, D409): its page opened, every row of its list shown, and the row chosen once
    // the list has it.
    if (!open_row(to.page, to.doc)) {
      return {};
    }
    Action opened;
    opened.kind = Action::Kind::opened_page;
    opened.page = to.page;
    return opened;
  }
  doc_heading_ = to.heading;  // scrolled to once its document is laid out
  scroll_ = 0;
  choose(to.doc);
  // Focus on the chosen document's row, where the player now is; the page shows what the link asked, the document's
  // top or its heading, as after the wheel, until a key moves focus again.
  refocus_name_.clear();
  if (const protocol::PageMaster* m = master(); m != nullptr && scope_ == Scope::page) {
    for (std::size_t i = 0; i < focus_.size(); ++i) {
      if (focus_[i].kind == FocusKind::master_row && focus_[i].id == master_name(*m) + "/" + to.doc) {
        page_focus_ = i;
        break;
      }
    }
  }
  follow_ = false;
  return {};
}

namespace {

// A file name a report's share may give (D263): 1 to 64 of a-z, 0-9, -, _ and ., ending .txt, so no path.
bool share_file_ok(std::string_view name) {
  if (name.size() < 5 || name.size() > 64 || !name.ends_with(".txt")) {
    return false;
  }
  return std::all_of(name.begin(), name.end(), [](char ch) {
    return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.';
  });
}

constexpr std::size_t kShareTextMax = 262144;  // a share's text: at most 256 KiB, a frame's bound (D263)
constexpr std::size_t kShareWordsMax = 400;    // the space's blocked words, or its answer to a Save

}  // namespace

const Json* PageView::shared(const protocol::PageBlock& block, std::string& blocked) const {
  blocked.clear();
  const Json* body = drawn(block).body;
  if (body == nullptr || !body->is_object() || !body->contains("share") || !(*body)["share"].is_object()) {
    return nullptr;  // nothing to share yet: Copy and Save greyed (invariant 2)
  }
  const Json& share = (*body)["share"];
  if (share.contains("blocked")) {
    const std::string words = cell_words(share, "blocked");
    blocked = words.size() <= kShareWordsMax ? words : std::string();
    return nullptr;
  }
  if (!share.contains("text") || !share["text"].is_string() || share["text"].get_ref<const std::string&>().empty() ||
      share["text"].get_ref<const std::string&>().size() > kShareTextMax || !share_file_ok(cell_words(share, "file"))) {
    return nullptr;  // a share GraceUI does not take is dropped
  }
  return &share;
}

Action PageView::press_share(const Focus& f) {
  if (block_greyed(f.block) || f.block == nullptr || !f.block->share) {
    return {};  // a greyed page's controls are inert (D188)
  }
  std::string blocked;
  const Json* share = shared(*f.block, blocked);
  if (share == nullptr) {
    return {};
  }
  if (f.index == 0) {
    // Copy: the space's text on the clipboard, as it gave it, on this press alone (PV7); GraceUI keeps no copy.
    clipboard_ = (*share)["text"].get<std::string>();
    has_clipboard_ = true;
    copied_until_[f.id] = now_ms_ + 2000;
    return {};
  }
  if (share_busy_.contains(f.id)) {
    return {};  // its answer is awaited
  }
  refusals_.erase(f.id);
  share_said_.erase(f.id);
  share_refused_.erase(f.id);
  share_busy_.insert(f.id);
  Action action;
  action.kind = Action::Kind::command;
  action.command.space = pages_->space;
  action.command.name = *f.block->share->save;
  action.command.args = Json::object();  // the space writes the file where it keeps its own (D263)
  return action;
}

Action PageView::flip_part(const Focus& f) const {
  if (block_greyed(f.block) || f.block == nullptr || !f.block->command) {
    return {};  // a greyed page's switches do nothing (D188)
  }
  const Json* body = drawn(*f.block).body;
  if (body == nullptr || !body->contains("parts") || !(*body)["parts"].is_array() ||
      f.index >= (*body)["parts"].size()) {
    return {};
  }
  const Json& part = (*body)["parts"][f.index];
  const bool included = !(part.contains("included") && part["included"] == false);
  Action action;
  action.kind = Action::Kind::command;
  action.command.space = pages_->space;
  action.command.name = *f.block->command;
  action.command.args = Json::object({{"id", cell_words(part, "id")}, {"on", !included}});
  return action;  // the space's next body shows it (invariant 1)
}

Action PageView::toggle_cell(const Focus& f) const {
  // Its table as drawn: a family's member (D215) or a page's rows (D254) as well as a topic's own body.
  const Json* table = f.block != nullptr ? table_of(*f.block) : nullptr;
  if (table == nullptr || block_greyed(f.block)) {
    return {};  // a greyed page's controls are inert (D188)
  }
  const Json& body = *table;
  for (const Json& column : body["columns"]) {
    const Json* sw = switch_of(column);
    if (sw == nullptr || !column.contains("id") || !column["id"].is_string() || f.index >= body["rows"].size()) {
      continue;
    }
    const Json& row = body["rows"][f.index];
    const bool on = cell_words(row, column["id"].get<std::string>()) == (*sw)["on"].get<std::string>();
    Action action;
    action.kind = Action::Kind::command;
    action.command.space = pages_->space;
    action.command.name = (*sw)["command"].get<std::string>();
    const std::string key = (*sw)["key"].get<std::string>();
    action.command.args = Json::object({{key, row.contains(key) ? row[key] : Json()}, {"on", !on}});
    return action;
  }
  return {};
}

void PageView::focus_rail(bool switcher) {
  scope_ = Scope::rail;
  rail_focus_ = rail_index_of_page();
  if (switcher && !rail_.empty() && rail_[0].kind == RailEntry::Kind::switcher) {
    rail_focus_ = 0;
  }
}

Action PageView::follow(const RailLink& link) const {
  Action action;
  if (!link.space.empty()) {
    action.kind = Action::Kind::switch_space;
    action.space = link.space;
    action.page = link.page;
  }
  return action;
}

void PageView::keep_aim() {
  if (aim_kept_ || hits_.empty()) {
    return;
  }
  aim_kept_ = true;
  unseen_ = scope_ == Scope::page && focus_unseen() ? name_of(Scope::page, page_focus_) : std::string();
  aimed_.clear();
  aimed_.reserve(hits_.size());
  const std::vector<std::string> on_rail = names_of(Scope::rail);
  const std::vector<std::string> on_page = names_of(Scope::page);
  for (const Hit& h : hits_) {
    const std::vector<std::string>* of = h.scope == Scope::rail ? &on_rail : h.scope == Scope::page ? &on_page : nullptr;
    aimed_.push_back(of != nullptr && h.index < of->size() ? (*of)[h.index] : std::string());
  }
}

void PageView::aim_again() {
  if (!aim_kept_) {
    return;
  }
  std::unordered_map<std::string, std::size_t> on_rail;
  std::unordered_map<std::string, std::size_t> on_page;
  const auto place = [&](Scope scope, std::unordered_map<std::string, std::size_t>& at) {
    std::vector<std::string> names = names_of(scope);
    for (std::size_t i = 0; i < names.size(); ++i) {
      at.emplace(std::move(names[i]), i);
    }
  };
  place(Scope::rail, on_rail);
  if (page_ == aimed_page_) {  // on another page nothing of this one's is meant
    place(Scope::page, on_page);
  }
  for (std::size_t i = 0; i < hits_.size() && i < aimed_.size(); ++i) {
    Hit& h = hits_[i];
    if (h.scope != Scope::rail && h.scope != Scope::page) {
      continue;
    }
    const auto& at = h.scope == Scope::rail ? on_rail : on_page;
    const auto found = at.find(aimed_[i]);
    h.index = found != at.end() ? found->second : kNone;  // gone: a press there is on nothing
  }
}

// Every element's name, one that comes twice told apart by its turn.
std::vector<std::string> PageView::names_of(Scope scope) const {
  const std::size_t count = scope == Scope::rail ? rail_.size() : focus_.size();
  std::vector<std::string> names;
  names.reserve(count);
  std::unordered_map<std::string, std::size_t> turns;
  for (std::size_t i = 0; i < count; ++i) {
    std::string name = name_of(scope, i);
    if (const std::size_t turn = turns[name]++; turn > 0) {
      name += "\n" + std::to_string(turn);
    }
    names.push_back(std::move(name));
  }
  return names;
}

void PageView::forget_members() {
  std::vector<std::string> families = row_families_;
  if (const protocol::PageMaster* m = master(); m != nullptr) {
    families.push_back(m->detail);
  }
  std::optional<std::vector<std::string>> wanted;  // asked for only if a member of one is held
  const auto sweep = [&](auto& held, const std::string& prefix) {
    for (auto at = held.lower_bound(prefix); at != held.end() && at->first.rfind(prefix, 0) == 0;) {
      if (!wanted) {
        wanted = component_topics();
      }
      at = std::find(wanted->begin(), wanted->end(), at->first) == wanted->end() ? held.erase(at) : std::next(at);
    }
  };
  for (const std::string& family : families) {
    sweep(topics_, family + "/");
    sweep(pending_, family + "/");
  }
  held_new_ = pending_.empty() ? 0 : held_new_;
}

void PageView::rebuild() {
  keep_aim();
  build_stops();
  let_edit_go();
  aim_again();
}

// An editor's Reset came or went with what the player typed or let go of since the stops were built (D436).
void PageView::follow_edits() {
  if (std::any_of(editors_.begin(), editors_.end(),
                  [](const auto& e) { return e.second.reset_shown && *e.second.reset_shown != e.second.dirty(); })) {
    rebuild();
  }
}

void PageView::build_stops() {
  using Kind = RailEntry::Kind;
  for (auto& [topic, st] : editors_) {
    st.reset_shown.reset();  // the open page's are set below
  }
  stops_.clear();  // where they are is the next layout's word (D383)
  settle_tabs();  // a tab may come and go with what it is shown with (D432)
  settle_sections();  // and a section of the one shown (D443)
  if (const protocol::PageMaster* m = master(); m == nullptr || m->page || master_body() != nullptr) {
    list_due_ = 0;
    list_wait_.clear();
  } else if (const std::string list = current().id + "\n" + master_topic(); list_wait_ != list) {
    list_wait_ = list;
    list_due_ = wait_from_now();
  }
  // Another scope: a map's or a graph's chosen thing let go, not kept for a return to the scope before (D365).
  if (const auto at = map_chosen_.find(current().id);
      at != map_chosen_.end() && current().scoped.value_or(false) && at->second.scope != scope_id()) {
    map_chosen_.erase(at);
  }
  rail_.clear();
  if (!context_.switcher.empty()) {
    rail_.push_back({Kind::switcher, 0});
  }
  for (std::size_t h = 0; h < context_.head.size(); ++h) {
    rail_.push_back({Kind::head, h});
  }
  const std::string& category = current().category;
  for (std::size_t c = 0; c < pages_->categories.size(); ++c) {
    std::vector<std::size_t> listed;
    for (const std::string& id : pages_->categories[c].pages) {
      for (std::size_t p = 0; p < pages_->pages.size(); ++p) {
        if (pages_->pages[p].id == id && present(id)) {
          listed.push_back(p);
        }
      }
    }
    if (listed.empty()) {
      continue;  // every page of it ships in a later increment
    }
    if (listed.size() == 1 && pages_->pages[listed[0]].name == pages_->categories[c].name && !pages_->pages[listed[0]].tag) {
      rail_.push_back({Kind::page, listed[0], true, c});  // "Home" once, not "Home" under "Home" (D387)
      continue;
    }
    rail_.push_back({Kind::category, c});
    if (pages_->categories[c].id == category) {  // the accordion: the open category's pages
      for (const std::size_t p : listed) {
        rail_.push_back({Kind::page, p});
      }
    }
  }
  for (std::size_t f = 0; f < context_.foot.size(); ++f) {
    rail_.push_back({Kind::foot, f});
  }
  focus_.clear();
  doc_links_.clear();
  const protocol::Page& page = current();
  for (std::size_t a = 0; page.actions && a < page.actions->size(); ++a) {
    focus_.push_back({FocusKind::action, (*page.actions)[a].id, a});
  }
  if (const Setting* behind = greyed_setting(page.id); behind != nullptr) {  // its band's link (D389)
    focus_.push_back({FocusKind::greyed, behind->key, by_key_.at(behind->key)});
  }
  if (const protocol::PageMaster* m = master(); m != nullptr) {
    // The master list's filter bar (D250), then its rows (D215), before its detail: by the list's topic and each row's
    // key.
    push_bar(bar_of_master(), nullptr);
    const Paged* paged = m->page ? paged_of(master_name(*m)) : nullptr;
    if (paged != nullptr && paged->fresh) {
      focus_.push_back({FocusKind::paging, master_name(*m) + "/fresh", 0});  // "New rows · Show" (D254)
    }
    const auto rows = master_rows();
    for (std::size_t r = 0; r < rows.size(); ++r) {
      focus_.push_back({FocusKind::master_row, master_name(*m) + "/" + rows[r].first, r});
    }
    if (paged != nullptr && !paged->next.empty() && !paged->loading) {
      focus_.push_back({FocusKind::paging, master_name(*m) + "/more", 0});  // Show more (D254)
    }
  }
  // A master page with no row chosen draws no detail: its tabs and sections are no focus stops then (D215).
  const bool detail = master() == nullptr || !chosen().empty();
  for (std::size_t t = 0; detail && tabbed() && t < page.tabs->size(); ++t) {
    if (tab_shows(t)) {
      focus_.push_back({FocusKind::tab, (*page.tabs)[t].id, t});  // a flow's steps take no focus: its buttons move it
    }
  }
  const auto& list = detail ? sections() : no_sections_;
  for (std::size_t i = 0; i < list.size(); ++i) {
    const protocol::PageSection& section = list[i];
    if (!draws(section)) {
      continue;
    }
    if (folds(section)) {
      focus_.push_back({FocusKind::section, section.id, i});
    }
    const auto push_actions = [&] {
      for (std::size_t a = 0; section.actions && a < section.actions->size(); ++a) {  // its own actions (D202)
        focus_.push_back({FocusKind::section_action, section.id + "/" + (*section.actions)[a].id, i, nullptr, a});
      }
    };
    if (!page.flow) {
      push_actions();
    }
    if (collapsed_.count(page.id + "/" + section.id) != 0) {
      continue;
    }
    const auto add_blocks = [&](const std::vector<protocol::PageBlock>& blocks, bool advanced) {
      for (std::size_t b = 0; b < blocks.size(); ++b) {
        const protocol::PageBlock& block = blocks[b];
        if (block.kind == protocol::BlockKind::editor && block.editor) {
          // An editor (D217): its buttons, its draft's notes and button, then its fields, a list's items and its Add, and
          // a draft's Use this and Keep mine under each field it proposes for.
          const std::string eid = form_id(section, b, advanced);
          const std::string topic = topic_of(block);
          const auto body = topics_.find(topic);
          EditorDocument doc;
          if (topic.empty() || body == topics_.end() || !EditorDocument::parse(body->second, doc)) {
            continue;  // nothing published yet: nothing to focus
          }
          EditorState& st = editors_[topic];
          st.reset_shown = doc.nothing_saved && !doc.fields.empty() && block.editor->reset
                               ? std::optional<bool>(st.dirty())
                               : std::nullopt;
          const auto stop = [&](EditorPart part, const std::string& rest, std::size_t index = 0, std::size_t sub = 0) {
            Focus f{FocusKind::editor, eid + "/" + rest, index, &block, sub};
            f.part = static_cast<std::uint8_t>(part);
            focus_.push_back(std::move(f));
          };
          const protocol::EditorBlock& ed = *block.editor;
          if (st.conflict) {
            stop(EditorPart::reload, "reload");
          }
          if (doc.fields.empty()) {
            continue;  // no field: nothing to save, check, draft or reset (D385)
          }
          stop(EditorPart::save, "save");
          if (ed.check) stop(EditorPart::check, "check");
          if (ed.restore && !doc.nothing_saved) stop(EditorPart::restore, "restore");
          if (ed.reset && (!doc.nothing_saved || st.dirty())) stop(EditorPart::reset, "reset");  // (D436)
          if (ed.draft) {
            stop(EditorPart::notes, "notes");
            stop(EditorPart::draft, "draft");
            if (!st.draft.empty()) {
              stop(EditorPart::use_all, "use_all");
            }
          }
          for (std::size_t k = 0; k < doc.fields.size(); ++k) {
            const EditorField& field = doc.fields[k];
            if (field.kind == FieldKind::shown) {
              continue;
            }
            if (field.kind == FieldKind::list) {
              const Json& items = st.value(field);
              const std::size_t n = items.is_array() ? items.size() : 0;
              for (std::size_t i = 0; i < n; ++i) {
                stop(EditorPart::item, "i/" + field.id + "/" + std::to_string(i), k, i);
              }
              if (field.locked.empty() && (field.max_items == 0 || n < field.max_items)) {
                stop(EditorPart::add, "add/" + field.id, k);
              }
            } else {
              stop(EditorPart::field, "f/" + field.id, k);
            }
            if (st.draft.count(field.id) != 0) {
              stop(EditorPart::use, "use/" + field.id, k);
              stop(EditorPart::keep, "keep/" + field.id, k);
            }
          }
          continue;
        }
        if (block.kind == protocol::BlockKind::document) {
          push_doc_links(block);  // its links, in reading order (D251)
          continue;
        }
        if (block.kind == protocol::BlockKind::component && block.component == protocol::Component::map) {
          // A map (D303): one stop, once its revision is published (invariant 2).
          const std::string id = prop_text(block, "map");
          const auto body = block.topic ? topics_.find(*block.topic) : topics_.end();
          if (!id.empty() && body != topics_.end() && body->second.is_object() && body->second.contains("rev")) {
            focus_.push_back({FocusKind::map, id, 0, &block});
            // Its legend's entries, a published layer's each, and its timeline where items carry times (D312).
            if (const protocol::MapInfo* info = map_info(id); info != nullptr) {
              MapLayerState& st = map_layer_state_[id];
              st.drawn = map_layers_of(*info, st);
              st.placement.clear();  // its indices were the old layers': placed again at the next layout
              const auto& layers = info->layers.value_or(std::vector<protocol::MapLayer>{});
              for (std::size_t l = 0; l < layers.size(); ++l) {
                if (topics_.find(layers[l].topic) != topics_.end()) {
                  focus_.push_back({FocusKind::map_layer, id + "/" + layers[l].id, l, &block});
                }
              }
              if (st.timed) {
                focus_.push_back({FocusKind::map_time, id, 0, &block});
              }
            }
          }
          continue;
        }
        if (block.kind == protocol::BlockKind::component && block.component == protocol::Component::graph) {
          // A graph (D362): one stop once its topic is published (invariant 2), then its legend's kinds and, where its
          // nodes span more than one time, its range's two ends, as the browser's.
          const std::string id = prop_text(block, "graph");
          const protocol::GraphInfo* info = graph_info(id);
          if (GraphState* st = info != nullptr ? graph_read(id, block) : nullptr; st != nullptr) {
            focus_.push_back({FocusKind::graph, id, 0, &block});
            // Its chains' rows (1.30, proposal 0021 §2.8): one stop each, a chain none of whose steps is shown none.
            for (std::size_t c = 0; c < st->steps.size() && c < st->layout.chains.size(); ++c) {
              if (!graph_row(*st, c).empty()) {
                focus_.push_back({FocusKind::graph_chain, id + "/" + st->layout.chains[c], c, &block});
              }
            }
            for (std::size_t k = 0; k < info->kinds.size(); ++k) {
              if (!holds_kind(*st, info->kinds[k].id)) {
                continue;  // of a kind there is none of, no word (D423)
              }
              focus_.push_back({FocusKind::graph_kind, id + "/" + info->kinds[k].id, k, &block});
            }
            if (st->layout.axis.size() > 1) {
              focus_.push_back({FocusKind::graph_from, id, 0, &block});
              focus_.push_back({FocusKind::graph_to, id, 1, &block});
            }
          }
          continue;
        }
        if (block.kind == protocol::BlockKind::component && block.component == protocol::Component::report_preview &&
            (block.command || block.share)) {
          if (block.command) {
            push_parts(block);  // its optional parts' switches (D251)
          }
          std::string blocked;
          if (block.share && block.topic && shared(block, blocked) != nullptr) {
            // Its Copy and Save (D263), once the space has published a text to share; greyed and no stop before.
            if (block.share->copy.value_or(false)) {
              focus_.push_back({FocusKind::share, *block.topic + "/copy", 0, &block});
            }
            if (block.share->save) {
              focus_.push_back({FocusKind::share, *block.topic + "/save", 1, &block});
            }
          }
          continue;
        }
        if (block.kind == protocol::BlockKind::form) {
          // A form (D195): each of its fields a focus stop, then its button (G38 (a)).
          const std::string form = form_of(block, section, b, advanced);
          for (std::size_t k = 0; block.fields && k < block.fields->size(); ++k) {
            focus_.push_back({FocusKind::form_field, form + "/" + (*block.fields)[k].id, k, &block});
          }
          focus_.push_back({FocusKind::form_submit, form, 0, &block});
          continue;
        }
        if (is_stream(block)) {
          push_bar(bar_of_table(block), &block);  // a stream's filter bar (D257): its rows themselves take no focus
          continue;
        }
        if (block.page && table_of(block) == nullptr) {
          push_bar(bar_of_table(block), &block);  // its bar before its first page (D333)
          continue;
        }
        if (const Json* table = table_of(block); table != nullptr) {
          // A table's rows: each row's switch, if it has a switch column (D181), then its row actions (D192), each a
          // focus stop of its own, by the row's key.
          const Json* sw = nullptr;
          for (const Json& column : (*table)["columns"]) {
            if ((sw = switch_of(column)) != nullptr) {
              break;  // one switch column a table
            }
          }
          const std::size_t actions = block.row_actions ? block.row_actions->size() : 0;
          push_bar(bar_of_table(block), &block);  // its filter bar first (D250), then its rows as they show
          const Paged* paged = block.page ? paged_of(cell_base(block)) : nullptr;
          if (paged != nullptr && paged->fresh) {
            focus_.push_back({FocusKind::paging, cell_base(block) + "/fresh", 0, &block});  // "New rows · Show" (D254)
          }
          const std::vector<std::string> drawer_ids = drawer_columns_of(block, *table);
          for (const std::size_t r : shown_rows(block, (*table)["rows"])) {
            const Json& row = (*table)["rows"][r];
            if (row.is_object() && (!row_member(block, row).empty() ||
                                    std::any_of(drawer_ids.begin(), drawer_ids.end(), [&](const std::string& id) {
                                      return !cell_words(row, id).empty();
                                    }))) {
              // The row itself first, where its table has drawer columns and it fills one: Enter opens its drawer
              // (D256, D262).
              focus_.push_back({FocusKind::drawer, cell_base(block) + "/" + row_key(block, row, r), r, &block});
            }
            if (sw != nullptr) {
              const std::string id = row.is_object() ? cell_words(row, (*sw)["key"].get<std::string>()) : std::string();
              focus_.push_back(
                  {FocusKind::cell, cell_base(block) + "/" + (id.empty() ? std::to_string(r) : id), r, &block});
            }
            // Its row secret (D194), set in game since G38 (a): a row that takes one and has a key.
            if (block.row_secret && row.is_object() && cell_words(row, block.row_secret->column) != "none" &&
                !cell_words(row, block.row_secret->key).empty()) {
              focus_.push_back({FocusKind::row_secret, secret_id(block, row, r), r, &block});
            }
            for (std::size_t a = 0; a < actions; ++a) {
              const protocol::RowAction& act = (*block.row_actions)[a];
              if (row.is_object() && !cell_words(row, act.key).empty()) {  // a row with no key takes no actions (D209)
                focus_.push_back({FocusKind::row_action, row_action_id(block, row, r, act), r, &block, a});
              }
            }
          }
          if (paged != nullptr && !paged->next.empty() && !paged->loading) {
            focus_.push_back({FocusKind::paging, cell_base(block) + "/more", 0, &block});  // Show more (D254)
          }
          continue;
        }
        for (const std::string& key : block.keys.value_or(std::vector<std::string>{})) {
          if (block.kind == protocol::BlockKind::shortcuts && !present(settings_[by_key_.at(key)].home)) {
            continue;  // a shortcut to a page of a later increment
          }
          focus_.push_back({block.kind == protocol::BlockKind::shortcuts ? FocusKind::shortcut : FocusKind::setting, key,
                            by_key_.at(key)});
        }
      }
    };
    add_blocks(section.blocks, false);
    if (section.advanced && !section.advanced->empty()) {
      focus_.push_back({FocusKind::advanced, section.id, i});
      if (advanced_open_.count(page.id + "/" + section.id) != 0) {
        add_blocks(*section.advanced, true);
      }
    }
    if (page.flow) {
      push_actions();  // under what they are pressed for (D422)
    }
  }
  if (page.flow && page.tabs && !page.tabs->empty()) {
    // A flow's buttons (D278), under its step: Back but on its first step, Skip on an optional one, then Next, or Done on
    // its last.
    if (tab_ > 0) {
      focus_.push_back({FocusKind::flow, "back", 0});
    }
    if (flow_optional(tab_)) {
      focus_.push_back({FocusKind::flow, "skip", 1});
    }
    focus_.push_back({FocusKind::flow, tab_ + 1 >= page.tabs->size() ? "done" : "next", 2});
  }
  for (std::size_t r = 0; relates() && r < page.related.size(); ++r) {
    if (link_to(page.related[r]).page == nullptr) {
      continue;
    }
    focus_.push_back({FocusKind::related, page.related[r], r});
  }
  page_focus_ = std::min(page_focus_, focus_.empty() ? std::size_t{0} : focus_.size() - 1);
  rail_focus_ = std::min(rail_focus_, rail_.empty() ? std::size_t{0} : rail_.size() - 1);
  if (map_focus_pending_) {
    // Opened by a page key (D306), or a page that starts with a picture (D381), and no key or press has moved focus
    // since: its first map or graph, once it is published; with focus on the rail still, for when it moves in.
    for (std::size_t i = 0; i < focus_.size(); ++i) {
      if (focus_[i].kind == FocusKind::map || focus_[i].kind == FocusKind::graph) {
        page_focus_ = i;
        map_focus_pending_ = false;
        break;
      }
    }
  }
}

// Whether the page shows its tabs: one alone is no choice (D423), and a flow's are its steps.
bool PageView::tabbed() const {
  const protocol::Page& page = current();
  return !page.flow && page.tabs && tabs_shown() > 1;
}

// Whether a section folds: in a flow only one that starts folded, for a step is read from its top down (D422).
bool PageView::folds(const protocol::PageSection& section) const {
  return !current().flow || section.collapsed.value_or(false);
}

// Whether the page draws its Related card: a flow on its last step alone, so that nothing leads out of it before (D422).
bool PageView::relates() const {
  const protocol::Page& page = current();
  return !page.flow || !page.tabs || tab_ + 1 >= page.tabs->size();
}

bool PageView::holds_kind(const GraphState& st, std::string_view kind) {
  return std::any_of(st.body.nodes.begin(), st.body.nodes.end(), [&](const GraphNode& n) { return n.kind == kind; });
}

void PageView::focus_first_control() {
  // The page's first control past its section labels and tabs (§5.7), and past its header's actions, which ↑ reaches,
  // so that a stray Enter after the menu opens does not act (D262). With none above Related (a page whose controls
  // come with a topic, or that has none), its first section label or tab, at its top, rather than the Related card at
  // its foot (D256), and never a header action, where focus would stay once the controls came; a header action only
  // on a page with no other stop above Related.
  // On a flow (D278), a step with no control of its own focuses its Next or Done, never Back.
  page_focus_ = 0;
  std::size_t first_action = focus_.size();
  std::size_t first_label = focus_.size();
  std::size_t forward = focus_.size();
  for (std::size_t i = 0; i < focus_.size(); ++i) {
    if (focus_[i].kind == FocusKind::related) {
      break;
    }
    if (focus_[i].kind == FocusKind::action) {
      first_action = std::min(first_action, i);
      continue;
    }
    if (focus_[i].kind == FocusKind::flow) {
      if (focus_[i].index == 2) {
        forward = i;
      }
      continue;
    }
    if (focus_[i].kind != FocusKind::section && focus_[i].kind != FocusKind::tab) {
      page_focus_ = i;
      return;
    }
    first_label = std::min(first_label, i);
  }
  if (forward < focus_.size()) {
    page_focus_ = forward;
  } else if (first_label < focus_.size()) {
    page_focus_ = first_label;
  } else if (first_action < focus_.size()) {
    page_focus_ = first_action;
  }
}

std::size_t PageView::rail_index_of_page() const {
  for (std::size_t i = 0; i < rail_.size(); ++i) {
    if (rail_[i].own_page() && rail_[i].index == page_) {
      return i;
    }
  }
  for (std::size_t i = 0; i < rail_.size(); ++i) {
    if (rail_[i].category() && pages_->categories[rail_[i].index].id == current().category) {
      return i;  // a flow, outside the rail (D278): its category's row
    }
  }
  return 0;
}

std::string PageView::focused() const {
  return name_of(scope_, scope_ == Scope::rail ? rail_focus_ : scope_ == Scope::top ? top_focus_ : page_focus_);
}

std::string PageView::name_of(Scope scope, std::size_t index) const {
  if (scope == Scope::top) {
    return index == kTopLive    ? "top:live"
           : index == kTopQuick ? "top:quick"
           : index == kTopScope ? "top:scope"
           : index == kTopBrowser ? "top:browser"
           : index == kTopAddress ? "top:address"
                                  : "search";  // the top bar's (D252, D254)
  }
  if (scope == Scope::rail) {
    if (index >= rail_.size()) {
      return "rail:";
    }
    const RailEntry& e = rail_[index];
    switch (e.kind) {
      case RailEntry::Kind::category: return "rail:" + pages_->categories[e.index].id;
      case RailEntry::Kind::page: return "rail:" + pages_->pages[e.index].id;
      case RailEntry::Kind::head: return "rail:" + context_.head[e.index].space + "/" + context_.head[e.index].page;
      case RailEntry::Kind::foot: return "rail:" + context_.foot[e.index].space + "/" + context_.foot[e.index].page;
      case RailEntry::Kind::switcher: return "rail:switcher";
    }
    return "rail:";
  }
  if (index >= focus_.size()) {
    return "";
  }
  static constexpr const char* kKind[] = {"action", "tab", "section", "advanced", "setting", "shortcut", "related",
                                          "cell", "row", "section-action", "field", "submit", "secret", "item", "editor",
                                          "filter", "link", "part", "paging", "drawer", "share", "flow", "map",
                                          "map-layer", "map-time", "graph", "graph-kind", "graph-from", "graph-to",
                                          "graph-chain", "greyed"};
  static_assert(std::size(kKind) == static_cast<std::size_t>(FocusKind::greyed) + 1,
                "a name for every focus kind");
  const Focus& f = focus_[index];
  return std::string(kKind[static_cast<int>(f.kind)]) + ":" + f.id;
}

std::vector<std::pair<std::string, PageView::Bounds>> PageView::all_bounds() const {
  std::vector<std::pair<std::string, Bounds>> out;
  out.reserve(hits_.size());
  for (const Hit& h : hits_) {
    out.emplace_back(name_of(h.scope, h.index), Bounds{h.rect, h.control.w > 0 ? h.control : h.rect, h.reach});
  }
  for (const auto& [name, at] : pick_rects_) {
    out.emplace_back(name, Bounds{at, at, at});  // a window's own, over the page (D502)
  }
  return out;
}

PageView::Bounds PageView::bounds_of(std::string_view name) const {
  for (const auto& [own, at] : pick_rects_) {
    if (own == name) {
      return Bounds{at, at, at};
    }
  }
  for (const Hit& h : hits_) {
    if (name_of(h.scope, h.index) == name) {
      return Bounds{h.rect, h.control.w > 0 ? h.control : h.rect, h.reach};
    }
  }
  return {};
}

// ---- Values.

std::string PageView::format(std::string_view key, const Json& v) const {
  const Setting* s = setting(key);
  if (s == nullptr) {
    return "";
  }
  switch (s->type) {
    case SettingType::bool_:
      return v.is_boolean() && v.get<bool>() ? "On" : "Off";
    case SettingType::integer:
    case SettingType::number:
    case SettingType::duration_s:
      return format_number(*s, v.is_number() ? v.get<double>() : 0.0);
    case SettingType::choice:
      for (const protocol::Choice& c : s->choices.value_or(std::vector<protocol::Choice>{})) {
        if (v.is_string() && c.value == v.get_ref<const std::string&>()) {
          return c.label;
        }
      }
      return "";
    case SettingType::tri_state:
      for (int i = 0; i < 3; ++i) {
        if (v.is_string() && v.get_ref<const std::string&>() == tri_value(*s, i)) {
          return tri_label(*s, i);
        }
      }
      return "";
    case SettingType::secret:
      return v.is_string() && !v.get_ref<const std::string&>().empty() ? "Set" : "Missing";  // §4.2.4's words
    case SettingType::text:
      if (s->choices_from && v.is_string() && v.get_ref<const std::string&>().empty() && s->default_ == Json("")) {
        return "Default";  // a picker whose default is none of its choices: the space's own default (D199)
      }
      if (s->choices_from && v.is_string()) {
        bool published = false;
        for (const protocol::Choice& c : live_choices(*s, published)) {
          if (c.value == v.get_ref<const std::string&>()) {
            return c.label;
          }
        }
      }
      return v.is_string() ? v.get<std::string>() : "";  // a value not in the list is still shown (D193)
    case SettingType::key_name:
      return v.is_string() ? v.get<std::string>() : "";
  }
  return "";
}

Action PageView::set(const Setting& s, Json v) {
  if (s.locked || greyed(s)) {
    return {};  // locked, or on a page its space has greyed (D188)
  }
  values_[s.key] = v;
  refusals_.erase(s.key);
  Action action;
  action.kind = Action::Kind::command;
  action.command.space = pages_->space;
  action.command.name = "settings.set";
  action.command.args = Json::object({{"key", s.key}, {"value", std::move(v)}});
  return action;
}

Action PageView::change(const Setting& s, int direction, bool shift) {
  const Json& v = value(s.key);
  switch (s.type) {
    case SettingType::bool_:
      return set(s, Json(!(v.is_boolean() && v.get<bool>())));
    case SettingType::integer:
    case SettingType::number:
    case SettingType::duration_s: {
      const double step = s.step.value_or(1.0) * (shift ? 10 : 1);
      double n = (v.is_number() ? v.get<double>() : 0.0) + direction * step;
      n = std::clamp(n, s.min_.value_or(n), s.max_.value_or(n));
      const double scale = std::pow(10.0, grid_decimals(s));  // on the store's grid (D266)
      n = std::round(n * scale) / scale;
      if (s.type == SettingType::integer) {
        return set(s, Json(static_cast<std::int64_t>(std::llround(n))));
      }
      return set(s, Json(n));
    }
    case SettingType::choice: {
      const auto& choices = s.choices.value_or(std::vector<protocol::Choice>{});
      if (choices.empty()) {
        return {};
      }
      std::size_t at = 0;
      for (std::size_t i = 0; i < choices.size(); ++i) {
        if (v.is_string() && choices[i].value == v.get_ref<const std::string&>()) {
          at = i;
        }
      }
      const std::size_t n = choices.size();
      const std::size_t next = (at + (direction > 0 ? 1 : n - 1)) % n;
      return set(s, Json(choices[next].value));
    }
    case SettingType::tri_state: {
      int at = 2;
      for (int i = 0; i < 3; ++i) {
        if (v.is_string() && v.get_ref<const std::string&>() == tri_value(s, i)) {
          at = i;
        }
      }
      return set(s, Json(tri_value(s, (at + (direction > 0 ? 1 : 2)) % 3)));
    }
    case SettingType::text:
      if (s.choices_from) {
        bool published = false;
        std::vector<protocol::Choice> choices = live_choices(s, published);
        if (choices.empty()) {
          return {};  // nothing to choose from yet (D193)
        }
        if (s.default_ == Json("")) {
          choices.insert(choices.begin(), protocol::Choice{"", "Default"});  // back to the space's default (D199)
        }
        const std::size_t n = choices.size();
        std::size_t next = direction > 0 ? 0 : n - 1;  // from a value not in the list: the first, or the last
        for (std::size_t i = 0; i < n; ++i) {
          if (v.is_string() && choices[i].value == v.get_ref<const std::string&>()) {
            next = (i + (direction > 0 ? 1 : n - 1)) % n;
          }
        }
        return set(s, Json(choices[next].value));
      }
      return {};
    case SettingType::key_name:
    case SettingType::secret:
      return {};  // GraceUI's own text field and key capture come with the in-game menu (v0.6, D57); the browser edits them
  }
  return {};
}

// ---- The mouse (§5.5).

const PageView::Hit* PageView::hit_at(float x, float y) const {
  const auto inside = [&](const Rect& r) { return x >= r.x && x < r.right() && y >= r.y && y < r.bottom(); };
  for (std::size_t i = hits_.size(); i-- > 0;) {  // the last drawn is on top
    if (inside(hits_[i].rect)) {
      return &hits_[i];
    }
  }
  // On nothing drawn: the nearest of the controls whose reach holds the press (D288), the last drawn if two are as near.
  const Hit* best = nullptr;
  float nearest = 0;
  for (std::size_t i = hits_.size(); i-- > 0;) {
    const Hit& h = hits_[i];
    if (!inside(h.reach)) {
      continue;
    }
    const float dx = std::max({h.rect.x - x, 0.0f, x - h.rect.right()});
    const float dy = std::max({h.rect.y - y, 0.0f, y - h.rect.bottom()});
    if (best == nullptr || dx * dx + dy * dy < nearest) {
      best = &h;
      nearest = dx * dx + dy * dy;
    }
  }
  return best;
}

bool PageView::take_press(Pointer& out) {
  if (!press_left_.has_value()) {
    return false;
  }
  const PressLeft made = std::move(*press_left_);
  press_left_.reset();
  const Hit* now = nullptr;
  for (const Hit& h : hits_) {  // an element may have more than one place: the one nearest to where it was
    if (h.scope == made.scope && name_of(h.scope, h.index) == made.name &&
        (now == nullptr || std::fabs(h.rect.y - made.rect.y) < std::fabs(now->rect.y - made.rect.y))) {
      now = &h;
    }
  }
  if (now == nullptr) {
    return false;
  }
  out = made.at;
  out.y += now->rect.y - made.rect.y;
  out.x += now->rect.x - made.rect.x;
  return true;
}

Action PageView::slide(float x) {
  const Setting* s = setting(drag_);
  if (s == nullptr || drag_track_.w <= 0 || s->locked) {
    return {};
  }
  const double lo = s->min_.value_or(0);
  const double hi = s->max_.value_or(1);
  const double t = std::clamp(static_cast<double>((x - drag_track_.x) / drag_track_.w), 0.0, 1.0);
  const double step = s->step.value_or(1.0);
  double n = lo + t * (hi - lo);
  n = step > 0 ? lo + std::round((n - lo) / step) * step : n;
  const double scale = std::pow(10.0, grid_decimals(*s));  // on the store's grid (D266)
  n = std::clamp(std::round(n * scale) / scale, lo, hi);
  const Json now = s->type == SettingType::integer ? Json(static_cast<std::int64_t>(std::llround(n))) : Json(n);
  const Json& was = value(s->key);
  if (was.is_number() && std::fabs(was.get<double>() - n) < 1e-9) {
    return {};  // the same value: nothing to send
  }
  return set(*s, now);
}

// A press on a scroll bar (D495): its own, whatever lies under it, and neither the focus nor an open field is touched,
// as with the wheel.
bool PageView::take_bar(const Pointer& in) {
  if (in.button != 0) {
    return false;
  }
  const bool choosing = capture_.kind == CaptureKind::choice;
  for (const Held which : {Held::choice, Held::master, Held::page}) {
    if ((which == Held::choice) != choosing) {
      continue;  // over a page's bars, its own alone
    }
    const ScrollBar& bar = which == Held::choice ? choice_bar_ : which == Held::master ? master_bar_ : page_bar_;
    if (bar.lane.h <= 0 || in.x < bar.lane.x || in.x >= bar.lane.right() || in.y < bar.lane.y ||
        in.y >= bar.lane.bottom()) {
      continue;
    }
    held_bar_ = which;
    const float at = which == Held::choice ? capture_.scroll : which == Held::master ? master_scroll_ : scroll_;
    const float thumb = bar.top + at / bar.most * bar.run;
    held_at_ = in.y >= thumb && in.y < thumb + bar.thumb ? in.y - thumb : bar.thumb / 2;
    move_bar(in.y);
    return true;
  }
  return false;
}

void PageView::move_bar(float y) {
  const ScrollBar& bar = held_bar_ == Held::choice ? choice_bar_ : held_bar_ == Held::master ? master_bar_ : page_bar_;
  if (bar.lane.h <= 0 || bar.run <= 0) {
    return;  // what it scrolls has become short enough to see whole
  }
  const float to = std::round(std::clamp((y - held_at_ - bar.top) / bar.run, 0.0f, 1.0f) * bar.most);
  if (held_bar_ == Held::choice) {
    capture_.scroll = to;
    capture_.follow = false;
  } else if (held_bar_ == Held::master) {
    master_scroll_ = to;
    master_follow_ = false;
  } else {
    scroll_ = to;
    follow_ = false;
  }
}

bool PageView::caret_to(const Pointer& in) {
  const Rect& box = edit_box_;
  if (box.w <= 0 || in.x < box.x || in.x >= box.right() || in.y < box.y || in.y >= box.bottom()) {
    return false;
  }
  // In the edited field: the caret to the boundary nearest the pointer (in a prose field, on the line under it).
  std::size_t best = edit_.field.caret();
  float nearest = 1e30f;
  if (edit_.prose) {
    for (const auto& [at, x, top] : prose_stops_) {
      if (in.y >= top && in.y < top + prose_line_ && std::fabs(x - in.x) < nearest) {
        nearest = std::fabs(x - in.x);
        best = at;
      }
    }
  } else {
    for (const auto& [at, x] : edit_stops_) {
      if (std::fabs(x - in.x) < nearest) {
        nearest = std::fabs(x - in.x);
        best = at;
      }
    }
  }
  edit_.field.place(best);
  return true;
}

Action PageView::pointer_body(const Pointer& in) {
  pointer_x_ = in.x;
  pointer_y_ = in.y;
  pointer_in_ = in.kind != Pointer::Kind::leave;
  if (sheet_open_) {
    // Only its Close answers the pointer (G9): a press elsewhere does nothing, so a stray click keeps the code.
    const Rect& r = sheet_close_;
    if (in.kind == Pointer::Kind::press && in.x >= r.x && in.x < r.right() && in.y >= r.y && in.y < r.bottom()) {
      close_sheet();
      Action closed;
      closed.kind = Action::Kind::sheet_closed;
      return closed;
    }
    return {};
  }
  if (capture_open()) {
    // The page under the modal does nothing: its keys and the pad answer it (D209), and a window to choose from the
    // mouse too (D502).
    return capture_.kind == CaptureKind::choice || capture_.kind == CaptureKind::words ? pick_pointer(in) : Action{};
  }
  switch (in.kind) {
    case Pointer::Kind::leave:
    case Pointer::Kind::release:
      drag_.clear();
      held_bar_ = Held::none;
      return {};
    case Pointer::Kind::wheel:
      if (master_over_ && in.x >= master_frame_.x && in.x < master_frame_.right() && in.y >= master_frame_.y &&
          in.y < master_frame_.bottom()) {
        // Over a list longer than its frame: the list alone, to its ends (D382).
        master_scroll_ = std::max(0.0f, std::round(master_scroll_ - in.wheel * 120.0f * scale_));
        master_follow_ = false;
        return {};
      }
      scroll_ = std::max(0.0f, std::round(scroll_ - in.wheel * 120.0f * scale_));  // three rows a notch; layout bounds it
      follow_ = false;
      return {};
    case Pointer::Kind::move:
      if (held_bar_ != Held::none) {
        move_bar(in.y);
        return {};
      }
      return drag_.empty() ? Action{} : slide(in.x);
    case Pointer::Kind::press:
      break;
  }
  drag_.clear();
  held_bar_ = Held::none;
  if (take_bar(in)) {
    return {};
  }
  const Hit* hit = hit_at(in.x, in.y);
  if (editing()) {
    if (caret_to(in)) {
      return {};
    }
    if (!(edit_.kind == EditKind::search && hit != nullptr && hit->scope == Scope::top && hit->index > 0)) {
      // A click elsewhere: a text's or a form field's text kept, as leaving a field in the browser keeps it; a
      // secret's edit dropped; search's results closed.
      const bool keep = (edit_.kind == EditKind::setting && !edit_.masked) || edit_.kind == EditKind::form_field ||
                        edit_.kind == EditKind::editor_text || edit_.kind == EditKind::editor_notes;
      const Setting* typed_into = edit_.kind == EditKind::setting ? setting(edit_.id) : nullptr;
      const bool slider = typed_into != nullptr && numeric(typed_into->type);
      std::optional<PressLeft> made;  // what the player pressed, as they saw it: finish_edit may change what is named
      if (hit != nullptr) {
        made = PressLeft{in, hit->scope, name_of(hit->scope, hit->index), hit->rect};
      }
      Action left = edit_.kind == EditKind::search ? edit(EditInput{EditKey::tab}) : finish_edit(keep, 0);
      if (left.kind == Action::Kind::command || slider) {
        // The edit's command, or a slider's typed entry ended (D266). The hits the press would test were laid out around
        // the field, the track shorter for it: so it is given again once the page is laid out without it (D481).
        press_left_ = std::move(made);
        return left;
      }
      hit = hit_at(in.x, in.y);
    }
  }
  if (quick_open_ && (hit == nullptr || hit->scope != Scope::top ||
                      (hit->index != kTopQuick && hit->index < kQuickRow - 1))) {
    quick_open_ = false;  // a press outside the Quick switches menu closes it, and does nothing else (D252)
    return {};
  }
  if (hit == nullptr) {
    return {};
  }
  const Hit target = *hit;
  if (target.index == kNone || (target.scope == Scope::rail && target.index >= rail_.size())) {
    return {};  // what was drawn there has gone since (D405)
  }
  follow_ = true;
  if (target.scope != Scope::page) {
    confirming_.clear();  // a press in the rail or the top bar lets a question go, as any other key does (D410)
  }
  if (target.scope == Scope::rail) {
    scope_ = Scope::rail;
    rail_focus_ = target.index;
    return input(Input{Key::activate, false});
  }
  if (target.scope == Scope::top && target.index >= kTopLive) {
    // The top bar's Live updates and Quick switches, and the menu's rows (D252).
    if (target.index == kQuickRow - 1) {
      return {};  // the menu's ground, between its rows
    }
    if (target.index >= kQuickRow) {
      quick_focus_ = target.index - kQuickRow;
      return flip_quick(quick_focus_, 1);
    }
    scope_ = Scope::top;
    top_focus_ = target.index;
    if (target.index == kTopQuick && quick_open_) {
      quick_open_ = false;
      return {};
    }
    return input(Input{Key::activate, false});
  }
  if (target.scope == Scope::top) {
    scope_ = Scope::top;
    top_focus_ = kTopSearch;
    if (target.index > 0 && target.index - 1 < search_hits_.size()) {
      // One of search's results (§4.3): its home page, the row focused.
      const SearchHit picked = search_hits_[target.index - 1];
      search_query_.clear();
      search_hits_.clear();
      end_edit();
      return open_hit(picked);
    }
    if (!editing()) {
      return input(Input{Key::activate, false});  // the search box: its field
    }
    return {};
  }
  if (target.index >= focus_.size()) {
    return {};
  }
  const Focus& clicked = focus_[target.index];
  if (!confirming_.empty() && !(clicked.kind == FocusKind::action && clicked.id == confirming_) &&
      !(clicked.kind == FocusKind::row_action && "row:" + clicked.id == confirming_) &&
      !(clicked.kind == FocusKind::section_action && "section:" + clicked.id == confirming_) &&
      !(clicked.kind == FocusKind::editor && "editor:" + clicked.id == confirming_)) {
    confirming_.clear();  // a click elsewhere lets a destructive action's confirmation go, as any other key does
  }
  scope_ = Scope::page;
  page_focus_ = target.index;
  const Focus f = focus_[target.index];
  const Rect& c = target.control;
  // On its control, or within §3.12's 32 px of a control drawn smaller (a switch is 22 tall), inside its row (D288).
  const Rect r = reach_of(c, std::round(kLeastTarget * scale_));
  const Rect& row = target.rect;
  const bool on_control = c.w > 0 && in.x >= std::max(r.x, row.x) && in.x < std::min(r.right(), row.right()) &&
                          in.y >= std::max(r.y, row.y) && in.y < std::min(r.bottom(), row.bottom());
  switch (f.kind) {
    case FocusKind::setting:
    case FocusKind::shortcut: {
      const Setting& st = settings_[f.index];
      if (f.kind == FocusKind::shortcut && !on_control) {
        return input(Input{Key::activate, false});  // the row's link to its home (D189)
      }
      if (!on_control || st.locked || st.availability == "later") {
        return {};  // focus only
      }
      if (st.type == SettingType::bool_) {
        return change(st, 1, false);
      }
      if (numeric(st.type) && target.value.w > 0 && in.x >= target.value.x) {
        return input(Input{Key::activate, false});  // its value: typed entry (D266)
      }
      if (numeric(st.type)) {
        drag_ = st.key;  // its moves are the slider's until the button is released
        drag_track_ = target.track;
        return slide(in.x);
      }
      if ((st.type == SettingType::choice || st.type == SettingType::tri_state) && target.segments > 0) {
        // The segment under the pointer, or the nearest: a press on the control's edge is its segment's (D380).
        std::size_t at = 0;
        float nearest = std::numeric_limits<float>::max();
        for (std::size_t i = 0; i < target.segments; ++i) {
          const Rect& seg = segment_rects_[target.segment_first + i];
          const float dx = std::max({seg.x - in.x, in.x - seg.right(), 0.0f});
          const float dy = std::max({seg.y - in.y, in.y - seg.bottom(), 0.0f});
          if (dx + dy < nearest) {
            nearest = dx + dy;
            at = i;
          }
        }
        if (st.type == SettingType::tri_state) {
          return set(st, Json(tri_value(st, static_cast<int>(at))));
        }
        const auto& choices = st.choices.value_or(std::vector<protocol::Choice>{});
        return at < choices.size() ? set(st, Json(choices[at].value)) : Action{};
      }
      if (st.type == SettingType::text && st.choices_from) {
        return change(st, 1, false);  // a picker: the next choice (D193)
      }
      if (f.kind == FocusKind::setting && (st.type == SettingType::text || st.type == SettingType::secret)) {
        return input(Input{Key::activate, false});  // GraceUI's own field (G38 (a))
      }
      return {};  // a key: Enter captures it (D209)
    }
    case FocusKind::cell:
      if (!on_control) {
        return {};
      }
      refusals_.erase(f.id);
      return toggle_cell(f);
    case FocusKind::master_row:
      return {};  // focused: the row is chosen (D215); Enter would go into the detail
    case FocusKind::editor:
      if (c.w > 0 && !on_control) {
        return {};  // a choice's words, not its well: focus only, as a setting's row (D424)
      }
      return input(Input{Key::activate, false});
    case FocusKind::filter:
      // A filter bar's select (D250): a press takes its next choice; its direction, search and Clear filters, as Enter.
      return filter_input(f, f.id.ends_with("/search") || f.id.ends_with("/clear") || f.id.ends_with("/dir")
                                 ? Key::activate : Key::right);
    default:
      return input(Input{Key::activate, false});  // an action, a tab, a section, a shortcut, a related page: as Enter
  }
}

void PageView::refused(std::string_view where, std::string_view reason) {
  const auto [key, page] = page_of(where);
  opens_.erase(of_page(key, page));  // a refused action opens nothing
  if (page != current().id) {
    return;  // the page that asked has been left: its words are not this one's (D278, D438)
  }
  if (key.size() < where.size()) {
    visit_refusals_.insert(std::string(key));
  }
  if (key.rfind("action:", 0) == 0) {
    for (auto at = refusals_.lower_bound("action:"); at != refusals_.end() && at->first.rfind("action:", 0) == 0;) {
      at = refusals_.erase(at);  // the header shows its latest refusal alone (D278)
    }
  }
  change_answered(key, false);
  refusals_[std::string(key)] = std::string(reason);
  if (const auto busy = share_busy_.find(key); busy != share_busy_.end()) {
    share_busy_.erase(busy);  // a report's Save refused: its words under it until the next press (D263)
    share_said_.erase(std::string(key));
    share_refused_[std::string(key)] = std::string(reason.size() <= kShareWordsMax ? reason : std::string_view());
  }
  for (std::size_t i = 0; i < focus_.size(); ++i) {
    if ((focus_[i].kind == FocusKind::setting || focus_[i].kind == FocusKind::cell ||
         focus_[i].kind == FocusKind::row_action || focus_[i].kind == FocusKind::section_action ||
         focus_[i].kind == FocusKind::form_submit || focus_[i].kind == FocusKind::row_secret ||
         focus_[i].kind == FocusKind::share) &&
        focus_[i].id == key) {
      scope_ = Scope::page;
      page_focus_ = i;
    }
  }
  if (key.rfind("flow:", 0) == 0) {
    // A flow's press refused (D278): its words above the buttons, which take presses again, if it was on the step shown;
    // a refusal of an earlier step's press says nothing here.
    const std::optional<FlowPress> press = flow_answered(key);
    const protocol::Page& open = current();
    if (!press || !open.flow || !open.tabs || tab_ >= open.tabs->size() || press->page != open.id ||
        press->step != (*open.tabs)[tab_].id) {
      refusals_.erase(std::string(key));
    }
  }
}

std::string PageView::availability_badge(const Setting& st) const {
  const std::string& a = st.availability;
  if (a.rfind("check:", 0) == 0) {
    return "Waits on a game check";
  }
  if (a.rfind("version:", 0) == 0) {
    return "Takes effect in v" + a.substr(8);
  }
  if (a.rfind("requires:", 0) == 0) {
    const std::string key = a.substr(9);
    const Json& v = value(key);
    const bool off = (v.is_boolean() && !v.get<bool>()) || (v.is_string() && v.get_ref<const std::string&>() == "off");
    const Setting* needed = setting(key);
    return off ? "Off because " + (needed != nullptr ? needed->label : key) + " is off" : std::string();
  }
  return a == "inert" ? "No effect in this version" : std::string();
}

std::string_view PageView::effect_words(const Setting& setting) noexcept {
  if (setting.availability == "inert") {
    return {};  // no effect, so no time for one (D379)
  }
  // Said only where a change waits longer than a player would (D420): the next line or call is soon enough, and the help
  // says it.
  return setting.effect == protocol::SettingEffect::next_launch ? "At the next launch" : std::string_view();
}

std::vector<PageView::Element> PageView::structure() const {
  std::vector<Element> out;
  const protocol::Page& page = current();
  for (std::size_t i = 0; i < focus_.size(); ++i) {
    const Focus& f = focus_[i];
    Element e{name_of(Scope::page, i), {}, {}, {}};
    switch (f.kind) {
      case FocusKind::action: {
        const protocol::PageAction& act = (*page.actions)[f.index];
        e.label = act.label;
        if (act.state) {  // a header switch (D256)
          const std::optional<bool> on = header_state(act);
          e.value = on ? (*on ? "On" : "Off") : "";
          if (!on) {
            e.state.emplace_back("unknown");
          }
        }
        break;
      }
      case FocusKind::tab:
        e.label = (*page.tabs)[f.index].name;
        if (f.index == tab_) {
          e.state.emplace_back("selected");
        }
        break;
      case FocusKind::section: {
        const protocol::PageSection& section = sections()[f.index];
        e.label = section.title;
        e.value = section.chip.value_or("");
        if (collapsed_.count(page.id + "/" + section.id) != 0) {
          e.state.emplace_back("closed");
        }
        break;
      }
      case FocusKind::section_action:
        e.label = (*sections()[f.index].actions)[f.sub].label;
        break;
      case FocusKind::advanced:
        e.label = "Advanced";
        if (advanced_open_.count(page.id + "/" + sections()[f.index].id) == 0) {
          e.state.emplace_back("closed");
        }
        break;
      case FocusKind::setting:
      case FocusKind::shortcut: {
        const Setting& st = settings_[f.index];
        e.label = st.label;
        e.value = st.availability == "later" ? std::string("Later version") : format(st.key, value(st.key));
        const bool shortcut = f.kind == FocusKind::shortcut;
        const Json& v = value(st.key);
        if (!shortcut && (changed_known_ ? changed_.count(st.key) != 0 : v != st.default_)) {
          e.state.emplace_back("changed");
        }
        if (st.locked || greyed(st) || st.availability == "later") {
          e.state.emplace_back("locked");
        }
        if (!shortcut) {
          if (const std::string badge = availability_badge(st); !badge.empty()) {
            e.state.push_back("badge: " + badge);
          }
          bool published = false;
          if (st.type == SettingType::text && st.choices_from && st.availability != "later" &&
              live_choices(st, published).empty()) {
            e.state.emplace_back("nothing to choose");  // a picker with none yet (D193)
          }
          if (const std::string_view words = effect_words(st); !words.empty()) {
            e.state.push_back("effect: " + std::string(words));
          }
        } else if (!page.flow) {  // in a flow no link leads out of it (D422)
          for (const protocol::Page& p : pages_->pages) {
            if (p.id == st.home) {
              e.state.push_back("lives in: " + p.name);
            }
          }
        }
        break;
      }
      case FocusKind::related:
        for (const protocol::Page& p : pages_->pages) {
          if (p.id == f.id) {
            e.label = p.name;
          }
        }
        break;
      case FocusKind::greyed:
        e.label = kOpenSetting;
        break;
      case FocusKind::filter: {
        const Bar bar = bar_of(f);
        if (!bar) {
          break;
        }
        const auto state = filters_.find(bar.key);
        const FilterState none;
        const FilterState& st = state != filters_.end() ? state->second : none;
        const std::string part = f.id.substr(f.id.rfind('/') + 1);
        if (part.size() > 1 && part[0] == 'f' && std::isdigit(static_cast<unsigned char>(part[1])) != 0) {
          const std::size_t n = static_cast<std::size_t>(std::stoul(part.substr(1)));
          e.label = (*bar.bar->filters)[n].label;
          e.value = "All";
          if (n < st.chosen.size() && st.chosen[n]) {
            e.value = *st.chosen[n];
            for (const auto& [choice, words] : bar_choices(bar, n)) {
              e.value = choice == *st.chosen[n] ? words : e.value;
            }
          }
        } else if (part == "sort") {
          e.label = "Sort";
          e.value = (*bar.bar->sort)[std::min(st.sort, bar.bar->sort->size() - 1)].label;
        } else if (part == "dir") {
          e.label = "Direction";  // an arrow up or down, as the browser's
          e.value = descending(*bar.bar, st) ? "Descending" : "Ascending";
        } else if (part == "search") {
          e.label = bar.bar->search->label;
          e.value = st.search;
        } else if (part == "clear") {
          e.label = "Clear filters";
        }
        break;
      }
      case FocusKind::form_field:
        e.label = (*f.block->fields)[f.index].label;
        e.value = form_value(f.id);
        break;
      case FocusKind::form_submit:
        e.label = f.block->submit.value_or("Send");
        break;
      case FocusKind::flow:
        e.label = f.id == "back"   ? std::string("Back")
                  : f.id == "skip" ? std::string("Skip")
                  : f.id == "next" ? std::string("Next")
                                   : page.flow->done.value_or("Done");
        break;
      case FocusKind::cell:
      case FocusKind::row_action:
      case FocusKind::row_secret:
      case FocusKind::drawer: {
        // A table's row's control (D181, D192, D194, D256): its words and its row's name, as the browser names it
        // (U6, D336).
        const Json* table = f.block != nullptr ? table_of(*f.block) : nullptr;
        if (table == nullptr || f.index >= (*table)["rows"].size()) {
          break;
        }
        const Json& row = (*table)["rows"][f.index];
        if (f.kind == FocusKind::row_action) {
          e.label = named_by_row((*f.block->row_actions)[f.sub].label, table, row);
        } else if (f.kind == FocusKind::row_secret) {
          e.label = named_by_row(column_label(*table, f.block->row_secret->column), table, row);
          const std::string status = cell_words(row, f.block->row_secret->column);
          e.value = status == "set" ? "Set" : status == "refused" ? "Refused" : "Missing";
        } else if (f.kind == FocusKind::drawer) {
          e.label = named_by_row("Details", table, row);
          if (drawer_open_.count(cell_base(*f.block)) == 0 ||
              drawer_open_.at(cell_base(*f.block)) != row_key(*f.block, row, f.index)) {
            e.state.emplace_back("closed");
          }
        } else {
          for (const Json& column : (*table)["columns"]) {
            if (const Json* sw = switch_of(column); sw != nullptr) {
              e.label = named_by_row(cell_words(column, "label"), table, row);
              const bool on = cell_words(row, column["id"].get<std::string>()) == (*sw)["on"].get<std::string>();
              e.value = on ? "On" : "Off";
              break;
            }
          }
        }
        break;
      }
      case FocusKind::master_row: {
        // A master list's row (D215): its first column's words, its second's, and whether it is the chosen one.
        const auto rows = master_rows();
        if (f.index >= rows.size()) {
          break;
        }
        const auto& [key, row] = rows[f.index];
        std::vector<std::string> ids;
        if (const Json* body = master_body(); body != nullptr && body->is_object() && body->contains("columns") &&
                                              (*body)["columns"].is_array()) {
          for (const Json& column : (*body)["columns"]) {
            if (column.is_object() && column.contains("id") && column["id"].is_string() && ids.size() < 2) {
              ids.push_back(column["id"].get<std::string>());
            }
          }
        }
        e.label = ids.empty() ? key : cell_words(*row, ids[0]);
        e.value = ids.size() > 1 ? cell_words(*row, ids[1]) : std::string();
        if (key == chosen()) {
          e.state.emplace_back("selected");
        }
        break;
      }
      case FocusKind::paging:
        e.label = f.id.ends_with("/fresh") ? "New rows \u00B7 Show" : "Show more";
        break;
      case FocusKind::link:
        e.label = f.index < doc_links_.size() ? doc_links_[f.index].text : std::string();
        break;
      case FocusKind::part: {
        // A report preview's optional part's switch (D251): its label, included or left out.
        const Json* body = f.block != nullptr ? drawn(*f.block).body : nullptr;
        if (body != nullptr && body->contains("parts") && (*body)["parts"].is_array() &&
            f.index < (*body)["parts"].size()) {
          const Json& part = (*body)["parts"][f.index];
          e.label = cell_words(part, "label");
          e.value = part.contains("included") && part["included"] == false ? "Off" : "On";
        }
        break;
      }
      case FocusKind::share:
        e.label = f.index == 0 ? "Copy" : "Save";
        break;
      case FocusKind::map_layer: {
        const std::string map = f.id.substr(0, f.id.find('/'));
        if (const protocol::MapInfo* info = map_info(map); info != nullptr && info->layers &&
                                                            f.index < info->layers->size()) {
          const protocol::MapLayer& layer = (*info->layers)[f.index];
          e.label = layer.name;
          const auto st = map_layer_state_.find(map);
          e.value = st != map_layer_state_.end() && st->second.hidden.count(layer.id) != 0 ? "Off" : "On";
        }
        break;
      }
      case FocusKind::graph_kind: {
        const std::string graph = f.id.substr(0, f.id.find('/'));
        if (const protocol::GraphInfo* info = graph_info(graph); info != nullptr && f.index < info->kinds.size()) {
          e.label = info->kinds[f.index].name;
          const auto st = graph_state_.find(graph);
          e.value = st != graph_state_.end() && st->second.hidden.count(info->kinds[f.index].id) != 0 ? "Off" : "On";
        }
        break;
      }
      case FocusKind::graph_chain: {
        // Its title, and whether it is framed, as the browser's pressed button.
        const std::size_t slash = f.id.find('/');
        const auto st = graph_state_.find(f.id.substr(0, slash));
        if (st != graph_state_.end()) {
          const std::string chain = f.id.substr(slash + 1);
          for (const GraphChain& c : st->second.body.chains) {
            if (c.id == chain) {
              e.label = c.title;
            }
          }
          e.value = st->second.framed == chain ? "On" : "Off";
        }
        break;
      }
      case FocusKind::graph_from:
      case FocusKind::graph_to: {
        e.label = f.kind == FocusKind::graph_from ? "From" : "To";
        const auto st = graph_state_.find(f.id);
        if (st != graph_state_.end() && !st->second.layout.axis.empty()) {
          const GraphState& g = st->second;
          const double t = f.kind == FocusKind::graph_from ? (g.from < 0 ? g.layout.axis.front().first : g.from)
                                                           : (g.to < 0 ? g.layout.axis.back().first : g.to);
          e.value = play_words(t);
        }
        break;
      }
      case FocusKind::map_time: {
        e.label = "Up to";
        const auto st = map_layer_state_.find(f.id);
        e.value = st == map_layer_state_.end() || st->second.time < 0 || st->second.time >= st->second.last
                      ? std::string("Now")
                      : play_words(st->second.time);
        break;
      }
      case FocusKind::editor:
        structure_editor(f, e);
        break;
      default:
        break;  // a map's frame: its name alone, as the browser's canvas has no words of its own
    }
    out.push_back(std::move(e));
  }
  return out;
}

std::vector<PageView::Element> PageView::frame() const {
  std::vector<Element> out;
  for (const RailEntry& entry : rail_) {
    if (entry.category()) {
      const protocol::Category& category = pages_->categories[entry.index];
      Element e{"rail:category:" + category.id, category.name, {}, {}};
      if (category.id == current().category) {
        e.state.emplace_back("open");
      }
      out.push_back(std::move(e));
    } else if (entry.own_page()) {
      const protocol::Page& p = pages_->pages[entry.index];
      Element e{"rail:page:" + p.id, p.name, {}, {}};
      if (entry.index == page_) {
        e.state.emplace_back("selected");
      }
      out.push_back(std::move(e));
    }
  }
  for (const std::size_t stop : top_stops()) {
    Element e{name_of(Scope::top, stop), {}, {}, {}};
    if (stop == kTopSearch) {
      e.label = search_hint();
      e.value = search_query_;
    } else if (stop == kTopLive) {
      e.label = "Updates";
      e.value = live_mode_ == LiveMode::live ? "Live" : live_mode_ == LiveMode::every_5s ? "Every 5 s" : "Paused";
    } else if (stop == kTopScope && pages_->scope) {
      e.label = pages_->scope->label;
      const std::string id = scope_id();
      for (const ScopeChoice& choice : scope_choices()) {
        e.value = choice.id == id ? choice.label : e.value;
      }
    } else if (stop == kTopQuick) {
      e.label = "Quick switches";
    } else if (stop == kTopBrowser) {
      e.label = "Open in browser";
    } else if (stop == kTopAddress) {
      e.label = "Browser address";
      e.value = address_shown() ? browser_address_ : std::string("Hidden");
    }
    out.push_back(std::move(e));
  }
  return out;
}

void PageView::change_sent(std::string_view key) {
  Chosen& chosen = changes_[std::string(key)];
  if (chosen.waiting++ == 0) {
    chosen.stored.reset();  // a state from before it says nothing of it
  }
}

// One of the player's changes of a setting has its answer (D440). The newest answered: what the space has published since
// is shown at its next state, or, where that came before its answer, in a moment; an earlier one's changes nothing.
void PageView::change_answered(std::string_view key, bool ok) {
  const auto at = changes_.find(key);
  if (at == changes_.end() || at->second.waiting == 0 || --at->second.waiting > 0) {
    return;
  }
  std::optional<Json> stored = std::move(at->second.stored);
  if (ok && stored && *stored != value(at->first) && now_ms_ != 0) {
    at->second.stored = std::move(stored);
    at->second.until = now_ms_ + kChosenMs;  // its own state may be behind its answer
    return;
  }
  if (stored) {
    values_[at->first] = std::move(*stored);
    follow_values();
  }
  changes_.erase(at);
}

void PageView::restore(std::string_view key, const Json& value) {
  if (const auto chosen = changes_.find(key); chosen != changes_.end() && chosen->second.waiting > 0) {
    return;  // the player has chosen again since: that one's answer decides
  }
  const std::string name(key);
  if (value.is_null()) {
    values_.erase(name);
  } else {
    values_[name] = value;
  }
}

std::vector<SearchHit> PageView::search(std::string_view query) const {
  // The pages by name and description, the settings by label, synonym, key and help, and the space's own things by label
  // and their other words (D508), as the browser's search.ts finds and ranks them (D388): the golden search.txt holds the
  // two to one list.
  std::vector<SearchHit> hits;
  const std::size_t first = query.find_first_not_of(" \t\n");
  if (first == std::string_view::npos) {
    return hits;
  }
  const std::string q = fold(query.substr(first, query.find_last_not_of(" \t\n") - first + 1));
  const auto has = [&](const std::string& text) { return fold(text).find(q) != std::string::npos; };
  for (const protocol::Page& p : pages_->pages) {
    const int rank = has(p.name) ? 0 : has(p.description) ? 5 : -1;
    if (rank < 0 || !present(p.id)) {
      continue;
    }
    SearchHit hit{std::string(), p.id, p.name, std::string(), std::string(), std::string(), rank, {}, {}};
    for (const protocol::Category& c : pages_->categories) {
      if (c.id == p.category && c.name != p.name) {
        hit.where = c.name;
      }
    }
    hits.push_back(std::move(hit));
  }
  for (const Setting& s : settings_) {
    const auto synonyms = s.synonyms.value_or(std::vector<std::string>{});
    const int rank = has(s.label) ? 2
                     : s.key.find(q) != std::string::npos || std::any_of(synonyms.begin(), synonyms.end(), has) ? 4
                     : has(s.help) ? 5 : -1;
    if (rank < 0 || !present(s.home)) {
      continue;  // a setting with no page in the view is not shown, so it is not found either
    }
    SearchHit hit{s.key, s.home, s.label, std::string(), std::string(), std::string(), rank, {}, {}};
    for (const protocol::Page& p : pages_->pages) {
      if (p.id == s.home) {
        hit.where = p.name;
      }
    }
    hits.push_back(std::move(hit));
  }
  for (const Find& f : finds_) {
    const int rank = has(f.label) ? 1 : std::any_of(f.also.begin(), f.also.end(), has) ? 3 : -1;
    if (rank < 0 || !present(f.page)) {
      continue;  // a thing whose page is not shown is not found (invariant 2)
    }
    SearchHit hit{std::string(), f.page, f.label, f.note, std::string(), std::string(), rank, f.id, f.row};
    for (const protocol::Page& p : pages_->pages) {
      if (hit.where.empty() && p.id == f.page) {
        hit.where = p.name;
      }
    }
    hits.push_back(std::move(hit));
  }
  std::stable_sort(hits.begin(), hits.end(), [](const SearchHit& a, const SearchHit& b) {
    return a.rank != b.rank ? a.rank < b.rank : a.label < b.label;
  });
  return hits;
}

void PageView::set_search_others(std::vector<SearchOther> others) {
  search_others_ = std::move(others);
  if (!pages_->pages.empty()) {
    rebuild();  // a Related link to another space's page comes and goes with that space (D497)
  }
  if (edit_.kind == EditKind::search) {
    edited();  // results open while the spaces change: found again
  }
}

std::vector<SearchHit> PageView::search_all(std::string_view query, std::size_t limit) const {
  std::vector<SearchHit> hits = search(query);
  for (const SearchOther& other : search_others_) {
    if (other.view == nullptr || other.view == this) {
      continue;
    }
    for (SearchHit hit : other.view->search(query)) {
      hit.space = other.id;
      hit.space_name = other.name;
      hits.push_back(std::move(hit));
    }
  }
  // By rank, then by label, as the browser orders them; then the view's own space first, then by the other space's name
  // (D219).
  std::stable_sort(hits.begin(), hits.end(), [](const SearchHit& a, const SearchHit& b) {
    if (a.rank != b.rank) {
      return a.rank < b.rank;
    }
    if (a.label != b.label) {
      return a.label < b.label;
    }
    return a.space.empty() != b.space.empty() ? a.space.empty() : a.space_name < b.space_name;
  });
  if (hits.size() > limit) {
    hits.resize(limit);
  }
  return hits;
}

void PageView::set_finds(const Json& body) {
  finds_.clear();
  if (!body.is_object() || !body.contains("rows") || !body["rows"].is_array()) {
    return;
  }
  for (const Json& row : body["rows"]) {
    if (finds_.size() >= 1000) {
      break;
    }
    if (!row.is_object()) {
      continue;
    }
    Find f{cell_words(row, "id"), cell_words(row, "label"), cell_words(row, "note"), {}, cell_words(row, "page"),
           cell_words(row, "row")};
    if (f.id.empty() || f.label.empty() || f.label.size() > 200 || f.note.size() > 200 || !has_page(f.page)) {
      continue;  // as the browser's search.ts leaves it out
    }
    if (row.contains("also") && row["also"].is_array()) {
      for (const Json& words : row["also"]) {
        if (words.is_string() && f.also.size() < 16) {
          f.also.push_back(words.get<std::string>());
        }
      }
    }
    finds_.push_back(std::move(f));
  }
}

void PageView::search_again() {
  if (searching()) {
    // What came while the search is open: found again, the one picked kept if it still is.
    const std::string picked = search_pick_ < search_hits_.size()
                                   ? search_hits_[search_pick_].space + "\n" + search_hits_[search_pick_].page + "\n" +
                                         search_hits_[search_pick_].key + "\n" + search_hits_[search_pick_].thing
                                   : std::string();
    edited();
    for (std::size_t i = 0; i < search_hits_.size(); ++i) {
      const SearchHit& h = search_hits_[i];
      if (h.space + "\n" + h.page + "\n" + h.key + "\n" + h.thing == picked) {
        search_pick_ = i;
      }
    }
  }
}

std::string_view PageView::search_hint() const {
  if (pages_->finds) {
    return pages_->finds->hint;
  }
  for (const SearchOther& other : search_others_) {
    if (other.view != nullptr && other.view != this && other.view->pages_->finds) {
      return other.view->pages_->finds->hint;  // GraceUI's own pages, beside a space that has more to find
    }
  }
  return kSearchWords;
}

bool PageView::open_row(std::string_view page_id, const std::string& row) {
  const auto page = std::find_if(pages_->pages.begin(), pages_->pages.end(),
                                 [&](const protocol::Page& p) { return p.id == page_id; });
  if (page == pages_->pages.end()) {
    return false;
  }
  if (page->master && !row.empty()) {
    // Before the page is built, whether its list has come or not: every row stands in it, to be pressed and chosen.
    filters_.erase("master:" + (page->master->topic ? *page->master->topic : page->id + ".list"));
    expected_[page->id] = row;
  }
  if (!open(page->id)) {
    expected_.erase(page->id);
    return false;
  }
  settle_expected();
  return true;
}

void PageView::reveal(std::string_view key) {
  if (setting(key) == nullptr || !present(setting(key)->home)) {
    return;
  }
  for (std::size_t p = 0; p < pages_->pages.size(); ++p) {
    if (pages_->pages[p].id == setting(key)->home) {
      if (p != page_) {
        open_index(p, Scope::page);
      }
      focus_setting(key);
      scope_ = Scope::page;
      return;
    }
  }
}

// ---- Master and detail (D215, D36).

const protocol::PageMaster* PageView::master() const {
  if (pages_->pages.empty()) {
    return nullptr;
  }
  const auto& m = current().master;
  return m ? &*m : nullptr;
}

std::string PageView::master_name(const protocol::PageMaster& m) const {
  return m.topic ? *m.topic : current().id + ".list";  // a list read a page at a time has no topic: its page names it
}

std::string PageView::master_topic() const {
  const protocol::PageMaster* m = master();
  if (m == nullptr || !m->topic) {
    return {};  // none for a list read a page at a time (D254)
  }
  if (current().scoped.value_or(false) && is_family(*m->topic)) {
    // A scoped page's list: the scope's member (D254), or its plain one while no scope is in view (D431).
    const std::string id = scope_id();
    return !id.empty() ? *m->topic + "/" + id : scope_due_ != 0 ? std::string() : m->unscoped.value_or(std::string());
  }
  return *m->topic;
}

const Json* PageView::master_body() const {
  if (const protocol::PageMaster* m = master(); m != nullptr && m->page) {
    const Paged* p = paged_of(master_name(*m));  // rows read a page at a time (D254)
    return p != nullptr && p->answered ? &p->body : nullptr;
  }
  const std::string topic = master_topic();
  if (topic.empty()) {
    return nullptr;
  }
  const auto found = topics_.find(topic);
  return found != topics_.end() ? &found->second : nullptr;
}

std::vector<std::pair<std::string, const Json*>> PageView::master_rows() const {
  std::vector<std::pair<std::string, const Json*>> out;
  const protocol::PageMaster* m = master();
  if (m == nullptr) {
    return out;
  }
  const Json* body = master_body();
  if (body == nullptr || !body->is_object() || !body->contains("rows") || !(*body)["rows"].is_array()) {
    return out;
  }
  // Through its filter bar, if it has one (G43, D250): the rows that show, in the order they show.
  const Json& rows = (*body)["rows"];
  std::vector<std::size_t> order;
  if (const Bar bar = bar_of_master(); bar && !m->page) {  // a page at a time: the space filtered (D254)
    const auto state = filters_.find(bar.key);
    order = visible_rows(rows, *bar.bar, state != filters_.end() ? state->second : FilterState{});
  } else {
    for (std::size_t r = 0; r < rows.size(); ++r) {
      order.push_back(r);
    }
  }
  if (m->group) {  // under headings (1.34, D409): the same rows, put together
    std::vector<std::size_t> together;
    const auto opens = [&](const Json& row) { return member_key(m->detail, cell_words(row, m->key)); };
    for (const RowGroup& group : grouped(rows, order, *m->group, opens)) {
      together.insert(together.end(), group.rows.begin(), group.rows.end());
    }
    order = std::move(together);
  }
  for (const std::size_t r : order) {
    const Json& row = rows[r];
    if (!row.is_object()) {
      continue;
    }
    const std::string key = cell_words(row, m->key);
    if (member_key(m->detail, key)) {
      out.emplace_back(key, &row);  // a row whose key names no member is not shown: it could open nothing
    }
  }
  return out;
}

std::string PageView::topic_of(const protocol::PageBlock& block) const {
  if (!block.topic) {
    return {};
  }
  if (!is_family(*block.topic)) {
    return *block.topic;
  }
  if (const std::vector<std::string> families = map_detail_families();
      std::find(families.begin(), families.end(), *block.topic) != families.end()) {
    // A family a map's layer names for its items' detail draws the chosen item's member (D312), as a master's does.
    const MapChoice* at = map_choice();
    return at != nullptr && at->family == *block.topic ? *block.topic + "/" + at->key : std::string();
  }
  return topic_here(*block.topic);
}

// Whether the scope in view names a family's member here, alone or with the row.
bool PageView::by_scope(const std::string& topic) const {
  const protocol::TopicInfo* family = family_of(topic);
  const auto by = family != nullptr ? names_member(*family, current()) : std::nullopt;
  return by && *by != protocol::Naming::row;
}

std::string PageView::topic_here(const std::string& topic) const {
  const protocol::TopicInfo* family = family_of(topic);
  // What names its member here (D215, D254, D429): the list's chosen row, the scope in view, or both.
  const std::optional<protocol::Naming> by = family != nullptr ? names_member(*family, current()) : std::nullopt;
  return by ? member_topic(topic, *by, scope_id(), chosen()) : topic;
}

const protocol::TopicInfo* PageView::family_of(std::string_view topic) const {
  const auto at = std::find_if(pages_->topics.begin(), pages_->topics.end(), [&](const protocol::TopicInfo& t) {
    return t.id == topic && t.family.value_or(false);
  });
  return at != pages_->topics.end() ? &*at : nullptr;
}

bool PageView::is_family(std::string_view topic) const {
  return family_of(topic) != nullptr;
}

std::vector<PageView::ScopeChoice> PageView::scope_choices() const {
  std::vector<ScopeChoice> out;
  if (!pages_->scope) {
    return out;
  }
  const Json* body = latest(pages_->scope->topic);
  if (body != nullptr && pages_->scope->field) {
    body = body->is_object() && body->contains(*pages_->scope->field) ? &(*body)[*pages_->scope->field] : nullptr;
  }
  if (body == nullptr || !body->is_object() || !body->contains("choices") || !(*body)["choices"].is_array()) {
    return out;
  }
  for (const Json& c : (*body)["choices"]) {
    const std::string id = c.is_object() ? cell_words(c, "id") : std::string();
    if (id.empty() || id.size() > 64 || id.find('/') != std::string::npos || out.size() >= 32) {
      continue;  // an id names a family's member: no slash
    }
    ScopeChoice one;
    one.id = id;
    one.label = cell_words(c, "label").empty() ? id : cell_words(c, "label");
    one.read_only = c.contains("read_only") && c["read_only"] == true;
    out.push_back(std::move(one));
  }
  return out;
}

std::string PageView::scope_id() const {
  const std::vector<ScopeChoice> choices = scope_choices();
  const auto listed = [&](const std::string& id) {
    return std::any_of(choices.begin(), choices.end(), [&](const ScopeChoice& c) { return c.id == id; });
  };
  if (!scope_choice_.empty() && listed(scope_choice_)) {
    return scope_choice_;
  }
  const Json* body = pages_->scope ? latest(pages_->scope->topic) : nullptr;
  if (body != nullptr && pages_->scope->field) {
    body = body->is_object() && body->contains(*pages_->scope->field) ? &(*body)[*pages_->scope->field] : nullptr;
  }
  const std::string current = body != nullptr && body->is_object() ? cell_words(*body, "current") : std::string();
  return listed(current) ? current : (choices.empty() ? std::string() : choices.front().id);
}

std::string PageView::chosen() const {
  if (master() == nullptr) {
    return {};
  }
  const auto at = chosen_.find(current().id);
  return at != chosen_.end() ? at->second : std::string();
}

void PageView::choose(const std::string& key) {
  const protocol::PageMaster* m = master();
  if (m == nullptr || chosen() == key) {
    return;
  }
  chosen_[current().id] = key;
  const std::string focused_name = focused();
  rebuild();  // the detail's tables have the new member's rows
  bool found = false;
  for (std::size_t i = 0; scope_ == Scope::page && i < focus_.size(); ++i) {
    if (name_of(Scope::page, i) == focused_name) {
      page_focus_ = i;
      found = true;
      break;
    }
  }
  if (!found && scope_ == Scope::page) {
    refocus_name_ = focused_name;  // drawn again once the new member's state comes
  }
}

void PageView::follow_master() {
  const protocol::PageMaster* m = master();
  if (m == nullptr) {
    return;
  }
  if (scope_ == Scope::page && page_focus_ < focus_.size() && focus_[page_focus_].kind == FocusKind::master_row) {
    const std::string key = focus_[page_focus_].id.substr(master_name(*m).size() + 1);
    if (key != chosen()) {
      scroll_ = std::min(scroll_, detail_offset_);  // another row's detail is read from its top (D382)
      master_follow_ = true;
    }
    choose(key);
    return;
  }
  if (chosen().empty()) {
    const auto rows = master_rows();
    if (!rows.empty()) {
      choose(rows.front().first);
    }
  }
}

bool PageView::on_master_row() const {
  return scope_ == Scope::page && page_focus_ < focus_.size() && focus_[page_focus_].kind == FocusKind::master_row;
}

void PageView::settle_expected() {
  const protocol::PageMaster* m = master();
  const auto wanted = expected_.find(current().id);
  if (m == nullptr || wanted == expected_.end()) {
    return;
  }
  const auto rows = master_rows();
  if (std::none_of(rows.begin(), rows.end(), [&](const auto& row) { return row.first == wanted->second; })) {
    return;  // not in the list yet: kept for its next state
  }
  const std::string key = wanted->second;
  expected_.erase(wanted);
  const bool on_row = on_master_row();
  choose(key);
  if (on_row) {
    // Focus on the list goes with the choice, so that the row focused stays the row chosen.
    const std::string name = "item:" + master_name(*m) + "/" + key;
    for (std::size_t i = 0; i < focus_.size(); ++i) {
      if (name_of(Scope::page, i) == name) {
        page_focus_ = i;
      }
    }
  }
}

Action PageView::input(const Input& in) {
  follow_edits();
  pad_mode_ = in.pad;             // the key hints follow the last device used (§3.8, D242)
  focus_shown_ = true;            // a key or the pad: the ring shows where they act (G42)
  if (in.key == Key::toggle_hints) {
    hints_shown_ = !hints_shown_;  // View (§5.4): focus and the page stay as they are
    return {};
  }
  if (place_.open) {
    return place_input(in);  // what is moved on the screen has every key until it ends (D506)
  }
  if (map_key(in)) {
    return {};  // a map's own keys while it moves, or Enter beginning to (D303)
  }
  if (graph_key(in)) {
    return {};  // a graph's own keys while it is explored, or Enter beginning to (D362)
  }
  if (in.key == Key::scroll_up || in.key == Key::scroll_down) {
    // The right stick (§5.4): a step of the page, as a third of the wheel's notch; the page stays where it is left
    // until a key moves focus, as after the wheel.
    if (!capture_open()) {
      const float step = std::round(40.0f * scale_);
      scroll_ = std::max(0.0f, in.key == Key::scroll_up ? scroll_ - step : scroll_ + step);
      follow_ = false;
    }
    return {};
  }
  if (in.repeat && (!repeat_stays_ || !repeat_acts(in))) {
    // A held key's repeat that would do more than move along or step a number, or whose press took focus into another
    // part of the menu (the rail's → into the page): a fresh press does it (D270).
    return {};
  }
  master_focus_pending_ = false;  // a key moves focus on its own from now on
  map_focus_pending_ = false;
  tab_focus_pending_ = tab_focus_pending_ && scope_ != Scope::page;
  const std::string waited_for = std::exchange(refocus_name_, std::string());
  if (scope_ == Scope::top && top_focus_ == kTopScope && in.key == Key::activate) {
    refocus_name_ = waited_for;  // the chooser again before the last scope's members came: the same element (D430)
  }
  if (in.key == Key::activate && !editing() && !capture_open() && scope_ == Scope::page &&
      (running(focused()) || at_work(focused()))) {
    return {};  // a control waiting for its command's answer takes no press (D216, D501)
  }
  const std::string sender = focused();
  if (answers_ && in.key == Key::activate && !in.repeat && !editing() && !capture_open() &&
      !(press_.down && press_.name == sender)) {  // not the mouse's own press, seen as long as it is held
    pressed(sender, false);  // seen, for a moment: the host's clock ends it (D501)
  }
  const Region from = region();
  // A repeat's step at a bound changes nothing: nothing is sent (a mod's queue would fill at the stick's pace).
  Json held;
  if (in.repeat && scope_ == Scope::page && page_focus_ < focus_.size() &&
      (focus_[page_focus_].kind == FocusKind::setting || focus_[page_focus_].kind == FocusKind::shortcut)) {
    held = value(settings_[focus_[page_focus_].index].key);
  }
  Action action = input_body(in);
  if (!moving_map_.empty() &&
      !(scope_ == Scope::page && page_focus_ < focus_.size() && focus_[page_focus_].kind == FocusKind::map &&
        focus_[page_focus_].id == moving_map_)) {
    moving_map_.clear();  // focus went elsewhere (a search, the rail): the map no longer moves
  }
  if (!moving_graph_.empty() &&
      !(scope_ == Scope::page && page_focus_ < focus_.size() && focus_[page_focus_].kind == FocusKind::graph &&
        focus_[page_focus_].id == moving_graph_)) {
    moving_graph_.clear();  // and a graph is no longer explored (D362)
  }
  if (!in.repeat) {
    repeat_stays_ = region() == from;
  } else if (!(region() == from)) {
    repeat_stays_ = false;  // a repeat that took focus elsewhere after all: the rest of the hold does nothing
  }
  if (in.repeat && action.kind == Action::Kind::command && action.command.name == "settings.set" &&
      action.command.args.is_object() && action.command.args.contains("value") &&
      action.command.args.at("value") == held) {
    return {};
  }
  note_running(action, sender);
  note_asked(action, sender);
  note_sent(action);
  if (on_master_row() && master() != nullptr) {
    expected_.erase(current().id);  // the player chooses by hand: a save's choice waiting for its row goes (D218)
  }
  follow_master();
  go_into_tab();
  return action;
}

Action PageView::pointer(const Pointer& in) {
  if (in.kind != Pointer::Kind::leave) {
    focus_shown_ = false;  // the mouse: the ring goes, the focus stays (G42)
    pad_mode_ = false;     // and the key hints are the keyboard's again (D242)
  }
  if ((in.kind == Pointer::Kind::release && in.button == kButtonLeft) || in.kind == Pointer::Kind::leave) {
    let_go();  // before a map or a graph takes the release for its own drag
  }
  if (place_.open) {
    pointer_x_ = in.x;
    pointer_y_ = in.y;
    pointer_in_ = in.kind != Pointer::Kind::leave;
    return place_pointer(in);  // the card alone: no page is drawn under it (D506)
  }
  if (map_pointer(in)) {
    return {};  // a map dragged or zoomed by the wheel (D303)
  }
  if (graph_pointer(in)) {
    return {};  // a graph turned, moved, zoomed or a node chosen (D362)
  }
  if (in.button != kButtonLeft && (in.kind == Pointer::Kind::press || in.kind == Pointer::Kind::release)) {
    return {};  // the right button and the wheel held do nothing but turn and move a map or a graph (D305, D509)
  }
  if (in.kind == Pointer::Kind::wheel) {
    map_focus_pending_ = false;  // the player reads on: the page stays where they scroll it
  }
  press_left_.reset();
  if (in.kind == Pointer::Kind::press) {
    master_focus_pending_ = false;
    map_focus_pending_ = false;
    tab_focus_pending_ = false;
    if (const Hit* on = hit_at(in.x, in.y); on == nullptr || on->scope != Scope::top || on->index != kTopScope) {
      refocus_name_.clear();  // (the chooser again keeps it, as its key does)
    }
    repeat_stays_ = false;  // a held key's repeats stop at a press of the mouse (D270)
    if (const Hit* hit = hit_at(in.x, in.y); hit != nullptr && !sheet_open_ && !capture_open()) {
      const std::string name = name_of(hit->scope, hit->index);
      if (!editing() && (running(name) || at_work(name))) {
        return {};
      }
      pressed(name, true, hit->index);  // seen at once, whatever the press does (D501)
    }
  }
  Action action = pointer_body(in);
  if (action.kind == Action::Kind::command) {
    note_running(action, focused());  // a click focuses what it acts on
    note_asked(action, focused());
  }
  note_sent(action);  // a command the mouse sent: its answer is never held (D252)
  if (in.kind == Pointer::Kind::press) {
    if (on_master_row() && master() != nullptr) {
      expected_.erase(current().id);  // as a key's (D218)
    }
    follow_master();
    go_into_tab();
  }
  return action;
}

// ---- What a button answers (§3.9, D501).

namespace {

// Whether an element is a button that shows its command's answer. A setting, a table's switch and a flow's steps show
// theirs themselves.
bool shows_answer(std::string_view name) {
  for (const char* prefix : {"action:", "section-action:", "row:", "submit:", "editor:", "secret:", "share:"}) {
    if (name.rfind(prefix, 0) == 0) {
      return true;
    }
  }
  return false;
}

}  // namespace

void PageView::pressed(std::string name, bool down, std::size_t index) {
  press_ = Press{std::move(name), now_ms_ != 0 ? now_ms_ + kPressedMs : kFromNextTick, down, index};
}

void PageView::let_go() {
  press_.down = false;
}

bool PageView::at_work(std::string_view element) const {
  return !at_work_.empty() && at_work_.find(sender_name(element)) != at_work_.end();
}

void PageView::note_asked(const Action& action, const std::string& sender) {
  last_sender_.clear();
  if (answers_ && action.kind == Action::Kind::command && shows_answer(sender)) {
    last_sender_ = sender_name(sender);
    at_work_[last_sender_] = AtWork{now_ms_ != 0 ? now_ms_ : kFromNextTick, false};
    said_.erase(last_sender_);
  }
}

void PageView::answered(const std::string& sender, Answer answer) {
  if (sender.empty() || at_work_.erase(sender) == 0 || answer == Answer::unsaid) {
    return;
  }
  said_[sender] = Said{now_ms_ != 0 ? now_ms_ + kSaidMs : kFromNextTick, answer == Answer::taken};
}

bool PageView::answer_tick() {
  bool changed = false;
  if (press_.until == kFromNextTick) {
    press_.until = now_ms_ + kPressedMs;
  } else if (!press_.name.empty() && !press_.down && now_ms_ >= press_.until) {
    press_ = Press{};
    changed = true;
  }
  for (auto at = at_work_.begin(); at != at_work_.end();) {
    AtWork& work = at->second;
    if (work.since == kFromNextTick) {
      work.since = now_ms_;
    } else if (now_ms_ >= work.since + kAtWorkMostMs) {
      at = at_work_.erase(at);
      changed = true;
      continue;
    } else if (!work.shown && now_ms_ >= work.since + kAtWorkMs) {
      work.shown = true;
      changed = true;
    }
    ++at;
  }
  for (auto at = said_.begin(); at != said_.end();) {
    if (at->second.until == kFromNextTick) {
      at->second.until = now_ms_ + kSaidMs;
    } else if (now_ms_ >= at->second.until) {
      at = said_.erase(at);
      changed = true;
      continue;
    }
    ++at;
  }
  return changed;
}

std::int64_t PageView::answer_due() const noexcept {
  std::int64_t due = 0;
  const auto sooner = [&](std::int64_t at, std::int64_t from_now) {
    at = at == kFromNextTick ? now_ms_ + from_now : at;
    due = due == 0 ? at : std::min(due, at);
  };
  if (!press_.name.empty() && !press_.down) {
    sooner(press_.until, kPressedMs);
  }
  for (const auto& [name, work] : at_work_) {
    if (!work.shown) {
      sooner(work.since == kFromNextTick ? kFromNextTick : work.since + kAtWorkMs, kAtWorkMs);
    }
  }
  for (const auto& [name, said] : said_) {
    sooner(said.until, kSaidMs);
  }
  return due;
}

PageView::ButtonLook PageView::look_of(const std::string& name, bool over) const {
  if (!press_.name.empty() && press_.name == name) {
    return ButtonLook::pressed;
  }
  if (!at_work_.empty() || !said_.empty()) {
    const std::string sender = name == "pick-ok" ? capture_.sender : sender_name(name);  // the window's (D502)
    if (const auto work = at_work_.find(sender); work != at_work_.end() && work->second.shown) {
      return ButtonLook::at_work;
    }
    if (const auto said = said_.find(sender); said != said_.end()) {
      return said->second.taken ? ButtonLook::taken : ButtonLook::refused;
    }
  }
  return over ? ButtonLook::over : ButtonLook::rest;
}

void PageView::note_running(const Action& action, const std::string& sender) {
  if (action.kind != Action::Kind::command) {
    return;
  }
  const auto& slow = pages_->slow_commands;
  if (slow && std::find(slow->begin(), slow->end(), action.command.name) != slow->end()) {
    running_[action.command.name].push_back(sender_name(sender));
  }
}

void PageView::finished(std::string_view command) {
  const auto at = running_.find(command);
  if (at != running_.end() && !at->second.empty()) {
    at->second.erase(at->second.begin());
    if (at->second.empty()) {
      running_.erase(at);
    }
  }
}

bool PageView::running(std::string_view element) const {
  if (running_.empty()) {
    return false;
  }
  const std::string name = sender_name(element);
  for (const auto& [command, senders] : running_) {
    if (std::find(senders.begin(), senders.end(), name) != senders.end()) {
      return true;
    }
  }
  return false;
}

void PageView::focus_map_on_open() {
  scope_ = Scope::page;
  map_focus_pending_ = true;
  rebuild();  // lands now if the map is published, else once it is
}

void PageView::await_picture() {
  // A map's or a graph's body comes a moment after its page opens, when the page's first control may be a setting far
  // below it: the page would open scrolled down to that, its picture out of view. So a page whose first block of
  // controls is a picture not published yet waits at its top, and focus lands on the picture as it comes (D381).
  for (const protocol::PageSection& section : sections()) {
    if (!section_there(section)) {
      continue;
    }
    for (const protocol::PageBlock& block : section.blocks) {
      if (block.kind != protocol::BlockKind::component) {
        return;  // its controls come first
      }
      if (block.component != protocol::Component::map && block.component != protocol::Component::graph) {
        continue;
      }
      for (std::size_t i = 0; i < focus_.size(); ++i) {
        if (focus_[i].kind == FocusKind::map || focus_[i].kind == FocusKind::graph) {
          return;  // published already: focus_first_control() found it, or a control above it
        }
      }
      map_focus_pending_ = true;
      for (std::size_t i = 0; i < focus_.size(); ++i) {
        if (focus_[i].kind == FocusKind::section || focus_[i].kind == FocusKind::tab) {
          page_focus_ = i;
          return;
        }
      }
      return;
    }
  }
}

void PageView::focus_master_on_open() {
  const protocol::PageMaster* m = master();
  master_focus_pending_ = false;
  if (m == nullptr) {
    return;
  }
  const std::string key = chosen();
  bool any = false;
  for (std::size_t i = 0; i < focus_.size(); ++i) {
    if (focus_[i].kind == FocusKind::master_row) {
      if (!any || focus_[i].id == master_name(*m) + "/" + key) {
        page_focus_ = i;  // the row it chose last time, or the first (D215)
      }
      any = true;
    }
  }
  master_focus_pending_ = !any;
}

// ---- The editor block (D217).

namespace {

constexpr std::size_t kNoItem = static_cast<std::size_t>(-1);

// A state topic's choices ({"choices": [{value, label}]}), at most 256, as a picker's (D193).
std::vector<protocol::Choice> choices_in(const std::map<std::string, Json, std::less<>>& topics, std::string_view topic) {
  std::vector<protocol::Choice> out;
  const auto found = topics.find(topic);
  if (found == topics.end() || !found->second.is_object() || !found->second.contains("choices") ||
      !found->second["choices"].is_array()) {
    return out;
  }
  for (const Json& c : found->second["choices"]) {
    if (out.size() < 256 && c.is_object() && c.contains("value") && c["value"].is_string() &&
        !c["value"].get_ref<const std::string&>().empty()) {
      out.push_back(protocol::Choice{c["value"].get<std::string>(), c.contains("label") && c["label"].is_string()
                                                                         ? c["label"].get<std::string>()
                                                                         : c["value"].get<std::string>()});
    }
  }
  return out;
}

}  // namespace

std::string PageView::editor_part_name(EditorPart part) {
  switch (part) {
    case EditorPart::save: return "save";
    case EditorPart::check: return "check";
    case EditorPart::reset: return "reset";
    case EditorPart::restore: return "restore";
    case EditorPart::reload: return "reload";
    case EditorPart::notes: return "notes";
    case EditorPart::draft: return "draft";
    case EditorPart::use_all: return "use_all";
    default: return "field";
  }
}

std::string PageView::editor_hints(const Focus& f) {
  EditorAt at;
  if (!editor_of(f, at)) {
    return "Esc  Back";
  }
  const auto part = static_cast<EditorPart>(f.part);
  const std::string name = name_of(Scope::page, page_focus_);
  if (running(name)) {
    return "Working…    Esc  Back";
  }
  if (confirming_ == name) {
    return "Enter  Confirm    Esc  Back";
  }
  if (part == EditorPart::notes) {
    return "Enter  Type    Esc  Back";
  }
  if (part == EditorPart::add) {
    return "Enter  Add an item    Esc  Back";
  }
  if (part != EditorPart::field && part != EditorPart::item) {
    return part == EditorPart::draft && !at.doc.draft_blocked.empty() ? "Not available now    Esc  Back"
                                                                      : "Enter  Press    Esc  Back";
  }
  if (f.index >= at.doc.fields.size()) {
    return "Esc  Back";
  }
  const EditorField& field = at.doc.fields[f.index];
  if (!field.locked.empty()) {
    return "Locked    Esc  Back";
  }
  if (part == EditorPart::item) {
    const Json& items = at.state->value(field);
    if (items.is_array() && f.sub < items.size() && !list_item(items[f.sub]).locked.empty()) {
      return "Shift+↑ ↓  Move    Esc  Back";
    }
    return !field.choices.empty() || !field.choices_from.empty()
               ? "Enter  Edit    ← →  Choose    Shift+↑ ↓  Move    R  Remove    Esc  Back"
               : "Enter  Edit    Shift+↑ ↓  Move    R  Remove    Esc  Back";
  }
  const char* undo = field.nullable ? "R  Undo, then not set here" : "R  Undo";
  switch (field.kind) {
    case FieldKind::line:
    case FieldKind::prose:
      return std::string("Enter  Edit    ") + undo + "    Esc  Back";
    case FieldKind::number:
      return std::string("← →  Change    Shift+← →  By ten    ") + undo + "    Esc  Back";
    case FieldKind::toggle:
      return std::string("Enter  Toggle    ") + undo + "    Esc  Back";
    default:
      return std::string("← →  Choose    ") + undo + "    Esc  Back";
  }
}

bool PageView::editor_of(const Focus& f, EditorAt& out) {
  if (f.kind != FocusKind::editor || f.block == nullptr || !f.block->editor) {
    return false;
  }
  out.block = f.block;
  out.topic = topic_of(*f.block);
  const auto body = topics_.find(out.topic);
  if (out.topic.empty() || body == topics_.end() || !EditorDocument::parse(body->second, out.doc)) {
    return false;
  }
  out.state = &editors_[out.topic];
  out.eid = f.id.substr(0, f.id.find('/', f.id.find('/') + 1));  // "<section>/<n>"
  return true;
}

const EditorState* PageView::editor_state(std::string_view topic) const {
  const auto found = editors_.find(topic);
  return found != editors_.end() ? &found->second : nullptr;
}

void PageView::editor_set(EditorAt& at, const EditorField& field, Json value) {
  at.state->set(field, std::move(value));
  if (at.state->dirty() && at.state->base_rev == 0) {
    at.state->base_rev = at.doc.rev;  // the revision the edits are over (a save against another answers conflict)
  } else if (!at.state->dirty()) {
    at.state->base_rev = 0;
  }
}

void PageView::start_editor_edit(EditKind kind, std::string id, std::string_view text, std::size_t chars,
                                 const EditorAt& at, std::string field, std::size_t item, bool prose) {
  // A field's room: its characters at four bytes each, or 4 KiB with no cap of its own.
  start_edit(kind, std::move(id), std::string_view{}, 0, false, at.block);
  edit_.field = TextField(text, chars != 0 ? chars * 4 : 4096, chars);
  edit_.topic = at.topic;
  edit_.editor_field = std::move(field);
  edit_.item = item;
  edit_.prose = prose;
}

Action PageView::editor_command(EditorAt& at, EditorPart part, const std::string& sender) {
  if (block_greyed(at.block)) {
    return {};  // a greyed page's editor is inert (D188)
  }
  const protocol::EditorBlock& ed = *at.block->editor;
  EditorState& st = *at.state;
  Action action;
  action.kind = Action::Kind::command;
  action.command.space = pages_->space;
  const auto rev = [&] { return st.dirty() && st.base_rev != 0 ? st.base_rev : at.doc.rev; };
  switch (part) {
    case EditorPart::save:
      action.command.name = ed.save;
      action.command.args = Json::object({{"target", at.doc.target}, {"rev", rev()}, {"doc", st.doc(at.doc)}});
      break;
    case EditorPart::check:
      action.command.name = *ed.check;
      action.command.args = Json::object({{"target", at.doc.target}, {"rev", rev()}, {"doc", st.doc(at.doc)}});
      break;
    case EditorPart::reset:
      if (confirming_ != sender) {
        ask(sender, std::nullopt);  // every field back to the space's own: asks first (§7.3)
        return {};
      }
      confirming_.clear();
      action.command.name = *ed.reset;
      action.command.args = Json::object({{"target", at.doc.target}, {"all", true}, {"confirm", true}});
      break;
    case EditorPart::restore:
      action.command.name = *ed.restore;
      action.command.args = Json::object({{"target", at.doc.target}});
      break;
    case EditorPart::draft:
      if (!at.doc.draft_blocked.empty()) {
        return {};  // the space says why not, beside the button
      }
      action.command.name = *ed.draft;
      action.command.args = Json::object({{"target", at.doc.target}, {"notes", st.notes}});
      break;
    case EditorPart::reload:
      if (st.dirty() && confirming_ != sender) {
        ask(sender, std::nullopt);  // the player's unsaved edits go: asks first
        return {};
      }
      confirming_.clear();
      st.clear();
      rebuild();
      return {};
    case EditorPart::use_all:
      for (const EditorField& field : at.doc.fields) {
        if (st.draft.count(field.id) != 0) {
          at.state->use(field);
        }
      }
      if (st.dirty() && st.base_rev == 0) {
        st.base_rev = at.doc.rev;  // the revision the edits are over
      }
      rebuild();
      return {};
    default:
      return {};
  }
  editor_sent_[sender] = EditorSent{at.topic, current().id};  // where its answer goes, whatever is open when it comes
  return action;
}

Action PageView::editor_input(const Focus& f, const Input& in, bool& handled) {
  handled = false;
  EditorAt at;
  if (!editor_of(f, at)) {
    return {};
  }
  const auto part = static_cast<EditorPart>(f.part);
  const std::string sender = name_of(Scope::page, page_focus_);
  const bool on_field = part == EditorPart::field || part == EditorPart::item || part == EditorPart::add ||
                        part == EditorPart::use || part == EditorPart::keep;
  if (on_field && f.index >= at.doc.fields.size()) {
    return {};
  }
  const EditorField* field = on_field ? &at.doc.fields[f.index] : nullptr;
  const bool inert = block_greyed(at.block) || (field != nullptr && !field->locked.empty());
  const auto refocus = [&](const std::string& name) {
    rebuild();
    for (std::size_t i = 0; i < focus_.size(); ++i) {
      if (name_of(Scope::page, i) == name) {
        page_focus_ = i;
      }
    }
  };
  const auto text_of_value = [](const Json& v) { return v.is_string() ? v.get<std::string>() : std::string(); };
  // A choice, a pick, a number's or a list item's next or previous value.
  const auto step = [&](int direction, bool shift) -> bool {
    if (field == nullptr || inert) {
      return false;
    }
    const Json& v = at.state->value(*field);
    if (field->kind == FieldKind::choice || field->kind == FieldKind::pick) {
      std::vector<protocol::Choice> choices =
          field->kind == FieldKind::pick ? choices_in(topics_, field->choices_from) : field->choices;
      if (field->nullable) {
        choices.insert(choices.begin(), protocol::Choice{"", "Not set here"});
      }
      if (choices.empty()) {
        return true;
      }
      std::size_t at_index = choices.size();
      for (std::size_t i = 0; i < choices.size(); ++i) {
        if ((v.is_string() && choices[i].value == v.get_ref<const std::string&>()) ||
            (v.is_null() && choices[i].value.empty())) {
          at_index = i;
        }
      }
      const std::size_t n = choices.size();
      const std::size_t next = at_index == n ? (direction > 0 ? 0 : n - 1) : (at_index + (direction > 0 ? 1 : n - 1)) % n;
      editor_set(at, *field, choices[next].value.empty() && field->nullable ? Json() : Json(choices[next].value));
      return true;
    }
    if (field->kind == FieldKind::number) {
      double n = v.is_number() ? v.get<double>() : field->min.value_or(0);
      n += direction * (shift ? 10 : 1);
      const double lo = field->min.value_or(n);
      const double hi = field->max.value_or(n);
      if (lo <= hi) {
        n = std::clamp(n, lo, hi);  // a space's min above its max: no bounds of GraceUI's
      }
      editor_set(at, *field, Json(static_cast<std::int64_t>(std::llround(n))));
      return true;
    }
    if (field->kind == FieldKind::toggle) {
      editor_set(at, *field, Json(!(v.is_boolean() && v.get<bool>())));
      return true;
    }
    if (part == EditorPart::item && (!field->choices.empty() || !field->choices_from.empty())) {
      Json items = v.is_array() ? v : Json::array();
      if (f.sub >= items.size()) {
        return true;
      }
      ListItem item = list_item(items[f.sub]);
      if (!item.locked.empty()) {
        return true;
      }
      const std::vector<protocol::Choice> choices =
          !field->choices.empty() ? field->choices : choices_in(topics_, field->choices_from);
      if (choices.empty()) {
        return true;
      }
      std::size_t idx = choices.size();
      for (std::size_t i = 0; i < choices.size(); ++i) {
        if (choices[i].value == item.choice) {
          idx = i;
        }
      }
      const std::size_t n = choices.size();
      item.choice = choices[idx == n ? 0 : (idx + (direction > 0 ? 1 : n - 1)) % n].value;
      items[f.sub] = list_json(item, true);
      editor_set(at, *field, items);
      return true;
    }
    return false;
  };
  switch (in.key) {
    case Key::activate:
      handled = true;
      switch (part) {
        case EditorPart::save:
        case EditorPart::check:
        case EditorPart::reset:
        case EditorPart::restore:
        case EditorPart::reload:
        case EditorPart::draft:
        case EditorPart::use_all:
          return editor_command(at, part, sender);
        case EditorPart::notes:
          start_editor_edit(EditKind::editor_notes, f.id, at.state->notes, at.block->editor->notes_max.value_or(400), at,
                            std::string(), kNoItem, true);
          return {};
        case EditorPart::field:
          if (inert) {
            return {};
          }
          if (field->kind == FieldKind::line || field->kind == FieldKind::prose) {
            start_editor_edit(EditKind::editor_text, f.id, text_of_value(at.state->value(*field)), field->max_chars, at,
                              field->id, kNoItem, field->kind == FieldKind::prose);
            return {};
          }
          step(1, false);
          rebuild();
          return {};
        case EditorPart::item: {
          const Json& items = at.state->value(*field);
          if (inert || !items.is_array() || f.sub >= items.size() || !list_item(items[f.sub]).locked.empty()) {
            return {};
          }
          start_editor_edit(EditKind::editor_text, f.id, list_item(items[f.sub]).text, field->max_chars, at, field->id,
                            f.sub, false);
          return {};
        }
        case EditorPart::add: {
          if (inert) {
            return {};
          }
          Json items = at.state->value(*field).is_array() ? at.state->value(*field) : Json::array();
          ListItem fresh;
          const bool with_choice = !field->choices.empty() || !field->choices_from.empty();
          if (with_choice) {
            const auto choices = !field->choices.empty() ? field->choices : choices_in(topics_, field->choices_from);
            fresh.choice = choices.empty() ? std::string() : choices.front().value;
          }
          items.push_back(list_json(fresh, with_choice));
          const std::size_t added = items.size() - 1;
          editor_set(at, *field, items);
          const std::string name = "editor:" + at.eid + "/i/" + field->id + "/" + std::to_string(added);
          refocus(name);
          start_editor_edit(EditKind::editor_text, name.substr(7), std::string(), field->max_chars, at, field->id, added,
                            false);
          return {};
        }
        case EditorPart::use:
        case EditorPart::keep: {
          if (part == EditorPart::use) {
            at.state->use(*field);
            editor_set(at, *field, at.state->value(*field));
          } else {
            at.state->keep(field->id);
          }
          // Back to the field: its own stop, or a list's first item (or its Add).
          const Json& items = at.state->value(*field);
          refocus(field->kind != FieldKind::list ? "editor:" + at.eid + "/f/" + field->id
                  : items.is_array() && !items.empty() ? "editor:" + at.eid + "/i/" + field->id + "/0"
                                                       : "editor:" + at.eid + "/add/" + field->id);
          return {};
        }
      }
      return {};
    case Key::left:
    case Key::right:
      if ((part == EditorPart::field || part == EditorPart::item) && step(in.key == Key::right ? 1 : -1, in.shift)) {
        handled = true;
        rebuild();
      }
      return {};
    case Key::up:
    case Key::down:
      if (part == EditorPart::item && in.shift && !inert) {
        // Shift+↑ ↓: the item moves, a locked one too (its place is the player's), focus with it.
        Json items = at.state->value(*field);
        const std::size_t to = in.key == Key::up ? f.sub - 1 : f.sub + 1;
        if (items.is_array() && f.sub < items.size() && to < items.size()) {
          std::swap(items[f.sub], items[to]);
          editor_set(at, *field, items);
          refocus("editor:" + at.eid + "/i/" + field->id + "/" + std::to_string(to));
        }
        handled = true;
      }
      return {};
    case Key::reset:
      handled = true;
      if (field == nullptr || inert) {
        return {};
      }
      if (part == EditorPart::item) {
        Json items = at.state->value(*field);
        if (items.is_array() && f.sub < items.size() && list_item(items[f.sub]).locked.empty()) {
          items.erase(items.begin() + static_cast<std::ptrdiff_t>(f.sub));
          editor_set(at, *field, items);
          refocus(f.sub > 0 ? "editor:" + at.eid + "/i/" + field->id + "/" + std::to_string(f.sub - 1)
                            : "editor:" + at.eid + "/add/" + field->id);
        }
        return {};
      }
      if (at.state->edits.count(field->id) != 0) {
        at.state->edits.erase(field->id);  // R: the edit undone, back to the space's value
        editor_set(at, *field, at.state->value(*field));
      } else if (field->nullable && !field->value.is_null()) {
        editor_set(at, *field, Json());  // R again: left to the space, "not set here"
      }
      rebuild();
      return {};
    default:
      return {};
  }
}

void PageView::editor_answer(std::string_view where, const protocol::Result& result) {
  const auto sent = editor_sent_.find(where);
  if (sent == editor_sent_.end()) {
    return;
  }
  const std::string topic = sent->second.topic;
  const std::string page = sent->second.page;
  editor_sent_.erase(sent);
  EditorState& st = editors_[topic];
  EditorDocument doc;
  const auto body = topics_.find(topic);
  const bool have = body != topics_.end() && EditorDocument::parse(body->second, doc);
  const std::string part = std::string(where.substr(where.rfind('/') + 1));
  const bool ok = !result.error.has_value();
  const Json answer = result.body ? Json(*result.body) : Json::object();
  const std::string words = result.detail ? *result.detail : std::string();
  if (part == "save") {
    if (ok) {
      st.clear();  // saved: the space publishes the document again, with its new revision
      // The row to choose next (D218): a member's key of the page's master's, taken once the list has it.
      const protocol::Page* on = nullptr;
      for (const protocol::Page& p : pages_->pages) {
        if (p.id == page) {
          on = &p;
        }
      }
      if (on != nullptr && on->master && answer.is_object() && answer.contains("chosen") && answer["chosen"].is_string() &&
          member_key(on->master->detail, answer["chosen"].get_ref<const std::string&>())) {
        expected_[page] = answer["chosen"].get<std::string>();
        settle_expected();
      }
    } else if (*result.error == protocol::ErrorCode::conflict) {
      st.conflict = true;
      st.top = words.empty() ? "Changed elsewhere since you opened it." : words;
    } else {
      st.take_messages(answer);
      st.top = words.empty() ? "Not saved: see the messages below." : words;
    }
  } else if (part == "check") {
    st.take_messages(answer);
    st.top = !ok ? (words.empty() ? "Not checked." : words) : st.messages.empty() ? "No problems found." : "";
  } else if (part == "reset" || part == "restore") {
    if (ok) {
      st.clear();
    } else {
      st.top = words.empty() ? "Not done." : words;
    }
  } else if (part == "draft") {
    if (ok && have) {
      st.take_draft(doc, answer);
      st.top = st.draft.empty() && st.notice.empty() ? "The draft proposed nothing." : "";
    } else {
      st.top = words.empty() ? "No draft came." : words;
    }
  }
  const std::string was = focused();
  rebuild();
  for (std::size_t i = 0; scope_ == Scope::page && i < focus_.size(); ++i) {
    if (name_of(Scope::page, i) == was) {
      page_focus_ = i;
    }
  }
}

// ---- Text entry (§5.6, D57, G38 (a)).

namespace {

// A string's bytes overwritten, then emptied: a secret's copy, once it is in its command.
void wipe(std::string& text) noexcept {
  volatile char* bytes = text.data();
  for (std::size_t i = 0; i < text.size(); ++i) {
    bytes[i] = '\0';
  }
  text.clear();
}

constexpr std::size_t kSearchHits = 8;       // search's results in game (§4.3)
constexpr std::size_t kSearchMax = 128;      // its query's bytes
constexpr std::size_t kSettingTextMax = 1024;  // a text's or a secret's value, as the settings store bounds it

}  // namespace

std::string PageView::form_id(const protocol::PageSection& section, std::size_t index, bool advanced) {
  return section.id + "/" + (advanced ? "a" : "") + std::to_string(index);
}

// A form about the chosen row (1.40, D499) is that row's: what is typed in it, its refusal and its focus stay there when
// another row is chosen, and come back with it.
std::string PageView::form_of(const protocol::PageBlock& block, const protocol::PageSection& section, std::size_t index,
                              bool advanced) const {
  return form_id(section, index, advanced) + (block.key ? "@" + chosen() : std::string());
}

std::string PageView::secret_id(const protocol::PageBlock& block, const Json& row, std::size_t r) {
  const std::string key = row.is_object() && block.row_secret ? cell_words(row, block.row_secret->key) : std::string();
  return cell_base(block) + "/" + (key.empty() ? std::to_string(r) : key);
}

void PageView::start_edit(EditKind kind, std::string id, std::string_view text, std::size_t max, bool masked,
                          const protocol::PageBlock* block, Json row_key) {
  end_edit();
  ++edit_serial_;  // another edit, even of the same field (D275)
  edit_.kind = kind;
  edit_.id = std::move(id);
  edit_.field = TextField(text, max);
  edit_.masked = masked;
  edit_.offset = 0;
  edit_.block = block;
  edit_.page = current().id;
  edit_.row_key = std::move(row_key);
  refusals_.erase(edit_.id);  // a new try: the last refusal's line goes
}

void PageView::end_edit() {
  if (edit_.masked) {
    edit_.field.wipe();
  }
  edit_ = Edit{};
  caret_rect_ = {};
  edit_box_ = {};
  edit_stops_.clear();
  prose_stops_.clear();
}

void PageView::editor_store() {
  EditorState& st = editors_[edit_.topic];
  if (edit_.kind == EditKind::editor_notes) {
    st.notes = edit_.field.text();
    return;
  }
  EditorAt at;
  const auto body = topics_.find(edit_.topic);
  if (body == topics_.end() || !EditorDocument::parse(body->second, at.doc)) {
    return;
  }
  const EditorField* field = at.doc.field(edit_.editor_field);
  if (field == nullptr) {
    return;
  }
  at.block = edit_.block;
  at.topic = edit_.topic;
  at.state = &st;
  if (edit_.item == kNoItem) {
    editor_set(at, *field, Json(edit_.field.text()));
    return;
  }
  Json items = st.value(*field);
  if (!items.is_array() || edit_.item >= items.size()) {
    return;
  }
  ListItem item = list_item(items[edit_.item]);
  if (!item.locked.empty()) {
    return;
  }
  item.text = edit_.field.text();
  items[edit_.item] = list_json(item, !field->choices.empty() || !field->choices_from.empty());
  editor_set(at, *field, std::move(items));
}

void PageView::edited() {
  if (edit_.kind == EditKind::form_field) {
    // Kept in the view until the space accepts the form (G38 (2)), for its page alone (D438).
    form_values_[of_page(edit_.page, edit_.id)] = edit_.field.text();
  } else if (edit_.kind == EditKind::editor_text || edit_.kind == EditKind::editor_notes) {
    editor_store();  // kept at each change, so that no close path loses it (G38 (2))
  } else if (edit_.kind == EditKind::search) {
    search_query_ = edit_.field.text();
    search_hits_ = search_all(search_query_, kSearchHits);  // every space's the menu shows (D219)
    search_pick_ = 0;
  } else if (edit_.kind == EditKind::filter_search) {
    // A filter bar's search (D250), applied as it is typed; its rows and the bar's own stops follow.
    const std::string key = edit_.id.substr(0, edit_.id.rfind('/'));  // "<key>/search"
    filters_[key].search = edit_.field.text();
    const std::string id = edit_.id;
    rebuild();
    refocus(id);
  } else if (edit_.kind == EditKind::choice) {
    capture_.query = edit_.field.text();
    choices_searched();
  } else if (edit_.kind == EditKind::words) {
    capture_.query = edit_.field.text();
    capture_.words.clear();  // a refusal was about what stood there
  }
}

// A list's new item left empty goes again: an item the player added has no key of the space's.
bool PageView::drop_empty_item() {
  if (!edit_.field.text().empty() || edit_.item == kNoItem) {
    return false;
  }
  const auto body = topics_.find(edit_.topic);
  EditorAt at;
  if (body == topics_.end() || !EditorDocument::parse(body->second, at.doc)) {
    return false;
  }
  const EditorField* field = at.doc.field(edit_.editor_field);
  if (field == nullptr) {
    return false;
  }
  at.block = edit_.block;
  at.topic = edit_.topic;
  at.state = &editors_[edit_.topic];
  Json items = at.state->value(*field);
  if (!items.is_array() || edit_.item >= items.size() || !list_item(items[edit_.item]).key.is_null() ||
      !list_item(items[edit_.item]).locked.empty()) {
    return false;
  }
  items.erase(items.begin() + static_cast<std::ptrdiff_t>(edit_.item));
  editor_set(at, *field, std::move(items));
  return true;
}

Action PageView::finish_edit(bool keep, int move_on) {
  Action action;
  std::string text = edit_.field.text();
  switch (edit_.kind) {
    case EditKind::setting:
      if (const Setting* st = setting(edit_.id); keep && st != nullptr) {
        if (edit_.masked) {
          if (!text.empty()) {
            action = set(*st, Json(text));
            values_[st->key] = "set";  // the view keeps whether it is set, never the secret (invariant 5)
          }
        } else if (numeric(st->type)) {
          // A slider's typed entry (D266): a value on its grid within its bounds, or the bounds in words on its row.
          Typed typed = typed_value(*st, text);
          if (typed.ok && value(st->key) != typed.value) {
            action = set(*st, std::move(typed.value));
          } else if (!typed.ok && !typed.words.empty()) {
            refusals_[st->key] = std::move(typed.words);
          }
        } else if (value(st->key) != Json(text)) {
          action = set(*st, Json(text));
        }
      }
      break;
    case EditKind::form_field:
      form_values_[of_page(edit_.page, edit_.id)] = text;
      break;
    case EditKind::row_secret:
      if (keep && !text.empty() && edit_.block != nullptr && edit_.block->row_secret) {
        action.kind = Action::Kind::command;
        action.command.space = pages_->space;
        action.command.name = edit_.block->row_secret->command;
        action.command.args = Json::object({{edit_.block->row_secret->key, edit_.row_key}, {"value", text}});
      }
      break;
    case EditKind::editor_text:
      if (drop_empty_item()) {
        end_edit();
        rebuild();
        return action;
      }
      break;
    case EditKind::filter_search:
      if (!keep) {
        // Escape empties the search, as the browser's search field does (D250).
        const std::string key = edit_.id.substr(0, edit_.id.rfind('/'));
        const std::string id = edit_.id;
        filters_[key].search.clear();
        end_edit();
        rebuild();
        refocus(id);
        return action;
      }
      break;  // its text is applied at each change (edited)
    case EditKind::editor_notes:
    case EditKind::search:
    case EditKind::choice:
    case EditKind::words:
    case EditKind::none:
      break;  // an editor's text is kept at each change (editor_store)
  }
  if (edit_.masked) {
    wipe(text);
  }
  end_edit();
  if (move_on != 0 && !focus_.empty()) {
    page_focus_ = move_on > 0 ? std::min(page_focus_ + 1, focus_.size() - 1) : (page_focus_ > 0 ? page_focus_ - 1 : 0);
  }
  return action;
}

void PageView::focus_setting(std::string_view key) {
  // Its tab, its section opened and its Advanced disclosure if it is under one, then its row focused.
  const protocol::Page& page = current();
  const auto holds = [&](const std::vector<protocol::PageBlock>& blocks) {
    for (const protocol::PageBlock& block : blocks) {
      if (block.kind == protocol::BlockKind::settings) {
        for (const std::string& k : block.keys.value_or(std::vector<std::string>{})) {
          if (k == key) {
            return true;
          }
        }
      }
    }
    return false;
  };
  const auto open_in = [&](const std::vector<protocol::PageSection>& list) {
    for (const protocol::PageSection& section : list) {
      const bool plain = holds(section.blocks);
      const bool advanced = section.advanced && holds(*section.advanced);
      if (plain || advanced) {
        collapsed_.erase(page.id + "/" + section.id);
        if (advanced) {
          advanced_open_.insert(page.id + "/" + section.id);
        }
        return true;
      }
    }
    return false;
  };
  if (page.tabs) {
    for (std::size_t t = 0; t < page.tabs->size(); ++t) {
      if (open_in((*page.tabs)[t].sections)) {
        show_tab(t);
        break;
      }
    }
  } else if (page.sections) {
    open_in(*page.sections);
  }
  rebuild();
  bool found = false;
  for (std::size_t i = 0; i < focus_.size(); ++i) {
    if (focus_[i].kind == FocusKind::setting && focus_[i].id == key) {
      page_focus_ = i;
      scope_ = Scope::page;
      tab_focus_pending_ = false;  // found: nothing that comes later moves it
      found = true;
    }
  }
  if (!found && sections_unknown_) {
    refocus_name_ = "setting:" + std::string(key);  // under where the page ends for a moment (D443): once it is drawn
    tab_focus_pending_ = false;
  }
}

Action PageView::open_hit(const SearchHit& hit) {
  if (!hit.space.empty()) {
    // Another space's (D219): the host switches to it, opens the home page and reveals the row.
    Action action;
    action.kind = Action::Kind::switch_space;
    action.space = hit.space;
    action.page = hit.page;
    action.key = hit.key;
    action.row = hit.row;
    scope_ = Scope::page;
    return action;
  }
  if (!hit.thing.empty()) {
    // A thing of the space's own (D508): its page, with its row chosen in the page's list.
    if (!present(hit.page) || !open_row(hit.page, hit.row)) {
      return {};
    }
    scope_ = Scope::page;
    Action action;
    action.kind = Action::Kind::opened_page;
    action.page = hit.page;
    return action;
  }
  for (std::size_t p = 0; p < pages_->pages.size(); ++p) {
    if (pages_->pages[p].id == hit.page && present(hit.page)) {
      Action action = open_index(p, Scope::page);
      if (!hit.key.empty()) {
        focus_setting(hit.key);  // the row focused on its home page, on its tab (§4.3)
      }
      return action;
    }
  }
  return {};
}

Action PageView::edit(const EditInput& in) {
  if (!editing()) {
    return {};
  }
  using Move = TextField::Move;
  TextField& f = edit_.field;
  switch (in.key) {
    case EditKey::left:
      f.move(in.ctrl ? Move::word_left : Move::left, in.shift);
      return {};
    case EditKey::right:
      f.move(in.ctrl ? Move::word_right : Move::right, in.shift);
      return {};
    case EditKey::home:
      f.move(Move::home, in.shift);
      return {};
    case EditKey::end:
      f.move(Move::end, in.shift);
      return {};
    case EditKey::backspace:
      if (f.backspace(in.ctrl)) {
        edited();
      }
      return {};
    case EditKey::erase:
      if (f.erase(in.ctrl)) {
        edited();
      }
      return {};
    case EditKey::select_all:
      f.select_all();
      return {};
    case EditKey::copy:
    case EditKey::cut:
      if (!edit_.masked && f.selected()) {  // never a secret's (invariant 5)
        clipboard_ = in.key == EditKey::cut ? f.cut() : std::string(f.selection());
        has_clipboard_ = true;
        if (in.key == EditKey::cut) {
          edited();
        }
      }
      return {};
    case EditKey::up:
    case EditKey::down:
      if (edit_.prose && !prose_stops_.empty()) {
        // By line, as the last layout wrapped it: the boundary nearest the caret's x on the line above or below, or the
        // field's start or end from its first or last line.
        float cx = 0;
        float top = 0;
        for (const auto& [at, x, line_top] : prose_stops_) {
          if (at == f.caret()) {
            cx = x;
            top = line_top;
          }
        }
        const float want = top + (in.key == EditKey::up ? -prose_line_ : prose_line_);
        std::size_t best = in.key == EditKey::up ? 0 : f.text().size();
        float nearest = 1e30f;
        for (const auto& [at, x, line_top] : prose_stops_) {
          if (std::fabs(line_top - want) < 0.5f && std::fabs(x - cx) < nearest) {
            nearest = std::fabs(x - cx);
            best = at;
          }
        }
        f.place(best, in.shift);
        return {};
      }
      if (edit_.kind == EditKind::search && !search_hits_.empty()) {
        search_pick_ = in.key == EditKey::up ? (search_pick_ > 0 ? search_pick_ - 1 : 0)
                                             : std::min(search_pick_ + 1, search_hits_.size() - 1);
      }
      if (edit_.kind == EditKind::choice) {
        move_pick(in.key == EditKey::up ? -1 : 1);
      }
      return {};
    case EditKey::enter:
      if (edit_.kind == EditKind::choice || edit_.kind == EditKind::words) {
        const std::string sender = focused();
        Action taken = edit_.kind == EditKind::choice ? take_pick() : take_words();
        note_running(taken, sender);
        note_asked(taken, sender);
        return taken;
      }
      if (edit_.kind == EditKind::search) {
        if (search_hits_.empty()) {
          return {};
        }
        const SearchHit hit = search_hits_[search_pick_];
        search_query_.clear();
        search_hits_.clear();
        end_edit();
        return open_hit(hit);
      }
      return finish_edit(true, edit_.kind == EditKind::form_field ? 1 : 0);  // an editor's text: one paragraph, done
    case EditKey::tab:
      // Tab finishes the entry where it is and moves no focus (G41): in search, the query stays in its box and the
      // results close; in a field, its text is kept as Enter would keep it, the focus staying on the field.
      if (edit_.kind == EditKind::search) {
        end_edit();
        return {};
      }
      if (edit_.kind == EditKind::choice || edit_.kind == EditKind::words) {
        return {};  // the window has the keys until it closes
      }
      return finish_edit(true, 0);
    case EditKey::escape:
      if (edit_.kind == EditKind::search) {
        search_query_.clear();
        search_hits_.clear();
        end_edit();
        return {};
      }
      if (edit_.kind == EditKind::choice || edit_.kind == EditKind::words) {
        close_capture();
        return {};
      }
      return finish_edit(edit_.kind == EditKind::form_field, 0);  // a form's or an editor's text stays; an edit is dropped
  }
  return {};
}

Action PageView::typed(char32_t code_point) {
  if (place_.open || (capture_open() && edit_.kind != EditKind::choice && edit_.kind != EditKind::words) || sheet_open_) {
    return {};
  }
  if (!editing()) {
    return code_point == U'/' ? input(Input{Key::search, false}) : Action{};  // `/` opens search (§4.3)
  }
  if (edit_.field.type(code_point)) {
    edited();
  }
  return {};
}

Action PageView::pasted(std::string_view utf8) {
  if (editing() && !sheet_open_ && edit_.field.paste(utf8)) {
    edited();
  }
  return {};
}

bool PageView::take_clipboard(std::string& out) {
  if (!has_clipboard_) {
    return false;
  }
  out = std::move(clipboard_);
  clipboard_.clear();
  has_clipboard_ = false;
  return true;
}

void PageView::accepted(std::string_view asked, std::string_view words) {
  const auto [where, page] = page_of(asked);
  if (const auto busy = share_busy_.find(where); busy != share_busy_.end()) {
    share_busy_.erase(busy);
    share_said_[std::string(where)] = std::string(words.size() <= kShareWordsMax ? words : std::string_view());
  }
  const std::string prefix = of_page(page, where) + "/";
  for (auto at = form_values_.lower_bound(prefix); at != form_values_.end() && at->first.rfind(prefix, 0) == 0;) {
    at = form_values_.erase(at);  // the form the space took: its fields empty again (D195)
  }
  change_answered(where, true);
  if (page == current().id) {
    refusals_.erase(std::string(where));
  }
  if (where.rfind("flow:", 0) == 0) {
    // A flow's button (D278): it takes presses again; Done, answered, leaves the flow for its next page if the player is
    // still on the flow that sent it, whatever step its space published meanwhile.
    const std::optional<FlowPress> press = flow_answered(where);
    if (press && press->go == "done" && where == "flow:done" && current().flow && current().id == press->page) {
      flow_done();
    }
  }
  if (const auto opening = opens_.find(of_page(where, page)); opening != opens_.end()) {
    const Opening o = opening->second;
    opens_.erase(opening);
    if (o.from == current().id && present(o.to)) {
      open(o.to);  // the page an action opens (D278), if the player is where it was pressed
    }
  }
}

std::string PageView::form_value(std::string_view field) const {
  const auto found = form_values_.find(of_page(current().id, field));
  return found != form_values_.end() ? found->second : std::string();
}

void PageView::show_sheet(Sheet sheet) {
  if (editing()) {
    end_edit();  // nothing types under a sheet
  }
  end_placing(true);  // and nothing moves (D506)
  if (!sheet_open_) {
    opened("sheet");
  }
  sheet_ = std::move(sheet);
  sheet_open_ = true;
}

void PageView::close_sheet() noexcept {
  sheet_open_ = false;
  sheet_close_ = Rect{};
}

void PageView::cancel_confirmation() noexcept {
  confirming_.clear();
  moving_map_.clear();  // and a map's moving ends, its place kept (D303)
  dragging_map_.clear();
  moving_graph_.clear();  // a graph's exploring too, its view and focus kept (D362)
  dragging_graph_.clear();
  scope_choice_.clear();  // the scope's current one again at the next open (D254)
  paged_.clear();         // and pages asked for afresh
  drawer_open_.clear();
  close_capture();  // and an open capture: nothing changes (D209)
  place_ = Place{};  // the host ended it as the menu closed (D506)
  if (editing()) {
    // As Escape, whatever closed the menu (§5.1, G38 (2)): a form's fields keep their text for the next open (kept at
    // each change), a setting's and a secret's edit is dropped, and search empties.
    if (edit_.kind == EditKind::search) {
      search_query_.clear();
      search_hits_.clear();
    }
    end_edit();
  }
}

// ---- The top bar's Live updates and Quick switches (G45, D252).

void PageView::set_live_mode(LiveMode mode) {
  live_mode_ = mode;
  applied_ms_ = now_ms_;
  if (mode != LiveMode::paused) {
    release_held();  // Live, or Every 5 s from Paused: what came meanwhile is drawn now
  }
}

std::int64_t PageView::next_due() const noexcept {
  std::int64_t due = !confirming_.empty() && confirm_waiting_ ? confirm_armed_at_ : 0;
  for (const auto& [name, until] : copied_until_) {
    due = due == 0 ? until : std::min(due, until);
  }
  for (const std::int64_t end : {tint_due(), answer_due(), tabs_due_, sections_due_, scope_due_, list_due_}) {
    const std::int64_t at = end == kFromNextTick ? now_ms_ + kWithinMs : end;
    due = at == 0 ? due : due == 0 ? at : std::min(due, at);
  }
  if (address_until_ != 0) {
    const std::int64_t at = address_until_ == kFromNextTick ? now_ms_ + kAddressMs : address_until_;
    due = due == 0 ? at : std::min(due, at);
  }
  if (place_.open && ((place_.held >= 0 && place_.by_mouse) ||
                      std::any_of(place_.axis.begin(), place_.axis.end(), [](const PlaceAxis& a) { return a.at != a.sent; }))) {
    due = due == 0 ? now_ms_ + kPlaceSendMs : std::min(due, now_ms_ + kPlaceSendMs);  // the next step, or change to send
  }
  for (const auto& [key, chosen] : changes_) {
    due = chosen.waiting > 0 ? due : due == 0 ? chosen.until : std::min(due, chosen.until);
  }
  for (const auto& [topic, until] : unsaid_) {
    due = until == 0 || topics_.find(topic) != topics_.end() ? due : due == 0 ? until : std::min(due, until);
  }
  return due;
}

bool PageView::edit_number() const noexcept {
  if (edit_.kind != EditKind::setting) {
    return false;
  }
  const Setting* s = setting(edit_.id);
  return s != nullptr && numeric(s->type);
}

std::int64_t PageView::tint_due() const noexcept {
  std::int64_t due = 0;
  for (const auto& [topic, seen] : feeds_) {
    for (const auto& [first, born] : seen.born) {
      if (const std::int64_t end = born + kTintMs; end > now_ms_) {
        due = due == 0 ? end : std::min(due, end);
      }
    }
  }
  return due;
}

namespace {

// A stream row's seq, as GraceUI numbers it (a whole number from 0), or none.
std::optional<std::uint64_t> seq_of(const protocol::Json& row) {
  if (!row.is_object() || !row.contains("seq")) {
    return std::nullopt;
  }
  const protocol::Json& seq = row["seq"];
  if (seq.is_number_unsigned()) {
    return seq.get<std::uint64_t>();
  }
  if (seq.is_number_integer() && seq.get<std::int64_t>() >= 0) {
    return static_cast<std::uint64_t>(seq.get<std::int64_t>());
  }
  return std::nullopt;
}

}  // namespace

PageView::FeedSeen& PageView::see_feed(std::string_view page, const std::string& topic, const protocol::Json& rows) {
  if (feeds_page_ != page) {
    feeds_.clear();  // another page: what its feeds hold is not new (D325)
    feeds_page_ = std::string(page);
  }
  FeedSeen& seen = feeds_[topic];
  seen.drawn = true;
  bool any = false;
  std::uint64_t low = 0;
  std::uint64_t high = 0;
  for (const protocol::Json& row : rows) {
    if (const std::optional<std::uint64_t> at = seq_of(row)) {
      const std::uint64_t seq = *at;
      low = any ? std::min(low, seq) : seq;
      high = any ? std::max(high, seq) : seq;
      any = true;
    }
  }
  if (!seen.known || (any && seen.any && high < seen.top)) {
    // First drawn, or begun again by its mod: what it holds now is where its new rows count from.
    seen.known = true;
    seen.any = any;
    seen.top = high;
    seen.born.clear();
    return seen;
  }
  if (any && (!seen.any || high > seen.top)) {
    const std::uint64_t first = seen.any ? std::max(seen.top + 1, low) : low;
    seen.born.emplace_back(first, now_ms_);
    if (seen.born.size() > DisplayList::kTints) {
      seen.born.erase(seen.born.begin());
    }
    seen.any = true;
    seen.top = high;
  }
  return seen;
}

void PageView::mark_reveal(DisplayList& out, std::string_view what, std::size_t from) const noexcept {
  if (reveal_.empty() || what != reveal_ || from >= out.items.size()) {
    return;
  }
  out.reveal_first = static_cast<std::uint32_t>(from);
  out.reveal_end = static_cast<std::uint32_t>(out.items.size());
}

void PageView::ask(std::string name, std::optional<std::uint32_t> after_ms) {
  confirming_ = std::move(name);
  confirm_gone_ = false;
  const std::int64_t wait =
      after_ms ? std::min<std::int64_t>(*after_ms, static_cast<std::int64_t>(protocol::kConfirmAfterMaxMs)) : 0;
  confirm_armed_at_ = wait > 0 ? now_ms_ + wait : 0;
  confirm_waiting_ = wait > 0;
}

bool PageView::tick(std::int64_t now_ms) {
  now_ms_ = now_ms;
  bool ended = answer_tick();
  if (place_.by_mouse && place_held()) {
    ended = true;  // an arrow the mouse holds goes on by the clock (D506)
  }
  if (confirm_waiting_ && now_ms_ >= confirm_armed_at_) {
    confirm_waiting_ = false;  // a confirmation that waited counts its second press now: drawn live (D274)
    ended = !confirming_.empty();
  }
  for (auto at = copied_until_.begin(); at != copied_until_.end();) {
    if (now_ms_ >= at->second) {
      at = copied_until_.erase(at);  // "Copied" back to "Copy" (D263)
      ended = true;
    } else {
      ++at;
    }
  }
  for (auto& [topic, seen] : feeds_) {
    const auto over = std::find_if(seen.born.begin(), seen.born.end(),
                                   [&](const auto& b) { return now_ms_ >= b.second + kTintMs; });
    if (over != seen.born.end()) {
      // A new row's tint has ended (D325): drawn without it from now. The batches are oldest first, so every one
      // before the first still tinted has ended too.
      const auto alive = std::find_if(seen.born.begin(), seen.born.end(),
                                      [&](const auto& b) { return now_ms_ < b.second + kTintMs; });
      seen.born.erase(seen.born.begin(), alive);
      ended = true;
    }
  }
  if (address_until_ == kFromNextTick) {
    address_until_ = now_ms_ + kAddressMs;
  } else if (address_until_ != 0 && now_ms_ >= address_until_) {
    address_until_ = 0;  // the browser view's address blurs again (D492)
    ended = true;
  }
  // What a page waited for a moment has not come (D431, D432, D443): it is drawn without it.
  for (std::int64_t* wait : {&tabs_due_, &sections_due_, &scope_due_, &list_due_}) {
    if (*wait == kFromNextTick) {
      *wait = now_ms_ + kWithinMs;
    } else if (*wait != 0 && now_ms_ >= *wait) {
      *wait = 0;
      settle_waited();
      ended = true;
    }
  }
  bool settled = false;
  for (auto at = changes_.begin(); at != changes_.end();) {
    if (at->second.waiting == 0 && now_ms_ >= at->second.until) {
      if (at->second.stored) {
        values_[at->first] = std::move(*at->second.stored);  // no newer state came: what the space made of it (D440)
        settled = true;
      }
      at = changes_.erase(at);
    } else {
      ++at;
    }
  }
  if (settled) {
    follow_values();
    ended = true;
  }
  for (auto& [topic, until] : unsaid_) {
    if (until != 0 && now_ms_ >= until) {
      until = 0;
      ended = ended || topics_.find(topic) == topics_.end();  // still nothing of it: said from now (D437)
    }
  }
  // Every 5 s releases its held bodies on time even in a wake that also ended something above.
  if (live_mode_ == LiveMode::every_5s && !pending_.empty() && now_ms_ - applied_ms_ >= 5000) {
    release_held();
    return true;
  }
  return ended;
}

bool PageView::hold(std::string_view topic) {
  if (releasing_ || live_mode_ == LiveMode::live || !current().live.value_or(false) || now_ms_ < release_until_ ||
      topics_.find(topic) == topics_.end()) {
    return false;  // not live, or Live; the player's own command answered; a topic's first body is always drawn
  }
  // (A quick switch's state may be held with its page: the Quick switches menu reads the newest body, held or not.)
  const std::vector<std::string> mine = component_topics();
  if (topic == "space.state" || std::find(mine.begin(), mine.end(), topic) == mine.end()) {
    return false;
  }
  for (const protocol::Page& p : pages_->pages) {
    if (p.flow && p.flow->topic == topic) {
      return false;  // a flow's state: never the live page's to hold, nor counted as new (D278)
    }
  }
  if (live_mode_ == LiveMode::every_5s && pending_.empty() && now_ms_ - applied_ms_ >= 5000) {
    applied_ms_ = now_ms_;  // five seconds since the last: this one is drawn now, the next ones wait
    return false;
  }
  return true;
}

void PageView::release_held() {
  auto pending = std::move(pending_);
  pending_.clear();
  held_new_ = 0;
  releasing_ = true;
  for (const auto& [topic, body] : pending) {
    set_topic(topic, body);
  }
  releasing_ = false;
  applied_ms_ = now_ms_;
}

void PageView::note_sent(const Action& action) {
  if (action.kind == Action::Kind::command) {
    release_until_ = now_ms_ + 3000;  // its answer is never held, nor what else comes while it is answered
    release_held();
  }
}

const protocol::Json* PageView::latest(std::string_view topic) const {
  if (const auto held = pending_.find(topic); held != pending_.end()) {
    return &held->second;
  }
  const auto found = topics_.find(topic);
  return found != topics_.end() ? &found->second : nullptr;
}

std::vector<std::size_t> PageView::top_stops() const {
  std::vector<std::size_t> stops{kTopSearch};
  if (!browser_address_.empty() && browser_room_ >= 1) {
    stops.push_back(kTopBrowser);  // D492
    if (browser_room_ >= 2) {
      stops.push_back(kTopAddress);
    }
  }
  if (current().live.value_or(false)) {
    stops.push_back(kTopLive);
  }
  if (current().scoped.value_or(false) && !scope_choices().empty()) {
    stops.push_back(kTopScope);  // the scope's chooser (D254)
  }
  if (has_quick()) {
    stops.push_back(kTopQuick);
  }
  return stops;
}

bool PageView::is_stream(const protocol::PageBlock& block) {
  return block.kind == protocol::BlockKind::component &&
         (block.component == protocol::Component::live_feed || block.component == protocol::Component::log_tail);
}

std::vector<std::string> PageView::drawer_columns_of(const protocol::PageBlock& block, const Json& table) const {
  std::vector<std::string> ids;
  if (const auto moved = narrow_moved_.find(cell_base(block)); moved != narrow_moved_.end()) {
    ids = moved->second;  // a narrow table's last columns (D327), first
  }
  if (table.is_object() && table.contains("columns") && table["columns"].is_array()) {
    for (const Json& c : table["columns"]) {
      if (c.is_object() && c.contains("drawer") && c["drawer"] == true && c.contains("id") && c["id"].is_string()) {
        ids.push_back(c["id"].get<std::string>());
      }
    }
  }
  return ids;
}

namespace {
// The colour a row gives a cell (1.33, D400): its column names in `part` (tone, dot or tag_tone) the row's member that
// holds a tone's name; none for a row without it, or with a name that is no tone. web/src/model/tones.ts reads it alike.
std::optional<Colour> cell_tone(const Json& row, const Json& column, const char* part) {
  if (!row.is_object() || !column.is_object() || !column.contains(part) || !column[part].is_string()) {
    return std::nullopt;
  }
  const auto held = row.find(column[part].get_ref<const std::string&>());
  if (held == row.end() || !held->is_string()) {
    return std::nullopt;
  }
  static constexpr std::array<std::pair<std::string_view, Colour>, 11> kTones = {{
      {"moss", Colour::moss}, {"ember", Colour::ember}, {"rot", Colour::rot}, {"glint", Colour::glint},
      {"gold", Colour::gold}, {"kind1", Colour::graph_tone_1}, {"kind2", Colour::graph_tone_2},
      {"kind3", Colour::graph_tone_3}, {"kind4", Colour::graph_tone_4}, {"kind5", Colour::graph_tone_5},
      {"kind6", Colour::graph_tone_6}}};
  const std::string& name = held->get_ref<const std::string&>();
  const auto at = std::find_if(kTones.begin(), kTones.end(), [&](const auto& tone) { return tone.first == name; });
  return at != kTones.end() ? std::optional(at->second) : std::nullopt;
}
}  // namespace

bool PageView::has_drawer(const Json& table) {
  if (!table.is_object() || !table.contains("columns") || !table["columns"].is_array()) {
    return false;
  }
  return std::any_of(table["columns"].begin(), table["columns"].end(), [](const Json& c) {
    return c.is_object() && c.contains("drawer") && c["drawer"] == true;
  });
}

bool PageView::row_has_drawer(const Json& table, const Json& row) {
  // A row whose drawer columns are all empty has no drawer: no mark, no focus stop (D262).
  if (!row.is_object() || !has_drawer(table)) {
    return false;
  }
  return std::any_of(table["columns"].begin(), table["columns"].end(), [&](const Json& c) {
    return c.is_object() && c.contains("drawer") && c["drawer"] == true && c.contains("id") && c["id"].is_string() &&
           !cell_words(row, c["id"].get<std::string>()).empty();
  });
}

std::string PageView::row_member(const protocol::PageBlock& block, const Json& row) {
  if (!block.row_detail || !row.is_object()) {
    return {};
  }
  const std::string key = cell_words(row, block.row_detail->key);
  return member_key(block.row_detail->family, key) ? block.row_detail->family + "/" + key : std::string();
}

std::string PageView::open_member(const protocol::PageBlock& block) const {
  const auto open = block.row_detail ? drawer_open_.find(cell_base(block)) : drawer_open_.end();
  const Json* table = open != drawer_open_.end() ? table_of(block) : nullptr;
  if (table == nullptr) {
    return {};
  }
  const Json& rows = (*table)["rows"];
  for (std::size_t r = 0; r < rows.size(); ++r) {
    if (row_key(block, rows[r], r) == open->second) {
      return row_member(block, rows[r]);
    }
  }
  return {};
}

std::string PageView::row_key(const protocol::PageBlock& block, const Json& row, std::size_t index) {
  const std::string member = row_member(block, row);
  return !member.empty() ? member.substr(member.find('/') + 1) : drawer_key(row, index);
}

std::string PageView::drawer_key(const Json& row, std::size_t index) {
  // The row's id where it has one (a member's characters, no slash), else its place: the drawer follows its row.
  const std::string id = row.is_object() && row.contains("id") && row["id"].is_string() ? row["id"].get<std::string>()
                                                                                         : std::string();
  return !id.empty() && id.size() <= 64 && id.find('/') == std::string::npos ? id : "#" + std::to_string(index);
}

std::optional<bool> PageView::header_state(const protocol::PageAction& a) const {
  const Json* body = a.state ? latest(a.state->topic) : nullptr;
  if (body == nullptr || !body->is_object() || !body->contains(a.state->field) || !(*body)[a.state->field].is_boolean()) {
    return std::nullopt;  // not come, or not a boolean: "Not known yet", and nothing sent
  }
  return (*body)[a.state->field].get<bool>();
}

Action PageView::flip_quick(std::size_t index, int step) {
  const auto& quick = pages_->quick.value_or(std::vector<protocol::QuickSwitch>{});
  if (index >= quick.size()) {
    return {};
  }
  const protocol::QuickSwitch& q = quick[index];
  if (q.key) {
    const Setting* st = setting(*q.key);
    return st != nullptr ? change(*st, step, false) : Action{};  // as its row does: a switch turns, a choice steps
  }
  const protocol::Json* body = q.state ? latest(q.state->topic) : nullptr;
  if (body == nullptr || !body->is_object() || !body->contains(q.state->field) || !(*body)[q.state->field].is_boolean()) {
    return {};  // its state has not come: nothing is sent, nothing is claimed
  }
  Action action;
  action.kind = Action::Kind::command;
  action.command.space = pages_->space;
  action.command.name = *q.command;
  action.command.args = Json::object({{"on", !(*body)[q.state->field].get<bool>()}});
  return action;  // the space's next state shows it (invariant 1)
}

Action PageView::quick_input(const Input& in) {
  const std::size_t n = pages_->quick ? pages_->quick->size() : 0;
  switch (in.key) {
    case Key::up:
    case Key::previous:
      quick_focus_ = quick_focus_ > 0 ? quick_focus_ - 1 : 0;
      return {};
    case Key::down:
    case Key::next:
      quick_focus_ = n > 0 ? std::min(quick_focus_ + 1, n - 1) : 0;
      return {};
    case Key::activate:
    case Key::right:
      return flip_quick(quick_focus_, 1);
    case Key::left:
      return flip_quick(quick_focus_, -1);
    case Key::back:
    case Key::quick:
      quick_open_ = false;
      return {};
    default:
      return {};
  }
}

bool PageView::of_master_list(const protocol::PageMaster& m, const Focus& one) const {
  return one.kind == FocusKind::master_row ||
         (one.kind == FocusKind::paging && one.block == nullptr && one.id.rfind(master_name(m) + "/", 0) == 0);
}

PageView::Region PageView::region() const {
  const protocol::PageMaster* m = scope_ == Scope::page && page_focus_ < focus_.size() ? master() : nullptr;
  return Region{scope_, page_, tab_, m != nullptr && of_master_list(*m, focus_[page_focus_]), editing(), quick_open_,
                sheet_open_ || capture_open()};
}

bool PageView::repeat_acts(const Input& in) {
  const bool vertical = in.key == Key::up || in.key == Key::down;
  const bool sideways = in.key == Key::left || in.key == Key::right;
  if (!vertical && !sideways) {
    return false;  // Enter, Esc, a tab, a page, reset, search: once a press
  }
  if (sheet_open_ || capture_open()) {
    return false;  // a modal's keys: once a press
  }
  if (editing()) {
    return true;  // a field's caret, or search's pick
  }
  if (quick_open_) {
    return vertical;  // along the switches; ← → turn one
  }
  if (!confirming_.empty()) {
    return false;  // a destructive action's second press waits: only a fresh press lets it go
  }
  if (scope_ == Scope::rail) {
    return vertical;  // ← → follow the space switcher's links, → goes into the page
  }
  if (scope_ == Scope::top) {
    return sideways;  // along the top bar's stops; ↓ goes into the page
  }
  if (focus_.empty() || page_focus_ >= focus_.size()) {
    return false;  // ← goes back to the rail
  }
  const Focus& f = focus_[page_focus_];
  if (const protocol::PageMaster* m = master(); m != nullptr) {
    // Master and detail (D215): ↑ ↓ along the list, but not up from its first row to the stop above, nor down into it
    // from there, nor from the detail's first stop back to the chosen row; → from a row goes into the detail.
    const auto of_list = [&](const Focus& one) { return of_master_list(*m, one); };
    std::size_t first = focus_.size();
    std::size_t last = 0;
    for (std::size_t i = 0; i < focus_.size(); ++i) {
      if (of_list(focus_[i])) {
        first = std::min(first, i);
        last = i;
      }
    }
    if (first < focus_.size()) {
      if (of_list(f)) {
        return vertical && !(in.key == Key::up && page_focus_ == first);
      }
      if ((in.key == Key::down && page_focus_ + 1 == first) || (in.key == Key::up && page_focus_ == last + 1)) {
        return false;
      }
    }
  }
  if (vertical) {
    return true;  // along the page's stops (Shift+↑ ↓ moves an editor's list item, as far as it goes)
  }
  // ← →: a number's next step, and nothing else (a switch would turn back and forth, a choice go round, ← leave).
  if (f.kind == FocusKind::setting || f.kind == FocusKind::shortcut) {
    const SettingType type = settings_[f.index].type;
    return type == SettingType::integer || type == SettingType::number || type == SettingType::duration_s;
  }
  if (f.kind == FocusKind::editor && static_cast<EditorPart>(f.part) == EditorPart::field) {
    // A number field that takes its step: not one that is locked, nor on a greyed page, where ← goes to the rail.
    EditorAt at;
    return editor_of(f, at) && f.index < at.doc.fields.size() && at.doc.fields[f.index].kind == FieldKind::number &&
           at.doc.fields[f.index].locked.empty() && !block_greyed(at.block);
  }
  return false;
}

// ---- Rows read a page at a time (G45, D254).

const PageView::Paged* PageView::paged_of(std::string_view key) const {
  const auto found = paged_.find(key);
  return found != paged_.end() ? &found->second : nullptr;
}

std::vector<PageView::Source> PageView::page_sources() const {
  std::vector<Source> out;
  if (const protocol::PageMaster* m = master(); m != nullptr && m->page) {
    Source src;
    src.key = master_name(*m);
    src.source = &*m->page;
    src.bar = m->filter_bar ? &*m->filter_bar : nullptr;
    src.bar_key = "master:" + src.key;
    out.push_back(src);
  }
  for (const protocol::PageSection& section : sections()) {
    for (const auto* blocks : {&section.blocks, section.advanced ? &*section.advanced : nullptr}) {
      if (blocks == nullptr) {
        continue;
      }
      for (const protocol::PageBlock& block : *blocks) {
        if (block.page && block.kind == protocol::BlockKind::component && block.component == protocol::Component::table) {
          Source src;
          src.key = cell_base(block);
          src.source = &*block.page;
          src.bar = block.filter_bar ? &*block.filter_bar : nullptr;
          src.bar_key = src.key;
          out.push_back(src);
        }
      }
    }
  }
  return out;
}

Json PageView::page_args(const Source& src) const {
  // Its own args, then what the view chose: each filter's value by its column, the sort and its direction, the search
  // and the scope in view. The cursor is added for Show more.
  Json args = src.source->args && src.source->args->is_object() ? *src.source->args : Json::object();
  if (src.bar != nullptr) {
    const auto state = filters_.find(src.bar_key);
    const FilterState st = state != filters_.end() ? state->second : FilterState{};
    Json filters = Json::object();
    const auto& options = src.bar->filters.value_or(std::vector<protocol::FilterOption>{});
    for (std::size_t i = 0; i < options.size() && i < st.chosen.size(); ++i) {
      if (st.chosen[i]) {
        filters[options[i].column] = *st.chosen[i];
      }
    }
    if (!filters.empty()) {
      args["filters"] = std::move(filters);
    }
    if (src.bar->sort && !src.bar->sort->empty()) {
      const protocol::SortOption& by = (*src.bar->sort)[std::min(st.sort, src.bar->sort->size() - 1)];
      args["sort"] = Json::object({{"key", by.key}, {"direction", descending(*src.bar, st) ? "descending" : "ascending"}});
    }
    const std::size_t from = st.search.find_first_not_of(' ');
    if (from != std::string::npos) {
      args["search"] = st.search.substr(from, st.search.find_last_not_of(' ') - from + 1);  // as the browser sends it
    }
  }
  if (current().scoped.value_or(false)) {
    if (const std::string id = scope_id(); !id.empty()) {
      args["scope"] = id;
    }
  }
  return args;
}

std::vector<PageView::PageRequest> PageView::take_page_requests() {
  std::vector<PageRequest> out;
  for (const Source& src : page_sources()) {
    if (current().scoped.value_or(false) && pages_->scope && latest(pages_->scope->topic) == nullptr) {
      continue;  // its scope's topic has not come: nothing is asked until it has; with no choices, none is sent
    }
    if (src.bar != nullptr && edit_.kind == EditKind::filter_search && edit_.id == src.bar_key + "/search") {
      continue;  // its search goes when its field closes (proposal 0014 §4), not at each key
    }
    Paged& p = paged_[src.key];
    Json args = page_args(src);
    const std::string signature = args.dump();
    const bool first = signature != p.signature;
    if (!first && !(p.more && !p.next.empty() && !p.loading)) {
      p.more = p.more && p.loading;
      continue;
    }
    p.serial = ++page_serial_;  // never reused, so an answer from before a clear never matches (D254)
    p.loading = true;
    if (first) {
      if (!p.signature.empty()) {
        // Another query (a filter, the sort, the search or the scope): its rows are not these, so none are kept.
        p.body["rows"] = Json::array();
        p.answered = false;
        p.next.clear();
        p.total.reset();
        p.refused.clear();
        p.pages = 0;
      }
      p.signature = signature;
      p.appending = false;
      p.more = false;
      p.fresh = false;
    } else {
      p.appending = true;
      p.more = false;
      args["cursor"] = p.next;
    }
    PageRequest request;
    request.where = "page:" + src.key + "#" + std::to_string(p.serial);
    request.command.space = pages_->space;
    request.command.name = src.source->command;
    request.command.args = std::move(args);
    out.push_back(std::move(request));
  }
  return out;
}

void PageView::page_answer(std::string_view where, const protocol::Result& result) {
  if (where.rfind("page:", 0) != 0) {
    return;
  }
  const std::size_t hash = where.rfind('#');
  if (hash == std::string_view::npos || hash <= 5) {
    return;
  }
  const std::string key(where.substr(5, hash - 5));
  std::uint64_t serial = 0;
  for (const char ch : where.substr(hash + 1)) {
    if (ch < '0' || ch > '9') {
      return;
    }
    serial = serial * 10 + static_cast<std::uint64_t>(ch - '0');
  }
  const auto found = paged_.find(key);
  if (found == paged_.end() || found->second.serial != serial) {
    return;  // an answer to a page asked for before the last change: not drawn
  }
  Paged& p = found->second;
  const std::string was = focused();
  p.loading = false;
  if (result.error.has_value()) {
    p.refused = result.detail && !result.detail->empty() ? *result.detail : std::string("Not now.");
    if (!p.appending) {
      p.body["rows"] = Json::array();
      p.next.clear();
      p.total.reset();
      p.pages = 0;
    }
    p.answered = true;
  } else {
    const Json body = result.body && result.body->is_object() ? *result.body : Json::object();
    Json rows = Json::array();
    if (body.contains("rows") && body["rows"].is_array()) {
      for (const Json& row : body["rows"]) {
        if (row.is_object() && rows.size() < 200) {
          rows.push_back(row);
        }
      }
    }
    if (body.contains("columns") && body["columns"].is_array()) {
      p.body["columns"] = body["columns"];
    }
    if (p.appending) {
      for (Json& row : rows) {
        p.body["rows"].push_back(std::move(row));
      }
      p.pages += 1;
    } else {
      p.body["rows"] = std::move(rows);
      p.pages = 1;
    }
    p.next = body.contains("next") && body["next"].is_string() ? body["next"].get<std::string>() : std::string();
    // A count, whole and below 2^53 (as JSON's numbers keep exactly, and the browser takes it): else no count.
    const double total = body.contains("total") && body["total"].is_number() ? body["total"].get<double>() : -1.0;
    p.total = total >= 0 && total <= 9007199254740991.0 && std::floor(total) == total ? std::optional<double>(total)
                                                                                      : std::nullopt;
    p.refused.clear();
    p.answered = true;
  }
  rebuild();
  for (std::size_t i = 0; scope_ == Scope::page && i < focus_.size(); ++i) {
    if (name_of(Scope::page, i) == was) {
      page_focus_ = i;  // the same element, wherever it now is
      break;
    }
  }
  if (const protocol::PageMaster* m = master(); m != nullptr && m->page && master_name(*m) == key) {
    master_changed();
  }
}

// ---- Input (§5.3, §5.4, §5.7).

// ↑ ↓ read past what has no stops (D383): a long table's rows, a document, a transcript. A move whose stop lies more than
// the page's room away would pass over words never shown, so the page goes on by half its room instead, focus where it
// was; and past the page's last stop, or before its first, to the page's end. Where the stops are is the last layout's
// word; with none since the page changed, focus moves as ever.
bool PageView::read_on(int way, bool followed) {
  if (stops_.size() != focus_.size() || page_focus_ >= stops_.size() || room_.h <= 0 || !stops_[page_focus_].laid) {
    return false;
  }
  const float margin = std::round(24.0f * scale_);
  const float far = room_.h - std::round(80.0f * scale_);  // two rows of what was read stay in sight
  const float step = std::round(room_.h / 2);
  const Stop& here = stops_[page_focus_];
  const bool down = way > 0;
  const auto bring = [&] {  // the page as its next layout has it, this stop in sight: presses may come before one does
    if (here.pinned) {
      return;  // held at the page's foot, so in sight as it is (D417)
    }
    if (here.bottom + here.foot + margin > scroll_ + room_.h) {
      scroll_ = here.bottom + here.foot + margin - room_.h;
    } else if (here.top - margin < scroll_) {
      scroll_ = here.top - margin;
    }
    scroll_ = std::round(std::clamp(scroll_, 0.0f, scroll_most_));
  };
  if (followed) {
    bring();
  }
  float reach = 0;  // how far the page must go for the next thing to be in sight
  if (down) {
    const std::size_t next = page_focus_ + 1;
    if (next < stops_.size() && !stops_[next].laid) {
      return false;
    }
    reach = next < stops_.size() ? stops_[next].bottom + stops_[next].foot + margin - (scroll_ + room_.h)
                                 : scroll_most_ - scroll_;
    if (next == stops_.size() && reach <= std::round(40.0f * scale_)) {
      // The page's end: it stays, whether or not its last stop is in sight. What is left below may be a card's foot and
      // the page's margin, with nothing in them to read.
      follow_ = followed;
      return true;
    }
    if (next < stops_.size() && reach <= far) {
      return false;
    }
  } else if (here.bottom <= scroll_ && !here.pinned) {
    // Read down from here: back up to it, before any move.
    reach = scroll_ - (here.top - margin);
    if (reach <= far) {
      bring();
      return true;  // in sight again
    }
  } else {
    if (page_focus_ > 0 && !stops_[page_focus_ - 1].laid) {
      return false;
    }
    reach = page_focus_ > 0 ? scroll_ - (stops_[page_focus_ - 1].top - margin) : scroll_;
    if (page_focus_ == 0 && reach <= 0) {
      follow_ = followed;  // its top, likewise
      return true;
    }
    if (page_focus_ > 0 && reach <= far) {
      return false;
    }
  }
  const float by = std::min(step, reach);
  scroll_ = std::round(std::clamp(scroll_ + (down ? by : -by), 0.0f, scroll_most_));
  follow_ = false;
  return true;
}

// Whether the focused stop is out of the page's sight, above or below, as the last layout had it.
bool PageView::focus_unseen() const {
  if (stops_.empty() && !unseen_.empty()) {
    return name_of(Scope::page, page_focus_) == unseen_;  // the page changed since: as it was seen last (D405)
  }
  if (stops_.size() != focus_.size() || page_focus_ >= stops_.size() || !stops_[page_focus_].laid || room_.h <= 0 ||
      page_focus_ == pinned_stop_) {
    return false;
  }
  const Stop& stop = stops_[page_focus_];
  return !stop.pinned && (stop.bottom <= scroll_ || stop.top >= scroll_ + room_.h - stop.foot);
}

// The first control of the page's focus order: past the section labels where there is one (§5.7).
Action PageView::open_index(std::size_t index, Scope scope) {
  release_held();  // what the last page held is applied: the next page draws it as it is (D252)
  quick_open_ = false;
  paged_.clear();  // nothing a page answered is kept past leaving it (D254)
  drawer_open_.clear();  // nor an open row drawer (D256)
  page_ = index;
  arrive();
  page_focus_ = 0;
  scroll_ = 0;
  confirming_.clear();
  for (auto& [topic, st] : editors_) {
    st.draft.clear();  // a draft lives in the view that asked, while its page is open (proposal 0010 §3.3)
    st.notice.clear();
  }
  map_focus_pending_ = false;
  rebuild();
  focus_first_control();
  await_picture();
  focus_master_on_open();
  settle_expected();  // a save's choice, if its row is listed now (D218)
  await_tab();
  rail_focus_ = rail_index_of_page();
  scope_ = scope;
  Action action;
  action.kind = Action::Kind::opened_page;
  action.page = current().id;
  return action;
}

Action PageView::input_body(const Input& in) {
  if (sheet_open_) {
    // The sheet has every key until it closes (G9): Enter, Escape, A or B close it; nothing else does anything.
    if (in.key == Key::activate || in.key == Key::back) {
      close_sheet();
      Action closed;
      closed.kind = Action::Kind::sheet_closed;
      return closed;
    }
    return {};
  }
  if (capture_open()) {
    return capture_input(in);  // the modal has every key until it closes (D209)
  }
  if (editing()) {
    // A pad's buttons while a field edits (§5.4): A keeps, B leaves, the d-pad moves its caret or search's pick.
    switch (in.key) {
      case Key::activate: return edit(EditInput{EditKey::enter});
      case Key::back: return edit(EditInput{EditKey::escape});
      case Key::up: return edit(EditInput{EditKey::up});
      case Key::down: return edit(EditInput{EditKey::down});
      case Key::left: return edit(EditInput{EditKey::left});
      case Key::right: return edit(EditInput{EditKey::right});
      case Key::next: return edit(EditInput{EditKey::tab});
      case Key::previous: return edit(EditInput{EditKey::tab, true});
      default: return {};
    }
  }
  if (quick_open_) {
    return quick_input(in);  // the Quick switches menu has every key until it closes (D252)
  }
  if (in.key == Key::quick) {
    if (has_quick()) {
      confirming_.clear();
      quick_open_ = true;
      quick_focus_ = 0;
      opened("quick");
    }
    return {};
  }
  if (in.key == Key::search) {
    // `/` or Ctrl+F (§4.3): search's field, from anywhere in the menu.
    confirming_.clear();
    top_focus_ = kTopSearch;
    scope_ = Scope::top;
    start_edit(EditKind::search, "search", search_query_, kSearchMax, false);
    edited();
    return {};
  }
  if (rail_.empty() && focus_.empty()) {
    return {};
  }
  const bool followed = follow_;
  follow_ = true;  // a key moves focus, and the page follows it again
  master_follow_ = true;  // and a list its chosen row (D382)
  // A destructive action waits for its second press; any other key lets it go.
  const bool confirming = !confirming_.empty();
  if (confirming && !(in.key == Key::activate && scope_ == Scope::page)) {
    confirming_.clear();
    if (in.key == Key::back) {
      return {};
    }
  }
  // Rail order across categories, for Page Up and Page Down.
  std::vector<std::size_t> order;
  for (const protocol::Category& c : pages_->categories) {
    for (const std::string& id : c.pages) {
      for (std::size_t p = 0; p < pages_->pages.size(); ++p) {
        if (pages_->pages[p].id == id && present(id)) {
          order.push_back(p);
        }
      }
    }
  }
  const auto at_in_order = std::find(order.begin(), order.end(), page_) - order.begin();
  if (current().flow && (in.key == Key::previous_page || in.key == Key::next_page || in.key == Key::previous_tab ||
                         in.key == Key::next_tab)) {
    return {};  // a flow is outside the rail's order, and its step is its space's: its own buttons move it (D278)
  }
  switch (in.key) {
    case Key::previous_page:
      if (at_in_order > 0) {
        return open_index(order[static_cast<std::size_t>(at_in_order - 1)], scope_);
      }
      return {};
    case Key::next_page:
      if (static_cast<std::size_t>(at_in_order + 1) < order.size()) {
        return open_index(order[static_cast<std::size_t>(at_in_order + 1)], scope_);
      }
      return {};
    case Key::previous_tab:
    case Key::next_tab: {
      const auto& tabs = current().tabs;
      if (!tabs || tabs->size() < 2) {
        return {};
      }
      const int step = in.key == Key::next_tab ? 1 : -1;
      int next = static_cast<int>(tab_) + step;
      while (next >= 0 && next < static_cast<int>(tabs->size()) && !tab_shows(static_cast<std::size_t>(next))) {
        next += step;  // past a tab that is not there (D432)
      }
      if (next < 0 || next >= static_cast<int>(tabs->size())) {
        return {};
      }
      show_tab(static_cast<std::size_t>(next));
      rebuild();
      page_focus_ = 0;
      for (std::size_t i = 0; i < focus_.size(); ++i) {
        if (focus_[i].kind == FocusKind::tab && focus_[i].index == tab_) {
          page_focus_ = i;
        }
      }
      return {};
    }
    default:
      break;
  }
  if (scope_ == Scope::rail) {
    switch (in.key) {
      case Key::up:
        rail_focus_ = rail_focus_ > 0 ? rail_focus_ - 1 : 0;
        return {};
      case Key::down:
        rail_focus_ = std::min(rail_focus_ + 1, rail_.size() - 1);
        return {};
      case Key::left:
        if (rail_[rail_focus_].kind == RailEntry::Kind::switcher) {
          return follow(context_.previous);
        }
        return {};
      case Key::right:
      case Key::next:
        if (in.key == Key::right && rail_[rail_focus_].kind == RailEntry::Kind::switcher) {
          return follow(context_.next);
        }
        scope_ = in.key == Key::next ? Scope::top : Scope::page;
        return {};
      case Key::activate: {
        const RailEntry e = rail_[rail_focus_];
        switch (e.kind) {
          case RailEntry::Kind::switcher: return follow(context_.next);
          case RailEntry::Kind::head: return follow(context_.head[e.index]);
          case RailEntry::Kind::foot: return follow(context_.foot[e.index]);
          case RailEntry::Kind::category:
          case RailEntry::Kind::page: break;
        }
        if (e.category()) {
          // The accordion: open the category and go to its first page, focus staying on the rail.
          for (const std::string& id : pages_->categories[e.index].pages) {
            for (std::size_t p = 0; p < pages_->pages.size(); ++p) {
              if (pages_->pages[p].id == id && present(id)) {
                return open_index(p, Scope::rail);
              }
            }
          }
          return {};
        }
        return open_index(e.index, Scope::page);
      }
      case Key::back: {
        Action action;
        action.kind = Action::Kind::close;
        return action;
      }
      default:
        return {};
    }
  }
  if (scope_ == Scope::top) {
    const std::vector<std::size_t> stops = top_stops();
    auto at = std::find(stops.begin(), stops.end(), top_focus_);
    if (at == stops.end()) {
      top_focus_ = kTopSearch;  // a stop the page no longer has (another page, not live)
      at = stops.begin();
    }
    switch (in.key) {
      case Key::next:
      case Key::down:
        scope_ = Scope::page;
        return {};
      case Key::previous:
      case Key::back:
        scope_ = Scope::rail;
        rail_focus_ = rail_index_of_page();
        return {};
      case Key::right:
        if (at + 1 != stops.end()) {
          top_focus_ = *(at + 1);  // the top bar's next stop (D252)
        }
        return {};
      case Key::left:
        if (at != stops.begin()) {
          top_focus_ = *(at - 1);
        }
        return {};
      case Key::activate:
        if (top_focus_ == kTopLive) {
          set_live_mode(live_mode_ == LiveMode::live ? LiveMode::every_5s
                        : live_mode_ == LiveMode::every_5s ? LiveMode::paused : LiveMode::live);
          return {};
        }
        if (top_focus_ == kTopBrowser) {
          Action open;
          open.kind = Action::Kind::open_browser;
          return open;
        }
        if (top_focus_ == kTopAddress) {
          address_until_ = address_until_ != 0 ? 0 : now_ms_ != 0 ? now_ms_ + kAddressMs : kFromNextTick;
          return {};
        }
        if (top_focus_ == kTopQuick) {
          quick_open_ = true;
          quick_focus_ = 0;
          opened("quick");
          return {};
        }
        if (top_focus_ == kTopScope) {
          // The next of the space's choices, round again after the last (D254): the page's members follow it.
          const std::vector<ScopeChoice> choices = scope_choices();
          const std::string id = scope_id();
          std::size_t at = 0;
          for (std::size_t k = 0; k < choices.size(); ++k) {
            at = choices[k].id == id ? (k + 1) % choices.size() : at;
          }
          if (!choices.empty()) {
            const std::string was = refocus_name_.empty() ? name_of(Scope::page, page_focus_) : refocus_name_;
            scope_choice_ = choices[at].id;
            confirming_.clear();
            rebuild();
            refocus_name_ = was;  // the page is gone back to where it was left, as its new members come (D430)
          }
          return {};
        }
        start_edit(EditKind::search, "search", search_query_, kSearchMax, false);
        edited();
        return {};
      default:
        return {};
    }
  }
  // The page.
  if (focus_.empty()) {
    if (in.key == Key::back || in.key == Key::left || in.key == Key::previous) {
      scope_ = Scope::rail;
      rail_focus_ = rail_index_of_page();
    }
    return {};
  }
  const Focus f = focus_[page_focus_];
  const Setting* s = f.kind == FocusKind::setting ? &settings_[f.index] : nullptr;
  if (f.kind == FocusKind::editor) {
    bool handled = false;
    Action action = editor_input(f, in, handled);  // the editor's own keys (D217); the rest move focus as anywhere
    if (handled) {
      return action;
    }
  }
  if (const protocol::PageMaster* m = master(); m == nullptr || !of_master_list(*m, f)) {
    if ((in.key == Key::up || in.key == Key::down) && read_on(in.key == Key::down ? 1 : -1, followed)) {
      return {};
    }
    const bool steps = f.kind == FocusKind::setting || f.kind == FocusKind::shortcut || f.kind == FocusKind::cell ||
                       f.kind == FocusKind::part || f.kind == FocusKind::filter;
    if (!followed && focus_unseen() && (in.key == Key::activate || in.key == Key::reset ||
                           (steps && (in.key == Key::left || in.key == Key::right)))) {
      return {};  // nothing out of sight is pressed or changed: the page goes back to it first (D383)
    }
  }
  if (const protocol::PageMaster* m = master(); m != nullptr) {
    // Master and detail (D215): ↑ ↓ along the list, → or Enter into the detail; ← or Esc in the detail back to the row.
    std::size_t first = focus_.size();
    std::size_t last = 0;
    std::size_t chosen_at = focus_.size();
    // The list's stops: its rows, and Show more and "New rows · Show" of a list read a page at a time (D254).
    const auto of_list = [&](const Focus& one) { return of_master_list(*m, one); };
    for (std::size_t i = 0; i < focus_.size(); ++i) {
      if (of_list(focus_[i])) {
        first = std::min(first, i);
        last = i;
        if (focus_[i].kind == FocusKind::master_row && focus_[i].id == master_name(*m) + "/" + chosen()) {
          chosen_at = i;
        }
      }
    }
    const bool on_row = f.kind == FocusKind::master_row;
    if (of_list(f) && (in.key == Key::up || in.key == Key::down)) {
      if (in.key == Key::up && page_focus_ > first) {
        --page_focus_;
      } else if (in.key == Key::up && page_focus_ == first && first > 0) {
        --page_focus_;  // up from the first row to what stands above it: the filter bar (D250), the page's actions (D461)
      } else if (in.key == Key::down && page_focus_ < last) {
        ++page_focus_;
      }
      return {};
    }
    if (on_row && (in.key == Key::right || in.key == Key::activate)) {
      if (last + 1 < focus_.size()) {
        page_focus_ = last + 1;  // the detail's first stop
      }
      return {};
    }
    const bool takes_sideways = f.kind == FocusKind::cell || f.kind == FocusKind::filter ||
                                (s != nullptr && s->type != SettingType::key_name &&
                                 (s->type != SettingType::text || s->choices_from) && s->type != SettingType::secret);
    if (!on_row && chosen_at < focus_.size() &&
        (in.key == Key::back || (in.key == Key::left && !takes_sideways) ||
         ((in.key == Key::up || in.key == Key::previous) && page_focus_ == last + 1))) {
      page_focus_ = chosen_at;  // back to the chosen row, not the rail, nor the list's last row
      return {};
    }
  }
  // Esc or B on a row whose drawer is open closes the drawer first (§5.3's Esc: a drawer, then up a level; D256).
  if (f.kind == FocusKind::drawer && in.key == Key::back) {
    const std::size_t slash = f.id.rfind('/');
    if (const auto open = drawer_open_.find(f.id.substr(0, slash));
        open != drawer_open_.end() && open->second == f.id.substr(slash + 1)) {
      drawer_open_.erase(open);
      return {};
    }
  }
  // A shortcut row's control changes as its home's does (D189); Enter follows its link.
  const Setting* changeable = f.kind == FocusKind::setting || f.kind == FocusKind::shortcut ? &settings_[f.index] : nullptr;
  switch (in.key) {
    case Key::up:
    case Key::previous:
      if (page_focus_ > 0) {
        --page_focus_;
      } else if (in.key == Key::previous) {
        scope_ = Scope::top;
      }
      return {};
    case Key::down:
    case Key::next:
      page_focus_ = std::min(page_focus_ + 1, focus_.size() - 1);
      return {};
    case Key::left:
    case Key::right:
      if (changeable != nullptr && changeable->type != SettingType::key_name &&
          (changeable->type != SettingType::text || changeable->choices_from) && changeable->type != SettingType::secret) {
        return change(*changeable, in.key == Key::right ? 1 : -1, in.shift);
      }
      if (f.kind == FocusKind::cell) {
        refusals_.erase(f.id);  // a new try: the last refusal's line goes
        return toggle_cell(f);  // a switch turns with ← and →, as a setting's does
      }
      if (f.kind == FocusKind::part) {
        return flip_part(f);  // a switch turns with ← and →, as a setting's does
      }
      if (f.kind == FocusKind::filter && !f.id.ends_with("/search") && !f.id.ends_with("/clear")) {
        return filter_input(f, in.key);  // a filter bar's select or direction (D250)
      }
      if (in.key == Key::left) {
        scope_ = Scope::rail;  // ← at the page's left edge goes back to the rail
        rail_focus_ = rail_index_of_page();
      }
      return {};
    case Key::back:
      scope_ = Scope::rail;
      rail_focus_ = rail_index_of_page();
      return {};
    case Key::reset:
      if (s != nullptr && !s->locked && !greyed(*s)) {
        values_[s->key] = s->default_;
        refusals_.erase(s->key);
        Action action;
        action.kind = Action::Kind::command;
        action.command.space = pages_->space;
        action.command.name = "settings.reset";
        action.command.args = Json::object({{"scope", "key"}, {"target", s->key}});
        return action;
      }
      return {};
    case Key::activate:
      switch (f.kind) {
        case FocusKind::master_row:
        case FocusKind::editor:
          return {};  // handled above, with the master's keys (D215) or the editor's (D217)
        case FocusKind::map:
        case FocusKind::map_layer:
        case FocusKind::map_time:
        case FocusKind::graph:
        case FocusKind::graph_kind:
        case FocusKind::graph_from:
        case FocusKind::graph_to:
        case FocusKind::graph_chain:
          return {};  // handled in input, before here: Enter begins moving it (D303), shows or hides a layer (D312)
        case FocusKind::row_action:
          return row_action(f);
        case FocusKind::filter:
          return filter_input(f, Key::activate);
        case FocusKind::link:
          return follow_link(f);
        case FocusKind::part:
          return flip_part(f);
        case FocusKind::share:
          return press_share(f);
        case FocusKind::drawer: {
          // A row's drawer (D256): opened under it, one a table; Enter again closes it.
          const std::size_t slash = f.id.rfind('/');
          const std::string base = f.id.substr(0, slash);
          const std::string key = f.id.substr(slash + 1);
          const auto open = drawer_open_.find(base);
          if (open != drawer_open_.end() && open->second == key) {
            drawer_open_.erase(open);
          } else {
            drawer_open_[base] = key;
            opened("drawer:" + f.id);
          }
          return {};
        }
        case FocusKind::paging: {
          // Show more, or "New rows · Show": the host takes the request at its next look (D254).
          const std::size_t slash = f.id.rfind('/');
          Paged& p = paged_[f.id.substr(0, slash)];
          if (f.id.substr(slash + 1) == "more") {
            p.more = true;
          } else {
            p.signature.clear();
            p.fresh = false;
          }
          return {};
        }
        case FocusKind::section_action:
          return section_action(f);
        case FocusKind::action: {
          const protocol::PageAction& a = (*current().actions)[f.index];
          if (!greyed_words(current().id).empty()) {
            return {};  // a greyed page's actions are inert (D188)
          }
          if (a.state) {
            // A header switch (D256): its command with the state flipped, once the space has published it; nothing
            // changes here until the space publishes the new state (invariant 1).
            const std::optional<bool> on = header_state(a);
            if (!on) {
              return {};
            }
            if (a.confirm && !*on && confirming_ != a.id) {
              ask(a.id, std::nullopt);  // it asks before it is turned on, never before it is turned off (D410)
              return {};
            }
            const bool asked = confirming_ == a.id;
            confirming_.clear();
            if (asked && *on) {
              return {};  // turned on meanwhile, elsewhere: what was asked is so, and nothing is turned off by it
            }
            refusals_.erase("action:" + a.id);  // a new try: the last refusal's words go (D278)
            Action action;
            action.kind = Action::Kind::command;
            action.command.space = pages_->space;
            action.command.name = a.command;
            action.command.args = Json::object({{"on", !*on}});
            return action;
          }
          if (!idle_words(a).empty() || opens_choice(a, "action:" + a.id) || opens_place(a, "action:" + a.id)) {
            return {};
          }
          if ((a.confirm || a.tone == protocol::ActionTone::destructive) && confirming_ != a.id) {
            ask(a.id, a.confirm_after_ms);  // the button asks for its second press; a destructive one always (§7.3)
            return {};
          }
          if (confirming_ == a.id && !armed()) {
            return {};  // its confirmation waits (D274): a press before it counts does nothing
          }
          confirming_.clear();
          refusals_.erase("action:" + a.id);
          if (a.opens) {
            opens_[of_page("action:" + a.id, current().id)] = Opening{current().id, *a.opens};  // once answered ok
          }
          Action action;
          action.kind = Action::Kind::command;
          action.command.space = pages_->space;
          action.command.name = a.command;
          // A destructive action's command carries its confirmation, after the second press (§7.3, D173).
          action.command.args = action_args(a);
          return action;
        }
        case FocusKind::tab:
          show_tab(f.index);
          rebuild();
          return {};
        case FocusKind::flow:
          return flow_press(f);
        case FocusKind::section: {
          const std::string id = current().id + "/" + f.id;
          if (!collapsed_.erase(id)) {
            collapsed_.insert(id);
          } else {
            opened("section:" + id);  // its body fades in, in game (§3.10, D325)
          }
          rebuild();
          return {};
        }
        case FocusKind::advanced: {
          const std::string id = current().id + "/" + f.id;
          if (!advanced_open_.erase(id)) {
            advanced_open_.insert(id);
            opened("advanced:" + id);
          }
          rebuild();
          return {};
        }
        case FocusKind::setting:
          if (s->type == SettingType::bool_ || s->type == SettingType::choice || s->type == SettingType::tri_state) {
            return change(*s, 1, false);
          }
          if (((s->type == SettingType::text && !s->choices_from) || s->type == SettingType::secret) && !s->locked &&
              !greyed(*s) && s->availability != "later") {
            // GraceUI's own field (G38 (a)): a text from its value; a secret empty, masked, never shown (invariant 5).
            const bool secret = s->type == SettingType::secret;
            const Json& v = value(s->key);
            start_edit(EditKind::setting, s->key, secret || !v.is_string() ? std::string() : v.get<std::string>(),
                       kSettingTextMax, secret);
            return {};
          }
          if (numeric(s->type) && (!in.pad || pad_keyboard_) && !s->locked && !greyed(*s) &&
              s->availability != "later") {
            // A slider's typed entry (§3.8, D266): its value in GraceUI's own field, all of it chosen, so that what is
            // typed replaces it. From a pad only where Steam's floating keyboard can be shown, which the host opens
            // for it in its numeric mode (D326); else a pad has its arrows.
            const Json& v = value(s->key);
            start_edit(EditKind::setting, s->key, plain_number(*s, v.is_number() ? v.get<double>() : 0.0),
                       kTypedNumberMax, false);
            edit_.field.select_all();
            return {};
          }
          if (s->type == SettingType::key_name && !s->locked && s->availability != "later") {
            capture_ = Capture{};  // a key's setting takes the next key press (D209)
            capture_.kind = CaptureKind::key;
            opened("capture");
            capture_.command = "settings.set";
            capture_.key_field = "key";
            capture_.key_value = s->key;
            capture_.title = s->label;
            return {};
          }
          return {};
        case FocusKind::cell:
          refusals_.erase(f.id);
          return toggle_cell(f);
        case FocusKind::form_field: {
          if (block_greyed(f.block) || f.block == nullptr || !f.block->fields) {
            return {};  // a greyed page's form is inert (D188)
          }
          const protocol::FormField& field = (*f.block->fields)[f.index];
          start_edit(EditKind::form_field, f.id, form_value(f.id), field.max_, false, f.block);
          edit_.prose = field.prose.value_or(false);  // several lines, wrapped; ↑ ↓ by line (D251)
          return {};
        }
        case FocusKind::form_submit: {
          if (block_greyed(f.block) || f.block == nullptr || !f.block->command) {
            return {};
          }
          Json args = Json::object();
          for (const protocol::FormField& field : f.block->fields.value_or(std::vector<protocol::FormField>{})) {
            args[field.id] = form_value(f.id + "/" + field.id);  // every field, an empty one as ""
          }
          if (f.block->key) {
            args[*f.block->key] = chosen();  // the row it is about (D499)
          }
          refusals_.erase(f.id);
          Action action;
          action.kind = Action::Kind::command;
          action.command.space = pages_->space;
          action.command.name = *f.block->command;
          action.command.args = std::move(args);
          return action;
        }
        case FocusKind::row_secret: {
          if (block_greyed(f.block) || f.block == nullptr || !f.block->row_secret) {
            return {};
          }
          const Json* table = table_of(*f.block);
          Json key;
          if (table != nullptr && f.index < (*table)["rows"].size()) {
            const Json& row = (*table)["rows"][f.index];
            if (row.is_object() && row.contains(f.block->row_secret->key)) {
              key = row[f.block->row_secret->key];
            }
          }
          start_edit(EditKind::row_secret, f.id, std::string(), kSettingTextMax, true, f.block, std::move(key));
          return {};
        }
        case FocusKind::shortcut:
        case FocusKind::greyed:
        case FocusKind::related: {
          if (f.kind == FocusKind::shortcut && current().flow) {
            return {};  // its home would lead out of the flow (D422)
          }
          std::string target = f.kind == FocusKind::related ? f.id : settings_[f.index].home;
          if (f.kind == FocusKind::related) {
            const LinkTo to = link_to(f.id);
            if (to.page == nullptr) {
              return {};  // gone since
            }
            if (!to.space.empty()) {
              return follow(RailLink{to.page->name, std::string(to.space), to.page->id});  // the host opens it (D497)
            }
            target = to.page->id;
          }
          for (std::size_t p = 0; p < pages_->pages.size(); ++p) {
            if (pages_->pages[p].id == target && present(target)) {
              Action action = open_index(p, Scope::page);
              if (f.kind != FocusKind::related) {  // the row focused on its home page, on its tab
                focus_setting(f.id);
              }
              return action;
            }
          }
          return {};
        }
      }
      return {};
    default:
      return {};
  }
}

// ---- Layout (§3.6, §3.16, §4.2, §4.7).

void PageView::layout(const Viewport& viewport, const Fonts& fonts, DisplayList& out) {
  follow_edits();
  forget_members();
  for (auto& [topic, seen] : feeds_) {
    seen.drawn = false;
  }
  bool regrouped = false;  // the focus list built again once for a narrow table's moved columns (D327)
  for (int pass = 0; pass < 3; ++pass) {
    bool drawers_moved = false;  // a narrow table moved other columns into its drawers than before (D327)
    out.clear();
    out.generation = fonts.generation;
    const float s = viewport.scale;
    scale_ = s;
    map_frames_.clear();  // where each map is drawn, as this layout draws it (D303)
    for (auto& [id, st] : graph_state_) {
      st.frame = {};  // and each graph (D509): one on a page left behind takes no press and no wheel
      st.step_hits.clear();
    }
    graph_faces_drawn_ = 0;
    Cursor c{out, fonts, s};
    // A switch's state in words, before it (D480): its room is the longer word's, so that nothing beside it moves as it
    // turns.
    const float state_w = std::ceil(std::max(c.width("On", TypeRole::ui_sm), c.width("Off", TypeRole::ui_sm)));
    const auto state_word = [&c, s, state_w](const Rect& control, bool on, std::uint8_t alpha) {
      const std::string_view word = on ? "On" : "Off";
      const float right = control.x - std::round(12 * s);
      c.text(word, TypeRole::ui_sm, right - c.width(word, TypeRole::ui_sm),
             control.y + std::round((control.h - line_height(TypeRole::ui_sm, s)) / 2), state_w + 1,
             on ? Colour::ink_hi : Colour::ink_mute, alpha);
    };
    // Words wrapped to `w`, drawn from (x, y) a line under another; the height they took (D260, D261). A wrapped
    // line keeps the space it broke at; an empty text takes none.
    const auto draw_wrapped = [&c, s](std::string_view words, TypeRole role, float x, float y, float w, Colour ink,
                                      std::uint8_t alpha = 255) {
      const TextField wrapped(words, words.size() + 4);
      const auto measure = [&c, role](std::string_view run) { return c.width(run, role); };
      std::vector<TextField::Line> lines = wrapped.wrap(w, measure);
      keep_last_word_company(wrapped.text(), lines, w, measure);
      const float lh = std::round(line_height(role, s));
      float h = 0;
      for (const TextField::Line& line : lines) {
        if (line.end > line.begin) {
          c.text(std::string_view(wrapped.text()).substr(line.begin, line.end - line.begin), role, x, y + h, w + 1, ink,
                 alpha);
        }
        h += lh;
      }
      return words.empty() ? 0.0f : h;
    };
    // ... and how many lines they take, measured alone.
    const auto wrapped_lines = [&c](std::string_view words, TypeRole role, float w) {
      if (words.empty()) {
        return std::size_t{0};
      }
      const TextField wrapped(words, words.size() + 4);
      return wrapped.wrap(w, [&c, role](std::string_view run) { return c.width(run, role); }).size();
    };
    // What a button pressed once asks (D410): on the button's side, the right, where it fits on a line (D412); else
    // wrapped from the left.
    const auto draw_asked = [&c, &draw_wrapped](std::string_view words, float x, float y, float w) {
      const float words_w = std::ceil(c.width(words, TypeRole::ui_sm));
      const bool line = words_w <= w && words.find('\n') == std::string_view::npos;
      return draw_wrapped(words, TypeRole::ui_sm, line ? x + w - words_w : x, y, line ? words_w : w, Colour::ink_hi);
    };
    // Code in the mono face, its line breaks kept and each line wrapped to `w` (D332): a tab is four spaces and any other
    // control a space; what follows a break is drawn `indent` in, so that no wrapped line passes for a line of its own.
    const auto wrap_code = [&c](std::string_view text, float w, float indent, CodeWrap& into) {
      const auto measure = [&c](std::string_view run) { return c.width(run, TypeRole::num); };
      into.text.clear();
      into.lines.clear();
      std::size_t at = 0;
      while (true) {
        const std::size_t nl = text.find('\n', at);
        std::string line;
        for (const char ch : text.substr(at, nl == std::string_view::npos ? std::string_view::npos : nl - at)) {
          line += ch == '\t' ? std::string(4, ' ') : std::string(1, ch);
        }
        const TextField first(line, line.size() + 4);
        const std::size_t base = into.text.size();
        into.text += first.text();
        const std::vector<TextField::Line> head = first.wrap(w, measure);
        into.lines.push_back({base + head.front().begin, base + head.front().end, false});
        if (head.size() > 1) {
          // The rest of the line, wrapped again at the narrower width its indent leaves.
          const std::size_t from = head.front().end;
          const TextField rest(std::string_view(first.text()).substr(from), first.text().size() - from + 4);
          for (const TextField::Line& l : rest.wrap(std::max(1.0f, w - indent), measure)) {
            into.lines.push_back({base + from + l.begin, base + from + l.end, true});
          }
        }
        if (nl == std::string_view::npos) {
          break;
        }
        at = nl + 1;
      }
    };
    const float W = viewport.width;
    const float H = viewport.height;
    out.clips.push_back(Rect{0, 0, W, H});
    // Where the pointer acts (§5.5): each focusable element, within the clip it is drawn in.
    hits_.clear();
    aimed_.clear();
    aim_kept_ = false;
    aimed_page_ = page_;
    unseen_.clear();
    segment_rects_.clear();
    stops_.assign(focus_.size(), Stop{});
    pinned_stop_ = kNone;
    Rect pinned_line{};  // where that stop's line is drawn again (D407)
    master_over_ = false;
    master_bar_ = {};
    caret_rect_ = {};
    edit_box_ = {};
    edit_stops_.clear();
    prose_stops_.clear();
    // §3.12's 32 px targets (D288): each hit reaches a press beside it within them, clipped as the hit is.
    const float least = std::round(kLeastTarget * s);
    const auto clipped = [&](Rect rect) {
      const Rect& clip = out.clips[c.clip];
      const float left = std::max(rect.x, clip.x);
      const float top = std::max(rect.y, clip.y);
      const float right = std::min(rect.right(), clip.right());
      const float bottom = std::min(rect.bottom(), clip.bottom());
      return Rect{left, top, std::max(0.0f, right - left), std::max(0.0f, bottom - top)};
    };
    float stop_lead = 0;   // what lies over a stop's row at the page's top: a table's labels (D384)
    float focus_lead = 0;  // the same of the focused one
    float stop_foot = 0;   // what lies over a stop at the page's foot: a report's Copy and Save (D417)
    float focus_foot = 0;  // the same of the focused one
    bool stop_pinned = false;   // the stop being drawn is in that bar, held at the page's foot
    bool focus_pinned = false;  // so is the focused one: in sight as it is, with nothing to scroll to
    // Whatever can be pressed answers the pointer and the press (§3.9, D501), so that nothing new can be forgotten: over
    // it as drawn, a light tint under the pointer and a stronger one as it is pressed. A button paints its own (below),
    // and says so before its hit; a row that lies on the page's ground has its hover under its words already.
    bool answered_itself = false;
    bool covered = capture_open() || sheet_open_;  // what lies under a modal answers no pointer; the modal's own does
    const auto under_pointer = [&](const Rect& r) {
      const Rect& clip = out.clips[c.clip];
      const auto inside = [&](const Rect& in) {
        return pointer_x_ >= in.x && pointer_x_ < in.right() && pointer_y_ >= in.y && pointer_y_ < in.bottom();
      };
      return !covered && pointer_in_ && drag_.empty() && held_bar_ == Held::none && inside(r) && inside(clip);
    };
    const auto answer = [&](const Rect& rect, const Rect& control, Scope scope, std::size_t index, std::size_t segments) {
      const FocusKind kind = scope == Scope::page && index < focus_.size() ? focus_[index].kind : FocusKind::action;
      if (scope == Scope::page && (kind == FocusKind::map || kind == FocusKind::graph)) {
        return;  // a picture to move about in, not a thing to press
      }
      if (scope == Scope::top && index == kQuickRow - 1) {
        return;  // the Quick switches menu's ground
      }
      const bool own_hover = scope == Scope::rail || (scope == Scope::top && index >= kQuickRow - 1) ||
                             kind == FocusKind::master_row || kind == FocusKind::drawer || kind == FocusKind::related ||
                             (kind == FocusKind::form_field && control.w < rect.w) ||  // not a field as wide as its form
                             (scope == Scope::top && index > 0 && index < kTopLive);  // search's results
      const bool down = !press_.name.empty() && press_.name == name_of(scope, index) &&
                        (scope != Scope::top || press_.index == kAnyHit || press_.index == index);
      const bool row = control.w > 0;
      Rect on = row ? control : rect;
      for (std::size_t i = segment_rects_.size() - segments; row && i < segment_rects_.size(); ++i) {
        if (under_pointer(segment_rects_[i])) {
          on = segment_rects_[i];  // a choice's part, not the whole of it
        }
      }
      const bool words = kind == FocusKind::tab || kind == FocusKind::section || kind == FocusKind::advanced ||
                         kind == FocusKind::link;
      const float edge = std::round(4 * s);  // a word alone has a little room round it
      if (scope == Scope::page && words) {
        on = Rect{on.x - edge, on.y, on.w + 2 * edge, on.h};
      }
      const bool pill = row && segments == 0 && on.h > 0 && on.w < 2 * on.h;  // a switch: its own round ends
      const float radius = pill ? on.h / 2 : std::round(tokens::radius::control * s);
      const bool over = under_pointer(on);
      if (down) {
        c.fill(on, Colour::tint_press, radius);
      } else if (over && !own_hover) {
        c.fill(on, Colour::tint_over, radius);
      }
    };
    const auto add_hit = [&](Rect rect, Rect reach, Scope scope, std::size_t index, Rect control, Rect track,
                             std::size_t segments, Rect value) {
      if (scope == Scope::page && c.clip == 1 && index < stops_.size()) {
        // Where each stop is down the page, seen or not (D383).
        Stop& stop = stops_[index];
        const float from = rect.y - stop_lead - room_.y + scroll_;
        stop.top = stop.laid ? std::min(stop.top, from) : from;
        stop.bottom = stop.laid ? std::max(stop.bottom, from + stop_lead + rect.h) : from + stop_lead + rect.h;
        stop.foot = stop_foot;
        stop.pinned = stop_pinned;
        stop.laid = true;
      }
      const Rect at = clipped(rect);
      const bool painted = std::exchange(answered_itself, false);
      if (at.w > 0 && at.h > 0 && index != kNone) {
        hits_.push_back(Hit{at, control, track, scope, index, segments, segment_rects_.size() - segments, value,
                            clipped(reach)});
        if (!painted) {
          answer(rect, control, scope, index, segments);
        }
      }
    };
    const auto hit = [&](Rect rect, Scope scope, std::size_t index, Rect control = {}, Rect track = {},
                         std::size_t segments = 0, Rect value = {}) {
      add_hit(rect, reach_of(rect, least), scope, index, control, track, segments, value);
    };
    // A link in running text keeps its own rect: grown, it would cover the lines above and below it (WCAG 2.2's inline
    // exception, as the browser view's audit, D287).
    const auto text_hit = [&](Rect rect, Scope scope, std::size_t index) {
      add_hit(rect, rect, scope, index, {}, {}, 0, {});
    };
    const auto hovered = [&](Rect rect) {
      const Rect& clip = out.clips[c.clip];
      const auto inside = [&](const Rect& r) {
        return pointer_x_ >= r.x && pointer_x_ < r.right() && pointer_y_ >= r.y && pointer_y_ < r.bottom();
      };
      return !covered && pointer_in_ && drag_.empty() && held_bar_ == Held::none && inside(reach_of(rect, least)) &&
             inside(clip);
    };
    // A button (§3.8) as it answers the player (§3.9, D501): under the pointer its ground or its edge is plainly lighter;
    // pressed, darker, at once and for a moment at least; while its command is at work, three still dots where its words
    // were; then for a moment a check mark, or a red edge beside the space's words. One that takes no press now is drawn
    // at half and says why, beside it, under the pointer or the focus. It is as wide as its words whatever it shows.
    // With `pad` its words start so far from its left edge, else they are centred.
    enum class Tone : std::uint8_t { plain, primary, danger };
    const auto tone_of_action = [](protocol::ActionTone tone) {
      return tone == protocol::ActionTone::primary       ? Tone::primary
             : tone == protocol::ActionTone::destructive ? Tone::danger
                                                         : Tone::plain;
    };
    const std::string focus_named = focus_shown_ && scope_ == Scope::page ? focused() : std::string();
    struct Why {
      Rect at;
      std::string words;
    };
    std::optional<Why> why_not;
    const auto paint_button = [&](const Rect& r, const std::string& name, Tone tone, std::string_view words,
                                  TypeRole role, std::uint8_t alpha = 255, float pad = 0, std::string_view why = {}) {
      const float rr = std::round(tokens::radius::control * s);
      const float edge = std::round(tokens::kGrace.size.edge_width * s);
      const bool live = alpha == 255;
      const bool under = hovered(r);
      const ButtonLook look = live ? look_of(name, under) : ButtonLook::rest;
      const bool over = look == ButtonLook::over;
      const bool down = look == ButtonLook::pressed;
      Colour ink = Colour::ink_hi;
      switch (tone) {
        case Tone::primary:
          c.fill(r, down ? Colour::gold_press : over ? Colour::gold_hi : Colour::gold, rr, alpha);
          ink = Colour::on_gold;
          break;
        case Tone::danger:
          c.fill(r, down ? Colour::rot_press : over ? Colour::rot_over : Colour::rot_fill, rr, alpha);
          if (over || down) {
            c.stroke(r, Colour::rot, edge, rr);
          }
          break;
        case Tone::plain:
          if (over || down) {
            c.fill(r, down ? Colour::ground_well : Colour::ground_4, rr);
            ink = Colour::gold_hi;
          }
          c.stroke(r, over || down ? Colour::gold_hi : look == ButtonLook::taken ? Colour::moss : Colour::edge, edge, rr,
                   alpha);
          break;
      }
      if (look == ButtonLook::refused) {
        c.stroke(r, Colour::rot, 2 * edge, rr);
      }
      const float cx = r.x + r.w / 2;
      const float cy = r.y + r.h / 2;
      if (look == ButtonLook::at_work && words != "Working…") {
        const float dot = std::round(4 * s);
        for (int i = -1; i <= 1; ++i) {
          c.circle(Rect{std::round(cx + static_cast<float>(i) * 8 * s - dot / 2), std::round(cy - dot / 2), dot, dot}, ink);
        }
      } else if (look == ButtonLook::taken) {
        const Colour mark = tone == Tone::plain ? Colour::moss : ink;
        c.segment(cx - 5 * s, cy, cx - 1.5f * s, cy + 3.5f * s, mark, 2 * s);
        c.segment(cx - 1.5f * s, cy + 3.5f * s, cx + 5 * s, cy - 4 * s, mark, 2 * s, 255, true);
      } else {
        const float w = c.width(words, role);
        c.text(words, role, pad > 0 ? r.x + pad : r.x + std::round((r.w - w) / 2),
               r.y + std::round((r.h - line_height(role, s)) / 2), r.w, ink, alpha);
      }
      if (!why.empty() && (under || (!focus_named.empty() && focus_named == name))) {
        why_not = Why{r, std::string(why)};
      }
      answered_itself = true;  // its hit adds nothing over it
    };
    // A scroll bar's thumb (D495): thin and still at rest (invariant 14), wider and brighter under the pointer or held.
    // Its lane is the bar's to press, and a finger's width.
    const auto draw_scroll = [&](ScrollBar& bar, Held which, const Rect& lane, float top, float room, float seen,
                                 float whole, float scrolled) {
      bar.lane = lane;
      bar.thumb = std::max(std::round(24 * s), std::round(room * seen / whole));
      bar.top = top;
      bar.run = room - bar.thumb;
      bar.most = whole - seen;
      const bool under = !covered && pointer_in_ && pointer_x_ >= lane.x && pointer_x_ < lane.right() && pointer_y_ >= lane.y &&
                         pointer_y_ < lane.bottom();
      const bool over = held_bar_ == which || (held_bar_ == Held::none && drag_.empty() && under);
      const float thick = std::round((over ? 7 : 3) * s);
      const float down = std::round(top + bar.run * scrolled / bar.most);
      c.fill(Rect{lane.right() - std::round(3 * s) - thick, down, thick, bar.thumb},
             over ? Colour::gold : Colour::edge, thick / 2);
    };
    const auto focus_index = [&](FocusKind kind, std::string_view id) {
      for (std::size_t i = 0; i < focus_.size(); ++i) {
        if (focus_[i].kind == kind && focus_[i].id == id) {
          return i;
        }
      }
      return kNone;
    };
    // What a field could hold: faint while nothing is typed, and never sent (D445, D448).
    const auto draw_example = [&](const Rect& box, std::string_view words, std::uint8_t alpha) {
      // Clear of the caret that stands at its start while the field has the keys.
      const float aside = editing() && edit_box_.w > 0 && edit_box_.x == box.x && edit_box_.y == box.y ? std::round(5 * s) : 0;
      c.text(words, TypeRole::ui_sm, box.x + std::round(10 * s) + aside,
             box.y + std::round((box.h - line_height(TypeRole::ui_sm, s)) / 2), box.w - std::round(20 * s) - aside,
             Colour::ink_faint, alpha);
    };
    // A text field (§5.6, D57): its well, its edge and its text. The one being edited shows its selection and its caret
    // (steady: nothing loops, invariant 14), its text scrolled so that the caret stays in view; a masked one is drawn
    // as discs, one a character, so that no glyph of a secret is laid out.
    const auto draw_field = [&](const Rect& box, std::string_view shown, Colour ink, bool editing_it, std::uint8_t alpha,
                                TypeRole role) {
      const float r = std::round(tokens::radius::control * s);
      c.fill(box, Colour::ground_well, r, alpha);
      c.stroke(box, editing_it ? Colour::gold : Colour::edge, std::round(tokens::kGrace.size.edge_width * s), r, alpha);
      const float pad = std::round(10 * s);
      const float inner = box.w - std::round(20 * s);  // as a field's text always had it, so that nothing moves
      const float lh = line_height(role, s);
      const float ty = box.y + std::round((box.h - lh) / 2);
      if (!editing_it) {
        c.text(shown, role, box.x + pad, ty, inner, ink, alpha);
        return;
      }
      const TextField& f = edit_.field;
      const std::string& text = f.text();
      const float disc = std::round(12 * s);  // a masked character's advance
      const auto after = [&](std::size_t at) {
        std::size_t next = at + 1;
        while (next < text.size() && !at_boundary(text, next)) {
          ++next;
        }
        return std::min(next, text.size());
      };
      const auto width = [&](std::size_t from, std::size_t to) {
        if (!edit_.masked) {
          return c.width(std::string_view(text).substr(from, to - from), role);
        }
        float w = 0;
        for (std::size_t at = from; at < to; at = after(at)) {
          w += disc;
        }
        return w;
      };
      if (f.caret() < edit_.offset) {
        edit_.offset = f.caret();
      }
      while (edit_.offset < f.caret() && width(edit_.offset, f.caret()) > inner) {
        edit_.offset = after(edit_.offset);
      }
      // The run drawn: from the offset, as far as it fits; each boundary's x kept for the pointer.
      std::size_t end = edit_.offset;
      edit_stops_.emplace_back(edit_.offset, box.x + pad);
      while (end < text.size()) {
        const std::size_t next = after(end);
        const float w = width(edit_.offset, next);
        if (w > inner) {
          break;
        }
        end = next;
        edit_stops_.emplace_back(end, box.x + pad + w);
      }
      const std::size_t a = std::clamp(f.selection_begin(), edit_.offset, end);
      const std::size_t b = std::clamp(f.selection_end(), edit_.offset, end);
      if (b > a) {
        const float xa = box.x + pad + width(edit_.offset, a);
        c.fill(Rect{xa, ty, box.x + pad + width(edit_.offset, b) - xa, lh}, Colour::tint_select);
      }
      if (edit_.masked) {
        const float d = std::round(7 * s);
        float x = box.x + pad;
        for (std::size_t at = edit_.offset; at < end; at = after(at)) {
          c.circle(Rect{x + std::round((disc - d) / 2), ty + std::round((lh - d) / 2), d, d}, Colour::ink_body);
          x += disc;
        }
      } else {
        c.text(std::string_view(text).substr(edit_.offset, end - edit_.offset), role, box.x + pad, ty, inner + 1, ink);
      }
      const float cx = box.x + pad + width(edit_.offset, std::clamp(f.caret(), edit_.offset, end));
      caret_rect_ = Rect{cx, ty, std::max(1.0f, std::round(2 * s)), lh};
      c.fill(caret_rect_, Colour::gold_hi);
      edit_box_ = box;
    };
    if (place_.open) {
      // What is moved is the game's to show (D506): no scrim, no menu, a card in the middle, where no element of a HUD is.
      const std::size_t from = out.items.size();
      pick_rects_.clear();
      covered = false;
      const float pad = std::round(24 * s);
      const float key = std::round((pad_mode_ ? size::row : 40) * s);
      const float gap = std::round(8 * s);
      const float middle = std::round(132 * s);
      const float button_h = std::round((pad_mode_ ? size::row : 36) * s);
      const float card_w = std::min(std::round(520 * s), W - 2 * pad);
      const float inner = card_w - 2 * pad;
      const float title_h = std::round(line_height(TypeRole::display_md, s)) *
                            static_cast<float>(wrapped_lines(place_.title, TypeRole::display_md, inner));
      std::string said = "Hold an arrow to go faster.";
      bool refused_it = false;
      for (const PlaceAxis& axis : place_.axis) {
        if (const auto no = refusals_.find(axis.key); no != refusals_.end() && !no->second.empty()) {
          said = no->second;
          refused_it = true;
        }
      }
      const float said_h = std::round(line_height(TypeRole::ui_sm, s)) *
                           static_cast<float>(wrapped_lines(said, TypeRole::ui_sm, inner));
      const float hints_h = std::round(24 * s);
      const float card_h = 2 * pad + title_h + std::round(16 * s) + 3 * key + 2 * gap + std::round(14 * s) + said_h +
                           std::round(18 * s) + button_h + std::round(14 * s) + hints_h;
      const Rect card{std::round((W - card_w) / 2), std::round((H - card_h) / 2), card_w, card_h};
      const float rr = std::round(tokens::radius::control * 2 * s);
      c.fill(card, Colour::ground_2, rr);
      c.stroke(card, Colour::edge, std::round(tokens::kGrace.size.edge_width * s), rr);
      const float x = card.x + pad;
      float y = card.y + pad;
      y += draw_wrapped(place_.title, TypeRole::display_md, x, y, inner, Colour::ink_hi) + std::round(16 * s);
      // The arrows as a pad's cross has them, X and Y between them.
      const float cx = card.x + card_w / 2;
      const auto arrow_button = [&](const char* name, Facing facing, float bx, float by, const PlaceAxis& axis, bool less) {
        const Setting* st = setting(axis.key);
        const bool usable = st != nullptr && (less ? axis.at > st->min_.value_or(0) : axis.at < st->max_.value_or(1));
        const Rect r{std::round(bx), std::round(by), key, key};
        paint_button(r, name, Tone::plain, "", TypeRole::ui, usable ? 255 : 128);
        Rect tip = arrow_box(facing, 1.25f * s);
        tip.x = r.x + std::round((r.w - tip.w) / 2);
        tip.y = r.y + std::round((r.h - tip.h) / 2);
        arrow(c, tip, facing, usable ? Colour::ink_hi : Colour::ink_off);
        pick_rects_.emplace_back(name, r);
      };
      const float side = middle / 2 + gap;
      arrow_button("place:up", Facing::up, cx - key / 2, y, place_.axis[1], true);
      arrow_button("place:left", Facing::left, cx - side - key, y + key + gap, place_.axis[0], true);
      arrow_button("place:right", Facing::right, cx + side, y + key + gap, place_.axis[0], false);
      arrow_button("place:down", Facing::down, cx - key / 2, y + 2 * (key + gap), place_.axis[1], false);
      const float line_h = std::round(line_height(TypeRole::display_md, s));
      for (std::size_t i = 0; i < 2; ++i) {
        const Setting* st = setting(place_.axis[i].key);
        const std::string number = st != nullptr ? format_number(*st, place_.axis[i].at) : std::string();
        const float ty = std::round(y + key + gap + key / 2 + (i == 0 ? -line_h : 0.0f));
        c.text(i == 0 ? "X" : "Y", TypeRole::display_md, std::round(cx - middle / 2 + 10 * s), ty, middle, Colour::ink_mute);
        const float number_w = c.width(number, TypeRole::display_md);
        c.text(number, TypeRole::display_md, std::round(cx + middle / 2 - 10 * s - number_w), ty, middle, Colour::ink_hi);
      }
      y += 3 * key + 2 * gap + std::round(14 * s);
      y += draw_wrapped(said, TypeRole::ui_sm, x, y, inner, refused_it ? Colour::ink_hi : Colour::ink_mute) +
           std::round(18 * s);
      const auto button = [&](const char* name, Tone tone, std::string_view words, float right) {
        const float w = std::max(std::round(88 * s), c.width(words, TypeRole::ui) + std::round(28 * s));
        const Rect r{right - w, y, w, button_h};
        paint_button(r, name, tone, words, TypeRole::ui);
        pick_rects_.emplace_back(name, r);
        return r.x - std::round(10 * s);
      };
      float right = card.right() - pad;
      right = button("place:done", Tone::primary, "Done", right);
      right = button("place:back", Tone::plain, "Put back", right);
      button("place:usual", Tone::plain, "Usual place", right);
      y += button_h + std::round(14 * s);
      const std::string_view hints = "↑ ↓ ← →  Move    Enter  Done    Esc  Put back    R  Usual place";
      footer_ = pad_mode_ ? pad_words(hints) : std::string(hints);
      hints_line(c, hints, pad_mode_, x, y, hints_h, inner);
      mark_reveal(out, "place", from);
      if (out.reveal_end > out.reveal_first) {
        reveal_drawn_ = reveal_serial_;
      }
      out.reveal_serial = reveal_drawn_;
      return;
    }
    // The scrim over the game, then the menu: at most 1.9 × the height wide, centred (§3.6). Opaque in HDR, or when the
    // player chooses it: a bright sky behind a dimmed scrim would show as a blotch (D26).
    c.fill(Rect{0, 0, W, H}, opaque_backdrop_ ? Colour::ground_0 : Colour::scrim);
    const float menu_w = std::min(W, std::round(1.9f * H));
    const float menu_x = std::round((W - menu_w) / 2);
    c.fill(Rect{menu_x, 0, menu_w, H}, Colour::ground_1);

    // ---- The rail: collapsed to its 56 px of marks under 1100 px of menu width (§3.13, §4.2.2; D294), as the browser's.
    const bool narrow = menu_w < std::round(1100 * s);
    rail_collapsed_ = narrow;
    const float rail_w = std::round((narrow ? size::rail_collapsed : size::rail) * s);
    c.fill(Rect{menu_x, 0, rail_w, H}, Colour::ground_0);
    // Drawn over the page once it is laid out (D294): the open category's flyout of its pages, and a focused or hovered
    // mark's name.
    struct RailOverlay {
      std::vector<std::size_t> pages;  // rail_ indices of the open category's pages, while the flyout shows
      float pages_y = 0;
      std::string title;
      std::size_t category = kNone;  // the open category's rail index: its title in the flyout acts as its mark
      std::size_t named = kNone;     // a mark whose name shows beside it
      Rect named_row{};
    };
    RailOverlay overlay;
    // A rail row's focus, inset so that its ring, drawn outside it by the ring's offset, falls whole within the rail: at
    // the display's left edge and short of the page (D245).
    const auto rail_ring = [&](Rect row) {
      const float inset = std::round(tokens::kGrace.size.focus_offset * s) + std::max(1.0f, std::round(s));
      return Rect{row.x + inset, row.y, row.w - 2 * inset, row.h};
    };
    // A tab's and a section label's: words with no box of their own, so the ring stands clear of them (D386).
    const auto aired = [&](Rect words) {
      const float air = std::round(8 * s);
      return Rect{words.x - air, words.y, words.w + 2 * air, words.h};
    };
    // A page of a later version, or one still being built, says so after its name, on the rail and in its header (G7,
    // G53), where the room lets it: WIP or Later in a tag, centred on `mid`.
    const auto page_tag = [&](const protocol::Page& tagged, float x, float mid, float room) {
      if (!tagged.tag) {
        return;
      }
      const std::string_view words = *tagged.tag == protocol::PageTag::wip ? "WIP" : "Later";
      const float edge = std::round(tokens::kGrace.size.edge_width * s);
      const float in = edge + std::round(4 * s);
      const Rect box{x, mid - std::round((line_height(TypeRole::eyebrow, s) + 2 * s) / 2),
                     std::ceil(c.width(words, TypeRole::eyebrow)) + 2 * in,
                     std::round(line_height(TypeRole::eyebrow, s) + 2 * s)};
      if (box.w > room) {
        return;
      }
      c.stroke(box, Colour::edge, edge, std::round(tokens::radius::control * s));
      c.text(words, TypeRole::eyebrow, box.x + in, box.y + std::round(1 * s), box.w - in, Colour::ink_mute);
    };
    const float pad = std::round(size::rail_padding * s);
    float y = pad;
    if (narrow) {
      // The space's name by its first letter, centred (the browser's collapsed head).
      const std::string letter = first_letter(context_.title.empty() ? pages_->name : context_.title);
      c.text(letter, TypeRole::display_md, menu_x + std::round((rail_w - c.width(letter, TypeRole::display_md)) / 2), y,
             rail_w, Colour::gold);
    } else {
      c.text(context_.title.empty() ? pages_->name : context_.title, TypeRole::display_md, menu_x + pad, y,
             rail_w - 2 * pad, Colour::gold);
    }
    y += std::round(line_height(TypeRole::display_md, s) + 16 * s);
    // The rail's foot, pinned to its bottom under a rule (§4.2.2's foot): the space's own foot categories, with the open
    // one's pages (D248), then GraceUI's links (D79); below the rest where the rail is too short to keep them apart.
    float rail_fit = 1.0f;
    const auto entry_h = [&](const RailEntry& e) {
      const RailLink* other = e.kind == RailEntry::Kind::head   ? &context_.head[e.index]
                              : e.kind == RailEntry::Kind::foot ? &context_.foot[e.index]
                                                                : nullptr;
      const bool is_page = e.nested() || (other != nullptr && !other->category);
      // Pad mode forces 44 px rows (§5.4; D242 left them to v1.0's accessibility pass, D288).
      const float full = std::round((pad_mode_ ? size::row : is_page ? size::rail_page : size::rail_category) * s);
      return rail_fit < 1.0f ? std::max(std::min(full, std::round(28 * s)), std::floor(full * rail_fit)) : full;
    };
    // A rail that would run past the display's foot takes lower rows, none under 28 px (D406, D409): with a long
    // category open, a Steam Deck's was one row too tall and its last entry stood half off the screen.
    {
      float tall = 0;
      for (const RailEntry& e : rail_) {
        tall += narrow && e.nested() ? 0.0f : entry_h(e);
      }
      const float room = H - pad - y;
      rail_fit = tall > room && tall > 0 ? room / tall : 1.0f;
    }
    std::size_t first_foot = rail_.size();
    for (std::size_t i = 0; i < rail_.size() && first_foot == rail_.size(); ++i) {
      if (rail_[i].kind == RailEntry::Kind::foot ||
          (rail_[i].top() && pages_->categories[rail_[i].in()].foot.value_or(false))) {
        first_foot = i;
      }
    }
    // A collapsed rail's column holds the marks alone: the open category's pages are in its flyout (D294).
    const auto column_h = [&](const RailEntry& e) { return narrow && e.nested() ? 0.0f : entry_h(e); };
    float foot_y = H - pad;
    for (std::size_t i = first_foot; i < rail_.size(); ++i) {
      foot_y -= column_h(rail_[i]);
    }
    // Whether any of this space's own categories on the rail has an icon (D277): then the names all start after its
    // place, and the other spaces' category links show theirs too. A space without icons keeps its rail as it was,
    // GraceUI's own link at its foot included, as the browser's tree of that space does.
    bool rail_icons = false;
    for (const RailEntry& entry : rail_) {
      rail_icons = rail_icons || (entry.top() && pages_->categories[entry.in()].icon.has_value());
    }
    const float icon_slot = std::round(30 * s);  // the icon's 18 and the browser's 12 after it
    // The flyout shows while focus is on the open category or one of its pages, the only pages the rail lists (D294).
    const bool flyout = narrow && scope_ == Scope::rail && rail_focus_ < rail_.size() &&
                        (rail_[rail_focus_].nested() ||
                         (rail_[rail_focus_].category() &&
                          pages_->categories[rail_[rail_focus_].index].id == current().category));
    for (std::size_t i = 0; narrow && i < rail_.size(); ++i) {
      // Collapsed (D294): a mark a row, its icon or its name's first letter centred; the open category's pages wait for
      // the flyout, which shows while focus is on that category or one of its pages.
      const RailEntry& e = rail_[i];
      const RailLink* other = e.kind == RailEntry::Kind::head   ? &context_.head[e.index]
                              : e.kind == RailEntry::Kind::foot ? &context_.foot[e.index]
                                                                : nullptr;
      const bool open_category = e.top() && pages_->categories[e.in()].id == current().category;
      if (e.nested()) {
        if (flyout) {
          overlay.pages.push_back(i);
        }
        continue;
      }
      const float h = entry_h(e);
      if (i == first_foot) {
        y = std::max(y, foot_y);
        c.line(menu_x + std::round(8 * s), y, rail_w - std::round(16 * s), Colour::rule);
      } else if (i != 0 && (e.top() || other != nullptr) && rail_[i - 1].kind != RailEntry::Kind::switcher) {
        c.line(menu_x + std::round(8 * s), y, rail_w - std::round(16 * s), Colour::rule);
      }
      const Rect row{menu_x, y, rail_w, h};
      hit(row, Scope::rail, i);
      const std::string label = e.kind == RailEntry::Kind::switcher ? context_.switcher
                                : other != nullptr                ? other->label
                                                                  : pages_->categories[e.in()].name;
      if (open_category) {
        c.fill(row, Colour::tint_select);
        c.fill(Rect{menu_x, y, std::round(2 * s), h}, Colour::gold);
        overlay.pages_y = y;
        overlay.title = label;
        overlay.category = i;
      }
      if (hovered(row)) {
        c.fill(row, Colour::tint_over);  // the open one's too: every row answers (D501)
      }
      const std::optional<protocol::Icon> icon = other != nullptr ? (other->category ? other->icon : std::nullopt)
                                                 : e.top()        ? pages_->categories[e.in()].icon
                                                                  : std::nullopt;
      const Colour ink = open_category ? Colour::gold_hi : Colour::ink_mute;
      if (icon) {
        const float size = std::round(18 * s);
        c.icon(*icon, menu_x + std::round((rail_w - size) / 2), y + std::round((h - size) / 2), size,
               open_category ? Colour::gold_hi : Colour::ink_faint);
      } else {
        const std::string mark = e.kind == RailEntry::Kind::switcher ? "\u2039\u203A" : first_letter(label);
        const TypeRole role = e.kind == RailEntry::Kind::switcher ? TypeRole::ui_sm : TypeRole::rail;
        c.text(mark, role, menu_x + std::round((rail_w - c.width(mark, role)) / 2),
               y + std::round((h - line_height(role, s)) / 2), rail_w, ink);
      }
      const bool focused_here = scope_ == Scope::rail && i == rail_focus_;
      if (focused_here) {
        c.focused(rail_ring(row));
      }
      const bool names = !open_category || e.alone;  // an open category's name is its flyout's title
      if ((focused_here && names) || (hovered(row) && names && overlay.named == kNone)) {
        overlay.named = i;  // its name beside it, as the browser's on focus and hover
        overlay.named_row = row;
      }
      y += h;
    }
    for (std::size_t i = 0; !narrow && i < rail_.size(); ++i) {
      const RailEntry& e = rail_[i];
      const bool link = e.kind == RailEntry::Kind::head || e.kind == RailEntry::Kind::foot;
      const RailLink* other = e.kind == RailEntry::Kind::head   ? &context_.head[e.index]
                              : e.kind == RailEntry::Kind::foot ? &context_.foot[e.index]
                                                                : nullptr;
      const bool is_page = e.nested() || (other != nullptr && !other->category);
      const float h = entry_h(e);
      if (i == first_foot) {
        y = std::max(y, foot_y);
        c.line(menu_x + pad, y, rail_w - 2 * pad, Colour::rule);
      }
      const Rect row{menu_x, y, rail_w, h};
      hit(row, Scope::rail, i);
      if ((e.top() || (link && other->category && e.kind == RailEntry::Kind::head)) && i != 0 && i != first_foot &&
          rail_[i - 1].kind != RailEntry::Kind::switcher) {
        c.line(menu_x + pad, y, rail_w - 2 * pad, Colour::rule);
      }
      if (e.kind == RailEntry::Kind::switcher) {
        if (hovered(row)) {
          c.fill(row, Colour::tint_over);
        }
        // The content spaces' switcher: a chevron at each end of the open one's place among them.
        const float ends = std::round(14 * s);
        const float words_w = c.text(context_.switcher, TypeRole::ui_sm, menu_x + pad + ends,
                                     y + std::round((h - line_height(TypeRole::ui_sm, s)) / 2),
                                     rail_w - 2 * pad - 2 * ends, Colour::ink_mute);
        c.chevron(menu_x + pad + std::round(3 * s), y + h / 2, Facing::left, Colour::ink_mute);
        c.chevron(menu_x + pad + 2 * ends + words_w - std::round(3 * s), y + h / 2, Facing::right, Colour::ink_mute);
        if (scope_ == Scope::rail && i == rail_focus_) {
          c.focused(rail_ring(row));
        }
        y += h;
        continue;
      }
      const bool open_category = e.category() && pages_->categories[e.index].id == current().category;
      const bool current_page = e.own_page() && e.index == page_;
      if (current_page) {
        c.fill(row, Colour::tint_select);
        c.fill(Rect{menu_x, y, std::round(2 * s), h}, Colour::gold);
      }
      if (hovered(row)) {
        c.fill(row, Colour::tint_over);
      }
      const TypeRole role = is_page ? TypeRole::ui_sm : TypeRole::rail;
      // A category's line icon before its name (§3.8, D277), in ink.faint, gold.hi for the open page's; once any has
      // one, every category's name and every page's start after the icon's place, so that the names line up.
      const std::optional<protocol::Icon> icon =
          !rail_icons    ? std::nullopt
          : other != nullptr ? (other->category ? other->icon : std::nullopt)
          : e.top()          ? pages_->categories[e.in()].icon
                             : std::nullopt;
      const float indent = rail_icons ? icon_slot : (is_page ? std::round(16 * s) : 0);
      if (icon) {
        const float size = std::round(18 * s);
        c.icon(*icon, menu_x + pad, y + std::round((h - size) / 2), size,
               open_category || current_page ? Colour::gold_hi : Colour::ink_faint);
      }
      const Colour ink = current_page ? Colour::gold_hi : (open_category ? Colour::ink_hi : Colour::ink_mute);
      const std::string& label = other != nullptr ? other->label
                                 : e.category()  ? pages_->categories[e.index].name
                                                 : pages_->pages[e.index].name;
      const float label_w = c.text(label, role, menu_x + pad + indent, y + std::round((h - line_height(role, s)) / 2),
                                   rail_w - 2 * pad - indent, ink);
      if (e.own_page()) {
        const float after = pad + indent + label_w + std::round(8 * s);
        page_tag(pages_->pages[e.index], menu_x + after, y + std::round(h / 2), rail_w - pad - after);
      }
      if (scope_ == Scope::rail && i == rail_focus_) {
        c.focused(rail_ring(row));
      }
      y += h;
    }

    // ---- The top bar: search at the left, the key that closes at the right.
    const float page_x = menu_x + rail_w;
    const float page_w = menu_w - rail_w;
    const float bar_h = std::round(size::topbar * s);
    const float gutter = std::round(size::gutter * s);
    const Rect search{page_x + gutter, std::round(8 * s), std::round(280 * s), bar_h - std::round(16 * s)};
    if (edit_.kind == EditKind::search) {
      draw_field(search, search_query_, Colour::ink_hi, true, 255, TypeRole::ui_sm);  // its field (§4.3, G38 (a))
    } else {
      c.fill(search, Colour::ground_well, std::round(tokens::radius::control * s));
      c.summary(search_query_.empty() ? search_hint() : std::string_view(search_query_), TypeRole::ui_sm,
             search.x + std::round(10 * s), search.y + std::round((search.h - line_height(TypeRole::ui_sm, s)) / 2),
             search.w - std::round(20 * s), search_query_.empty() ? Colour::ink_faint : Colour::ink_body);
    }
    hit(search, Scope::top, 0);
    if (scope_ == Scope::top && top_focus_ == kTopSearch) {
      c.focused(search);
    }
    const std::string close_hint = pad_mode_ || close_key_.empty() ? std::string() : close_key_ + "  Close";
    const float close_w = c.width(close_hint, TypeRole::ui_sm);
    c.text(close_hint, TypeRole::ui_sm, page_x + page_w - gutter - close_w,
           std::round((bar_h - line_height(TypeRole::ui_sm, s)) / 2), close_w + 1, Colour::ink_faint);
    // Live updates, on a live page, and Quick switches, where the space has some (D252): pills at the right, before
    // the key that closes, in the top bar's order.
    Rect quick_pill{};
    {
      float right = page_x + page_w - gutter - (close_w > 0 ? close_w + std::round(24 * s) : 0.0f);
      const auto pill = [&](std::string_view words, std::size_t stop, bool on) {
        const float w = c.width(words, TypeRole::ui_sm) + std::round(24 * s);
        const Rect box{right - w, search.y, w, search.h};
        c.fill(box, on ? Colour::tint_select : Colour::ground_well, std::round(tokens::radius::control * s));
        c.text(words, TypeRole::ui_sm, box.x + std::round(12 * s),
               box.y + std::round((box.h - line_height(TypeRole::ui_sm, s)) / 2), w, on ? Colour::gold_hi : Colour::ink_body);
        hit(box, Scope::top, stop);
        if (scope_ == Scope::top && top_focus_ == stop) {
          c.focused(box);
        }
        right = box.x - std::round(12 * s);
        return box;
      };
      if (has_quick()) {
        quick_pill = pill("Quick switches", kTopQuick, quick_open_);
      }
      if (current().scoped.value_or(false) && pages_->scope) {
        // The scope's chooser (D254): its label and the choice in view.
        const std::string id = scope_id();
        for (const ScopeChoice& choice : scope_choices()) {
          if (choice.id == id) {
            pill(pages_->scope->label + ": " + choice.label, kTopScope, false);
          }
        }
      }
      if (current().live.value_or(false)) {
        std::string words = live_mode_ == LiveMode::live ? "Live" : live_mode_ == LiveMode::every_5s ? "Every 5 s" : "Paused";
        if (live_mode_ != LiveMode::live && held_new_ > 0) {
          words += " \u00B7 " + std::to_string(held_new_) + " new";
        }
        pill("Updates: " + words, kTopLive, false);
      }
      // The browser view's button and address (D492), after the search, where the page's own pills leave them room.
      if (!browser_address_.empty()) {
        const float pad = std::round(12 * s);
        const float ty = search.y + std::round((search.h - line_height(TypeRole::ui_sm, s)) / 2);
        const float button_w = c.width(kOpenBrowser, TypeRole::ui_sm) + 2 * pad;
        const float blurred_w = c.width(kBlurred, TypeRole::ui_sm);
        const float address_w = std::max(c.width(browser_address_, TypeRole::ui_sm), blurred_w) + 2 * pad;
        const Rect button{search.x + search.w + pad, search.y, button_w, search.h};
        const Rect address{button.x + button.w + std::round(8 * s), search.y, address_w, search.h};
        browser_room_ = address.x + address.w <= right ? 2 : button.x + button.w <= right ? 1 : 0;
        if (browser_room_ >= 1) {
          c.fill(button, Colour::ground_well, std::round(tokens::radius::control * s));
          c.text(kOpenBrowser, TypeRole::ui_sm, button.x + pad, ty, button_w, Colour::ink_body);
          hit(button, Scope::top, kTopBrowser);
          if (scope_ == Scope::top && top_focus_ == kTopBrowser) {
            c.focused(button);
          }
        }
        if (browser_room_ >= 2) {
          c.fill(address, Colour::ground_well, std::round(tokens::radius::control * s));
          if (address_shown()) {
            c.text(browser_address_, TypeRole::ui_sm, address.x + pad, ty, address_w, Colour::ink_body);
          } else {
            c.blurred(kBlurred, TypeRole::ui_sm, address.x + std::round((address_w - blurred_w) / 2), ty,
                      Colour::ink_body);
          }
          hit(address, Scope::top, kTopAddress);
          if (scope_ == Scope::top && top_focus_ == kTopAddress) {
            c.focused(address);
          }
        }
      }
    }
    c.line(page_x, bar_h, page_w, Colour::rule);

    // ---- The page, clipped between the top bar and the key hints, scrolled to keep focus in view.
    out.body_first = static_cast<std::uint32_t>(out.items.size());  // what fades in at a page change (D272)
    const float footer_h = std::round(36 * s);
    const Rect page_area{page_x, bar_h + 1, page_w, H - bar_h - 1 - footer_h};
    out.clips.push_back(page_area);
    c.clip = 1;
    room_ = page_area;
    const float content_w = std::min(page_w - 2 * gutter, std::round(size::content_max * s));
    const float x0 = page_x + gutter;
    y = page_area.y + std::round(24 * s) - scroll_;
    const protocol::Page& page = current();
    const auto page_focus = [&](FocusKind kind, std::string_view id) {
      return scope_ == Scope::page && !focus_.empty() && focus_[page_focus_].kind == kind && focus_[page_focus_].id == id;
    };
    // A prose well from (bx, by) (D214, D251): its words wrapped, at least two lines tall; the one being edited shows its
    // selection and its caret, and keeps each boundary's place for ↑ ↓ and the pointer. The editor's prose fields and a
    // form's prose field share it. Its height.
    // How tall a prose well is drawn for a text: its lines, two at least, within its padding.
    const auto prose_height = [&](float bw, const std::string& text, bool editing_it) {
      const TextField of = editing_it ? edit_.field : TextField(text, text.size() + 4);
      const std::vector<TextField::Line> lines =
          of.wrap(bw - 2 * std::round(10 * s), [&c](std::string_view run) { return c.width(run, TypeRole::ui); });
      return line_height(TypeRole::ui, s) * static_cast<float>(std::max<std::size_t>(lines.size(), 2)) +
             2 * std::round(10 * s);
    };
    const auto prose_well = [&](float bx, float by, float bw, const std::string& text, bool editing_it,
                                const std::string& placeholder, std::uint8_t a, FocusKind kind, const std::string& id) {
      const float rr = std::round(tokens::radius::control * s);
      const float edge_w = std::round(tokens::kGrace.size.edge_width * s);
      const float body_lh = line_height(TypeRole::ui, s);
      const auto measure_in = [&c](TypeRole role) { return [&c, role](std::string_view run) { return c.width(run, role); }; };
      const float pad = std::round(10 * s);
      const float inner = bw - 2 * pad;
      const TextField shown_text = editing_it ? edit_.field : TextField(text, text.size() + 4);
      const std::vector<TextField::Line> lines = shown_text.wrap(inner, measure_in(TypeRole::ui));
      const float h = body_lh * static_cast<float>(std::max<std::size_t>(lines.size(), 2)) + 2 * pad;
      const Rect box{bx, by, bw, h};
      c.fill(box, Colour::ground_well, rr, a);
      c.stroke(box, editing_it ? Colour::gold : Colour::edge, edge_w, rr, a);
      const std::string& t = shown_text.text();
      const auto run_w = [&](std::size_t from, std::size_t to) {
        return c.width(std::string_view(t).substr(from, to - from), TypeRole::ui);
      };
      if (t.empty() && !editing_it) {
        c.text(placeholder, TypeRole::ui, bx + pad, by + pad, inner, Colour::ink_faint, a);
      }
      for (std::size_t i = 0; i < lines.size(); ++i) {
        const TextField::Line& line = lines[i];
        const float ly = by + pad + body_lh * static_cast<float>(i);
        if (editing_it) {
          const std::size_t sa = std::clamp(shown_text.selection_begin(), line.begin, line.end);
          const std::size_t sb = std::clamp(shown_text.selection_end(), line.begin, line.end);
          if (sb > sa) {
            const float xa = bx + pad + run_w(line.begin, sa);
            c.fill(Rect{xa, ly, bx + pad + run_w(line.begin, sb) - xa, body_lh}, Colour::tint_select);
          }
          for (std::size_t at = line.begin; at <= line.end; ++at) {
            if (at < t.size() && !at_boundary(t, at)) {
              continue;
            }
            if (at == line.end && i + 1 < lines.size()) {
              break;  // a line's end is the next line's start
            }
            prose_stops_.emplace_back(at, bx + pad + run_w(line.begin, at), ly);
          }
        }
        c.text(std::string_view(t).substr(line.begin, line.end - line.begin), TypeRole::ui, bx + pad, ly,
               inner + 1, Colour::ink_body, a);
      }
      if (editing_it) {
        const std::size_t li = TextField::line_of(lines, shown_text.caret());
        caret_rect_ = Rect{bx + pad + run_w(lines[li].begin, shown_text.caret()),
                           by + pad + body_lh * static_cast<float>(li), std::max(1.0f, std::round(2 * s)), body_lh};
        c.fill(caret_rect_, Colour::gold_hi);
        edit_box_ = box;
        prose_line_ = body_lh;
      }
      hit(box, Scope::page, focus_index(kind, id), box);
      if (page_focus(kind, id)) {
        c.focused(box);
      }
      return h;
    };
    // A filter bar (G43, D250): its controls left to right from (x, y) within w, wrapping where they do not fit; then,
    // while a filter or the search holds, "12 of 40 shown", or "Nothing matches these filters." and Clear filters.
    // Answers the y below it.
    const auto draw_bar = [&](const Bar& bar, float x, float y, float w) {
      const auto state = filters_.find(bar.key);
      const FilterState none;
      const FilterState& st = state != filters_.end() ? state->second : none;
      const float h = std::round(28 * s);
      const float gap = std::round(8 * s);
      const float r = std::round(tokens::radius::control * s);
      const float edge = std::round(tokens::kGrace.size.edge_width * s);
      float cx = x;
      float cy = y;
      const auto place = [&](float width) {
        if (cx > x && cx + width > x + w) {
          cx = x;
          cy += h + gap;
        }
        const Rect box{cx, cy, width, h};
        cx += width + std::round(16 * s);
        return box;
      };
      const auto mid = [&](const Rect& box, TypeRole role) {
        return box.y + std::round((box.h - line_height(role, s)) / 2);
      };
      // A select: its label, then its value in a well between two chevrons.
      const auto select = [&](const std::string& part, std::string_view label, std::string_view value) {
        const std::string id = bar.key + "/" + part;
        const float lw = c.width(label, TypeRole::ui_sm);
        // A pixel over its words' width, so that a rounding never wraps their last word out of the box.
        const float vw = std::max(std::ceil(c.width(value, TypeRole::ui_sm)) + 1 + std::round(44 * s), std::round(96 * s));
        // A value too long for a line with its label stands under it, as wide as the bar, its words wrapped (D414).
        const bool under = lw + gap + vw > w;
        const Rect all = place(under ? w : lw + gap + vw);
        c.text(label, TypeRole::ui_sm, all.x, under ? all.y : mid(all, TypeRole::ui_sm), lw + 1, Colour::ink_mute);
        Rect box{all.x + lw + gap, all.y, vw, h};
        if (under) {
          const float lh = std::round(line_height(TypeRole::ui_sm, s));
          box = Rect{x, all.y + lh + std::round(4 * s), std::min(vw, w), h};
          box.h += lh * static_cast<float>(
                            std::max<std::size_t>(1, wrapped_lines(value, TypeRole::ui_sm, box.w - std::round(44 * s))) - 1);
          cy += box.bottom() - all.bottom();
        }
        c.fill(box, Colour::ground_well, r);
        c.stroke(box, Colour::edge, edge, r);
        c.chevron(box.x + std::round(11 * s), box.y + box.h / 2, Facing::left, Colour::ink_mute);
        draw_wrapped(value, TypeRole::ui_sm, box.x + std::round(22 * s),
                     box.y + std::round((h - line_height(TypeRole::ui_sm, s)) / 2), box.w - std::round(44 * s),
                     Colour::ink_hi);
        c.chevron(box.right() - std::round(11 * s), box.y + box.h / 2, Facing::right, Colour::ink_mute);
        hit(box, Scope::page, focus_index(FocusKind::filter, id));
        if (page_focus(FocusKind::filter, id)) {
          c.focused(box);
        }
      };
      const std::size_t filters = bar.bar->filters ? bar.bar->filters->size() : 0;
      for (std::size_t i = 0; i < filters; ++i) {
        const bool chosen_one = i < st.chosen.size() && st.chosen[i].has_value();
        std::string shown = chosen_one ? *st.chosen[i] : std::string("All");
        if (chosen_one) {
          for (const auto& [value, words] : bar_choices(bar, i)) {
            shown = value == *st.chosen[i] ? words : shown;  // a choice's own words (D254)
          }
        }
        select("f" + std::to_string(i), (*bar.bar->filters)[i].label, shown);
      }
      if (bar.bar->sort && !bar.bar->sort->empty()) {
        const std::size_t at = std::min(st.sort, bar.bar->sort->size() - 1);
        select("sort", "Sort", (*bar.bar->sort)[at].label);
        // Its direction: a square button with an arrow up (ascending) or down (descending).
        const std::string id = bar.key + "/dir";
        const Rect box = place(h);
        c.stroke(box, Colour::edge, edge, r);
        const bool down = descending(*bar.bar, st);
        Rect a = arrow_box(down ? Facing::down : Facing::up, s);
        a.x = box.x + std::round((box.w - a.w) / 2);
        a.y = box.y + std::round((box.h - a.h) / 2);
        arrow(c, a, down ? Facing::down : Facing::up, Colour::ink_hi);
        hit(box, Scope::page, focus_index(FocusKind::filter, id));
        if (page_focus(FocusKind::filter, id)) {
          c.focused(box);
        }
      }
      if (bar.bar->search) {
        const std::string id = bar.key + "/search";
        const Rect box = place(std::min(w, std::round(220 * s)));
        const bool editing_it = edit_.kind == EditKind::filter_search && edit_.id == id;
        if (editing_it) {
          draw_field(box, st.search, Colour::ink_hi, true, 255, TypeRole::ui_sm);
        } else {
          c.fill(box, Colour::ground_well, r);
          c.stroke(box, Colour::edge, edge, r);
          c.text(st.search.empty() ? std::string_view(bar.bar->search->label) : std::string_view(st.search),
                 TypeRole::ui_sm, box.x + std::round(10 * s), mid(box, TypeRole::ui_sm), box.w - std::round(20 * s),
                 st.search.empty() ? Colour::ink_faint : Colour::ink_body);
        }
        hit(box, Scope::page, focus_index(FocusKind::filter, id));
        if (page_focus(FocusKind::filter, id)) {
          c.focused(box);
        }
      }
      cy += h + gap;
      if (narrowed(*bar.bar, st)) {
        std::size_t total = 0;
        for (const Json& row : *bar.rows) {
          total += row.is_object() ? 1 : 0;
        }
        const std::size_t shown = visible_rows(*bar.rows, *bar.bar, st).size();
        if (shown > 0) {
          c.text(std::to_string(shown) + " of " + std::to_string(total) + " shown", TypeRole::ui_sm, x, cy, w,
                 Colour::ink_mute);
          cy += std::round(line_height(TypeRole::ui_sm, s) + 4 * s);
        } else {
          const std::string words = "Nothing matches these filters.";
          c.text(words, TypeRole::ui_sm, x, cy + std::round((h - line_height(TypeRole::ui_sm, s)) / 2), w,
                 Colour::ink_mute);
          const std::string id = bar.key + "/clear";
          const std::string label = "Clear filters";
          const float bw = c.width(label, TypeRole::ui_sm) + std::round(24 * s);
          const Rect button{x + c.width(words, TypeRole::ui_sm) + std::round(12 * s), cy, bw, h};
          paint_button(button, "filter:" + id, Tone::plain, label, TypeRole::ui_sm, 255, std::round(12 * s));
          hit(button, Scope::page, focus_index(FocusKind::filter, id));
          if (page_focus(FocusKind::filter, id)) {
            c.focused(button);
          }
          cy += h + gap;
        }
      }
      return cy;
    };
    // Rows read a page at a time (D254): at the top, "New rows · Show" when new rows came past the first page; at the end,
    // "Loading…" while a page is asked for, Show more while the space has a next page, and how many in all if it said.
    // Each answers the rows' own height; a focus stop is the stop the view keeps under the same name.
    const auto paging_foot = [&](const Paged& p) {  // the foot's height: none with nothing to say or to press
      const bool words = (p.loading && p.appending) || (!p.next.empty() && !p.loading) || p.total ||
                         (!p.refused.empty() && !p.body["rows"].empty());
      return words ? std::round(32 * s) : 0.0f;
    };
    const auto draw_paging = [&](const Paged& p, const std::string& key, bool top, float x, float y, float w) {
      const float lh = line_height(TypeRole::ui_sm, s);
      const float h = std::round(32 * s);
      const auto stop = [&](const std::string& words, const std::string& id) {
        const float bw = c.width(words, TypeRole::ui_sm) + std::round(28 * s);
        const Rect box{x, y + std::round(6 * s), bw, h - std::round(8 * s)};
        c.fill(box, Colour::ground_3, std::round(tokens::radius::control * s));
        c.text(words, TypeRole::ui_sm, box.x + std::round(14 * s), box.y + std::round((box.h - lh) / 2), bw,
               Colour::ink_hi);
        hit(box, Scope::page, focus_index(FocusKind::paging, id));
        if (page_focus(FocusKind::paging, id)) {
          c.focused(box);
        }
        return box.right();
      };
      if (top) {
        if (!p.fresh) {
          return 0.0f;
        }
        stop("New rows \u00B7 Show", key + "/fresh");
        return h + std::round(4 * s);
      }
      float right = x;
      if (p.loading && p.appending) {
        c.text("Loading\u2026", TypeRole::ui_sm, x, y + std::round((h - lh) / 2), w, Colour::ink_mute);
        right = x + c.width("Loading\u2026", TypeRole::ui_sm);
      } else if (!p.next.empty() && !p.loading) {
        right = stop("Show more", key + "/more");
      }
      if (!p.refused.empty() && !p.body["rows"].empty()) {
        // A refused Show more: the space's words beside it, the rows kept above.
        const float gap = right > x ? std::round(16 * s) : 0.0f;
        c.text(p.refused, TypeRole::ui_sm, right + gap, y + std::round((h - lh) / 2),
               std::max(0.0f, x + w - right - gap), Colour::ink_body);
        right += gap + c.width(p.refused, TypeRole::ui_sm);
      }
      if (p.total) {
        std::string digits = std::to_string(static_cast<long long>(*p.total));
        for (std::size_t at = digits.size(); at > 3; at -= 3) {
          digits.insert(at - 3, ",");  // "1,234 in all", as the browser writes it
        }
        const std::string all = digits + " in all";
        c.text(all, TypeRole::ui_sm, right + std::round(16 * s), y + std::round((h - lh) / 2),
               std::max(0.0f, x + w - right - std::round(16 * s)), Colour::ink_mute);
      }
      return paging_foot(p);
    };
    // The header: title, description, actions, the lozenge rule.
    const float name_w = c.text(page.name, TypeRole::display_lg, x0, y, content_w / 2, Colour::ink_hi);
    page_tag(page, x0 + name_w + std::round(12 * s), y + std::round(line_height(TypeRole::display_lg, s) / 2),
             content_w / 2);
    float action_x = x0 + content_w;
    std::string action_asks;  // what an action pressed once asks before it is sent (D410)
    for (std::size_t a = page.actions ? page.actions->size() : 0; a-- > 0;) {
      const protocol::PageAction& act = (*page.actions)[a];
      if (act.state) {
        // A header switch (D256): its label and a switch showing the state the space publishes, or "Not known yet".
        const std::optional<bool> on = header_state(act);
        if (confirming_ == act.id) {
          // Turned on elsewhere, or no longer known: the question goes from sight, though a press already on its way
          // still turns nothing off (D410). Off again, it does not come back (D413).
          const bool off = on && !*on;
          if (off && confirm_gone_) {
            confirming_.clear();
          }
          confirm_gone_ = !off;
        }
        const bool asking = confirming_ == act.id && on && !*on;  // its second press turns it on (D410)
        const std::string words = asking ? "Press again to confirm"
                                  : on   ? act.label
                                         : act.label + "  \u00B7  Not known yet";
        const float knob_w = on ? std::round(40 * s) + 2 * std::round(12 * s) + state_w : 0.0f;
        if (asking) {
          action_asks = *act.confirm;
        }
        // Never narrower than at rest, so that the button beside it does not slide under the pointer (D413).
        const float w = std::max(c.width(words, TypeRole::ui), c.width(act.label, TypeRole::ui)) + std::round(32 * s) +
                        knob_w;
        const Rect button{action_x - w, y + std::round(2 * s), w, std::round(32 * s)};
        const float r = std::round(tokens::radius::control * s);
        c.stroke(button, Colour::edge, std::round(tokens::kGrace.size.edge_width * s), r);
        c.text(words, TypeRole::ui, button.x + std::round(16 * s),
               button.y + std::round((button.h - line_height(TypeRole::ui, s)) / 2), w, on ? Colour::ink_hi : Colour::ink_mute);
        hit(button, Scope::page, focus_index(FocusKind::action, act.id));
        if (on) {  // its state in words between the two (D480)
          const Rect control{button.right() - std::round(16 * s) - std::round(40 * s),
                             button.y + std::round((button.h - 22 * s) / 2), std::round(40 * s), std::round(22 * s)};
          c.toggle(control, *on, s);
          state_word(control, *on, 255);
        }
        if (page_focus(FocusKind::action, act.id)) {
          c.focused(button);
        }
        action_x = button.x - std::round(12 * s);
        continue;
      }
      const bool asking = confirming_ == act.id;
      if (asking) {
        action_asks = act.confirm.value_or(std::string());
      }
      const std::string label = running("action:" + act.id) ? "Working…" : asking ? "Press again to confirm" : act.label;
      // Greyed as an off button while its confirmation waits (D274), and on a greyed page (D188, D501); its words are
      // there at once.
      const std::string greyed = !greyed_words(page.id).empty() ? greyed_words(page.id)
                                                                : idle_words(act);
      const std::uint8_t alpha = (asking && !armed()) || !greyed.empty() ? 128 : 255;
      const float label_w = c.width(label, TypeRole::ui);
      const float w = std::max(label_w, c.width(act.label, TypeRole::ui)) + std::round(32 * s);  // as a switch's (D413)
      const Rect button{action_x - w, y + std::round(2 * s), w, std::round(32 * s)};
      paint_button(button, "action:" + act.id, tone_of_action(act.tone), label, TypeRole::ui, alpha, 0, greyed);
      hit(button, Scope::page, focus_index(FocusKind::action, act.id));
      if (page_focus(FocusKind::action, act.id)) {
        c.focused(button);
      }
      action_x = button.x - std::round(12 * s);
    }
    y += std::round(line_height(TypeRole::display_lg, s) + 4 * s);
    // Its description, wrapped to the page's width (D261).
    const float described = y;
    y += std::max(draw_wrapped(page.description, TypeRole::ui_sm, x0, y, content_w, Colour::ink_mute),
                  std::round(line_height(TypeRole::ui_sm, s)));
    // A header action the space refused: its words under the description, as the browser's notice (D278); and what one
    // pressed once asks, in the same place (D410).
    std::string action_said;
    for (auto at = refusals_.lower_bound("action:"); at != refusals_.end() && at->first.rfind("action:", 0) == 0; ++at) {
      action_said = at->second;
    }
    if (const bool asks = !action_asks.empty(); asks && y - described <= std::round(line_height(TypeRole::ui_sm, s)) &&
                                                c.width(page.description, TypeRole::ui_sm) + std::round(32 * s) +
                                                        c.width(action_asks, TypeRole::ui_sm) <= content_w) {
      draw_asked(action_asks, x0, described, content_w);  // beside the description, so that nothing moves (D412)
    } else if (asks || !action_said.empty()) {
      y += std::round(4 * s);
      y += asks ? draw_asked(action_asks, x0, y, content_w)
                : draw_wrapped(action_said, TypeRole::ui_sm, x0, y, content_w, Colour::rot);
    }
    y += std::round(12 * s);
    c.line(x0, y, content_w, Colour::rule_strong);
    c.diamond(Rect{x0, y - std::round(4 * s), std::round(9 * s), std::round(9 * s)}, Colour::gold_deep);
    y += std::round(20 * s);
    // Its ribbon (D258): the space's words in a band at the top, while the page is open.
    if (page.ribbon && !page.ribbon->empty()) {
      const Rect band{x0, y, content_w, std::round(32 * s)};
      c.fill(band, Colour::rot_fill, std::round(tokens::radius::control * s));
      c.text(*page.ribbon, TypeRole::ui_sm, band.x + std::round(16 * s),
             band.y + std::round((band.h - line_height(TypeRole::ui_sm, s)) / 2), band.w - std::round(32 * s), Colour::ink_hi);
      y += band.h + std::round(12 * s);
    }
    // A page its space has greyed (D188): the space's words over it, whole however long, its controls inert and faint;
    // and a link to the setting behind them, if the space names one, after them where both fit on a line, else under
    // them (D389).
    if (const std::string words = greyed_words(page.id); !words.empty()) {
      const float pad = std::round(16 * s);
      const float inner = content_w - 2 * pad;
      const Setting* behind = greyed_setting(page.id);
      const float link_w = behind != nullptr ? c.width(kOpenSetting, TypeRole::ui_sm) : 0.0f;
      const float words_w = c.width(words, TypeRole::ui);
      const float after = words_w + std::round(24 * s);  // where the link starts, after the words
      const bool under = behind != nullptr && after + link_w > inner;
      const std::size_t lines = wrapped_lines(words, TypeRole::ui, inner);
      const float words_h = lines > 1 ? std::round(line_height(TypeRole::ui, s)) * static_cast<float>(lines)
                                      : line_height(TypeRole::ui, s);
      const float words_box = lines > 1 ? words_h + 2 * std::round(11 * s) : std::round(44 * s);
      const float link_h = std::round(kLeastTarget * s);
      const Rect band{x0, y, content_w, words_box + (under ? link_h : 0.0f)};
      c.fill(band, Colour::ground_3, std::round(tokens::radius::control * s));
      c.fill(Rect{band.x, band.y, std::round(3 * s), band.h}, Colour::ember);
      draw_wrapped(words, TypeRole::ui, band.x + pad, band.y + std::round((words_box - words_h) / 2), inner,
                   Colour::ink_hi);
      if (behind != nullptr) {
        const float link_x = band.x + pad + (under ? 0.0f : std::round(after));
        const float link_top = under ? band.y + words_box - std::round(6 * s) : band.y;
        const float link_box = under ? link_h : band.h;
        const float air = std::round(8 * s);  // the ring's, at its words' sides (D386)
        const Rect link{link_x - air, link_top + std::round((link_box - link_h) / 2), link_w + 2 * air, link_h};
        c.text(kOpenSetting, TypeRole::ui_sm, link_x,
               link_top + std::round((link_box - line_height(TypeRole::ui_sm, s)) / 2), link_w + 1,
               hovered(link) ? Colour::gold_hi : Colour::gold);
        hit(link, Scope::page, focus_index(FocusKind::greyed, behind->key));
        if (page_focus(FocusKind::greyed, behind->key)) {
          c.focused(link);
        }
      }
      y += band.h + std::round(16 * s);
    }
    // Master and detail (D215, D36): the list at the left, in a card of its own; the page's tabs and sections at the
    // right, as the chosen row's detail.
    const protocol::PageMaster* m = master();
    const bool show_detail = m == nullptr || !chosen().empty();
    const float detail_top = y;
    float detail_x = x0;
    float detail_w = content_w;
    float master_bottom = y;
    if (m != nullptr) {
      const float mw = std::round(std::min(content_w * 0.34f, 440 * s));
      const float gap = std::round(24 * s);
      const float mpad = std::round(20 * s);
      detail_x = x0 + mw + gap;
      detail_w = content_w - mw - gap;
      // The list keeps a frame of its own beside the detail (D382): it stays in view while the page scrolls under it,
      // no taller than the page's room, and what is longer scrolls in it, its label and filters above it. A row chosen
      // far down a long list so has its detail beside it.
      const float edge_y = std::round(24 * s);  // the page's own margin, at its top and its foot
      const float stuck = page_area.y + edge_y;
      const float foot_y = page_area.bottom() - edge_y;
      const float list_y = std::max(y, stuck);
      detail_offset_ = std::max(0.0f, y + scroll_ - stuck);
      const std::size_t card_at = out.items.size();
      float my = list_y + std::round(16 * s);
      c.text(m->label, TypeRole::eyebrow, x0 + mpad, my, mw - 2 * mpad, Colour::gold);
      my += std::round(line_height(TypeRole::eyebrow, s) + 8 * s);
      const Bar master_bar = bar_of_master();  // its filter bar (D250), above its rows
      if (master_bar) {
        my = draw_bar(master_bar, x0 + mpad, my, mw - 2 * mpad);
      }
      const Paged* paged = m->page ? paged_of(master_name(*m)) : nullptr;  // rows read a page at a time (D254)
      if (paged != nullptr) {
        my += draw_paging(*paged, master_name(*m), true, x0 + mpad, my, mw - 2 * mpad);
      }
      const auto rows = master_rows();
      std::string first_column;
      std::string second_column;
      if (const Json* body = master_body(); body != nullptr && body->is_object() && body->contains("columns") &&
                                            (*body)["columns"].is_array()) {
        for (const Json& column : (*body)["columns"]) {
          if (column.is_object() && column.contains("id") && column["id"].is_string()) {
            (first_column.empty() ? first_column : second_column) = column["id"].get<std::string>();
            if (!second_column.empty()) {
              break;
            }
          }
        }
      }
      const float row_hm = std::round(14 * s + line_height(TypeRole::ui, s) + line_height(TypeRole::ui_sm, s));
      // Where each row stands down the list, below its group's words where it begins one (1.34, D409).
      const float head_hm = std::round(18 * s + line_height(TypeRole::eyebrow, s));
      std::vector<float> tops(rows.size());
      // As high as its words: a row with nothing to say under its name is one line (D435).
      std::vector<float> highs(rows.size(), row_hm);
      std::vector<std::string> heads(rows.size());
      float down = 0;
      std::string under;  // the words the row before stands under
      for (std::size_t i = 0; i < rows.size(); ++i) {
        if (m->group) {
          if (std::string words = cell_words(*rows[i].second, *m->group); words != under) {
            under = std::move(words);
            heads[i] = under;
            down += under.empty() ? 0.0f : head_hm;
          }
        }
        tops[i] = down;
        if (second_column.empty() || cell_words(*rows[i].second, second_column).empty()) {
          highs[i] = std::round(14 * s + line_height(TypeRole::ui, s));
        }
        down += highs[i];
      }
      const float rows_y = my;
      const float tail = std::round(12 * s);  // the card's own, under its last row
      const float foot_h = paged != nullptr && !rows.empty() ? paging_foot(*paged) : 0.0f;
      const float rows_h = down + foot_h + tail;
      // At least four rows of it, where the page's own height allows them, though the page scrolls for the last.
      const float least_h = std::max(row_hm, std::min(4 * row_hm, foot_y - stuck - (rows_y - list_y)));
      const auto room_from = [&](float top) { return std::max(least_h, foot_y - top - (rows_y - list_y)); };
      // All its rows in sight, the card's own foot alone past the room: it fits.
      const float view_h = rows_h <= room_from(list_y) + tail ? rows_h : room_from(list_y);
      master_over_ = !rows.empty() && rows_h > view_h;
      if (!master_over_) {
        master_scroll_ = 0;
      } else {
        const float most = rows_h - view_h;
        if (master_follow_) {
          // The row focused, or the chosen one while focus is elsewhere, with half a row's sight of the next; one far
          // away comes to the middle. Show more, the list's end.
          std::string wanted = chosen();
          bool end = false;
          if (scope_ == Scope::page && page_focus_ < focus_.size()) {
            const Focus& f = focus_[page_focus_];
            wanted = f.kind == FocusKind::master_row ? f.id.substr(master_name(*m).size() + 1) : wanted;
            end = f.kind == FocusKind::paging && f.id == master_name(*m) + "/more";
          }
          const auto at = std::find_if(rows.begin(), rows.end(), [&](const auto& row) { return row.first == wanted; });
          if (end) {
            master_scroll_ = most;
          } else if (at != rows.end()) {
            const std::size_t index = static_cast<std::size_t>(at - rows.begin());
            const float top = tops[index];
            const float high = highs[index];
            // Half a row more of what comes before and after, or all of its group's words where it is their first.
            const float sight = std::max(0.0f, std::min(std::max(row_hm / 2, heads[index].empty() ? 0.0f : head_hm),
                                                        (view_h - high) / 2));
            if (top + high < master_scroll_ || top > master_scroll_ + view_h) {
              master_scroll_ = top - (view_h - high) / 2;
            } else {
              master_scroll_ = std::min(master_scroll_, top - sight);
              master_scroll_ = std::max(master_scroll_, top + high + sight - view_h);
            }
          }
        }
        master_scroll_ = std::round(std::clamp(master_scroll_, 0.0f, most));
        out.clips.push_back(Rect{x0, rows_y, mw, view_h});
        c.clip = static_cast<std::uint16_t>(out.clips.size() - 1);
        my = rows_y - master_scroll_;
      }
      const float rows_top = my;
      my += down;
      for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto& [key, row] = rows[i];
        const std::string id = master_name(*m) + "/" + key;
        const Rect r{x0 + std::round(8 * s), rows_top + tops[i], mw - std::round(16 * s), highs[i]};
        if (const float head_y = r.y - head_hm;
            !heads[i].empty() && (!master_over_ || (r.y > rows_y && head_y < rows_y + view_h))) {
          c.text(heads[i], TypeRole::eyebrow, r.x + std::round(12 * s), head_y + std::round(12 * s),
                 r.w - std::round(24 * s), Colour::ink_faint);
        }
        if (master_over_ && (r.bottom() <= rows_y || r.y >= rows_y + view_h)) {
          continue;  // out of the frame's sight: nothing drawn, nothing to press
        }
        const bool chosen_row = key == chosen();
        if (chosen_row) {
          c.fill(r, Colour::tint_select);
          c.fill(Rect{r.x, r.y, std::round(2 * s), r.h}, Colour::gold);
        }
        if (hovered(r)) {
          c.fill(r, Colour::tint_over);
        }
        const std::string label = first_column.empty() ? key : cell_words(*row, first_column);
        c.text(label, TypeRole::ui, r.x + std::round(12 * s), r.y + std::round(7 * s), r.w - std::round(24 * s),
               chosen_row ? Colour::gold_hi : Colour::ink_hi);
        if (!second_column.empty()) {
          c.summary(cell_words(*row, second_column), TypeRole::ui_sm, r.x + std::round(12 * s),
                    r.y + std::round(7 * s) + line_height(TypeRole::ui, s), r.w - std::round(24 * s), Colour::ink_mute);
        }
        hit(r, Scope::page, focus_index(FocusKind::master_row, id));
        if (page_focus(FocusKind::master_row, id)) {
          c.focused(clipped(r));
        }
      }
      if (paged != nullptr && !rows.empty()) {
        my += draw_paging(*paged, master_name(*m), false, x0 + mpad, my, mw - 2 * mpad);  // Show more (D254)
      }
      if (master_over_) {
        // Where the frame is in the list, at its right edge.
        const float lane = std::round(16 * s);
        draw_scroll(master_bar_, Held::master, Rect{x0 + mw - lane, rows_y, lane, view_h},
                    rows_y + std::round(4 * s), view_h - std::round(8 * s), view_h, rows_h, master_scroll_);
        c.clip = 1;
        my = rows_y + view_h - tail;
      }
      if (rows.empty() && (!master_bar || m->page)) {
        // Its own words once its topic has spoken (D186), nothing else until then (invariant 2); a list read a page at
        // a time says "Loading…" while it asks, or the space's words for a refusal (D254).
        const bool published = master_body() != nullptr;
        const bool refused = paged != nullptr && !paged->refused.empty();
        const std::string words = refused ? paged->refused
                                  : m->page && (paged == nullptr || paged->loading || !paged->answered)
                                      ? std::string("Loading\u2026")
                                  : published && m->empty ? *m->empty
                                  : list_due_ != 0        ? std::string()  // on its way (D431)
                                                          : std::string("Nothing to show.");
        c.text(words, TypeRole::ui_sm, x0 + mpad, my + std::round(4 * s), mw - 2 * mpad,
               refused ? Colour::ink_body : Colour::ink_mute);
        my += std::round(line_height(TypeRole::ui_sm, s) + 12 * s);
      }
      my += tail;
      master_frame_ = Rect{x0, list_y, mw, my - list_y};
      Item ground;
      ground.shape = Shape::fill;
      ground.colour = Colour::ground_2;
      ground.clip = 1;
      ground.rect = master_frame_;
      ground.radius = std::round(tokens::radius::card * s);
      Item border = ground;
      border.shape = Shape::stroke;
      border.colour = Colour::rule;
      border.width = std::max(1.0f, std::round(s));
      out.insert(card_at, {ground, border});
      // The page's length by it: as it stands at the page's top, whatever the scroll.
      const float at_top = y + scroll_;
      const float whole_h = rows_y - list_y + rows_h;
      const float framed_h = rows_y - list_y + room_from(at_top);
      master_bottom = y + (rows.empty() ? master_frame_.h + std::round(16 * s)
                           : whole_h > framed_h + tail ? framed_h : whole_h + std::round(16 * s));
    }
    {
    // The detail's column (D215): on a page with a master list, every block below is laid out in it.
    float x0 = detail_x;  // the page's body; a section in columns has its side of it (D426)
    float content_w = detail_w;
    y = detail_top;
    if (!show_detail && list_due_ == 0) {
      // No row chosen yet: the list's own words for it, in a card where the detail goes.
      const Rect card{x0, y, content_w, std::round(72 * s)};
      c.fill(card, Colour::ground_2, std::round(tokens::radius::card * s));
      c.stroke(card, Colour::rule, std::max(1.0f, std::round(s)), std::round(tokens::radius::card * s));
      c.text(m->none ? *m->none : std::string("Choose one in the list."), TypeRole::ui, x0 + std::round(20 * s),
             y + std::round((card.h - line_height(TypeRole::ui, s)) / 2), content_w - std::round(40 * s),
             Colour::ink_mute);
      y += card.h + std::round(16 * s);
    }
    // A flow's steps (D278): a strip of numbered names that takes no focus, the step shown in gold, each one done
    // checked; "Step 3 of 8 · Its name" where the strip would not fit.
    if (show_detail && page.flow && page.tabs && !page.tabs->empty()) {
      const std::size_t steps = page.tabs->size();
      const Json* state = nullptr;
      if (const auto at = topics_.find(page.flow->topic); at != topics_.end() && at->second.is_object()) {
        state = &at->second;
      }
      const auto done = [&](const std::string& id) {
        if (state == nullptr || !state->contains("done") || !(*state)["done"].is_array()) {
          return false;
        }
        for (const Json& d : (*state)["done"]) {
          if (d.is_string() && d.get_ref<const std::string&>() == id) {
            return true;
          }
        }
        return false;
      };
      const float mark = std::round(22 * s);
      const float lh = line_height(TypeRole::tab, s);
      const float gap = std::round(8 * s);
      const float between = std::round(24 * s);
      float whole = 0;
      for (std::size_t t = 0; t < steps; ++t) {
        whole += mark + gap + c.width((*page.tabs)[t].name, TypeRole::tab) + (t + 1 < steps ? between : 0.0f);
      }
      const float my = y + std::round((lh - mark) / 2);
      if (whole <= content_w) {
        float tx = x0;
        for (std::size_t t = 0; t < steps; ++t) {
          const protocol::PageTab& tab = (*page.tabs)[t];
          const bool now = t == tab_;
          const bool was = !now && done(tab.id);
          const Rect ring{tx, my, mark, mark};
          if (now) {
            c.circle(ring, Colour::gold);
          } else {
            c.stroke(ring, was ? Colour::gold_deep : Colour::edge, std::max(1.0f, std::round(1.5f * s)), mark / 2);
          }
          if (was) {
            // A check, of two strokes joined (the segment shape, D277).
            const float k = mark / 18.0f;
            c.segment(tx + 5 * k, my + 9.5f * k, tx + 8 * k, my + 12.5f * k, Colour::gold, 1.5f * k);
            c.segment(tx + 8 * k, my + 12.5f * k, tx + 13 * k, my + 6 * k, Colour::gold, 1.5f * k, 255, true);
          } else {
            const std::string number = std::to_string(t + 1);
            const float nw = c.width(number, TypeRole::ui_sm);
            c.text(number, TypeRole::ui_sm, tx + std::round((mark - nw) / 2),
                   my + std::round((mark - line_height(TypeRole::ui_sm, s)) / 2), nw + 1,
                   now ? Colour::on_gold : Colour::ink_faint);
          }
          const float nx = tx + mark + gap;
          const float w = c.width(tab.name, TypeRole::tab);
          c.text(tab.name, TypeRole::tab, nx, y, w + 1, now ? Colour::gold_hi : was ? Colour::ink_mute : Colour::ink_faint);
          if (now) {
            c.fill(Rect{nx, y + lh + std::round(6 * s), w, std::round(2 * s)}, Colour::gold);
          }
          tx = nx + w + between;
        }
      } else {
        const std::string words = "Step " + std::to_string(tab_ + 1) + " of " + std::to_string(steps) + "  \u00B7  " +
                                  (*page.tabs)[std::min(tab_, steps - 1)].name;
        const float w = std::min(c.width(words, TypeRole::tab), content_w);
        c.text(words, TypeRole::tab, x0, y, content_w, Colour::gold_hi);
        c.fill(Rect{x0, y + lh + std::round(6 * s), w, std::round(2 * s)}, Colour::gold);
      }
      y += std::round(lh + 9 * s);
      c.line(x0, y, content_w, Colour::rule);
      y += std::round(20 * s);
    }
    // Tabs.
    if (show_detail && tabbed()) {
      float tx = x0;
      for (std::size_t t = 0; t < page.tabs->size(); ++t) {
        if (!tab_shows(t)) {
          continue;  // nothing is said of a tab that is not there (D432)
        }
        const protocol::PageTab& tab = (*page.tabs)[t];
        const bool active = t == tab_;
        const float w = c.width(tab.name, TypeRole::tab);
        c.text(tab.name, TypeRole::tab, tx, y, w + 1, active ? Colour::gold_hi : Colour::ink_mute);
        const float under = y + line_height(TypeRole::tab, s) + std::round(6 * s);
        if (active) {
          c.fill(Rect{tx, under, w, std::round(2 * s)}, Colour::gold);
        }
        hit(Rect{tx, y, w, under + std::round(2 * s) - y}, Scope::page, focus_index(FocusKind::tab, tab.id));
        if (page_focus(FocusKind::tab, tab.id)) {
          c.focused(aired(Rect{tx, y, w, under + std::round(2 * s) - y}));
        }
        tx += w + std::round(24 * s);
      }
      y += std::round(line_height(TypeRole::tab, s) + 9 * s);
      c.line(x0, y, content_w, Colour::rule);
      y += std::round(20 * s);
    }
    // ---- A map's layers (D312): over its relief, through its camera; then its legend and its timeline. A layer's
    // tones are the map tokens (invariant 13); every item is one its space published (invariant 2).
    const auto tone_colour = [](protocol::MapTone tone) {
      switch (tone) {
        case protocol::MapTone::mark: return Colour::map_mark;
        case protocol::MapTone::thread: return Colour::map_thread;
        case protocol::MapTone::area: return Colour::map_area;
        case protocol::MapTone::label: return Colour::map_label;
      }
      return Colour::map_mark;
    };
    const auto label_role = [](MapItemSize size) {
      return size == MapItemSize::little ? TypeRole::ui_sm : size == MapItemSize::large ? TypeRole::title : TypeRole::ui;
    };
    const auto draw_map_layers = [&](const std::string& id, const ReliefField& field, const Orbit& orbit, Rect frame) {
      const protocol::MapInfo* info = map_info(id);
      if (info == nullptr || !info->layers || info->levels.empty() || info->levels.front().tiles.size() != 2) {
        return;
      }
      MapLayerState& st = map_layer_state_[id];
      if (moving_map_ != id) {
        st.walking = false;  // the walk is a moving map's (proposal 0018 §4)
      }
      st.drawn = map_layers_of(*info, st);
      const auto& grid = info->levels.front().tiles;
      const float per_x = field.metres_w / (static_cast<float>(grid[0]) * 256.0f);
      const float per_y = field.metres_h / (static_cast<float>(grid[1]) * 256.0f);
      const double time = st.time < 0 ? std::numeric_limits<double>::infinity() : st.time;
      const bool sprites = c.fonts.map_sprites != nullptr && c.fonts.map_sprites->texture != 0;  // D313
      // The glow's level (D314): the setting the map's `glow` names, full, soft (half its alpha) or off (none, at the
      // walk too); full without one. The walk's focus ring stays whatever the level.
      const protocol::Json& level = info->glow ? value(*info->glow) : protocol::Json();
      const std::uint8_t glow = level == "off" ? 0 : level == "soft" ? 128 : 255;
      place_map_layers(st.drawn, relief_projection(field, orbit, frame), per_x, per_y, time, s,
                       [&](std::string_view t, MapItemSize size) { return c.width(t, label_role(size)); },
                       kMapLayerVertices - (sprites ? 0 : kMapWalkVertices), st.placement, sprites);
      const MapPlacement& pl = st.placement;
      std::vector<MapScreenPoint> pts;
      for (std::size_t i = 0; i < pl.placed.size(); ++i) {
        const MapPlaced& p = pl.placed[i];
        const MapLayerDrawn& layer = st.drawn[p.layer];
        const MapItem& item = layer.items[p.item];
        const Colour tone = tone_colour(layer.tone);
        const bool walked = st.walking && st.walk == layer.id + "/" + item.id;
        pts.assign(pl.points.begin() + p.first, pl.points.begin() + p.first + p.count);
        if (layer.kind == protocol::MapLayerKind::areas) {
          Rect bounds{pts.front().x, pts.front().y, 0, 0};
          float x1 = bounds.x;
          float y1 = bounds.y;
          for (const MapScreenPoint& q : pts) {
            bounds.x = std::min(bounds.x, q.x);
            bounds.y = std::min(bounds.y, q.y);
            x1 = std::max(x1, q.x);
            y1 = std::max(y1, q.y);
          }
          bounds.w = std::max(1.0f, x1 - bounds.x);
          bounds.h = std::max(1.0f, y1 - bounds.y);
          const bool own = layer.tone == protocol::MapTone::area;
          // Its triangles as its item found them when read (D317), its corners being placed one for one.
          const bool found = !item.triangles.empty() && pts.size() == item.points.size();
          c.polygon(pts, found ? item.triangles : map_triangulate(pts), bounds, own ? Colour::map_area_fill : tone,
                    own ? 255 : 51);
          // Its outline, every area's, as one stroke round its corners and back to the first (D318).
          pts.push_back(pts.front());
          c.polyline(pts.data(), static_cast<std::uint32_t>(pts.size()), std::max(1.0f, (walked ? 2.5f : 1.5f) * s),
                     tone, 255, false);
        } else if (layer.kind == protocol::MapLayerKind::lines) {
          // One stroke through its runs on the frame (D316), its still glow under it at the map's level (G22 (a),
          // D314), as the browser's; a trail's older points fainter (D89).
          const auto n = static_cast<std::uint32_t>(pts.size());
          if (glow > 0) {
            c.polyline(pts.data(), n, std::round((walked ? 9 : 6) * s), Colour::map_glow, glow, false);
          }
          c.polyline(pts.data(), n, std::round((walked ? 4 : 3) * s), tone, 255, item.fade);
        } else if (layer.kind == protocol::MapLayerKind::marks) {
          const float x = p.anchor.x;
          const float yy = p.anchor.y;
          const auto radius = [&](MapDisc d) { return map_disc_radius(d, item.size, s); };
          const MapSprites* sprites = c.fonts.map_sprites;
          if (sprites != nullptr && sprites->texture != 0) {
            // Every mark its still glow, brighter at focus, and its line icon: quads of the atlas (D313).
            const auto& discs = sprites->discs[static_cast<std::size_t>(item.size)];
            const auto put = [&](MapDisc d, Colour colour, std::uint8_t alpha = 255) {
              c.sprite(discs[static_cast<std::size_t>(d)], sprites->texture, x, yy, radius(d), colour, alpha);
            };
            if (glow > 0) {
              put(walked ? MapDisc::glow_lit : MapDisc::glow, Colour::map_glow, glow);
            }
            if (st.fresh && item.fresh) {
              put(MapDisc::fresh, Colour::gold_hi);  // new since last opened (D310): a ring until first moved
            }
            put(MapDisc::tone, tone);
            put(MapDisc::halo, Colour::map_halo);
            const auto icon = layer.icon ? static_cast<std::size_t>(*layer.icon) : kMapIcons;
            if (icon < kMapIcons) {
              c.sprite(sprites->icons[static_cast<std::size_t>(item.size)][icon], sprites->texture, x, yy,
                       map_icon_side(item.size, s) / 2, tone);
            } else {
              put(MapDisc::dot, tone);
            }
          } else {
            const auto disc = [&](MapDisc d, Colour colour, std::uint8_t alpha = 255) {
              const float rr = radius(d);
              c.circle(Rect{x - rr, yy - rr, 2 * rr, 2 * rr}, colour, alpha);
            };
            if (walked && glow > 0) {
              disc(MapDisc::glow_lit, Colour::map_glow, glow);  // its still glow, brighter at focus (G22 (a))
            }
            if (st.fresh && item.fresh) {
              disc(MapDisc::fresh, Colour::gold_hi);  // new since last opened (D310): a ring until first moved
            }
            disc(MapDisc::tone, tone);
            disc(MapDisc::halo, Colour::map_halo);
            if (layer.icon && walked) {
              // Its line icon as strokes, the walk's item's alone where the atlas holds no sprites (D312).
              const float size = map_icon_side(item.size, s);
              c.icon(*layer.icon, x - size / 2, yy - size / 2, size, tone);
            } else {
              disc(MapDisc::dot, tone);
            }
          }
          if (p.labelled) {
            c.fill(p.box, Colour::map_halo);
            c.text(item.text, TypeRole::ui_sm, p.box.x + std::round(4 * s), p.box.y + std::round(2 * s), p.box.w,
                   tone);
          }
        } else {
          c.fill(p.box, Colour::map_halo);
          c.text(item.text, label_role(item.size), p.box.x + std::round(4 * s), p.box.y + std::round(2 * s), p.box.w,
                 tone);
        }
        if (walked) {
          // The walk's item (proposal 0018 §4): the focus ring's gold about it.
          const float width = std::max(1.0f, std::round(2 * s));
          if (layer.kind == protocol::MapLayerKind::labels) {
            const float g = std::round(2 * s);
            c.stroke(Rect{p.box.x - g, p.box.y - g, p.box.w + 2 * g, p.box.h + 2 * g}, Colour::gold_hi, width);
          } else {
            const float rr = layer.kind == protocol::MapLayerKind::marks ? map_mark_radius(item.size, s) + 5 * s
                                                                         : std::round(10 * s);
            c.stroke(Rect{p.anchor.x - rr, p.anchor.y - rr, 2 * rr, 2 * rr}, Colour::gold_hi, width, rr);
          }
        }
      }
    };
    // The walk's item in words, as the browser's status line says it: its layer's name and its tip (or its words).
    const auto map_walk_words = [](const MapLayerState& st) -> std::string {
      for (const MapPlaced& p : st.placement.placed) {
        const MapLayerDrawn& layer = st.drawn[p.layer];
        const MapItem& item = layer.items[p.item];
        if (layer.id + "/" + item.id == st.walk) {
          const std::string& words = !item.tip.empty() ? item.tip : item.text;
          return words.empty() ? layer.name : layer.name + ": " + words;
        }
      }
      return "Nothing on the map here.";
    };
    // The legend (one entry a published layer, in the page data's order) and the timeline, under the status line.
    const auto draw_map_legend = [&](const std::string& id, float x, float top, float w) {
      const protocol::MapInfo* info = map_info(id);
      if (info == nullptr || !info->layers) {
        return top;
      }
      MapLayerState& st = map_layer_state_[id];
      float y_at = top;
      float lx = x;
      const float h = std::round((pad_mode_ ? 44.0f : 32.0f) * s);
      const float gap = std::round(8 * s);
      const float sw = std::round(14 * s);
      bool any = false;
      for (const protocol::MapLayer& layer : *info->layers) {
        if (topics_.find(layer.topic) == topics_.end()) {
          continue;  // unpublished: no entry (invariant 2)
        }
        any = true;
        const float ew = std::round(12 * s) + sw + gap + c.width(layer.name, TypeRole::ui_sm) + std::round(12 * s);
        if (lx > x && lx + ew > x + w) {
          lx = x;
          y_at += h + gap;
        }
        const Rect r{lx, y_at, std::min(ew, w), h};
        const bool on = st.hidden.count(layer.id) == 0;
        const Colour tone = tone_colour(layer.tone.value_or(default_tone(layer.kind)));
        c.fill(r, on ? Colour::ground_2 : Colour::ground_1, std::round(2 * s));
        c.stroke(r, Colour::edge, std::max(1.0f, std::round(s)), std::round(2 * s));
        const Rect swatch{r.x + std::round(12 * s), r.y + (h - sw) / 2, sw, sw};
        if (layer.kind == protocol::MapLayerKind::lines) {
          c.fill(Rect{swatch.x, swatch.y + sw / 2 - 2 * s, sw, std::round(4 * s)}, tone, 2 * s, on ? 255 : 115);
        } else {
          c.circle(swatch, tone, on ? 255 : 115);
          c.circle(Rect{swatch.x + 2 * s, swatch.y + 2 * s, sw - 4 * s, sw - 4 * s}, Colour::map_halo);
        }
        c.text(layer.name, TypeRole::ui_sm, swatch.right() + gap, r.y + (h - line_height(TypeRole::ui_sm, s)) / 2,
               r.right() - swatch.right() - gap, on ? Colour::ink_body : Colour::ink_faint);
        const std::string stop = id + "/" + layer.id;
        hit(r, Scope::page, focus_index(FocusKind::map_layer, stop));
        if (page_focus(FocusKind::map_layer, stop)) {
          c.focused(r);
        }
        lx += r.w + gap;
      }
      if (any) {
        y_at += h + std::round(10 * s);
      }
      if (st.timed) {
        // The timeline (D309): "Up to", its track from the earliest time to now, and how far into play it is.
        const double end = st.last;
        const double at = st.time < 0 ? end : std::min(st.time, end);
        const std::string label = "Up to";
        const std::string said = st.time < 0 || at >= end ? std::string("Now") : play_words(at);
        const float lw = c.width(label, TypeRole::ui_sm);
        const float ww = c.width("88 h 88 min of play", TypeRole::ui_sm);
        const float th = line_height(TypeRole::ui_sm, s);
        c.text(label, TypeRole::ui_sm, x, y_at + (h - th) / 2, lw + 1, Colour::ink_mute);
        const float knob = std::round(14 * s);  // half of it past each end of the track, clear of the words there (D399)
        const Rect track{x + lw + gap + knob / 2, y_at, std::max(40 * s, w - lw - ww - 3 * gap - knob), h};
        const float k = end > st.first ? static_cast<float>((at - st.first) / (end - st.first)) : 1.0f;
        const float bar = std::round(4 * s);
        c.fill(Rect{track.x, track.y + (h - bar) / 2, track.w, bar}, Colour::ground_well, bar / 2);
        c.fill(Rect{track.x, track.y + (h - bar) / 2, track.w * k, bar}, Colour::gold, bar / 2);
        c.circle(Rect{track.x + track.w * k - knob / 2, track.y + (h - knob) / 2, knob, knob}, Colour::gold_hi);
        c.text(said, TypeRole::ui_sm, track.right() + knob / 2 + gap, y_at + (h - th) / 2, ww + gap, Colour::ink_mute);
        hit(track, Scope::page, focus_index(FocusKind::map_time, id));
        if (page_focus(FocusKind::map_time, id)) {
          c.focused(track);
        }
        y_at += h + std::round(10 * s);
      }
      return y_at;
    };

    // A graph (D362), as the browser draws it (proposal 0020 §2.5), from sprites of the shared atlas and lines: a field
    // of light behind, a floor of rings with the axis's ticks and the bodies' shadows, links as lines of light, threads
    // in gold, bodies lit from the upper left with a rim, a glow and the kind's icon engraved, still motes, fog with
    // distance, and labels on plates; the plain look (ui.menu.graphs) flat discs and lines. Within its share of the
    // page's vertices (graph_plan); nothing moves on its own (invariant 14).
    const auto draw_graph = [&](const std::string& id, const protocol::GraphInfo& info, GraphState& st, float x,
                                float top, float w) {
      const float fh = std::round(std::max(160 * s, std::min(w * 0.62f, H * 0.6f)));
      const Rect frame{x, top + std::round(8 * s), w, fh};
      st.frame = frame;
      const GraphExtent extent{static_cast<float>(st.layout.length), static_cast<float>(st.layout.radius)};
      graph_shown(info, st);
      if (!st.placed) {
        st.orbit = graph_whole(st);
        st.placed = true;
      }
      const GraphProjection proj = graph_projection(st.orbit, extent, frame);
      graph_on_screen(proj, st.layout, st.at);
      const MapSprites* sprites = c.fonts.map_sprites;
      const bool baked = sprites != nullptr && sprites->texture != 0;
      const bool full = !plain_graphs_ && baked;
      std::vector<std::uint32_t> characters;  // the shown labels', which count in the graph's share (D376)
      for (std::size_t i = 0; i < st.layout.nodes.size(); ++i) {
        if (i >= st.shown.size() || st.shown[i]) {
          const std::string& label = st.body.nodes[st.node_of[i]].label;
          characters.push_back(static_cast<std::uint32_t>(std::count_if(
              label.begin(), label.end(), [](char b) { return (static_cast<unsigned char>(b) & 0xC0) != 0x80; })));
        }
      }
      graph_plan(st.at, st.shown, st.links, st.focus, graph_share(characters), st.plan, std::max(2.0f, 3 * s),
                 baked ? GraphCosts{} : kGraphShapeCosts);
      c.fill(frame, Colour::graph_ground);
      const Rect& outer = out.clips[c.clip];
      const float cx0 = std::max(frame.x, outer.x);
      const float cy0 = std::max(frame.y, outer.y);
      const float cx1 = std::min(frame.right(), outer.right());
      const float cy1 = std::min(frame.bottom(), outer.bottom());
      const std::uint16_t page_clip = c.clip;
      if (cx1 > cx0 && cy1 > cy0 && out.clips.size() < 0xFFFF) {
        out.clips.push_back(Rect{cx0, cy0, cx1 - cx0, cy1 - cy0});
        c.clip = static_cast<std::uint16_t>(out.clips.size() - 1);
      }
      const float R = extent.radius;
      const float L = extent.length;
      const float fog_near = st.orbit.distance - (R + 2);
      const float fog_far = st.orbit.distance + (R + 2) * 3 + L / 2;
      const auto clear_of_fog = [&](float depth) {
        const float k = std::clamp((depth - fog_near) / std::max(fog_far - fog_near, 1e-3f), 0.0f, 1.0f) * 0.82f;
        return 1 - k;
      };
      const auto alpha_of = [](float a) { return static_cast<std::uint8_t>(std::clamp(a, 0.0f, 255.0f)); };
      // Outside the chain the player framed, things fall back (proposal 0021 §2.5), as the browser's dim.
      const auto back_of = [&](std::size_t i) {
        return !st.framed.empty() && st.body.nodes[st.node_of[i]].chain != st.framed ? 0.35f : 1.0f;
      };
      const auto tone_of = [](std::size_t k) {
        return static_cast<Colour>(static_cast<int>(Colour::graph_tone_1) + static_cast<int>(k % 6));
      };
      const float mid_x = frame.x + frame.w / 2;
      const float mid_y = frame.y + frame.h / 2;
      // The field of light behind it all.
      if (full) {
        c.sprite(sprites->orbs[1][static_cast<std::size_t>(GraphOrb::glow)], sprites->texture, mid_x,
                 mid_y - frame.h * 0.08f, frame.w * 0.55f, Colour::graph_field);
      }
      // The floor: six rings, the axis and its ticks, under the graph; a run starts again past a point behind the eye.
      const float floor_y = -(R + 1.6f);
      const float hx = L / 2 + R * 2.6f + 4;
      const float hz = R * 2.6f + 4;
      MapScreenPoint ring[41];
      for (int k = 1; k <= 6; ++k) {
        const float rr = static_cast<float>(k) / 7;
        const float t = std::clamp((rr - 0.55f) / 0.45f, 0.0f, 1.0f);
        const float edge = 1 - t * t * (3 - 2 * t);
        std::uint32_t n = 0;
        bool lift = false;
        for (int i = 0; i <= 40; ++i) {
          const float a = static_cast<float>(i) * 6.28318531f / 40;
          const GraphProjection::Point p = proj.project(hx * rr * std::cos(a), floor_y, hz * rr * std::sin(a));
          if (!p.front) {
            lift = true;
            continue;
          }
          ring[n++] = MapScreenPoint{p.x, p.y, lift && n > 0};
          lift = false;
        }
        c.polyline(ring, n, std::max(1.0f, std::round(s)), Colour::graph_floor, alpha_of(200 * edge), false);
      }
      const std::vector<GraphTick> ticks = graph_axis_ticks(st.layout.axis, 8);
      {
        const GraphProjection::Point a = proj.project(-hx * 0.9f, floor_y, 0);
        const GraphProjection::Point b = proj.project(hx * 0.9f, floor_y, 0);
        if (a.front && b.front) {
          const MapScreenPoint axis[2] = {{a.x, a.y, false}, {b.x, b.y, false}};
          c.polyline(axis, 2, std::max(1.0f, std::round(1.5f * s)), Colour::graph_floor, 230, false);
        }
        for (const GraphTick& t : ticks) {
          const GraphProjection::Point p = proj.project(static_cast<float>(t.x), floor_y, -1.2f);
          const GraphProjection::Point q = proj.project(static_cast<float>(t.x), floor_y, 1.2f);
          if (p.front && q.front) {
            const MapScreenPoint tick[2] = {{p.x, p.y, false}, {q.x, q.y, false}};
            c.polyline(tick, 2, std::max(1.0f, std::round(s)), Colour::graph_floor, 230, false);
          }
        }
      }
      // Still motes of light, at places a hash gives, the same every time.
      if (full) {
        const auto hash = [](std::uint32_t i, std::uint32_t salt) {
          std::uint32_t h = i * 374761393u + salt * 668265263u;
          h = (h ^ (h >> 13)) * 1274126177u;
          h ^= h >> 16;
          return static_cast<float>(h) / 4294967296.0f;
        };
        const float mx = L / 2 + R * 3 + 6;
        const float my = R * 2.4f + 4;
        const float mz = R * 3.5f + 6;
        for (std::uint32_t i = 0; i < 40; ++i) {
          const GraphProjection::Point p =
              proj.project((hash(i, 1) * 2 - 1) * mx, (hash(i, 2) * 2 - 1) * my, (hash(i, 3) * 2 - 1) * mz);
          if (p.front) {
            const float size = std::clamp((1.2f + hash(i, 4) * 2.4f) * proj.focal / p.depth * 0.04f, 1.0f, 4.5f) * s;
            c.sprite(sprites->orbs[0][static_cast<std::size_t>(GraphOrb::glow)], sprites->texture, p.x, p.y, size,
                     Colour::graph_mote, alpha_of(150 * clear_of_fog(p.depth)));
          }
        }
      }
      // The bodies' shadows on the floor, softer the higher the body.
      if (full) {
        for (const std::size_t i : st.plan.order) {
          const GraphPlaced& n = st.layout.nodes[i];
          const GraphProjection::Point p = proj.project(static_cast<float>(n.x), floor_y, static_cast<float>(n.z));
          if (p.front && st.plan.node[i] == GraphLook::whole) {
            const float height = static_cast<float>(n.y) - floor_y;
            const float r = kGraphNodeRadius * static_cast<float>(n.size) * proj.focal / p.depth * (1.3f + height * 0.1f);
            c.sprite(sprites->orbs[r > 14 * s ? 1 : 0][static_cast<std::size_t>(GraphOrb::glow)], sprites->texture,
                     p.x, p.y, r * 2, Colour::shadow, alpha_of(150 / (1 + height * 0.25f)));
          }
        }
      }
      // The links: a glow and a core of light, threads in gold; the focus's full, the thread full while none is focused,
      // and the rest faint, so that a dense web of people's links stays a quiet ground (D366, the browser's linkAlpha).
      // Each thread one line through its drawn nodes in order, in its fog (D367); the focus's links over it.
      if (!st.plan.thread.empty()) {
        const float dim = st.focus < 0 ? 1.0f : 0.35f;
        std::vector<MapScreenPoint> line(st.plan.thread.size());
        std::vector<float> shade(st.plan.thread.size());
        for (std::size_t j = 0; j < st.plan.thread.size(); ++j) {
          const GraphOnScreen& p = st.at[st.plan.thread[j]];
          line[j] = MapScreenPoint{p.x, p.y, st.plan.thread_lift[j] != 0};
          shade[j] = (full ? clear_of_fog(p.depth) : 1.0f) * back_of(st.plan.thread[j]);
        }
        const auto n = static_cast<std::uint32_t>(line.size());
        if (!full) {
          c.polyline(line.data(), n, std::round(2.5f * s * 2) / 2, Colour::graph_tone_1, alpha_of(255 * dim), false,
                     shade.data());
        } else {
          if (st.plan.thread_glow) {
            c.polyline(line.data(), n, 7.0f * s, Colour::gold, alpha_of(60 * dim), false, shade.data());
          }
          c.polyline(line.data(), n, 2.4f * s, Colour::gold_hi, alpha_of(215 * dim), false, shade.data());
        }
      }
      for (std::size_t k = 0; k < st.links.size(); ++k) {
        const std::uint8_t look = st.plan.link[k];
        if (look == 0) {
          continue;
        }
        const GraphLinkAt& l = st.links[k];
        const GraphOnScreen& a = st.at[st.plan.as[l.a]];
        const GraphOnScreen& b = st.at[st.plan.as[l.b]];
        const bool lit = st.focus >= 0 && (static_cast<int>(l.a) == st.focus || static_cast<int>(l.b) == st.focus);
        const float dim = (lit || (l.thread && st.focus < 0) ? 1.0f : 0.35f) * std::min(back_of(l.a), back_of(l.b));
        const float clear = clear_of_fog((a.depth + b.depth) / 2);
        const MapScreenPoint line[2] = {{a.x, a.y, false}, {b.x, b.y, false}};
        if (!full) {
          c.polyline(line, 2, std::round((l.thread ? 2.5f : 1.25f) * s * 2) / 2,
                     l.thread ? Colour::graph_tone_1 : Colour::graph_link, alpha_of(255 * dim), false);
          continue;
        }
        if (look == 2) {
          c.polyline(line, 2, (l.thread ? 7.0f : 5.0f) * s, l.thread ? Colour::gold : Colour::graph_glow,
                     alpha_of((lit ? 110 : 60) * dim * clear), false);
        }
        c.polyline(line, 2, (l.thread ? 2.4f : 1.5f) * s, l.thread ? Colour::gold_hi : Colour::graph_link,
                   alpha_of((lit ? 255 : 215) * dim * clear), false);
      }
      // A node's picture in the host's batch (G47, D371): its part of the texture, or none.
      const auto pictures = graph_pictures_.find(id);
      const GraphPictures* batch = !plain_graphs_ && pictures != graph_pictures_.end() && pictures->second.texture != 0
                                       ? &pictures->second
                                       : nullptr;  // drawn plain, no faces (D362)
      const auto face_of = [&](std::size_t i) -> const Rect* {
        if (batch == nullptr) {
          return nullptr;
        }
        const std::string& key = st.body.nodes[st.node_of[i]].image;
        const auto cell = key.empty() ? batch->cells.end() : batch->cells.find(key);
        return cell == batch->cells.end() ? nullptr : &cell->second;
      };
      // The bodies, the farthest first.
      for (const std::size_t i : st.plan.order) {
        const GraphOnScreen& p = st.at[i];
        const float r = std::max(p.r, 3 * s);
        const Colour tone = tone_of(st.kind_of[i]);
        const bool focused = static_cast<int>(i) == st.focus;
        const float clear = clear_of_fog(p.depth) * back_of(i);
        const protocol::Icon icon = info.kinds[st.kind_of[i]].icon;
        if (full) {
          const std::size_t size = r > 14 * s ? 1 : 0;
          const auto& orb = sprites->orbs[size];
          const auto sprite = [&](GraphOrb which, float extent, Colour colour, float alpha) {
            c.sprite(orb[static_cast<std::size_t>(which)], sprites->texture, p.x, p.y, extent, colour, alpha_of(alpha));
          };
          if (st.plan.node[i] == GraphLook::whole) {
            sprite(GraphOrb::glow, r * (focused ? 2.6f : 2.0f), tone, (focused ? 150 : 85) * clear);
            sprite(GraphOrb::body, r, Colour::graph_ground, 255);
            sprite(GraphOrb::body, r, tone, 105 * clear + 20);
            sprite(GraphOrb::lit, r, tone, 255 * clear);
            sprite(GraphOrb::rim, r, Colour::graph_fill, 210 * clear);
            if (const Rect* cell = r >= 5 * s ? face_of(i) : nullptr; cell != nullptr) {
              // Its picture for a face, cut to a disc inside its rim, the body's gloss over it (proposal 0021 §3.7).
              const float fr = r * 0.78f;
              c.image(Rect{p.x - fr, p.y - fr, 2 * fr, 2 * fr}, batch->texture, *cell, alpha_of(255 * clear), fr);
              sprite(GraphOrb::spec, r, Colour::ink_hi, 110 * clear);
              ++graph_faces_drawn_;
            } else {
              sprite(GraphOrb::spec, r, Colour::ink_hi, 200 * clear);
              if (r >= 7 * s) {
                // The kind's icon, engraved: dark in the face.
                const std::size_t isize = r > 18 * s ? 2 : r > 11 * s ? 1 : 0;
                c.sprite(sprites->icons[isize][static_cast<std::size_t>(icon)], sprites->texture, p.x, p.y + 0.5f * s,
                         r * 0.6f, Colour::graph_ground, alpha_of(185 * clear));
              }
            }
          } else if (st.plan.node[i] == GraphLook::disc) {
            sprite(GraphOrb::body, r, tone, 140 * clear + 40);
            sprite(GraphOrb::lit, r, tone, 255 * clear);
          } else {
            sprite(GraphOrb::body, r, tone, 200 * clear + 40);  // a far dot, one sprite (D367)
          }
        } else if (baked) {
          // Plain (D362): a flat disc in a ring of its kind's tone, with its icon, from the same sprites, so that its
          // cost is the plan's (D376).
          const auto disc = [&](float extent, Colour colour) {
            const auto& orb = sprites->orbs[extent > 14 * s ? 1 : 0];
            c.sprite(orb[static_cast<std::size_t>(GraphOrb::body)], sprites->texture, p.x, p.y, extent, colour);
          };
          disc(r, tone);
          if (st.plan.node[i] != GraphLook::dot) {
            disc(std::max(r - (focused ? 3.0f : 1.75f) * s, 1.0f), Colour::graph_plate);
            if (st.plan.node[i] == GraphLook::whole && r >= 8 * s) {
              const std::size_t isize = r > 18 * s ? 2 : r > 11 * s ? 1 : 0;
              c.sprite(sprites->icons[isize][static_cast<std::size_t>(icon)], sprites->texture, p.x, p.y, r * 0.575f,
                       tone);
            }
          }
        } else if (st.plan.node[i] == GraphLook::dot) {
          c.fill(Rect{p.x - r, p.y - r, 2 * r, 2 * r}, tone);  // no sprites in the bake: the cheapest mark
        } else {
          c.circle(Rect{p.x - r, p.y - r, 2 * r, 2 * r}, Colour::graph_plate);
          c.stroke(Rect{p.x - r, p.y - r, 2 * r, 2 * r}, tone, (focused ? 3.0f : 1.75f) * s, r);
        }
        if (focused) {
          const float fr = r + 4 * s;
          c.stroke(Rect{p.x - fr, p.y - fr, 2 * fr, 2 * fr}, Colour::gold_hi, 2 * s, fr);
        }
      }
      // The axis's play times, then the labels, each on its plate: the focus's, its neighbours', then the nearest.
      const float plate_h = std::round(20 * s);
      const float pad = std::round(6 * s);
      const float th = line_height(TypeRole::ui_sm, s);
      std::vector<Rect> taken;
      for (const GraphTick& t : ticks) {
        const GraphProjection::Point p = proj.project(static_cast<float>(t.x), floor_y, 1.6f);
        if (!p.front) {
          continue;
        }
        const std::string words = t.t == 0 ? std::string("Start") : graph_time_words(t.t);
        const float tw = c.width(words, TypeRole::ui_sm) + 2 * pad;
        const Rect plate{std::round(p.x - tw / 2), std::round(p.y + 6 * s), tw, plate_h};
        if (plate.x < frame.x + 2 || plate.right() > frame.right() - 2 || plate.y < frame.y + 2 ||
            plate.bottom() > frame.bottom() - 2) {
          continue;
        }
        bool clear = true;
        for (const Rect& q : taken) {
          clear = clear && !(plate.x < q.right() + 6 * s && q.x < plate.right() + 6 * s && plate.y < q.bottom() &&
                             q.y < plate.bottom());
        }
        if (!clear) {
          continue;
        }
        taken.push_back(plate);
        c.fill(plate, Colour::graph_plate, std::round(4 * s));
        c.text(words, TypeRole::ui_sm, plate.x + pad, plate.y + (plate_h - th) / 2, tw, Colour::graph_label);
      }
      st.widths.resize(st.layout.nodes.size());
      for (std::size_t i = 0; i < st.layout.nodes.size(); ++i) {
        st.widths[i] = st.plan.node[i] != GraphLook::none
                           ? std::ceil(c.width(st.body.nodes[st.node_of[i]].label, TypeRole::ui_sm)) + 2 * pad
                           : 0;
      }
      std::vector<int> wanted;
      if (st.focus >= 0) {
        wanted.push_back(st.focus);
        for (const std::size_t j : st.neighbours[static_cast<std::size_t>(st.focus)]) {
          wanted.push_back(static_cast<int>(j));
        }
      }
      std::vector<bool> drawn(st.layout.nodes.size());
      for (std::size_t i = 0; i < drawn.size(); ++i) {
        drawn[i] = st.plan.node[i] != GraphLook::none;
      }
      graph_place_labels(st.at, drawn, st.widths, wanted, kGraphLabels, frame, plate_h,
                         std::round(4 * s), taken, st.labels);
      for (const GraphLabel& label : st.labels) {
        c.fill(label.plate, Colour::graph_plate, std::round(4 * s));
        if (static_cast<int>(label.node) == st.focus) {
          c.stroke(label.plate, Colour::gold_hi, std::max(1.0f, std::round(s)), std::round(4 * s));
        }
        c.text(st.body.nodes[st.node_of[label.node]].label, TypeRole::ui_sm, label.plate.x + pad,
               label.plate.y + (plate_h - th) / 2, label.plate.w, Colour::graph_label);
      }
      c.clip = page_clip;
      c.stroke(frame, Colour::rule, std::max(1.0f, std::round(s)));
      hit(frame, Scope::page, focus_index(FocusKind::graph, id));
      if (page_focus(FocusKind::graph, id)) {
        c.focused(frame);
      }
      float y_at = frame.bottom() + std::round(6 * s);
      // The status line: the focused node in words, as the browser's.
      if (!st.said.empty()) {
        c.text(st.said, TypeRole::ui_sm, x, y_at, w, Colour::ink_mute);
      }
      y_at += std::round(th) + std::round(6 * s);
      // A node's card, where it has no detail of its own: its kind and time, its tip and what it is linked to.
      if (st.card >= 0 && static_cast<std::size_t>(st.card) < st.layout.nodes.size()) {
        const auto ci = static_cast<std::size_t>(st.card);
        const GraphNode& n = st.body.nodes[st.node_of[ci]];
        const float cp = std::round(12 * s);
        const float card_top = y_at;
        std::vector<std::string> lines;
        lines.push_back(info.kinds[st.kind_of[ci]].name + " \xc2\xb7 " + play_words(n.t));
        if (!n.tip.empty()) {
          lines.push_back(n.tip);
        }
        std::string linked;
        std::size_t named = 0;
        for (const std::size_t j : st.neighbours[ci]) {
          if (st.shown[j] && named < 8) {
            linked += (named == 0 ? "Linked to " : ", ") + st.body.nodes[st.node_of[j]].label;
            ++named;
          }
        }
        if (!linked.empty()) {
          lines.push_back(linked + ".");
        }
        const float title_h = std::round(line_height(TypeRole::title, s));
        const float card_h = cp * 2 + title_h + static_cast<float>(lines.size()) * std::round(th + 4 * s);
        c.fill(Rect{x, card_top, w, card_h}, Colour::ground_2, std::round(4 * s));
        c.stroke(Rect{x, card_top, w, card_h}, Colour::edge, std::max(1.0f, std::round(s)), std::round(4 * s));
        float ly = card_top + cp;
        c.text(n.label, TypeRole::title, x + cp, ly, w - 2 * cp, Colour::ink_hi);
        ly += title_h;
        for (const std::string& line : lines) {
          c.text(line, TypeRole::ui_sm, x + cp, ly, w - 2 * cp, Colour::ink_body);
          ly += std::round(th + 4 * s);
        }
        y_at = card_top + card_h + std::round(10 * s);
      }
      // The chains' rows (1.30, proposal 0021 §2.4), as the browser's: each its title with its kind's tone and its
      // count of shown steps, then those steps numbered from 1 among all of its own, each its tone and its label,
      // wrapped to the width beside the title, never scrolled sideways; the lit one (the focus) marked in gold.
      st.step_hits.clear();
      {
        const float rh = std::round((pad_mode_ ? 44.0f : 32.0f) * s);
        const float rgap = std::round(8 * s);
        const float rpad = std::round(8 * s);
        const float rsw = std::round(14 * s);
        const float chip = std::round(12 * s);
        const float picture_side = std::round(22 * s);  // a step's picture, where it has one (proposal 0021 §3.7)
        for (std::size_t ci = 0; ci < st.steps.size() && ci < st.layout.chains.size(); ++ci) {
          const std::vector<std::size_t> shown_steps = graph_row(st, ci);
          if (shown_steps.empty()) {
            continue;
          }
          const GraphChain* chain = nullptr;
          for (const GraphChain& g : st.body.chains) {
            chain = g.id == st.layout.chains[ci] ? &g : chain;
          }
          if (chain == nullptr) {
            continue;
          }
          std::size_t kind_at = 0;
          for (std::size_t k = 0; k < info.kinds.size(); ++k) {
            kind_at = info.kinds[k].id == chain->kind ? k : kind_at;
          }
          const bool framed = st.framed == chain->id;
          const std::string count = shown_steps.size() == 1 ? std::string("1 step")
                                                            : std::to_string(shown_steps.size()) + " steps";
          const float tw = chip + rsw + rgap + c.width(chain->title, TypeRole::ui_sm) + rgap +
                           c.width(count, TypeRole::ui_sm) + chip;
          const Rect title{x + rpad, y_at + rpad, std::min(tw, w - 2 * rpad), rh};
          // The steps beside the title, wrapped to the row's width.
          struct Placed {
            Rect r;
            std::size_t node;
            std::string number;
          };
          std::vector<Placed> placed;
          const float sx0 = std::min(title.right() + rgap, x + w - rpad);
          float sx = sx0;
          float sy = title.y;
          for (const std::size_t i : shown_steps) {
            const auto& all = st.steps[ci];
            const std::string number = std::to_string(std::find(all.begin(), all.end(), i) - all.begin() + 1);
            const std::string& label = st.body.nodes[st.node_of[i]].label;
            const float mark = face_of(i) != nullptr ? picture_side : rsw;
            const float ew = std::min(std::round(8 * s) + c.width(number, TypeRole::ui_sm) + std::round(4 * s) + mark +
                                          std::round(4 * s) + c.width(label, TypeRole::ui_sm) + std::round(8 * s),
                                      x + w - rpad - sx0);
            if (sx > sx0 && sx + ew > x + w - rpad) {
              sx = sx0;
              sy += rh + std::round(4 * s);
            }
            placed.push_back(Placed{Rect{sx, sy, ew, rh}, i, number});
            sx += ew + rgap;
          }
          const float bottom = std::max(title.bottom(), placed.empty() ? title.bottom() : placed.back().r.bottom());
          const Rect row{x, y_at, w, bottom + rpad - y_at};
          c.fill(row, Colour::ground_1, std::round(2 * s));
          c.stroke(row, framed ? Colour::gold : Colour::edge, std::max(1.0f, std::round(s)), std::round(2 * s));
          c.fill(title, framed ? Colour::ground_3 : Colour::ground_2, std::round(2 * s));
          c.stroke(title, Colour::edge, std::max(1.0f, std::round(s)), std::round(2 * s));
          const Rect swatch{title.x + chip, title.y + (rh - rsw) / 2, rsw, rsw};
          c.circle(swatch, tone_of(kind_at));
          const float name_x = swatch.right() + rgap;
          const float name_w = std::min(c.width(chain->title, TypeRole::ui_sm), title.right() - name_x);
          c.text(chain->title, TypeRole::ui_sm, name_x, title.y + (rh - th) / 2, name_w + 1,
                 framed ? Colour::ink_hi : Colour::ink_body);
          c.text(count, TypeRole::ui_sm, name_x + name_w + rgap, title.y + (rh - th) / 2,
                 std::max(0.0f, title.right() - name_x - name_w - rgap), Colour::ink_mute);
          const std::string stop = id + "/" + chain->id;
          hit(title, Scope::page, focus_index(FocusKind::graph_chain, stop));
          for (const Placed& p : placed) {
            const bool lit = static_cast<int>(p.node) == st.focus;
            if (lit) {
              c.fill(p.r, Colour::ground_3, std::round(2 * s));
              c.stroke(p.r, Colour::gold_hi, std::max(1.0f, std::round(s)), std::round(2 * s));
            }
            float px = p.r.x + std::round(8 * s);
            const float nw = c.width(p.number, TypeRole::ui_sm);
            c.text(p.number, TypeRole::ui_sm, px, p.r.y + (rh - th) / 2, nw + 1, Colour::ink_mute);
            px += nw + std::round(4 * s);
            if (const Rect* cell = face_of(p.node); cell != nullptr) {
              c.image(Rect{px, p.r.y + (rh - picture_side) / 2, picture_side, picture_side}, batch->texture, *cell,
                      255, std::round(4 * s));
              ++graph_faces_drawn_;
              px += picture_side + std::round(4 * s);
            } else {
              c.circle(Rect{px, p.r.y + (rh - rsw) / 2, rsw, rsw}, tone_of(st.kind_of[p.node]));
              px += rsw + std::round(4 * s);
            }
            c.text(st.body.nodes[st.node_of[p.node]].label, TypeRole::ui_sm, px, p.r.y + (rh - th) / 2,
                   std::max(0.0f, p.r.right() - px - std::round(4 * s)), lit ? Colour::ink_hi : Colour::ink_body);
            st.step_hits.push_back(GraphState::StepHit{p.r, static_cast<int>(p.node), ci});
          }
          if (page_focus(FocusKind::graph_chain, stop)) {
            c.focused(title);
          }
          y_at = row.bottom() + std::round(8 * s);
        }
      }
      // The legend: each kind with its count within the range, shown or hidden for the moment.
      const float h = std::round((pad_mode_ ? 44.0f : 32.0f) * s);
      const float gap = std::round(8 * s);
      const float sw = std::round(14 * s);
      const double first = st.layout.axis.empty() ? 0 : st.layout.axis.front().first;
      const double last = st.layout.axis.empty() ? 0 : st.layout.axis.back().first;
      const double from = st.from < 0 ? first : st.from;
      const double to = st.to < 0 ? last : st.to;
      float lx = x;
      for (std::size_t k = 0; k < info.kinds.size(); ++k) {
        const protocol::GraphKind& kind = info.kinds[k];
        if (!holds_kind(st, kind.id)) {
          continue;
        }
        std::size_t count = 0;
        for (const GraphNode& n : st.body.nodes) {
          count += n.kind == kind.id && n.t >= from && n.t <= to ? 1 : 0;
        }
        const std::string number = std::to_string(count);
        const float ew = std::round(12 * s) + sw + gap + c.width(kind.name, TypeRole::ui_sm) + gap +
                         c.width(number, TypeRole::ui_sm) + std::round(12 * s);
        if (lx > x && lx + ew > x + w) {
          lx = x;
          y_at += h + gap;
        }
        const Rect r{lx, y_at, std::min(ew, w), h};
        const bool on = st.hidden.count(kind.id) == 0;
        c.fill(r, on ? Colour::ground_2 : Colour::ground_1, std::round(2 * s));
        c.stroke(r, Colour::edge, std::max(1.0f, std::round(s)), std::round(2 * s));
        const Rect swatch{r.x + std::round(12 * s), r.y + (h - sw) / 2, sw, sw};
        c.circle(swatch, tone_of(k), on ? 255 : 115);
        const float name_x = swatch.right() + gap;
        const float name_w = c.width(kind.name, TypeRole::ui_sm);
        c.text(kind.name, TypeRole::ui_sm, name_x, r.y + (h - th) / 2, name_w + 1, on ? Colour::ink_body : Colour::ink_faint);
        c.text(number, TypeRole::ui_sm, name_x + name_w + gap, r.y + (h - th) / 2, r.right() - name_x - name_w - gap,
               Colour::ink_mute);
        const std::string stop = id + "/" + kind.id;
        hit(r, Scope::page, focus_index(FocusKind::graph_kind, stop));
        if (page_focus(FocusKind::graph_kind, stop)) {
          c.focused(r);
        }
        lx += r.w + gap;
      }
      y_at += h + std::round(10 * s);
      // The play-time range: its start and its end, each a track of its own, as the browser's two handles.
      if (st.layout.axis.size() > 1) {
        const float lw = c.width("From", TypeRole::ui_sm);
        const float ww = c.width("88 h 88 min of play", TypeRole::ui_sm);
        for (int end = 0; end < 2; ++end) {
          const std::string label = end == 0 ? "From" : "To";
          const double at = end == 0 ? from : to;
          c.text(label, TypeRole::ui_sm, x, y_at + (h - th) / 2, lw + 1, Colour::ink_mute);
          const float knob = std::round(14 * s);  // half of it past each end of the track, clear of the words there (D399)
          const Rect track{x + lw + gap + knob / 2, y_at, std::max(40 * s, w - lw - ww - 3 * gap - knob), h};
          const float k = last > first ? static_cast<float>((at - first) / (last - first)) : 1.0f;
          const float bar = std::round(4 * s);
          c.fill(Rect{track.x, track.y + (h - bar) / 2, track.w, bar}, Colour::ground_well, bar / 2);
          const float k0 = last > first ? static_cast<float>((from - first) / (last - first)) : 0.0f;
          const float k1 = last > first ? static_cast<float>((to - first) / (last - first)) : 1.0f;
          c.fill(Rect{track.x + track.w * k0, track.y + (h - bar) / 2, track.w * (k1 - k0), bar}, Colour::gold, bar / 2);
          c.circle(Rect{track.x + track.w * k - knob / 2, track.y + (h - knob) / 2, knob, knob}, Colour::gold_hi);
          c.text(play_words(at), TypeRole::ui_sm, track.right() + knob / 2 + gap, y_at + (h - th) / 2, ww + gap,
                 Colour::ink_mute);
          const FocusKind which = end == 0 ? FocusKind::graph_from : FocusKind::graph_to;
          hit(track, Scope::page, focus_index(which, id));
          if (page_focus(which, id)) {
            c.focused(track);
          }
          y_at += h + std::round(6 * s);
        }
        y_at += std::round(4 * s);
      }
      return y_at;
    };

    // Sections: cards of rows.
    const float card_pad = std::round(20 * s);
    const float control_w = std::round(size::settings_control * s);
    const float row_h = std::round(size::settings_row * s);
    std::vector<std::string> wraps_drawn;
    // A document (G44, D251): a member of a family, in `room` from `left`: the chosen row's of a master list, titled,
    // or what a table's row has opened under it (D400), without its title, which the row says; as document.h shapes
    // it. Spans flow word by word and wrap; a link to a document the list holds is a focus stop (Enter follows it),
    // one it does not hold plain words (invariant 2). Never a URL, never markup.
    const auto draw_doc = [&](const std::string& topic, float left, float room, bool titled) {
      const auto found = topics_.find(topic);
      const DocumentView doc = found != topics_.end() ? parse_document(found->second) : DocumentView{};
      if (found == topics_.end() || doc.error != DocumentView::Error::none) {
        c.text(doc.error == DocumentView::Error::too_large   ? "This document is too large to show."
               : found == topics_.end() && !titled ? "Loading…"  // a row just opened: its member is on its way
               : unsaid(topic)                     ? ""
                                                   : "Nothing to show.",
               TypeRole::ui_sm, left, y + std::round((titled ? 12 : 4) * s), room, Colour::ink_mute);
        y += titled ? row_h : std::round(28 * s);
        return;
      }
      // One column of a reader's width, or two across the room where it says where the second begins (1.33, D400)
      // and each has room; else the second follows the first.
      const auto second = std::find_if(doc.blocks.begin(), doc.blocks.end(), [](const DocBlock& one) {
        return one.kind == DocBlock::Kind::column;
      });
      const float between = std::round(32 * s);
      const float half = std::floor((room - between) / 2);
      const bool split = second != doc.blocks.end() && half >= std::round(320 * s);
      float bx = left;
      const float bw = split ? half : second != doc.blocks.end() ? room : std::min(room, std::round(760 * s));
      // A row's document is set in the small face, as the browser's is.
      const TypeRole prose = titled ? TypeRole::ui : TypeRole::ui_sm;
      std::size_t link_n = 0;
      // How much of a word, its space apart, stands on a line of its own `w` wide: all of it, or as many whole
      // characters as fit, one at least.
      const auto fitting = [&](std::string_view word, TypeRole role, float w) {
        const std::size_t bare = word.find_last_not_of(' ') + 1;
        const auto whole = [&](std::size_t n) {  // no further than a character's end
          while (n > 0 && n < word.size() && (static_cast<unsigned char>(word[n]) & 0xC0) == 0x80) {
            --n;
          }
          return n;
        };
        std::size_t high = std::min<std::size_t>(bare, 1024);  // EST: no line holds more
        if (high == bare && c.width(word.substr(0, bare), role) <= w) {
          return word.size();
        }
        std::size_t low = 1;
        while (low < high) {
          const std::size_t mid = low + (high - low + 1) / 2;
          if (c.width(word.substr(0, whole(mid)), role) <= w) {
            low = mid;
          } else {
            high = mid - 1;
          }
        }
        std::size_t n = whole(low);
        while (n < bare && (n == 0 || (static_cast<unsigned char>(word[n]) & 0xC0) == 0x80)) {
          ++n;
        }
        return n >= bare ? word.size() : n;
      };
      // Spans from (x, y) within w; same-line words of a span drawn as one run. Answers the height.
      const auto flow = [&](const std::vector<DocSpan>& spans, float x, float w, TypeRole base) {
        const float lh = line_height(base, s);
        float cx = x;
        float cy = y;
        for (const DocSpan& sp : spans) {
          // In a row's document a link goes nowhere, so it reads as its words, as in the browser (D405).
          const bool is_link = titled && leads(sp);
          const std::string id = is_link ? topic + "/" + std::to_string(link_n++) : std::string();
          const TypeRole role = sp.style == DocSpan::Style::code ? TypeRole::num : base;
          const Colour ink = is_link ? Colour::gold_hi
                             : sp.style == DocSpan::Style::strong ? Colour::ink_hi : Colour::ink_body;
          std::string run;
          float run_x = cx;
          bool ringed = false;
          const auto flush = [&] {
            if (run.empty()) {
              return;
            }
            const float rw = c.width(run, role);
            c.text(run, role, run_x, cy + std::round((lh - line_height(role, s)) / 2), rw + 1, ink);
            if (is_link) {
              const Rect r{run_x, cy, rw, lh};
              text_hit(r, Scope::page, focus_index(FocusKind::link, id));
              if (!ringed && page_focus(FocusKind::link, id)) {
                c.focused(r);
                ringed = true;
              }
            }
            run.clear();
          };
          std::size_t at = 0;
          while (at < sp.text.size()) {
            std::size_t end = sp.text.find(' ', at);
            end = end == std::string::npos ? sp.text.size() : end + 1;
            std::string_view word = std::string_view(sp.text).substr(at, end - at);
            // A word wider than a line, such as an address, breaks where the line ends, as in the browser (D405).
            for (std::size_t fits = fitting(word, role, w); fits < word.size(); fits = fitting(word, role, w)) {
              if (cx > x) {
                flush();
                cy += lh;
              }
              run_x = x;
              run.assign(word.substr(0, fits));
              flush();
              cx = run_x = x;
              cy += lh;
              word.remove_prefix(fits);
            }
            const float ww = c.width(word, role);
            if (cx > x && cx + c.width(word.substr(0, word.find_last_not_of(' ') + 1), role) > x + w) {
              flush();
              cx = x;
              cy += lh;
              run_x = cx;
            }
            run.append(word);
            cx += ww;
            at = end;
          }
          flush();
        }
        return cy + lh - y;
      };
      if (titled && !doc.title.empty()) {
        c.text(doc.title, TypeRole::display_md, bx, y + std::round(8 * s), bw, Colour::ink_hi);
        y += std::round(8 * s + line_height(TypeRole::display_md, s) + 12 * s);
      }
      const float gap = std::round(10 * s);
      std::vector<CodeWrap>& wraps = code_wraps_[topic];  // let go once a layout draws the document no more
      wraps_drawn.push_back(topic);
      std::size_t code_n = 0;
      const float columns_top = y;
      float columns_end = y;
      bool heads = true;  // at a column's head or straight after a section's heading, where one needs no room above it
      for (const DocBlock& b : doc.blocks) {
        const bool at_head = std::exchange(heads, b.kind == DocBlock::Kind::column ||
                                                      (b.kind == DocBlock::Kind::heading && b.level == 2));
        switch (b.kind) {
          case DocBlock::Kind::column:
            if (split) {
              columns_end = y;
              y = columns_top;
              bx = left + half + between;
            }
            break;
          case DocBlock::Kind::heading: {
            const TypeRole role = b.level == 2 ? prose : TypeRole::ui_sm;
            y += titled || !at_head ? std::round(8 * s) : 0.0f;
            if (!doc_heading_.empty() && b.text == doc_heading_) {
              // A followed link's heading: brought to the page's top at the next layout (D251).
              scroll_ = std::max(0.0f, scroll_ + y - (page_area.y + std::round(24 * s)));
              doc_heading_.clear();
            }
            c.text(b.text, role, bx, y, bw, Colour::gold);
            y += line_height(role, s) + std::round(6 * s);
            break;
          }
          case DocBlock::Kind::paragraph:
            y += flow(b.spans, bx, bw, prose) + gap;
            break;
          case DocBlock::Kind::note: {
            const float top = y;
            y += std::round(6 * s);
            const float h = flow(b.spans, bx + std::round(16 * s), bw - std::round(16 * s), prose);
            c.fill(Rect{bx, top, std::max(2.0f, std::round(2 * s)), h + std::round(12 * s)}, Colour::gold);
            y += h + std::round(6 * s) + gap;
            break;
          }
          case DocBlock::Kind::quote: {
            // A quotation (1.31, D372): set in from the column, in the body's italic, its speaker after it.
            const float in = std::round(24 * s);
            y += std::round(4 * s);
            y += flow(b.spans, bx + in, bw - in, TypeRole::quote);
            if (!b.by.empty()) {
              c.text("\u2014 " + b.by, TypeRole::ui_sm, bx + in, y + std::round(2 * s), bw - in,
                     Colour::ink_mute);
              y += line_height(TypeRole::ui_sm, s) + std::round(2 * s);
            }
            y += std::round(4 * s) + gap;
            break;
          }
          case DocBlock::Kind::list: {
            // A dot stands close to its words, as in the browser; a number has the room of two digits (D409).
            const float in = std::round((b.ordered ? 28 : 24) * s);
            const float mark_x = bx + (b.ordered ? 0.0f : std::round(10 * s));
            for (std::size_t i = 0; i < b.items.size(); ++i) {
              const std::string mark = b.ordered ? std::to_string(i + 1) + "." : "•";
              c.text(mark, prose, mark_x, y, bx + in - mark_x, Colour::ink_mute);
              y += flow(b.items[i], bx + in, bw - in, prose) + std::round(4 * s);
            }
            y += gap;
            break;
          }
          case DocBlock::Kind::code: {
            // Its lines wrapped to the block (D332), as the browser's are, the wrap kept between layouts; only
            // the lines in view drawn, so that a long block costs what is seen of it.
            const float pad = std::round(10 * s);
            const float lh = line_height(TypeRole::num, s);
            const float tw = std::max(1.0f, bw - 2 * pad);
            const float indent = std::round(c.width("  ", TypeRole::num));
            if (wraps.size() <= code_n) {
              wraps.resize(code_n + 1);
            }
            CodeWrap& wrap = wraps[code_n++];
            const std::size_t hash = std::hash<std::string>{}(b.text);
            if (wrap.lines.empty() || wrap.hash != hash || wrap.width != tw || wrap.scale != s ||
                wrap.generation != fonts.generation) {
              wrap_code(b.text, tw, indent, wrap);
              wrap.hash = hash;
              wrap.width = tw;
              wrap.scale = s;
              wrap.generation = fonts.generation;
            }
            const float h = lh * static_cast<float>(wrap.lines.size()) + 2 * pad;
            c.fill(Rect{bx, y, bw, h}, Colour::ground_well, std::round(tokens::radius::control * s));
            for (std::size_t i = 0; i < wrap.lines.size(); ++i) {
              const float ly = y + pad + lh * static_cast<float>(i);
              if (ly + lh < page_area.y || ly > page_area.bottom()) {
                continue;
              }
              const CodeWrap::Line& line = wrap.lines[i];
              const float in = line.continued ? indent : 0.0f;
              c.text(std::string_view(wrap.text).substr(line.begin, line.end - line.begin), TypeRole::num,
                     bx + pad + in, ly, tw - in + 1, Colour::ink_body);
            }
            y += h + gap;
            break;
          }
          case DocBlock::Kind::table: {
            const float cw = std::floor(bw / static_cast<float>(b.column_labels.size()));
            const float lh = line_height(TypeRole::ui_sm, s) + std::round(10 * s);
            for (std::size_t k = 0; k < b.column_labels.size(); ++k) {
              c.text(b.column_labels[k], TypeRole::eyebrow, bx + cw * static_cast<float>(k), y + std::round(4 * s),
                     cw - std::round(8 * s), Colour::ink_faint);
            }
            y += lh;
            for (const auto& row : b.rows) {
              c.line(bx, y, bw, Colour::rule);
              for (std::size_t k = 0; k < row.size(); ++k) {
                c.text(row[k], TypeRole::ui_sm, bx + cw * static_cast<float>(k), y + std::round(5 * s),
                       cw - std::round(8 * s), Colour::ink_body);
              }
              y += lh;
            }
            y += gap;
            break;
          }
        }
      }
      y = std::max(y, columns_end);
      // Drawn: a followed link's heading that this document lacks leaves it at its top, and is not kept for a later
      // document that has one of that name (invariant 2).
      doc_heading_.clear();
    };

    // Sections in two columns (D426), where each side has the room, as the browser's.
    const std::vector<protocol::PageSection>& shown_sections = show_detail ? sections() : no_sections_;
    const float side_gap = std::round(16 * s);
    const float side_w = std::floor((content_w - side_gap) / 2);
    const std::vector<int> sides = side_w >= 416 * s ? sides_of(shown_sections) : std::vector<int>();
    const float whole_w = content_w;
    float sides_top = 0;  // where the two begin, and where the left one ends
    float left_end = 0;
    int side = 0;
    const auto to_side = [&](int next) {
      if (next == 2 && side == 1) {
        left_end = y;
        y = sides_top;
      } else if (next != side) {
        y = side == 2 ? std::max(y, left_end) : y;
        sides_top = y;
      }
      side = next;
      x0 = detail_x + (side == 2 ? side_w + side_gap : 0.0f);
      content_w = side == 0 ? whole_w : side_w;
    };
    for (std::size_t at_section = 0; at_section < shown_sections.size(); ++at_section) {
      const protocol::PageSection& section = shown_sections[at_section];
      if (!draws(section)) {
        continue;
      }
      to_side(sides.empty() ? 0 : sides[at_section]);
      const float card_top = y;
      const std::size_t card_at = out.items.size();  // the card's ground goes under its rows, inserted below
      y += std::round(16 * s);
      const bool collapsed = collapsed_.count(page.id + "/" + section.id) != 0;
      // Its head: the title and its chip at the left; its own actions, its live status and the collapse mark at the
      // right (D202).
      const std::size_t own_actions = section.actions ? section.actions->size() : 0;
      const float eyebrow_h = line_height(TypeRole::eyebrow, s);
      const bool on_head = own_actions > 0 && !page.flow;  // a flow's stand under what they are pressed for (D422)
      const float head_h = on_head ? std::max(eyebrow_h, std::round(30 * s)) : eyebrow_h;
      const float title_y = y + std::round((head_h - eyebrow_h) / 2);
      const float small_y = y + std::round((head_h - line_height(TypeRole::ui_sm, s)) / 2);
      const float title_w = c.text(section.title, TypeRole::eyebrow, x0 + card_pad, title_y,
                                   content_w - 2 * card_pad - std::round(20 * s), Colour::gold);
      if (section.chip) {
        c.text(*section.chip, TypeRole::ui_sm, x0 + card_pad + title_w + std::round(12 * s), small_y,
               content_w / 3, Colour::ink_faint);
      }
      // A head with buttons centres its words on them, and rings its title alone; any other is drawn as before.
      const Rect head{x0 + card_pad, y, content_w - 2 * card_pad, head_h};
      const std::size_t head_from = out.items.size();
      if (folds(section)) {
        c.chevron(x0 + content_w - card_pad - std::round(6 * s), y + head_h / 2, collapsed ? Facing::down : Facing::up,
                  Colour::ink_mute);
        answered_itself = on_head;  // once its buttons are placed, below: over one of them it is not the head's
        hit(Rect{x0 + card_pad, y, content_w - 2 * card_pad, head_h}, Scope::page,
            focus_index(FocusKind::section, section.id));
      }
      if (page_focus(FocusKind::section, section.id)) {
        c.focused(aired(on_head ? Rect{x0 + card_pad, title_y, title_w, eyebrow_h}
                                : Rect{x0 + card_pad, y, content_w - 2 * card_pad, eyebrow_h}));
      }
      float right = x0 + content_w - card_pad - (folds(section) ? std::round(28 * s) : 0);
      if (const auto [word, tone] = section_status(section); !word.empty()) {
        const float ww = c.width(word, TypeRole::ui_sm);
        c.text(word, TypeRole::ui_sm, right - ww, small_y, ww + 1, Colour::ink_body);
        const float dot = std::round(8 * s);
        const Colour ink = tone == "moss" ? Colour::moss : tone == "ember" ? Colour::ember : tone == "rot" ? Colour::rot
                                                                                                            : Colour::glint;
        c.circle(Rect{right - ww - std::round(8 * s) - dot, y + std::round((head_h - dot) / 2), dot, dot}, ink);
        right -= ww + dot + std::round(28 * s);
      }
      std::string said;
      std::string asks;  // what one of them pressed once asks (D410)
      // Its own buttons, from the right edge back, on a line `line_h` tall from `top`.
      const auto draw_actions = [&](float top, float line_h) {
        for (std::size_t a = own_actions; a-- > 0;) {
          const protocol::PageAction& act = (*section.actions)[a];
          const std::string id = section.id + "/" + act.id;
          const bool asking = confirming_ == "section:" + id;
          const std::string words = running("section-action:" + id) ? "Working…"
                                    : asking                        ? "Press again to confirm"
                                                                    : act.label;
          const std::string greyed = !greyed_words(page.id).empty() ? greyed_words(page.id)
                                                                    : idle_words(act);
          const std::uint8_t alpha =  // its confirmation waits (D274), or its page is greyed (D188, D501)
              (asking && !armed()) || !greyed.empty() ? 128 : 255;
          const float words_w = c.width(words, TypeRole::ui_sm);
          const float w = std::max(words_w, c.width(act.label, TypeRole::ui_sm)) + std::round(24 * s);  // (D413)
          const Rect button{right - w, top + std::round((line_h - 28 * s) / 2), w, std::round(28 * s)};
          paint_button(button, "section-action:" + id, tone_of_action(act.tone), words, TypeRole::ui_sm, alpha, 0, greyed);
          hit(button, Scope::page, focus_index(FocusKind::section_action, id));
          if (page_focus(FocusKind::section_action, id)) {
            c.focused(button);
          }
          if (const auto refusal = refusals_.find(id); refusal != refusals_.end()) {
            said = refusal->second;
          }
          if (asking) {
            asks = act.confirm.value_or(std::string());
          }
          right = button.x - std::round(12 * s);
        }
      };
      if (on_head) {
        draw_actions(y, head_h);
        const bool down = press_.name == "section:" + section.id;
        if (folds(section) && (down || (under_pointer(head) && pointer_x_ < right))) {
          Item lit;
          lit.shape = Shape::fill;
          lit.colour = down ? Colour::tint_press : Colour::tint_over;
          lit.clip = c.clip;
          lit.rect = Rect{head.x - std::round(4 * s), head.y, head.w + 2 * std::round(4 * s), head.h};
          lit.radius = std::round(tokens::radius::control * s);
          out.insert(head_from, {lit});
        }
      }
      y += std::round(head_h + 4 * s);
      if (!asks.empty() || !said.empty()) {  // what it asks, else the space's reason, under the head (§5.7, D410)
        y += asks.empty() ? draw_wrapped(said, TypeRole::ui_sm, x0 + card_pad, y, content_w - 2 * card_pad, Colour::rot)
                          : draw_asked(asks, x0 + card_pad, y, content_w - 2 * card_pad);
      }
      if (section.description) {
        // Wrapped to the card (D260), as D251's preview fields are.
        y += draw_wrapped(*section.description, TypeRole::ui_sm, x0 + card_pad, y, content_w - 2 * card_pad,
                          Colour::ink_mute);
      }
      y += std::round(8 * s);
      const auto draw_blocks = [&](const std::vector<protocol::PageBlock>& blocks, bool advanced) {
        for (std::size_t b = 0; b < blocks.size(); ++b) {
          const protocol::PageBlock& block = blocks[b];
          if (block.kind == protocol::BlockKind::editor && block.editor) {
            // An editor (D217): its state and buttons, the last answer's words for the whole file, the draft's notes and
            // button, then each field: its label, count and help, its control, its reference, its messages, and a
            // draft's proposal with Use this and Keep mine.
            const std::string eid = form_id(section, b, advanced);
            const float ix = x0 + card_pad;
            const float iw = content_w - 2 * card_pad;
            const std::uint8_t alpha = block_greyed(&block) ? 128 : 255;
            const std::string topic = topic_of(block);
            const auto body = topics_.find(topic);
            EditorDocument doc;
            if (topic.empty() || body == topics_.end() || !EditorDocument::parse(body->second, doc)) {
              c.text(unsaid(topic) ? std::string() : empty_words(block, body != topics_.end()), TypeRole::ui_sm, ix,
                     y + std::round(12 * s), iw,
                     Colour::ink_mute);
              y += row_h;
              continue;
            }
            const EditorState fresh;
            const EditorState& st = editor_state(topic) != nullptr ? *editor_state(topic) : fresh;
            const protocol::EditorBlock& ed = *block.editor;
            const float small = line_height(TypeRole::ui_sm, s);
            const float body_lh = line_height(TypeRole::ui, s);
            const float gap = std::round(10 * s);
            const float button_h = std::round(30 * s);
            const float rr = std::round(tokens::radius::control * s);
            const float edge_w = std::round(tokens::kGrace.size.edge_width * s);
            const auto measure_in = [&c](TypeRole role) { return [&c, role](std::string_view run) { return c.width(run, role); }; };
            // Words wrapped to a width from y, drawn; the height they took.
            const auto para = [&](std::string_view words, TypeRole role, float x, float w, Colour ink) {
              const TextField wrapped(words, words.size() + 4);
              std::vector<TextField::Line> lines = wrapped.wrap(w, measure_in(role));
              keep_last_word_company(wrapped.text(), lines, w, measure_in(role));
              const float lh = line_height(role, s);
              float h = 0;
              for (const TextField::Line& line : lines) {
                c.text(std::string_view(wrapped.text()).substr(line.begin, line.end - line.begin), role, x, y + h, w + 1,
                       ink, alpha);
                h += lh;
              }
              return h;
            };
            const auto name_for = [&](const std::string& rest) { return "editor:" + eid + "/" + rest; };
            const auto words_for = [&](const std::string& rest, const std::string& words) {
              const std::string name = name_for(rest);
              return running(name) ? std::string("Working…") : confirming_ == name ? std::string("Press again to confirm")
                                                                                   : words;
            };
            // A button at (bx, by): plain, primary (1) or destructive (2), greyed if off; its width.
            const auto button = [&](float bx, float by, const std::string& words, int tone, const std::string& rest,
                                    bool off) {
              const std::string id = eid + "/" + rest;
              const float w = c.width(words, TypeRole::ui_sm) + std::round(24 * s);
              const Rect r{bx, by, w, button_h};
              paint_button(r, "editor:" + id, tone == 1 ? Tone::primary : tone == 2 ? Tone::danger : Tone::plain, words,
                           TypeRole::ui_sm, off ? 128 : alpha, std::round(12 * s), greyed_words(current().id));
              hit(r, Scope::page, focus_index(FocusKind::editor, id));
              if (page_focus(FocusKind::editor, id)) {
                c.focused(r);
              }
              return w;
            };
            const auto choice_label = [&](const EditorField& field, const std::string& value) {
              const std::vector<protocol::Choice> list =
                  !field.choices.empty() ? field.choices : choices_in(topics_, field.choices_from);
              for (const protocol::Choice& choice : list) {
                if (choice.value == value) {
                  return choice.label.empty() ? choice.value : choice.label;
                }
              }
              return value;
            };
            const auto value_words = [&](const EditorField& field, const Json& v) -> std::string {
              if (v.is_null()) {
                return "Not set here";
              }
              if (v.is_string()) {
                return field.kind == FieldKind::choice || field.kind == FieldKind::pick
                           ? choice_label(field, v.get<std::string>())
                           : v.get<std::string>();
              }
              if (v.is_boolean()) {
                return v.get<bool>() ? "On" : "Off";
              }
              if (v.is_number()) {
                return std::to_string(std::llround(v.get<double>()));
              }
              std::string out;
              for (const Json& item : v.is_array() ? v : Json::array()) {
                const ListItem li = list_item(item);
                out += (out.empty() ? "" : "; ") + (li.choice.empty() ? li.text : choice_label(field, li.choice) + ": " + li.text);
              }
              return out;
            };
            // A prose well from y: its words wrapped, at least two lines tall; the one being edited shows its selection
            // and its caret, and keeps each boundary's place for ↑ ↓ and the pointer. Its height.
            const auto prose_box = [&](float bx, float bw, const std::string& text, bool editing_it,
                                       const std::string& placeholder, std::uint8_t a, const std::string& id) {
              return prose_well(bx, y, bw, text, editing_it, placeholder, a, FocusKind::editor, id);
            };
            const auto message_lines = [&](const std::string& field, std::optional<std::size_t> item, float x, float w) {
              for (const EditorMessage& m : st.messages) {
                if (m.field == field && m.item == item) {
                  y += para((m.error ? "Error: " : "Warning: ") + m.words, TypeRole::ui_sm, x, w,
                            m.error ? Colour::rot : Colour::ember);
                }
              }
            };
            // A document with no fields is its state's words alone (D385): no buttons, and no draft.
            const bool editable = !doc.fields.empty();
            // Its state, whether it holds unsaved changes, its buttons, a conflict's band and the last answer's words: one
            // bar, which stays at the page's top while the fields are read past (D424). Drawn after them, over them. Its
            // state and buttons share a row where there is room for both at their widest, asking or with changes unsaved,
            // so that neither a first press nor a first letter moves what is under it.
            const float bar_top = y;
            const float bar_pad = std::round(8 * s);
            const float dot_w = doc.state_word.empty() ? 0.0f : std::round(16 * s);
            const char* unsaved = "Unsaved changes";
            const float unsaved_most = c.width(unsaved, TypeRole::ui_sm) + std::round(16 * s);
            const float unsaved_w = st.dirty() ? unsaved_most : 0.0f;
            const float state_w = dot_w + (doc.state_word.empty() ? 0.0f : c.width(doc.state_word, TypeRole::ui_sm) + std::round(12 * s)) +
                                  (doc.state_line.empty() ? 0.0f : c.width(doc.state_line, TypeRole::ui_sm) + std::round(16 * s));
            struct BarButton {
              std::string words;
              int tone;
              const char* rest;
            };
            std::vector<BarButton> bar_buttons;
            float bar_buttons_w = 0;
            float bar_buttons_most = 0;
            const auto on_bar = [&](const char* rest, const char* words, int tone) {
              bar_buttons.push_back({words_for(rest, words), tone, rest});
              const float around = std::round(24 * s) + (bar_buttons.size() > 1 ? gap : 0.0f);
              const float now = c.width(bar_buttons.back().words, TypeRole::ui_sm);
              bar_buttons_w += now + around;
              bar_buttons_most += std::max({now, c.width(words, TypeRole::ui_sm),
                                            tone == 2 ? c.width("Press again to confirm", TypeRole::ui_sm) : 0.0f}) +
                                  around;
            };
            if (editable) {
              on_bar("save", "Save", 1);
              if (ed.check) on_bar("check", "Check", 0);
              // Neither where it would do nothing (D436): nothing saved, and for Reset nothing typed either.
              if (ed.restore && !doc.nothing_saved) on_bar("restore", "Restore the previous version", 0);
              if (ed.reset && (!doc.nothing_saved || st.dirty())) on_bar("reset", "Reset all", 2);
            }
            const bool stated = !doc.state_word.empty() || !doc.state_line.empty() || st.dirty();
            const bool one_row = state_w + unsaved_most + bar_buttons_most <= iw;
            // A conflict's words and Reload, above it; any other answer's words, below.
            const std::string conflict = !st.conflict ? std::string()
                                         : st.top.empty() ? std::string("Changed elsewhere since you opened it.")
                                                          : st.top;
            const std::string reload = words_for("reload", "Reload");
            const float reload_w = st.conflict ? c.width(reload, TypeRole::ui_sm) + std::round(24 * s) : 0.0f;
            const float conflict_w = iw - reload_w - std::round(36 * s);
            const float band_h = !st.conflict ? 0.0f
                                              : std::max(button_h, body_lh * static_cast<float>(std::max<std::size_t>(
                                                                       1, wrapped_lines(conflict, TypeRole::ui, conflict_w)))) +
                                                    std::round(14 * s);
            const bool answered = !st.conflict && !st.top.empty();
            const float answer_h = answered ? line_height(TypeRole::ui_sm, s) *
                                                      static_cast<float>(wrapped_lines(st.top, TypeRole::ui_sm, iw)) +
                                                  (editable ? 0.0f : gap)
                                            : 0.0f;
            const float row_top = band_h + (editable ? bar_pad : st.conflict ? gap : 0.0f);
            const float bar_h = row_top + (editable ? button_h + bar_pad + (stated && !one_row ? small + bar_pad : 0.0f)
                                           : stated ? small + gap
                                                    : 0.0f) +
                                answer_h;
            y += bar_h;
            const std::size_t under_bar = hits_.size();
            const bool focus_before_bar = c.focus_found;
            stop_lead = editable ? bar_h : 0.0f;
            const bool errors = std::any_of(st.messages.begin(), st.messages.end(), [](const EditorMessage& m) { return m.error; });
            // The answer's messages about the whole file or about a field the document lacks.
            for (const EditorMessage& m : st.messages) {
              if (m.field.empty() || doc.field(m.field) == nullptr) {
                y += para((m.error ? "Error: " : "Warning: ") + m.words, TypeRole::ui_sm, ix, iw,
                          m.error ? Colour::rot : Colour::ember);
              }
            }
            // The draft: its notes, its button and why it is not available now, Use all, and a notice.
            if (ed.draft && editable) {
              y += std::round(4 * s);
              c.line(ix, y, iw, Colour::rule);
              y += gap;
              const std::size_t cap = ed.notes_max.value_or(400);
              const bool editing_notes = edit_.kind == EditKind::editor_notes && edit_.id == eid + "/notes";
              const std::string& notes = editing_notes ? edit_.field.text() : st.notes;
              c.text(ed.notes_label.value_or("Notes for the draft"), TypeRole::ui, ix, y, iw * 2 / 3, Colour::ink_hi, alpha);
              const std::string count = std::to_string(count_chars(notes)) + " / " + std::to_string(cap);
              const float cw = c.width(count, TypeRole::ui_sm);
              c.text(count, TypeRole::ui_sm, ix + iw - cw, y, cw + 1, Colour::ink_faint, alpha);
              y += body_lh + std::round(6 * s);
              y += prose_box(ix, iw, notes, editing_notes, "", alpha, eid + "/notes") + gap;
              const bool blocked = !doc.draft_blocked.empty();
              const float dw = button(ix, y, words_for("draft", "Draft"), 0, "draft", blocked);
              const std::string& why = blocked ? doc.draft_blocked : doc.draft_help;
              float right = ix + iw;
              if (!st.draft.empty()) {
                const std::string words = "Use all";
                const float uw = c.width(words, TypeRole::ui_sm) + std::round(24 * s);
                right -= uw;
                button(right, y, words, 0, "use_all", false);
                right -= gap;
              }
              if (!why.empty()) {
                c.text(why, TypeRole::ui_sm, ix + dw + gap, y + std::round((button_h - small) / 2),
                       std::max(0.0f, right - ix - dw - 2 * gap), blocked ? Colour::ink_body : Colour::ink_mute, alpha);
              }
              y += button_h + gap;
              if (!st.notice.empty()) {
                y += para(st.notice, TypeRole::ui_sm, ix, iw, Colour::ember);
              }
            }
            // The fields.
            const float well_h = std::round(32 * s);
            for (const EditorField& field : doc.fields) {
              // A choice, a pick, a number or a switch stands on its field's own line, at the right (D424).
              const bool on_line = field.kind == FieldKind::choice || field.kind == FieldKind::pick ||
                                   field.kind == FieldKind::number || field.kind == FieldKind::toggle;
              const float line_box_w = std::round(std::min(iw * 0.4f, 280 * s));
              const float tw = on_line ? iw - line_box_w - std::round(24 * s) : iw;  // its words' width
              std::string reference;
              for (const Json& r : field.reference.is_array()    ? field.reference
                                   : field.reference.is_string() ? Json::array({field.reference})
                                                                 : Json::array()) {
                reference += (reference.empty() ? "" : "; ") + r.get<std::string>();
              }
              const std::string reference_label =
                  field.reference_label.empty() ? std::string("For reference") : field.reference_label;
              // What holds while a choice is not set is its unset choice's words.
              const bool unset_said = (field.kind == FieldKind::choice || field.kind == FieldKind::pick) &&
                                      !reference.empty() && (!field.reference.is_array() || field.reference.size() == 1);
              y += std::round(4 * s);
              c.line(ix, y, iw, Colour::rule);
              y += on_line ? std::round(6 * s) : gap;
              const float field_top = y;
              const Json& v = st.value(field);
              const bool locked = !field.locked.empty();
              const std::uint8_t a = locked ? 128 : alpha;
              const std::string fid = eid + "/f/" + field.id;
              const bool editing_it = edit_.kind == EditKind::editor_text && edit_.id == fid;
              // Its label, "Unsaved" if the player changed it, and its count at the right.
              const float lw = c.text(field.label, TypeRole::ui, ix, y, on_line ? tw * 0.8f : iw * 2 / 3, Colour::ink_hi, alpha);
              if (st.edits.count(field.id) != 0) {
                c.text("Unsaved", TypeRole::ui_sm, ix + lw + std::round(10 * s), y + std::round((body_lh - small) / 2),
                       iw / 4, Colour::ember, alpha);
              }
              std::string count;
              bool over = false;
              if (field.kind == FieldKind::line || field.kind == FieldKind::prose) {
                const std::string text = editing_it ? edit_.field.text() : v.is_string() ? v.get<std::string>() : "";
                if (field.max_words != 0) {
                  const std::size_t n = count_words(text);
                  count = std::to_string(n) + " / " + std::to_string(field.max_words) + " words";
                  over = n > field.max_words;
                } else if (field.max_chars != 0) {
                  count = std::to_string(count_chars(text)) + " / " + std::to_string(field.max_chars);
                }
              } else if (field.kind == FieldKind::list && field.max_items != 0) {
                count = std::to_string(v.is_array() ? v.size() : 0) + " / " + std::to_string(field.max_items);
              }
              if (!count.empty()) {
                const float cw = c.width(count, TypeRole::ui_sm);
                c.text(count, TypeRole::ui_sm, ix + iw - cw, y + std::round((body_lh - small) / 2), cw + 1,
                       over ? Colour::ember : Colour::ink_faint, alpha);
              }
              y += body_lh + std::round(4 * s);
              if (!field.help.empty()) {
                y += para(field.help, TypeRole::ui_sm, ix, tw, Colour::ink_mute);
              }
              // Why it is locked, and its reference, read-only and never sent, where its unset choice does not say it:
              // beside a control on its line with the other words (D452), else under it.
              const auto after_words = [&](float w) {
                if (locked) {
                  y += para("Locked: " + field.locked, TypeRole::ui_sm, ix, w, Colour::ink_mute);
                }
                if (!reference.empty() && !(v.is_null() && unset_said)) {
                  y += para(reference_label + ": " + reference, TypeRole::ui_sm, ix, w, Colour::ink_mute);
                }
              };
              if (on_line) {
                after_words(tw);
              } else {
                y += std::round(4 * s);
              }
              // Its control.
              if (field.kind == FieldKind::shown) {
                y += para(value_words(field, v), TypeRole::ui, ix, iw, Colour::ink_body);
              } else if (field.kind == FieldKind::prose) {
                y += prose_box(ix, iw, v.is_string() ? v.get<std::string>() : std::string(), editing_it,
                               v.is_null() ? "Not set here" : "", a, eid + "/f/" + field.id);
              } else if (field.kind == FieldKind::line) {
                const Rect box{ix, y, iw, well_h};
                if (v.is_null() && !editing_it) {
                  draw_field(box, "Not set here", Colour::ink_faint, false, a, TypeRole::ui_sm);
                } else {
                  draw_field(box, v.is_string() ? v.get<std::string>() : std::string(), Colour::ink_body, editing_it, a,
                             TypeRole::ui_sm);
                }
                hit(box, Scope::page, focus_index(FocusKind::editor, fid), box);
                if (page_focus(FocusKind::editor, fid)) {
                  c.focused(box);
                }
                y += well_h;
              } else if (field.kind == FieldKind::list) {
                const bool with_choice = !field.choices.empty() || !field.choices_from.empty();
                const float choice_w = with_choice ? std::round(std::min(iw * 0.3f, 220 * s)) : 0;
                const std::size_t n = v.is_array() ? v.size() : 0;
                for (std::size_t i = 0; i < n; ++i) {
                  const ListItem item = list_item(v[i]);
                  const std::string id = eid + "/i/" + field.id + "/" + std::to_string(i);
                  const bool item_locked = locked || !item.locked.empty();
                  const std::uint8_t ia = item_locked ? 128 : alpha;
                  const bool editing_item = edit_.kind == EditKind::editor_text && edit_.id == id;
                  const Rect row{ix, y, iw, well_h};
                  if (with_choice) {
                    const Rect cbox{ix, y, choice_w, well_h};
                    c.fill(cbox, Colour::ground_3, rr, ia);
                    c.text(choice_label(field, item.choice), TypeRole::ui_sm, cbox.x + std::round(10 * s),
                           y + std::round((well_h - small) / 2), choice_w - std::round(20 * s), Colour::gold, ia);
                  }
                  const Rect box{ix + choice_w + (with_choice ? gap : 0), y, iw - choice_w - (with_choice ? gap : 0), well_h};
                  draw_field(box, item.text, Colour::ink_body, editing_item, ia, TypeRole::ui_sm);
                  hit(row, Scope::page, focus_index(FocusKind::editor, id), box);
                  if (page_focus(FocusKind::editor, id)) {
                    c.focused(row);
                  }
                  y += well_h + std::round(4 * s);
                  if (!item.locked.empty()) {
                    y += para("Locked: " + item.locked, TypeRole::ui_sm, ix, iw, Colour::ink_mute);
                  }
                  message_lines(field.id, i, ix, iw);
                }
                if (!locked && (field.max_items == 0 || n < field.max_items)) {
                  const std::string id = eid + "/add/" + field.id;
                  const Rect add{ix, y, std::round(120 * s), button_h};
                  c.text("+ Add", TypeRole::ui_sm, add.x, add.y + std::round((button_h - small) / 2), add.w, Colour::gold,
                         alpha);
                  hit(add, Scope::page, focus_index(FocusKind::editor, id));
                  if (page_focus(FocusKind::editor, id)) {
                    c.focused(add);
                  }
                  y += button_h;
                } else if (n == 0) {
                  y += para("No items.", TypeRole::ui_sm, ix, iw, Colour::ink_mute);
                }
              } else {
                // A choice, a pick, a number or a switch: its value in a well, two chevrons for ← →.
                const float words_h = y - field_top;
                const Rect box{ix + iw - line_box_w, field_top + std::round(std::max(0.0f, words_h - well_h) / 2),
                               line_box_w, well_h};
                c.fill(box, Colour::ground_well, rr, a);
                c.stroke(box, Colour::edge, edge_w, rr, a);
                c.text(v.is_null() && unset_said ? reference_label + ": " + reference : value_words(field, v),
                       TypeRole::ui_sm, box.x + std::round(10 * s), box.y + std::round((well_h - small) / 2),
                       box.w - std::round(50 * s), v.is_null() ? Colour::ink_mute : Colour::ink_body, a);
                c.chevron(box.right() - std::round(26 * s), box.y + well_h / 2, Facing::left, Colour::ink_mute, a);
                c.chevron(box.right() - std::round(13 * s), box.y + well_h / 2, Facing::right, Colour::ink_mute, a);
                y = std::max(y, box.bottom());
                hit(Rect{ix, field_top, iw, y - field_top}, Scope::page, focus_index(FocusKind::editor, fid), box);
                if (page_focus(FocusKind::editor, fid)) {
                  c.focused(box);
                }
              }
              y += std::round(6 * s);
              if (!on_line) {
                after_words(iw);
              }
              message_lines(field.id, std::nullopt, ix, iw);
              // A draft's proposal for it: its words, then Use this and Keep mine.
              if (const auto proposal = st.draft.find(field.id); proposal != st.draft.end()) {
                y += std::round(4 * s);
                const float top = y;
                const std::size_t ground_at = out.items.size();
                y += gap;
                c.text("Draft", TypeRole::eyebrow, ix + gap, y, iw / 3, Colour::gold);
                y += line_height(TypeRole::eyebrow, s) + std::round(4 * s);
                y += para(value_words(field, proposal->second), TypeRole::ui, ix + gap, iw - 2 * gap, Colour::ink_body);
                y += std::round(6 * s);
                const float uw = button(ix + gap, y, "Use this", 1, "use/" + field.id, false);
                button(ix + gap + uw + gap, y, "Keep mine", 0, "keep/" + field.id, false);
                y += button_h + gap;
                Item ground;
                ground.shape = Shape::fill;
                ground.colour = Colour::tint_select;
                ground.clip = c.clip;
                ground.rect = Rect{ix, top, iw, y - top};
                ground.radius = rr;
                out.insert(ground_at, {ground});
              }
            }
            stop_lead = 0;
            if (editable && c.focus_found && !focus_before_bar) {
              focus_lead = std::max(focus_lead, bar_h);
            }
            if (bar_h > 0) {
              const Rect bar{x0 + edge_w, editable ? std::max(bar_top, std::min(page_area.y, y - bar_h)) : bar_top,
                             content_w - 2 * edge_w, bar_h};
              const bool held = bar.y > bar_top;  // over the fields, none of which takes a press under it
              if (held) {
                c.fill(bar, Colour::ground_2);
                c.line(ix, bar.bottom(), iw, Colour::rule);
                const auto below = [&](Rect& r) {
                  const float bottom = r.bottom();
                  r.y = std::max(r.y, bar.bottom());
                  r.h = std::max(0.0f, bottom - r.y);
                };
                for (std::size_t h = under_bar; h < hits_.size(); ++h) {
                  below(hits_[h].rect);
                  below(hits_[h].reach);
                }
                if (edit_.id.rfind(eid + "/", 0) == 0) {
                  below(edit_box_);  // the field typed into, likewise: a press on Save is Save's
                }
              }
              const float after_bar = y;
              stop_pinned = held && bar.y >= page_area.y;
              const bool focus_before = c.focus_found;
              if (st.conflict) {
                const Rect band{ix, bar.y, iw, band_h};
                c.fill(band, Colour::rot_fill, rr);
                y = band.y + std::round(7 * s) + std::round(std::max(0.0f, button_h - body_lh) / 2);
                para(conflict, TypeRole::ui, band.x + std::round(12 * s), conflict_w, Colour::ink_hi);
                button(band.right() - reload_w - std::round(7 * s), band.y + std::round(7 * s), reload, 0, "reload", false);
              }
              if (answered) {
                y = bar.bottom() - answer_h;
                para(st.top, TypeRole::ui_sm, ix, iw, errors ? Colour::rot : Colour::ink_body);
              }
              y = after_bar;
              const float line_top = bar.y + row_top;
              const float state_y = editable && one_row ? line_top + std::round((button_h - small) / 2) : line_top;
              const float state_room = one_row ? iw - bar_buttons_w : iw;
              float sx = ix;
              if (!doc.state_word.empty()) {
                const float dot = std::round(8 * s);
                const Colour ink = doc.state_tone == "moss"    ? Colour::moss
                                   : doc.state_tone == "ember" ? Colour::ember
                                   : doc.state_tone == "rot"   ? Colour::rot
                                                               : Colour::glint;
                c.circle(Rect{sx, state_y + std::round((small - dot) / 2), dot, dot}, ink, alpha);
                sx += dot_w;
                sx += c.text(doc.state_word, TypeRole::ui_sm, sx, state_y, state_room, Colour::ink_body, alpha) +
                      std::round(12 * s);
              }
              if (!doc.state_line.empty()) {
                sx += c.text(doc.state_line, TypeRole::ui_sm, sx, state_y,
                             std::max(0.0f, ix + state_room - sx - unsaved_w), Colour::ink_mute, alpha) +
                      std::round(16 * s);
              }
              if (st.dirty()) {
                c.text(unsaved, TypeRole::ui_sm, sx, state_y, unsaved_w, Colour::ember, alpha);
              }
              float bx = one_row && stated ? ix + iw - bar_buttons_w : ix;
              for (const BarButton& b_of : bar_buttons) {
                bx += button(bx, bar.bottom() - answer_h - bar_pad - button_h, b_of.words, b_of.tone, b_of.rest, false) + gap;
              }
              if (c.focus_found && !focus_before) {
                focus_pinned = stop_pinned;
              }
              stop_pinned = false;
            }
            y += std::round(8 * s);
            continue;
          }
          if (block.kind == protocol::BlockKind::upload) {
            // An upload (D226): a file is chosen and sent from the browser view on this PC alone (§7.2 item 18); the
            // game has no file picker, so the menu says where, by the block's own label.
            const std::string label = block.submit.value_or("Add a file");
            c.text(label + ": in the browser view on this PC.", TypeRole::ui_sm, x0 + card_pad, y + std::round(12 * s),
                   content_w - 2 * card_pad, Colour::ink_mute);
            y += row_h;
            continue;
          }
          if (block.kind == protocol::BlockKind::document) {
            draw_doc(topic_of(block), x0 + card_pad, content_w - 2 * card_pad, true);
            continue;
          }
          if (block.kind == protocol::BlockKind::form) {
            // A form (D195): a row a field, its label at the left and GraceUI's own field at the right (G38 (a)), then
            // its button at the right; the space's refusal under it.
            const std::string form = form_of(block, section, b, advanced);
            const std::uint8_t alpha = block_greyed(&block) ? 128 : 255;
            const float field_w = std::round(std::min((content_w - 2 * card_pad) * 0.6f, 560 * s));
            for (const protocol::FormField& field : block.fields.value_or(std::vector<protocol::FormField>{})) {
              const std::string id = form + "/" + field.id;
              if (field.prose.value_or(false)) {
                // A prose field (D251): its label above, the editor's prose well under it, several lines wrapped.
                const float rx = x0 + card_pad;
                const float rw = content_w - 2 * card_pad;
                c.line(rx, y, rw, Colour::rule);
                c.text(field.label, TypeRole::ui, rx, y + std::round(10 * s), rw, Colour::ink_hi, alpha);
                const float wy = y + std::round(10 * s + line_height(TypeRole::ui, s) + 6 * s);
                const float h = prose_well(rx, wy, rw, form_value(id),
                                           edit_.kind == EditKind::form_field && edit_.id == id,
                                           field.example.value_or(""), alpha,
                                           FocusKind::form_field, id);
                y = wy + h + std::round(12 * s);
                continue;
              }
              const Rect row{x0 + card_pad, y, content_w - 2 * card_pad, row_h};
              if (hovered(row)) {
                c.fill(row, Colour::tint_hover);
              }
              c.line(row.x, row.y, row.w, Colour::rule);
              c.text(field.label, TypeRole::ui, row.x, y + std::round((row_h - line_height(TypeRole::ui, s)) / 2),
                     row.w - field_w - std::round(24 * s), Colour::ink_hi, alpha);
              const Rect box{row.right() - field_w, y + std::round((row_h - 28 * s) / 2), field_w, std::round(28 * s)};
              draw_field(box, form_value(id), Colour::ink_body, edit_.kind == EditKind::form_field && edit_.id == id,
                         alpha, TypeRole::ui_sm);
              if (field.example && form_value(id).empty()) {
                draw_example(box, *field.example, alpha);
              }
              hit(row, Scope::page, focus_index(FocusKind::form_field, id), box);
              if (page_focus(FocusKind::form_field, id)) {
                c.focused(box);
              }
              y += row_h;
            }
            const std::string words = running("submit:" + form) ? "Working…" : block.submit.value_or("Send");
            const float w = c.width(words, TypeRole::ui) + std::round(32 * s);
            const Rect button{x0 + content_w - card_pad - w, y + std::round(10 * s), w, std::round(32 * s)};
            paint_button(button, "submit:" + form, Tone::primary, words, TypeRole::ui, alpha, std::round(16 * s),
                         block_greyed(&block) ? greyed_words(current().id) : std::string());
            hit(button, Scope::page, focus_index(FocusKind::form_submit, form));
            if (page_focus(FocusKind::form_submit, form)) {
              c.focused(button);
            }
            y += std::round(52 * s);
            if (const auto refusal = refusals_.find(form); refusal != refusals_.end()) {
              y += draw_wrapped(refusal->second, TypeRole::ui_sm, x0 + card_pad, y - std::round(4 * s),
                                content_w - 2 * card_pad, Colour::rot);
            }
            continue;
          }
          if (block.kind == protocol::BlockKind::component) {
            const float inner_x = x0 + card_pad;
            const float inner_w = content_w - 2 * card_pad;
            // A sentence stands close under what is above it (D433): its section's label, or another block.
            const float lead = std::round((b == 0 && !advanced && !block.filter_bar ? 4 : 10) * s);
            const float trail = std::round(8 * s);
            const auto one_line = [&](const std::string& words, Colour ink) {
              c.text(words, TypeRole::ui_sm, inner_x, y + lead, inner_w, ink);
              y += lead + std::round(line_height(TypeRole::ui_sm, s)) + trail;
            };
            if (block.component == protocol::Component::statement) {
              // A statement: its own words, from the page data (§2.5).
              const Json* props = block.props ? &*block.props : nullptr;
              if (props != nullptr && props->is_object() && props->contains("text") && (*props)["text"].is_string()) {
                // Wrapped to the card (D261).
                y += lead + trail + draw_wrapped((*props)["text"].get<std::string>(), TypeRole::ui, inner_x, y + lead,
                                                 inner_w, Colour::ink_body);
              }
              continue;
            }
            if (block.component == protocol::Component::graph) {
              // A graph (D362): nothing until its topic is published (invariant 2).
              const std::string id = prop_text(block, "graph");
              const protocol::GraphInfo* info = graph_info(id);
              if (GraphState* st = info != nullptr ? graph_read(id, block) : nullptr; st != nullptr) {
                y = draw_graph(id, *info, *st, inner_x, y, inner_w);
              }
              continue;
            }
            if (block.component == protocol::Component::map) {
              // A map (D301, D303): nothing until its revision is published (invariant 2); then the host's texture,
              // fitted whole at first, moved and zoomed, with a line under it saying how far.
              const std::string id = prop_text(block, "map");
              const auto body = block.topic ? topics_.find(*block.topic) : topics_.end();
              if (id.empty() || body == topics_.end() || !body->second.is_object() || !body->second.contains("rev")) {
                continue;
              }
              const auto have = map_textures_.find(id);
              if (have == map_textures_.end() || have->second.picture == MapPicture::drawing) {
                one_line("Drawing the map.", Colour::ink_mute);
                continue;
              }
              if (have->second.picture == MapPicture::unavailable || have->second.width == 0 ||
                  have->second.height == 0) {
                one_line("Shown in the browser view.", Colour::ink_mute);
                continue;
              }
              const MapTexture& tex = have->second;
              const float fw = inner_w;
              const float fh = std::round(std::max(120 * s, std::min(fw * 0.75f, H * 0.6f)));
              const Rect frame{inner_x, y + std::round(8 * s), fw, fh};
              map_frames_[id] = frame;
              // The relief (D305): the land under the map's orbit camera, its texture on it, farthest first, clipped
              // to the frame within the page; the browser's ground colour behind it, where the tilted land ends.
              MapCamera& cam = map_cameras_[id];
              const ReliefField* field = tex.relief.get();
              c.fill(frame, Colour::ground_1);
              if (field != nullptr) {
                if (!cam.placed) {
                  cam.orbit = relief_home(*field, fw / fh);
                  cam.placed = true;
                }
                cam.orbit = relief_clamp(cam.orbit, *field);
                const Rect& outer = out.clips[c.clip];
                const float cx0 = std::max(frame.x, outer.x);
                const float cy0 = std::max(frame.y, outer.y);
                const float cx1 = std::min(frame.right(), outer.right());
                const float cy1 = std::min(frame.bottom(), outer.bottom());
                if (cx1 > cx0 && cy1 > cy0 && out.clips.size() < 0xFFFF) {
                  out.clips.push_back(Rect{cx0, cy0, cx1 - cx0, cy1 - cy0});
                  Item mesh = relief_mesh(*field, cam.orbit, frame, tex.texture, out);
                  mesh.clip = static_cast<std::uint16_t>(out.clips.size() - 1);
                  out.items.push_back(mesh);
                  // Its layers (D312), over the land in the frame's clip.
                  const std::uint16_t page_clip = c.clip;
                  c.clip = mesh.clip;
                  draw_map_layers(id, *field, cam.orbit, frame);
                  c.clip = page_clip;
                }
              }
              c.stroke(frame, Colour::rule, std::max(1.0f, std::round(s)));
              hit(frame, Scope::page, focus_index(FocusKind::map, id));
              if (page_focus(FocusKind::map, id)) {
                c.focused(frame);
              }
              y = frame.bottom() + std::round(6 * s);
              // The view in words (D305): which way it faces and its tilt, then how near; while the walk is on, its
              // item (D312).
              const auto walked = map_layer_state_.find(id);
              std::string words = field != nullptr ? relief_status(cam.orbit) : std::string();
              if (walked != map_layer_state_.end() && walked->second.walking) {
                words = map_walk_words(walked->second);
              }
              const float zoom = field != nullptr ? relief_zoom(cam.orbit, *field, fw / fh) : 1.0f;
              char near[48];
              if (zoom <= 1.05f) {
                std::snprintf(near, sizeof near, "The whole map.");
              } else {
                std::snprintf(near, sizeof near, "Zoomed in %g times.", std::round(zoom * 10) / 10);
              }
              if (walked == map_layer_state_.end() || !walked->second.walking) {
                words += words.empty() ? near : std::string(" ") + near;
              }
              c.text(words, TypeRole::ui_sm, inner_x, y, inner_w, Colour::ink_mute);
              y += std::round(line_height(TypeRole::ui_sm, s)) + std::round(6 * s);
              y = draw_map_legend(id, inner_x, y, inner_w);
              continue;
            }
            if (!block.component || !drawn_in_game(*block.component)) {
              one_line("Shown in the browser view.", Colour::ink_mute);
              continue;
            }
            const Drawn shown = drawn(block);
            const Json* body = shown.body;
            const std::string none = !shown.published && unsaid(topic_of(block)) ? std::string()
                                                                                 : empty_words(block, shown.published);  // D186
            if (is_stream(block)) {
              // A stream (D257): the newest rows the menu holds, each its time and its line, the line wrapped; a live
              // feed newest first, a log tail so if it says so (D187); filtered by its bar, if it has one.
              const Json* rows = body != nullptr && body->contains("rows") && (*body)["rows"].is_array()
                                     ? &(*body)["rows"]
                                     : nullptr;
              const Bar stream_bar = bar_of_table(block);
              if (stream_bar) {
                y = draw_bar(stream_bar, inner_x, y + std::round(4 * s), inner_w);
              }
              // A live feed's new rows (§3.10, D325): those that came after the first rows the view drew of it, each
              // arrival tinted under its rows, held a second and faded by the present thread; none with Reduce motion.
              // Counted from the rows it holds, whatever its bar shows of them.
              const FeedSeen* seen = block.component == protocol::Component::live_feed && block.topic &&
                                             !reduce_motion_ && rows != nullptr && !rows->empty()
                                         ? &see_feed(page.id, *block.topic, *rows)
                                         : nullptr;
              std::vector<std::size_t> order;
              if (rows != nullptr) {
                for (const std::size_t r : shown_rows(block, *rows)) {
                  if ((*rows)[r].is_object() && !cell_words((*rows)[r], "line").empty()) {
                    order.push_back(r);
                  }
                }
              }
              const bool newest_first = block.component == protocol::Component::live_feed ||
                                        (block.props && block.props->is_object() && block.props->contains("newest_first") &&
                                         (*block.props)["newest_first"] == true);
              if (newest_first) {
                std::reverse(order.begin(), order.end());
              }
              if (order.empty()) {
                const bool narrowed = stream_bar && rows != nullptr && !rows->empty();
                one_line(narrowed ? std::string("Nothing matches these filters.") : none, Colour::ink_mute);
                continue;
              }
              const float lh = std::round(line_height(TypeRole::ui_sm, s));
              // The times' column: 96 px, or as wide as the widest time needs, one with its date (D465), to two fifths.
              float time_w = 96 * s;
              for (const std::size_t r : order) {
                time_w = std::max(time_w, c.width(cell_words((*rows)[r], "time"), TypeRole::ui_sm) + 16 * s);
              }
              time_w = std::round(std::min(time_w, std::max(96 * s, inner_w * 0.4f)));
              y += std::round(6 * s);
              const auto arrival = [&](const Json& row) -> std::ptrdiff_t {
                const std::optional<std::uint64_t> at = seen != nullptr ? seq_of(row) : std::nullopt;
                if (!at) {
                  return -1;
                }
                const std::uint64_t seq = *at;
                for (std::size_t b = seen->born.size(); b-- > 0;) {
                  if (seq >= seen->born[b].first) {
                    return now_ms_ < seen->born[b].second + kTintMs ? static_cast<std::ptrdiff_t>(b) : -1;
                  }
                }
                return -1;
              };
              std::ptrdiff_t group = -1;  // the arrival the rows drawn since group_at belong to
              std::size_t group_at = 0;
              float group_top = 0;
              const auto end_group = [&](float bottom) {
                if (group < 0) {
                  return;
                }
                if (out.tint_count >= DisplayList::kTints) {
                  group = -1;  // a page's ninth tint and after are not drawn: the present thread could not fade them
                  return;
                }
                Item tint;
                tint.shape = Shape::fill;
                tint.colour = Colour::tint_select;
                tint.clip = c.clip;
                tint.rect = Rect{inner_x - std::round(8 * s), group_top - std::round(3 * s),
                                 inner_w + std::round(16 * s), bottom - group_top + std::round(6 * s)};
                tint.radius = std::round(tokens::radius::control * s);
                out.insert(group_at, {tint});
                out.tints[out.tint_count++] = {static_cast<std::uint32_t>(group_at),
                                               seen->born[static_cast<std::size_t>(group)].second};
                group = -1;
              };
              for (const std::size_t r : order) {
                const Json& row = (*rows)[r];
                const std::ptrdiff_t from = arrival(row);
                if (from != group) {
                  end_group(y - std::round(4 * s));
                  if (from >= 0) {
                    group = from;
                    group_at = out.items.size();
                    group_top = y;
                  }
                }
                c.text(cell_words(row, "time"), TypeRole::ui_sm, inner_x, y, time_w - std::round(8 * s), Colour::ink_faint);
                const float lx = inner_x + time_w;
                const float lw = inner_w - time_w;
                const std::string line = cell_words(row, "line");
                std::string run;
                std::size_t at = 0;
                while (at <= line.size()) {
                  const std::size_t end = std::min(line.find(' ', at), line.size());
                  const std::string_view word = std::string_view(line).substr(at, end - at);
                  std::string tried = run.empty() ? std::string(word) : run + " " + std::string(word);
                  if (!run.empty() && c.width(tried, TypeRole::ui_sm) > lw) {
                    c.text(run, TypeRole::ui_sm, lx, y, lw, Colour::ink_body);
                    y += lh;
                    run = std::string(word);
                  } else {
                    run = std::move(tried);
                  }
                  at = end + 1;
                }
                c.text(run, TypeRole::ui_sm, lx, y, lw, Colour::ink_body);
                y += lh + std::round(4 * s);
              }
              end_group(y - std::round(4 * s));
              y += std::round(6 * s);
              continue;
            }
            if (block.component != protocol::Component::table) {
              // A component of a state topic (D184): what its topic's body holds, as the browser view draws it, or
              // the empty state while it holds nothing (invariant 2).
              const auto objects = [&](const char* field) {
                std::vector<const Json*> out;
                if (body != nullptr && body->contains(field) && (*body)[field].is_array()) {
                  for (const Json& item : (*body)[field]) {
                    if (item.is_object()) {
                      out.push_back(&item);
                    }
                  }
                }
                return out;
              };
              const auto words = [](const Json& item, const char* field) { return cell_words(item, field); };
              if (block.component == protocol::Component::report_preview) {
                // A report's preview (G44, D251): a part a card with its label, an optional one's switch at its right;
                // each field of a part that is in: its label, then its value, a code field's lines in the mono face.
                const auto parts = objects("parts");
                if (parts.empty()) {
                  one_line(none, Colour::ink_mute);
                  continue;
                }
                const float edge_w = std::round(tokens::kGrace.size.edge_width * s);
                // Its Copy and Save (D263): greyed, with the space's blocked words under them if any, until it has
                // published a text to share; then the space's words after a Save, or its refusal's. Their bar stays at
                // the page's foot while the report is read, and comes to rest at its end (D417).
                const bool shares = block.share && block.topic;
                std::string under;
                const Json* share = shares ? shared(block, under) : nullptr;
                Colour under_ink = Colour::ink_mute;
                if (shares && block.share->save && share != nullptr) {
                  const std::string id = *block.topic + "/save";
                  if (const auto refusal = share_refused_.find(id); refusal != share_refused_.end()) {
                    under = refusal->second;
                    under_ink = Colour::rot;
                  } else if (const auto said = share_said_.find(id); said != share_said_.end()) {
                    under = said->second;
                  }
                }
                const float bh = std::round(28 * s);
                const float under_h = static_cast<float>(wrapped_lines(under, TypeRole::ui_sm, inner_w)) *
                                      std::round(line_height(TypeRole::ui_sm, s));
                const float bar_h = !shares ? 0.0f
                                            : std::round(8 * s) + bh + std::round(8 * s) +
                                                  (under.empty() ? 0.0f : under_h + std::round(6 * s));
                const float parts_from = y;
                const std::size_t parts_hits = hits_.size();
                const bool focus_before = c.focus_found;
                stop_foot = bar_h;
                for (const Json* part : parts) {
                  const std::string id = words(*part, "id");
                  const std::string label = words(*part, "label");
                  if (id.empty() || label.empty()) {
                    continue;
                  }
                  const bool optional = part->contains("optional") && (*part)["optional"] == true;
                  const bool included = !optional || !(part->contains("included") && (*part)["included"] == false);
                  const Rect head{inner_x, y, inner_w, row_h};
                  c.line(head.x, head.y, head.w, Colour::rule);
                  c.text(label, TypeRole::ui, head.x, y + std::round((row_h - line_height(TypeRole::ui, s)) / 2),
                         head.w / 2, included ? Colour::ink_hi : Colour::ink_mute);
                  if (optional && block.command) {
                    const std::string fid = *block.topic + "/" + id;
                    const Rect control{head.right() - std::round(40 * s), y + std::round((row_h - 22 * s) / 2),
                                       std::round(40 * s), std::round(22 * s)};
                    const std::string state = included ? "Included" : "Left out";
                    const float word_w = c.width(state, TypeRole::ui_sm);
                    c.text(state, TypeRole::ui_sm, control.x - std::round(12 * s) - word_w,
                           y + std::round((row_h - line_height(TypeRole::ui_sm, s)) / 2), word_w + 1, Colour::ink_body);
                    c.toggle(control, included, s);
                    hit(head, Scope::page, focus_index(FocusKind::part, fid), control);
                    if (page_focus(FocusKind::part, fid)) {
                      c.focused(control);
                    }
                  }
                  y += row_h;
                  if (!included) {
                    continue;  // a part left out: its fields hidden
                  }
                  const float label_w = std::round(inner_w * 0.3f);
                  if (part->contains("fields") && (*part)["fields"].is_array()) {
                    for (const Json& field : (*part)["fields"]) {
                      if (!field.is_object() || words(field, "label").empty()) {
                        continue;
                      }
                      const bool code = field.contains("code") && field["code"] == true;
                      const std::string value = words(field, "value");
                      c.text(words(field, "label"), TypeRole::ui_sm, inner_x, y + std::round(4 * s), label_w,
                             Colour::ink_mute);
                      const TypeRole role = code ? TypeRole::num : TypeRole::ui_sm;
                      const float lh = line_height(role, s);
                      const float vw = inner_w - label_w;
                      std::string_view rest(value);
                      float fy = y + std::round(4 * s);
                      const auto put = [&](std::string_view line, float in = 0.0f) {
                        c.text(line, role, inner_x + label_w + in, fy, vw - in, Colour::ink_body);
                        fy += lh;
                      };
                      if (code) {
                        // A code field's lines wrapped as a document's code is (D332), what follows a break indented.
                        CodeWrap wrapped;
                        const float indent = std::round(c.width("  ", TypeRole::num));
                        wrap_code(value, std::max(1.0f, vw), indent, wrapped);
                        for (const CodeWrap::Line& line : wrapped.lines) {
                          put(std::string_view(wrapped.text).substr(line.begin, line.end - line.begin),
                              line.continued ? indent : 0.0f);
                        }
                        rest = {};
                      }
                      while (!code) {
                        // Its line breaks kept, its words wrapped to its column, so that every word of it shows
                        // (EldenNet's "What happened", up to 2000 characters).
                        const std::size_t nl = rest.find('\n');
                        const std::string_view line = rest.substr(0, nl);
                        {
                          std::string run;
                          std::size_t at = 0;
                          while (at <= line.size()) {
                            const std::size_t end = std::min(line.find(' ', at), line.size());
                            const std::string_view word = line.substr(at, end - at);
                            std::string tried = run.empty() ? std::string(word) : run + " " + std::string(word);
                            if (!run.empty() && c.width(tried, role) > vw) {
                              put(run);
                              run = std::string(word);
                            } else {
                              run = std::move(tried);
                            }
                            at = end + 1;
                          }
                          put(run);
                        }
                        if (nl == std::string_view::npos) {
                          break;
                        }
                        rest.remove_prefix(nl + 1);
                      }
                      y = fy + std::round(6 * s);
                    }
                  }
                  y += std::round(6 * s);
                }
                stop_foot = 0;
                if (c.focus_found && !focus_before) {
                  focus_foot = bar_h;
                }
                if (shares) {
                  const float rest = std::max(parts_from, std::min(y, page_area.bottom() - bar_h));
                  const Rect bar{x0 + edge_w, rest, content_w - 2 * edge_w, bar_h};
                  const bool held = bar.y < y;  // over the parts, none of which takes a press under it
                  if (held) {
                    c.fill(bar, Colour::ground_2);
                    const auto above = [&](Rect& r) { r.h = std::max(0.0f, std::min(r.bottom(), bar.y) - r.y); };
                    for (std::size_t i = parts_hits; i < hits_.size(); ++i) {
                      above(hits_[i].rect);
                      above(hits_[i].reach);
                    }
                  }
                  c.line(inner_x, bar.y, inner_w, Colour::rule);
                  stop_pinned = held && bar.bottom() <= page_area.bottom();
                  const bool inert = share == nullptr || block_greyed(&block);
                  const float rr = std::round(tokens::radius::control * s);
                  float bx = inner_x;
                  const float by = bar.y + std::round(8 * s);
                  const auto share_button = [&](const std::string& id, const std::string& label) {
                    const float w = c.width(label, TypeRole::ui_sm) + std::round(24 * s);
                    const Rect button{bx, by, w, bh};
                    if (inert) {
                      c.stroke(button, Colour::rule, edge_w, rr);
                      c.text(label, TypeRole::ui_sm, button.x + std::round(12 * s),
                             button.y + std::round((bh - line_height(TypeRole::ui_sm, s)) / 2), w, Colour::ink_mute);
                    } else {
                      paint_button(button, "share:" + id, Tone::plain, label, TypeRole::ui_sm, 255, std::round(12 * s));
                      hit(button, Scope::page, focus_index(FocusKind::share, id));
                      if (page_focus(FocusKind::share, id)) {
                        c.focused(button);
                        focus_pinned = stop_pinned;
                      }
                    }
                    bx += w + std::round(12 * s);
                  };
                  if (block.share->copy.value_or(false)) {
                    const std::string id = *block.topic + "/copy";
                    const auto until = copied_until_.find(id);
                    share_button(id, until != copied_until_.end() && now_ms_ < until->second ? "Copied" : "Copy");
                  }
                  if (block.share->save) {
                    const std::string id = *block.topic + "/save";
                    share_button(id, share_busy_.contains(id) ? "Saving…" : "Save");
                  }
                  stop_pinned = false;
                  draw_wrapped(under, TypeRole::ui_sm, inner_x, by + bh + std::round(8 * s), inner_w, under_ink);
                  y += bar_h;
                }
                continue;
              }
              if (block.component == protocol::Component::computed_sentence) {
                const std::string sentence = body != nullptr ? cell_words(*body, "sentence") : std::string();
                if (sentence.empty()) {
                  one_line(none, Colour::ink_mute);
                  continue;
                }
                // Wrapped to the card (D260), as D251's preview fields are.
                y += lead + trail + draw_wrapped(sentence, TypeRole::ui_sm, inner_x, y + lead, inner_w, Colour::ink_body);
                continue;
              }
              if (block.component == protocol::Component::stat_tiles) {
                std::vector<const Json*> tiles;
                for (const Json* t : objects("tiles")) {
                  if (!words(*t, "label").empty() && !words(*t, "value").empty()) {
                    tiles.push_back(t);
                  }
                }
                if (tiles.empty()) {
                  one_line(none, Colour::ink_mute);
                  continue;
                }
                const float gap = std::round(12 * s);
                const float tile_w = std::floor((inner_w - gap * static_cast<float>(tiles.size() - 1)) /
                                                static_cast<float>(tiles.size()));
                const float tile_h = std::round(84 * s);
                for (std::size_t i = 0; i < tiles.size(); ++i) {
                  const Rect tile{inner_x + (tile_w + gap) * static_cast<float>(i), y + std::round(6 * s), tile_w,
                                  tile_h - std::round(12 * s)};
                  c.fill(tile, Colour::ground_3, std::round(tokens::radius::control * s));
                  const float pad = std::round(12 * s);
                  c.text(words(*tiles[i], "label"), TypeRole::ui_sm, tile.x + pad, tile.y + std::round(8 * s),
                         tile.w - 2 * pad, Colour::ink_mute);
                  const std::string value = words(*tiles[i], "value");
                  const float value_y = tile.y + std::round(8 * s) + line_height(TypeRole::ui_sm, s);
                  c.text(value, TypeRole::display_md, tile.x + pad, value_y, tile.w - 2 * pad, Colour::ink_hi);
                  // Its unit after it in the small face, as the browser's tile__unit (D260), on the value's foot.
                  if (const std::string unit = words(*tiles[i], "unit"); !unit.empty()) {
                    const float unit_x = tile.x + pad + c.width(value, TypeRole::display_md) + std::round(6 * s);
                    const float unit_y = value_y + line_height(TypeRole::display_md, s) -
                                         line_height(TypeRole::ui_sm, s) - std::round(2 * s);
                    if (unit_x < tile.right() - pad) {
                      c.text(unit, TypeRole::ui_sm, unit_x, unit_y, tile.right() - pad - unit_x, Colour::ink_mute);
                    }
                  }
                }
                y += tile_h;
                continue;
              }
              if (block.component == protocol::Component::transcript) {
                // Who said what (D427): names at the left with their lines beside them, or over them in a narrow card;
                // the player's own on a ground of their own, a line of nobody's a note.
                const std::vector<TranscriptTurn> turns = body != nullptr ? transcript_turns(*body) : std::vector<TranscriptTurn>();
                if (turns.empty()) {
                  one_line(none, Colour::ink_mute);
                  continue;
                }
                const float pad = std::round(8 * s);
                const float gap = std::round(16 * s);
                const bool columns = inner_w >= 576 * s;
                const float name_x = inner_x + pad;
                const float name_w = columns ? std::round(208 * s) : inner_w - 2 * pad;
                const float text_x = columns ? name_x + name_w + gap : name_x;
                const float right = inner_x + inner_w - pad;
                const float when_most = std::floor((right - text_x) / 3);  // a longer time takes more lines (D427)
                const float ui_lh = std::round(line_height(TypeRole::ui, s));
                const float when_y = std::round((line_height(TypeRole::ui, s) - line_height(TypeRole::ui_sm, s)) / 2);
                for (std::size_t t = 0; t < turns.size(); ++t) {
                  const TranscriptTurn& turn = turns[t];
                  const float top = y;
                  const std::size_t under = out.items.size();
                  y += pad;
                  float name_h = 0;
                  if (!turn.who.empty()) {
                    name_h = draw_wrapped(turn.who, TypeRole::ui, name_x, y, name_w,
                                          turn.own ? Colour::gold_hi : Colour::ink_hi);
                    if (!turn.to.empty()) {
                      const std::string to = "\u203a " + turn.to;
                      const float after = c.width(turn.who, TypeRole::ui) + std::round(6 * s);
                      if (name_h <= ui_lh && after + c.width(to, TypeRole::ui_sm) <= name_w) {
                        c.text(to, TypeRole::ui_sm, name_x + after, y + when_y, name_w - after + 1, Colour::ink_mute);
                      } else {
                        name_h += draw_wrapped(to, TypeRole::ui_sm, name_x, y + name_h, name_w, Colour::ink_mute);
                      }
                    }
                  }
                  float line_y = columns ? y : y + name_h;
                  const TypeRole role = turn.who.empty() ? TypeRole::ui_sm : TypeRole::ui;
                  for (const TranscriptLine& line : turn.lines) {
                    const float when_w =
                        line.when.empty() ? 0.0f : std::min(std::ceil(c.width(line.when, TypeRole::ui_sm)), when_most);
                    const float text_w = std::min(std::round(608 * s), right - text_x - (when_w > 0 ? when_w + gap : 0.0f));
                    float when_h = 0;
                    if (when_w > 0) {
                      const float down = turn.who.empty() ? 0.0f : when_y;
                      when_h = down + draw_wrapped(line.when, TypeRole::ui_sm, right - when_w, line_y + down, when_w,
                                                   Colour::ink_faint);
                    }
                    line_y += std::max(when_h, draw_wrapped(line.text, role, text_x, line_y, text_w,
                                                            turn.who.empty() ? Colour::ink_mute : Colour::ink_body));
                  }
                  y = std::max(y + name_h, line_y) + pad;
                  if (turn.own) {
                    Item ground;
                    ground.shape = Shape::fill;
                    ground.colour = Colour::tint_select;
                    ground.clip = c.clip;
                    ground.rect = Rect{inner_x, top, inner_w, y - top};
                    out.insert(under, {ground});
                  }
                  if (t > 0) {
                    c.line(inner_x, top, inner_w, Colour::rule);
                  }
                }
                y += pad;
                continue;
              }
              const bool checks = block.component == protocol::Component::check_list;
              std::vector<const Json*> rows;
              for (const Json* item : objects(checks ? "checks" : "items")) {
                if (!words(*item, "label").empty() && (checks || !words(*item, "value").empty())) {
                  rows.push_back(item);
                }
              }
              if (rows.empty()) {
                one_line(none, Colour::ink_mute);
                continue;
              }
              if (b > 0 && blocks[b - 1].component == protocol::Component::table) {
                y += std::round(12 * s);  // right under a table's last row they would read as more of it
              }
              // Lines to read, with nothing on them to press, so lower than a row of controls (D419). Four facts or more,
              // each short, stand in two columns where the card has the room, read across, as the browser's.
              const float fact_h = std::round(32 * s);
              const float col_gap = std::round(32 * s);
              const float col_w = std::floor((inner_w - col_gap) / 2);
              const auto fits = [&](const Json* item) {  // and none cut in its half
                const std::string label = words(*item, "label");
                const std::string value = words(*item, "value");
                return count_chars(label) <= 24 && count_chars(value) <= 32 &&
                       c.width(label, TypeRole::ui) <= col_w * 2 / 5 - std::round(12 * s) &&
                       c.width(value, TypeRole::ui_sm) <= col_w * 3 / 5;
              };
              if (!checks && rows.size() >= 4 && col_w >= 416 * s && std::all_of(rows.begin(), rows.end(), fits)) {
                for (std::size_t k = 0; k < rows.size(); ++k) {
                  const float x = inner_x + (k % 2 == 0 ? 0.0f : col_w + col_gap);
                  c.line(x, y, col_w, Colour::rule);
                  c.text(words(*rows[k], "label"), TypeRole::ui, x, y + std::round((fact_h - line_height(TypeRole::ui, s)) / 2),
                         col_w * 2 / 5 - std::round(12 * s), Colour::ink_hi);
                  c.text(words(*rows[k], "value"), TypeRole::ui_sm, x + std::round(col_w * 2 / 5),
                         y + std::round((fact_h - line_height(TypeRole::ui_sm, s)) / 2), col_w * 3 / 5, Colour::ink_body);
                  if (k % 2 == 1 || k + 1 == rows.size()) {
                    y += fact_h;
                  }
                }
                y += std::round(8 * s);
                continue;
              }
              for (const Json* item : rows) {
                c.line(inner_x, y, inner_w, Colour::rule);
                const float text_y = y + std::round((fact_h - line_height(TypeRole::ui, s)) / 2);
                const float small_y = y + std::round((fact_h - line_height(TypeRole::ui_sm, s)) / 2);
                const float ui_lh = std::round(line_height(TypeRole::ui, s));
                if (checks) {
                  // A check: its state in words and its colour, its label, and its detail after them.
                  const std::string state = words(*item, "state");
                  const char* word = state == "pass" ? "Passed" : state == "warn" ? "Warning" : state == "fail" ? "Failed"
                                                                                                                 : "Waiting";
                  const Colour ink = state == "pass" ? Colour::moss : state == "warn" ? Colour::ember
                                     : state == "fail" ? Colour::rot : Colour::ink_faint;
                  const float word_w = std::round(110 * s);
                  c.text(word, TypeRole::ui_sm, inner_x, small_y, word_w - std::round(8 * s), ink);
                  // Its detail after its label where both have the room, else under it, wrapped: a card in a column is
                  // narrow (D426).
                  const std::string label = words(*item, "label");
                  const std::string detail = words(*item, "detail");
                  const float label_x = inner_x + word_w;
                  const float label_room = inner_w - word_w;
                  const float label_w = c.width(label, TypeRole::ui);
                  const float detail_x = label_w + std::round(16 * s);
                  const bool one = detail.empty() || detail_x + c.width(detail, TypeRole::ui_sm) <= label_room;
                  float grown = draw_wrapped(label, TypeRole::ui, label_x, text_y, label_room, Colour::ink_body) - ui_lh;
                  if (one && !detail.empty()) {
                    c.text(detail, TypeRole::ui_sm, label_x + detail_x, small_y, label_room - detail_x + 1, Colour::ink_mute);
                  } else if (!one) {
                    grown += draw_wrapped(detail, TypeRole::ui_sm, label_x, text_y + grown + ui_lh, label_room,
                                          Colour::ink_mute);
                  }
                  y += std::max(0.0f, grown);
                } else {
                  // A key and its value: the label at the left, the value after the first third, each wrapped to its own
                  // part (D261), the row growing by a line for each after the first.
                  const float label_h = draw_wrapped(words(*item, "label"), TypeRole::ui, inner_x, text_y,
                                                     inner_w / 3 - std::round(12 * s), Colour::ink_hi);
                  const float h = draw_wrapped(words(*item, "value"), TypeRole::ui_sm, inner_x + inner_w / 3, small_y,
                                               inner_w * 2 / 3, Colour::ink_body);
                  y += std::max({0.0f, h - std::round(line_height(TypeRole::ui_sm, s)), label_h - ui_lh});
                }
                y += fact_h;
              }
              y += std::round(8 * s);
              continue;
            }
            const Json* table = table_of(block);
            const Paged* paged = block.page ? paged_of(cell_base(block)) : nullptr;
            if (table == nullptr) {
              // A table read a page at a time asks for its first page (D254), its bar above it (D333); any other, its
              // words until it has rows.
              if (const Bar table_bar = bar_of_table(block); table_bar) {
                y = draw_bar(table_bar, x0 + card_pad, y + std::round(4 * s), content_w - 2 * card_pad);
              }
              one_line(block.page && (paged == nullptr || paged->loading) ? std::string("Loading\u2026") : none,
                       Colour::ink_mute);
              continue;
            }
            // A table in game (D181): a row a row, its first column's words, the others' after them, and a switch
            // column's switch at the right, as a setting's.
            std::vector<std::string> text_columns;
            std::vector<std::string> text_labels;  // each text column's label, for the header line (D260)
            std::vector<bool> text_numeric;        // ... and whether it is numeric: right-aligned in its slot
            std::vector<std::pair<std::string, std::string>> drawer_columns;  // shown in an open row's drawer (D256)
            std::map<std::string, const Json*> column_of;  // each column by its id, for its tag (protocol 1.27, D360)
            std::string switch_column;
            std::string secret_label;  // a row secret's column (D194): its status in words, edited in the browser
            const Json* sw = nullptr;
            for (const Json& column : (*table)["columns"]) {
              if (!column.is_object() || !column.contains("id") || !column["id"].is_string()) {
                continue;
              }
              if (switch_of(column) == nullptr && !(block.row_secret && column["id"] == block.row_secret->column)) {
                column_of.emplace(column["id"].get<std::string>(), &column);  // a switch's or a secret's: no tag
              }
              if (const Json* found = switch_of(column); found != nullptr && sw == nullptr) {
                sw = found;
                switch_column = column["id"].get<std::string>();
              } else if (column.contains("drawer") && column["drawer"] == true) {
                drawer_columns.emplace_back(column["id"].get<std::string>(), cell_words(column, "label"));
              } else if (!text_columns.empty() && !block.page &&
                         !(block.row_secret && column["id"] == block.row_secret->column) &&
                         std::none_of((*table)["rows"].begin(), (*table)["rows"].end(), [&](const Json& line) {
                           return line.is_object() && (!cell_words(line, column["id"].get<std::string>()).empty() ||
                                                       !tag_words(line, column).empty());
                         })) {
                // A column none of whose rows has a word is not drawn (D419): its label alone would say that something
                // is missing. A page's rows come some at a time, so there every column stays.
              } else {
                text_columns.push_back(column["id"].get<std::string>());
                text_labels.push_back(cell_words(column, "label"));
                text_numeric.push_back(column.contains("numeric") && column["numeric"] == true);
                if (block.row_secret && column["id"] == block.row_secret->column) {
                  secret_label = cell_words(column, "label");
                }
              }
            }
            const std::vector<protocol::RowAction>& row_actions =
                block.row_actions ? *block.row_actions : std::vector<protocol::RowAction>{};
            const Json& rows = (*table)["rows"];
            if (paged != nullptr) {
              // Read a page at a time (D254): its bar with or without rows (the space filters), then New rows.
              if (const Bar table_bar = bar_of_table(block); table_bar) {
                y = draw_bar(table_bar, x0 + card_pad, y + std::round(4 * s), content_w - 2 * card_pad);
              }
              y += draw_paging(*paged, cell_base(block), true, x0 + card_pad, y, content_w - 2 * card_pad);
            }
            if (rows.empty()) {
              c.line(x0 + card_pad, y, content_w - 2 * card_pad, Colour::rule);
              const bool refused = paged != nullptr && !paged->refused.empty();
              c.text(refused ? paged->refused : paged != nullptr && paged->loading ? std::string("Loading\u2026") : none,
                     TypeRole::ui_sm, x0 + card_pad, y + std::round(12 * s), content_w - 2 * card_pad,
                     refused ? Colour::ink_body : Colour::ink_mute);
              y += row_h;
              continue;
            }
            if (const Bar table_bar = bar_of_table(block); table_bar && paged == nullptr) {
              y = draw_bar(table_bar, x0 + card_pad, y + std::round(4 * s), content_w - 2 * card_pad);  // D250
            }
            // Its columns (D260): the first at the row's left third, as before; each other text column in a slot of its
            // own between that third and the widest row's controls (a numeric one right-aligned), under one header
            // line of their labels, so that a missing cell leaves its slot empty and shifts nothing. With slots
            // narrower than a readable width, each value is shown after its column's label instead, joined as before.
            const std::vector<std::size_t> shown_lines = shown_rows(block, rows);
            const float table_x = x0 + card_pad;
            const float table_w = content_w - 2 * card_pad;
            const float gap12 = std::round(12 * s);
            // A row secret's button (D194): "Set", or "Change" beside one that is set or was refused (D399).
            const auto set_words = [&](const Json& line) {
              const std::string status = cell_words(line, block.row_secret->column);
              return status == "set" || status == "refused" ? "Change" : "Set";
            };
            // A row's controls at its right, by their own words (a pressed button's "Working…" may narrow its cells).
            const auto controls_of = [&](const Json& line) {
              float w = 0;
              for (const protocol::RowAction& act : row_actions) {
                if (line.is_object() && !cell_words(line, act.key).empty()) {
                  w += c.width(act.label, TypeRole::ui_sm) + std::round(24 * s) + gap12;
                }
              }
              if (block.row_secret && line.is_object() && cell_words(line, block.row_secret->column) != "none" &&
                  !cell_words(line, block.row_secret->key).empty()) {
                w += std::round(240 * s) + gap12;  // the field its button opens, the wider of the two
              }
              return w + (sw != nullptr ? control_w : 0.0f);
            };
            // ... and as they are drawn now: a press asking or running, a key being typed.
            const auto button_words = [&](const protocol::RowAction& act, const std::string& id) {
              return running("row:" + id) ? std::string("Working…")
                                          : confirming_ == "row:" + id ? std::string("Press again to confirm") : act.label;
            };
            // Never narrower than at rest, so that the button beside it does not slide under the pointer (D413).
            const auto button_width = [&](const protocol::RowAction& act, const std::string& words) {
              return std::max(c.width(words, TypeRole::ui_sm), c.width(act.label, TypeRole::ui_sm)) +
                     std::round(24 * s);
            };
            const auto buttons_of = [&](const Json& line, std::size_t r) {
              float w = 0;
              for (const protocol::RowAction& act : row_actions) {
                if (!cell_words(line, act.key).empty()) {
                  w += button_width(act, button_words(act, row_action_id(block, line, r, act))) + gap12;
                }
              }
              if (block.row_secret && cell_words(line, block.row_secret->column) != "none" &&
                  !cell_words(line, block.row_secret->key).empty()) {
                const bool typing = edit_.kind == EditKind::row_secret && edit_.id == secret_id(block, line, r);
                w += (typing ? std::round(240 * s) : c.width(set_words(line), TypeRole::ui_sm) + std::round(24 * s)) + gap12;
              }
              return w;
            };
            float widest_controls = 0;
            for (const std::size_t r : shown_lines) {
              widest_controls = std::max(widest_controls, controls_of(rows[r]));
            }
            // A cell's words in its slot: a row secret's status in words alone, its label in the header (D194, D260).
            const auto slot_words = [&](const Json& line, std::size_t k) {
              std::string words = line.is_object() ? cell_words(line, text_columns[k]) : std::string();
              if (block.row_secret && text_columns[k] == block.row_secret->column) {
                words = secret_status_words(words);
              }
              return words;
            };
            // A cell's tag (protocol 1.27, D360), by its column's id: none for a column with no `tag`, or a row
            // without it.
            const auto tag_of = [&](const Json& line, const std::string& column) {
              const auto found = column_of.find(column);
              return found == column_of.end() ? std::string() : tag_words(line, *found->second);
            };
            const float edge = std::round(tokens::kGrace.size.edge_width * s);
            const auto chip_width = [&](const std::string& tag) {
              return tag.empty() ? 0.0f : c.width(tag, TypeRole::eyebrow) + std::round(8 * s) + 2 * edge;
            };
            // The room after a slot's words: twice as much where a number's column ends at the next one's words (D399).
            const auto slot_gap = [&](std::size_t k) {
              const bool number = k < text_numeric.size() && text_numeric[k];
              return number && k + 1 < text_numeric.size() && !text_numeric[k + 1] ? 2 * gap12 : gap12;
            };
            // A cell's tones (1.33, D400): the colour the row's member its column names in `part` holds, or none.
            const auto tone_of = [&](const Json& line, const std::string& column, const char* part) {
              const auto found = column_of.find(column);
              return found == column_of.end() ? std::optional<Colour>() : cell_tone(line, *found->second, part);
            };
            // A dot before a cell's words, and its room: kept in every row of a column that names one, so that the
            // words line up whether or not their row has it.
            const float dot_w = std::round(16 * s);
            const auto dot_room = [&](const std::string& column) {
              const auto found = column_of.find(column);
              return found != column_of.end() && found->second->contains("dot") && (*found->second)["dot"].is_string()
                         ? dot_w
                         : 0.0f;
            };
            // What a column needs for its widest words, label or cell, on one line, in whole pixels so that a slot,
            // floored below, still holds them; a cell's tag and its dot with its words (D380, D400).
            const TypeRole lead_role = block.row_detail ? TypeRole::ui_sm : TypeRole::ui;
            const auto needed = [&](std::size_t k) {
              const TypeRole role = k == 0 ? lead_role : TypeRole::ui_sm;
              const float gap = k == 0 ? gap12 : slot_gap(k);
              float need = std::ceil(c.width(text_labels[k], TypeRole::ui_sm)) + gap;
              for (const std::size_t r : shown_lines) {
                const std::string words = slot_words(rows[r], k);
                const std::string tag = rows[r].is_object() ? tag_of(rows[r], text_columns[k]) : std::string();
                const float chip = (tag.empty() ? 0.0f : chip_width(tag) + (words.empty() ? 0.0f : std::round(8 * s))) +
                                   dot_room(text_columns[k]);
                need = std::max(need, std::ceil(c.width(words, role) + chip) + gap);
              }
              return need;
            };
            // The first column has the row's left third (D260), or less where the others need the room: down to its own
            // widest words, before one of them has to wrap or to go (D446).
            const float third = table_w / 3;
            const float free_w = table_w - widest_controls;  // what the columns share
            const float column_min = std::round(size::table_column_min * s);
            const float first_whole = text_columns.empty() ? third : needed(0) + std::round(20 * s);  // with a drawer's mark
            const float first_need = std::min(third, first_whole);
            std::vector<float> needs;  // each other column's
            const auto measure_needs = [&] {
              needs.clear();
              for (std::size_t k = 1; k < text_columns.size(); ++k) {
                needs.push_back(needed(k));
              }
            };
            measure_needs();
            const auto first_width = [&] {
              const float wanted = std::max(std::accumulate(needs.begin(), needs.end(), 0.0f),
                                            column_min * static_cast<float>(needs.size()));
              return std::clamp(std::floor(free_w - wanted), std::floor(first_need), third);
            };
            // A narrow table (§4.2.5, D327): its last text columns go into each row's drawer, one at a time from the
            // end, while its slots would be narrower than table.column.min even so; the first column stays, and so does
            // a row secret's, whose status is read beside its control. Which went is kept for the focus list, so that a
            // row with a drawer has its focus stop; a change of them lays the page out again.
            {
              std::vector<std::string> moved;
              for (std::size_t k = text_columns.size(); k-- > 1 && text_columns.size() > 1;) {
                if (std::floor((free_w - first_width()) / static_cast<float>(needs.size())) >= column_min) {
                  break;
                }
                if (block.row_secret && text_columns[k] == block.row_secret->column) {
                  continue;
                }
                moved.insert(moved.begin(), text_columns[k]);
                drawer_columns.insert(drawer_columns.begin(), {text_columns[k], text_labels[k]});
                text_columns.erase(text_columns.begin() + static_cast<std::ptrdiff_t>(k));
                text_labels.erase(text_labels.begin() + static_cast<std::ptrdiff_t>(k));
                text_numeric.erase(text_numeric.begin() + static_cast<std::ptrdiff_t>(k));
                needs.erase(needs.begin() + static_cast<std::ptrdiff_t>(k) - 1);
              }
              if (!moved.empty()) {
                measure_needs();  // the room after a number's column is by the one after it
              }
              auto& kept_moved = narrow_moved_[cell_base(block)];
              if (kept_moved != moved) {
                kept_moved = std::move(moved);
                drawers_moved = true;
              }
            }
            // And more than the third where its own words are longer (D479): all that the others, each a readable slot at
            // the least, do not need, up to those words' width. Which columns stay is settled by now, without it.
            const float slot_least = std::round(64 * s);
            const float first_w = [&] {
              if (needs.empty()) {
                return third;
              }
              const float n = static_cast<float>(needs.size());
              const float others = std::max(std::accumulate(needs.begin(), needs.end(), 0.0f), (slot_least + 1) * n);
              return std::max(first_width(), std::min(std::floor(first_whole), std::floor(free_w - others)));
            }();
            const float slots_x = table_x + first_w;
            const float slots_w = free_w - first_w;
            const float lead_w = drawer_columns.empty() && !block.row_detail ? 0.0f : std::round(20 * s);
            const std::size_t slot_count = text_columns.size() > 1 ? text_columns.size() - 1 : 0;
            const float even_w = slot_count > 0 ? std::floor(slots_w / static_cast<float>(slot_count)) : 0.0f;
            const bool slotted = slot_count > 0 && even_w >= slot_least;
            // Each slot as wide as its column needs, where the room allows (D262): a narrow column takes what it needs, the
            // wider ones share what is left, and room to spare goes to all alike. The slots follow the rows held, so a
            // live table's may widen as a wider value comes.
            std::vector<float> slot_xs(slot_count, slots_x);
            std::vector<float> slot_ws(slot_count, even_w);
            if (slotted) {
              std::vector<bool> settled(slot_count, false);
              float room = slots_w;
              std::size_t open = slot_count;
              for (bool changed = true; changed && open > 0;) {
                changed = false;
                const float share = room / static_cast<float>(open);
                for (std::size_t k = 0; k < slot_count; ++k) {
                  if (!settled[k] && needs[k] <= share) {
                    slot_ws[k] = needs[k];
                    room -= needs[k];
                    settled[k] = true;
                    --open;
                    changed = true;
                  }
                }
              }
              const float rest = open > 0 ? room / static_cast<float>(open) : room / static_cast<float>(slot_count);
              float x = slots_x;
              for (std::size_t k = 0; k < slot_count; ++k) {
                slot_ws[k] = std::floor(open > 0 ? (settled[k] ? slot_ws[k] : rest) : slot_ws[k] + rest);
                slot_xs[k] = x;
                x += slot_ws[k];
              }
            }
            // A cell's words in `w`, a line each (D380): one where they fit beside their tag, else wrapped to `w`, as the
            // browser's cells are; past kCellLines the last holds the rest and is cut. The tag goes after the last line,
            // or on a line of its own where that line has no room for it (D360).
            constexpr std::size_t kCellLines = 6;  // EST: a row stays well within the page's height
            struct CellLines {
              std::vector<std::string> lines;
              bool tag_apart = false;
              std::size_t count() const noexcept { return lines.size() + (tag_apart ? 1 : 0); }
            };
            const auto cell_lines = [&](const std::string& words, const std::string& tag, TypeRole role, float w) {
              CellLines cell;
              const float gap = std::round(8 * s);
              const float chip_w = chip_width(tag) <= w ? chip_width(tag) : 0;  // one that cannot fit is left out
              if (words.empty() || c.width(words, role) + (chip_w > 0 ? gap + chip_w : 0) <= w + 0.5f) {
                cell.lines.push_back(words);
                return cell;
              }
              const TextField field(words, words.size() + 4);
              const auto measure = [&c, role](std::string_view run) { return c.width(run, role); };
              std::vector<TextField::Line> lines = field.wrap(w, measure);
              keep_last_word_company(field.text(), lines, w, measure);
              for (const TextField::Line& line : lines) {
                const bool last = cell.lines.size() + 1 == kCellLines;
                std::string run = field.text().substr(line.begin, last ? std::string::npos : line.end - line.begin);
                run.erase(run.find_last_not_of(' ') + 1);
                cell.lines.push_back(std::move(run));
                if (last) {
                  break;
                }
              }
              cell.tag_apart = chip_w > 0 && std::min(c.width(cell.lines.back(), role), w) + gap + chip_w > w + 0.5f;
              return cell;
            };
            // Such a cell drawn from (x, ty), each line right-aligned if asked, then its tag as a chip, as the browser's
            // `.tag`: the eyebrow's face in a ruled box, 8 px after the words.
            struct CellTones {  // a dot's before the words, and the chip's (D400)
              std::optional<Colour> dot;
              std::optional<Colour> tag;
              float room = 0;  // the dot's
            };
            const auto tagged_text = [&](const std::string& words, const std::string& tag, TypeRole role, float x,
                                         float ty, float w, Colour ink, bool right, const CellTones& tones = {}) {
              const float gap = std::round(8 * s);
              const float all_x = x;
              x += tones.room;
              w -= tones.room;
              const float lh = std::round(line_height(role, s));
              const CellLines cell = cell_lines(words, tag, role, w);
              const float chip_w = chip_width(tag) <= w ? chip_width(tag) : 0;
              const auto chip_at = [&](float cx, float cy) {
                const float ch = std::round(line_height(TypeRole::eyebrow, s) + 2 * s);
                const Rect box{cx, cy + std::round((line_height(role, s) - ch) / 2), chip_w, ch};
                c.stroke(box, tones.tag.value_or(Colour::edge), edge, std::round(tokens::radius::control * s));
                c.text(tag, TypeRole::eyebrow, box.x + edge + std::round(4 * s), box.y + std::round(1 * s),
                       chip_w, tones.tag.value_or(Colour::ink_mute));
              };
              float ly = ty;
              for (std::size_t i = 0; i < cell.lines.size(); ++i) {
                const std::string& line = cell.lines[i];
                const bool tagged = chip_w > 0 && !cell.tag_apart && i + 1 == cell.lines.size();
                const float tw = line.empty() ? 0.0f : std::min(c.width(line, role), w);
                const float after = tagged ? chip_w + (line.empty() ? 0.0f : gap) : 0.0f;
                const float tx = right && tw + after < w ? x + w - tw - after : x;
                if (tones.dot && i == 0) {
                  const float dot = std::round(8 * s);
                  c.circle(Rect{right ? tx - dot_w : all_x, ly + std::round((lh - dot) / 2), dot, dot}, *tones.dot);
                }
                if (!line.empty()) {
                  c.text(line, role, tx, ly, w, ink);
                }
                if (tagged) {
                  chip_at(tx + tw + (line.empty() ? 0.0f : gap), ly);
                }
                ly += lh;
              }
              if (cell.tag_apart) {
                chip_at(right ? x + w - chip_w : x, ly);
              }
            };
            // Its words in its slot, a numeric column's right-aligned; its tag after them, if it has one.
            const auto slot_text = [&](const std::string& words, std::size_t k, float sx, float ty, float w, Colour ink,
                                       const std::string& tag = std::string(), const CellTones& tones = {}) {
              tagged_text(words, tag, TypeRole::ui_sm, sx, ty, w, ink, k < text_numeric.size() && text_numeric[k], tones);
            };
            const auto tones_of = [&](const Json& line, const std::string& column) {
              return CellTones{tone_of(line, column, "dot"), tone_of(line, column, "tag_tone"), dot_room(column)};
            };
            const auto draw_heads = [&](float top) {
              const float hy = top + std::round(6 * s);
              c.text(text_labels[0], TypeRole::ui_sm, table_x + lead_w, hy, first_w - gap12 - lead_w, Colour::ink_mute);
              for (std::size_t k = 1; k < text_columns.size(); ++k) {
                slot_text(text_labels[k], k, slot_xs[k - 1], hy, slot_ws[k - 1] - slot_gap(k), Colour::ink_mute);
              }
            };
            const bool headed = slotted && std::any_of(text_labels.begin(), text_labels.end(),
                                                       [](const std::string& l) { return !l.empty(); });
            const float heads_h = headed ? std::round(line_height(TypeRole::ui_sm, s) + 10 * s) : 0.0f;
            const bool heads_stay = headed && y < page_area.y;  // scrolled past: drawn over the rows below (D384)
            if (headed && !heads_stay) {
              draw_heads(y);
            }
            y += heads_h;
            const std::size_t rows_hits = hits_.size();
            const bool focus_before = c.focus_found;
            // The open row's line, to draw again at the page's top while its document is read past it (D407).
            std::function<void(const Rect&)> open_line;
            std::string open_line_id;
            Rect open_row{};
            float open_end = 0;
            stop_lead = heads_h;
            // A table's rows: compact ones 36 px tall when the player chose them, but in pad mode (§3.6, D290).
            // Rows that open a document (D400) are always so, a line each, their words in the small face.
            const float table_row_h =
                (compact_rows_ || block.row_detail) && !pad_mode_ ? std::round(size::row_compact * s) : row_h;
            for (const std::size_t r : shown_lines) {
              const Json& line = rows[r];
              if (!line.is_object()) {
                continue;
              }
              const std::string row_key = sw != nullptr ? cell_words(line, (*sw)["key"].get<std::string>()) : std::string();
              const std::string cell_id = cell_base(block) + "/" + (row_key.empty() ? std::to_string(r) : row_key);
              const auto refusal = sw != nullptr ? refusals_.find(cell_id) : refusals_.end();
              // Its words first (D380): how wide each cell may be beside this row's own controls, by the words they show
              // now, and how many lines the longest takes, which the row grows by. Its first line is where a plain row
              // has it, with the controls; a table of one column has the row's whole width for it.
              const float buttons_w = buttons_of(line, r);
              const float limit = x0 + content_w - card_pad - buttons_w - (sw != nullptr ? control_w : 0.0f) - gap12;
              const float label_x = x0 + card_pad + lead_w;
              const float label_room = text_columns.size() > 1 ? slots_x - gap12 - label_x : limit - label_x;
              const std::string label = text_columns.empty() ? std::string() : cell_words(line, text_columns[0]);
              const std::string label_tag = text_columns.empty() ? std::string() : tag_of(line, text_columns[0]);
              std::vector<std::string> cells(text_columns.size());
              std::string rest;  // without slots: each value after its column's label, joined (D260)
              for (std::size_t k = 1; k < text_columns.size(); ++k) {
                std::string words = cell_words(line, text_columns[k]);
                if (block.row_secret && text_columns[k] == block.row_secret->column) {
                  words = (secret_label.empty() || slotted ? "" : secret_label + ": ") + secret_status_words(words);
                } else if (!slotted && !words.empty() && !text_labels[k].empty()) {
                  words = text_labels[k] + " " + words;
                }
                if (!words.empty()) {
                  rest += (rest.empty() ? "" : "  ·  ") + words;
                }
                cells[k] = std::move(words);
              }
              const auto slot_room = [&](std::size_t k) {
                return std::min(slot_ws[k - 1] - slot_gap(k), limit - slot_xs[k - 1]);
              };
              const float small_lh = std::round(line_height(TypeRole::ui_sm, s));
              const auto grown = [](std::size_t lines, float lh) {
                return lines > 1 ? static_cast<float>(lines - 1) * lh : 0.0f;
              };
              const CellTones label_tones = text_columns.empty() ? CellTones{} : tones_of(line, text_columns[0]);
              float extra = grown(cell_lines(label, label_tag, lead_role, label_room - label_tones.room).count(),
                                  std::round(line_height(lead_role, s)));
              if (slotted) {
                for (std::size_t k = 1; k < cells.size(); ++k) {
                  if (!cells[k].empty() && slot_room(k) > 0) {
                    const float dotted = dot_room(text_columns[k]);
                    extra = std::max(extra, grown(cell_lines(cells[k], tag_of(line, text_columns[k]), TypeRole::ui_sm,
                                                             slot_room(k) - dotted).count(), small_lh));
                  }
                }
              } else {
                extra = std::max(extra, grown(cell_lines(rest, {}, TypeRole::ui_sm, limit - slots_x).count(), small_lh));
              }
              const Rect row{x0 + card_pad, y, content_w - 2 * card_pad, table_row_h + extra};
              // A row with a drawer (D256): a mark at its start, pointing down while its drawer is open.
              const std::string member = row_member(block, line);  // what it opens under it (D400)
              const bool fills_drawer =
                  !member.empty() || std::any_of(drawer_columns.begin(), drawer_columns.end(), [&](const auto& d) {
                    return !cell_words(line, d.first).empty();
                  });
              const std::string drawer_id =
                  !fills_drawer ? std::string() : cell_base(block) + "/" + PageView::row_key(block, line, r);
              const auto open_at = drawer_id.empty() ? drawer_open_.end() : drawer_open_.find(cell_base(block));
              const bool drawer_shown = open_at != drawer_open_.end() && cell_base(block) + "/" + open_at->second == drawer_id;
              if (drawer_shown && !member.empty()) {
                c.fill(row, Colour::tint_select);  // the open line's ground, for what stands under it is long (D400)
              }
              if ((sw != nullptr || !drawer_id.empty()) && hovered(row)) {
                c.fill(row, drawer_id.empty() ? Colour::tint_hover : Colour::tint_over);  // the whole line, or its switch
              }
              c.line(row.x, row.y, row.w, Colour::rule);
              const float mark_w = lead_w;  // the mark's room on every row, so that the columns line up (D262)
              if (!drawer_id.empty()) {
                c.chevron(row.x + std::round(7 * s), y + table_row_h / 2, drawer_shown ? Facing::up : Facing::down,
                          Colour::ink_mute);
                hit(row, Scope::page, focus_index(FocusKind::drawer, drawer_id));
                if (page_focus(FocusKind::drawer, drawer_id)) {
                  c.focused(row);
                }
              }
              const float label_y = y + std::round((table_row_h - line_height(lead_role, s)) / 2);
              const auto label_tone =
                  text_columns.empty() ? std::optional<Colour>() : tone_of(line, text_columns[0], "tone");
              tagged_text(label, label_tag, lead_role, label_x, label_y, label_room, label_tone.value_or(Colour::ink_hi),
                          false, label_tones);
              // Its row actions (D192), right-aligned, the last at the row's end; a switch, if any, before them.
              float right = row.right();
              std::string row_refusal_id;
              std::string row_asks;  // what an action of the row's pressed once asks (D410)
              for (std::size_t a = row_actions.size(); a-- > 0;) {
                const protocol::RowAction& act = row_actions[a];
                if (!line.is_object() || cell_words(line, act.key).empty()) {
                  continue;  // a row with no key takes no actions (D209)
                }
                const std::string id = row_action_id(block, line, r, act);
                const std::string words = button_words(act, id);
                const std::string greyed = block_greyed(&block) ? greyed_words(current().id) : std::string();
                const std::uint8_t alpha =  // it waits (D274), or its page is greyed (D188, D501)
                    (confirming_ == "row:" + id && !armed()) || !greyed.empty() ? 128 : 255;
                const float w = button_width(act, words);
                const Rect button{right - w, y + std::round((table_row_h - 28 * s) / 2), w, std::round(28 * s)};
                paint_button(button, "row:" + id, tone_of_action(act.tone), words, TypeRole::ui_sm, alpha, 0, greyed);
                hit(button, Scope::page, focus_index(FocusKind::row_action, id));
                if (page_focus(FocusKind::row_action, id)) {
                  c.focused(button);
                }
                if (refusals_.count(id) != 0) {
                  row_refusal_id = id;
                }
                if (confirming_ == "row:" + id) {
                  row_asks = act.confirm.value_or(std::string());
                }
                right = button.x - std::round(12 * s);
              }
              // Its row secret (D194): a button to set or change it, or while it is edited GraceUI's own field, masked (G38 (a)).
              if (block.row_secret && cell_words(line, block.row_secret->column) != "none" &&
                  !cell_words(line, block.row_secret->key).empty()) {
                const std::string id = secret_id(block, line, r);
                if (edit_.kind == EditKind::row_secret && edit_.id == id) {
                  const float fw = std::round(240 * s);
                  const Rect box{right - fw, y + std::round((table_row_h - 28 * s) / 2), fw, std::round(28 * s)};
                  draw_field(box, {}, Colour::ink_body, true, 255, TypeRole::ui_sm);
                  hit(box, Scope::page, focus_index(FocusKind::row_secret, id));
                  if (page_focus(FocusKind::row_secret, id)) {
                    c.focused(box);
                  }
                  right = box.x - std::round(12 * s);
                } else {
                  const char* words = set_words(line);
                  const float w = c.width(words, TypeRole::ui_sm) + std::round(24 * s);
                  const Rect button{right - w, y + std::round((table_row_h - 28 * s) / 2), w, std::round(28 * s)};
                  const std::string greyed = block_greyed(&block) ? greyed_words(current().id) : std::string();
                  paint_button(button, "secret:" + id, Tone::plain, words, TypeRole::ui_sm, greyed.empty() ? 255 : 128,
                               std::round(12 * s), greyed);
                  hit(button, Scope::page, focus_index(FocusKind::row_secret, id));
                  if (page_focus(FocusKind::row_secret, id)) {
                    c.focused(button);
                  }
                  right = button.x - std::round(12 * s);
                }
                if (refusals_.count(id) != 0) {
                  row_refusal_id = id;
                }
              }
              const float cell_y = y + std::round((table_row_h - line_height(TypeRole::ui_sm, s)) / 2);
              if (slotted) {
                // Each cell in its column's slot, within this row's own controls; an empty one leaves its slot empty.
                for (std::size_t k = 1; k < cells.size(); ++k) {
                  const std::string tag = tag_of(line, text_columns[k]);  // it may be all the cell has
                  if ((!cells[k].empty() || !tag.empty()) && slot_room(k) > 0) {
                    slot_text(cells[k], k, slot_xs[k - 1], cell_y, slot_room(k),
                              tone_of(line, text_columns[k], "tone").value_or(Colour::ink_body), tag,
                              tones_of(line, text_columns[k]));
                  }
                }
              } else {
                tagged_text(rest, {}, TypeRole::ui_sm, slots_x, cell_y, limit - slots_x, Colour::ink_mute, false);
              }
              if (sw != nullptr) {
                const std::string words = cell_words(line, switch_column);
                const bool on = words == (*sw)["on"].get<std::string>();
                const Rect control{right - std::round(40 * s), y + std::round((table_row_h - 22 * s) / 2),
                                   std::round(40 * s), std::round(22 * s)};
                const float word_w = c.width(words, TypeRole::ui_sm);
                c.text(words, TypeRole::ui_sm, control.x - std::round(12 * s) - word_w,
                       y + std::round((table_row_h - line_height(TypeRole::ui_sm, s)) / 2), word_w + 1, Colour::ink_body);
                c.toggle(control, on, s);
                hit(row, Scope::page, focus_index(FocusKind::cell, cell_id), control);
                if (page_focus(FocusKind::cell, cell_id)) {
                  c.focused(control);
                }
              }
              y += row.h;
              const auto said = refusal != refusals_.end() ? refusal : refusals_.find(row_refusal_id);
              if (!row_asks.empty()) {
                y += draw_asked(row_asks, row.x, y - std::round(8 * s), row.w);
              } else if (said != refusals_.end()) {  // the space's reason, under its row (§5.7)
                y += draw_wrapped(said->second, TypeRole::ui_sm, row.x, y - std::round(8 * s), row.w, Colour::rot);
              }
              if (drawer_shown) {
                // Its drawer (D256): each drawer column's label, then its words wrapped to the row, line breaks kept;
                // just opened, it fades in (D325).
                const std::size_t drawer_from = out.items.size();
                const float dx = row.x + mark_w;
                const float dw = row.w - mark_w;
                const float lh = std::round(line_height(TypeRole::ui_sm, s));
                y += std::round(4 * s);
                if (!member.empty()) {
                  // Above its document (D400), what its line had no room for: each after its label, side by side.
                  float px = dx;
                  bool any = false;
                  y += std::round(4 * s);
                  for (const auto& [column_id, column_label] : drawer_columns) {
                    const std::string value = cell_words(line, column_id);
                    if (value.empty()) {
                      continue;
                    }
                    const float lw = c.width(column_label, TypeRole::ui_sm) + std::round(8 * s);
                    const float vw = c.width(value, TypeRole::ui_sm);
                    if (any && px + lw + vw > dx + dw) {
                      px = dx;
                      y += lh;
                    }
                    c.text(column_label, TypeRole::ui_sm, px, y, lw, Colour::ink_faint);
                    c.text(value, TypeRole::ui_sm, px + lw, y, dx + dw - px - lw,
                           tone_of(line, column_id, "tone").value_or(Colour::ink_body));
                    px += lw + vw + std::round(24 * s);
                    any = true;
                  }
                  y += any ? lh + std::round(8 * s) : 0.0f;
                  // What the document has to press comes in sight below the row's own line, drawn again above it (D407).
                  const bool focus_above = c.focus_found;
                  stop_lead = heads_h + row.h;
                  draw_doc(member, dx, dw, false);
                  stop_lead = heads_h;
                  if (c.focus_found && !focus_above) {
                    focus_lead = heads_h + row.h;
                  }
                  y += std::round(4 * s);
                  open_line_id = drawer_id;
                  open_row = row;
                  open_end = y;
                  open_line = [&, r, label, label_tag, label_tones, label_tone, label_x, label_room, cells, rest,
                               limit](const Rect& at) {
                    const Json& held = rows[r];
                    c.chevron(at.x + std::round(7 * s), at.y + table_row_h / 2, Facing::up, Colour::ink_mute);
                    tagged_text(label, label_tag, lead_role, label_x,
                                at.y + std::round((table_row_h - line_height(lead_role, s)) / 2), label_room,
                                label_tone.value_or(Colour::ink_hi), false, label_tones);
                    const float cell_y = at.y + std::round((table_row_h - line_height(TypeRole::ui_sm, s)) / 2);
                    for (std::size_t k = 1; slotted && k < cells.size(); ++k) {
                      const float w = std::min(slot_ws[k - 1] - slot_gap(k), limit - slot_xs[k - 1]);
                      const std::string tag = tag_of(held, text_columns[k]);
                      if ((!cells[k].empty() || !tag.empty()) && w > 0) {
                        slot_text(cells[k], k, slot_xs[k - 1], cell_y, w,
                                  tone_of(held, text_columns[k], "tone").value_or(Colour::ink_body), tag,
                                  tones_of(held, text_columns[k]));
                      }
                    }
                    if (!slotted) {
                      tagged_text(rest, {}, TypeRole::ui_sm, slots_x, cell_y, limit - slots_x, Colour::ink_mute, false);
                    }
                  };
                }
                for (const auto& [column_id, column_label] : drawer_columns) {
                  const std::string value = member.empty() ? cell_words(line, column_id) : std::string();
                  if (value.empty()) {
                    continue;
                  }
                  c.text(column_label, TypeRole::ui_sm, dx, y, dw, Colour::ink_faint);
                  y += lh;
                  std::string_view rest = value;
                  std::string last_run;  // its last line, for its tag after it (D360)
                  while (true) {
                    const std::size_t nl = rest.find('\n');
                    const std::string_view one = rest.substr(0, nl);
                    std::string run;
                    std::size_t at = 0;
                    while (at <= one.size()) {
                      const std::size_t end = std::min(one.find(' ', at), one.size());
                      const std::string_view word = one.substr(at, end - at);
                      std::string tried = run.empty() ? std::string(word) : run + " " + std::string(word);
                      if (!run.empty() && c.width(tried, TypeRole::ui_sm) > dw) {
                        c.text(run, TypeRole::ui_sm, dx, y, dw, Colour::ink_body);
                        y += lh;
                        run = std::string(word);
                      } else {
                        run = std::move(tried);
                      }
                      at = end + 1;
                    }
                    c.text(run, TypeRole::ui_sm, dx, y, dw, Colour::ink_body);
                    y += lh;
                    if (nl == std::string_view::npos) {
                      last_run = std::move(run);
                      break;
                    }
                    rest = rest.substr(nl + 1);
                  }
                  // Its tag (D360) after its last line, or on a line of its own where that line has no room for it.
                  if (const std::string tag = tag_of(line, column_id); !tag.empty()) {
                    const float run_w = c.width(last_run, TypeRole::ui_sm) + std::round(8 * s);
                    if (run_w + chip_width(tag) <= dw) {
                      tagged_text("", tag, TypeRole::ui_sm, dx + run_w, y - lh, dw - run_w, Colour::ink_body, false);
                    } else {
                      tagged_text("", tag, TypeRole::ui_sm, dx, y, dw, Colour::ink_body, false);
                      y += lh;
                    }
                  }
                  y += std::round(8 * s);
                }
                mark_reveal(out, "drawer:" + drawer_id, drawer_from);
              }
            }
            stop_lead = 0;
            if (c.focus_found && !focus_before) {
              focus_lead = std::max(focus_lead, heads_h);
            }
            const auto cover = [&](const Rect& over) {  // what lies under it takes no press
              const auto below = [&](Rect& r) {
                const float bottom = r.bottom();
                r.y = std::max(r.y, over.bottom());
                r.h = std::max(0.0f, bottom - r.y);
              };
              for (std::size_t i = rows_hits; i < hits_.size(); ++i) {
                below(hits_[i].rect);
                below(hits_[i].reach);
              }
            };
            const float under_heads = page_area.y + (heads_stay ? heads_h : 0.0f);
            if (open_line && open_row.y < under_heads && open_end > page_area.y) {
              // The open row's line stays in sight, under the columns' labels, while its document goes by below it,
              // and closes it (D407); the document's end takes it away as the next row comes.
              const Rect at{open_row.x, std::min(under_heads, open_end - open_row.h), open_row.w, open_row.h};
              const Rect ground{x0 + edge, at.y, content_w - 2 * edge, at.h};
              c.fill(ground, Colour::ground_2);
              c.fill(at, Colour::tint_select);
              if (press_.name == "drawer:" + open_line_id) {
                c.fill(at, Colour::tint_press);
              } else if (hovered(at)) {
                c.fill(at, Colour::tint_over);
              }
              open_line(at);
              c.line(at.x, at.bottom(), at.w, Colour::rule);
              cover(at);
              pinned_stop_ = focus_index(FocusKind::drawer, open_line_id);
              pinned_line = at;
              const Rect in_page = clipped(at);
              if (in_page.w > 0 && in_page.h > 0 && pinned_stop_ != kNone) {
                // Not through hit(): where the row is down the page stays its own place (D383).
                hits_.push_back(Hit{in_page, {}, {}, Scope::page, pinned_stop_, 0, segment_rects_.size(), {}, in_page});
              }
            }
            if (heads_stay && y > page_area.y) {
              // The columns' labels stay at the page's top while their rows go by under them, and leave with the last
              // one (D384); what they cover takes no press.
              const Rect band{x0 + edge, std::min(page_area.y, y - heads_h), content_w - 2 * edge, heads_h};
              c.fill(band, Colour::ground_2);
              draw_heads(band.y);
              c.line(x0 + card_pad, band.bottom(), content_w - 2 * card_pad, Colour::rule_strong);
              cover(band);
            }
            if (paged != nullptr) {
              y += draw_paging(*paged, cell_base(block), false, x0 + card_pad, y, content_w - 2 * card_pad);  // D254
            }
            continue;
          }
          // A setting on another's row: a number on its switch's (D425), a picker on a picker's (D444), in the row's right
          // half after its own words, each half where every other such row's is; two rows as any other where there is no
          // room.
          const std::vector<std::string> no_keys;
          const std::vector<std::string>& keys = block.keys ? *block.keys : no_keys;
          const bool shortcut = block.kind == protocol::BlockKind::shortcuts;
          const auto stands_with = [&](std::size_t k) {  // whether the key after this one stands on this one's row
            const Setting& own = settings_[by_key_.at(keys[k])];
            const Setting* next = k + 1 < keys.size() ? &settings_[by_key_.at(keys[k + 1])] : nullptr;
            // Only while there is nothing to say of it but that the switch is off, which stands beside it.
            return next != nullptr && next->with && next->with->key == own.key && next->home == own.home &&
                   (picks(own) ? picks(*next) : !shortcut && own.type == SettingType::bool_ && numeric(next->type)) &&
                   (next->availability == "live" || next->availability == "requires:" + own.key) && effect_words(*next).empty();
          };
          // A shortcut's link to its home, on the first of two that share a row: it is both's.
          const auto lives_in = [&](const Setting& one) {
            const auto home = std::find_if(pages_->pages.begin(), pages_->pages.end(),
                                           [&](const protocol::Page& p) { return p.id == one.home; });
            return !shortcut || page.flow ? std::string()
                                          : "Lives in " + (home != pages_->pages.end() ? home->name : std::string());
          };
          const float switch_w = std::round(40 * s) + std::round(12 * s) + state_w;  // its state in words before it (D480)
          float beside_label = 0;
          float lead_label = 0;
          float pick_label = 0;  // the same of two pickers
          float pick_lead = 0;
          float value_room = std::round(64 * s);  // a slider's value, the block's widest, so that their tracks end alike
          for (std::size_t k = 0; k < keys.size(); ++k) {
            if (stands_with(k) && picks(settings_[by_key_.at(keys[k])])) {
              const Setting& lead = settings_[by_key_.at(keys[k])];
              const std::string link = lives_in(lead);
              pick_label = std::max(pick_label, c.width(settings_[by_key_.at(keys[k + 1])].with->label, TypeRole::ui));
              pick_lead = std::max(pick_lead, c.width(lead.label, TypeRole::ui) +
                                                  (link.empty() ? 0.0f : c.width(link, TypeRole::ui_sm) + std::round(24 * s)));
            } else if (stands_with(k)) {
              beside_label = std::max(beside_label, c.width(settings_[by_key_.at(keys[k + 1])].with->label, TypeRole::ui));
              lead_label = std::max(lead_label, c.width(settings_[by_key_.at(keys[k])].label, TypeRole::ui));
            }
            if (const Setting& one = settings_[by_key_.at(keys[k])]; numeric(one.type)) {
              value_room = std::max(value_room, std::ceil(c.width(widest_number(one), TypeRole::num) + std::round(8 * s)));
            }
          }
          const float whole_row = content_w - 2 * card_pad;
          const float halves_gap = std::round(32 * s);
          const float beside_w = std::ceil(beside_label) + std::round(24 * s) + control_w;
          const bool halves = beside_label > 0 && whole_row - halves_gap - beside_w >=
                                                      std::max(288 * s, std::ceil(lead_label) + 25 * s + switch_w);
          // Two pickers share what their words leave, neither wider than its column nor too narrow to read.
          const float pick_words = std::ceil(pick_label) + std::ceil(pick_lead) + 2 * std::round(24 * s);
          const float pick_w = std::min(control_w, std::floor((whole_row - halves_gap - pick_words) / 2));
          const float pick_beside_w = std::ceil(pick_label) + std::round(24 * s) + pick_w;
          const bool pick_halves = pick_label > 0 && pick_w >= std::round(160 * s);
          bool leads = false;  // this row's setting has the next on its row
          float lead_h = 0;    // and how tall it is
          for (std::size_t k = 0; k < keys.size(); ++k) {
            const std::string& key = keys[k];
            const Setting& st = settings_[by_key_.at(key)];
            if (shortcut && !present(st.home)) {
              continue;  // a shortcut to a page of a later increment
            }
            const bool beside = leads;
            const bool pick = picks(st);
            leads = !beside && (pick ? pick_halves : halves) && stands_with(k);
            const float right_w = pick ? pick_beside_w : beside_w;
            const float row_x = x0 + card_pad + (beside ? whole_row - right_w : 0.0f);
            const float row_w = beside ? right_w : leads ? whole_row - halves_gap - right_w : whole_row;
            // Its switch is off: it may be set, and does nothing.
            const bool idle = beside && !pick && value(keys[k - 1]) != true;
            const std::string& label = beside ? st.with->label : st.label;
            const Colour quiet = Colour::ink_mute;
            const bool focused_row = page_focus(shortcut ? FocusKind::shortcut : FocusKind::setting, key);
            const auto refusal = refusals_.find(key);
            // The help line opens on focus and ends with the default (§4.7), unless it formats to nothing: then the
            // space's help says it, if it must (D198). Wrapped to the row (D261), which grows to hold it.
            std::string help;
            if (focused_row) {
              // (A picker's own default is its first choice, "Default": nothing to add.)
              const bool own = pick && st.default_ == Json("");
              const std::string fallback = own ? std::string() : format(key, st.default_);
              help = fallback.empty() ? st.help : st.help + " Default: " + fallback + ".";
            }
            const std::size_t help_lines =
                focused_row ? std::max<std::size_t>(1, wrapped_lines(help, TypeRole::ui_sm, row_w)) : 0;
            const std::size_t refusal_lines =
                refusal != refusals_.end() ? wrapped_lines(refusal->second, TypeRole::ui_sm, row_w) : 0;
            // A choice's or a tri-state's segments, placed first: a second row of them makes the row taller (D380).
            std::vector<std::pair<std::string, bool>> segments;
            const Json& v = value(key);
            if (st.availability != "later" && st.type == SettingType::tri_state) {
              for (int i = 0; i < 3; ++i) {
                segments.emplace_back(tri_label(st, i), v.is_string() && v.get_ref<const std::string&>() == tri_value(st, i));
              }
            } else if (st.availability != "later" && st.type == SettingType::choice) {
              for (const protocol::Choice& ch : st.choices.value_or(std::vector<protocol::Choice>{})) {
                segments.emplace_back(ch.label, v.is_string() && v.get_ref<const std::string&>() == ch.value);
              }
            }
            std::vector<float> segment_need;
            for (const auto& [words, chosen] : segments) {
              segment_need.push_back(std::ceil(c.width(words, TypeRole::ui_sm)) + std::round(8 * s));
            }
            // A shortcut row: its home's control, and its link before it (D189).
            const std::string link = beside ? std::string() : lives_in(st);
            const float link_w = link.empty() ? 0.0f : c.width(link, TypeRole::ui_sm);
            const std::uint8_t alpha = st.locked || greyed(st) ? 128 : 255;  // locked, or greyed by its space (D188)
            // Faint words after the label, one after another as the browser's row line has them: what an inherit
            // resolves to with its source (D163), the availability badge, and on a setting's own row its effect timing
            // (§4.7, D333).
            std::array<std::pair<std::string, std::uint8_t>, 3> faint{};
            if (const auto inherited = inherited_.find(key);
                st.type == SettingType::tri_state && v == "inherit" && inherited != inherited_.end()) {
              faint[0] = {(inherited->second.on ? "On, from " : "Off, from ") + inherited->second.source, alpha};
            }
            if (!beside) {  // on its switch's row there is nothing to say of the switch
              faint[1] = {availability_badge(st), std::uint8_t{255}};
            }
            if (!shortcut) {
              faint[2] = {std::string(effect_words(st)), alpha};
            }
            // Segments take the room of their words, in a row that has it beside its own (D421); every other control its
            // column.
            // A switch's state is left out only where its own name needs that room to stay whole (D480).
            const bool says_state = c.width(label, TypeRole::ui) + std::round(24 * s) + switch_w <= row_w;
            float own_w = st.type != SettingType::bool_ || st.availability == "later" || shortcut ? control_w
                          : says_state                                                             ? switch_w
                                                                                                   : std::round(40 * s);
            if (!segments.empty()) {
              float words_w = 0;
              for (const float need : segment_need) {
                words_w += need + std::round(16 * s);
              }
              float others = c.width(label, TypeRole::ui) + std::round(60 * s) +
                             (link.empty() ? 0.0f : link_w + std::round(24 * s));
              for (const auto& [words, ink] : faint) {
                others += words.empty() ? 0.0f : c.width(words, TypeRole::ui_sm) + std::round(12 * s);
              }
              const float most = row_w - others;
              own_w = std::max(control_w, std::min(words_w, most));
            }
            if (pick && (beside || leads)) {
              own_w = pick_w;
            }
            // A picker with nothing to choose from says so (D193, D445): in its box where nothing is chosen and the words fit
            // (D447), else after its name where there is room, else under it.
            const std::string none = pick && st.availability != "later" ? nothing_to_choose(st) : std::string();
            const float none_w = none.empty() ? 0.0f : c.width(none, TypeRole::ui_sm) + 1;
            const float pick_pad = std::round(10 * s);
            const bool none_inside = none_w > 0 && v == Json("") && none_w <= own_w - 2 * pick_pad;
            const bool none_under = !none_inside && none_w > row_w - own_w - c.width(label, TypeRole::ui) -
                                                 (link.empty() ? 0.0f : link_w + std::round(24 * s)) - std::round(48 * s);
            const std::size_t none_lines = none_w > 0 && none_under ? wrapped_lines(none, TypeRole::ui_sm, row_w) : 0;
            const std::vector<Rect> placed = place_segments(segment_need, own_w, std::round(30 * s));
            const float segments_h = placed.empty() ? 0.0f : placed.back().bottom();
            const float extra = line_height(TypeRole::ui_sm, s) * static_cast<float>(none_lines + help_lines + refusal_lines) +
                                std::max(0.0f, segments_h - std::round(30 * s));
            const Rect row{row_x, y, row_w, row_h + std::round(extra)};
            if (hovered(row)) {
              c.fill(row, Colour::tint_hover);
            }
            if (!beside) {
              c.line(row.x, row.y, whole_row, Colour::rule);
            }
            Rect track_rect{};
            std::size_t segment_count = 0;
            Rect value_rect{};  // a slider's value, where a press types one (D266)
            const float label_y = y + std::round((row_h - line_height(TypeRole::ui, s)) / 2);
            const bool changed = changed_known_ ? changed_.count(key) != 0 : v != st.default_;  // D198
            if (!shortcut && changed) {  // changed from its default: the lozenge
              c.diamond(Rect{row.x - std::round(14 * s), label_y + std::round(7 * s), std::round(8 * s),
                             std::round(8 * s)},
                        Colour::gold_deep);
            }
            const float label_w = c.text(label, TypeRole::ui, row.x, label_y,
                                         row.w - own_w - std::round(24 * s) - (!link.empty() ? link_w + std::round(24 * s) : 0),
                                         idle ? quiet : Colour::ink_hi, alpha);
            float after = row.x + label_w + std::round(12 * s);
            const float line_end = row.right() - own_w - std::round(36 * s);
            for (const auto& [words, ink] : faint) {
              if (!words.empty() && after < line_end) {
                after += c.text(words, TypeRole::ui_sm, after, label_y + std::round(2 * s), line_end - after,
                                Colour::ink_faint, ink) +
                         std::round(12 * s);
              }
            }
            float line_y = y + row_h + std::max(0.0f, segments_h - std::round(30 * s)) - std::round(8 * s);
            if (none_lines > 0) {
              draw_wrapped(none, TypeRole::ui_sm, row.x, line_y, row.w, Colour::ink_faint);
              line_y += line_height(TypeRole::ui_sm, s) * static_cast<float>(none_lines);
            } else if (!none.empty() && !none_inside) {
              c.text(none, TypeRole::ui_sm, row.x + label_w + std::round(12 * s), label_y + std::round(2 * s), none_w,
                     Colour::ink_faint);
            }
            if (focused_row) {
              draw_wrapped(help, TypeRole::ui_sm, row.x, line_y, row.w, Colour::ink_mute);
              line_y += line_height(TypeRole::ui_sm, s) * static_cast<float>(help_lines);
            }
            if (refusal != refusals_.end()) {
              draw_wrapped(refusal->second, TypeRole::ui_sm, row.x, line_y, row.w, Colour::rot);
            }
            // The control, right-aligned in its fixed column.
            const Rect col{row.right() - own_w, y, own_w, row_h};
            const float r = std::round(tokens::radius::control * s);
            const float edge = std::round(tokens::kGrace.size.edge_width * s);
            Rect control = col;
            if (!link.empty()) {
              c.text(link, TypeRole::ui_sm, col.x - std::round(24 * s) - link_w,
                     y + std::round((row_h - line_height(TypeRole::ui_sm, s)) / 2), link_w + 1, Colour::gold);
            }
            if (st.availability == "later") {
              const char* badge = "Later version";
              const float w = c.width(badge, TypeRole::ui_sm);
              c.text(badge, TypeRole::ui_sm, col.right() - w, y + std::round((row_h - line_height(TypeRole::ui_sm, s)) / 2),
                     w + 1, Colour::ink_faint);
            } else if (st.type == SettingType::bool_) {
              const bool on = v.is_boolean() && v.get<bool>();
              control = Rect{col.right() - std::round(40 * s), y + std::round((row_h - 22 * s) / 2), std::round(40 * s),
                             std::round(22 * s)};
              c.toggle(control, on, s, alpha);
              if (says_state || shortcut) {
                state_word(control, on, alpha);
              }
            } else if (numeric(st.type)) {
              // Inside its column by a margin on each side, so that neither the value nor the knob at either end
              // meets the focus outline drawn around the column.
              const float inset = std::round(12 * s);
              const bool typing = edit_.kind == EditKind::setting && edit_.id == key;
              // Its value, or while typed into (D266) GraceUI's field in its place, wider, the track shorter for it.
              const float value_w = typing ? std::round(96 * s) : value_room;
              if (typing) {
                const Rect box{col.right() - inset - value_w, y + std::round((row_h - 28 * s) / 2), value_w,
                               std::round(28 * s)};
                draw_field(box, "", Colour::ink_body, true, alpha, TypeRole::num);
                value_rect = box;
              } else {
                const std::string shown = format(key, v);
                const float vw = c.width(shown, TypeRole::num);
                c.text(shown, TypeRole::num, col.right() - inset - vw,
                       y + std::round((row_h - line_height(TypeRole::num, s)) / 2), vw + 1,
                       idle ? quiet : Colour::ink_body, alpha);
                // A press here types a value (D266): from past the knob at the track's end to the column's.
                value_rect = Rect{col.right() - inset - value_w + std::round(8 * s), y, value_w + inset - std::round(8 * s),
                                  row_h};
              }
              const float track_w = control_w - value_w - 2 * inset;
              const Rect track{col.x + inset, y + std::round((row_h - 4 * s) / 2), track_w, std::round(4 * s)};
              track_rect = track;
              c.fill(track, Colour::ground_well, track.h / 2, alpha);
              const double lo = st.min_.value_or(0), hi = st.max_.value_or(1);
              const double n = v.is_number() ? v.get<double>() : lo;
              const float t = hi > lo ? static_cast<float>(std::clamp((n - lo) / (hi - lo), 0.0, 1.0)) : 0.0f;
              c.fill(Rect{track.x, track.y, std::round(track.w * t), track.h}, idle ? Colour::ink_faint : Colour::gold,
                     track.h / 2, alpha);
              const float knob = std::round(14 * s);
              c.circle(Rect{track.x + std::round(track.w * t - knob / 2), y + std::round((row_h - knob) / 2), knob, knob},
                       idle ? quiet : Colour::gold_hi, alpha);
              control = Rect{col.x, y + std::round(10 * s), control_w, row_h - std::round(20 * s)};
            } else if (st.type == SettingType::choice || st.type == SettingType::tri_state) {
              control = Rect{col.x, y + std::round((row_h - 30 * s) / 2), own_w, segments_h};
              segment_count = segments.size();
              c.stroke(control, Colour::edge, edge, r, alpha);
              for (std::size_t i = 0; i < segments.size(); ++i) {
                const Rect seg{control.x + placed[i].x, control.y + placed[i].y, placed[i].w, placed[i].h};
                if (segments[i].second) {
                  c.fill(Rect{seg.x + edge, seg.y + edge, seg.w - 2 * edge, seg.h - 2 * edge}, Colour::ground_3, r, alpha);
                }
                const float lw = std::min(c.width(segments[i].first, TypeRole::ui_sm), seg.w - std::round(8 * s));
                c.text(segments[i].first, TypeRole::ui_sm, seg.x + std::round((seg.w - lw) / 2),
                       seg.y + std::round((seg.h - line_height(TypeRole::ui_sm, s)) / 2), seg.w - std::round(8 * s),
                       segments[i].second ? Colour::gold_hi : Colour::ink_mute, alpha);
                segment_rects_.push_back(seg);
              }
            } else if (pick) {
              // A picker (D193): the chosen value's label in a field, a chevron at each end while there are choices.
              bool published = false;
              const bool any = !live_choices(st, published).empty();
              control = Rect{col.x, y + std::round((row_h - 28 * s) / 2), own_w, std::round(28 * s)};
              c.fill(control, Colour::ground_well, r, alpha);
              c.stroke(control, Colour::edge, edge, r, alpha);
              const std::string shown = none_inside ? none : format(key, v);
              const float pad = pick_pad;
              const float arrow_w = std::round(4 * s);
              c.text(shown, TypeRole::ui_sm, control.x + pad + (any ? arrow_w + pad : 0),
                     control.y + std::round((control.h - line_height(TypeRole::ui_sm, s)) / 2),
                     control.w - 2 * pad - (any ? 2 * (arrow_w + pad) : 0),
                     none_inside ? Colour::ink_mute : Colour::ink_body, alpha);
              if (any) {
                c.chevron(control.x + pad + arrow_w / 2, control.y + control.h / 2, Facing::left, Colour::ink_mute, alpha);
                c.chevron(control.right() - pad - arrow_w / 2, control.y + control.h / 2, Facing::right, Colour::ink_mute,
                          alpha);
              }
            } else {  // a key, a text, a secret, in a field: a text and a secret edited in GraceUI's own (G38 (a))
              const std::string shown = format(key, v);
              const TypeRole role = st.type == SettingType::key_name ? TypeRole::num : TypeRole::ui_sm;
              const float w = st.type == SettingType::key_name ? c.width(shown, role) + std::round(20 * s) : control_w;
              control = Rect{col.right() - w, y + std::round((row_h - 28 * s) / 2), w, std::round(28 * s)};
              const Colour ink = st.type == SettingType::secret && shown == "Set" ? Colour::moss : Colour::ink_body;
              const bool typing = edit_.kind == EditKind::setting && edit_.id == key;
              draw_field(control, shown, ink, typing, alpha, role);
              if (st.example && st.type == SettingType::text && (typing ? edit_.field.text().empty() : shown.empty())) {  // as a form's field's (D448)
                draw_example(control, *st.example, alpha);
              }
            }
            hit(row, Scope::page, focus_index(shortcut ? FocusKind::shortcut : FocusKind::setting, key), control, track_rect,
                segment_count, shortcut ? Rect{} : value_rect);
            if (focused_row) {
              c.focused(control);
            }
            if (leads) {
              lead_h = row.h;  // the next stands beside it
            } else {
              y += beside ? std::max(lead_h, row.h) : row.h;
            }
          }
        }
      };
      const std::size_t section_from = out.items.size();  // its body, which fades in once opened (D325)
      if (!collapsed) {
        draw_blocks(section.blocks, false);
        if (section.advanced && !section.advanced->empty()) {
          const bool open = advanced_open_.count(page.id + "/" + section.id) != 0;
          c.line(x0 + card_pad, y, content_w - 2 * card_pad, Colour::rule);
          c.text(open ? "Advanced  -" : "Advanced  +", TypeRole::ui_sm, x0 + card_pad, y + std::round(12 * s),
                 std::round(160 * s), Colour::gold);
          hit(Rect{x0 + card_pad, y + std::round(8 * s), std::round(120 * s), std::round(28 * s)}, Scope::page,
              focus_index(FocusKind::advanced, section.id));
          if (page_focus(FocusKind::advanced, section.id)) {
            c.focused(Rect{x0 + card_pad, y + std::round(8 * s), std::round(120 * s), std::round(28 * s)});
          }
          y += std::round(40 * s);
          if (open) {
            const std::size_t advanced_from = out.items.size();
            draw_blocks(*section.advanced, true);
            mark_reveal(out, "advanced:" + page.id + "/" + section.id, advanced_from);
          }
        }
        if (own_actions > 0 && page.flow) {
          right = x0 + content_w - card_pad;
          draw_actions(y, std::round(30 * s));
          y += std::round(34 * s);
          if (!asks.empty() || !said.empty()) {
            y += asks.empty()
                     ? draw_wrapped(said, TypeRole::ui_sm, x0 + card_pad, y, content_w - 2 * card_pad, Colour::rot)
                     : draw_asked(asks, x0 + card_pad, y, content_w - 2 * card_pad);
          }
        }
        mark_reveal(out, "section:" + page.id + "/" + section.id, section_from);
      }
      y += std::round(12 * s);
      // The card under what it holds: its ground and its rule border, inserted before its contents.
      const Rect card{x0, card_top, content_w, y - card_top};
      Item ground;
      ground.shape = Shape::fill;
      ground.colour = Colour::ground_2;
      ground.clip = 1;
      ground.rect = card;
      ground.radius = std::round(tokens::radius::card * s);
      Item border = ground;
      border.shape = Shape::stroke;
      border.colour = Colour::rule;
      border.width = std::max(1.0f, std::round(s));
      out.insert(card_at, {ground, border});
      y += std::round(16 * s);
    }
    to_side(0);
    // A flow's buttons (D278): Back at the left; Skip and Next, or Done, at the right. Above them the space's refusal
    // of the last press, or what Next waits for; the pressed one reads "Working…" until its answer or a new step.
    if (show_detail && page.flow && page.tabs && !page.tabs->empty()) {
      std::string said;
      for (auto at = refusals_.lower_bound("flow:"); at != refusals_.end() && at->first.rfind("flow:", 0) == 0; ++at) {
        said = at->second;
      }
      const std::string blocked = flow_blocked();
      if (!said.empty()) {
        y += draw_wrapped(said, TypeRole::ui_sm, x0, y, content_w, Colour::rot) + std::round(8 * s);
      } else if (!blocked.empty()) {
        y += draw_wrapped(blocked, TypeRole::ui_sm, x0, y, content_w, Colour::ink_body) + std::round(8 * s);
      }
      const float bh = std::round(36 * s);
      const bool inert = !greyed_words(page.id).empty();
      const bool waiting = flow_waiting();
      const auto button = [&](const std::string& id, const std::string& label, float bx, bool primary, bool off) {
        const std::string words = waiting && flow_sent_.back().go == id ? std::string("Working\u2026") : label;
        const float w = c.width(words, TypeRole::ui) + std::round(32 * s);
        const Rect b{primary || id == "skip" ? bx - w : bx, y, w, bh};
        paint_button(b, "flow:" + id, primary ? Tone::primary : Tone::plain, words, TypeRole::ui, off ? 128 : 255,
                     std::round(16 * s), off && primary ? std::string_view(blocked) : std::string_view());
        hit(b, Scope::page, focus_index(FocusKind::flow, id));
        if (page_focus(FocusKind::flow, id)) {
          c.focused(b);
        }
        return b;
      };
      const bool last = tab_ + 1 >= page.tabs->size();
      const bool off = inert || waiting;
      if (tab_ > 0) {
        button("back", "Back", x0, false, off);
      }
      const std::string forward = last ? "done" : "next";
      const Rect next = button(forward, last ? page.flow->done.value_or("Done") : std::string("Next"), x0 + content_w, true,
                               off || !blocked.empty());
      if (flow_optional(tab_)) {
        button("skip", "Skip", next.x - std::round(12 * s), false, off);
      }
      y += bh + std::round(24 * s);
    }
    // The Related card at the foot.
    if (relates() &&
        std::any_of(page.related.begin(), page.related.end(),
                    [&](const std::string& id) { return link_to(id).page != nullptr; })) {
      const float top = y;
      const std::size_t card_at = out.items.size();
      y += std::round(16 * s);
      c.text("Related", TypeRole::eyebrow, x0 + card_pad, y, content_w, Colour::gold);
      y += std::round(line_height(TypeRole::eyebrow, s) + 8 * s);
      // Its links side by side, as many as have the room, each its page's name over its description, both wrapped and the
      // line of them as tall as its tallest (D380, D419).
      struct Link {
        std::string_view id;
        std::string_view name;
        std::string_view description;
      };
      std::vector<Link> links;
      for (const std::string& id : page.related) {
        if (const LinkTo to = link_to(id); to.page != nullptr) {
          links.push_back({id, to.page->name, to.page->description});
        }
      }
      const float row_w = content_w - 2 * card_pad;
      const float between = std::round(24 * s);
      const std::size_t across = std::clamp<std::size_t>(
          static_cast<std::size_t>(std::max(0.0f, (row_w + between) / (192 * s + between))), 1, links.size());
      const float link_w = std::floor((row_w - between * static_cast<float>(across - 1)) / static_cast<float>(across));
      const float inner = std::round(12 * s);  // the words clear of the focus ring, which goes round the link (D245)
      const float name_w = link_w - 2 * inner - std::round(24 * s);
      const float words_w = link_w - 2 * inner;
      const auto lines_h = [&](std::string_view words, TypeRole role, float w) {
        return std::round(line_height(role, s)) * static_cast<float>(wrapped_lines(words, role, w));
      };
      for (std::size_t first = 0; first < links.size(); first += across) {
        const std::size_t end = std::min(links.size(), first + across);
        float tall = std::round(44 * s);
        for (std::size_t k = first; k < end; ++k) {
          tall = std::max(tall, lines_h(links[k].name, TypeRole::ui, name_w) +
                                    lines_h(links[k].description, TypeRole::ui_sm, words_w) + 2 * std::round(8 * s));
        }
        for (std::size_t k = first; k < end; ++k) {
          const Rect cell{x0 + card_pad + (link_w + between) * static_cast<float>(k - first), y, link_w, tall};
          if (hovered(cell)) {
            c.fill(cell, Colour::tint_over);
          }
          hit(cell, Scope::page, focus_index(FocusKind::related, links[k].id));
          c.line(cell.x, cell.y, cell.w, Colour::rule);
          const float top_y = y + std::round(8 * s);
          const float name_h = draw_wrapped(links[k].name, TypeRole::ui, cell.x + inner, top_y, name_w, Colour::ink_hi);
          draw_wrapped(links[k].description, TypeRole::ui_sm, cell.x + inner, top_y + name_h, words_w, Colour::ink_mute);
          c.link_arrow(cell.right() - inner - std::round(8 * s), top_y + std::round(line_height(TypeRole::ui, s) / 2),
                       Colour::gold);
          if (page_focus(FocusKind::related, links[k].id)) {
            c.focused(cell);
          }
        }
        y += tall;
      }
      y += std::round(12 * s);
      Item ground;
      ground.shape = Shape::fill;
      ground.colour = Colour::ground_2;
      ground.clip = 1;
      ground.rect = Rect{x0, top, content_w, y - top};
      ground.radius = std::round(tokens::radius::card * s);
      Item border = ground;
      border.shape = Shape::stroke;
      border.colour = Colour::rule;
      border.width = std::max(1.0f, std::round(s));
      out.insert(card_at, {ground, border});
      y += std::round(16 * s);
    }
    std::erase_if(code_wraps_, [&](const auto& kept) {  // a document no longer drawn lets go of its lines (D400)
      return std::find(wraps_drawn.begin(), wraps_drawn.end(), kept.first) == wraps_drawn.end();
    });
    }
    y = std::max(y, master_bottom);
    const float content_bottom = y + scroll_;
    // Where the page is, at the page area's right edge: from its length as the scroll is bound by it, below.
    if (const float most = std::round(content_bottom - page_area.bottom() + std::round(24 * s)); most > 0) {
      const float lane = std::round(16 * s);
      c.clip = 1;
      draw_scroll(page_bar_, Held::page, Rect{page_area.right() - lane, page_area.y, lane, page_area.h},
                  page_area.y + std::round(4 * s), page_area.h - std::round(8 * s), page_area.h, page_area.h + most,
                  std::min(scroll_, most));
    } else {
      page_bar_ = {};
    }

    // ---- The key hints for the focused control, and the focus ring.
    out.body_end = static_cast<std::uint32_t>(out.items.size());
    c.clip = 0;
    c.line(page_x, H - footer_h, page_w, Colour::rule);
    std::string hints = "Esc  Back";
    const auto inert_kind = [&](const Focus& f) {  // what a greyed page's words stop; the rest acts as ever
      switch (f.kind) {
        case FocusKind::action:
        case FocusKind::section_action:
        case FocusKind::flow:
        case FocusKind::setting: return true;
        case FocusKind::cell:
        case FocusKind::row_action:
        case FocusKind::form_field:
        case FocusKind::form_submit:
        case FocusKind::row_secret:
        case FocusKind::editor:
        case FocusKind::part:
        case FocusKind::share: return block_greyed(f.block);
        default: return false;
      }
    };
    if (scope_ == Scope::page && !focus_.empty() && !greyed_words(page.id).empty() && inert_kind(focus_[page_focus_])) {
      hints = "Not available now    Esc  Back";  // a greyed page's controls (D188)
    } else if (scope_ == Scope::page && !focus_.empty()) {
      const Focus& f = focus_[page_focus_];
      if (f.kind == FocusKind::paging) {
        hints = f.id.ends_with("/more") ? "Enter  Show more    Esc  Back" : "Enter  Show the new rows    Esc  Back";
      } else if (f.kind == FocusKind::drawer) {
        const std::size_t slash = f.id.rfind('/');
        const auto open = drawer_open_.find(f.id.substr(0, slash));
        hints = open != drawer_open_.end() && open->second == f.id.substr(slash + 1) ? "Enter  Close    Esc  Close"
                                                                                       : "Enter  Open    Esc  Back";
      } else if (f.kind == FocusKind::greyed) {
        hints = "Enter  Go to the setting    Esc  Back";
      } else if (f.kind == FocusKind::shortcut) {
        // Its home's control, and its link (D189).
        const Setting& st = settings_[f.index];
        const bool changes = !st.locked && st.availability != "later" && st.type != SettingType::key_name &&
                             (st.type != SettingType::text || st.choices_from) && st.type != SettingType::secret;
        hints = current().flow ? (changes ? "← →  Change    Esc  Back" : "Esc  Back")
                : changes      ? "← →  Change    Enter  Go to its page    Esc  Back"
                               : "Enter  Go to its page    Esc  Back";
      } else if (f.kind == FocusKind::setting) {
        const Setting& st = settings_[f.index];
        // Enter types a value from the keyboard (D266); a pad's A, where Steam's keyboard can be shown (D326).
        hints = numeric(st.type) && !st.locked && !greyed(st) && st.availability != "later" &&
                        (!pad_mode_ || pad_keyboard_)
                    ? "← →  Change    Shift+← →  By ten    Enter  Type    R  Reset    Esc  Back"
                : numeric(st.type) ? "← →  Change    Shift+← →  By ten    R  Reset    Esc  Back"
                : st.type == SettingType::bool_ ? "Enter  Toggle    R  Reset    Esc  Back"
                : (st.type == SettingType::choice || st.type == SettingType::tri_state ||
                   (st.type == SettingType::text && st.choices_from))
                    ? "← →  Choose    R  Reset    Esc  Back"
                : st.type == SettingType::key_name && st.availability != "later"
                    ? "Enter  Press a new key    R  Reset    Esc  Back"  // captured in game since D209
                : st.type == SettingType::secret && st.availability != "later"
                    ? "Enter  Set a new one    R  Reset    Esc  Back"  // GraceUI's own field since G38 (a)
                : st.type == SettingType::text && st.availability != "later"
                    ? "Enter  Edit    R  Reset    Esc  Back"
                    : "Later version    Esc  Back";
        if (st.locked) {
          hints = "Locked in this version    Esc  Back";
        }
      } else if (f.kind == FocusKind::cell || f.kind == FocusKind::part) {
        hints = "Enter  Toggle    Esc  Back";  // a table's switch, as a setting's but with no default to reset to
      } else if (f.kind == FocusKind::master_row) {
        hints = "↑ ↓  Choose    →  Open    Esc  Back";
      } else if (f.kind == FocusKind::editor) {
        hints = editor_hints(f);
      } else if (f.kind == FocusKind::form_field) {
        hints = "Enter  Type    Esc  Back";
      } else if (f.kind == FocusKind::form_submit) {
        hints = "Enter  Send    Esc  Back";
      } else if (f.kind == FocusKind::row_secret) {
        hints = "Enter  Set    Esc  Back";
      } else if (f.kind == FocusKind::section_action) {
        hints = confirming_ == "section:" + f.id ? "Enter  Confirm    Esc  Back" : "Enter  Press    Esc  Back";
      } else if (f.kind == FocusKind::share) {
        hints = f.index == 0 ? "Enter  Copy    Esc  Back" : "Enter  Save    Esc  Back";
      } else if (f.kind == FocusKind::flow) {
        hints = "Enter  Press    Esc  Back";  // a flow's Back, Skip, Next or Done (D278)
      } else if (f.kind == FocusKind::map) {
        // A map (D303, D305): its own keys while it moves; on a pad the bumpers turn it, the right stick tilts it and
        // the triggers zoom. With layers, F (the right stick's press) walks its items (D312).
        const auto st = map_layer_state_.find(f.id);
        const bool items = st != map_layer_state_.end() && !st->second.drawn.empty();
        const bool walking = items && st->second.walking;
        hints = moving_map_ != f.id ? "Enter  Move the map    Esc  Back"
                : walking ? (pad_mode_ ? "↑ ↓  Next    Enter  More    Esc  Back to the map"
                                       : "← → ↑ ↓  Next    Enter  More    Esc  Back to the map")
                : pad_mode_ ? (items ? "↑ ↓  Move    LB RB  Turn    RS  Tilt    LT RT  Zoom    X  Whole map    "
                                       "R3  Find    Enter  Done"
                                     : "↑ ↓  Move    LB RB  Turn    RS  Tilt    LT RT  Zoom    X  Whole map    "
                                       "Enter  Done")
                : items ? "← → ↑ ↓  Move    Q E  Turn    Shift+↑ ↓  Tilt    PgUp PgDn  Zoom    R  Whole map    "
                          "F  Find    Enter  Done"
                        : "← → ↑ ↓  Move    Q E  Turn    Shift+↑ ↓  Tilt    PgUp PgDn  Zoom    R  Whole map    "
                          "Enter  Done";
      } else if (f.kind == FocusKind::graph) {
        // A graph (D362): while it is explored, the arrows walk its nodes in time and along links; on a pad the bumpers
        // turn it, the right stick tilts it and the triggers zoom, as on a map.
        hints = moving_graph_ != f.id ? "Enter  Explore the graph    Esc  Back"
                : pad_mode_ ? "← →  In time    ↑ ↓  Along links    A  Open    LB RB  Turn    RS  Tilt    LT RT  Zoom    "
                              "X  Whole graph    B  Back"
                            : "← →  In time    ↑ ↓  Along links    Enter  Open    Q E  Turn    Shift+↑ ↓  Tilt    "
                              "PgUp PgDn  Zoom    R  Whole graph    Esc  Back";
      } else if (f.kind == FocusKind::graph_kind) {
        hints = "Enter  Show or hide    Esc  Back";
      } else if (f.kind == FocusKind::graph_chain) {
        hints = pad_mode_ ? "← →  Steps    A  Show the chain, then open the step    B  Back"
                          : "← →  Steps    Enter  Show the chain, then open the step    Esc  Back";
      } else if (f.kind == FocusKind::graph_from || f.kind == FocusKind::graph_to) {
        hints = "← →  Earlier or later    Esc  Back";
      } else if (f.kind == FocusKind::map_layer) {
        hints = "Enter  Show or hide    Esc  Back";
      } else if (f.kind == FocusKind::map_time) {
        hints = "← →  Earlier or later    Esc  Back";
      } else if (f.kind == FocusKind::row_action) {
        hints = confirming_ == "row:" + f.id ? "Enter  Confirm    Esc  Back" : "Enter  Press    Esc  Back";
      } else if (f.kind == FocusKind::filter) {
        // A filter bar's control (D250).
        hints = f.id.ends_with("/search") ? "Enter  Type    Esc  Back"
                : f.id.ends_with("/clear") ? "Enter  Clear filters    Esc  Back"
                : f.id.ends_with("/dir")   ? "Enter  Reverse    Esc  Back"
                                           : "← →  Change    Esc  Back";
      } else {
        hints = f.kind == FocusKind::action && confirming_ == f.id ? "Enter  Confirm    Esc  Back"
                                                                   : "Enter  Open    Esc  Back";
      }
    } else if (scope_ == Scope::rail) {
      hints = "↑ ↓  Move    Enter  Open    →  Page    Esc  Close";
    } else if (scope_ == Scope::top) {
      hints = top_focus_ == kTopBrowser   ? "Enter  Open    ← →  Move    ↓  Page    Esc  Back"
              : top_focus_ == kTopAddress ? (address_shown() ? "Enter  Hide    ← →  Move    ↓  Page    Esc  Back"
                                                             : "Enter  Show    ← →  Move    ↓  Page    Esc  Back")
              : top_focus_ == kTopLive || top_focus_ == kTopScope
                                        ? "Enter  Change    ← →  Move    ↓  Page    Esc  Back"
              : top_focus_ == kTopQuick ? "Enter  Open    ← →  Move    ↓  Page    Esc  Back"
              : top_stops().size() > 1  ? "Enter  Search    →  Next    ↓  Page    Esc  Back"
                                        : "Enter  Search    ↓  Page    Esc  Back";
    }
    if (const std::string_view mouse = mouse_hints(); !mouse.empty()) {
      hints = mouse;  // over a map or a graph with the mouse in use: what its buttons and wheel do there (D509)
    }
    if (editing()) {
      // A field's keys (§5.3): every other key types into it.
      hints = edit_.kind == EditKind::search       ? "↑ ↓  Choose    Enter  Open    Esc  Close"
              : edit_.kind == EditKind::filter_search ? "Enter  Done    Esc  Clear    Ctrl+V  Paste"
              : edit_.kind == EditKind::form_field && edit_.prose ? "↑ ↓  Line    Enter  Next    Esc  Done    Ctrl+V  Paste"
              : edit_.kind == EditKind::form_field ? "Enter  Next    Esc  Done    Ctrl+V  Paste"
              : edit_.kind == EditKind::editor_notes || (edit_.kind == EditKind::editor_text && edit_.prose)
                  ? "↑ ↓  Line    Enter  Done    Esc  Done    Ctrl+V  Paste"
              : edit_.kind == EditKind::editor_text ? "Enter  Done    Esc  Done    Ctrl+V  Paste"
              : edit_.masked                       ? "Enter  Set    Esc  Cancel    Ctrl+V  Paste"
              : edit_.kind == EditKind::setting && setting(edit_.id) != nullptr && numeric(setting(edit_.id)->type)
                  ? "Enter  Set    Esc  Cancel"
                                                   : "Enter  Save    Esc  Cancel    Ctrl+V  Paste";
    }
    if (capture_open()) {
      hints = capture_.kind == CaptureKind::choice
                  ? capture_.stage == CaptureStage::sent     ? "Esc  Cancel"
                    : capture_.stage == CaptureStage::asking ? "Enter  Yes    Esc  Cancel"
                                                             : "↑ ↓  Choose    Enter  OK    Esc  Cancel"
              : capture_.kind == CaptureKind::words
                  ? capture_.stage == CaptureStage::sent     ? "Esc  Cancel"
                    : capture_.stage == CaptureStage::asking ? "Enter  Yes    Esc  Cancel"
                                                             : "Enter  OK    Esc  Cancel    Ctrl+V  Paste"
              : capture_.stage == CaptureStage::asking ? "Enter  Use it here    Esc  Cancel"
              : capture_.stage == CaptureStage::sent  ? "Esc  Cancel"
              : capture_.kind == CaptureKind::chord   ? "↑ ↓  Move    ← →  Change    Enter  Use    R  No pad chord    Esc  Cancel"
              : capture_.row                          ? "Press a key    Backspace  No key    Esc  Cancel"
                                                      : "Press a key    Esc  Cancel";
    }
    if (quick_open_ && has_quick()) {
      // The Quick switches menu's keys (D252): a choice steps, a switch flips.
      const protocol::QuickSwitch& q = (*pages_->quick)[std::min(quick_focus_, pages_->quick->size() - 1)];
      const Setting* st = q.key ? setting(*q.key) : nullptr;
      hints = st != nullptr && st->type == SettingType::choice ? "↑ ↓  Choose    ← →  Change    Esc  Close"
                                                               : "↑ ↓  Choose    Enter  Flip    Esc  Close";
    }
    footer_ = !hints_shown_ ? std::string() : pad_mode_ ? pad_words(hints) : hints;
    if (hints_shown_) {
      hints_line(c, hints, pad_mode_, page_x + gutter, H - footer_h, footer_h, page_w - 2 * gutter);  // D242, D246
    }
    if (c.focus_found && focus_shown_) {
      const float off = std::round(tokens::kGrace.size.focus_offset * s);
      const Rect on = scope_ == Scope::page && page_focus_ == pinned_stop_ ? pinned_line : c.focus;
      const Rect ring{on.x - off, on.y - off, on.w + 2 * off, on.h + 2 * off};
      c.clip = scope_ == Scope::page ? 1 : 0;
      const auto ring_first = static_cast<std::uint32_t>(out.items.size());
      c.stroke(ring, Colour::gold_hi, std::round(tokens::kGrace.size.focus_width * s),
               std::round((tokens::radius::control + tokens::kGrace.size.focus_offset) * s));
      if (scope_ == Scope::page) {
        out.ring_first = ring_first;  // the ring on the page fades in with its body (D272)
        out.ring_end = static_cast<std::uint32_t>(out.items.size());
      }
    }
    // A collapsed rail's flyout and its marks' names (D294), over the page: the open category's pages under its name, a
    // panel beside its mark; a focused or hovered mark's name in a tag beside it.
    if (narrow && !overlay.pages.empty()) {
      c.clip = 0;
      const float fly_x = menu_x + rail_w;
      const float fly_w = std::round(size::rail * s);
      const float inner = std::round(12 * s);
      const float title_h = std::round(line_height(TypeRole::eyebrow, s) + 16 * s);
      float fly_h = title_h + inner;
      for (const std::size_t i : overlay.pages) {
        fly_h += entry_h(rail_[i]);
      }
      const float fly_y = std::max(0.0f, std::min(overlay.pages_y, H - fly_h));
      const Rect panel{fly_x, fly_y, fly_w, fly_h};
      c.fill(panel, Colour::ground_0, std::round(tokens::radius::card * s));
      c.stroke(panel, Colour::edge, std::round(tokens::kGrace.size.edge_width * s), std::round(tokens::radius::card * s));
      hit(Rect{fly_x, fly_y, fly_w, title_h}, Scope::rail, overlay.category);  // its title: as the category's mark
      c.text(overlay.title, TypeRole::eyebrow, fly_x + inner, fly_y + std::round(10 * s), fly_w - 2 * inner, Colour::gold);
      float py = fly_y + title_h;
      for (const std::size_t i : overlay.pages) {
        const float h = entry_h(rail_[i]);
        const Rect row{fly_x, py, fly_w, h};
        hit(row, Scope::rail, i);
        const bool current_page = rail_[i].index == page_;
        if (current_page) {
          c.fill(row, Colour::tint_select);
          c.fill(Rect{fly_x, py, std::round(2 * s), h}, Colour::gold);
        }
        if (hovered(row)) {
          c.fill(row, Colour::tint_over);
        }
        c.text(pages_->pages[rail_[i].index].name, TypeRole::ui_sm, fly_x + inner,
               py + std::round((h - line_height(TypeRole::ui_sm, s)) / 2), fly_w - 2 * inner,
               current_page ? Colour::gold_hi : Colour::ink_mute);
        if (scope_ == Scope::rail && i == rail_focus_) {
          c.focused(rail_ring(row));
        }
        py += h;
      }
    }
    if (narrow && overlay.named != kNone) {
      c.clip = 0;
      const RailEntry& e = rail_[overlay.named];
      const RailLink* other = e.kind == RailEntry::Kind::head   ? &context_.head[e.index]
                              : e.kind == RailEntry::Kind::foot ? &context_.foot[e.index]
                                                                : nullptr;
      const std::string& name = e.kind == RailEntry::Kind::switcher ? context_.switcher
                                : other != nullptr                ? other->label
                                                                  : pages_->categories[e.in()].name;
      const float tag_h = std::round(28 * s);
      const float tag_w = c.width(name, TypeRole::ui_sm) + std::round(24 * s);
      const Rect tag{menu_x + rail_w + std::round(4 * s),
                     overlay.named_row.y + std::round((overlay.named_row.h - tag_h) / 2), tag_w, tag_h};
      c.fill(tag, Colour::ground_0, std::round(tokens::radius::control * s));
      c.stroke(tag, Colour::edge, std::round(tokens::kGrace.size.edge_width * s), std::round(tokens::radius::control * s));
      c.text(name, TypeRole::ui_sm, tag.x + std::round(12 * s), tag.y + std::round((tag_h - line_height(TypeRole::ui_sm, s)) / 2),
             tag_w, Colour::ink_hi);
    }
    // Search's results (§4.3), under its box and over the page: this space's settings, each by its label and its page.
    if (edit_.kind == EditKind::search && !search_query_.empty()) {
      c.clip = 0;
      const float rr = std::round(tokens::radius::control * s);
      const float rh = std::round((pad_mode_ ? size::row : 40) * s);  // 44 in pad mode (§5.4, D288)
      const float list_w = std::round(std::min(page_w - 2 * gutter, 560 * s));
      const std::size_t shown_rows = std::max<std::size_t>(search_hits_.size(), 1);
      const Rect list{search.x, search.bottom() + std::round(6 * s), list_w,
                      rh * static_cast<float>(shown_rows) + std::round(12 * s)};
      c.fill(list, Colour::ground_3, rr);
      c.stroke(list, Colour::edge, std::round(tokens::kGrace.size.edge_width * s), rr);
      const float pad = std::round(14 * s);
      if (search_hits_.empty()) {
        c.text("No results", TypeRole::ui_sm, list.x + pad,
               list.y + std::round(6 * s) + std::round((rh - line_height(TypeRole::ui_sm, s)) / 2), list.w - 2 * pad,
               Colour::ink_mute);
      }
      for (std::size_t i = 0; i < search_hits_.size(); ++i) {
        const SearchHit& found = search_hits_[i];
        const Rect row{list.x, list.y + std::round(6 * s) + rh * static_cast<float>(i), list.w, rh};
        if (i == search_pick_) {
          c.fill(row, Colour::tint_select);
          c.fill(Rect{row.x, row.y, std::round(2 * s), row.h}, Colour::gold);
        }
        if (hovered(row)) {
          c.fill(row, Colour::tint_over);
        }
        const float label_w = c.text(found.label, TypeRole::ui, row.x + pad,
                                     row.y + std::round((rh - line_height(TypeRole::ui, s)) / 2), row.w / 2, Colour::ink_hi);
        // Its home page, or a page's category, and another space's name before it (D219).
        const std::string where = found.space.empty()   ? found.where
                                  : found.where.empty() ? found.space_name
                                                        : found.space_name + " \u203A " + found.where;
        c.text(where, TypeRole::ui_sm, row.x + pad + label_w + std::round(12 * s),
               row.y + std::round((rh - line_height(TypeRole::ui_sm, s)) / 2),
               std::max(0.0f, row.w - 2 * pad - label_w - std::round(12 * s)), Colour::ink_mute);
        hit(row, Scope::top, i + 1);
      }
    }
    // The Quick switches menu (D252), over the page under its pill: a row a switch, its words, the page it lives in and
    // its control; a session switch's state as the space last published it, and none claimed until it has come.
    const std::size_t quick_from = out.items.size();  // what opens over the page fades in, in game (D325)
    if (quick_open_ && has_quick()) {
      c.clip = 0;
      const auto& quick = *pages_->quick;
      const float card_w = std::min(std::round(480 * s), page_w - 2 * gutter);
      const float pad = std::round(16 * s);
      const float rh = std::round(60 * s);
      const float radius = std::round(tokens::radius::card * s);
      const Rect card{std::max(page_x + gutter, quick_pill.right() - card_w), bar_h + std::round(6 * s), card_w,
                      rh * static_cast<float>(quick.size()) + 2 * pad};
      c.fill(card, Colour::ground_2, radius);
      c.stroke(card, Colour::rule, std::max(1.0f, std::round(s)), radius);
      hit(card, Scope::top, kQuickRow - 1);  // its ground: a press there keeps it open
      const auto page_name = [&](const std::string& id) {
        for (const protocol::Page& p : pages_->pages) {
          if (p.id == id) {
            return p.name;
          }
        }
        return id;
      };
      for (std::size_t i = 0; i < quick.size(); ++i) {
        const protocol::QuickSwitch& q = quick[i];
        const Rect row{card.x, card.y + pad + rh * static_cast<float>(i), card.w, rh};
        std::string label;
        std::string home;
        std::string words;  // a choice's
        bool is_switch = true;
        bool known = true;
        bool on = false;
        if (q.key) {
          const Setting* st = setting(*q.key);
          if (st == nullptr) {
            continue;
          }
          label = st->label;
          home = st->home;
          const Json& v = value(*q.key);
          if (st->type == SettingType::bool_) {
            on = v.is_boolean() && v.get<bool>();
          } else {
            is_switch = false;
            for (const protocol::Choice& choice : st->choices.value_or(std::vector<protocol::Choice>{})) {
              if (v.is_string() && choice.value == v.get_ref<const std::string&>()) {
                words = choice.label;
              }
            }
          }
        } else {
          label = *q.label;
          home = *q.home;
          const Json* body = latest(q.state->topic);
          known = body != nullptr && body->is_object() && body->contains(q.state->field) &&
                  (*body)[q.state->field].is_boolean();
          on = known && (*body)[q.state->field].get<bool>();
        }
        if (i == quick_focus_) {
          c.fill(row, Colour::tint_select);
        }
        if (hovered(row)) {
          c.fill(row, Colour::tint_over);
        }
        const float text_w = row.w - 2 * pad - std::round(140 * s);
        const float ty = row.y + std::round((rh - line_height(TypeRole::ui, s) - line_height(TypeRole::ui_sm, s)) / 2);
        c.text(label, TypeRole::ui, row.x + pad, ty, text_w, Colour::ink_hi);
        c.text("Lives in " + page_name(home), TypeRole::ui_sm, row.x + pad, ty + line_height(TypeRole::ui, s), text_w,
               Colour::ink_faint);
        const float mid = row.y + rh / 2;
        if (is_switch && known) {
          const Rect control{row.right() - pad - std::round(40 * s), mid - std::round(11 * s), std::round(40 * s),
                             std::round(22 * s)};
          c.toggle(control, on, s);
          state_word(control, on, 255);
        } else {
          const std::string shown = is_switch ? std::string("Not known yet") : words;
          const float w = c.width(shown, TypeRole::ui_sm);
          c.text(shown, TypeRole::ui_sm, row.right() - pad - w, mid - std::round(line_height(TypeRole::ui_sm, s) / 2),
                 w + 1, is_switch ? Colour::ink_mute : Colour::ink_body);
        }
        hit(row, Scope::top, kQuickRow + i);
        if (i == quick_focus_) {
          c.focused(row);
        }
      }
    }
    mark_reveal(out, "quick", quick_from);
    // Why a button takes no press now (§3.8's tooltip, D501): beside it, under the pointer or the focus; over it where
    // there is no room below.
    if (why_not && !capture_open() && !sheet_open_ && !quick_open_) {
      const float tip_pad = std::round(10 * s);
      const float most = std::min(std::round(360 * s), page_w - 2 * gutter) - 2 * tip_pad;
      const float tip_w = std::min(most, c.width(why_not->words, TypeRole::ui_sm) + 1);
      const float tip_h = std::round(line_height(TypeRole::ui_sm, s)) *
                              static_cast<float>(wrapped_lines(why_not->words, TypeRole::ui_sm, tip_w)) +
                          std::round(12 * s);
      const float gap = std::round(6 * s);
      Rect tip{why_not->at.x, why_not->at.bottom() + gap, tip_w + 2 * tip_pad, tip_h};
      tip.x = std::max(page_x + gutter, std::min(tip.x, page_x + page_w - gutter - tip.w));
      if (tip.bottom() > page_area.bottom()) {
        tip.y = why_not->at.y - gap - tip_h;
      }
      c.clip = 0;
      c.fill(tip, Colour::ground_4, std::round(tokens::radius::control * s));
      c.stroke(tip, Colour::edge, std::round(tokens::kGrace.size.edge_width * s), std::round(tokens::radius::control * s));
      draw_wrapped(why_not->words, TypeRole::ui_sm, tip.x + tip_pad, tip.y + std::round(6 * s), tip_w, Colour::ink_hi);
    }
    // The capture's modal (D209), over everything: the page under it takes no pointer.
    const std::size_t capture_from = out.items.size();
    pick_rects_.clear();
    if (capture_.kind == CaptureKind::choice) {
      // The window to choose from (1.41, D502): its title, a search over a long list, the choices with what is said of
      // each, then Cancel and OK; the space's words for a refusal or a question over them.
      hits_.clear();
      covered = false;
      c.clip = 0;
      c.fill(Rect{0, 0, W, H}, Colour::scrim, 0, 160);
      bool published = false;
      const std::vector<Pick> all = all_choices(published);
      const std::vector<Pick> shown = found_choices(all);
      const bool chosen_here = std::any_of(shown.begin(), shown.end(),
                                           [&](const Pick& pick) { return pick.value == capture_.picked; });
      const float card_w = std::min(std::round(680 * s), page_w - 2 * gutter);
      const float pad = std::round(28 * s);
      const float inner = card_w - 2 * pad;
      const float title_h = std::round(line_height(TypeRole::display_md, s)) *
                            static_cast<float>(wrapped_lines(capture_.title, TypeRole::display_md, inner));
      const float search_h = all.size() > kPickSearchOver ? std::round(32 * s) + std::round(12 * s) : 0.0f;
      const std::string said = capture_.words;
      const float said_h = said.empty() ? 0.0f
                                        : std::round(line_height(TypeRole::ui, s)) *
                                                  static_cast<float>(wrapped_lines(said, TypeRole::ui, inner)) +
                                              std::round(12 * s);
      const float button_h = std::round((pad_mode_ ? size::row : 36) * s);
      const float hints_h = std::round(24 * s);
      const float row_h = std::round((pad_mode_ ? size::row : 40) * s);
      const float others = 2 * pad + title_h + std::round(16 * s) + search_h + said_h + std::round(20 * s) + button_h +
                           std::round(16 * s) + hints_h;
      // As tall as its whole list, whatever the search finds, up to ten rows and the room there is.
      const float rows = row_h * static_cast<float>(std::max<std::size_t>(all.size(), 1));
      const float view_h = std::max(row_h, std::min({rows, 10 * row_h, H - 2 * std::round(24 * s) - others}));
      const Rect card{std::round(page_x + (page_w - card_w) / 2), std::round((H - others - view_h) / 2), card_w,
                      others + view_h};
      const float rr = std::round(tokens::radius::control * 2 * s);
      const float line = std::round(tokens::kGrace.size.edge_width * s);
      c.fill(card, Colour::ground_2, rr);
      c.stroke(card, Colour::edge, line, rr);
      const float x = card.x + pad;
      float cy = card.y + pad;
      cy += draw_wrapped(capture_.title, TypeRole::display_md, x, cy, inner, Colour::ink_hi) + std::round(16 * s);
      if (search_h > 0) {
        const Rect box{x, cy, inner, std::round(32 * s)};
        const bool typing = edit_.kind == EditKind::choice;
        draw_field(box, typing ? edit_.field.text() : capture_.query, Colour::ink_body, typing, 255, TypeRole::ui_sm);
        if (capture_.query.empty()) {
          draw_example(box, "Search", 255);
        }
        if (hovered(box) && !typing) {
          c.fill(box, Colour::tint_over, std::round(tokens::radius::control * s));
        }
        pick_rects_.emplace_back("pick-search", box);
        cy += search_h;
      }
      const Rect frame{x, cy, inner, view_h};
      c.fill(frame, Colour::ground_1, std::round(tokens::radius::control * s));
      c.stroke(frame, Colour::rule, line, std::round(tokens::radius::control * s));
      const float high = row_h * static_cast<float>(shown.size());
      const float most = std::max(0.0f, high - view_h);
      if (capture_.follow && chosen_here) {
        const auto at = std::find_if(shown.begin(), shown.end(), [&](const Pick& p) { return p.value == capture_.picked; });
        const float top = row_h * static_cast<float>(at - shown.begin());
        const float sight = std::min(row_h / 2, (view_h - row_h) / 2);  // half a row more, so that the next is seen
        capture_.scroll = std::min(capture_.scroll, top - sight);
        capture_.scroll = std::max(capture_.scroll, top + row_h + sight - view_h);
      }
      capture_.scroll = std::round(std::clamp(capture_.scroll, 0.0f, most));
      choice_bar_ = ScrollBar{};
      out.clips.push_back(frame);
      c.clip = static_cast<std::uint16_t>(out.clips.size() - 1);
      const float text_y = std::round((row_h - line_height(TypeRole::ui, s)) / 2);
      const float note_y = std::round((row_h - line_height(TypeRole::ui_sm, s)) / 2);
      const float side = std::round(14 * s);
      if (shown.empty()) {
        const Json* body = latest(capture_.topic);
        const std::string own = body != nullptr && body->is_object() ? cell_words(*body, "empty") : std::string();
        const std::string none = !published      ? std::string("One moment\u2026")
                                 : !all.empty()  ? std::string("Nothing found")
                                 : !own.empty()  ? own
                                                 : std::string("Nothing to choose from yet");
        c.text(none, TypeRole::ui, x + side, frame.y + text_y, inner - 2 * side, Colour::ink_mute);
      }
      for (std::size_t i = 0; i < shown.size(); ++i) {
        const Pick& pick = shown[i];
        const Rect r{x, frame.y + row_h * static_cast<float>(i) - capture_.scroll, inner, row_h};
        if (r.bottom() <= frame.y || r.y >= frame.bottom()) {
          continue;  // out of sight: nothing drawn, nothing to press
        }
        const bool mine = pick.value == capture_.picked;
        const std::string name = "pick:" + pick.value;
        if (mine) {
          c.fill(r, Colour::tint_select);
          c.fill(Rect{r.x, r.y, std::round(2 * s), r.h}, Colour::gold);
        }
        if (press_.name == name) {
          c.fill(r, Colour::tint_press);
        } else if (hovered(r) && capture_.stage == CaptureStage::waiting) {
          c.fill(r, Colour::tint_over);
        }
        const std::string note = pick.value != capture_.in_use ? pick.note
                                 : pick.note.empty()           ? std::string("In use")
                                                               : "In use \u00B7 " + pick.note;
        const float note_w = note.empty() ? 0.0f : std::min(c.width(note, TypeRole::ui_sm) + 1, std::round(inner * 0.5f));
        const float label_w = inner - 2 * side - (note.empty() ? 0.0f : note_w + std::round(16 * s));
        c.summary(pick.label, TypeRole::ui, r.x + side, r.y + text_y, label_w, mine ? Colour::gold_hi : Colour::ink_hi);
        if (!note.empty()) {
          c.summary(note, TypeRole::ui_sm, r.right() - side - note_w, r.y + note_y, note_w, Colour::ink_mute);
        }
        pick_rects_.emplace_back(name, Rect{r.x, std::max(r.y, frame.y), r.w,
                                            std::min(r.bottom(), frame.bottom()) - std::max(r.y, frame.y)});
      }
      if (most > 0) {
        const float lane = std::round(16 * s);
        draw_scroll(choice_bar_, Held::choice, Rect{frame.right() - lane, frame.y, lane, frame.h},
                    frame.y + std::round(4 * s), frame.h - std::round(8 * s), view_h, high, capture_.scroll);
      }
      c.clip = 0;
      cy = frame.bottom();
      if (!said.empty()) {
        cy += std::round(12 * s);
        cy += draw_wrapped(said, TypeRole::ui, x, cy, inner, Colour::ink_hi);
      }
      cy += std::round(20 * s);
      const auto button = [&](const std::string& name, Tone tone, std::string_view words, float right, bool usable) {
        const float w = std::max(std::round(96 * s), c.width(words, TypeRole::ui) + std::round(32 * s));
        const Rect r{right - w, cy, w, button_h};
        paint_button(r, name, tone, words, TypeRole::ui, usable ? 255 : 128);
        pick_rects_.emplace_back(name, r);
        return r.x;
      };
      const bool asks = capture_.stage == CaptureStage::asking;
      const float left = button("pick-ok", Tone::primary, asks ? "Yes" : "OK", card.right() - pad,
                                asks || capture_.stage == CaptureStage::sent || chosen_here);
      button("pick-cancel", Tone::plain, "Cancel", left - std::round(12 * s), true);
      answered_itself = false;
      hints_line(c, hints, pad_mode_, x, cy + button_h + std::round(16 * s), hints_h, inner);
    } else if (capture_.kind == CaptureKind::words) {
      // The window a row's words are changed in (1.44, D511): its title, the field under its label, then Cancel and OK;
      // the space's words for a refusal or a question over them. As tall as what is typed.
      hits_.clear();
      covered = false;
      c.clip = 0;
      c.fill(Rect{0, 0, W, H}, Colour::scrim, 0, 160);
      const float card_w = std::min(std::round(680 * s), page_w - 2 * gutter);
      const float pad = std::round(28 * s);
      const float inner = card_w - 2 * pad;
      const float title_h = std::round(line_height(TypeRole::display_md, s)) *
                            static_cast<float>(wrapped_lines(capture_.title, TypeRole::display_md, inner));
      const float label_h = std::round(line_height(TypeRole::ui, s)) + std::round(6 * s);
      const bool typing = edit_.kind == EditKind::words;
      const float field_h = capture_.prose ? prose_height(inner, capture_.query, typing) : std::round(32 * s);
      const std::string said = capture_.words;
      const float said_h = said.empty() ? 0.0f
                                        : std::round(line_height(TypeRole::ui, s)) *
                                                  static_cast<float>(wrapped_lines(said, TypeRole::ui, inner)) +
                                              std::round(12 * s);
      const float button_h = std::round((pad_mode_ ? size::row : 36) * s);
      const float hints_h = std::round(24 * s);
      const float card_h = 2 * pad + title_h + std::round(16 * s) + label_h + field_h + said_h + std::round(20 * s) +
                           button_h + std::round(16 * s) + hints_h;
      const Rect card{std::round(page_x + (page_w - card_w) / 2), std::max(0.0f, std::round((H - card_h) / 2)), card_w,
                      card_h};
      const float rr = std::round(tokens::radius::control * 2 * s);
      c.fill(card, Colour::ground_2, rr);
      c.stroke(card, Colour::edge, std::round(tokens::kGrace.size.edge_width * s), rr);
      const float x = card.x + pad;
      float cy = card.y + pad;
      cy += draw_wrapped(capture_.title, TypeRole::display_md, x, cy, inner, Colour::ink_hi) + std::round(16 * s);
      c.text(capture_.label, TypeRole::ui, x, cy, inner, Colour::ink_body);
      cy += label_h;
      const Rect box{x, cy, inner, field_h};
      const std::uint8_t alpha = capture_.stage == CaptureStage::waiting ? 255 : 128;
      if (capture_.prose) {
        prose_well(x, cy, inner, capture_.query, typing, std::string(), alpha, FocusKind::form_field, "words-field");
      } else {
        draw_field(box, typing ? edit_.field.text() : capture_.query, Colour::ink_body, typing, alpha, TypeRole::ui);
      }
      pick_rects_.emplace_back("words-field", box);
      cy += field_h;
      if (!said.empty()) {
        cy += std::round(12 * s);
        cy += draw_wrapped(said, TypeRole::ui, x, cy, inner,
                           capture_.stage == CaptureStage::asking ? Colour::ink_hi : Colour::rot);
      }
      cy += std::round(20 * s);
      const auto button = [&](const std::string& name, Tone tone, std::string_view words, float right, bool usable) {
        const float w = std::max(std::round(96 * s), c.width(words, TypeRole::ui) + std::round(32 * s));
        const Rect r{right - w, cy, w, button_h};
        paint_button(r, name, tone, words, TypeRole::ui, usable ? 255 : 128);
        pick_rects_.emplace_back(name, r);
        return r.x;
      };
      const bool asks = capture_.stage == CaptureStage::asking;
      const float left = button("pick-ok", Tone::primary, asks ? "Yes" : "OK", card.right() - pad,
                                capture_.stage != CaptureStage::waiting || !one_paragraph(capture_.query).empty());
      button("pick-cancel", Tone::plain, "Cancel", left - std::round(12 * s), true);
      answered_itself = false;
      hints_line(c, hints, pad_mode_, x, cy + button_h + std::round(16 * s), hints_h, inner);
    } else if (capture_open()) {
      hits_.clear();
      c.clip = 0;
      c.fill(Rect{0, 0, W, H}, Colour::scrim, 0, 160);
      const float card_w = std::min(std::round(680 * s), page_w - 2 * gutter);
      const float pad = std::round(28 * s);
      const float inner = card_w - 2 * pad;
      // Its words, wrapped to the card.
      const auto wrap = [&](std::string_view text, TypeRole role) {
        std::vector<std::string> lines;
        std::string line;
        std::size_t at = 0;
        while (at < text.size()) {
          const std::size_t end = std::min(text.find(' ', at), text.size());
          const std::string word(text.substr(at, end - at));
          const std::string tried = line.empty() ? word : line + " " + word;
          if (!line.empty() && c.width(tried, role) > inner) {
            lines.push_back(line);
            line = word;
          } else {
            line = tried;
          }
          at = end + 1;
        }
        if (!line.empty()) {
          lines.push_back(line);
        }
        return lines;
      };
      std::string body = capture_.words;
      if (body.empty()) {
        body = capture_.stage == CaptureStage::sent ? "One moment…"
               : capture_.kind == CaptureKind::chord
                   ? "Choose the button held first, then the one pressed while it is held."
                   : capture_.row ? "Press the key to use, with Ctrl, Shift or Alt if you like."
                                  : "Press the key to use, on its own.";
      }
      const std::vector<std::string> title_lines = wrap(capture_.title, TypeRole::display_md);
      const std::vector<std::string> body_lines = wrap(body, TypeRole::ui);
      const float title_h = line_height(TypeRole::display_md, s);
      const float body_h = line_height(TypeRole::ui, s);
      const float picker_h = std::round(44 * s);
      const float hints_h = std::round(24 * s);  // a key cap's line (D246)
      float card_h = pad * 2 + title_h * static_cast<float>(title_lines.size()) + std::round(12 * s) +
                     body_h * static_cast<float>(body_lines.size()) + std::round(20 * s) + hints_h;
      if (capture_.kind == CaptureKind::chord && capture_.stage == CaptureStage::waiting) {
        card_h += std::round(16 * s) + 2 * picker_h;
      }
      const Rect card{std::round(page_x + (page_w - card_w) / 2), std::round((H - card_h) / 2), card_w, card_h};
      const float rr = std::round(tokens::radius::control * 2 * s);
      c.fill(card, Colour::ground_2, rr);
      c.stroke(card, Colour::edge, std::round(tokens::kGrace.size.edge_width * s), rr);
      float cy = card.y + pad;
      for (const std::string& line : title_lines) {
        c.text(line, TypeRole::display_md, card.x + pad, cy, inner, Colour::ink_hi);
        cy += title_h;
      }
      cy += std::round(12 * s);
      const Colour body_ink = capture_.words.empty() ? Colour::ink_mute : Colour::ink_hi;
      for (const std::string& line : body_lines) {
        c.text(line, TypeRole::ui, card.x + pad, cy, inner, body_ink);
        cy += body_h;
      }
      if (capture_.kind == CaptureKind::chord && capture_.stage == CaptureStage::waiting) {
        cy += std::round(16 * s);
        for (std::size_t row = 0; row < 2; ++row) {
          const Rect line_rect{card.x + pad, cy, inner, picker_h - std::round(8 * s)};
          const std::string label = row == 0 ? "Held first" : "Then pressed";
          const std::string value =
              "←  " + std::string(kPadButtons[row == 0 ? capture_.anchor : capture_.key].name) + "  →";
          const float label_y = line_rect.y + std::round((line_rect.h - body_h) / 2);
          c.text(label, TypeRole::ui, line_rect.x + std::round(12 * s), label_y, inner / 2, Colour::ink_mute);
          const float value_w = c.width(value, TypeRole::ui);
          c.text(value, TypeRole::ui, line_rect.right() - value_w - std::round(12 * s), label_y, value_w + 1,
                 Colour::ink_hi);
          if (capture_.picker == row) {
            c.stroke(line_rect, Colour::gold_hi, std::round(tokens::kGrace.size.focus_width * s),
                     std::round(tokens::radius::control * s));
          }
          cy += picker_h;
        }
      }
      // Its keys, in the card where they can be read: the footer's are under its scrim. Key caps, or the pad's glyphs.
      hints_line(c, hints, pad_mode_, card.x + pad, cy + std::round(20 * s), hints_h, inner);
    }
    mark_reveal(out, "capture", capture_from);
    // The sheet (G9), over everything, as the capture's modal is: its title, its figure, its lines and its Close.
    const std::size_t sheet_from = out.items.size();
    if (sheet_open_) {
      covered = false;
      hits_.clear();
      c.clip = 0;
      c.fill(Rect{0, 0, W, H}, Colour::scrim, 0, 160);
      const float card_w = std::min(std::round(680 * s), page_w - 2 * gutter);
      const float pad = std::round(28 * s);
      const float inner = card_w - 2 * pad;
      const auto wrap = [&](std::string_view text, TypeRole role) {
        std::vector<std::string> lines;
        std::string line;
        std::size_t at = 0;
        while (at < text.size()) {
          const std::size_t end = std::min(text.find(' ', at), text.size());
          const std::string word(text.substr(at, end - at));
          const std::string tried = line.empty() ? word : line + " " + word;
          if (!line.empty() && c.width(tried, role) > inner) {
            lines.push_back(line);
            line = word;
          } else {
            line = tried;
          }
          at = end + 1;
        }
        if (!line.empty()) {
          lines.push_back(line);
        }
        return lines;
      };
      const std::vector<std::string> title_lines = wrap(sheet_.title, TypeRole::display_md);
      std::vector<std::vector<std::string>> body;
      std::size_t body_count = 0;
      for (const std::string& line : sheet_.lines) {
        body.push_back(wrap(line, TypeRole::ui));
        body_count += body.back().size();
      }
      const float title_h = line_height(TypeRole::display_md, s);
      const float figure_h = sheet_.figure.empty() ? 0.0f : line_height(TypeRole::display_xl, s) + std::round(24 * s);
      const float body_h = line_height(TypeRole::ui, s);
      const float gap = std::round(8 * s);
      const float button_h = std::round(44 * s);
      const float hints_h = line_height(TypeRole::ui_sm, s);
      const float card_h = pad * 2 + title_h * static_cast<float>(title_lines.size()) + std::round(12 * s) + figure_h +
                           body_h * static_cast<float>(body_count) +
                           gap * static_cast<float>(body.empty() ? 0 : body.size() - 1) + std::round(24 * s) +
                           button_h + std::round(14 * s) + hints_h;
      const Rect card{std::round(page_x + (page_w - card_w) / 2), std::round(std::max(0.0f, (H - card_h) / 2)), card_w,
                      card_h};
      const float rr = std::round(tokens::radius::control * 2 * s);
      c.fill(card, Colour::ground_2, rr);
      c.stroke(card, Colour::edge, std::round(tokens::kGrace.size.edge_width * s), rr);
      float cy = card.y + pad;
      for (const std::string& line : title_lines) {
        c.text(line, TypeRole::display_md, card.x + pad, cy, inner, Colour::ink_hi);
        cy += title_h;
      }
      cy += std::round(12 * s);
      if (!sheet_.figure.empty()) {
        const float figure_w = c.width(sheet_.figure, TypeRole::display_xl);
        c.text(sheet_.figure, TypeRole::display_xl, std::round(card.x + (card.w - figure_w) / 2), cy, figure_w + 1,
               Colour::gold_hi);
        cy += figure_h;
      }
      for (std::size_t i = 0; i < body.size(); ++i) {
        for (const std::string& line : body[i]) {
          c.text(line, TypeRole::ui, card.x + pad, cy, inner, Colour::ink_hi);
          cy += body_h;
        }
        cy += i + 1 < body.size() ? gap : 0.0f;
      }
      cy += std::round(24 * s);
      const std::string close_label = "Close";
      const float button_w = c.width(close_label, TypeRole::ui) + std::round(48 * s);
      const Rect button{card.x + pad, cy, button_w, button_h};
      const float br = std::round(tokens::radius::control * s);
      c.fill(button, Colour::ground_3, br);
      if (hovered(button)) {
        c.fill(button, Colour::tint_over, br);  // a press closes the sheet at once (D501)
      }
      c.stroke(button, Colour::gold_hi, std::round(tokens::kGrace.size.focus_width * s), br);
      c.text(close_label, TypeRole::ui, button.x + std::round(24 * s),
             button.y + std::round((button.h - line_height(TypeRole::ui, s)) / 2), button_w, Colour::ink_hi);
      sheet_close_ = button;
      c.text("Enter or Esc  Close", TypeRole::ui_sm, card.x + pad, button.bottom() + std::round(14 * s), inner,
             Colour::ink_faint);
    }
    mark_reveal(out, "sheet", sheet_from);
    if (out.reveal_end > out.reveal_first) {
      reveal_drawn_ = reveal_serial_;
    }
    out.reveal_serial = reveal_drawn_;  // an opening whose body is on its way fades in as it comes (D437)
    // Keep the focused element in view, unless the wheel has scrolled since a key last moved focus; within the page's
    // length either way. Then lay out once more.
    if (!regrouped && drawers_moved) {
      // Rows gained or lost their drawers: the focus list again, the focused element kept, and the page once more,
      // its scroll then kept as any layout's.
      regrouped = true;
      const std::string was = name_of(Scope::page, page_focus_);
      rebuild();
      if (scope_ == Scope::page) {
        for (std::size_t i = 0; i < focus_.size(); ++i) {
          if (name_of(Scope::page, i) == was) {
            page_focus_ = i;
            break;
          }
        }
      }
      continue;
    }
    if (pass == (regrouped ? 1 : 0)) {
      const float margin = std::round(24 * s);
      float next = scroll_;
      if (follow_ && scope_ == Scope::page && c.focus_found && !focus_pinned) {
        if (c.focus.bottom() + focus_foot + margin > page_area.bottom()) {
          next += c.focus.bottom() + focus_foot + margin - page_area.bottom();
        } else if (c.focus.y - focus_lead - margin < page_area.y) {
          next -= page_area.y - (c.focus.y - focus_lead - margin);
        }
      }
      scroll_most_ = std::round(std::max(0.0f, content_bottom - page_area.bottom() + margin));
      next = std::clamp(next, 0.0f, scroll_most_);
      if (std::round(next) != scroll_) {
        scroll_ = std::round(next);
        continue;
      }
    }
    break;
  }
  std::erase_if(feeds_, [](const auto& entry) { return !entry.second.drawn; });  // a feed not drawn forgets (D325)
}

// ---- The map in game (D301, D303, D305).

namespace {

constexpr float kMapZoomStep = 1.25f;              // a press of PgUp or PgDn, or a notch of the wheel
constexpr float kMapTurnStep = 0.261799388f;       // 15°, a press of Q or E (LB or RB)
constexpr float kMapTiltStep = 0.174532925f;       // 10°, a press of Shift+↑ or ↓ (the right stick)
constexpr float kMapTurnPerPixel = 0.0087266463f;  // 0.5° a pixel of a right drag, across or down

}  // namespace

const protocol::PageBlock* PageView::map_block(std::string_view map) const {
  for (const protocol::PageSection& section : sections()) {
    for (const auto* blocks : {&section.blocks, section.advanced ? &*section.advanced : nullptr}) {
      if (blocks == nullptr) {
        continue;
      }
      for (const protocol::PageBlock& block : *blocks) {
        if (block.kind == protocol::BlockKind::component && block.component == protocol::Component::map &&
            prop_text(block, "map") == map) {
          return &block;
        }
      }
    }
  }
  return nullptr;
}

std::vector<PageView::MapWant> PageView::map_wants() const {
  std::vector<MapWant> out;
  for (const protocol::PageSection& section : sections()) {
    if (!section_there(section)) {
      continue;  // none shown (D443): no picture is loaded for it
    }
    for (const auto* blocks : {&section.blocks, section.advanced ? &*section.advanced : nullptr}) {
      if (blocks == nullptr) {
        continue;
      }
      for (const protocol::PageBlock& block : *blocks) {
        if (block.kind != protocol::BlockKind::component || block.component != protocol::Component::map ||
            !block.topic) {
          continue;
        }
        const std::string id = prop_text(block, "map");
        const auto body = topics_.find(*block.topic);
        if (id.empty() || body == topics_.end() || !body->second.is_object() || !body->second.contains("rev") ||
            !body->second["rev"].is_number_integer() || body->second["rev"].get<std::int64_t>() < 0) {
          continue;  // not published: nothing is composed, nothing is asked (invariant 2)
        }
        const auto rev = body->second["rev"].get<std::int64_t>();
        if (rev > 0xFFFFFFFFll ||
            std::any_of(out.begin(), out.end(), [&](const MapWant& w) { return w.map == id; })) {
          continue;
        }
        out.push_back(MapWant{id, static_cast<std::uint32_t>(rev)});
      }
    }
  }
  return out;
}

void PageView::set_map_texture(std::string_view map, const MapTexture& texture) {
  MapTexture& kept = map_textures_[std::string(map)];
  // A new revision's land of another size: its view starts again from the whole map; the same land keeps its view.
  if (kept.relief && texture.relief &&
      (kept.relief->metres_w != texture.relief->metres_w || kept.relief->metres_h != texture.relief->metres_h)) {
    map_cameras_.erase(std::string(map));
  }
  kept = texture;
  if (texture.picture != MapPicture::ready && moving_map_ == map) {
    moving_map_.clear();
  }
  if (texture.picture != MapPicture::ready && dragging_map_ == map) {
    dragging_map_.clear();
  }
}

Orbit PageView::map_view(std::string_view map) const {
  const auto cam = map_cameras_.find(map);
  return cam == map_cameras_.end() ? Orbit{} : cam->second.orbit;
}

float PageView::map_zoom(std::string_view map) const {
  const auto cam = map_cameras_.find(map);
  const auto tex = map_textures_.find(map);
  const auto frame = map_frames_.find(map);
  if (cam == map_cameras_.end() || !cam->second.placed || tex == map_textures_.end() || !tex->second.relief ||
      frame == map_frames_.end() || frame->second.h <= 0) {
    return 1.0f;
  }
  return relief_zoom(cam->second.orbit, *tex->second.relief, frame->second.w / frame->second.h);
}

PageView::MapCamera* PageView::map_camera(std::string_view map, const ReliefField*& field, Rect& frame) {
  const auto cam = map_cameras_.find(map);
  const auto tex = map_textures_.find(map);
  const auto at = map_frames_.find(map);
  if (cam == map_cameras_.end() || !cam->second.placed || tex == map_textures_.end() ||
      tex->second.picture != MapPicture::ready || !tex->second.relief || at == map_frames_.end()) {
    return nullptr;
  }
  field = tex->second.relief.get();
  frame = at->second;
  return &cam->second;
}

// Nearer by `factor` (above 1) or farther, about a point of the display, whose ground stays under it (the browser's
// wheel, D300).
void PageView::zoom_map(std::string_view map, float factor, float at_x, float at_y) {
  const ReliefField* field = nullptr;
  Rect frame;
  MapCamera* cam = map_camera(map, field, frame);
  if (cam == nullptr) {
    return;
  }
  float bx = 0;
  float bz = 0;
  const bool before = relief_ground_at(cam->orbit, *field, frame, at_x, at_y, bx, bz);
  cam->orbit.distance /= factor;
  cam->orbit = relief_clamp(cam->orbit, *field);
  float ax = 0;
  float az = 0;
  if (before && relief_ground_at(cam->orbit, *field, frame, at_x, at_y, ax, az)) {
    cam->orbit.x += bx - ax;
    cam->orbit.z += bz - az;
    cam->orbit = relief_clamp(cam->orbit, *field);
  }
}

bool PageView::map_key(const Input& in) {
  // A map's legend entry and its timeline (D312).
  if (scope_ == Scope::page && page_focus_ < focus_.size() && !editing() && !capture_open()) {
    const Focus& f = focus_[page_focus_];
    if (f.kind == FocusKind::map_layer && in.key == Key::activate) {
      if (!in.repeat) {
        // Shown or hidden for the moment; the space is not told (proposal 0018 §2).
        const std::size_t slash = f.id.find('/');  // a map's id has none (D296)
        const std::string map = f.id.substr(0, slash);
        const std::string layer = f.id.substr(slash + 1);
        MapLayerState& st = map_layer_state_[map];
        if (st.hidden.erase(layer) == 0) {
          st.hidden.insert(layer);
        }
        st.walking = false;
        st.walk.clear();
        const std::string was = f.id;
        rebuild();  // its timeline may come or go with it
        for (std::size_t i = 0; i < focus_.size(); ++i) {
          if (focus_[i].kind == FocusKind::map_layer && focus_[i].id == was) {
            page_focus_ = i;
          }
        }
      }
      return true;
    }
    if (f.kind == FocusKind::map_time && (in.key == Key::left || in.key == Key::right)) {
      // A twentieth of its span a press, never past now; at now it follows now again.
      MapLayerState& st = map_layer_state_[f.id];
      const double span = st.last - st.first;
      const double step = span > 0 ? span / 20 : 1;
      double t = st.time < 0 ? st.last : std::min(st.time, st.last);
      t = in.key == Key::left ? std::max(st.first, t - step) : t + step;
      st.time = t >= st.last ? -1 : t;
      return true;
    }
  }
  if (moving_map_.empty()) {
    // Enter or A on a map begins moving it, once it is drawn.
    if (in.key != Key::activate || in.repeat || editing() || capture_open() || scope_ != Scope::page ||
        page_focus_ >= focus_.size() || focus_[page_focus_].kind != FocusKind::map) {
      return false;
    }
    const auto tex = map_textures_.find(focus_[page_focus_].id);
    if (tex != map_textures_.end() && tex->second.picture == MapPicture::ready) {
      moving_map_ = focus_[page_focus_].id;
    }
    return true;
  }
  const ReliefField* field = nullptr;
  Rect frame;
  MapCamera* cam = map_camera(moving_map_, field, frame);
  if (cam == nullptr) {
    // Not drawn yet: Enter or Esc still ends the moving; nothing else moves.
    if ((in.key == Key::activate || in.key == Key::back) && !in.repeat) {
      moving_map_.clear();
    }
    return in.key != Key::search && in.key != Key::quick && in.key != Key::toggle_hints;
  }
  MapLayerState& layers = map_layer_state_[moving_map_];
  if (map_walk_key(in, moving_map_, layers)) {
    return true;
  }
  if (in.key != Key::search && in.key != Key::quick && in.key != Key::toggle_hints) {
    layers.fresh = false;  // moved: new things settle (D310)
  }
  Orbit& o = cam->orbit;
  switch (in.key) {
    // The arrows move across the land as the eye sees it; with Shift, ↑ and ↓ tilt it instead.
    case Key::left: o = relief_pan(o, -1, 0); break;
    case Key::right: o = relief_pan(o, 1, 0); break;
    case Key::up:
      o = in.shift ? Orbit{o.x, o.z, o.distance, o.yaw, o.pitch - kMapTiltStep} : relief_pan(o, 0, 1);
      break;
    case Key::down:
      o = in.shift ? Orbit{o.x, o.z, o.distance, o.yaw, o.pitch + kMapTiltStep} : relief_pan(o, 0, -1);
      break;
    // The right stick tilts: up towards straight above, down towards the horizon (never past 60°).
    case Key::scroll_up: o.pitch -= kMapTiltStep; break;
    case Key::scroll_down: o.pitch += kMapTiltStep; break;
    // Q and E (LB and RB) turn the view about the frame's middle, 15° a press.
    case Key::previous_tab: o.yaw -= kMapTurnStep; break;
    case Key::next_tab: o.yaw += kMapTurnStep; break;
    case Key::previous_page:
    case Key::next_page:
      zoom_map(moving_map_, in.key == Key::next_page ? kMapZoomStep : 1 / kMapZoomStep, frame.x + frame.w / 2,
               frame.y + frame.h / 2);
      return true;
    case Key::reset:
      if (frame.h > 0) {
        o = relief_home(*field, frame.w / frame.h);  // the whole map, north up, from straight above
      }
      return true;
    case Key::activate:
    case Key::back:
      if (!in.repeat) {
        moving_map_.clear();  // done: focus stays on the map, its view kept
      }
      return true;
    default:
      return false;  // search, the quick switches, the hints: as ever
  }
  o = relief_clamp(o, *field);
  return true;
}

bool PageView::map_pointer(const Pointer& in) {
  const auto ready_at = [&](float x, float y) -> std::string {
    for (const auto& [id, frame] : map_frames_) {
      const auto tex = map_textures_.find(id);
      if (tex != map_textures_.end() && tex->second.picture == MapPicture::ready && x >= frame.x &&
          x < frame.right() && y >= frame.y && y < frame.bottom()) {
        return id;
      }
    }
    return {};
  };
  switch (in.kind) {
    case Pointer::Kind::press: {
      const std::string id = ready_at(in.x, in.y);
      if (id.empty() || editing() || capture_open()) {
        return false;
      }
      if (!dragging_map_.empty() && in.button != drag_button_) {
        return true;  // another button while one drags is no drag of its own
      }
      const ReliefField* field = nullptr;
      Rect frame;
      MapCamera* cam = map_camera(id, field, frame);
      dragging_map_ = id;
      drag_button_ = in.button;
      turning_map_ = in.button == kButtonRight;
      drag_x_ = in.x;
      drag_y_ = in.y;
      press_x_ = in.x;
      press_y_ = in.y;
      // The left button, or the wheel held (D509), takes hold of the ground under it, which then follows the pointer
      // (the browser's drag).
      if (!turning_map_ && cam != nullptr &&
          !relief_ground_at(cam->orbit, *field, frame, in.x, in.y, drag_ground_x_, drag_ground_z_)) {
        drag_ground_x_ = cam->orbit.x;
        drag_ground_z_ = cam->orbit.z;
      }
      for (std::size_t i = 0; i < focus_.size(); ++i) {
        if (focus_[i].kind == FocusKind::map && focus_[i].id == id) {
          scope_ = Scope::page;
          page_focus_ = i;
        }
      }
      return true;
    }
    case Pointer::Kind::move: {
      if (dragging_map_.empty()) {
        return false;
      }
      const ReliefField* field = nullptr;
      Rect frame;
      if (MapCamera* cam = map_camera(dragging_map_, field, frame); cam != nullptr) {
        Orbit& o = cam->orbit;
        if (turning_map_) {
          // Across turns it, down tilts it: half a degree a pixel.
          o.yaw += (in.x - drag_x_) * kMapTurnPerPixel;
          o.pitch += (in.y - drag_y_) * kMapTurnPerPixel;
        } else {
          float gx = 0;
          float gz = 0;
          if (relief_ground_at(o, *field, frame, in.x, in.y, gx, gz)) {
            o.x += drag_ground_x_ - gx;
            o.z += drag_ground_z_ - gz;
          }
        }
        o = relief_clamp(o, *field);
      }
      drag_x_ = in.x;
      drag_y_ = in.y;
      return true;
    }
    case Pointer::Kind::release: {
      if (dragging_map_.empty()) {
        return false;
      }
      if (in.button != drag_button_) {
        return true;
      }
      const std::string id = dragging_map_;
      const bool click = in.button == kButtonLeft;
      dragging_map_.clear();
      turning_map_ = false;
      MapLayerState& st = map_layer_state_[id];
      if (click && std::hypot(in.x - press_x_, in.y - press_y_) < 4) {
        // A click, not a drag (D312): the item under it is the walk's, and its detail is shown.
        const int i = map_hit(st.placement, st.drawn, in.x, in.y, scale_);
        if (i >= 0) {
          const MapPlaced& p = st.placement.placed[static_cast<std::size_t>(i)];
          st.walk = st.drawn[p.layer].id + "/" + st.drawn[p.layer].items[p.item].id;
          st.walking = moving_map_ == id;
          map_choose(id, st, i);
        }
      } else {
        st.fresh = false;  // moved: new things settle (D310)
      }
      return true;
    }
    case Pointer::Kind::wheel: {
      const std::string id = ready_at(in.x, in.y);
      if (id.empty() || in.wheel == 0) {
        return false;
      }
      zoom_map(id, std::pow(kMapZoomStep, std::clamp(in.wheel, -4.0f, 4.0f)), in.x, in.y);
      map_layer_state_[id].fresh = false;
      return true;
    }
    case Pointer::Kind::leave:
      dragging_map_.clear();
      turning_map_ = false;
      return false;
  }
  return false;
}

// ---- A map's layers in game (D312).

const protocol::MapInfo* PageView::map_info(std::string_view map) const {
  if (!pages_->maps) {
    return nullptr;
  }
  for (const protocol::MapInfo& info : *pages_->maps) {
    if (info.id == map) {
      return &info;
    }
  }
  return nullptr;
}

const MapLayerBody& PageView::map_body(const std::string& topic, const MapLayerRules& rules, bool own) const {
  const auto body = topics_.find(topic);
  const auto serial = topic_serials_.find(topic);
  const std::uint64_t now = serial == topic_serials_.end() ? 0 : serial->second;
  MapBodyRead& read = map_bodies_[topic];
  if (read.serial != now || now == 0) {
    read.serial = now;
    read.body = body == topics_.end() ? MapLayerBody{} : read_map_layer_body(body->second, rules, own);
  }
  return read.body;
}

std::vector<MapLayerDrawn> PageView::map_layers_of(const protocol::MapInfo& info, MapLayerState& st) {
  std::vector<MapLayerDrawn> out;
  double first = std::numeric_limits<double>::infinity();
  double last = -std::numeric_limits<double>::infinity();
  bool timed = false;
  for (const protocol::MapLayer& layer : info.layers.value_or(std::vector<protocol::MapLayer>{})) {
    if (topics_.find(layer.topic) == topics_.end()) {
      continue;  // unpublished: nothing drawn, no legend entry (invariant 2)
    }
    if (st.opened.insert(layer.id).second && layer.shown && value(*layer.shown) != true) {
      st.hidden.insert(layer.id);  // its setting opens it hidden; the legend shows it for the moment
    }
    if (st.hidden.count(layer.id) != 0) {
      continue;
    }
    const MapLayerRules rules = map_layer_rules(info, layer);
    const MapLayerBody& own = map_body(layer.topic, rules, true);
    std::vector<const MapLayerBody*> members;
    if (rules.parts) {
      for (const std::string& part : own.parts) {
        const std::string topic = *layer.family + "/" + part;
        members.push_back(topics_.find(topic) != topics_.end() ? &map_body(topic, rules, false) : nullptr);
      }
    }
    MapLayerDrawn drawn;
    drawn.id = layer.id;
    drawn.name = layer.name;
    drawn.kind = layer.kind;
    drawn.tone = layer.tone.value_or(default_tone(layer.kind));
    drawn.icon = layer.icon;
    drawn.items = map_layer_items(own, members);
    double f = 0;
    double l = 0;
    if (map_items_timed(drawn.items, f, l)) {
      timed = true;
      first = std::min(first, f);
      last = std::max(last, l);
    }
    out.push_back(std::move(drawn));
  }
  st.timed = timed;
  if (timed) {
    // The timeline runs from the earliest time to now (D309), never past it; without a now, to the latest time.
    if (info.now_topic) {
      const auto now = topics_.find(*info.now_topic);
      if (now != topics_.end() && now->second.is_object() && now->second.contains("now") &&
          now->second["now"].is_number() && std::isfinite(now->second["now"].get<double>()) &&
          now->second["now"].get<double>() >= 0) {
        last = now->second["now"].get<double>();
      }
    }
    st.first = first;
    st.last = std::max(first, last);
  }
  return out;
}

std::vector<std::string> PageView::map_detail_families() const {
  std::vector<std::string> out;
  for (const protocol::PageSection& section : sections()) {
    for (const auto* blocks : {&section.blocks, section.advanced ? &*section.advanced : nullptr}) {
      if (blocks == nullptr) {
        continue;
      }
      for (const protocol::PageBlock& block : *blocks) {
        if (block.kind == protocol::BlockKind::component && block.component == protocol::Component::graph &&
            pages_->graphs) {
          // A graph's node opens its detail family's member as a map's mark does (D361); until a node is chosen,
          // in game where the graph is the browser's for now, the detail's section waits unshown.
          const std::string id = prop_text(block, "graph");
          for (const protocol::GraphInfo& graph : *pages_->graphs) {
            if (graph.id == id && graph.detail_family &&
                std::find(out.begin(), out.end(), *graph.detail_family) == out.end()) {
              out.push_back(*graph.detail_family);
            }
          }
          continue;
        }
        if (block.kind != protocol::BlockKind::component || block.component != protocol::Component::map) {
          continue;
        }
        if (const protocol::MapInfo* info = map_info(prop_text(block, "map")); info != nullptr && info->layers) {
          for (const protocol::MapLayer& layer : *info->layers) {
            if (layer.detail_family &&
                std::find(out.begin(), out.end(), *layer.detail_family) == out.end()) {
              out.push_back(*layer.detail_family);
            }
          }
        }
      }
    }
  }
  return out;
}

// Which side each section stands on (D426): 1 and 2, the left's and the right's, where a run of them, those with nothing
// to draw left out, has both; else 0, the page's whole width. As the browser's placed() (web/src/model/side.ts).
std::vector<int> PageView::sides_of(const std::vector<protocol::PageSection>& list) const {
  std::vector<int> out(list.size(), 0);
  for (std::size_t i = 0; i < list.size();) {
    const std::size_t from = i;
    bool found[2] = {false, false};
    for (const std::uint32_t column : {1u, 2u}) {
      for (; i < list.size() && list[i].column == column; ++i) {
        out[i] = static_cast<int>(column);
        found[column - 1] = found[column - 1] || draws(list[i]);
      }
    }
    if (!found[0] || !found[1]) {
      std::fill(out.begin() + static_cast<std::ptrdiff_t>(from), out.begin() + static_cast<std::ptrdiff_t>(i), 0);
    }
    i = std::max(i, from + 1);
  }
  return out;
}

// Whether a section is a sentence of the space's alone and there is none now, with no words of its own for that: it is
// not drawn, title and all, as nothing is said of what there is not (D419). A flow's step keeps its section.
bool PageView::says_nothing(const protocol::PageSection& section) const {
  if (current().flow || section.blocks.size() != 1 || section.status || (section.actions && !section.actions->empty()) ||
      (section.advanced && !section.advanced->empty())) {
    return false;
  }
  const protocol::PageBlock& block = section.blocks.front();
  if (block.kind != protocol::BlockKind::component || block.component != protocol::Component::computed_sentence ||
      !prop_text(block, "empty").empty()) {
    return false;
  }
  const Drawn now = drawn(block);
  return now.body == nullptr || cell_words(*now.body, "sentence").empty();
}

bool PageView::map_detail_waiting(const protocol::PageSection& section) const {
  if (!pages_->maps && !pages_->graphs) {
    return false;
  }
  const std::vector<std::string> families = map_detail_families();
  if (families.empty()) {
    return false;
  }
  const MapChoice* chosen = map_choice();
  bool any = false;
  for (const auto* blocks : {&section.blocks, section.advanced ? &*section.advanced : nullptr}) {
    if (blocks == nullptr) {
      continue;
    }
    for (const protocol::PageBlock& block : *blocks) {
      if (!block.topic || std::find(families.begin(), families.end(), *block.topic) == families.end()) {
        return false;  // a block of its own: the section is drawn
      }
      if (chosen != nullptr && chosen->family == *block.topic) {
        return false;  // its family's item is chosen
      }
      any = true;
    }
  }
  return any;
}

void PageView::map_choose(const std::string& map, const MapLayerState& st, int index) {
  if (index < 0 || static_cast<std::size_t>(index) >= st.placement.placed.size()) {
    return;
  }
  const MapPlaced& p = st.placement.placed[static_cast<std::size_t>(index)];
  const MapLayerDrawn& layer = st.drawn[p.layer];
  const MapItem& item = layer.items[p.item];
  const protocol::MapInfo* info = map_info(map);
  if (info == nullptr || item.detail.empty()) {
    return;
  }
  for (const protocol::MapLayer& declared : info->layers.value_or(std::vector<protocol::MapLayer>{})) {
    if (declared.id == layer.id && declared.detail_family) {
      map_chosen_[current().id] = MapChoice{*declared.detail_family, item.detail, layer.id + "/" + item.id,
                                            scope_id()};
      rebuild();  // its detail's sections are stops now, and their member is watched
      return;
    }
  }
}

bool PageView::map_walk_key(const Input& in, const std::string& map, MapLayerState& st) {
  const auto key_of = [&](int i) {
    const MapPlaced& p = st.placement.placed[static_cast<std::size_t>(i)];
    return st.drawn[p.layer].id + "/" + st.drawn[p.layer].items[p.item].id;
  };
  const auto index_of = [&]() {
    for (std::size_t i = 0; i < st.placement.placed.size(); ++i) {
      if (key_of(static_cast<int>(i)) == st.walk) {
        return static_cast<int>(i);
      }
    }
    return -1;
  };
  const auto frame = map_frames_.find(map);
  const float cx = frame != map_frames_.end() ? frame->second.x + frame->second.w / 2 : 0;
  const float cy = frame != map_frames_.end() ? frame->second.y + frame->second.h / 2 : 0;
  if (in.key == Key::find) {
    if (!in.repeat) {
      // To the item nearest the middle (proposal 0018 §4): the walk begins, or starts again from there.
      const int i = map_nearest(st.placement, cx, cy);
      st.walking = true;
      st.walk = i >= 0 ? key_of(i) : std::string();
    }
    return true;
  }
  if (!st.walking) {
    return false;
  }
  float dx = 0;
  float dy = 0;
  switch (in.key) {
    case Key::left: dx = -1; break;
    case Key::right: dx = 1; break;
    case Key::up:
      if (in.shift) {
        return false;  // Shift+↑ still tilts the map
      }
      dy = -1;
      break;
    case Key::down:
      if (in.shift) {
        return false;
      }
      dy = 1;
      break;
    case Key::activate:
      if (!in.repeat) {
        map_choose(map, st, index_of());  // its detail beside the map, where its layer has one
      }
      return true;
    case Key::back:
      if (!in.repeat) {
        st.walking = false;  // back to moving the map
        st.walk.clear();
      }
      return true;
    default:
      return false;  // turning, tilting and zooming still move the map under the walk
  }
  int from = index_of();
  if (from < 0) {
    from = map_nearest(st.placement, cx, cy);
    if (from >= 0) {
      st.walk = key_of(from);
      return true;
    }
  }
  if (const int to = map_step(st.placement, from, dx, dy); to >= 0) {
    st.walk = key_of(to);
  }
  return true;
}

std::vector<std::string> PageView::map_items_drawn(std::string_view map) const {
  std::vector<std::string> out;
  const auto st = map_layer_state_.find(map);
  if (st == map_layer_state_.end()) {
    return out;
  }
  for (const MapPlaced& p : st->second.placement.placed) {
    out.push_back(st->second.drawn[p.layer].id + "/" + st->second.drawn[p.layer].items[p.item].id);
  }
  return out;
}

std::string PageView::map_walk_item(std::string_view map) const {
  const auto st = map_layer_state_.find(map);
  return st == map_layer_state_.end() || !st->second.walking ? std::string() : st->second.walk;
}

const PageView::MapChoice* PageView::map_choice() const {
  const auto at = map_chosen_.find(current().id);
  if (at == map_chosen_.end() || (current().scoped.value_or(false) && at->second.scope != scope_id())) {
    return nullptr;  // none, or chosen in another scope's graph or map (D365)
  }
  return &at->second;
}

std::string PageView::map_chosen_item() const {
  const MapChoice* at = map_choice();
  return at == nullptr ? std::string() : at->item;
}

void PageView::structure_editor(const Focus& f, Element& e) const {
  // An editor's stop (D217) as the browser shows it (U6, D336): a button's words, the draft's notes, a field's label
  // and the value its control holds (a line's or a prose field's words, none for none; a choice's label, "Not set
  // here" for none; a number; On or Off), a list's item by its place, Add, and a draft's Use this and Keep mine.
  if (f.block == nullptr || !f.block->editor) {
    return;
  }
  const std::string topic = topic_of(*f.block);
  const auto body = topics_.find(topic);
  EditorDocument doc;
  if (topic.empty() || body == topics_.end() || !EditorDocument::parse(body->second, doc)) {
    return;
  }
  const auto found = editors_.find(topic);
  const EditorState none;
  const EditorState& st = found != editors_.end() ? found->second : none;
  const std::string name = "editor:" + f.id;
  const auto words = [&](const char* at_rest) {
    return running(name) ? std::string("Working…") : confirming_ == name ? std::string("Press again to confirm")
                                                                         : std::string(at_rest);
  };
  const EditorField* field = f.index < doc.fields.size() ? &doc.fields[f.index] : nullptr;
  switch (static_cast<EditorPart>(f.part)) {
    case EditorPart::reload: e.label = words("Reload"); return;
    case EditorPart::save: e.label = words("Save"); return;
    case EditorPart::check: e.label = words("Check"); return;
    case EditorPart::restore: e.label = words("Restore the previous version"); return;
    case EditorPart::reset: e.label = words("Reset all"); return;
    case EditorPart::draft: e.label = words("Draft"); return;
    case EditorPart::use_all: e.label = "Use all"; return;
    case EditorPart::add: e.label = "+ Add"; return;
    case EditorPart::use: e.label = "Use this"; return;
    case EditorPart::keep: e.label = "Keep mine"; return;
    case EditorPart::notes:
      e.label = f.block->editor->notes_label.value_or("Notes for the draft");
      e.value = st.notes;
      return;
    case EditorPart::item:
      if (field != nullptr) {
        e.label = field->label + ", item " + std::to_string(f.sub + 1);
        const Json& items = st.value(*field);
        e.value = items.is_array() && f.sub < items.size() ? list_item(items[f.sub]).text : std::string();
      }
      return;
    case EditorPart::field:
      break;
  }
  if (field == nullptr) {
    return;
  }
  e.label = field->label;
  const Json& v = st.value(*field);
  if (field->kind == FieldKind::choice || field->kind == FieldKind::pick) {
    e.value = "Not set here";
    const std::vector<protocol::Choice> list =
        field->kind == FieldKind::pick ? choices_in(topics_, field->choices_from) : field->choices;
    for (const protocol::Choice& c : list) {
      e.value = v.is_string() && c.value == v.get_ref<const std::string&>() ? (c.label.empty() ? c.value : c.label)
                                                                             : e.value;
    }
  } else if (field->kind == FieldKind::toggle) {
    e.value = v.is_boolean() && v.get<bool>() ? "On" : "Off";
  } else if (field->kind == FieldKind::number) {
    e.value = v.is_number() ? std::to_string(std::llround(v.get<double>())) : std::string();
  } else {
    e.value = v.is_string() ? v.get<std::string>() : std::string();
  }
}

}  // namespace grace::view

// ---- A graph in game (D362): its body read and laid out at a publish, its keys and its pointer, as the browser's.

namespace {

constexpr float kGraphTurn = 0.261799388f;  // π / 12, as the browser's
constexpr float kGraphZoom = 1.25f;

}  // namespace

namespace grace::view {

const protocol::GraphInfo* PageView::graph_info(std::string_view graph) const {
  if (!pages_->graphs) {
    return nullptr;
  }
  for (const protocol::GraphInfo& info : *pages_->graphs) {
    if (info.id == graph) {
      return &info;
    }
  }
  return nullptr;
}

PageView::GraphState* PageView::graph_read(const std::string& graph, const protocol::PageBlock& block) {
  const protocol::GraphInfo* info = graph_info(graph);
  if (info == nullptr || !block.topic) {
    return nullptr;
  }
  // Its topic, or on a scoped page the scope's member of its family (D365): another scope's member is another graph,
  // its camera, focus, legend and range begun afresh, as the browser's.
  const std::string topic = topic_of(block);
  if (const auto was = graph_state_.find(graph); was != graph_state_.end() && was->second.topic != topic) {
    if (moving_graph_ == graph) {
      moving_graph_.clear();
    }
    graph_state_.erase(was);
  }
  const auto body = topic.empty() ? topics_.end() : topics_.find(topic);
  if (body == topics_.end()) {
    return nullptr;  // nothing published: nothing drawn, no stop (invariant 2)
  }
  const auto serial_of = [&](std::string_view topic) -> std::uint64_t {
    if (topics_.find(topic) == topics_.end()) {
      return 0;  // not published, or no longer
    }
    const auto serial = topic_serials_.find(topic);
    return serial == topic_serials_.end() ? 0 : serial->second;
  };
  // Its parts (D364), checked each frame without allocating once grown (invariant 10): read again when the topic or
  // one of the members its body names changes. It is laid out whole: drawn once every member named has come, and
  // while one newly named is on its way, the graph last read whole stays, as the browser's.
  const std::string* family = graph_family(*info);
  graph_part_keys(*info, body->second, graph_keys_);
  const auto known = graph_state_.find(graph);
  const bool read_once = known != graph_state_.end() && known->second.serial != ~std::uint64_t{0};
  const std::uint64_t now = serial_of(topic);
  bool same = read_once && known->second.serial == now && known->second.part_serials.size() == graph_keys_.size();
  bool all = true;
  for (std::size_t i = 0; i < graph_keys_.size(); ++i) {
    graph_member_.assign(*family).append("/").append(graph_keys_[i]);
    const std::uint64_t part = serial_of(graph_member_);
    all = all && part != 0;
    same = same && known->second.part_serials[i] == part;
  }
  if (same || (!all && read_once)) {
    return &known->second;
  }
  if (!all) {
    return nullptr;  // not yet whole, and nothing read before: nothing drawn, no stop (invariant 2)
  }
  GraphState& st = graph_state_[graph];
  st.topic = topic;
  // The focus, the open card and the walk's anchor follow their things by id across a new body (D366): a journey that
  // grows, or whose oldest moments fall out, moves the layout's order under them.
  const auto id_at = [&](int i) {
    return i >= 0 && static_cast<std::size_t>(i) < st.layout.nodes.size() ? st.layout.nodes[i].id : std::string();
  };
  const std::string focus_id = id_at(st.focus);
  const std::string card_id = id_at(st.card);
  const std::string anchor_id = id_at(st.anchor);
  st.serial = now;
  st.part_serials.clear();
  std::vector<const protocol::Json*> parts;
  for (const std::string_view key : graph_keys_) {
    graph_member_.assign(*family).append("/").append(key);
    const auto member = topics_.find(graph_member_);
    parts.push_back(member == topics_.end() ? nullptr : &member->second);
    st.part_serials.push_back(serial_of(graph_member_));
  }
  st.body = read_graph_body(*info, body->second, parts);
  std::vector<std::string> kinds;
  for (const protocol::GraphKind& k : info->kinds) {
    kinds.push_back(k.id);
  }
  std::vector<GraphNodeIn> in;
  in.reserve(st.body.nodes.size());
  for (const GraphNode& n : st.body.nodes) {
    in.push_back(GraphNodeIn{n.id, n.kind, n.t, n.group, n.has_group, n.chain, n.has_chain});
  }
  std::vector<GraphLinkIn> links_in;
  links_in.reserve(st.body.links.size());
  for (const GraphLink& l : st.body.links) {
    links_in.push_back(GraphLinkIn{l.from, l.to});
  }
  st.layout = layout_graph(kinds, in, links_in);
  std::map<std::string, std::size_t, std::less<>> body_of;
  for (std::size_t i = 0; i < st.body.nodes.size(); ++i) {
    body_of.emplace(st.body.nodes[i].id, i);
  }
  std::map<std::string, std::size_t, std::less<>> placed_at;
  st.node_of.assign(st.layout.nodes.size(), 0);
  st.kind_of.assign(st.layout.nodes.size(), 0);
  for (std::size_t i = 0; i < st.layout.nodes.size(); ++i) {
    const std::size_t b = body_of.at(st.layout.nodes[i].id);
    st.node_of[i] = b;
    placed_at.emplace(st.layout.nodes[i].id, i);
    for (std::size_t k = 0; k < info->kinds.size(); ++k) {
      if (info->kinds[k].id == st.body.nodes[b].kind) {
        st.kind_of[i] = k;
      }
    }
  }
  st.links.clear();
  st.neighbours.assign(st.layout.nodes.size(), {});
  for (const GraphLink& l : st.body.links) {
    bool thread = false;
    for (const protocol::GraphLinkKind& k : info->links) {
      thread = thread || (k.id == l.kind && k.style == protocol::GraphLinkStyle::thread);
    }
    const std::size_t a = placed_at.at(l.from);
    const std::size_t b = placed_at.at(l.to);
    st.links.push_back(GraphLinkAt{a, b, thread});
    st.neighbours[a].push_back(b);
    st.neighbours[b].push_back(a);
  }
  // Each chain's steps, and its strand: a thread through them in order (1.30, proposal 0021), as the browser's.
  {
    std::vector<std::string> chain_of(st.layout.nodes.size());
    std::vector<double> t_of(st.layout.nodes.size());
    for (std::size_t i = 0; i < st.layout.nodes.size(); ++i) {
      const GraphNode& n = st.body.nodes[st.node_of[i]];
      chain_of[i] = n.has_chain ? n.chain : std::string();
      t_of[i] = n.t;
    }
    st.steps = graph_chain_steps(st.layout, chain_of, t_of);
    for (const std::vector<std::size_t>& s : st.steps) {
      for (std::size_t k = 1; k < s.size(); ++k) {
        st.links.push_back(GraphLinkAt{s[k - 1], s[k], true});
        st.neighbours[s[k - 1]].push_back(s[k]);
        st.neighbours[s[k]].push_back(s[k - 1]);
      }
    }
  }
  for (std::vector<std::size_t>& list : st.neighbours) {
    std::sort(list.begin(), list.end());
    list.erase(std::unique(list.begin(), list.end()), list.end());
  }
  if (!st.hidden_set) {
    for (const protocol::GraphKind& k : info->kinds) {
      if (k.shown == false) {
        st.hidden.insert(k.id);  // out of the drawing until the player adds it in the legend
      }
    }
    st.hidden_set = true;
  }
  const auto now_at = [&](const std::string& id) {
    const auto at = id.empty() ? placed_at.end() : placed_at.find(id);
    return at == placed_at.end() ? -1 : static_cast<int>(at->second);
  };
  st.focus = now_at(focus_id);
  st.card = now_at(card_id);
  st.anchor = now_at(anchor_id);
  if (st.anchor < 0) {
    st.anchor_at = -1;
  }
  if (!st.framed.empty() &&
      std::find(st.layout.chains.begin(), st.layout.chains.end(), st.framed) == st.layout.chains.end()) {
    st.framed.clear();  // a chain gone lets go its framing
  }
  graph_shown(*info, st);
  st.said = graph_said(*info, st, st.focus);  // its words for what it is now: its links may have changed
  // The pictures its nodes name, newest first by time (the later of two at one time first), each once, at most the
  // 210 a batch holds (G47, D371): what the host composes when the page opens.
  {
    std::vector<std::size_t> named;
    for (std::size_t i = 0; i < st.body.nodes.size(); ++i) {
      if (!st.body.nodes[i].image.empty()) {
        named.push_back(i);
      }
    }
    std::stable_sort(named.begin(), named.end(), [&](std::size_t a, std::size_t b) {
      const double ta = st.body.nodes[a].t;
      const double tb = st.body.nodes[b].t;
      return ta != tb ? ta > tb : a > b;
    });
    st.picture_keys.clear();
    std::set<std::string_view> seen;
    for (const std::size_t i : named) {
      if (st.picture_keys.size() >= kGraphPictures) {
        break;
      }
      if (seen.insert(st.body.nodes[i].image).second) {
        st.picture_keys.push_back(st.body.nodes[i].image);
      }
    }
  }
  return &st;
}

std::vector<PageView::GraphPictureWant> PageView::graph_picture_wants() const {
  std::vector<GraphPictureWant> out;
  if (plain_graphs_) {
    return out;  // drawn plain, the graph wears no faces: nothing composed, nothing uploaded
  }
  for (const protocol::PageSection& section : sections()) {
    if (!section_there(section)) {
      continue;  // none shown (D443): no picture is loaded for it
    }
    for (const auto* blocks : {&section.blocks, section.advanced ? &*section.advanced : nullptr}) {
      if (blocks == nullptr) {
        continue;
      }
      for (const protocol::PageBlock& block : *blocks) {
        if (block.kind != protocol::BlockKind::component || block.component != protocol::Component::graph) {
          continue;
        }
        const std::string id = prop_text(block, "graph");
        const auto st = graph_state_.find(id);
        if (id.empty() || st == graph_state_.end() || st->second.picture_keys.empty() ||
            std::any_of(st->second.part_serials.begin(), st->second.part_serials.end(),
                        [](std::uint64_t serial) { return serial == 0; }) ||
            std::any_of(out.begin(), out.end(), [&](const GraphPictureWant& w) { return w.graph == id; })) {
          continue;  // not whole, or naming no picture: nothing is composed for it
        }
        out.push_back(GraphPictureWant{id, st->second.topic, st->second.picture_keys});
      }
    }
  }
  return out;
}

void PageView::set_graph_pictures(std::string_view graph, GraphPictures pictures) {
  if (pictures.texture == 0 || pictures.cells.empty()) {
    if (const auto kept = graph_pictures_.find(graph); kept != graph_pictures_.end()) {
      graph_pictures_.erase(kept);
    }
    return;
  }
  graph_pictures_[std::string(graph)] = std::move(pictures);
}

void PageView::graph_shown(const protocol::GraphInfo& info, GraphState& st) const {
  const std::size_t n = st.layout.nodes.size();
  st.shown.assign(n, true);
  if (st.layout.axis.empty()) {
    return;
  }
  const double from = st.from < 0 ? st.layout.axis.front().first : st.from;
  const double to = st.to < 0 ? st.layout.axis.back().first : st.to;
  for (std::size_t i = 0; i < n; ++i) {
    const GraphNode& node = st.body.nodes[st.node_of[i]];
    st.shown[i] = st.hidden.count(info.kinds[st.kind_of[i]].id) == 0 && node.t >= from && node.t <= to;
  }
}

GraphOrbit PageView::graph_whole(const GraphState& st) {
  std::vector<m4::Vec3> points;
  for (std::size_t i = 0; i < st.layout.nodes.size(); ++i) {
    if (i >= st.shown.size() || st.shown[i]) {
      const GraphPlaced& p = st.layout.nodes[i];
      points.push_back({static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)});
    }
  }
  return graph_home(GraphExtent{static_cast<float>(st.layout.length), static_cast<float>(st.layout.radius)},
                    st.frame.w / std::max(st.frame.h, 1.0f), points);
}

std::string PageView::graph_said(const protocol::GraphInfo& info, const GraphState& st, int node) {
  if (node < 0 || static_cast<std::size_t>(node) >= st.layout.nodes.size()) {
    return {};
  }
  const auto i = static_cast<std::size_t>(node);
  const GraphNode& n = st.body.nodes[st.node_of[i]];
  std::size_t links = 0;
  for (const std::size_t j : st.neighbours[i]) {
    links += j < st.shown.size() && st.shown[j] ? 1 : 0;
  }
  // As the browser's: "‹label›, ‹kind›, ‹time› of play, ‹n› links".
  return n.label + ", " + info.kinds[st.kind_of[i]].name + ", " + play_words(n.t) + ", " +
         (links == 1 ? std::string("1 link") : std::to_string(links) + " links");
}

void PageView::graph_focus_on(const protocol::GraphInfo& info, GraphState& st, int node, bool keep_anchor) {
  st.focus = node;
  if (!keep_anchor) {
    st.anchor = -1;
    st.anchor_at = -1;
  }
  st.said = graph_said(info, st, node);
  if (node < 0 || static_cast<std::size_t>(node) >= st.layout.nodes.size()) {
    return;
  }
  const auto i = static_cast<std::size_t>(node);
  // Brought into view, at once, where it is off the frame (a jump, never a glide: invariant 14).
  if (i < st.at.size() && st.frame.w > 0) {
    const GraphOnScreen& p = st.at[i];
    const Rect& f = st.frame;
    if (!p.front || p.x < f.x + f.w * 0.08f || p.x > f.x + f.w * 0.92f || p.y < f.y + f.h * 0.08f ||
        p.y > f.y + f.h * 0.92f) {
      const GraphPlaced& at = st.layout.nodes[i];
      st.orbit.target = {static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.z)};
      st.orbit = graph_clamp(st.orbit, GraphExtent{static_cast<float>(st.layout.length),
                                                   static_cast<float>(st.layout.radius)});
    }
  }
}

void PageView::graph_open(const std::string& graph, const protocol::GraphInfo& info, GraphState& st, int node) {
  if (node < 0 || static_cast<std::size_t>(node) >= st.layout.nodes.size()) {
    return;
  }
  const GraphNode& n = st.body.nodes[st.node_of[static_cast<std::size_t>(node)]];
  if (!n.detail.empty() && info.detail_family) {
    // Its detail family's member, drawn by the page's sections below the graph, as a map's item's (D312).
    st.card = -1;
    map_chosen_[current().id] = MapChoice{*info.detail_family, n.detail, "graph:" + graph + "/" + n.id, scope_id()};
    rebuild();
    return;
  }
  st.card = node;  // its card: its kind, time, tip and links
}

std::vector<std::size_t> PageView::graph_row(const GraphState& st, std::size_t chain) {
  std::vector<std::size_t> out;
  if (chain < st.steps.size()) {
    for (const std::size_t i : st.steps[chain]) {
      if (i < st.shown.size() && st.shown[i]) {
        out.push_back(i);
      }
    }
  }
  return out;
}

void PageView::graph_frame(const protocol::GraphInfo& info, GraphState& st, const std::string& chain) {
  st.framed = chain;
  const auto c = std::find(st.layout.chains.begin(), st.layout.chains.end(), chain);
  if (chain.empty() || c == st.layout.chains.end()) {
    st.framed.clear();
    return;
  }
  const std::vector<std::size_t> s = graph_row(st, static_cast<std::size_t>(c - st.layout.chains.begin()));
  if (s.empty()) {
    return;
  }
  if (st.focus < 0 || std::find(s.begin(), s.end(), static_cast<std::size_t>(st.focus)) == s.end()) {
    graph_focus_on(info, st, static_cast<int>(s.front()), false);
  }
  std::vector<m4::Vec3> points;
  for (const std::size_t i : s) {
    const GraphPlaced& p = st.layout.nodes[i];
    points.push_back({static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)});
  }
  st.orbit = graph_clamp(graph_fit(st.orbit, points, st.frame.w / std::max(st.frame.h, 1.0f)),
                         GraphExtent{static_cast<float>(st.layout.length), static_cast<float>(st.layout.radius)});
}

GraphOrbit PageView::graph_view(std::string_view graph) const {
  const auto st = graph_state_.find(graph);
  return st == graph_state_.end() ? GraphOrbit{} : st->second.orbit;
}

Rect PageView::graph_frame(std::string_view graph) const {
  const auto st = graph_state_.find(graph);
  return st == graph_state_.end() ? Rect{} : st->second.frame;
}

std::string PageView::graph_status(std::string_view graph) const {
  const auto st = graph_state_.find(graph);
  return st == graph_state_.end() ? std::string() : st->second.said;
}

bool PageView::graph_key(const Input& in) {
  if (scope_ == Scope::page && page_focus_ < focus_.size() && !editing() && !capture_open()) {
    const Focus& f = focus_[page_focus_];
    if (f.kind == FocusKind::graph_kind && in.key == Key::activate) {
      if (!in.repeat) {
        // Shown or hidden for the moment; the space is not told, as the browser's legend.
        const std::size_t slash = f.id.find('/');  // a graph's id has none
        const std::string graph = f.id.substr(0, slash);
        const std::string kind = f.id.substr(slash + 1);
        GraphState& st = graph_state_[graph];
        if (st.hidden.erase(kind) == 0) {
          st.hidden.insert(kind);
        }
        if (const protocol::GraphInfo* info = graph_info(graph); info != nullptr) {
          graph_shown(*info, st);
          if (st.focus >= 0 && !st.shown[static_cast<std::size_t>(st.focus)]) {
            graph_focus_on(*info, st, -1, false);
          }
          if (st.card >= 0 && !st.shown[static_cast<std::size_t>(st.card)]) {
            st.card = -1;
          }
        }
      }
      return true;
    }
    if (f.kind == FocusKind::graph_chain &&
        (in.key == Key::left || in.key == Key::right || in.key == Key::activate || in.key == Key::back)) {
      // A chain's row (proposal 0021 §2.8): ← and → light its shown steps in turn; Enter frames the chain, and once
      // framed with one of its steps lit opens that step, as the browser's; Escape lets the framing go.
      const std::size_t slash = f.id.find('/');
      const std::string graph = f.id.substr(0, slash);
      const std::string chain = f.id.substr(slash + 1);
      GraphState& st = graph_state_[graph];
      const protocol::GraphInfo* info = graph_info(graph);
      if (in.key == Key::back && st.framed.empty() && st.card < 0) {
        return false;  // nothing framed or open: Escape as ever
      }
      if (info == nullptr) {
        return true;
      }
      graph_shown(*info, st);
      const std::vector<std::size_t> s = graph_row(st, f.index);
      const auto lit = std::find(s.begin(), s.end(), static_cast<std::size_t>(std::max(st.focus, 0)));
      const bool in_row = st.focus >= 0 && lit != s.end();
      if (in.key == Key::left || in.key == Key::right) {
        if (!s.empty()) {
          const std::size_t at = static_cast<std::size_t>(lit - s.begin());
          const std::size_t next = !in_row ? (in.key == Key::right ? 0 : s.size() - 1)
                                   : in.key == Key::right ? std::min(at + 1, s.size() - 1)
                                                          : (at == 0 ? 0 : at - 1);
          graph_focus_on(*info, st, static_cast<int>(s[next]), false);
        }
        return true;
      }
      if (in.repeat) {
        return true;
      }
      if (in.key == Key::back) {
        if (st.card >= 0) {
          st.card = -1;  // the step's card first, then the framing
        } else {
          graph_frame(*info, st, {});
        }
      } else if (st.framed == chain && in_row) {
        graph_open(graph, *info, st, st.focus);
      } else {
        graph_frame(*info, st, st.framed == chain ? std::string() : chain);
      }
      return true;
    }
    if ((f.kind == FocusKind::graph_from || f.kind == FocusKind::graph_to) &&
        (in.key == Key::left || in.key == Key::right)) {
      // A twentieth of the span a press, the start never past the end nor the end before the start; at the axis's
      // own end it follows the graph again as it grows.
      GraphState& st = graph_state_[f.id];
      if (st.layout.axis.size() < 2) {
        return true;
      }
      const double first = st.layout.axis.front().first;
      const double last = st.layout.axis.back().first;
      const double step = std::max(1.0, std::round((last - first) / 20));
      const double from = st.from < 0 ? first : st.from;
      const double to = st.to < 0 ? last : st.to;
      const double by = in.key == Key::right ? step : -step;
      if (f.kind == FocusKind::graph_from) {
        const double t = std::clamp(from + by, first, to);
        st.from = t <= first ? -1 : t;
      } else {
        const double t = std::clamp(to + by, from, last);
        st.to = t >= last ? -1 : t;
      }
      if (const protocol::GraphInfo* info = graph_info(f.id); info != nullptr) {
        graph_shown(*info, st);
        if (st.focus >= 0 && !st.shown[static_cast<std::size_t>(st.focus)]) {
          graph_focus_on(*info, st, -1, false);
        }
      }
      return true;
    }
  }
  if (moving_graph_.empty()) {
    // Enter or A on a graph begins exploring it.
    if (in.key != Key::activate || in.repeat || editing() || capture_open() || scope_ != Scope::page ||
        page_focus_ >= focus_.size() || focus_[page_focus_].kind != FocusKind::graph) {
      return false;
    }
    moving_graph_ = focus_[page_focus_].id;
    return true;
  }
  const protocol::GraphInfo* info = graph_info(moving_graph_);
  const auto found = graph_state_.find(moving_graph_);
  if (info == nullptr || found == graph_state_.end()) {
    if ((in.key == Key::activate || in.key == Key::back) && !in.repeat) {
      moving_graph_.clear();
    }
    return in.key != Key::search && in.key != Key::quick && in.key != Key::toggle_hints;
  }
  GraphState& st = found->second;
  graph_shown(*info, st);
  const GraphExtent extent{static_cast<float>(st.layout.length), static_cast<float>(st.layout.radius)};
  GraphOrbit& o = st.orbit;
  switch (in.key) {
    case Key::left:
    case Key::right: {
      // Through the shown nodes in time (the layout's order: time, kind, id).
      std::vector<int> order;
      for (std::size_t i = 0; i < st.shown.size(); ++i) {
        if (st.shown[i]) {
          order.push_back(static_cast<int>(i));
        }
      }
      if (order.empty()) {
        return true;
      }
      const auto at = std::find(order.begin(), order.end(), st.focus);
      int next = 0;
      if (at == order.end()) {
        next = in.key == Key::right ? order.front() : order.back();
      } else {
        const auto k = static_cast<long>(at - order.begin()) + (in.key == Key::right ? 1 : -1);
        next = order[static_cast<std::size_t>(std::clamp<long>(k, 0, static_cast<long>(order.size()) - 1))];
      }
      graph_focus_on(*info, st, next, false);
      return true;
    }
    case Key::up:
    case Key::down: {
      if (in.shift) {
        o.pitch += in.key == Key::up ? kGraphTurn : -kGraphTurn;  // tilt, as the map's Shift with the arrows
        break;
      }
      if (st.focus < 0) {
        return true;
      }
      // Along the links of the node the walk began from, round and round.
      const std::size_t base = static_cast<std::size_t>(st.anchor >= 0 ? st.anchor : st.focus);
      std::vector<int> list;
      for (const std::size_t j : st.neighbours[base]) {
        if (st.shown[j]) {
          list.push_back(static_cast<int>(j));
        }
      }
      if (list.empty()) {
        st.said = st.body.nodes[st.node_of[static_cast<std::size_t>(st.focus)]].label + ": no links shown";
        return true;
      }
      const int n = static_cast<int>(list.size());
      const int at = st.anchor < 0 ? (in.key == Key::down ? 0 : n - 1)
                                   : ((st.anchor_at + (in.key == Key::down ? 1 : -1)) % n + n) % n;
      st.anchor = static_cast<int>(base);
      st.anchor_at = at;
      graph_focus_on(*info, st, list[static_cast<std::size_t>(at)], true);
      return true;
    }
    case Key::activate:
      if (!in.repeat) {
        if (st.focus >= 0) {
          graph_open(moving_graph_, *info, st, st.focus);
        } else {
          moving_graph_.clear();  // done: focus stays on the graph, its view kept
        }
      }
      return true;
    case Key::back:
      if (!in.repeat) {
        if (st.card >= 0) {
          st.card = -1;
        } else if (st.focus >= 0) {
          graph_focus_on(*info, st, -1, false);
        } else {
          moving_graph_.clear();
        }
      }
      return true;
    // The right stick tilts: up to look from higher, down from lower.
    case Key::scroll_up: o.pitch += kGraphTurn / 2; break;
    case Key::scroll_down: o.pitch -= kGraphTurn / 2; break;
    // Q and E (LB and RB) turn it round the vertical.
    case Key::previous_tab: o.yaw -= kGraphTurn; break;
    case Key::next_tab: o.yaw += kGraphTurn; break;
    // Page Down (RT) nearer, Page Up (LT) farther, as a map's.
    case Key::previous_page: o = graph_zoomed(o, 1 / kGraphZoom); break;
    case Key::next_page: o = graph_zoomed(o, kGraphZoom); break;
    case Key::reset:
      if (st.frame.h > 0) {
        o = graph_whole(st);
      }
      return true;
    default:
      return false;  // search, the quick switches, the hints: as ever
  }
  o = graph_clamp(o, extent);
  return true;
}

// Over a graph or a map, until a key or the pad is used: the mouse's own hints in the footer (D509), as nothing else on
// the page says what a drag, the wheel held and the wheel rolled do there.
std::string_view PageView::mouse_hints() const {
  if (!pointer_in_ || focus_shown_ || pad_mode_ || sheet_open_ || quick_open_) {
    return {};
  }
  const auto over = [&](const Rect& r) {
    return r.w > 0 && pointer_x_ >= r.x && pointer_x_ < r.right() && pointer_y_ >= std::max(r.y, room_.y) &&
           pointer_y_ < std::min(r.bottom(), room_.bottom());
  };
  for (const auto& [id, st] : graph_state_) {
    if (dragging_graph_ == id || (dragging_graph_.empty() && over(st.frame))) {
      return "Drag  Turn    Wheel held  Move    Wheel  Zoom    Click  Open";
    }
  }
  for (const auto& [id, frame] : map_frames_) {
    const auto tex = map_textures_.find(id);
    if (tex != map_textures_.end() && tex->second.picture == MapPicture::ready &&
        (dragging_map_ == id || (dragging_map_.empty() && over(frame)))) {
      return "Drag  Move    Right drag  Turn and tilt    Wheel  Zoom    Click  See more";
    }
  }
  return {};
}

bool PageView::graph_pointer(const Pointer& in) {
  const auto graph_at = [&](float x, float y) -> std::string {
    for (const auto& [id, st] : graph_state_) {
      if (st.frame.w > 0 && x >= st.frame.x && x < st.frame.right() && y >= st.frame.y && y < st.frame.bottom()) {
        return id;
      }
    }
    return {};
  };
  switch (in.kind) {
    case Pointer::Kind::press: {
      if (!dragging_graph_.empty() && in.button != drag_button_) {
        return true;  // another button while one drags is no drag of its own
      }
      // A step in a chain's row (proposal 0021 §2.4): lit and opened, its row the page's focus.
      if (in.button == kButtonLeft && !editing() && !capture_open()) {
        for (auto& [gid, st] : graph_state_) {
          for (const GraphState::StepHit& hit : st.step_hits) {
            if (in.x >= hit.r.x && in.x < hit.r.right() && in.y >= hit.r.y && in.y < hit.r.bottom()) {
              const protocol::GraphInfo* info = graph_info(gid);
              if (info == nullptr || hit.chain >= st.layout.chains.size()) {
                return true;
              }
              const std::string stop = gid + "/" + st.layout.chains[hit.chain];
              for (std::size_t i = 0; i < focus_.size(); ++i) {
                if (focus_[i].kind == FocusKind::graph_chain && focus_[i].id == stop) {
                  scope_ = Scope::page;
                  page_focus_ = i;
                }
              }
              graph_focus_on(*info, st, hit.node, false);
              graph_open(gid, *info, st, hit.node);
              return true;
            }
          }
        }
      }
      const std::string id = graph_at(in.x, in.y);
      if (id.empty() || editing() || capture_open()) {
        return false;
      }
      dragging_graph_ = id;
      drag_button_ = in.button;
      panning_graph_ = in.button != kButtonLeft;
      drag_x_ = in.x;
      drag_y_ = in.y;
      press_x_ = in.x;
      press_y_ = in.y;
      for (std::size_t i = 0; i < focus_.size(); ++i) {
        if (focus_[i].kind == FocusKind::graph && focus_[i].id == id) {
          scope_ = Scope::page;
          page_focus_ = i;
        }
      }
      return true;
    }
    case Pointer::Kind::move: {
      if (dragging_graph_.empty()) {
        return false;
      }
      const auto found = graph_state_.find(dragging_graph_);
      if (found != graph_state_.end()) {
        GraphState& st = found->second;
        const GraphExtent extent{static_cast<float>(st.layout.length), static_cast<float>(st.layout.radius)};
        // A drag turns it; with the wheel or the right button held it moves, any way the pointer goes, the point under
        // the pointer staying under it (D509).
        st.orbit = panning_graph_ ? graph_panned(st.orbit, in.x - drag_x_, in.y - drag_y_, st.frame.h)
                                  : graph_turned(st.orbit, in.x - drag_x_, in.y - drag_y_, st.frame.w);
        st.orbit = graph_clamp(st.orbit, extent);
      }
      drag_x_ = in.x;
      drag_y_ = in.y;
      return true;
    }
    case Pointer::Kind::release: {
      if (dragging_graph_.empty()) {
        return false;
      }
      if (in.button != drag_button_) {
        return true;
      }
      const std::string id = dragging_graph_;
      const bool panned = panning_graph_;
      dragging_graph_.clear();
      panning_graph_ = false;
      const auto found = graph_state_.find(id);
      const protocol::GraphInfo* info = graph_info(id);
      if (!panned && found != graph_state_.end() && info != nullptr && std::hypot(in.x - press_x_, in.y - press_y_) < 4) {
        // A click, not a drag: the node under it is focused and opened, as in the browser.
        GraphState& st = found->second;
        const int i = graph_pick(st.at, st.shown, in.x, in.y, std::round(7 * scale_));
        if (i >= 0) {
          graph_focus_on(*info, st, i, false);
          graph_open(id, *info, st, i);
        }
      }
      return true;
    }
    case Pointer::Kind::wheel: {
      const std::string id = graph_at(in.x, in.y);
      if (id.empty() || in.wheel == 0) {
        return false;
      }
      GraphState& st = graph_state_[id];
      st.orbit = graph_clamp(graph_zoomed(st.orbit, std::pow(kGraphZoom, std::clamp(in.wheel, -4.0f, 4.0f))),
                             GraphExtent{static_cast<float>(st.layout.length), static_cast<float>(st.layout.radius)});
      return true;
    }
    case Pointer::Kind::leave:
      dragging_graph_.clear();
      panning_graph_ = false;
      return false;
  }
  return false;
}

}  // namespace grace::view
