// SPDX-License-Identifier: MIT
// display.h: what grace-view lays out and grace-draw tessellates (§3.16, D162): a flat list of shapes in
// the display's pixels, each naming its colour by role (so a theme change redraws without a new layout), its glyphs
// placed from the atlas's glyph tables. Pure. Its vectors keep their room from frame to frame (invariant 10).
#pragma once

#include <array>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

#include "grace/tokens.h"

namespace grace::view {

struct Rect {
  float x = 0;
  float y = 0;
  float w = 0;
  float h = 0;
  constexpr float right() const noexcept { return x + w; }
  constexpr float bottom() const noexcept { return y + h; }
  constexpr bool operator==(const Rect&) const = default;
};

enum class Shape : std::uint8_t {
  fill,    // a rectangle, its corners rounded by `radius`
  stroke,  // its outline, `width` wide, inside the rectangle
  line,    // a hairline along the rectangle's top (h is its width), snapped to device pixels
  circle,  // a disc filling the rectangle's square
  text,    // glyphs[glyph_first, +glyph_count), from the atlas `texture`
  diamond, // the lozenge: a hollow diamond filling the rectangle, `width` wide
  triangle,  // filled, in the rectangle: its base along one side, its point at the middle of the side `facing` names
  segment,   // a line `width` wide with round ends, between two corners of the rectangle: its top-left and bottom-right
             // with `facing` down, its bottom-left and top-right with `facing` up (a line icon's stroke, D277); with
             // `radius` 1 it is joined to the segment before it, whose end's disc is its start's
  image,     // a texture of GraceUI's own (`texture`) over the rectangle, from `uv` (its u0, v0, width and height in the
             // texture's fractions), its colour white at the item's alpha: the in-game map (D304)
  mesh,      // triangles of a texture of GraceUI's own (`texture`), white at the item's alpha:
             // mesh_vertices[mesh_first, +mesh_count) indexed by mesh_indices[index_first, +index_count), each index
             // counted from mesh_first, in the order they are painted; the rectangle bounds them (the in-game map's
             // relief, D305)
  polygon,   // filled triangles in the item's colour, its vertices and indices as a mesh's (their uv unused): a map
             // layer's area (D312)
  sprite,    // a part of the shared atlas (`texture`, `uv`) over the rectangle, in the item's colour at its alpha: a
             // map mark's disc, glow or line icon, baked at warm-up (D313)
  polyline,  // an open stroke `width` wide in the item's colour through mesh_vertices[mesh_first, +mesh_count), its
             // joins mitred: each vertex's `u` its alpha (0 to 1, a fade), `v` 1 where a new run starts (the pen
             // lifted); the rectangle bounds it (a map layer's line, D316)
};

// Where a triangle points (D247).
enum class Facing : std::uint8_t { right, down, left, up };

struct Item {
  Shape shape = Shape::fill;
  tokens::Colour colour = tokens::Colour::ink_hi;
  std::uint8_t alpha = 255;       // the element's own opacity (fades, dimmed rows), over the colour's own
  std::uint16_t clip = 0;         // its clip rectangle, an index into DisplayList::clips
  Facing facing = Facing::right;  // a triangle's point
  Rect rect{};
  float radius = 0;
  float width = 0;
  std::uint32_t glyph_first = 0;
  std::uint32_t glyph_count = 0;
  std::uint64_t texture = 0;      // a text item's atlas; an image's texture; a sprite's atlas
  Rect uv{};                      // an image's or a sprite's part of its texture, in fractions of it
  std::uint32_t text_first = 0;   // a text item's words, in DisplayList::text, for the structure dump
  std::uint32_t text_size = 0;
  float text_width = 0;           // a text cut short at its room's end, an ellipsis there: its whole width; else 0
  std::uint32_t mesh_first = 0;   // a mesh's vertices and indices, in DisplayList::mesh_vertices and mesh_indices
  std::uint32_t mesh_count = 0;
  std::uint32_t index_first = 0;
  std::uint32_t index_count = 0;
};

// A glyph's quad on the display and in the atlas.
struct PlacedGlyph {
  float x0, y0, x1, y1;
  float u0, v0, u1, v1;
};

// A mesh's vertex on the display, with its point in the texture.
struct MeshVertex {
  float x, y;
  float u, v;
};

// A new row's tint, `age_ms` after the view first drew it (§3.10, D325): whole for row.tint's second, then down to
// nothing over row.fade's 300 ms; nothing before it was drawn.
constexpr float tint_alpha(std::int64_t age_ms) noexcept {
  const std::int64_t hold = tokens::dur::row_tint.ms;
  const std::int64_t fade = tokens::dur::row_fade.ms;
  if (age_ms < 0 || age_ms >= hold + fade) {
    return age_ms < 0 ? 1.0f : 0.0f;
  }
  return age_ms < hold ? 1.0f : 1.0f - static_cast<float>(age_ms - hold) / static_cast<float>(fade);
}

struct DisplayList {
  std::vector<Item> items;
  std::vector<PlacedGlyph> glyphs;
  std::vector<MeshVertex> mesh_vertices;
  std::vector<std::uint16_t> mesh_indices;
  // A mesh's working room while it is laid out (map_relief.h), kept from frame to frame and never drawn.
  std::vector<std::uint8_t> mesh_scratch_ok;
  std::vector<float> mesh_scratch_depth;
  std::vector<std::pair<float, std::uint32_t>> mesh_scratch_order;
  std::vector<Rect> clips;  // clips[0] is the whole display
  std::string text;         // every text item's words, one after another
  std::uint32_t generation = 0;  // the shared atlas's generation its glyphs come from
  // The page's body, items[body_first, body_end): what fades in when the page changes in game (§3.10, D272), the rail,
  // the top bar and the key hints staying still. Empty (both 0) for a list with no page.
  std::uint32_t body_first = 0;
  std::uint32_t body_end = 0;
  // The focus ring while it is in the page, items[ring_first, ring_end): drawn after the key hints, it fades with the
  // body. Empty when the ring is on the rail or the top bar, or not drawn.
  std::uint32_t ring_first = 0;
  std::uint32_t ring_end = 0;
  // What has just opened, items[reveal_first, reveal_end) (§3.10, D325): a section's body, a row's drawer, the Quick
  // switches menu or a modal. In game it fades in over 100 ms from the frame the present thread first draws its serial,
  // which the view counts up at each opening; empty while it is not drawn, and an opening with nothing to draw yet keeps
  // the last serial until it has (D437).
  std::uint32_t reveal_first = 0;
  std::uint32_t reveal_end = 0;
  std::uint64_t reveal_serial = 0;
  // A live feed's new rows (§3.10, D325): each batch's tint, one fill under its rows, held 1 s from when the view first
  // drew it (the host's milliseconds) and faded out over 300 ms by the present thread. At most kTints, newest first.
  struct Tint {
    std::uint32_t item = 0;
    std::int64_t born_ms = 0;
  };
  static constexpr std::size_t kTints = 8;
  std::array<Tint, kTints> tints{};
  std::uint32_t tint_count = 0;

  void clear() noexcept {
    items.clear();
    glyphs.clear();
    mesh_vertices.clear();
    mesh_indices.clear();
    clips.clear();
    text.clear();
    body_first = 0;
    body_end = 0;
    ring_first = 0;
    ring_end = 0;
    reveal_first = 0;
    reveal_end = 0;
    tint_count = 0;
  }
  // `items` put in at `at`, under what follows (a card's ground, a new row's tint): the runs marked so far moved with
  // the items they mark.
  void insert(std::size_t at, std::initializer_list<Item> put);
  // One line per item, with its colour's role and the text it draws: the structure dumps of §9.3's parity tests.
  std::string dump() const;
};

}  // namespace grace::view
