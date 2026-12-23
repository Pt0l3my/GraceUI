// SPDX-License-Identifier: MIT
// island.cpp: the invented island, step for step as web/src/map/island.ts makes it. Every product stays below 2^53 in
// the script's doubles and fits an int64 here; a division is a floor in both.
#include "island.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace grace::dev::island {
namespace {

constexpr std::uint32_t kSeed = 0x47726163u;  // "Grac"
struct Octave {
  int shift;
  std::int64_t weight;
};
constexpr Octave kOctaves[] = {{8, 16}, {7, 8}, {6, 4}, {5, 2}, {4, 1}};
constexpr std::int64_t kWeights = 31;

std::int64_t floor_div(std::int64_t a, std::int64_t b) {
  std::int64_t q = a / b;
  if ((a % b != 0) && ((a < 0) != (b < 0))) {
    --q;
  }
  return q;
}

std::int64_t octave(std::int32_t gx, std::int32_t gy, int shift, std::uint32_t seed) {
  const std::int32_t ix = gx >> shift;
  const std::int32_t iy = gy >> shift;
  const std::int32_t mask = (1 << shift) - 1;
  const auto ease = [shift](std::int64_t f) {
    const std::int64_t t = floor_div(f * 65536, std::int64_t{1} << shift);
    return floor_div(t * t * (196608 - 2 * t), 4294967296LL);
  };
  const std::int64_t sx = ease(gx & mask);
  const std::int64_t sy = ease(gy & mask);
  const auto corner = [seed](std::int32_t cx, std::int32_t cy) {
    return static_cast<std::int64_t>(hash32(cx, cy, seed) >> 16);
  };
  const auto lerp = [](std::int64_t a, std::int64_t b, std::int64_t s) { return a + floor_div((b - a) * s, 65536); };
  const std::int64_t top = lerp(corner(ix, iy), corner(ix + 1, iy), sx);
  const std::int64_t bottom = lerp(corner(ix, iy + 1), corner(ix + 1, iy + 1), sx);
  return lerp(top, bottom, sy);
}

struct Rgb {
  std::uint8_t r, g, b;
};
constexpr Rgb kSea{74, 96, 108}, kShallow{104, 128, 134}, kSand{214, 199, 160}, kLand{196, 178, 138},
    kHill{158, 136, 98}, kInk{60, 48, 34};

}  // namespace

std::uint32_t hash32(std::int32_t x, std::int32_t y, std::uint32_t seed) {
  std::uint32_t h = static_cast<std::uint32_t>(x) * 0x9e3779b1u + static_cast<std::uint32_t>(y) * 0x85ebca77u + seed;
  h ^= h >> 16;
  h *= 0x7feb352du;
  h ^= h >> 15;
  h *= 0x846ca68bu;
  h ^= h >> 16;
  return h;
}

std::int32_t sample(std::int32_t gx, std::int32_t gy) {
  const std::int64_t width = kHeightTiles * (kSamples - 1);
  const std::int64_t height = kHeightTiles * (kSamples - 1);
  std::int64_t sum = 0;
  for (std::uint32_t i = 0; i < std::size(kOctaves); ++i) {
    sum += octave(gx, gy, kOctaves[i].shift, kSeed + i) * kOctaves[i].weight;
  }
  const std::int64_t noise = floor_div(sum, kWeights);
  const std::int64_t dx = 2 * std::int64_t{gx} - width;
  const std::int64_t dy = 2 * std::int64_t{gy} - height;
  const std::int64_t d2 = floor_div(dx * dx * 65536, width * width) + floor_div(dy * dy * 65536, height * height);
  const std::int64_t e = noise - floor_div(d2 * 3, 4) - 20000;
  if (e >= 0) {
    const std::int64_t fold = octave(gx, gy, 6, kSeed + 7);
    const std::int64_t ridge = 65535 - std::llabs(2 * fold - 65535);
    const std::int64_t inland = std::min<std::int64_t>(e, 12000);
    return static_cast<std::int32_t>(floor_div(e * 9000, 45535) + floor_div(floor_div(ridge * inland, 65535), 3));
  }
  return static_cast<std::int32_t>(std::max<std::int64_t>(-2500, floor_div(e, 8)));
}

