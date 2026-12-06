// SPDX-License-Identifier: MIT
// map_sprites.h: the in-game map's marks as sprites of the shared atlas (D313), pure. At warm-up the host bakes, at the
// menu's scale and for each of the three mark sizes, the discs a mark is drawn with (its tone, its halo, its middle,
// the ring of a new thing and its still glow, lit and unlit) and each of GraceUI's line icons (D277), as coverage in
// white, into the atlas with the faces: nothing is uploaded after load (invariant 11). A mark is then four or five
// quads, its icon and glow included, where its shapes cost some hundred vertices and an icon some five hundred. A page
// drawn without the table (the tests' own fonts, an atlas with no room for it) draws its marks as shapes (D312).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "grace/icons.h"
#include "grace/protocol/messages.h"
#include "grace/view/display.h"
#include "grace/view/map_layers.h"

namespace grace::view {

// A mark's discs, each a circle about its middle.
enum class MapDisc : std::uint8_t { tone, halo, dot, fresh, glow, glow_lit };
inline constexpr std::size_t kMapDiscs = 6;
inline constexpr std::size_t kMapSizes = 3;  // MapItemSize's little, normal and large
inline constexpr std::size_t kMapIcons = tokens::icons::kIcons.size();

// A graph's node in game (D362), a body with substance as the owner asked (EldenNet's K34): its disc, the key light on
// it from the upper left, its highlight, its rim lit from the lower right, and its glow beyond it, each a sprite of
// coverage drawn in its own colour over the last. Baked at two sizes, a small and a large, and drawn at any.
enum class GraphOrb : std::uint8_t { body, lit, spec, rim, glow };
inline constexpr std::size_t kGraphOrbs = 5;
inline constexpr std::size_t kGraphOrbSizes = 2;
// The radius an orb's size is baked at, in display pixels: the glow's sprite reaches twice as far.
float graph_orb_radius(std::size_t size, float scale) noexcept;

// A disc's radius in display pixels, for a mark's size at a scale: the drawing of marks with sprites and without keeps
// to these, so that both look the same.
float map_disc_radius(MapDisc disc, MapItemSize size, float scale) noexcept;
// A mark's line icon's side, square about its middle.
float map_icon_side(MapItemSize size, float scale) noexcept;

// One sprite's place in the atlas, and what it was baked for, in the bake's pixels: its bitmap's half side and the
// radius (a disc) or half side (an icon) it was drawn at, so that a sprite drawn at another scale keeps its
// proportions.
struct MapSpriteUv {
  Rect uv{};  // its part of the atlas, in fractions of it
  float half = 0;
  float nominal = 0;
};

// The table the view draws marks from, filled by the host at warm-up; `texture` 0 for none.
struct MapSprites {
  std::uint64_t texture = 0;
  std::array<std::array<MapSpriteUv, kMapDiscs>, kMapSizes> discs{};
  std::array<std::array<MapSpriteUv, kMapIcons>, kMapSizes> icons{};
  std::array<std::array<MapSpriteUv, kGraphOrbs>, kGraphOrbSizes> orbs{};  // a graph's nodes (D362)
};

// What one sprite is: a disc of a radius, a line icon a side square, or a graph's orb, in the bake's pixels.
struct MapSpriteShape {
  bool icon = false;
  std::size_t size = 0;   // the mark's size, an index of kMapSizes (an orb's, of kGraphOrbSizes)
  std::size_t which = 0;  // its MapDisc, its icon's index in tokens::icons::kIcons, or its GraphOrb
  float extent = 0;       // a disc's or an orb's radius (its glow's reach), or an icon's side
  bool orb = false;       // a graph's orb (D362)
};

// Every sprite a bake at `scale` holds, in one order: each size's discs, then each size's icons, then the orbs.
std::vector<MapSpriteShape> map_sprite_shapes(float scale);
// The square bitmap a shape needs, its side in pixels, a pixel of margin all round.
int map_sprite_side(const MapSpriteShape& shape) noexcept;
// Its coverage, `side` by `side` bytes row by row, 255 within the shape and 0 outside, with one pixel of edge between:
// a disc about the bitmap's middle; an icon's segments with round ends and its rings, its stroke scaled with its side;
// an orb's light on a sphere seen from the front, or its glow falling away from the middle.
// `out` must hold side * side bytes.
void map_sprite_raster(const MapSpriteShape& shape, int side, std::span<std::uint8_t> out);
// The table's entry for a shape the atlas holds at `uv`.
MapSpriteUv map_sprite_uv(const MapSpriteShape& shape, int side, Rect uv) noexcept;

}  // namespace grace::view
