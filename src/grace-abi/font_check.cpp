// font_check.cpp: the deep check of a font file before stb_truetype reads it (font_check.h). Each step mirrors what
// stb_truetype 1.26 (Dear ImGui 1.93.0's imstb_truetype.h, pinned in cmake/imgui_pins.cmake) reads and how: the
// function it mirrors is named beside it.
#include "grace/abi/font_check.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "grace/abi/registry.h"

namespace grace::abi {
namespace {

constexpr std::uint32_t tag(const char (&name)[5]) noexcept {
  return (std::uint32_t{static_cast<unsigned char>(name[0])} << 24) |
         (std::uint32_t{static_cast<unsigned char>(name[1])} << 16) |
         (std::uint32_t{static_cast<unsigned char>(name[2])} << 8) | static_cast<unsigned char>(name[3]);
}

constexpr const char* kMapOutside = "a character map that reads outside its table";
constexpr const char* kMapGlyph = "a character map that gives a glyph the font does not have";
constexpr const char* kPastEnd = "a glyph whose points or parts run past its end";
constexpr const char* kTooMany = "a glyph of more points than GraceUI takes";
constexpr double kCoordinateMax = 32000.0;  // below int16's 32767, with room for float's rounding in stb_truetype

// [at, end) within the file.
struct Span {
  std::uint64_t at = 0;
  std::uint64_t end = 0;
};

struct Font {
  const unsigned char* data = nullptr;
  std::uint64_t length = 0;
  Span cmap, head, hhea, hmtx, maxp, loca, glyf;
  std::uint64_t map = 0;  // the character map's subtable stb_truetype reads
  std::uint32_t glyphs = 0;
  bool long_loca = false;
  std::int64_t line = 0;  // hhea's ascent less its descent, in font units: stbtt_ScaleForPixelHeight's height

