// SPDX-License-Identifier: MIT
// The tile route's path and bounds (D299): parsed strictly, and a request held to what its map declared.
#include <doctest/doctest.h>

#include "grace/serve/tiles.h"

using namespace grace::serve;

TEST_CASE("a tile's path is parsed whole, its names and numbers strictly (D299)") {
  TilePath p;
  REQUIRE(parse_tile_path("/tiles/eldennet/sheet.base/image/3/2/40/0", p));
  CHECK(p.space == "eldennet");
  CHECK(p.map == "sheet.base");
  CHECK(p.kind == TileKind::image);
  CHECK(p.rev == 3);
  CHECK(p.level == 2);
  CHECK(p.x == 40);
  CHECK(p.y == 0);
  REQUIRE(parse_tile_path("/tiles/demo/isle/height/4294967295/0/7/7", p));
  CHECK(p.kind == TileKind::height);
  CHECK(p.rev == 4294967295u);
  for (const char* bad : {
           "/tiles/demo/isle/image/1/0/0",           // a segment short
           "/tiles/demo/isle/image/1/0/0/0/0",       // a segment too many
           "/tiles/demo/isle/image/1/0/0/0/",        // a trailing slash
           "/tiles/demo//image/1/0/0/0",             // an empty name
           "/tiles/Demo/isle/image/1/0/0/0",         // a capital
           "/tiles/demo/../image/1/0/0/0",           // a dot name
           "/tiles/demo/./image/1/0/0/0",
           "/tiles/demo/is%6ce/image/1/0/0/0",       // an escape
           "/tiles/demo/isle/texture/1/0/0/0",       // no such kind
           "/tiles/demo/isle/image/01/0/0/0",        // a leading zero
           "/tiles/demo/isle/image/-1/0/0/0",        // a sign
           "/tiles/demo/isle/image/4294967296/0/0/0",  // past 2^32 - 1
           "/tiles/demo/isle/image/1/0/0/0x1",
           "/tiles/demo/isle/image/1/0/0/ 0",
           "/tile/demo/isle/image/1/0/0/0",          // not the route
           "/tiles/",
       }) {
    CAPTURE(bad);
    CHECK_FALSE(parse_tile_path(bad, p));
  }
  // A name of 64 is taken, of 65 not.
  const std::string long_name(64, 'a');
  CHECK(parse_tile_path("/tiles/" + long_name + "/isle/image/0/0/0/0", p));
  CHECK_FALSE(parse_tile_path("/tiles/" + long_name + "a/isle/image/0/0/0/0", p));
}

TEST_CASE("a request is held to its map's levels and grids before its space hears of it (D299)") {
  MapBounds map;
  map.id = "isle";
  map.levels = {{16, 16}, {8, 8}, {4, 4}};
  map.heights = {{8, 8}, {4, 4}, {2, 2}};
  CHECK(tile_in_bounds(map, TileKind::image, 0, 15, 15));
  CHECK_FALSE(tile_in_bounds(map, TileKind::image, 0, 16, 0));
  CHECK_FALSE(tile_in_bounds(map, TileKind::image, 3, 0, 0));
  CHECK(tile_in_bounds(map, TileKind::height, 2, 1, 1));
  CHECK_FALSE(tile_in_bounds(map, TileKind::height, 2, 2, 0));
  CHECK_FALSE(tile_in_bounds(map, TileKind::height, 3, 0, 0));
  map.heights.clear();  // a flat map: no height tile at all
  CHECK_FALSE(tile_in_bounds(map, TileKind::height, 0, 0, 0));
  CHECK(tile_bytes(TileKind::image) == 262144);
  CHECK(tile_bytes(TileKind::height) == 8450);
}
