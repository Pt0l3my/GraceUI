// SPDX-License-Identifier: MIT
// The in-game map's texture (D301): planned at the finest level that fits 2048 pixels a side, composed from the
// space's tiles, lit by its heights, styled where it has no image, and clear wherever the space showed nothing.
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <optional>
#include <vector>

#include "grace/view/map_image.h"
#include "island.h"

using namespace grace;
using grace::view::MapImage;
using grace::view::MapTileWant;

namespace {

protocol::MapInfo isle() {
  protocol::MapInfo map;
  map.id = "isle";
  map.levels = {{{16, 16}, 1.0}, {{8, 8}, 0.5}, {{4, 4}, 0.25}};
  map.heights = protocol::MapHeights{{8, 8}, 3};
  map.metres = std::vector<double>{8000.0, 8000.0};
  map.revision = "isle.revision";
  return map;
}

// The isle without its finest two levels' detail: composed from its level 2 (scale 0.25), 1024 pixels a side, so that
// a test composes in a moment; its plan's level 1 is the island's level 2.
protocol::MapInfo coarse_isle() {
  protocol::MapInfo map = isle();
  map.levels = {{{16, 16}, 1.0}, {{4, 4}, 0.25}};
  return map;
}

// The island's level of an image level of the map a test planned, by its scale.
int island_level(const protocol::MapInfo& map, std::uint32_t level) {
  const double scale = map.levels[level].scale;
  return scale == 1.0 ? 0 : scale == 0.5 ? 1 : 2;
}

// The island's image tiles, made once a test run: the same at every revision but for the piece not held.
const std::optional<std::vector<std::uint8_t>>& island_image(int level, int x, int y, std::uint32_t rev) {
  static std::vector<std::optional<std::vector<std::uint8_t>>> made(3 * 16 * 16 * 2);
  static std::vector<std::uint8_t> done(made.size(), 0);
  const std::size_t at = ((static_cast<std::size_t>(level) * 16 + static_cast<std::size_t>(y)) * 16 +
                          static_cast<std::size_t>(x)) * 2 + (rev >= 1 ? 1 : 0);
  if (done[at] == 0) {
    made[at] = dev::island::image_tile(level, x, y, rev);
    done[at] = 1;
  }
  return made[at];
}

view::MapColours colours() {
  return {{10, 20, 30, 255}, {60, 50, 40, 255}, {110, 90, 60, 255}, {180, 170, 130, 255}, {200, 160, 80, 56}};
}

std::vector<std::uint8_t> height_bytes(const std::vector<std::int16_t>& samples) {
  std::vector<std::uint8_t> out;
  for (const std::int16_t s : samples) {
    const auto u = static_cast<std::uint16_t>(s);
    out.push_back(static_cast<std::uint8_t>(u & 0xFF));
    out.push_back(static_cast<std::uint8_t>(u >> 8));
  }
  return out;
}

// Answers every tile the plan wants from the invented island at `rev`.
void answer_from_island(MapImage& image, const protocol::MapInfo& map, std::uint32_t rev) {
  for (const MapTileWant& want : image.wants()) {
    if (want.height) {
      const auto tile = dev::island::height_tile(static_cast<int>(want.level), static_cast<int>(want.x),
                                                 static_cast<int>(want.y), rev);
      REQUIRE(image.put(want, tile ? height_bytes(*tile) : std::vector<std::uint8_t>{}));
    } else {
      const auto& tile = island_image(island_level(map, want.level), static_cast<int>(want.x),
                                      static_cast<int>(want.y), rev);
      REQUIRE(image.put(want, tile ? *tile : std::vector<std::uint8_t>{}));
    }
  }
}

const std::uint8_t* texel(const std::vector<std::uint8_t>& pixels, std::uint32_t width, std::uint32_t x,
                          std::uint32_t y) {
  return &pixels[(std::size_t{y} * width + x) * 4];
}

}  // namespace