bool hidden(double u, std::uint32_t rev) {
  return rev < 1 && u >= 0.75;
}

bool on_map(int px, int py, int across) {
  const std::int64_t dx = 2 * std::int64_t{px} + 1 - across;
  const std::int64_t dy = 2 * std::int64_t{py} + 1 - across;
  return (dx * dx + dy * dy) * 65536 <= 62000 * std::int64_t{across} * across;
}

std::optional<std::vector<std::int16_t>> height_tile(int level, int x, int y, std::uint32_t rev) {
  if (level < 0 || level >= kHeightLevels) {
    return std::nullopt;
  }
  const int step = 1 << level;
  const int across = (kHeightTiles + step - 1) / step;
  if (x < 0 || y < 0 || x >= across || y >= across) {
    return std::nullopt;
  }
  const int total = kHeightTiles * (kSamples - 1);
  std::vector<std::int16_t> out(static_cast<std::size_t>(kSamples) * kSamples);
  bool shown = false;
  for (int j = 0; j < kSamples; ++j) {
    for (int i = 0; i < kSamples; ++i) {
      const int gx = (x * (kSamples - 1) + i) * step;
      const int gy = (y * (kSamples - 1) + j) * step;
      std::int16_t& slot = out[static_cast<std::size_t>(j) * kSamples + i];
      if (gx > total || gy > total || hidden(static_cast<double>(gx) / total, rev)) {
        slot = kNotShown;
        continue;
      }
      slot = static_cast<std::int16_t>(std::max<std::int32_t>(0, sample(gx, gy)));
      shown = true;
    }
  }
  if (!shown) {
    return std::nullopt;
  }
  return out;
}

std::optional<std::vector<std::uint8_t>> image_tile(int level, int x, int y, std::uint32_t rev) {
  if (level < 0 || level >= kLevelCount) {
    return std::nullopt;
  }
  const int cols = kLevels[level][0];
  const int rows = kLevels[level][1];
  if (x < 0 || y < 0 || x >= cols || y >= rows || hidden(static_cast<double>(x) / cols, rev)) {
    return std::nullopt;
  }
  const int sw = kHeightTiles * (kSamples - 1);
  const int sh = kHeightTiles * (kSamples - 1);
  std::vector<std::uint8_t> out(static_cast<std::size_t>(kTilePx) * kTilePx * 4);
  bool shown = false;
  for (int py = 0; py < kTilePx; ++py) {
    for (int px = 0; px < kTilePx; ++px) {
      if (!on_map(x * kTilePx + px, y * kTilePx + py, cols * kTilePx)) {
        continue;
      }
      shown = true;
      const double u = (x + (px + 0.5) / kTilePx) / cols;
      const double v = (y + (py + 0.5) / kTilePx) / rows;
      // JavaScript's Math.round, halves up; each product its own statement, so that no compiler fuses it with the add.
      const double us = u * sw;
      const double vs = v * sh;
      const int su = std::min(sw, static_cast<int>(std::floor(us + 0.5)));
      const int sv = std::min(sh, static_cast<int>(std::floor(vs + 0.5)));
      const std::int32_t h = sample(su, sv);
      const Rgb colour = h < -300 ? kSea : h < 0 ? kShallow : h < 60 ? kSand : h < 2500 ? kLand : kHill;
      const std::int32_t east = sample(std::min(sw, su + 1), sv);
      const Rgb c = ((h >= 0) != (east >= 0)) ? kInk : colour;
      const std::size_t k = (static_cast<std::size_t>(py) * kTilePx + px) * 4;
      out[k] = c.r;
      out[k + 1] = c.g;
      out[k + 2] = c.b;
      out[k + 3] = 255;
    }
  }
  if (!shown) {
    return std::nullopt;
  }
  return out;
}

}  // namespace grace::dev::island
