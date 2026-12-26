// SPDX-License-Identifier: MIT
// glyph_pairs.cpp: the room two glyphs need beside each other (glyph_pairs.h, D493).
#include "grace/abi/glyph_pairs.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace grace::abi {
namespace {

constexpr int kFaint = 48;  // of 255: less coverage than this is no ink
constexpr std::uint32_t kJoinedFi = 0xFB01;
constexpr std::uint32_t kJoinedFl = 0xFB02;

enum class Kind { none, letter, sign };

constexpr bool within(std::uint32_t c, std::uint32_t first, std::uint32_t last) noexcept {
  return c >= first && c <= last;
}

constexpr Kind kind_of(std::uint32_t c) noexcept {
  if (within(c, '0', '9') || within(c, 'A', 'Z') || within(c, 'a', 'z')) {
    return Kind::letter;
  }
  if (within(c, 0x21, 0x7E)) {
    return Kind::sign;
  }
  if (c == 0xAA || c == 0xB5 || c == 0xBA || (within(c, 0xC0, 0x2AF) && c != 0xD7 && c != 0xF7) ||
      within(c, 0x370, 0x482) || within(c, 0x48A, 0x52F) || within(c, 0x1E00, 0x1FFF) || within(c, 0xFB00, 0xFB06)) {
    return Kind::letter;
  }
  if ((within(c, 0xA1, 0xBF) && c != 0xAD) || c == 0xD7 || c == 0xF7 || within(c, 0x2010, 0x2027) ||
      within(c, 0x2030, 0x205E) || within(c, 0x20A0, 0x20BF)) {
    return Kind::sign;
  }
  return Kind::none;
}

// A run of ink in a row, in pixels from the pen.
struct Run {
  float left;
  float right;
};

// A glyph's ink, row by row from `top`: its runs, and where the row's ink begins and ends.
struct Ink {
  std::uint32_t code_point = 0;
  Kind kind = Kind::none;
  float advance = 0.0f;
  int top = 0;
  std::vector<Run> runs;
  std::vector<std::uint32_t> rows;  // where each row's runs begin, and one past the last
  float left = std::numeric_limits<float>::max();
  float right = std::numeric_limits<float>::lowest();

  int height() const noexcept { return static_cast<int>(rows.size()) - 1; }
};

// The outline between two texels, where the coverage passes half of the ink's own beside it: a hairline that never
// covers a texel whole has its edges where a thick stroke has them. In texels past the centre of the inner one, one at
// most: of a faint stroke the outer texel, too faint to be ink, may be past the half itself.
float crossing(int inner, int outer, float half) noexcept {
  return inner > outer ? std::clamp((static_cast<float>(inner) - half) / static_cast<float>(inner - outer), 0.0f, 1.0f)
                       : 0.0f;
}

Ink ink_of(const PairGlyph& glyph, Kind kind) {
  Ink ink;
  ink.code_point = glyph.code_point;
  ink.kind = kind;
  ink.advance = glyph.advance;
  const GlyphBitmap& map = glyph.bitmap;
  ink.top = static_cast<int>(std::lround(map.y0));
  ink.rows.reserve(static_cast<std::size_t>(map.height) + 1);
  ink.rows.push_back(0);
  const float texel = (map.x1 - map.x0) / static_cast<float>(map.width);
  for (int y = 0; y < map.height; ++y) {
    const unsigned char* row = map.coverage + static_cast<std::ptrdiff_t>(y) * map.pitch;
    const auto at = [&](int x) {
      return x >= 0 && x < map.width ? int{row[static_cast<std::ptrdiff_t>(x) * map.step]} : 0;
    };
    for (int x = 0; x < map.width;) {
      if (at(x) < kFaint) {
        ++x;
        continue;
      }
      int end = x;
      while (end < map.width && at(end) >= kFaint) {
        ++end;
      }
      int near = 0;  // the ink's own coverage at each side, within the blur of an outline
      int far = 0;
      for (int k = 0; k < 4 && x + k < end; ++k) {
        near = std::max(near, at(x + k));
        far = std::max(far, at(end - 1 - k));
      }
      int first = x;
      while (first + 1 < end && at(first) * 2 < near) {
        ++first;
      }
      int last = end - 1;
      while (last > first && at(last) * 2 < far) {
        --last;
      }
      const float left = static_cast<float>(first) + 0.5f -
                         crossing(at(first), at(first - 1), static_cast<float>(near) * 0.5f);
      const float right = static_cast<float>(last) + 0.5f +
                          crossing(at(last), at(last + 1), static_cast<float>(far) * 0.5f);
      const Run run{map.x0 + left * texel, map.x0 + std::max(left, right) * texel};
      ink.runs.push_back(run);
      ink.left = std::min(ink.left, run.left);
      ink.right = std::max(ink.right, run.right);
      x = end;
    }
    ink.rows.push_back(static_cast<std::uint32_t>(ink.runs.size()));
  }
  return ink;
}

// Calls `visit(a's row, b's row, reach)` for the rows of both that have ink and lie less than `apart` px from each
// other: `reach` is how near they may then come across.
template <class Visit>
void near_rows(const Ink& a, const Ink& b, float apart, Visit&& visit) {
  const int most = static_cast<int>(std::ceil(apart));
  for (int row = 0; row < a.height(); ++row) {
    if (a.rows[static_cast<std::size_t>(row)] == a.rows[static_cast<std::size_t>(row) + 1]) {
      continue;
    }
    for (int off = -most; off <= most; ++off) {
      const int other = a.top + row + off - b.top;
      const auto down = static_cast<float>(off);
      if (other < 0 || other >= b.height() || (off != 0 && down * down >= apart * apart) ||
          b.rows[static_cast<std::size_t>(other)] == b.rows[static_cast<std::size_t>(other) + 1]) {
        continue;
      }
      visit(static_cast<std::size_t>(row), static_cast<std::size_t>(other),
            std::sqrt(std::max(0.0f, apart * apart - down * down)));
    }
  }
}

// Whether the ink of `b`, its pen after `a`, comes nearer than `apart` to that of `a`: a tail that runs under its
// neighbour without coming near it does not.
bool touches(const Ink& a, const Ink& b, float apart) {
  bool found = false;
  near_rows(a, b, apart, [&](std::size_t row, std::size_t other, float reach) {
    for (std::uint32_t i = a.rows[row]; i < a.rows[row + 1] && !found; ++i) {
      for (std::uint32_t j = b.rows[other]; j < b.rows[other + 1] && !found; ++j) {
        const Run& one = a.runs[i];
        const Run& other_one = b.runs[j];
        found = one.left - reach < other_one.right + a.advance && other_one.left + a.advance < one.right + reach;
      }
    }
  });
  return found;
}

// The room after which all of `b`'s ink stands `apart` to the right of `a`'s in every row they share.
float room_for(const Ink& a, const Ink& b, float apart) {
  float room = 0.0f;
  near_rows(a, b, apart, [&](std::size_t row, std::size_t other, float reach) {
    room = std::max(room, a.runs[a.rows[row + 1] - 1].right + reach - (b.runs[b.rows[other]].left + a.advance));
  });
  return room;
}

}  // namespace

