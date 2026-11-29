// SPDX-License-Identifier: MIT
// tiles.cpp: the tile route's path, parsed strictly, and a request held to its map's bounds (D299).
#include "grace/serve/tiles.h"

namespace grace::serve {
namespace {

constexpr std::size_t kMaxName = 64;

bool name_ok(std::string_view s) noexcept {
  if (s.empty() || s.size() > kMaxName || s == "." || s == "..") {
    return false;
  }
  for (const char ch : s) {
    const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '.' || ch == '_' || ch == '-';
    if (!ok) {
      return false;
    }
  }
  return true;
}

bool number(std::string_view s, std::uint32_t& out) noexcept {
  if (s.empty() || s.size() > 10 || (s.size() > 1 && s.front() == '0')) {
    return false;
  }
  std::uint64_t value = 0;
  for (const char ch : s) {
    if (ch < '0' || ch > '9') {
      return false;
    }
    value = value * 10 + static_cast<std::uint64_t>(ch - '0');
  }
  if (value > 0xFFFFFFFFull) {
    return false;
  }
  out = static_cast<std::uint32_t>(value);
  return true;
}

}  // namespace

bool parse_tile_path(std::string_view path, TilePath& out) noexcept {
  if (!path.starts_with(kTileRoutePrefix)) {
    return false;
  }
  std::string_view rest = path.substr(kTileRoutePrefix.size());
  std::array<std::string_view, 7> parts{};
  for (std::size_t i = 0; i < parts.size(); ++i) {
    const std::size_t slash = rest.find('/');
    if (i + 1 < parts.size()) {
      if (slash == std::string_view::npos) {
        return false;
      }
      parts[i] = rest.substr(0, slash);
      rest = rest.substr(slash + 1);
    } else {
      if (slash != std::string_view::npos) {
        return false;  // a segment too many, or a trailing slash
      }
      parts[i] = rest;
    }
  }
  TilePath parsed;
  if (!name_ok(parts[0]) || !name_ok(parts[1])) {
    return false;
  }
  parsed.space = parts[0];
  parsed.map = parts[1];
  if (parts[2] == "image") {
    parsed.kind = TileKind::image;
  } else if (parts[2] == "height") {
    parsed.kind = TileKind::height;
  } else {
    return false;
  }
  if (!number(parts[3], parsed.rev) || !number(parts[4], parsed.level) || !number(parts[5], parsed.x) ||
      !number(parts[6], parsed.y)) {
    return false;
  }
  out = parsed;
  return true;
}

bool tile_in_bounds(const MapBounds& map, TileKind kind, std::uint32_t level, std::uint32_t x,
                    std::uint32_t y) noexcept {
  const auto& grids = kind == TileKind::image ? map.levels : map.heights;
  if (level >= grids.size()) {
    return false;
  }
  const auto& grid = grids[level];
  return x < grid[0] && y < grid[1];
}

}  // namespace grace::serve