  bool in(const Span& span, std::uint64_t at, std::uint64_t size) const noexcept {
    return at >= span.at && at <= span.end && size <= span.end - at;
  }
  std::uint32_t u8(std::uint64_t at) const noexcept { return data[at]; }
  std::uint32_t u16(std::uint64_t at) const noexcept { return (std::uint32_t{data[at]} << 8) | data[at + 1]; }
  std::int32_t s16(std::uint64_t at) const noexcept { return static_cast<std::int16_t>(u16(at)); }
  std::uint32_t u32(std::uint64_t at) const noexcept { return (u16(at) << 16) | u16(at + 2); }
};

// stbtt__find_table: the first record of that name. valid_font has kept every record and table within the file.
bool find(const Font& font, std::uint32_t name, Span& out) noexcept {
  const std::uint32_t tables = font.u16(4);
  for (std::uint32_t i = 0; i < tables; ++i) {
    const std::uint64_t record = 12 + std::uint64_t{i} * 16;
    if (font.u32(record) == name) {
      out.at = font.u32(record + 8);
      out.end = out.at + font.u32(record + 12);
      return true;
    }
  }
  return false;
}

// Where glyph `id`'s data lies (stbtt__GetGlyfOffset), within the glyph table: load() has checked the offsets.
Span glyph_span(const Font& font, std::uint32_t id) noexcept {
  const std::uint64_t first = font.long_loca ? font.u32(font.loca.at + std::uint64_t{id} * 4)
                                             : std::uint64_t{font.u16(font.loca.at + std::uint64_t{id} * 2)} * 2;
  const std::uint64_t next = font.long_loca ? font.u32(font.loca.at + std::uint64_t{id} * 4 + 4)
                                            : std::uint64_t{font.u16(font.loca.at + std::uint64_t{id} * 2 + 2)} * 2;
  return Span{font.glyf.at + first, font.glyf.at + next};
}

// The tables and the fields stb_truetype reads of them (stbtt_InitFont, stbtt_GetFontVMetrics,
// stbtt_ScaleForPixelHeight, stbtt_GetGlyphHMetrics, stbtt__GetGlyfOffset), and the subtable it chooses.
const char* load(const unsigned char* data, std::uint64_t length, Font& font) noexcept {
  if (!valid_font(data, length)) {
    return "not a TrueType or OpenType font file";
  }
  font.data = data;
  font.length = length;
  if (font.u32(0) == tag("OTTO")) {
    return "PostScript outlines (an OpenType CFF face): GraceUI takes TrueType outlines";
  }
  if (!find(font, tag("glyf"), font.glyf) || !find(font, tag("loca"), font.loca)) {
    return "no TrueType outlines (glyf and loca)";
  }
  if (!find(font, tag("maxp"), font.maxp)) {
    return "no maxp table";
  }
  (void)find(font, tag("cmap"), font.cmap);  // valid_font has found these four
  (void)find(font, tag("head"), font.head);
  (void)find(font, tag("hhea"), font.hhea);
  (void)find(font, tag("hmtx"), font.hmtx);
  if (!font.in(font.head, font.head.at, 54)) {
    return "a head table too short";
  }
  const std::uint32_t units = font.u16(font.head.at + 18);
  const std::uint32_t loca_format = font.u16(font.head.at + 50);
  if (units < 16 || units > 16384 || loca_format > 1) {
    return "a head table out of range (its units per em or its loca format)";
  }
  font.long_loca = loca_format == 1;
  if (!font.in(font.maxp, font.maxp.at, 6) || font.u16(font.maxp.at + 4) == 0) {
    return "a maxp table too short, or no glyphs";
  }
  font.glyphs = font.u16(font.maxp.at + 4);
  if (!font.in(font.hhea, font.hhea.at, 36)) {
    return "an hhea table too short";
  }
  font.line = std::int64_t{font.s16(font.hhea.at + 4)} - font.s16(font.hhea.at + 6);
  if (font.line < 1) {
    return "no line height (hhea's ascent at or below its descent)";
  }
  const std::uint32_t long_metrics = font.u16(font.hhea.at + 34);
  const std::uint64_t short_metrics = font.glyphs > long_metrics ? font.glyphs - long_metrics : 0;
  if (long_metrics == 0 || !font.in(font.hmtx, font.hmtx.at, std::uint64_t{long_metrics} * 4 + short_metrics * 2)) {
    return "an hmtx table shorter than its glyphs' metrics";
  }
  const std::uint64_t entry = font.long_loca ? 4 : 2;
  if (!font.in(font.loca, font.loca.at, (std::uint64_t{font.glyphs} + 1) * entry)) {
    return "a loca table shorter than its glyphs";
  }
  std::uint64_t previous = 0;
  for (std::uint32_t id = 0; id < font.glyphs; ++id) {
    const Span span = glyph_span(font, id);
    if (span.at < font.glyf.at + previous || span.end < span.at || span.end > font.glyf.end) {
      return "a loca table whose glyphs are out of order or outside the glyph table";
    }
    previous = span.end - font.glyf.at;
  }
  // stbtt_InitFont's subtable: the last record for platform 0, or for platform 3 with encoding 1 or 10.
  if (!font.in(font.cmap, font.cmap.at, 4)) {
    return kMapOutside;
  }
  const std::uint32_t records = font.u16(font.cmap.at + 2);
  if (!font.in(font.cmap, font.cmap.at + 4, std::uint64_t{records} * 8)) {
    return kMapOutside;
  }
  for (std::uint32_t i = 0; i < records; ++i) {
    const std::uint64_t record = font.cmap.at + 4 + std::uint64_t{i} * 8;
    const std::uint32_t platform = font.u16(record);
    const std::uint32_t encoding = font.u16(record + 2);
    if (platform == 0 || (platform == 3 && (encoding == 1 || encoding == 10))) {
      font.map = font.cmap.at + font.u32(record + 4);
    }
  }
  if (font.map == 0) {
    return "no Unicode character map";
  }
  if (!font.in(font.cmap, font.map, 2)) {
    return kMapOutside;
  }
  return nullptr;
}

// One 16-bit read of the character map, within its table.
bool map_u16(const Font& font, std::uint64_t at, std::uint32_t& value) noexcept {
  if (!font.in(font.cmap, at, 2)) {
    return false;
  }
  value = font.u16(at);
  return true;
}

// stbtt_FindGlyphIndex for format 4, read by read() so that the check can bound every read it makes.
template <class Read>
bool format4_glyph(const Font& font, std::uint32_t c, std::uint32_t& glyph, Read read) noexcept {
  const std::uint64_t at = font.map;
  const std::uint32_t segments = font.u16(at + 6) >> 1;
  std::uint32_t range = (font.u16(at + 8) >> 1) & 0xFFFFu;
  const std::uint32_t selector = font.u16(at + 10);
  const std::uint32_t shift = font.u16(at + 12) >> 1;
  const std::uint64_t ends = at + 14;
  glyph = 0;
  if (c > 0xFFFF) {
    return true;
  }
  std::uint64_t search = ends;
  std::uint32_t value = 0;
  if (!read(search + std::uint64_t{shift} * 2, value)) {
    return false;
  }
  if (c >= value) {
    search += std::uint64_t{shift} * 2;
  }
  search -= 2;
  for (std::uint32_t left = selector; left != 0; --left) {
    range >>= 1;
    if (!read(search + std::uint64_t{range} * 2, value)) {
      return false;
    }
    if (c > value) {
      search += std::uint64_t{range} * 2;
    }
  }
  search += 2;
  const std::uint32_t item = static_cast<std::uint16_t>((search - ends) >> 1);
  std::uint32_t start = 0;
  std::uint32_t last = 0;
  if (!read(at + 14 + std::uint64_t{segments} * 2 + 2 + std::uint64_t{item} * 2, start) ||
      !read(ends + std::uint64_t{item} * 2, last)) {
    return false;
  }
  if (c < start || c > last) {
    return true;
  }
  std::uint32_t offset = 0;
  if (!read(at + 14 + std::uint64_t{segments} * 6 + 2 + std::uint64_t{item} * 2, offset)) {
    return false;
  }
  if (offset == 0) {
    std::uint32_t delta = 0;
    if (!read(at + 14 + std::uint64_t{segments} * 4 + 2 + std::uint64_t{item} * 2, delta)) {
      return false;
    }
    glyph = static_cast<std::uint16_t>(static_cast<std::int32_t>(c) + static_cast<std::int16_t>(delta));
    return true;
  }
  // stb_truetype adds no delta to a glyph from the array (the format's own rule would), and so neither does this.
  return read(offset + std::uint64_t{c - start} * 2 + at + 14 + std::uint64_t{segments} * 6 + 2 +
                  std::uint64_t{item} * 2,
              glyph);
}

// A format 4 map as the format defines it: its search fields those of its segment count, its arrays within its table
// and its segments' ends rising to 0xFFFF. stb_truetype's search then answers each code point from the first segment
// that ends at or after it, so that each segment is checked once for the code points it answers, without the search
// (which check_map runs for every code point of any other map). True when the map is of that form, with `fault` its
// answer.
bool standard_format4(const Font& font, const char*& fault) noexcept {
  const std::uint64_t at = font.map;
  const std::uint32_t segments = font.u16(at + 6) / 2;
  if (segments == 0 || font.u16(at + 6) % 2 != 0 || !font.in(font.cmap, at, 16 + std::uint64_t{segments} * 8)) {
    return false;
  }
  std::uint32_t power = 1;
  std::uint32_t selector = 0;
  while (power * 2 <= segments) {
    power *= 2;
    ++selector;
  }
  if (font.u16(at + 8) != 2 * power || font.u16(at + 10) != selector || font.u16(at + 12) != 2 * (segments - power)) {
    return false;
  }
  const std::uint64_t ends = at + 14;
  const std::uint64_t starts = ends + std::uint64_t{segments} * 2 + 2;
  const std::uint64_t deltas = starts + std::uint64_t{segments} * 2;
  const std::uint64_t offsets = deltas + std::uint64_t{segments} * 2;
  for (std::uint32_t i = 1; i < segments; ++i) {
    if (font.u16(ends + std::uint64_t{i} * 2) <= font.u16(ends + std::uint64_t{i - 1} * 2)) {
      return false;
    }
  }
  if (font.u16(ends + std::uint64_t{segments - 1} * 2) != 0xFFFF) {
    return false;  // a code point past the last segment would be answered from the words after the arrays
  }
  fault = nullptr;
  std::int64_t previous_end = -1;
  for (std::uint32_t i = 0; i < segments && fault == nullptr; ++i) {
    const std::int64_t end = font.u16(ends + std::uint64_t{i} * 2);
    const std::int64_t start = font.u16(starts + std::uint64_t{i} * 2);
    const std::int64_t first = std::max(start, previous_end + 1);  // the code points this segment answers
    previous_end = end;
    if (first > end) {
      continue;
    }
    const std::uint32_t offset = font.u16(offsets + std::uint64_t{i} * 2);
    if (offset == 0) {  // a run of glyphs, (c + delta) mod 65536: within the font unless it wraps or ends past it
      const std::int64_t lowest = (first + font.s16(deltas + std::uint64_t{i} * 2)) & 0xFFFF;
      if (lowest + (end - first) >= font.glyphs) {
        fault = kMapGlyph;
      }
      continue;
    }
    for (std::int64_t c = first; c <= end; ++c) {
      std::uint32_t glyph = 0;
      if (!map_u16(font, offsets + std::uint64_t{i} * 2 + offset + static_cast<std::uint64_t>(c - start) * 2, glyph)) {
        fault = kMapOutside;
        break;
      }
      if (glyph >= font.glyphs) {
        fault = kMapGlyph;
        break;
      }
    }
  }
  return true;
}

// Every glyph id the character map can give stb_truetype is one of the font's, and every read it makes for any code
// point lies within the map's table (stbtt_FindGlyphIndex, formats 0, 4, 6, 12 and 13; it asserts on any other).
const char* check_map(const Font& font) noexcept {
  const std::uint64_t at = font.map;
  const Span& table = font.cmap;
  switch (font.u16(at)) {
    case 0: {  // reads byte 6 + c for every c below its length less 6
      if (!font.in(table, at, 6)) {
        return kMapOutside;
      }
      const std::uint32_t bytes = font.u16(at + 2);
      if (bytes > 6 && !font.in(table, at, bytes)) {
        return kMapOutside;
      }
      for (std::uint32_t c = 0; c + 6 < bytes; ++c) {
        if (font.u8(at + 6 + c) >= font.glyphs) {
          return kMapGlyph;
        }
      }
      return nullptr;
    }
    case 6: {
      if (!font.in(table, at, 10)) {
        return kMapOutside;
      }
      const std::uint32_t count = font.u16(at + 8);
      if (!font.in(table, at + 10, std::uint64_t{count} * 2)) {
        return kMapOutside;
      }
      for (std::uint32_t i = 0; i < count; ++i) {
        if (font.u16(at + 10 + std::uint64_t{i} * 2) >= font.glyphs) {
          return kMapGlyph;
        }
      }
      return nullptr;
    }
    case 4: {  // its search, from the subtable's own fields, for every code point it can be asked
      if (!font.in(table, at, 14)) {
        return kMapOutside;
      }
      if (font.u16(at + 10) > 16) {
        return "a character map whose search runs past its segments";
      }
      if (const char* fault = nullptr; standard_format4(font, fault)) {
        return fault;
      }
      const auto read = [&](std::uint64_t where, std::uint32_t& value) { return map_u16(font, where, value); };
      for (std::uint32_t c = 0; c <= 0xFFFF; ++c) {
        std::uint32_t glyph = 0;
        if (!format4_glyph(font, c, glyph, read)) {
          return kMapOutside;
        }
        if (glyph >= font.glyphs) {
          return kMapGlyph;
        }
      }
      return nullptr;
    }
    case 12:
    case 13: {  // a binary search over the groups: any group may be the one it answers from
      const bool runs = font.u16(at) == 12;
      if (!font.in(table, at, 16)) {
        return kMapOutside;
      }
      const std::uint64_t groups = font.u32(at + 12);
      if (groups > 0x7FFFFFFFu || !font.in(table, at + 16, groups * 12)) {
        return kMapOutside;
      }
      for (std::uint64_t g = 0; g < groups; ++g) {
        const std::uint64_t group = at + 16 + g * 12;
        const std::uint64_t start = font.u32(group);
        const std::uint64_t end = font.u32(group + 4);
        const std::uint64_t first = font.u32(group + 8);
        if (start <= end && (runs ? first + (end - start) : first) >= font.glyphs) {
          return kMapGlyph;
        }
      }
      return nullptr;
    }
    case 2: return "a character map of format 2, which stb_truetype does not read";
    default: return "a character map in a format stb_truetype does not read";
  }
}

// A box in font units.
struct Box {
  std::int64_t x0 = 0, y0 = 0, x1 = 0, y1 = 0;
};

// What stb_truetype makes of one glyph (stbtt__GetGlyphShapeTT): its vertices; the box of everything it holds (x, y and
// the control points, with (0, 0), which a line's and a move's control point is), within which a composite's casts to
// 16 bits are checked; and the box of what it draws (its points: a curve keeps within its control points).
struct Glyph {
  std::uint8_t state = 0;   // 0: not yet walked; 1: being walked (its parts); 2: walked
  std::uint8_t height = 0;  // the levels of parts within it
  std::uint32_t vertices = 0;
  Box all;
  Box drawn;
};

class Walk {
 public:
  Walk(const Font& font, std::vector<Glyph>& glyphs) : font_(font), glyphs_(glyphs) {}

