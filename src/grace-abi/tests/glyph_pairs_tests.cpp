// SPDX-License-Identifier: MIT
// The room two glyphs need beside each other (glyph_pairs.h, D493): who gets it, how much, and who is left alone.
#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <deque>
#include <vector>

#include "grace/abi/glyph_pairs.h"

using grace::abi::glyph_pairs;
using grace::abi::kClearLetters;
using grace::abi::kClearSigns;
using grace::abi::PairGlyph;

namespace {

constexpr float kSize = 100.0f;  // of the face: a pixel is a hundredth of it

// A face drawn in boxes: each glyph's bitmap is sampled twice across, as the atlas holds one.
struct Boxes {
  struct Box {
    int x0, y0, x1, y1;  // in pixels from the pen
  };
  std::deque<std::vector<unsigned char>> pixels;
  std::vector<PairGlyph> glyphs;

  void add(std::uint32_t code_point, float advance, std::initializer_list<Box> boxes, unsigned char coverage = 255) {
    PairGlyph glyph;
    glyph.code_point = code_point;
    glyph.advance = advance;
    int x0 = 1000, y0 = 1000, x1 = -1000, y1 = -1000;
    for (const Box& box : boxes) {
      x0 = std::min(x0, box.x0);
      y0 = std::min(y0, box.y0);
      x1 = std::max(x1, box.x1);
      y1 = std::max(y1, box.y1);
    }
    if (boxes.size() != 0) {
      const int width = (x1 - x0) * 2;
      std::vector<unsigned char>& map = pixels.emplace_back(static_cast<std::size_t>(width * (y1 - y0) * 4), 0);
      for (const Box& box : boxes) {
        for (int y = box.y0 - y0; y < box.y1 - y0; ++y) {
          for (int x = (box.x0 - x0) * 2; x < (box.x1 - x0) * 2; ++x) {
            map[static_cast<std::size_t>((y * width + x) * 4 + 3)] = coverage;
          }
        }
      }
      glyph.bitmap.coverage = map.data() + 3;
      glyph.bitmap.width = width;
      glyph.bitmap.height = y1 - y0;
      glyph.bitmap.step = 4;
      glyph.bitmap.pitch = width * 4;
      glyph.bitmap.x0 = static_cast<float>(x0);
      glyph.bitmap.y0 = static_cast<float>(y0);
      glyph.bitmap.x1 = static_cast<float>(x1);
      glyph.bitmap.y1 = static_cast<float>(y1);
    }
    glyphs.push_back(glyph);
  }
  std::vector<GraceUiPair> pairs() {
    std::sort(glyphs.begin(), glyphs.end(),
              [](const PairGlyph& a, const PairGlyph& b) { return a.code_point < b.code_point; });
    return glyph_pairs(glyphs, kSize);
  }
};

const GraceUiPair* pair_in(const std::vector<GraceUiPair>& pairs, std::uint32_t first, std::uint32_t second) {
  const auto it = std::find_if(pairs.begin(), pairs.end(),
                               [&](const GraceUiPair& p) { return p.first == first && p.second == second; });
  return it != pairs.end() ? &*it : nullptr;
}

// An f whose stem is 10 wide and whose hook, at the top, reaches 15 past its advance of 20; and others beside it.
Boxes serif() {
  Boxes face;
  face.add('f', 20, {{5, 20, 15, 80}, {5, 10, 35, 20}});
  face.add('!', 20, {{8, 10, 12, 80}});
  face.add('a', 40, {{4, 40, 36, 80}});
  face.add('l', 20, {{4, 10, 14, 80}});
  face.add('i', 20, {{4, 14, 14, 24}, {4, 40, 14, 80}});
  face.add('.', 15, {{5, 72, 11, 80}});
  face.add(' ', 20, {});
  return face;
}

}  // namespace