TEST_CASE("the map's texture is planned at the finest level that fits 2048 pixels a side (D301)") {
  MapImage image;
  REQUIRE(image.plan(isle(), 1));
  CHECK(image.level() == 1);  // level 0 is 4096 pixels a side; level 1, at half, 2048
  CHECK(image.width() == 2048);
  CHECK(image.height() == 2048);
  // Level 1's 8 × 8, then height level 0's 8 × 8: 512 samples across, no denser than the texture's 2048 pixels.
  REQUIRE(image.wants().size() == 64 + 64);
  CHECK(image.wants().front() == MapTileWant{false, 1, 0, 0});
  CHECK(image.wants()[63] == MapTileWant{false, 1, 7, 7});
  CHECK(image.wants()[64] == MapTileWant{true, 0, 0, 0});
  CHECK(image.wants().back() == MapTileWant{true, 0, 7, 7});
  // A small texture reads a coarser height level: 256 pixels a side take height level 1's 256 samples.
  protocol::MapInfo tiny = isle();
  tiny.levels = {{{16, 16}, 1.0}, {{1, 1}, 0.0625}};
  REQUIRE(image.plan(tiny, 1));
  CHECK(image.width() == 256);
  CHECK(image.wants().back() == MapTileWant{true, 1, 3, 3});
  REQUIRE(image.plan(isle(), 1));

  // EldenNet's sheets: no level fits, so the coarsest, its 2086 pixels resampled to 2048.
  protocol::MapInfo sheet;
  sheet.id = "sheet";
  sheet.levels = {{{41, 41}, 1.0}, {{31, 31}, 0.74857}, {{9, 9}, 0.19875}};
  sheet.revision = "sheet.revision";
  REQUIRE(image.plan(sheet, 3));
  CHECK(image.level() == 2);
  CHECK(image.width() == 2048);
  CHECK(image.height() == 2048);
  CHECK(image.wants().size() == 81);

  // A small map: level 0 itself, at its own size, and only the tiles that cover it.
  protocol::MapInfo small;
  small.id = "small";
  small.levels = {{{4, 2}, 1.0}};
  small.revision = "small.revision";
  REQUIRE(image.plan(small, 0));
  CHECK(image.level() == 0);
  CHECK(image.width() == 1024);
  CHECK(image.height() == 512);
  CHECK(image.wants().size() == 8);

  // Nothing to plan.
  protocol::MapInfo none;
  CHECK_FALSE(image.plan(none, 0));
  none.levels = {{{4, 4}, 0.0}};
  CHECK_FALSE(image.plan(none, 0));
}

TEST_CASE("a tile is taken once, of its kind's length, and only if the plan wants it (D301)") {
  MapImage image;
  REQUIRE(image.plan(isle(), 1));
  const std::vector<std::uint8_t> image_tile(view::kMapImageTileBytes, 9);
  const std::vector<std::uint8_t> height_tile(view::kMapHeightTileBytes, 0);
  CHECK_FALSE(image.put(MapTileWant{false, 0, 0, 0}, image_tile));  // level 0 is not the plan's
  CHECK_FALSE(image.put(MapTileWant{false, 1, 0, 0}, height_tile)); // a height tile's length
  CHECK(image.put(MapTileWant{false, 1, 0, 0}, image_tile));
  CHECK_FALSE(image.put(MapTileWant{false, 1, 0, 0}, image_tile));  // once
  CHECK(image.put(MapTileWant{true, 0, 7, 7}, {}));                 // none
  CHECK(image.answered() == 2);
  CHECK_FALSE(image.complete());
}

TEST_CASE("a flat map: its tiles copied, a tile answered none or never answered left clear (D301)") {
  protocol::MapInfo flat;
  flat.id = "flat";
  flat.levels = {{{2, 1}, 1.0}};
  flat.revision = "flat.revision";
  MapImage image;
  REQUIRE(image.plan(flat, 5));
  std::vector<std::uint8_t> red(view::kMapImageTileBytes);
  for (std::size_t i = 0; i < red.size(); i += 4) {
    red[i] = 200;
    red[i + 3] = 255;
  }
  REQUIRE(image.put(MapTileWant{false, 0, 0, 0}, red));
  std::vector<std::uint8_t> pixels;
  image.compose(colours(), pixels);  // the second tile never came
  REQUIRE(pixels.size() == std::size_t{512} * 256 * 4);
  CHECK(texel(pixels, 512, 10, 10)[0] == 200);
  CHECK(texel(pixels, 512, 10, 10)[3] == 255);
  CHECK(texel(pixels, 512, 300, 10)[3] == 0);
  CHECK_FALSE(image.planned());  // composed: plan again to compose anew
  // Its relief (D305): flat, a metre a pixel of level 0, as the browser's.
  const auto relief = image.relief();
  REQUIRE(relief);
  CHECK(relief->columns == 2);
  CHECK(relief->rows == 2);
  CHECK(relief->metres_w == 512);
  CHECK(relief->metres_h == 256);
  CHECK(relief->at(0.3f, 0.7f) == 0);
}

