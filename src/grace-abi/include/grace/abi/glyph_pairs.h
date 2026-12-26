// SPDX-License-Identifier: MIT
// glyph_pairs.h: the room two glyphs need beside each other (D493, GraceUiPair), pure. Dear ImGui sets text by its
// glyphs' advances alone. A serif's f reaches past its own, so that "f!" and "f)" ran into each other; the font's own
// rules for such pairs are read by nobody here. The room is measured instead, from the glyphs' bitmaps as the atlas has
// them: where the ink of two neighbours touches or crosses, the second stands off until it is clear.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "grace/abi/face_edge.h"
#include "graceui.h"

namespace grace::abi {

// Of the face's pixel height. Two letters, two figures or one of each: set apart where their ink comes nearer than
// kTouchLetters, to kClearLetters. A sign and its neighbour: the same, with more room, as fonts give a sign.
inline constexpr float kTouchLetters = 0.01f;
inline constexpr float kClearLetters = 0.02f;
inline constexpr float kTouchSigns = 0.02f;
inline constexpr float kClearSigns = 0.045f;
inline constexpr std::size_t kPairsMax = 16384;  // a face's: far more than any text face has

// A glyph of a face, its advance and quad in pixels at the face's height. Only these take part: letters of the Latin,
// Greek and Cyrillic blocks, figures and the signs between and after them, each with something to draw.
struct PairGlyph {
  std::uint32_t code_point = 0;
  float advance = 0.0f;
  GlyphBitmap bitmap;
};

// The pairs of `glyphs` (sorted by code point) that need room, sorted by their first and then their second. Two of one
// sign are left as they are ("__" is a line), and so are the letters of a face whose letters are joined by design, and
// all of a face of one width. Where the f reaches into an i or an l, both pairs name the font's own joined letter, if
// `glyphs` has it, even the one that needs no room. May throw std::bad_alloc.
std::vector<GraceUiPair> glyph_pairs(std::span<const PairGlyph> glyphs, float pixel_height);

}  // namespace grace::abi