TEST_CASE("the room after a letter that reaches into its neighbour, and none where they stand clear") {
  Boxes face = serif();
  const std::vector<GraceUiPair> pairs = face.pairs();
  // The hook ends at 35; the sign's ink begins at 20 + 8. 7 to stand beside each other, and a sign's 4.5 between.
  const GraceUiPair* sign = pair_in(pairs, 'f', '!');
  REQUIRE(sign != nullptr);
  CHECK(sign->room == doctest::Approx(7.0f + kClearSigns * kSize).epsilon(0.02));
  CHECK(sign->joined == 0);
  const GraceUiPair* letter = pair_in(pairs, 'f', 'l');
  REQUIRE(letter != nullptr);
  CHECK(letter->room == doctest::Approx(11.0f + kClearLetters * kSize).epsilon(0.02));
  CHECK(letter->joined == 0);  // the face has no joined letter
  CHECK(pair_in(pairs, 'f', 'f') != nullptr);
  // The hook passes over what is lower, and no other pair comes near.
  for (const std::uint32_t second : {std::uint32_t{'a'}, std::uint32_t{'.'}, std::uint32_t{' '}}) {
    CHECK(pair_in(pairs, 'f', second) == nullptr);
  }
  for (const GraceUiPair& pair : pairs) {
    CHECK(pair.first == 'f');
    CHECK(pair.room > 0.0f);
  }
  CHECK(std::is_sorted(pairs.begin(), pairs.end(), [](const GraceUiPair& a, const GraceUiPair& b) {
    return a.first != b.first ? a.first < b.first : a.second < b.second;
  }));
}

TEST_CASE("fi and fl name the font's own joined letters, where the face has them") {
  Boxes face = serif();
  face.add(0xFB01, 40, {{5, 10, 36, 80}});
  face.add(0xFB02, 40, {{5, 10, 36, 80}});
  const std::vector<GraceUiPair> pairs = face.pairs();
  const GraceUiPair* fi = pair_in(pairs, 'f', 'i');
  const GraceUiPair* fl = pair_in(pairs, 'f', 'l');
  REQUIRE(fi != nullptr);
  REQUIRE(fl != nullptr);
  CHECK(fi->joined == 0xFB01);
  CHECK(fl->joined == 0xFB02);
  CHECK(fl->room > 0.0f);  // for text with tracking, which joins none
  CHECK(pair_in(pairs, 'f', '!')->joined == 0);
}

TEST_CASE("fi is joined where fl is, though the i stands clear of the f: at every size the same") {
  Boxes face = serif();
  std::erase_if(face.glyphs, [](const PairGlyph& glyph) { return glyph.code_point == 'i'; });
  face.add('i', 20, {{4, 40, 14, 80}});  // no dot under the hook
  CHECK(pair_in(face.pairs(), 'f', 'i') == nullptr);
  face.add(0xFB01, 40, {{5, 10, 36, 80}});
  const std::vector<GraceUiPair> pairs = face.pairs();
  const GraceUiPair* fi = pair_in(pairs, 'f', 'i');
  REQUIRE(fi != nullptr);
  CHECK(fi->joined == 0xFB01);
  CHECK(fi->room == 0.0f);
  CHECK(pair_in(pairs, 'f', 'l')->joined == 0);  // the face has no joined fl
}

TEST_CASE("a face of one width keeps its columns") {
  Boxes face = serif();
  for (PairGlyph& glyph : face.glyphs) {
    glyph.advance = 20;
  }
  CHECK(face.pairs().empty());
}

TEST_CASE("a tail that runs under its neighbour needs nothing until it comes near it") {
  Boxes face;
  face.add('Q', 50, {{4, 10, 46, 80}, {30, 88, 90, 92}});  // its tail reaches 40 past its advance
  face.add('u', 40, {{4, 40, 36, 80}});                     // 8 above the tail
  face.add(',', 15, {{4, 72, 10, 90}});                     // into it
  face.add('g', 40, {{4, 40, 36, 100}});
  const std::vector<GraceUiPair> pairs = face.pairs();
  CHECK(pair_in(pairs, 'Q', 'u') == nullptr);
  REQUIRE(pair_in(pairs, 'Q', ',') != nullptr);
  CHECK(pair_in(pairs, 'Q', ',')->room == doctest::Approx(36.0f + kClearSigns * kSize).epsilon(0.02));
  REQUIRE(pair_in(pairs, 'Q', 'g') != nullptr);
}

