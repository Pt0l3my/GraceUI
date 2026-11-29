// tiles.h: the server's tile route (D295 to D299), its pure part: the route's path parsed, and a request checked against
// what its space declared, before the space hears of it. No allocation, no clocks: unit-tested and fuzzed on Linux.
//
//   GET /tiles/<space>/<map>/<kind>/<rev>/<level>/<x>/<y>
//
// <space> and <map> are 1 to 64 of a-z, 0-9, '.', '_' and '-', never "." or ".."; <kind> is image or height; the four
// numbers are decimal, with no sign, no leading zero (but 0 itself) and below 2^32. Nothing else: no escapes, no empty
// segment, no trailing slash, and no query (the route refuses one).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace grace::serve {

inline constexpr std::string_view kTileRoutePrefix = "/tiles/";

enum class TileKind : std::uint8_t { image, height };

// The formats' sizes (D297): an image tile 256 × 256 RGBA8, a height tile 65 × 65 int16.
inline constexpr std::size_t kTilePixels = 256;
inline constexpr std::size_t kHeightSamples = 65;
inline constexpr std::size_t kImageTileBytes = kTilePixels * kTilePixels * 4;
inline constexpr std::size_t kHeightTileBytes = kHeightSamples * kHeightSamples * 2;

// A space's tile requests waiting for its answer at once (EST, D298 as amended): 8, half the loopback listener's 16
// HTTP connections, since each waits on its own, so that one space's tiles never hold them all; and the bytes the
// server keeps of answered tiles, in memory alone (EST, D299).
inline constexpr std::size_t kMaxTileRequests = 8;
inline constexpr std::size_t kTileCacheBytes = std::size_t{32} << 20;
// And its entries, a none's among them though it holds no bytes, so that a space answering none to every revision
// asked cannot grow it without end (EST; D320): some 3,970 height tiles fill the bytes first.
inline constexpr std::size_t kTileCacheEntries = 8192;

constexpr std::size_t tile_bytes(TileKind kind) noexcept {
  return kind == TileKind::image ? kImageTileBytes : kHeightTileBytes;
}

// A parsed request: views into the path it came from.
struct TilePath {
  std::string_view space;
  std::string_view map;
  TileKind kind = TileKind::image;
  std::uint32_t rev = 0;
  std::uint32_t level = 0;
  std::uint32_t x = 0;
  std::uint32_t y = 0;
};

// Whether `path` is the tile route's, and its parts if so.
bool parse_tile_path(std::string_view path, TilePath& out) noexcept;

// What the server holds of one of a space's maps (D296), from its page data: each image level's grid and each height
// level's, its revision topic, and whether only pages kept to this PC draw it (D264).
struct MapBounds {
  std::string id;
  std::vector<std::array<std::uint32_t, 2>> levels;   // [columns, rows], finest first
  std::vector<std::array<std::uint32_t, 2>> heights;  // level k: ceil(level 0's / 2^k); empty: no heights
  std::string revision;
  bool pc_only = false;
};

// Whether a tile is inside what the map declared: an image level it has and x and y in its grid, or a height level it
// has and x and y in that level's grid.
bool tile_in_bounds(const MapBounds& map, TileKind kind, std::uint32_t level, std::uint32_t x,
                    std::uint32_t y) noexcept;

}  // namespace grace::serve
