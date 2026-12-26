// SPDX-License-Identifier: MIT
// text.cpp: text layout from the glyph tables (text.h).
#include "grace/view/text.h"

#include <algorithm>

namespace grace::view {
namespace {

constexpr std::uint32_t kEllipsis = 0x2026;
constexpr std::uint32_t kReplacement = 0xFFFD;

std::uint32_t upper(std::uint32_t c) noexcept {
  if ((c >= 'a' && c <= 'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7)) {
    return c - 0x20;
  }
  return c;
}

// The size a role is drawn at, and the factor from its face's bake.
struct Sizing {
  float size = 0;
  float factor = 1;
  float tracking = 0;
  bool upper = false;
};

Sizing sizing(const Face& face, tokens::TypeRole role, float scale) noexcept {
  const tokens::Type& type = tokens::kTypes[static_cast<std::size_t>(role)];
  Sizing out;
  out.size = type.size * scale;
  out.factor = face.pixel_height > 0 ? out.size / face.pixel_height : 1.0f;
  out.tracking = type.tracking * out.size;
  out.upper = type.upper;
  return out;
}

const Glyph* glyph_for(const Face& face, std::uint32_t c) noexcept {
  const Glyph* glyph = face.find(c);
  return glyph != nullptr ? glyph : face.find(kReplacement);
}

// A run's glyphs one after the other: each with the room before it that its pair with the last needs (D493).
class Walk {
 public:
  Walk(const Face& face, const Sizing& sizing, std::string_view text) noexcept
      : face_(face), sizing_(sizing), text_(text) {
    read();
  }

  // The next glyph the face can draw, or null at the end; `room` is drawn before it.
  const Glyph* next(float& room) noexcept {
    while (there_) {
      const Glyph* glyph = glyph_for(face_, ahead_);
      const std::uint32_t point = ahead_;
      room = room_;
      read();
      if (glyph == nullptr) {
        continue;
      }
      room_ = 0;
      if (there_ && glyph->code_point == point) {
        const Pair* pair = face_.pair(*glyph, ahead_);
        if (pair != nullptr && pair->joined != 0 && sizing_.tracking <= 0) {
          if (const Glyph* joined = face_.find(pair->joined)) {
            glyph = joined;
            read();
            pair = there_ ? face_.pair(*glyph, ahead_) : nullptr;
          }
        }
        if (pair != nullptr) {
          room_ = std::max(0.0f, pair->room * sizing_.factor - sizing_.tracking);
        }
      }
      return glyph;
    }
    room = 0;
    return nullptr;
  }

  // The room `glyph` needs after the last one answered, in place of what follows it in the text.
  float room_before(const Glyph* last, const Glyph& glyph) const noexcept {
    const Pair* pair = last != nullptr ? face_.pair(*last, glyph.code_point) : nullptr;
    return pair != nullptr ? std::max(0.0f, pair->room * sizing_.factor - sizing_.tracking) : 0.0f;
  }

 private:
  void read() noexcept {
    there_ = at_ < text_.size();
    if (there_) {
      ahead_ = next_code_point(text_, at_);
      if (sizing_.upper) {
        ahead_ = upper(ahead_);
      }
    }
  }

  const Face& face_;
  const Sizing& sizing_;
  std::string_view text_;
  std::size_t at_ = 0;
  std::uint32_t ahead_ = 0;
  bool there_ = false;
  float room_ = 0;
};

}  // namespace

const Glyph* Face::find(std::uint32_t code_point) const noexcept {
  // The table is sorted and its runs are mostly unbroken (ASCII's always is): where the glyph sits at its offset from
  // the first, it is found at once, and only elsewhere by halving the table.
  if (!glyphs.empty() && code_point >= glyphs.front().code_point) {
    const std::size_t guess = code_point - glyphs.front().code_point;
    if (guess < glyphs.size() && glyphs[guess].code_point == code_point) {
      return &glyphs[guess];
    }
  }
  const auto it = std::lower_bound(glyphs.begin(), glyphs.end(), code_point,
                                   [](const Glyph& g, std::uint32_t c) { return g.code_point < c; });
  return it != glyphs.end() && it->code_point == code_point ? &*it : nullptr;
}

const Pair* Face::pair(const Glyph& first, std::uint32_t second) const noexcept {
  const auto i = static_cast<std::size_t>(&first - glyphs.data());
  if (i + 1 >= pairs_at.size()) {
    return nullptr;
  }
  const auto begin = pairs.begin() + pairs_at[i];
  const auto end = pairs.begin() + pairs_at[i + 1];
  if (begin == end) {
    return nullptr;
  }
  const auto it = std::lower_bound(begin, end, second, [](const Pair& p, std::uint32_t c) { return p.second < c; });
  return it != end && it->second == second ? &*it : nullptr;
}

std::vector<std::uint32_t> index_pairs(std::span<const Glyph> glyphs, std::span<const Pair> pairs) {
  std::vector<std::uint32_t> at;
  if (pairs.empty()) {
    return at;
  }
  at.reserve(glyphs.size() + 1);
  std::size_t next = 0;
  for (const Glyph& glyph : glyphs) {
    while (next < pairs.size() && pairs[next].first < glyph.code_point) {
      ++next;
    }
    at.push_back(static_cast<std::uint32_t>(next));
    while (next < pairs.size() && pairs[next].first == glyph.code_point) {
      ++next;
    }
  }
  at.push_back(static_cast<std::uint32_t>(next));
  return at;
}

std::uint32_t next_code_point(std::string_view text, std::size_t& at) noexcept {
  const auto c = static_cast<unsigned char>(text[at]);
  std::size_t extra = 0;
  std::uint32_t point = 0;
  if (c < 0x80) {
    ++at;
    return c;
  }
  if ((c & 0xE0u) == 0xC0u) {
    extra = 1;
    point = c & 0x1Fu;
  } else if ((c & 0xF0u) == 0xE0u) {
    extra = 2;
    point = c & 0x0Fu;
  } else if ((c & 0xF8u) == 0xF0u) {
    extra = 3;
    point = c & 0x07u;
  } else {
    ++at;
    return kReplacement;
  }
  if (text.size() - at <= extra) {
    at = text.size();
    return kReplacement;
  }
  for (std::size_t k = 1; k <= extra; ++k) {
    const auto next = static_cast<unsigned char>(text[at + k]);
    if ((next & 0xC0u) != 0x80u) {
      ++at;
      return kReplacement;
    }
    point = (point << 6) | (next & 0x3Fu);
  }
  at += extra + 1;
  return point;
}

float line_height(tokens::TypeRole role, float scale) noexcept {
  return tokens::kTypes[static_cast<std::size_t>(role)].line * scale;
}

float measure(const Fonts& fonts, tokens::TypeRole role, float scale, std::string_view text) noexcept {
  const Face* face = fonts.face(role);
  if (face == nullptr) {
    return 0;
  }
  const Sizing s = sizing(*face, role, scale);
  float width = 0;
  Walk walk(*face, s, text);
  float room = 0;
  while (const Glyph* glyph = walk.next(room)) {
    width += room + glyph->advance * s.factor + s.tracking;
  }
  return width > 0 ? width - s.tracking : 0;  // no tracking after the last glyph
}

float place_text(DisplayList& out, const Fonts& fonts, tokens::TypeRole role, float scale, std::string_view text, float x,
                 float y, float max_width, tokens::Colour colour, std::uint8_t alpha, std::uint16_t clip) {
  const Face* face = fonts.face(role);
  if (face == nullptr || text.empty()) {
    return 0;
  }
  const Sizing s = sizing(*face, role, scale);
  // The pen sits at the top of the line; the glyph quads are measured from it as the face was baked. A line taller than
  // the face's own (the token's leading) centres it.
  const float baked_line = (face->ascent - face->descent) * s.factor;
  const float top = y + std::max(0.0f, (line_height(role, scale) - baked_line) * 0.5f);
  // The blanks at a line's end take no room (a wrapped line keeps the one it broke at), nor does half a pixel of a
  // width its caller rounded (D380).
  const float whole = measure(fonts, role, scale, text.substr(0, text.find_last_not_of(' ') + 1));
  const bool fits = whole <= max_width + 0.5f;
  const Glyph* ellipsis = glyph_for(*face, kEllipsis);
  const float ellipsis_width = ellipsis != nullptr ? ellipsis->advance * s.factor : 0;
  Item item;
  item.shape = Shape::text;
  item.colour = colour;
  item.alpha = alpha;
  item.clip = clip;
  item.texture = face->texture;
  item.glyph_first = static_cast<std::uint32_t>(out.glyphs.size());
  float pen = x;
  const auto put = [&](const Glyph& g) {
    if (g.x1 > g.x0) {
      out.glyphs.push_back({pen + g.x0 * s.factor, top + g.y0 * s.factor, pen + g.x1 * s.factor, top + g.y1 * s.factor,
                            g.u0, g.v0, g.u1, g.v1});
    }
    pen += g.advance * s.factor + s.tracking;
  };
  Walk walk(*face, s, text);
  const Glyph* last = nullptr;
  float room = 0;
  while (const Glyph* glyph = walk.next(room)) {
    if (!fits && pen + room + glyph->advance * s.factor + ellipsis_width > x + max_width) {
      if (ellipsis != nullptr) {
        pen += walk.room_before(last, *ellipsis);
        put(*ellipsis);
      }
      break;
    }
    pen += room;
    put(*glyph);
    last = glyph;
  }
  item.glyph_count = static_cast<std::uint32_t>(out.glyphs.size()) - item.glyph_first;
  item.text_first = static_cast<std::uint32_t>(out.text.size());
  item.text_size = static_cast<std::uint32_t>(text.size());
  item.text_width = fits ? 0 : whole;
  out.text.append(text);
  item.rect = Rect{x, y, std::min(pen - x, max_width), line_height(role, scale)};
  if (item.glyph_count != 0) {
    out.items.push_back(item);
  }
  return item.rect.w;
}

}  // namespace grace::view