TEST_CASE("a sign beside itself is left as it is, and so are characters that are no letter, figure or sign") {
  Boxes face;
  face.add('_', 50, {{0, 85, 50, 88}});
  face.add(0x2014, 50, {{0, 50, 50, 54}});   // a dash: a line of them has no gaps
  face.add(0x0301, 0, {{-20, 5, -10, 15}});  // a combining accent sits on the letter before it
  face.add(0x2192, 50, {{0, 50, 50, 54}});   // an arrow
  face.add('a', 40, {{0, 5, 40, 80}});
  const std::vector<GraceUiPair> pairs = face.pairs();
  CHECK(pair_in(pairs, '_', '_') == nullptr);
  CHECK(pair_in(pairs, 0x2014, 0x2014) == nullptr);
  CHECK(pair_in(pairs, 0x2014, 'a') != nullptr);
  CHECK(pair_in(pairs, 'a', 'a') != nullptr);
  for (const GraceUiPair& pair : pairs) {
    CHECK(pair.first != 0x0301);
    CHECK(pair.second != 0x0301);
    CHECK(pair.first != 0x2192);
    CHECK(pair.second != 0x2192);
  }
}

TEST_CASE("a written hand's letters stay joined, and its signs still stand clear") {
  Boxes face;
  for (std::uint32_t c = 'a'; c <= 'z'; ++c) {
    face.add(c, c == 'm' ? 60 : 40, {{0, 40, c == 'm' ? 62 : 42, 80}});
  }
  face.add('!', 20, {{0, 10, 8, 80}});
  const std::vector<GraceUiPair> pairs = face.pairs();
  CHECK(pairs.size() == 26);  // each letter before the sign; the sign's own advance is clear of what follows it
  CHECK(std::none_of(pairs.begin(), pairs.end(),
                     [](const GraceUiPair& p) { return p.first != '!' && p.second != '!'; }));
}

TEST_CASE("a hairline half in a texel has the outline a full stroke has") {
  Boxes full;
  full.add('f', 20, {{5, 10, 35, 20}});
  full.add('!', 21, {{8, 10, 12, 80}});
  Boxes thin;
  thin.add('f', 20, {{5, 10, 35, 20}}, 110);
  thin.add('!', 21, {{8, 10, 12, 80}}, 110);
  const std::vector<GraceUiPair> a = full.pairs();
  const std::vector<GraceUiPair> b = thin.pairs();
  REQUIRE(a.size() == 2);  // the f before itself and before the sign
  REQUIRE(b.size() == 2);
  CHECK(a[0].room == doctest::Approx(b[0].room).epsilon(0.02));
  CHECK(a[1].room == doctest::Approx(b[1].room).epsilon(0.02));
}

TEST_CASE("a stroke that fades slowly past what counts as ink ends where its ink does, not far beyond") {
  Boxes face;
  face.add('g', 30, {{4, 10, 24, 80}});
  face.add('!', 20, {{8, 10, 12, 80}});
  // The g's right edge falls 60, 48, 47, 46: ink ends at 48, and the next texel is nearly as strong.
  for (std::size_t y = 0; y < 70; ++y) {
    for (std::size_t x = 0; x < 40; ++x) {
      constexpr unsigned char kFall[] = {60, 48, 47, 46};
      face.pixels[0][(y * 40 + x) * 4 + 3] = x < 36 ? static_cast<unsigned char>(60) : kFall[x - 36];
    }
  }
  CHECK(face.pairs().empty());
}

TEST_CASE("nothing to measure, nothing answered") {
  CHECK(glyph_pairs({}, 20.0f).empty());
  Boxes face = serif();
  CHECK(glyph_pairs(face.glyphs, 0.0f).empty());
  face.glyphs[0].bitmap = {};
  CHECK(pair_in(face.pairs(), 'f', '!') == nullptr);
}
