// A face's soft edge (face_edge.h, D491): where it is whole, where it ends, and that it falls evenly between.
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

#include "grace/abi/face_edge.h"

using grace::abi::edge_quad;
using grace::abi::edge_raster;
using grace::abi::EdgeQuad;
using grace::abi::GlyphBitmap;
using grace::abi::kEdgeReach;
using grace::abi::kEdgeTexels;

namespace {

// A glyph's bitmap sampled twice across, as the atlas holds one, `wide` by `high` pixels at (10, 4) from the pen.
struct Drawn {
  std::vector<unsigned char> pixels;
  GlyphBitmap glyph;
  Drawn(int wide, int high) : pixels(static_cast<std::size_t>(wide * 2 * high), 0) {
    glyph.coverage = pixels.data();
    glyph.width = wide * 2;
    glyph.height = high;
    glyph.pitch = wide * 2;
    glyph.x0 = 10.0f;
    glyph.y0 = 4.0f;
    glyph.x1 = 10.0f + static_cast<float>(wide);
    glyph.y1 = 4.0f + static_cast<float>(high);
  }
  void fill(int x0, int y0, int x1, int y1, unsigned char c = 255) {
    for (int y = y0; y < y1; ++y) {
      for (int x = x0 * 2; x < x1 * 2; ++x) {
        pixels[static_cast<std::size_t>(y * glyph.pitch + x)] = c;
      }
    }
  }
};

struct Edge {
  EdgeQuad quad;
  std::vector<unsigned char> texels;
  int at(int x, int y) const { return texels[static_cast<std::size_t>(y * quad.width + x)]; }
};

Edge edge_of(const Drawn& drawn, float px) {
  Edge edge;
  std::vector<float> scratch;
  edge.quad = edge_quad(drawn.glyph.x0, drawn.glyph.y0, drawn.glyph.x1, drawn.glyph.y1, px);
  edge_raster(drawn.glyph, edge.quad, px, scratch, edge.texels);
  REQUIRE(edge.texels.size() == static_cast<std::size_t>(edge.quad.width * edge.quad.height));
  return edge;
}

}  // namespace

TEST_CASE("an edge's quad: the glyph's with the edge's reach and an empty texel round it; none for a space") {
  const EdgeQuad quad = edge_quad(10.0f, 4.0f, 30.0f, 44.0f, 64.0f);  // 2 px a texel
  CHECK(quad.x0 == doctest::Approx(10.0f - 64.0f * kEdgeReach - 2.0f));
  CHECK(quad.y0 == doctest::Approx(4.0f - 64.0f * kEdgeReach - 2.0f));
  CHECK(quad.x1 >= 30.0f + 64.0f * kEdgeReach + 2.0f);
  CHECK(quad.x1 <= 30.0f + 64.0f * kEdgeReach + 4.0f + 0.001f);
  CHECK((quad.x1 - quad.x0) / static_cast<float>(quad.width) == doctest::Approx(64.0f / kEdgeTexels));  // square texels
  CHECK((quad.y1 - quad.y0) / static_cast<float>(quad.height) == doctest::Approx(64.0f / kEdgeTexels));
  for (const EdgeQuad none : {edge_quad(0, 0, 0, 10, 20), edge_quad(0, 5, 10, 5, 20), edge_quad(0, 0, 10, 10, 0),
                              edge_quad(0, 0, 1e6f, 10, 20), edge_quad(0, 0, std::nanf(""), 10, 20)}) {
    CHECK(none.width == 0);
    CHECK(none.height == 0);
  }
}

TEST_CASE("an edge is whole on the letter, a half at half its reach, and gone at its end, falling evenly") {
  Drawn block(40, 40);
  block.fill(0, 0, 40, 40);
  const Edge edge = edge_of(block, 64.0f);  // 2 px a texel: the block is 20 texels a side, its reach 5.12
  const int row = edge.quad.height / 2;
  const int column = edge.quad.width / 2;
  CHECK(edge.at(column, row) == 255);
  for (int x = 0; x < edge.quad.width; ++x) {
    CHECK(edge.at(x, 0) == 0);
    CHECK(edge.at(x, edge.quad.height - 1) == 0);
  }
  for (int y = 0; y < edge.quad.height; ++y) {
    CHECK(edge.at(0, y) == 0);
    CHECK(edge.at(edge.quad.width - 1, y) == 0);
  }
  // From the empty ring inwards: never back, no step of more than a third, whole at the outline (6.12 texels in).
  int most = 0;
  for (int x = 1; x <= 8; ++x) {
    CHECK(edge.at(x, row) >= edge.at(x - 1, row));
    most = std::max(most, edge.at(x, row) - edge.at(x - 1, row));
  }
  CHECK(most < 85);
  CHECK(edge.at(7, row) >= 250);
  // Half its reach out, 2.56 texels before the outline: between a third and two thirds.
  CHECK(edge.at(3, row) > 60);
  CHECK(edge.at(3, row) < 170);
  // The corner is round: along the diagonal the edge ends sooner than along the sides.
  CHECK(edge.at(3, 3) < edge.at(3, row) / 2);
  // The same on every side.
  CHECK(std::abs(edge.at(3, row) - edge.at(column, 3)) <= 2);
}

TEST_CASE("a hairline between two rows of a small face's bitmap has an edge as strong as any stroke's") {
  Drawn thin(20, 20);
  thin.fill(0, 9, 20, 11, 128);  // one pixel high, half in each of two rows
  const Edge edge = edge_of(thin, 32.0f);  // a pixel a texel
  int most = 0;
  for (int y = 0; y < edge.quad.height; ++y) {
    most = std::max(most, edge.at(edge.quad.width / 2, y));
  }
  CHECK(most > 230);
}

TEST_CASE("a letter's edge is the same whatever the size its face is baked at") {
  Drawn small(16, 16);
  small.fill(4, 0, 8, 16);
  Drawn large(64, 64);
  large.fill(16, 0, 32, 64);
  small.glyph.x0 = small.glyph.y0 = 0.0f;
  small.glyph.x1 = small.glyph.y1 = 16.0f;
  large.glyph.x0 = large.glyph.y0 = 0.0f;
  large.glyph.x1 = large.glyph.y1 = 64.0f;
  const Edge a = edge_of(small, 32.0f);
  const Edge b = edge_of(large, 128.0f);
  REQUIRE(a.quad.width == b.quad.width);
  REQUIRE(a.quad.height == b.quad.height);
  int apart = 0;
  for (std::size_t i = 0; i < a.texels.size(); ++i) {
    apart = std::max(apart, std::abs(int{a.texels[i]} - int{b.texels[i]}));
  }
  CHECK(apart < 64);  // the small bitmap's own blur at the outline
}

TEST_CASE("an edge of nothing is empty") {
  std::vector<float> scratch;
  std::vector<unsigned char> out(7, 9);
  edge_raster(GlyphBitmap{}, EdgeQuad{}, 20.0f, scratch, out);
  CHECK(out.empty());
  Drawn blank(8, 8);
  const Edge edge = edge_of(blank, 20.0f);
  CHECK(std::all_of(edge.texels.begin(), edge.texels.end(), [](unsigned char c) { return c == 0; }));
}