TEST_CASE("the island at revision 0 and 1: the piece not held is clear, the rest lit by its heights (D301, D297)") {
  const protocol::MapInfo map = coarse_isle();
  MapImage image;
  std::vector<std::uint8_t> before;
  std::vector<std::uint8_t> after;
  REQUIRE(image.plan(map, 0));
  REQUIRE(image.level() == 1);
  REQUIRE(image.width() == 1024);
  answer_from_island(image, map, 0);
  REQUIRE(image.complete());
  CHECK_FALSE(image.relief());
  image.compose(colours(), before);
  // Its relief (D305): the heights it was lit with, the piece not held NaN, never drawn.
  const auto relief_before = image.relief();
  REQUIRE(relief_before);
  CHECK(relief_before->columns == 8 * 64 + 1);
  CHECK(relief_before->rows == 8 * 64 + 1);
  CHECK(relief_before->metres_w == 8000);
  CHECK(relief_before->top > 0);
  CHECK(std::isnan(relief_before->at(0.95f, 0.5f)));
  CHECK_FALSE(std::isnan(relief_before->at(0.3f, 0.5f)));
  REQUIRE(image.plan(map, 1));
  answer_from_island(image, map, 1);
  image.compose(colours(), after);
  CHECK_FALSE(std::isnan(image.relief()->at(0.95f, 0.5f)));
  CHECK(relief_before->at(0.3f, 0.5f) == image.relief()->at(0.3f, 0.5f));  // the first is kept, whole
  REQUIRE(before.size() == std::size_t{1024} * 1024 * 4);
  REQUIRE(after.size() == before.size());
  // The east quarter: nothing at revision 0 (invariant 2), the land at revision 1.
  int clear_before = 0;
  int drawn_after = 0;
  int past_the_edge = 0;
  for (std::uint32_t y = 0; y < 1024; y += 32) {
    for (std::uint32_t x = 800; x < 1024; x += 32) {
      const bool on_map = dev::island::on_map(static_cast<int>(x), static_cast<int>(y), 1024);
      clear_before += texel(before, 1024, x, y)[3] == 0 ? 1 : 0;
      drawn_after += on_map && texel(after, 1024, x, y)[3] == 255 ? 1 : 0;
      past_the_edge += !on_map && texel(after, 1024, x, y)[3] == 0 ? 1 : 0;  // its heights go on; its image does not
    }
  }
  CHECK(clear_before == 32 * 7);
  CHECK(drawn_after + past_the_edge == 32 * 7);
  CHECK(past_the_edge > 32);
  // The west, held at both: drawn the same.
  for (std::uint32_t x : {90u, 350u, 650u}) {
    for (std::uint32_t y : {300u, 500u, 700u}) {
      CAPTURE(x);
      CAPTURE(y);
      CHECK(texel(before, 1024, x, y)[3] == 255);
      CHECK(texel(before, 1024, x, y)[0] == texel(after, 1024, x, y)[0]);
    }
  }
  // Lit: the island's image is not its tiles' flat colours everywhere, the slopes shaded.
  const auto& tile = island_image(2, 1, 1, 1);
  REQUIRE(tile);
  int differs = 0;
  for (std::uint32_t y = 0; y < 256; y += 8) {
    for (std::uint32_t x = 0; x < 256; x += 8) {
      const std::uint8_t* t = texel(after, 1024, 256 + x, 256 + y);
      differs += t[0] != (*tile)[(std::size_t{y} * 256 + x) * 4] ? 1 : 0;
    }
  }
  CHECK(differs > 100);
}