std::vector<GraceUiPair> glyph_pairs(std::span<const PairGlyph> glyphs, float pixel_height) {
  std::vector<GraceUiPair> pairs;
  if (!(pixel_height > 0.0f)) {
    return pairs;
  }
  std::vector<Ink> inks;
  bool has_fi = false;
  bool has_fl = false;
  for (const PairGlyph& glyph : glyphs) {
    const Kind kind = kind_of(glyph.code_point);
    const GlyphBitmap& map = glyph.bitmap;
    if (kind == Kind::none || map.coverage == nullptr || map.width <= 0 || map.height <= 0 || !(map.x1 > map.x0) ||
        !std::isfinite(glyph.advance) || !(std::fabs(map.y0) < 4096.0f)) {
      continue;
    }
    Ink ink = ink_of(glyph, kind);
    if (ink.runs.empty()) {
      continue;
    }
    has_fi = has_fi || glyph.code_point == kJoinedFi;
    has_fl = has_fl || glyph.code_point == kJoinedFl;
    inks.push_back(std::move(ink));
  }
  if (std::all_of(inks.begin(), inks.end(),
                  [&](const Ink& ink) { return std::fabs(ink.advance - inks[0].advance) < 0.01f; })) {
    return pairs;  // a face of one width: its columns stand under each other
  }
  // The glyphs by how far they reach to the left of their pen, farthest first: past the first that does not reach a
  // neighbour none does, so of a face's many pairs only the few that may touch are looked at.
  std::vector<std::uint32_t> by_left(inks.size());
  for (std::uint32_t i = 0; i < by_left.size(); ++i) {
    by_left[i] = i;
  }
  std::stable_sort(by_left.begin(), by_left.end(),
                   [&](std::uint32_t a, std::uint32_t b) { return inks[a].left < inks[b].left; });
  int small_letters = 0;  // of a to z beside a to z
  for (const Ink& a : inks) {
    for (const std::uint32_t second : by_left) {
      const Ink& b = inks[second];
      if (b.left + a.advance >= a.right + kTouchSigns * pixel_height || pairs.size() >= kPairsMax) {
        break;
      }
      const bool letters = a.kind == Kind::letter && b.kind == Kind::letter;
      if ((a.code_point == b.code_point && a.kind == Kind::sign) ||
          !touches(a, b, (letters ? kTouchLetters : kTouchSigns) * pixel_height)) {
        continue;
      }
      const float room = room_for(a, b, (letters ? kClearLetters : kClearSigns) * pixel_height);
      if (!(room > 0.0f)) {
        continue;
      }
      pairs.push_back(GraceUiPair{a.code_point, b.code_point, room, 0});
      small_letters += within(a.code_point, 'a', 'z') && within(b.code_point, 'a', 'z') ? 1 : 0;
    }
  }
  if (small_letters > 26 * 26 / 4) {
    // A written hand's letters are joined: they are meant to touch.
    std::erase_if(pairs, [](const GraceUiPair& pair) {
      return kind_of(pair.first) == Kind::letter && kind_of(pair.second) == Kind::letter;
    });
  }
  // Where the f reaches into either, both are joined: one of them alone, at one size and not at the next, would show.
  const auto find = [&](std::uint32_t second) {
    return std::find_if(pairs.begin(), pairs.end(),
                        [&](const GraceUiPair& pair) { return pair.first == 'f' && pair.second == second; });
  };
  if (find('i') != pairs.end() || find('l') != pairs.end()) {
    const auto join = [&](std::uint32_t second, std::uint32_t joined) {
      if (const auto it = find(second); it != pairs.end()) {
        it->joined = joined;
      } else {
        pairs.push_back(GraceUiPair{'f', second, 0.0f, joined});
      }
    };
    if (has_fi) {
      join('i', kJoinedFi);
    }
    if (has_fl) {
      join('l', kJoinedFl);
    }
  }
  std::sort(pairs.begin(), pairs.end(), [](const GraceUiPair& a, const GraceUiPair& b) {
    return a.first != b.first ? a.first < b.first : a.second < b.second;
  });
  return pairs;
}

}  // namespace grace::abi
