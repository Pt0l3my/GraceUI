// SPDX-License-Identifier: MIT
// map_image.cpp: the in-game map's texture, composed from a space's tiles (D301), lit and styled as the browser's
// relief is (D300). Pure; run on GraceUI's own thread, never the present thread.
#include "grace/view/map_image.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <utility>

namespace grace::view {
namespace {

constexpr std::int16_t kNotShown = -32768;  // D297
constexpr std::int16_t kNoGround = -32767;
constexpr int kFillPasses = 64;  // as the browser's fillTile
constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
// The light, from the north-west, as the browser's (web/src/map/relief.ts): x east, y up, z south.
constexpr float kLightX = -0.5F;
constexpr float kLightY = 0.8F;
constexpr float kLightZ = -0.35F;

std::uint32_t grid_of(std::uint32_t tiles, std::uint32_t level) noexcept {
  const std::uint32_t step = 1u << level;
  return (tiles + step - 1) / step;
}

// A height tile's samples in metres: not shown is NaN; no ground is filled from the known samples beside it, a pass at
// a time, as the browser's fillTile does.
void fill_tile(std::span<const std::uint8_t> bytes, std::vector<float>& out) {
  constexpr std::size_t n = kMapHeightSamples;
  out.assign(n * n, kNaN);
  std::vector<std::size_t> open;
  std::vector<std::uint8_t> known(n * n, 0);
  for (std::size_t i = 0; i < n * n; ++i) {
    const auto s = static_cast<std::int16_t>(static_cast<std::uint16_t>(bytes[2 * i]) |
                                             static_cast<std::uint16_t>(bytes[2 * i + 1] << 8));
    if (s == kNoGround) {
      open.push_back(i);
    } else if (s != kNotShown) {
      out[i] = static_cast<float>(s) / 10.0F;
      known[i] = 1;
    }
  }
  std::vector<std::pair<std::size_t, float>> filled;
  std::vector<std::size_t> still;
  for (int pass = 0; pass < kFillPasses && !open.empty(); ++pass) {
    filled.clear();
    still.clear();
    for (const std::size_t i : open) {
      const std::size_t x = i % n;
      const std::size_t y = i / n;
      float sum = 0;
      int count = 0;
      const auto take = [&](std::size_t j) {
        if (known[j] != 0) {
          sum += out[j];
          ++count;
        }
      };
      if (x > 0) take(i - 1);
      if (x + 1 < n) take(i + 1);
      if (y > 0) take(i - n);
      if (y + 1 < n) take(i + n);
      if (count > 0) {
        filled.emplace_back(i, sum / static_cast<float>(count));
      } else {
        still.push_back(i);
      }
    }
    if (filled.empty()) {
      break;
    }
    for (const auto& [i, h] : filled) {
      out[i] = h;
      known[i] = 1;
    }
    open.swap(still);
  }
}

std::uint8_t clamp_byte(float v) noexcept {
  return static_cast<std::uint8_t>(std::clamp(std::lround(v), 0L, 255L));
}

float mix(float a, float b, float t) noexcept { return a + (b - a) * t; }

// Gives each clear texel beside the image the colour of the image there, still clear: the texture is sampled between its
// texels, and a clear black one would darken the map's edge (D402).
void bleed_edges(std::vector<std::uint8_t>& texels, std::uint32_t width, std::uint32_t height) {
  const auto at = [&](std::uint32_t x, std::uint32_t y) { return &texels[(std::size_t{y} * width + x) * 4]; };
  for (std::uint32_t y = 0; y < height; ++y) {
    for (std::uint32_t x = 0; x < width; ++x) {
      std::uint8_t* texel = at(x, y);
      if (texel[3] != 0) {
        continue;
      }
      std::uint32_t sum[3] = {};
      std::uint32_t weight = 0;
      for (std::uint32_t ny = y > 0 ? y - 1 : 0; ny <= std::min(y + 1, height - 1); ++ny) {
        for (std::uint32_t nx = x > 0 ? x - 1 : 0; nx <= std::min(x + 1, width - 1); ++nx) {
          const std::uint8_t* beside = at(nx, ny);  // one bled into before is clear, and weighs nothing
          for (int c = 0; c < 3; ++c) {
            sum[c] += std::uint32_t{beside[c]} * beside[3];
          }
          weight += beside[3];
        }
      }
      for (int c = 0; c < 3 && weight > 0; ++c) {
        texel[c] = static_cast<std::uint8_t>((sum[c] + weight / 2) / weight);
      }
    }
  }
}

}  // namespace

MapColours map_colours(const tokens::Palette& palette) noexcept {
  return MapColours{palette.map_sea, palette.map_low, palette.map_high, palette.map_peak, palette.map_contour};
}

// The coarsest height level's samples, joined into one grid in metres.
struct MapImage::Field {
  std::uint32_t columns = 1;
  std::uint32_t rows = 1;
  double span_x = 1;
  double span_y = 1;
  std::vector<float> samples;
  float top = 0;

