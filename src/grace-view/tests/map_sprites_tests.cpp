// SPDX-License-Identifier: MIT
// The in-game map's marks as sprites of the shared atlas (D313): what a bake holds, the discs' radii shared with the
// drawing by shapes, and each sprite's coverage.
#include <doctest/doctest.h>

#include <cmath>
#include <numbers>
#include <numeric>
#include <vector>

#include "grace/view/map_overlay.h"
#include "grace/view/map_sprites.h"

using namespace grace::view;

namespace {

std::vector<std::uint8_t> raster(const MapSpriteShape& shape, int& side) {
  side = map_sprite_side(shape);
  std::vector<std::uint8_t> out(static_cast<std::size_t>(side) * static_cast<std::size_t>(side));
  map_sprite_raster(shape, side, out);
  return out;
}

double area(const std::vector<std::uint8_t>& pixels) {
  return std::accumulate(pixels.begin(), pixels.end(), 0.0, [](double sum, std::uint8_t a) { return sum + a / 255.0; });
}

}  // namespace

TEST_CASE("map sprites: a bake holds each size's six discs, then each size's line icons") {
  const std::vector<MapSpriteShape> shapes = map_sprite_shapes(1);
  REQUIRE(shapes.size() == kMapSizes * (kMapDiscs + kMapIcons) + kGraphOrbSizes * kGraphOrbs);
  CHECK_FALSE(shapes.front().icon);
  CHECK(shapes[kMapDiscs].size == 1);
  CHECK(shapes[kMapSizes * kMapDiscs].icon);
  const MapSpriteShape& last_icon = shapes[kMapSizes * (kMapDiscs + kMapIcons) - 1];
  CHECK(last_icon.icon);
  CHECK(last_icon.size == 2);
  CHECK(last_icon.which == kMapIcons - 1);
  // Then a graph's orbs (D362), each size's five, the glow reaching twice the body's radius.
  CHECK(shapes.back().orb);
  CHECK(shapes.back().size == kGraphOrbSizes - 1);
  CHECK(shapes.back().which == static_cast<std::size_t>(GraphOrb::glow));
  CHECK(shapes.back().extent == 2 * graph_orb_radius(1, 1));
  // The discs' radii are the drawing's: a normal mark at scale 1 is 11 px, its halo 1.5 px less, its glow 4 more.
  CHECK(map_disc_radius(MapDisc::tone, MapItemSize::normal, 1) == map_mark_radius(MapItemSize::normal, 1));
  CHECK(map_disc_radius(MapDisc::halo, MapItemSize::normal, 1) == 9);
  CHECK(map_disc_radius(MapDisc::glow, MapItemSize::normal, 1) == 15);
  CHECK(map_disc_radius(MapDisc::glow_lit, MapItemSize::large, 2) == 40);
  CHECK(map_icon_side(MapItemSize::normal, 1) == 14);
}

TEST_CASE("map sprites: a disc is solid at its middle, empty at its corners, and about its area") {
  const MapSpriteShape disc{false, 1, static_cast<std::size_t>(MapDisc::tone), 11};
  int side = 0;
  const std::vector<std::uint8_t> pixels = raster(disc, side);
  CHECK(side == 24);  // its diameter and a pixel of margin all round
  const auto at = [&](int x, int y) { return pixels[static_cast<std::size_t>(y * side + x)]; };
  CHECK(at(side / 2, side / 2) == 255);
  CHECK(at(0, 0) == 0);
  CHECK(at(side - 1, side - 1) == 0);
  CHECK(at(0, side / 2) == 0);  // the margin
  CHECK(area(pixels) == doctest::Approx(std::numbers::pi * 11 * 11).epsilon(0.02));
  // Its edge is anti-aliased: along a radius at 45 degrees the coverage falls from whole to none through a value
  // between, never rising again.
  bool between = false;
  int last = 255;
  for (int k = 0; k < side / 2; ++k) {
    const int a = at(side / 2 + k, side / 2 + k);
    between = between || (a > 0 && a < 255);
    CHECK(a <= last);
    last = a;
  }
  CHECK(between);
}