  const char* glyph(std::uint32_t id, std::uint32_t depth) {
    Glyph& out = glyphs_[id];
    if (out.state == 1) {
      return "a composite glyph that contains itself";
    }
    if (out.state == 2) {
      return depth + out.height > kGlyphDepthMax ? "composite glyphs nested too deep" : nullptr;
    }
    if (depth > kGlyphDepthMax) {
      return "composite glyphs nested too deep";
    }
    out.state = 1;
    const Span span = glyph_span(font_, id);
    if (span.at != span.end) {  // an empty glyph has no shape and no box (stbtt__GetGlyfOffset answers -1)
      if (span.end - span.at < 10) {
        return "a glyph shorter than its header";
      }
      const std::int64_t box_x0 = font_.s16(span.at + 2);
      const std::int64_t box_y0 = font_.s16(span.at + 4);
      const std::int64_t box_x1 = font_.s16(span.at + 6);
      const std::int64_t box_y1 = font_.s16(span.at + 8);
      // stbtt_GetGlyphBox: the box Dear ImGui sizes the glyph's rectangle in the atlas by.
      if (box_x0 > box_x1 || box_y0 > box_y1) {
        return "a glyph whose box is inside out";
      }
      if (box_x1 - box_x0 > kGlyphBoxLines * font_.line || box_y1 - box_y0 > kGlyphBoxLines * font_.line) {
        return "a glyph larger than four line heights";
      }
      if (!within_reach(box_x0, box_y0, box_x1, box_y1)) {
        return "a glyph far from its origin";
      }
      const std::int32_t contours = font_.s16(span.at);
      const char* fault = contours > 0   ? simple(span, static_cast<std::uint32_t>(contours), out)
                          : contours < 0 ? composite(span, depth, out)
                                         : nullptr;
      if (fault != nullptr) {
        return fault;
      }
      if (out.vertices > 0 && !within_reach(out.all.x0, out.all.y0, out.all.x1, out.all.y1)) {
        return "a glyph whose points lie far from its origin";
      }
      // stb_truetype's rasteriser starts a glyph's bitmap at its box's top row; when that row is the baseline's (a box
      // whose top is at or below it, at a size that rounds it there) an edge drawn wholly above the baseline trips its
      // assertion that every edge starts within the bitmap (stbtt__rasterize_sorted_edges).
      if (out.vertices > 0 && box_y1 <= 0 && out.drawn.y1 > 0) {
        return "a glyph drawn above the baseline although its box's top is at or below it";
      }
    }
    out.state = 2;
    return nullptr;
  }

