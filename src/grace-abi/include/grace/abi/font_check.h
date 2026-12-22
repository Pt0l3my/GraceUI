// font_check.h: the deep check of a font file before stb_truetype reads it (0.2.108, D329). stb_truetype, which Dear
// ImGui bakes the shared atlas with, trusts the file it is given: it reads a table's fields without its size, a glyph's
// points without its end, a glyph id from the character map without the font's count of glyphs, and follows a
// composite glyph's parts without a limit. A mod's face (register_face) and GraceUI's own faces in its fonts folder are
// checked here first, on GraceUI's own copy, for everything of the file stb_truetype will read: each read within the
// file and within its table, as stb_truetype makes it, so that no font that passes can make it read outside the file,
// recurse without end, assert, or ask Dear ImGui for an atlas rectangle out of all proportion. Pure, no Win32: the
// unit tests check it on crafted fonts and on GraceUI's own, and grace_font_fuzz runs stb_truetype itself under
// AddressSanitizer on every input the check passes (test only: GraceUI's own code never includes stb_truetype).
#pragma once

#include <cstdint>
#include <vector>

namespace grace::abi {

inline constexpr std::uint32_t kGlyphVerticesMax = 8192;  // EST: stb_truetype's vertices for one glyph, parts included
inline constexpr std::uint32_t kGlyphDepthMax = 8;        // EST: a composite glyph's parts within parts
inline constexpr std::int32_t kGlyphBoxLines = 4;         // EST: a glyph's box at most 4 line heights wide and high
inline constexpr std::int32_t kGlyphReachLines = 8;       // EST: every point within 8 line heights of the origin

// Why stb_truetype cannot be given the font file `data` (a short phrase for the log and the refusal), or nullptr when
// it can: TrueType outlines (glyf and loca; a 'CFF ' face is refused), the tables it reads (head, hhea, hmtx, maxp,
// cmap) long enough for their fields, every glyph's points, flags and parts within the glyph, no composite glyph within
// itself or nested deeper than kGlyphDepthMax, every glyph id the character map can give within the font, and every
// glyph's box and points within the bounds above. It allocates a table of the font's glyphs (out of memory: refused).
const char* font_fault(const unsigned char* data, std::uint64_t length) noexcept;

// The shared atlas's cells a face's glyphs take at `pixel_height`, for face_area: each code point in `ranges` (Dear
// ImGui's form: pairs, then 0; nullptr for default_ranges()) that the font maps to a glyph, as stb_truetype maps it,
// counts its glyph's box in cells of face_area's (2 px + 2) by (px + 2), and at least one. Only for a font that
// font_fault passed.
std::uint64_t face_cells(const unsigned char* data, std::uint64_t length, const std::uint32_t* ranges,
                         float pixel_height) noexcept;

// A face's widths, for a tool that lays text out without Dear ImGui (grace-dev, D380): each code point in `ranges` (as
// face_cells takes them) that the font maps to a glyph, with its advance at a pixel height of 1, as Dear ImGui scales
// it (its line, hhea's ascent less its descent, 1 px high), and whether it draws anything; `ascent` the line's part above
// the baseline. In the ranges' order; empty for a font that font_fault refuses.
struct FaceWidth {
  std::uint32_t code_point = 0;
  float advance = 0;
  bool drawn = false;
};
std::vector<FaceWidth> face_widths(const unsigned char* data, std::uint64_t length, const std::uint32_t* ranges,
                                   float& ascent);

}  // namespace grace::abi