TEST_CASE("map sprites: a line icon is its strokes, within its square, scaled with its side") {
  int side = 0;
  for (std::size_t icon = 0; icon < kMapIcons; ++icon) {
    const std::vector<std::uint8_t> small = raster({true, 0, icon, 14}, side);
    CHECK(side == 16);
    CHECK(area(small) > 10);  // something is drawn
    for (int i = 0; i < side; ++i) {  // nothing on the margin
      CHECK(small[static_cast<std::size_t>(i)] == 0);
      CHECK(small[static_cast<std::size_t>((side - 1) * side + i)] == 0);
    }
    // At twice the side, the strokes are twice as wide and twice as long: about four times the ink.
    const double ink = area(small);
    const double twice = area(raster({true, 0, icon, 28}, side));
    CHECK(twice == doctest::Approx(4 * ink).epsilon(0.15));
  }
  // An icon the tokens do not hold is empty rather than another's.
  const std::vector<std::uint8_t> none = raster({true, 0, kMapIcons, 14}, side);
  CHECK(area(none) == 0);
}

TEST_CASE("map sprites: a table entry keeps what the sprite was baked for") {
  const MapSpriteShape disc{false, 1, 0, 11};
  const MapSpriteUv uv = map_sprite_uv(disc, map_sprite_side(disc), Rect{0.5f, 0.25f, 0.01f, 0.02f});
  CHECK(uv.half == 12);
  CHECK(uv.nominal == 11);
  const MapSpriteShape icon{true, 1, 3, 14};
  CHECK(map_sprite_uv(icon, map_sprite_side(icon), Rect{}).nominal == 7);
}

TEST_CASE("graph orbs: a lit body, its light from the upper left, its rim from the lower right, its glow beyond (D362)") {
  const float r = graph_orb_radius(1, 1);
  CHECK(r == 28);
  CHECK(graph_orb_radius(0, 1) == 10);
  int side = 0;
  const auto orb = [&](GraphOrb which) {
    return raster({false, 1, static_cast<std::size_t>(which), which == GraphOrb::glow ? 2 * r : r, true}, side);
  };
  const std::vector<std::uint8_t> body = orb(GraphOrb::body);
  CHECK(side == 58);
  const auto at = [&](const std::vector<std::uint8_t>& p, float u, float v) {  // u, v in radii from the middle
    const int x = static_cast<int>(static_cast<float>(side) / 2 + u * r);
    const int y = static_cast<int>(static_cast<float>(side) / 2 + v * r);
    return static_cast<int>(p[static_cast<std::size_t>(y * side + x)]);
  };
  CHECK(area(body) == doctest::Approx(std::numbers::pi * r * r).epsilon(0.02));
  const std::vector<std::uint8_t> lit = orb(GraphOrb::lit);
  CHECK(at(lit, -0.4f, -0.4f) > at(lit, 0.4f, 0.4f) + 100);  // the key light's side is the bright one
  const std::vector<std::uint8_t> spec = orb(GraphOrb::spec);
  CHECK(at(spec, -0.25f, -0.3f) > 150);  // the highlight, up and to the left of the middle
  CHECK(at(spec, 0.4f, 0.4f) == 0);
  const std::vector<std::uint8_t> rim = orb(GraphOrb::rim);
  CHECK(at(rim, 0, 0) == 0);  // the rim only near the edge
  CHECK(at(rim, 0.65f, 0.65f) > at(rim, -0.65f, -0.65f));  // lit from the lower right
  CHECK(at(body, 0.75f, 0.75f) == 0);  // nothing of the body beyond its radius
  const std::vector<std::uint8_t> glow = orb(GraphOrb::glow);
  CHECK(side == 114);
  CHECK(glow[static_cast<std::size_t>(57 * side + 57)] == 255);  // whole at the middle, behind the body
  CHECK(glow[static_cast<std::size_t>(57 * side + 57 + 40)] > 0);  // past the body's 28 px
  CHECK(glow[static_cast<std::size_t>(57 * side + 1)] == 0);  // none at its reach
}