 private:
  bool within_reach(std::int64_t x0, std::int64_t y0, std::int64_t x1, std::int64_t y1) const noexcept {
    const std::int64_t reach = kGlyphReachLines * font_.line;
    return std::max({-x0, -y0, x1, y1}) <= reach;
  }

  // A simple glyph's flags and points, as stb_truetype reads them, and then its walk of the contours, where a contour
  // that starts off its curve reads the point after it.
  const char* simple(const Span& span, std::uint32_t contours, Glyph& out) {
    const std::uint64_t ends = span.at + 10;
    if (!font_.in(span, ends, std::uint64_t{contours} * 2 + 2)) {
      return kPastEnd;
    }
    std::uint64_t at = ends + std::uint64_t{contours} * 2 + 2 + font_.u16(ends + std::uint64_t{contours} * 2);
    if (at > span.end) {
      return kPastEnd;
    }
    const std::uint32_t points = 1 + font_.u16(ends + std::uint64_t{contours} * 2 - 2);
    if (std::uint64_t{points} + std::uint64_t{contours} * 2 > kGlyphVerticesMax) {  // stb_truetype's allocation
      return kTooMany;
    }
    flags_.resize(points);
    xs_.resize(points);
    ys_.resize(points);
    std::uint32_t flag = 0;
    std::uint32_t repeat = 0;
    for (std::uint32_t i = 0; i < points; ++i) {
      if (repeat == 0) {
        if (!font_.in(span, at, 1)) {
          return kPastEnd;
        }
        flag = font_.u8(at++);
        if ((flag & 8) != 0) {
          if (!font_.in(span, at, 1)) {
            return kPastEnd;
          }
          repeat = font_.u8(at++);
        }
      } else {
        --repeat;
      }
      flags_[i] = static_cast<std::uint8_t>(flag);
    }
    for (int axis = 0; axis < 2; ++axis) {
      const std::uint32_t one_byte = axis == 0 ? 2u : 4u;
      const std::uint32_t same_or_positive = axis == 0 ? 16u : 32u;
      std::vector<std::int16_t>& out_axis = axis == 0 ? xs_ : ys_;
      std::int64_t v = 0;
      for (std::uint32_t i = 0; i < points; ++i) {
        const std::uint32_t f = flags_[i];
        if ((f & one_byte) != 0) {
          if (!font_.in(span, at, 1)) {
            return kPastEnd;
          }
          const std::int64_t d = font_.u8(at++);
          v += (f & same_or_positive) != 0 ? d : -d;
        } else if ((f & same_or_positive) == 0) {
          if (!font_.in(span, at, 2)) {
            return kPastEnd;
          }
          v += font_.s16(at);
          at += 2;
        }
        out_axis[i] = static_cast<std::int16_t>(v);  // stb_truetype keeps each point as a 16-bit value
      }
    }
    std::uint32_t next = 0;
    std::uint32_t started = 0;
    std::uint64_t vertices = 0;
    bool was_off = false;
    bool start_off = false;
    for (std::uint32_t i = 0; i < points; ++i) {
      const std::uint32_t f = flags_[i];
      if (next == i) {
        if (i != 0) {
          vertices += start_off && was_off ? 2 : 1;
        }
        start_off = (f & 1) == 0;
        if (start_off) {
          if (i + 1 >= points) {
            return "a contour that starts off its curve at the glyph's last point";
          }
          if ((flags_[i + 1] & 1) != 0) {
            ++i;
          }
        }
        ++vertices;
        was_off = false;
        if (started >= contours) {
          return kPastEnd;
        }
        next = 1 + font_.u16(ends + std::uint64_t{started} * 2);
        ++started;
      } else if ((f & 1) == 0) {
        vertices += was_off ? 1 : 0;
        was_off = true;
      } else {
        ++vertices;
        was_off = false;
      }
    }
    vertices += start_off && was_off ? 2 : 1;
    if (vertices > std::uint64_t{points} + std::uint64_t{contours} * 2) {
      return kTooMany;  // more than stb_truetype allocated (cannot happen: its own bound)
    }
    out.vertices = static_cast<std::uint32_t>(vertices);
    out.drawn = Box{xs_[0], ys_[0], xs_[0], ys_[0]};
    for (std::uint32_t i = 1; i < points; ++i) {
      out.drawn.x0 = std::min<std::int64_t>(out.drawn.x0, xs_[i]);
      out.drawn.x1 = std::max<std::int64_t>(out.drawn.x1, xs_[i]);
      out.drawn.y0 = std::min<std::int64_t>(out.drawn.y0, ys_[i]);
      out.drawn.y1 = std::max<std::int64_t>(out.drawn.y1, ys_[i]);
    }
    out.all = Box{std::min<std::int64_t>(out.drawn.x0, 0), std::min<std::int64_t>(out.drawn.y0, 0),
                  std::max<std::int64_t>(out.drawn.x1, 0), std::max<std::int64_t>(out.drawn.y1, 0)};
    out.height = 0;
    return nullptr;
  }