TEST_CASE("a map with an image is drawn where its image is alone: no land outside, no dark edge (D402)") {
  // Two tiles of image over heights that go on under all of it: the first cut to a disc, the second none.
  protocol::MapInfo map;
  map.id = "cut";
  map.levels = {{{2, 1}, 1.0}};
  map.heights = protocol::MapHeights{{2, 1}, 1};
  map.metres = std::vector<double>{800.0, 400.0};
  map.revision = "cut.revision";
  MapImage image;
  REQUIRE(image.plan(map, 1));
  std::vector<std::uint8_t> cut(view::kMapImageTileBytes);
  for (int y = 0; y < 256; ++y) {
    for (int x = 0; x < 256; ++x) {
      std::uint8_t* t = &cut[(static_cast<std::size_t>(y) * 256 + static_cast<std::size_t>(x)) * 4];
      if (dev::island::on_map(x, y, 256)) {
        t[0] = 200;
        t[1] = 150;
        t[2] = 100;
        t[3] = 255;
      } else {
        t[1] = 255;  // a colour of its own past the edge, which must not show
      }
    }
  }
  const std::vector<std::int16_t> hills(std::size_t{65} * 65, 3000);  // flat land 300 m up, everywhere
  for (const MapTileWant& want : image.wants()) {
    REQUIRE(image.put(want, want.height ? height_bytes(hills) : want.x == 0 ? cut : std::vector<std::uint8_t>{}));
  }
  std::vector<std::uint8_t> pixels;
  image.compose(colours(), pixels);
  const std::uint8_t* middle = texel(pixels, 512, 128, 128);
  CHECK(middle[3] == 255);
  int land_outside = 0;
  int off_colour = 0;
  int beside = 0;
  for (std::uint32_t y = 0; y < 256; ++y) {
    for (std::uint32_t x = 0; x < 512; ++x) {
      const bool on = x < 256 && dev::island::on_map(static_cast<int>(x), static_cast<int>(y), 256);
      const std::uint8_t* t = texel(pixels, 512, x, y);
      land_outside += !on && t[3] != 0 ? 1 : 0;
      // What a sample between two texels meets: the map's own colour, on it and one texel past its edge.
      const bool next_to = !on && x + 1 < 256 &&
                           (dev::island::on_map(static_cast<int>(x) + 1, static_cast<int>(y), 256) ||
                            (x > 0 && dev::island::on_map(static_cast<int>(x) - 1, static_cast<int>(y), 256)));
      beside += next_to ? 1 : 0;
      off_colour += (on || next_to) && (t[0] != middle[0] || t[1] != middle[1] || t[2] != middle[2]) ? 1 : 0;
    }
  }
  CHECK(land_outside == 0);
  CHECK(beside > 200);
  CHECK(off_colour == 0);
}

TEST_CASE("where the space gives heights and no image, the land is styled in the map tokens (D301, D300)") {
  MapImage image;
  REQUIRE(image.plan(coarse_isle(), 1));
  for (const MapTileWant& want : image.wants()) {
    if (want.height) {
      const auto tile = dev::island::height_tile(static_cast<int>(want.level), static_cast<int>(want.x),
                                                 static_cast<int>(want.y), 1);
      REQUIRE(image.put(want, tile ? height_bytes(*tile) : std::vector<std::uint8_t>{}));
    } else {
      REQUIRE(image.put(want, {}));  // no image anywhere: Settings › Map's base "none"
    }
  }
  std::vector<std::uint8_t> pixels;
  image.compose(colours(), pixels);
  // The corner is the sea: the sea's colour, lit flat (0.45 + 0.75 × 0.795 of it).
  const std::uint8_t* sea = texel(pixels, 1024, 2, 2);
  CHECK(sea[3] == 255);
  CHECK(sea[2] == 31);  // 30 × 1.046
  // The middle is land, from the ramp: not the sea's blue.
  const std::uint8_t* land = texel(pixels, 1024, 512, 512);
  CHECK(land[3] == 255);
  CHECK(land[0] > land[2]);
}