  float at(double u, double v) const noexcept {
    if (columns < 2 || rows < 2) {
      return samples.empty() ? kNaN : samples[0];
    }
    const double fx = std::clamp(u, 0.0, 1.0) / span_x * (columns - 1);
    const double fy = std::clamp(v, 0.0, 1.0) / span_y * (rows - 1);
    const auto x0 = std::min<std::uint32_t>(columns - 2, static_cast<std::uint32_t>(fx));
    const auto y0 = std::min<std::uint32_t>(rows - 2, static_cast<std::uint32_t>(fy));
    const auto tx = static_cast<float>(fx - x0);
    const auto ty = static_cast<float>(fy - y0);
    const auto s = [&](std::uint32_t i, std::uint32_t j) { return samples[(y0 + j) * columns + x0 + i]; };
    return (s(0, 0) * (1 - tx) + s(1, 0) * tx) * (1 - ty) + (s(0, 1) * (1 - tx) + s(1, 1) * tx) * ty;
  }
};

bool MapImage::plan(const protocol::MapInfo& map, std::uint32_t rev) {
  *this = MapImage{};
  if (map.levels.empty() || map.levels[0].tiles.size() != 2 || map.levels[0].tiles[0] == 0 ||
      map.levels[0].tiles[1] == 0) {
    return false;
  }
  for (const protocol::MapLevel& level : map.levels) {
    if (level.tiles.size() != 2 || !(level.scale > 0)) {
      return false;
    }
  }
  const double base_w = static_cast<double>(map.levels[0].tiles[0]) * kMapTilePixels;
  const double base_h = static_cast<double>(map.levels[0].tiles[1]) * kMapTilePixels;
  // The finest level whose extent fits the texture, else the coarsest.
  std::uint32_t chosen = static_cast<std::uint32_t>(map.levels.size() - 1);
  for (std::uint32_t i = 0; i < map.levels.size(); ++i) {
    const double scale = map.levels[i].scale;
    if (std::ceil(base_w * scale - 1e-6) <= kMapTextureMax && std::ceil(base_h * scale - 1e-6) <= kMapTextureMax) {
      chosen = i;
      break;
    }
  }
  const protocol::MapLevel& level = map.levels[chosen];
  level_ = chosen;
  extent_w_ = base_w * level.scale;
  extent_h_ = base_h * level.scale;
  const double fit = std::min(1.0, kMapTextureMax / std::max(extent_w_, extent_h_));
  width_ = std::clamp<std::uint32_t>(static_cast<std::uint32_t>(std::lround(extent_w_ * fit)), 1, kMapTextureMax);
  height_ = std::clamp<std::uint32_t>(static_cast<std::uint32_t>(std::lround(extent_h_ * fit)), 1, kMapTextureMax);
  tiles_x_ = std::min(level.tiles[0], static_cast<std::uint32_t>(std::ceil(extent_w_ / kMapTilePixels - 1e-9)));
  tiles_y_ = std::min(level.tiles[1], static_cast<std::uint32_t>(std::ceil(extent_h_ / kMapTilePixels - 1e-9)));
  for (std::uint32_t y = 0; y < tiles_y_; ++y) {
    for (std::uint32_t x = 0; x < tiles_x_; ++x) {
      wants_.push_back(MapTileWant{false, level_, x, y});
    }
  }
  images_.resize(std::size_t{tiles_x_} * tiles_y_);
  // The ground level 0's grid covers: the space's metres, or else a metre a pixel of level 0, as the browser's.
  if (map.metres && map.metres->size() == 2) {
    metres_w_ = std::max(1.0, (*map.metres)[0]);
    metres_h_ = std::max(1.0, (*map.metres)[1]);
  } else {
    metres_w_ = base_w;
    metres_h_ = base_h;
  }
  if (map.heights && map.heights->tiles.size() == 2 && map.heights->tiles[0] > 0 && map.heights->tiles[1] > 0 &&
      map.heights->levels > 0 && map.metres && map.metres->size() == 2) {
    has_heights_ = true;
    // The finest height level whose samples are no denser than the texture's pixels, else the coarsest: the light
    // follows the land as closely as the texture can show it.
    const std::uint32_t coarsest = std::min<std::uint32_t>(map.heights->levels - 1, 30);
    height_level_ = coarsest;
    for (std::uint32_t k = 0; k <= coarsest; ++k) {
      const std::uint64_t across = std::uint64_t{grid_of(map.heights->tiles[0], k)} * (kMapHeightSamples - 1);
      const std::uint64_t down = std::uint64_t{grid_of(map.heights->tiles[1], k)} * (kMapHeightSamples - 1);
      if (across <= width_ && down <= height_) {
        height_level_ = k;
        break;
      }
    }
    height_x_ = grid_of(map.heights->tiles[0], height_level_);
    height_y_ = grid_of(map.heights->tiles[1], height_level_);
    const double step = static_cast<double>(1u << height_level_);
    span_x_ = height_x_ * step / map.heights->tiles[0];
    span_y_ = height_y_ * step / map.heights->tiles[1];
    for (std::uint32_t y = 0; y < height_y_; ++y) {
      for (std::uint32_t x = 0; x < height_x_; ++x) {
        wants_.push_back(MapTileWant{true, height_level_, x, y});
      }
    }
    heights_.resize(std::size_t{height_x_} * height_y_);
  }
  came_.assign(wants_.size(), 0);
  rev_ = rev;
  planned_ = true;
  return true;
}

bool MapImage::put(const MapTileWant& tile, std::span<const std::uint8_t> bytes) {
  const auto it = std::find(wants_.begin(), wants_.end(), tile);
  if (it == wants_.end()) {
    return false;
  }
  const auto index = static_cast<std::size_t>(it - wants_.begin());
  if (came_[index] != 0 ||
      (!bytes.empty() && bytes.size() != (tile.height ? kMapHeightTileBytes : kMapImageTileBytes))) {
    return false;
  }
  came_[index] = 1;
  ++answered_;
  if (tile.height) {
    heights_[std::size_t{tile.y} * height_x_ + tile.x].assign(bytes.begin(), bytes.end());
  } else {
    images_[std::size_t{tile.y} * tiles_x_ + tile.x].assign(bytes.begin(), bytes.end());
  }
  return true;
}

void MapImage::compose(const MapColours& colours, std::vector<std::uint8_t>& out) {
  out.assign(std::size_t{width_} * height_ * 4, 0);
  if (!planned_) {
    return;
  }
  // The heights, joined.
  Field field;
  if (has_heights_) {
    constexpr std::uint32_t edge = kMapHeightSamples - 1;
    field.columns = height_x_ * edge + 1;
    field.rows = height_y_ * edge + 1;
    field.span_x = span_x_;
    field.span_y = span_y_;
    field.samples.assign(std::size_t{field.columns} * field.rows, kNaN);
    std::vector<float> metres;
    for (std::uint32_t ty = 0; ty < height_y_; ++ty) {
      for (std::uint32_t tx = 0; tx < height_x_; ++tx) {
        const std::vector<std::uint8_t>& tile = heights_[std::size_t{ty} * height_x_ + tx];
        if (tile.size() != kMapHeightTileBytes) {
          continue;
        }
        fill_tile(tile, metres);
        for (std::uint32_t j = 0; j < kMapHeightSamples; ++j) {
          for (std::uint32_t i = 0; i < kMapHeightSamples; ++i) {
            field.samples[std::size_t{ty * edge + j} * field.columns + tx * edge + i] = metres[j * kMapHeightSamples + i];
          }
        }
      }
    }
    for (const float s : field.samples) {
      if (s > field.top) {
        field.top = s;
      }
    }
  }
  // The relief it is drawn on in game (D305): the same heights, every step-th sample, a power of two that keeps it
  // within kReliefSamplesMax a side; the span grows by what a last partial step leaves out.
  auto relief = std::make_shared<ReliefField>();
  relief->metres_w = static_cast<float>(metres_w_);
  relief->metres_h = static_cast<float>(metres_h_);
  if (has_heights_ && field.columns >= 2 && field.rows >= 2) {
    std::uint32_t step = 1;
    while ((std::max(field.columns, field.rows) - 1) / step + 1 > kReliefSamplesMax) {
      step *= 2;
    }
    relief->columns = (field.columns - 1) / step + 1;
    relief->rows = (field.rows - 1) / step + 1;
    relief->span_x = static_cast<float>(field.span_x * ((relief->columns - 1) * step) / (field.columns - 1));
    relief->span_y = static_cast<float>(field.span_y * ((relief->rows - 1) * step) / (field.rows - 1));
    relief->samples.resize(std::size_t{relief->columns} * relief->rows);
    for (std::uint32_t j = 0; j < relief->rows; ++j) {
      for (std::uint32_t i = 0; i < relief->columns; ++i) {
        relief->samples[std::size_t{j} * relief->columns + i] =
            field.samples[std::size_t{j * step} * field.columns + i * step];
      }
    }
    relief->top = field.top;
  } else {
    relief->columns = 2;
    relief->rows = 2;
    relief->samples.assign(4, 0.0F);
  }
  relief_ = std::move(relief);
  // The image's samples: a texel's footprint sampled n × n where the texture is smaller than the level's extent.
  const double per_x = extent_w_ / width_;   // the level's pixels a texel covers
  const double per_y = extent_h_ / height_;
  const int n = std::clamp(static_cast<int>(std::ceil(std::max(per_x, per_y) - 1e-9)), 1, 8);
  const float light_len = std::sqrt(kLightX * kLightX + kLightY * kLightY + kLightZ * kLightZ);
  const float lx = kLightX / light_len;
  const float ly = kLightY / light_len;
  const float lz = kLightZ / light_len;
  // A map with an image is drawn where its image is and nowhere else: a tile answered none, or see-through in part,
  // shows no land there, whatever its heights say (D402). One with no image at all is styled from its heights.
  const bool pictured = std::any_of(images_.begin(), images_.end(), [](const std::vector<std::uint8_t>& tile) {
    return tile.size() == kMapImageTileBytes;
  });
  const double du = 1.0 / width_;
  const double dv = 1.0 / height_;
  const float top = std::max(field.top * kMapExaggeration, 1.0F);
  // The heights at each texel's centre, three rows at a time (the one above, this one, the one below), each read once.
  std::vector<float> rows[3];
  const auto heights_of = [&](std::uint32_t ty, std::vector<float>& row) {
    row.assign(width_, kNaN);
    if (has_heights_) {
      const double v = (ty + 0.5) * dv;
      for (std::uint32_t tx = 0; tx < width_; ++tx) {
        row[tx] = field.at((tx + 0.5) * du, v);
      }
    }
  };
  heights_of(0, rows[1]);
  rows[0] = rows[1];
  for (std::uint32_t ty = 0; ty < height_; ++ty) {
    if (ty + 1 < height_) {
      heights_of(ty + 1, rows[2]);
    } else {
      rows[2] = rows[1];
    }
    const std::vector<float>& above = rows[0];
    const std::vector<float>& here = rows[1];
    const std::vector<float>& below = rows[2];
    // How far apart, in metres, the samples a gradient is taken from are: two texels, or one at the map's edge.
    const float apart_z = static_cast<float>(((ty > 0 ? 1 : 0) + (ty + 1 < height_ ? 1 : 0)) * dv * metres_h_);
    for (std::uint32_t tx = 0; tx < width_; ++tx) {
      float r = 0;
      float g = 0;
      float b = 0;
      float a = 0;
      for (int sy = 0; sy < n; ++sy) {
        for (int sx = 0; sx < n; ++sx) {
          const double px = (tx + (sx + 0.5) / n) * per_x;
          const double py = (ty + (sy + 0.5) / n) * per_y;
          const auto ix = static_cast<std::uint32_t>(std::min(px, extent_w_ - 1e-6));
          const auto iy = static_cast<std::uint32_t>(std::min(py, extent_h_ - 1e-6));
          const std::uint32_t cx = ix / kMapTilePixels;
          const std::uint32_t cy = iy / kMapTilePixels;
          if (cx >= tiles_x_ || cy >= tiles_y_) {
            continue;
          }
          const std::vector<std::uint8_t>& tile = images_[std::size_t{cy} * tiles_x_ + cx];
          if (tile.size() != kMapImageTileBytes) {
            continue;  // none: clear
          }
          const std::size_t at = (std::size_t{iy % kMapTilePixels} * kMapTilePixels + ix % kMapTilePixels) * 4;
          const float alpha = tile[at + 3] / 255.0F;
          r += tile[at] * alpha;
          g += tile[at + 1] * alpha;
          b += tile[at + 2] * alpha;
          a += alpha;
        }
      }
      const float samples = static_cast<float>(n * n);
      std::uint8_t* texel = &out[(std::size_t{ty} * width_ + tx) * 4];
      float cr = a > 0 ? r / a : 0;
      float cg = a > 0 ? g / a : 0;
      float cb = a > 0 ? b / a : 0;
      float ca = a / samples;
      const float h = here[tx];
      if (!std::isnan(h)) {
        const float hl = here[tx > 0 ? tx - 1 : tx];
        const float hr = here[tx + 1 < width_ ? tx + 1 : tx];
        const float hu = above[tx];
        const float hd = below[tx];
        const float apart_x = static_cast<float>(((tx > 0 ? 1 : 0) + (tx + 1 < width_ ? 1 : 0)) * du * metres_w_);
        const float gx = std::isnan(hl) || std::isnan(hr) || apart_x <= 0 ? 0.0F
                                                                          : (hr - hl) * kMapExaggeration / apart_x;
        const float gz = std::isnan(hu) || std::isnan(hd) || apart_z <= 0 ? 0.0F
                                                                          : (hd - hu) * kMapExaggeration / apart_z;
        const float len = std::sqrt(gx * gx + 1 + gz * gz);
        const float lit = std::max(0.0F, (-gx * lx + ly - gz * lz) / len);
        if (ca > 0) {
          const float shade = 0.55F + 0.6F * lit;  // as the browser's image under its relief
          cr *= shade;
          cg *= shade;
          cb *= shade;
        } else if (!pictured) {
          // No image: the land styled in the map tokens (D300).
          const float he = h * kMapExaggeration;
          const float t = std::clamp(he / top, 0.0F, 1.0F);
          const tokens::Rgba* from = &colours.sea;
          const tokens::Rgba* to = &colours.sea;
          float k = 0;
          if (he > 0.05F) {
            from = t < 0.5F ? &colours.low : &colours.high;
            to = t < 0.5F ? &colours.high : &colours.peak;
            k = t < 0.5F ? t * 2 : t * 2 - 1;
          }
          const float shade = 0.45F + 0.75F * lit;
          cr = mix(from->r, to->r, k) * shade;
          cg = mix(from->g, to->g, k) * shade;
          cb = mix(from->b, to->b, k) * shade;
          ca = 1;
          if (he > 0.05F) {
            const auto band = [](float metres) { return std::floor(metres / kMapContourMetres); };
            const bool line = (!std::isnan(hr) && band(hr) != band(h)) || (!std::isnan(hd) && band(hd) != band(h));
            if (line) {
              const float w = colours.contour.a / 255.0F;
              cr = mix(cr, colours.contour.r, w);
              cg = mix(cg, colours.contour.g, w);
              cb = mix(cb, colours.contour.b, w);
            }
          }
        }
      }
      texel[0] = clamp_byte(cr);
      texel[1] = clamp_byte(cg);
      texel[2] = clamp_byte(cb);
      texel[3] = clamp_byte(ca * 255.0F);
    }
    rows[0].swap(rows[1]);
    rows[1].swap(rows[2]);
  }
  if (pictured) {
    bleed_edges(out, width_, height_);
  }
  images_.clear();
  heights_.clear();
  planned_ = false;
}

}  // namespace grace::view