  // A composite glyph's parts, each placed as stb_truetype places it: its box's corners through the part's
  // transform, as floats it then casts to 16 bits.
  const char* composite(const Span& span, std::uint32_t depth, Glyph& out) {
    std::uint64_t at = span.at + 10;
    std::uint64_t vertices = 0;
    std::uint32_t height = 0;
    bool placed = false;
    Box all;
    Box drawn;
    bool more = true;
    while (more) {
      if (!font_.in(span, at, 4)) {
        return kPastEnd;
      }
      const std::uint32_t flags = font_.u16(at);
      const std::uint32_t part = font_.u16(at + 2);
      at += 4;
      if ((flags & 2) == 0) {
        return "a composite glyph placed by matching points, which stb_truetype does not take";
      }
      float e = 0.0f;
      float f = 0.0f;
      const std::uint64_t offsets = (flags & 1) != 0 ? 4 : 2;
      if (!font_.in(span, at, offsets)) {
        return kPastEnd;
      }
      if ((flags & 1) != 0) {
        e = static_cast<float>(font_.s16(at));
        f = static_cast<float>(font_.s16(at + 2));
      } else {
        e = static_cast<float>(static_cast<std::int8_t>(font_.u8(at)));
        f = static_cast<float>(static_cast<std::int8_t>(font_.u8(at + 1)));
      }
      at += offsets;
      float m[4] = {1.0f, 0.0f, 0.0f, 1.0f};
      const std::uint64_t scales = (flags & 8) != 0 ? 1 : (flags & 64) != 0 ? 2 : (flags & 128) != 0 ? 4 : 0;
      if (!font_.in(span, at, scales * 2)) {
        return kPastEnd;
      }
      if (scales == 1) {
        m[0] = m[3] = static_cast<float>(font_.s16(at)) / 16384.0f;
      } else if (scales == 2) {
        m[0] = static_cast<float>(font_.s16(at)) / 16384.0f;
        m[3] = static_cast<float>(font_.s16(at + 2)) / 16384.0f;
      } else if (scales == 4) {
        for (int i = 0; i < 4; ++i) {
          m[i] = static_cast<float>(font_.s16(at + 2 * static_cast<std::uint64_t>(i))) / 16384.0f;
        }
      }
      at += scales * 2;
      if (part >= font_.glyphs) {
        return "a composite glyph's part that is not in the font";
      }
      if (const char* fault = glyph(part, depth + 1)) {
        return fault;
      }
      const Glyph& inner = glyphs_[part];
      height = std::max<std::uint32_t>(height, 1u + inner.height);
      if (inner.vertices > 0) {
        const double sx = std::sqrt(static_cast<double>(m[0]) * m[0] + static_cast<double>(m[1]) * m[1]);
        const double sy = std::sqrt(static_cast<double>(m[2]) * m[2] + static_cast<double>(m[3]) * m[3]);
        // A box through the part's transform: its corners bound the transformed box, since the transform is affine.
        const auto place = [&](const Box& from, Box& into) {
          for (int corner = 0; corner < 4; ++corner) {
            const double x = static_cast<double>((corner & 1) != 0 ? from.x1 : from.x0);
            const double y = static_cast<double>((corner & 2) != 0 ? from.y1 : from.y0);
            const double tx = sx * (m[0] * x + m[2] * y + e);
            const double ty = sy * (m[1] * x + m[3] * y + f);
            if (!(std::fabs(tx) <= kCoordinateMax && std::fabs(ty) <= kCoordinateMax)) {
              return false;
            }
            const Box at{static_cast<std::int64_t>(std::floor(tx)), static_cast<std::int64_t>(std::floor(ty)),
                         static_cast<std::int64_t>(std::ceil(tx)), static_cast<std::int64_t>(std::ceil(ty))};
            into = placed || corner > 0 ? Box{std::min(into.x0, at.x0), std::min(into.y0, at.y0),
                                              std::max(into.x1, at.x1), std::max(into.y1, at.y1)}
                                        : at;
          }
          return true;
        };
        if (!place(inner.all, all)) {
          return "a composite glyph's part placed beyond the coordinates' range";
        }
        (void)place(inner.drawn, drawn);  // within `all`, so within range
        placed = true;
        vertices += inner.vertices;
        if (vertices > kGlyphVerticesMax) {
          return kTooMany;
        }
      }
      more = (flags & 32) != 0;
    }
    if (depth + height > kGlyphDepthMax) {
      return "composite glyphs nested too deep";
    }
    out.vertices = static_cast<std::uint32_t>(vertices);
    out.height = static_cast<std::uint8_t>(height);
    out.all = all;
    out.drawn = drawn;
    return nullptr;
  }

