// face_edge.cpp: a face's soft edge (face_edge.h, D491).
#include "grace/abi/face_edge.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

#include "grace/abi/font_check.h"
#include "grace/abi/registry.h"

namespace grace::abi {
namespace {

// The edge is worked out on cells, two to a texel each way, and each texel is the mean of its four.
constexpr int kCells = 2;
constexpr int kReachCells = static_cast<int>(kEdgeReach * kEdgeTexels * kCells) + 1;
// The face's height at which face_cells counts an edge's room: a cell of (2 x 46 + 2) by (46 + 2) texels holds the edge
// of any glyph that a 32 px face counts as one, with the edge's reach, its empty ring and the atlas's padding.
constexpr float kAreaPixels = 46.0f;

// How strong the edge is k cells from a point of the letter.
std::array<float, kReachCells + 1> falloff() noexcept {
  std::array<float, kReachCells + 1> fall{};
  for (int k = 0; k <= kReachCells; ++k) {
    const float d = static_cast<float>(k) / static_cast<float>(kEdgeTexels * kCells) / kEdgeSoftness;
    fall[static_cast<std::size_t>(k)] = std::exp(-0.5f * d * d);
  }
  return fall;
}

float coverage_at(const GlyphBitmap& glyph, int x, int y) noexcept {
  if (x < 0 || y < 0 || x >= glyph.width || y >= glyph.height) {
    return 0.0f;
  }
  const std::ptrdiff_t at = std::ptrdiff_t{y} * glyph.pitch + std::ptrdiff_t{x} * glyph.step;
  return static_cast<float>(glyph.coverage[at]) / 255.0f;
}

// The coverage at a point of the bitmap, in its pixels, between the centres of the four round it.
float between(const GlyphBitmap& glyph, float u, float v) noexcept {
  const float fx = std::floor(u - 0.5f);
  const float fy = std::floor(v - 0.5f);
  const float ax = u - 0.5f - fx;
  const float ay = v - 0.5f - fy;
  const int x = static_cast<int>(fx);
  const int y = static_cast<int>(fy);
  const float top = coverage_at(glyph, x, y) * (1.0f - ax) + coverage_at(glyph, x + 1, y) * ax;
  const float low = coverage_at(glyph, x, y + 1) * (1.0f - ax) + coverage_at(glyph, x + 1, y + 1) * ax;
  return top * (1.0f - ay) + low * ay;
}

}  // namespace

EdgeQuad edge_quad(float x0, float y0, float x1, float y1, float pixel_height) noexcept {
  EdgeQuad quad;
  if (!(pixel_height > 0.0f) || !(x1 > x0) || !(y1 > y0)) {
    return quad;
  }
  const float texel = pixel_height / static_cast<float>(kEdgeTexels);
  const float reach = kEdgeReach * pixel_height;
  const float wide = std::ceil((x1 - x0 + 2.0f * reach) / texel) + 2.0f;
  const float high = std::ceil((y1 - y0 + 2.0f * reach) / texel) + 2.0f;
  if (!(wide <= static_cast<float>(kEdgeSideMax)) || !(high <= static_cast<float>(kEdgeSideMax))) {
    return quad;
  }
  quad.width = static_cast<int>(wide);
  quad.height = static_cast<int>(high);
  quad.x0 = x0 - reach - texel;
  quad.y0 = y0 - reach - texel;
  quad.x1 = quad.x0 + wide * texel;
  quad.y1 = quad.y0 + high * texel;
  return quad;
}

void edge_raster(const GlyphBitmap& glyph, const EdgeQuad& quad, float pixel_height, std::vector<float>& scratch,
                 std::vector<unsigned char>& out) {
  const std::size_t texels = static_cast<std::size_t>(std::max(quad.width, 0)) *
                             static_cast<std::size_t>(std::max(quad.height, 0));
  out.assign(texels, 0);
  if (texels == 0 || glyph.coverage == nullptr || glyph.width <= 0 || glyph.height <= 0 || !(glyph.x1 > glyph.x0) ||
      !(glyph.y1 > glyph.y0)) {
    return;
  }
  const int columns = quad.width * kCells;
  const int rows = quad.height * kCells;
  const std::size_t cells = static_cast<std::size_t>(columns) * static_cast<std::size_t>(rows);
  scratch.assign(cells * 2, 0.0f);
  float* const letter = scratch.data();
  float* const across = scratch.data() + cells;
  const auto at = [columns](int x, int y) {
    return static_cast<std::size_t>(y) * static_cast<std::size_t>(columns) + static_cast<std::size_t>(x);
  };

  // The letter on the cells: the mean of a few points in each, twice over and at most whole, so that a hairline that
  // lies between two rows of the bitmap, half in each, counts as the line it is.
  const float cell = pixel_height / static_cast<float>(kEdgeTexels * kCells);
  const float to_u = static_cast<float>(glyph.width) / (glyph.x1 - glyph.x0);
  const float to_v = static_cast<float>(glyph.height) / (glyph.y1 - glyph.y0);
  const int points_x = std::clamp(static_cast<int>(std::ceil(cell * to_u)), 1, 8);
  const int points_y = std::clamp(static_cast<int>(std::ceil(cell * to_v)), 1, 8);
  const float share = 2.0f / static_cast<float>(points_x * points_y);
  // Where the k-th of `of` points in cell `at` lies, in pixels from the quad's corner.
  const auto point = [cell](int at, int k, int of) {
    return (static_cast<float>(at) + (static_cast<float>(k) + 0.5f) / static_cast<float>(of)) * cell;
  };
  for (int y = 0; y < rows; ++y) {
    for (int x = 0; x < columns; ++x) {
      float sum = 0.0f;
      for (int j = 0; j < points_y; ++j) {
        const float py = quad.y0 + point(y, j, points_y);
        for (int i = 0; i < points_x; ++i) {
          const float px = quad.x0 + point(x, i, points_x);
          sum += between(glyph, (px - glyph.x0) * to_u, (py - glyph.y0) * to_v);
        }
      }
      letter[at(x, y)] = std::min(1.0f, sum * share);
    }
  }

  // The strongest of the letter's points near by, each weakened by its distance. The fall is a bell, so the distance's
  // two parts may be taken one after the other: along the rows, then down the columns.
  const std::array<float, kReachCells + 1> fall = falloff();
  for (int y = 0; y < rows; ++y) {
    for (int x = 0; x < columns; ++x) {
      float most = 0.0f;
      for (int k = std::max(x - kReachCells, 0); k <= std::min(x + kReachCells, columns - 1); ++k) {
        most = std::max(most, letter[at(k, y)] * fall[static_cast<std::size_t>(std::abs(k - x))]);
      }
      across[at(x, y)] = most;
    }
  }
  // What is left at kEdgeReach is taken off everywhere, so that the edge ends there and in no step.
  const float at_end = kEdgeReach / kEdgeSoftness;
  const float rest = std::exp(-0.5f * at_end * at_end);
  for (int y = 0; y < rows; ++y) {
    for (int x = 0; x < columns; ++x) {
      float most = 0.0f;
      for (int k = std::max(y - kReachCells, 0); k <= std::min(y + kReachCells, rows - 1); ++k) {
        most = std::max(most, across[at(x, k)] * fall[static_cast<std::size_t>(std::abs(k - y))]);
      }
      letter[at(x, y)] = std::max(0.0f, (most - rest) / (1.0f - rest));
    }
  }
  for (int y = 0; y < quad.height; ++y) {
    for (int x = 0; x < quad.width; ++x) {
      float sum = 0.0f;
      for (int j = 0; j < kCells; ++j) {
        for (int i = 0; i < kCells; ++i) {
          sum += letter[at(x * kCells + i, y * kCells + j)];
        }
      }
      out[static_cast<std::size_t>(y) * static_cast<std::size_t>(quad.width) + static_cast<std::size_t>(x)] =
          static_cast<unsigned char>(std::lround(255.0f * sum / static_cast<float>(kCells * kCells)));
    }
  }
}

std::uint64_t edge_area(const unsigned char* data, std::uint64_t length, const std::uint32_t* ranges) noexcept {
  return face_area(face_cells(data, length, ranges, kAreaPixels), kAreaPixels);
}

}  // namespace grace::abi