  const Font& font_;
  std::vector<Glyph>& glyphs_;
  std::vector<std::uint8_t> flags_;
  std::vector<std::int16_t> xs_;
  std::vector<std::int16_t> ys_;
};

// stbtt_FindGlyphIndex, for a font load() and check_map() passed.
std::uint32_t glyph_of(const Font& font, std::uint32_t c) noexcept {
  const std::uint64_t at = font.map;
  switch (font.u16(at)) {
    case 0: {
      const std::uint32_t bytes = font.u16(at + 2);
      return c + 6 < bytes ? font.u8(at + 6 + c) : 0;
    }
    case 6: {
      const std::uint32_t first = font.u16(at + 6);
      const std::uint32_t count = font.u16(at + 8);
      return c >= first && c < first + count ? font.u16(at + 10 + std::uint64_t{c - first} * 2) : 0;
    }
    case 4: {
      std::uint32_t glyph = 0;
      const auto read = [&](std::uint64_t where, std::uint32_t& value) { return map_u16(font, where, value); };
      return format4_glyph(font, c, glyph, read) ? glyph : 0;
    }
    case 12:
    case 13: {
      std::int64_t low = 0;
      std::int64_t high = font.u32(at + 12);
      while (low < high) {
        const std::int64_t mid = low + ((high - low) >> 1);
        const std::uint64_t group = at + 16 + static_cast<std::uint64_t>(mid) * 12;
        const std::uint32_t start = font.u32(group);
        const std::uint32_t end = font.u32(group + 4);
        if (c < start) {
          high = mid;
        } else if (c > end) {
          low = mid + 1;
        } else {
          const std::uint32_t first = font.u32(group + 8);
          return font.u16(at) == 12 ? first + (c - start) : first;
        }
      }
      return 0;
    }
    default: return 0;
  }
}

}  // namespace

const char* font_fault(const unsigned char* data, std::uint64_t length) noexcept {
  Font font;
  if (const char* fault = load(data, length, font)) {
    return fault;
  }
  if (const char* fault = check_map(font)) {
    return fault;
  }
  try {
    std::vector<Glyph> glyphs(font.glyphs);
    Walk walk(font, glyphs);
    for (std::uint32_t id = 0; id < font.glyphs; ++id) {
      if (const char* fault = walk.glyph(id, 0)) {
        return fault;
      }
    }
  } catch (...) {
    return "out of memory while it was checked";
  }
  return nullptr;
}

std::uint64_t face_cells(const unsigned char* data, std::uint64_t length, const std::uint32_t* ranges,
                         float pixel_height) noexcept {
  Font font;
  if (load(data, length, font) != nullptr) {
    return 0;
  }
  if (ranges == nullptr) {
    ranges = default_ranges();
  }
  // Dear ImGui's rectangle for a glyph (ImGui_ImplStbTrueType_FontBakedLoadGlyph, with GraceUI's oversampling of 2
  // across and 1 down, D80): its box at the face's scale, rounded out, one more across, and the atlas's padding.
  const double pixels = std::ceil(pixel_height > 0.0f ? static_cast<double>(pixel_height) : 0.0);
  const double scale = pixels / static_cast<double>(font.line);
  const double cell_w = 2.0 * pixels + 2.0;
  const double cell_h = pixels + 2.0;
  std::uint64_t cells = 0;
  for (const std::uint32_t* pair = ranges; pair[0] != 0; pair += 2) {
    for (std::uint64_t c = pair[0]; c <= pair[1]; ++c) {
      const std::uint32_t glyph = glyph_of(font, static_cast<std::uint32_t>(c));
      if (glyph == 0 || glyph >= font.glyphs) {
        continue;
      }
      const Span span = glyph_span(font, glyph);
      std::uint64_t taken = 1;
      if (span.end - span.at >= 10) {
        const double x0 = std::floor(font.s16(span.at + 2) * scale * 2.0);
        const double x1 = std::ceil(font.s16(span.at + 6) * scale * 2.0);
        const double y0 = std::floor(-font.s16(span.at + 8) * scale);
        const double y1 = std::ceil(-font.s16(span.at + 4) * scale);
        const double across = std::max(1.0, std::ceil((x1 - x0 + 2.0) / cell_w));
        const double down = std::max(1.0, std::ceil((y1 - y0 + 1.0) / cell_h));
        taken = static_cast<std::uint64_t>(across * down);
      }
      cells += taken;
    }
  }
  return cells;
}

std::vector<FaceWidth> face_widths(const unsigned char* data, std::uint64_t length, const std::uint32_t* ranges,
                                   float& ascent) {
  std::vector<FaceWidth> out;
  Font font;
  ascent = 0;
  if (font_fault(data, length) != nullptr || load(data, length, font) != nullptr) {
    return out;
  }
  if (ranges == nullptr) {
    ranges = default_ranges();
  }
  const auto line = static_cast<float>(font.line);
  ascent = static_cast<float>(font.s16(font.hhea.at + 4)) / line;
  const std::uint32_t long_metrics = font.u16(font.hhea.at + 34);  // the glyphs past them take the last one's advance
  for (const std::uint32_t* pair = ranges; pair[0] != 0; pair += 2) {
    for (std::uint64_t c = pair[0]; c <= pair[1]; ++c) {
      const std::uint32_t glyph = glyph_of(font, static_cast<std::uint32_t>(c));
      if (glyph == 0 || glyph >= font.glyphs) {
        continue;
      }
      const std::uint32_t advance = font.u16(font.hmtx.at + std::uint64_t{std::min(glyph, long_metrics - 1)} * 4);
      const Span span = glyph_span(font, glyph);
      out.push_back(FaceWidth{static_cast<std::uint32_t>(c), static_cast<float>(advance) / line, span.end > span.at});
    }
  }
  return out;
}

}  // namespace grace::abi
