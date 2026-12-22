// The deep check of a font before stb_truetype reads it (font_check.h; 0.2.108, D329): crafted TrueType fonts, sound
// and each broken in one way stb_truetype would not survive, and GraceUI's own fonts, which must all pass.
#include <doctest/doctest.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "grace/abi/font_check.h"
#include "grace/abi/registry.h"

using grace::abi::face_cells;
using grace::abi::font_fault;

namespace {

using Bytes = std::vector<unsigned char>;

void put16(Bytes& out, std::uint32_t v) {
  out.push_back(static_cast<unsigned char>(v >> 8));
  out.push_back(static_cast<unsigned char>(v));
}

void put32(Bytes& out, std::uint32_t v) {
  put16(out, v >> 16);
  put16(out, v & 0xFFFFu);
}

void set16(Bytes& out, std::size_t at, std::uint32_t v) {
  out[at] = static_cast<unsigned char>(v >> 8);
  out[at + 1] = static_cast<unsigned char>(v);
}

// A simple glyph: one contour through `xs` and `ys` (absolute), every point on the curve unless `off` says, its box
// the points' own unless given.
Bytes simple(const std::vector<int>& xs, const std::vector<int>& ys, const std::vector<bool>& off = {},
             const std::vector<int>& ends = {}) {
  int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  for (std::size_t i = 0; i < xs.size(); ++i) {
    x0 = i == 0 ? xs[i] : std::min(x0, xs[i]);
    x1 = i == 0 ? xs[i] : std::max(x1, xs[i]);
    y0 = i == 0 ? ys[i] : std::min(y0, ys[i]);
    y1 = i == 0 ? ys[i] : std::max(y1, ys[i]);
  }
  const std::vector<int> contour_ends = ends.empty() ? std::vector<int>{static_cast<int>(xs.size()) - 1} : ends;
  Bytes out;
  put16(out, static_cast<std::uint32_t>(contour_ends.size()));
  put16(out, static_cast<std::uint16_t>(x0));
  put16(out, static_cast<std::uint16_t>(y0));
  put16(out, static_cast<std::uint16_t>(x1));
  put16(out, static_cast<std::uint16_t>(y1));
  for (const int end : contour_ends) {
    put16(out, static_cast<std::uint32_t>(end));
  }
  put16(out, 0);  // no instructions
  for (std::size_t i = 0; i < xs.size(); ++i) {
    out.push_back(off.size() > i && off[i] ? 0x00 : 0x01);  // two-byte deltas, on or off the curve
  }
  int last = 0;
  for (const int x : xs) {
    put16(out, static_cast<std::uint16_t>(x - last));
    last = x;
  }
  last = 0;
  for (const int y : ys) {
    put16(out, static_cast<std::uint16_t>(y - last));
    last = y;
  }
  return out;
}

Bytes square(int x0, int y0, int x1, int y1) { return simple({x0, x1, x1, x0}, {y0, y0, y1, y1}); }

struct Part {
  std::uint32_t glyph;
  int dx = 0;
  int dy = 0;
  std::uint32_t flags = 0x0003;  // two-byte offsets, placed by them
  std::vector<int> scale = {};   // F2Dot14 values: one (flag 8), two (flag 64) or four (flag 128)
};

Bytes composite(const std::vector<Part>& parts, int x0 = 0, int y0 = 0, int x1 = 500, int y1 = 700) {
  Bytes out;
  put16(out, 0xFFFF);  // -1 contours
  put16(out, static_cast<std::uint16_t>(x0));
  put16(out, static_cast<std::uint16_t>(y0));
  put16(out, static_cast<std::uint16_t>(x1));
  put16(out, static_cast<std::uint16_t>(y1));
  for (std::size_t i = 0; i < parts.size(); ++i) {
    const Part& p = parts[i];
    std::uint32_t flags = p.flags | (i + 1 < parts.size() ? 0x20u : 0u);
    flags |= p.scale.size() == 1 ? 0x08u : p.scale.size() == 2 ? 0x40u : p.scale.size() == 4 ? 0x80u : 0u;
    put16(out, flags);
    put16(out, p.glyph);
    if ((p.flags & 1) != 0) {
      put16(out, static_cast<std::uint16_t>(p.dx));
      put16(out, static_cast<std::uint16_t>(p.dy));
    } else {
      out.push_back(static_cast<unsigned char>(p.dx));
      out.push_back(static_cast<unsigned char>(p.dy));
    }
    for (const int s : p.scale) {
      put16(out, static_cast<std::uint16_t>(s));
    }
  }
  return out;
}

struct Segment {
  std::uint32_t start, end;
  int delta;
};

// A format 4 map with the format's own search fields, and the closing segment.
Bytes format4(std::vector<Segment> segments) {
  segments.push_back({0xFFFF, 0xFFFF, 1});
  const auto n = static_cast<std::uint32_t>(segments.size());
  std::uint32_t power = 1;
  std::uint32_t selector = 0;
  while (power * 2 <= n) {
    power *= 2;
    ++selector;
  }
  Bytes out;
  put16(out, 4);
  put16(out, 16 + 8 * n);
  put16(out, 0);
  put16(out, 2 * n);
  put16(out, 2 * power);
  put16(out, selector);
  put16(out, 2 * n - 2 * power);
  for (const Segment& s : segments) {
    put16(out, s.end);
  }
  put16(out, 0);
  for (const Segment& s : segments) {
    put16(out, s.start);
  }
  for (const Segment& s : segments) {
    put16(out, static_cast<std::uint16_t>(s.delta));
  }
  for (std::uint32_t i = 0; i < n; ++i) {
    put16(out, 0);
  }
  return out;
}

struct Parts {
  std::vector<Bytes> glyphs;
  Bytes map;
  int ascent = 800;
  int descent = -200;
  std::uint32_t long_metrics = 0;  // 0: one for every glyph
  std::uint32_t loca_format = 1;
  std::uint32_t version = 0x00010000u;
  bool maxp = true;
};

// The sound font: .notdef, 'A' a square, 'B' 'A' moved by a composite, and an empty space.
Parts sound() {
  Parts p;
  p.glyphs = {square(50, 0, 450, 700), square(0, 0, 500, 700), composite({Part{1, 20, 0}}), Bytes{}};
  p.map = format4({{0x20, 0x20, 3 - 0x20}, {0x41, 0x42, 1 - 0x41}});
  return p;
}

Bytes build(const Parts& p) {
  const auto count = static_cast<std::uint32_t>(p.glyphs.size());
  std::vector<std::pair<std::string, Bytes>> tables;
  Bytes cmap;
  put16(cmap, 0);
  put16(cmap, 1);
  put16(cmap, 3);
  put16(cmap, 1);
  put32(cmap, 12);
  cmap.insert(cmap.end(), p.map.begin(), p.map.end());
  tables.emplace_back("cmap", cmap);
  Bytes glyf;
  Bytes loca;
  for (const Bytes& g : p.glyphs) {
    p.loca_format == 1 ? put32(loca, static_cast<std::uint32_t>(glyf.size()))
                       : put16(loca, static_cast<std::uint32_t>(glyf.size() / 2));
    glyf.insert(glyf.end(), g.begin(), g.end());
    if (glyf.size() % 2 != 0) {
      glyf.push_back(0);
    }
  }
  p.loca_format == 1 ? put32(loca, static_cast<std::uint32_t>(glyf.size()))
                     : put16(loca, static_cast<std::uint32_t>(glyf.size() / 2));
  tables.emplace_back("glyf", glyf);
  Bytes head(54, 0);
  set16(head, 0, 1);
  set16(head, 12, 0x5F0F);
  set16(head, 14, 0x3CF5);
  set16(head, 18, 1000);
  set16(head, 50, p.loca_format);
  tables.emplace_back("head", head);
  Bytes hhea(36, 0);
  set16(hhea, 0, 1);
  set16(hhea, 4, static_cast<std::uint16_t>(p.ascent));
  set16(hhea, 6, static_cast<std::uint16_t>(p.descent));
  const std::uint32_t long_metrics = p.long_metrics == 0 ? count : p.long_metrics;
  set16(hhea, 34, long_metrics);
  tables.emplace_back("hhea", hhea);
  Bytes hmtx;
  for (std::uint32_t i = 0; i < count; ++i) {
    if (i < long_metrics) {
      put16(hmtx, 600);
    }
    put16(hmtx, 0);
  }
  tables.emplace_back("hmtx", hmtx);
  tables.emplace_back("loca", loca);
  if (p.maxp) {
    Bytes maxp;
    put32(maxp, 0x00005000u);
    put16(maxp, count);
    tables.emplace_back("maxp", maxp);
  }
  Bytes out;
  put32(out, p.version);
  put16(out, static_cast<std::uint32_t>(tables.size()));
  put16(out, 0);
  put16(out, 0);
  put16(out, 0);
  std::size_t at = 12 + 16 * tables.size();
  Bytes body;
  for (const auto& [name, data] : tables) {
    for (const char ch : name) {
      out.push_back(static_cast<unsigned char>(ch));
    }
    put32(out, 0);
    put32(out, static_cast<std::uint32_t>(at + body.size()));
    put32(out, static_cast<std::uint32_t>(data.size()));
    body.insert(body.end(), data.begin(), data.end());
    while (body.size() % 4 != 0) {
      body.push_back(0);
    }
  }
  out.insert(out.end(), body.begin(), body.end());
  return out;
}

// Where a table's record is in the directory (its tag at that offset), or 0.
std::size_t record_of(const Bytes& font, const char* name) {
  const std::size_t tables = (std::size_t{font[4]} << 8) | font[5];
  for (std::size_t i = 0; i < tables; ++i) {
    if (std::memcmp(font.data() + 12 + 16 * i, name, 4) == 0) {
      return 12 + 16 * i;
    }
  }
  return 0;
}

std::size_t table_of(const Bytes& font, const char* name) {
  const std::size_t record = record_of(font, name);
  return (std::size_t{font[record + 8]} << 24) | (std::size_t{font[record + 9]} << 16) |
         (std::size_t{font[record + 10]} << 8) | font[record + 11];
}

void set_length(Bytes& font, const char* name, std::uint32_t length) {
  const std::size_t record = record_of(font, name);
  set16(font, record + 12, length >> 16);
  set16(font, record + 14, length & 0xFFFFu);
}

const char* fault_of(const Parts& p) {
  const Bytes font = build(p);
  return font_fault(font.data(), font.size());
}

bool says(const char* fault, const char* words) { return fault != nullptr && std::strstr(fault, words) != nullptr; }

}  // namespace

TEST_CASE("a sound TrueType font passes, and its face's cells are one for each glyph that fits in one") {
  const Bytes font = build(sound());
  CHECK(font_fault(font.data(), font.size()) == nullptr);
  const std::uint32_t ranges[] = {0x20, 0x20, 0x41, 0x43, 0};
  CHECK(face_cells(font.data(), font.size(), ranges, 16.0f) == 3);  // ' ', 'A' and 'B'; 'C' has no glyph
  Parts wide = sound();
  wide.glyphs[1] = square(0, 0, 1800, 700);  // 1.8 line heights: twice a cell's width at 16 px
  const Bytes wide_font = build(wide);
  CHECK(font_fault(wide_font.data(), wide_font.size()) == nullptr);
  CHECK(face_cells(wide_font.data(), wide_font.size(), ranges, 16.0f) == 1 + 2 + 1);  // 'B': its own box
  Parts short_loca = sound();
  short_loca.loca_format = 0;
  CHECK(fault_of(short_loca) == nullptr);
}

TEST_CASE("the tables stb_truetype reads: outlines, head, maxp, hhea, hmtx and loca") {
  Parts cff = sound();
  cff.version = 0x4F54544Fu;  // 'OTTO'
  CHECK(says(fault_of(cff), "PostScript outlines"));
  Parts no_maxp = sound();
  no_maxp.maxp = false;
  CHECK(says(fault_of(no_maxp), "maxp"));
  Parts loca_format = sound();
  loca_format.loca_format = 2;
  CHECK(says(fault_of(loca_format), "head"));
  Parts flat = sound();
  flat.descent = flat.ascent;
  CHECK(says(fault_of(flat), "line height"));
  Parts no_metrics = sound();
  no_metrics.long_metrics = 0xFFFF;  // more than the hmtx table holds
  CHECK(says(fault_of(no_metrics), "hmtx"));
  Bytes font = build(sound());
  set_length(font, "head", 50);
  CHECK(says(font_fault(font.data(), font.size()), "head"));
  font = build(sound());
  set_length(font, "hhea", 34);
  CHECK(says(font_fault(font.data(), font.size()), "hhea"));
  font = build(sound());
  set_length(font, "hmtx", 6);
  CHECK(says(font_fault(font.data(), font.size()), "hmtx"));
  font = build(sound());
  const std::size_t loca = table_of(font, "loca");
  const auto entry = [&](std::size_t i) { return font.begin() + static_cast<std::ptrdiff_t>(loca + 4 * i); };
  std::swap_ranges(entry(1), entry(2), entry(2));  // glyph 1 starts where glyph 2 did, and ends before it
  CHECK(says(font_fault(font.data(), font.size()), "loca"));
  font = build(sound());
  set_length(font, "glyf", 40);  // the last glyphs past the glyph table's end
  CHECK(says(font_fault(font.data(), font.size()), "loca"));
  CHECK(font_fault(nullptr, 0) != nullptr);
}

TEST_CASE("the character map: every glyph it gives is the font's, and every read within its table") {
  Parts beyond = sound();
  beyond.map = format4({{0x41, 0x42, 9 - 0x41}});  // glyphs 9 and 10 of four
  CHECK(says(fault_of(beyond), "glyph the font does not have"));
  Parts format2 = sound();
  format2.map = {0, 2, 0, 6, 0, 0};
  CHECK(says(fault_of(format2), "format 2"));
  Parts format8 = sound();
  format8.map = {0, 8, 0, 0, 0, 0, 0, 0};
  CHECK(says(fault_of(format8), "format"));
  Parts search = sound();
  search.map = format4({{0x41, 0x42, 1 - 0x41}});
  set16(search.map, 10, 40);  // an entry selector that would search 40 times
  CHECK(says(fault_of(search), "search"));
  Parts shift = sound();
  shift.map = format4({{0x41, 0x42, 1 - 0x41}});
  set16(shift.map, 12, 4000);  // a range shift far past the segments
  CHECK(says(fault_of(shift), "outside its table"));
  Parts array = sound();
  array.map = format4({{0x41, 0x42, 0}});
  set16(array.map, 16 + 8 * 2 - 4, 0x4000);  // the first segment's glyphs read from far past the map
  CHECK(says(fault_of(array), "outside its table"));
  Parts bytes = sound();
  bytes.map = Bytes(262, 0);
  set16(bytes.map, 2, 262);
  bytes.map['A' + 6] = 1;
  CHECK(fault_of(bytes) == nullptr);  // format 0, sound
  set16(bytes.map, 2, 600);           // a length past the table: stb_truetype reads to it
  CHECK(says(fault_of(bytes), "outside its table"));
  Parts groups = sound();
  groups.map = {0, 12, 0, 0, 0, 0, 0, 28, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0x41, 0, 0, 0, 0x44, 0, 0, 0, 1};
  CHECK(says(fault_of(groups), "glyph the font does not have"));  // 'A' to 'D' from glyph 1: glyph 3 is the last
  groups.map[23] = 0x43;
  CHECK(fault_of(groups) == nullptr);
  groups.map[15] = 9;  // nine groups in a table of one
  CHECK(says(fault_of(groups), "outside its table"));
}

TEST_CASE("a simple glyph: its flags and points within it, and no contour starting off its curve at its end") {
  Parts cut = sound();
  cut.glyphs[1].resize(cut.glyphs[1].size() - 3);  // its last y deltas cut off
  CHECK(says(fault_of(cut), "past its end"));
  Parts header = sound();
  header.glyphs[1].resize(8);
  CHECK(says(fault_of(header), "header"));
  Parts last_off = sound();
  // Two contours, the second a single point off the curve: stb_truetype would read the point after it.
  last_off.glyphs[1] = simple({0, 500, 500, 0, 250}, {0, 0, 700, 700, 350}, {false, false, false, false, true}, {3, 4});
  CHECK(says(fault_of(last_off), "starts off its curve"));
  last_off.glyphs[1] = simple({0, 500, 500, 0, 250}, {0, 0, 700, 700, 350}, {false, false, false, true, false}, {4});
  CHECK(fault_of(last_off) == nullptr);  // an off-curve point within the contour is the usual case
  Parts inside_out = sound();
  inside_out.glyphs[1] = square(0, 0, 500, 700);
  set16(inside_out.glyphs[1], 2, 600);  // xMin past xMax
  CHECK(says(fault_of(inside_out), "inside out"));
  Parts huge = sound();
  huge.glyphs[1] = square(0, 0, 4100, 700);  // 4.1 line heights
  CHECK(says(fault_of(huge), "four line heights"));
  Parts far = sound();
  far.glyphs[1] = square(0, 0, 500, 700);
  set16(far.glyphs[1], 10 + 2 + 2 + 4, 9000);  // its first point's x delta: 9 lines out, outside its box
  CHECK(says(fault_of(far), "far from its origin"));
  Parts many = sound();
  std::vector<int> xs(8200, 0);
  std::vector<int> ys(8200, 0);
  many.glyphs[1] = simple(xs, ys);
  CHECK(says(fault_of(many), "more points"));
}

TEST_CASE("a composite glyph: no part within itself, nesting bounded, placed by offsets within range") {
  Parts self = sound();
  self.glyphs[2] = composite({Part{2}});
  CHECK(says(fault_of(self), "contains itself"));
  Parts loop = sound();
  loop.glyphs.push_back(composite({Part{2}}));
  loop.glyphs[2] = composite({Part{4}});
  CHECK(says(fault_of(loop), "contains itself"));
  Parts deep = sound();
  for (std::uint32_t i = 0; i < 9; ++i) {  // glyph 4 holds 1; each next holds the one before: 9 levels at the top
    deep.glyphs.push_back(composite({Part{i == 0 ? 1u : 3u + i}}));
  }
  CHECK(says(fault_of(deep), "nested too deep"));
  deep.glyphs.resize(deep.glyphs.size() - 1);
  CHECK(fault_of(deep) == nullptr);  // 8 levels
  Parts matching = sound();
  matching.glyphs[2] = composite({Part{1, 0, 0, 0x0001}});  // anchored by matching points
  CHECK(says(fault_of(matching), "matching points"));
  Parts missing = sound();
  missing.glyphs[2] = composite({Part{40}});
  CHECK(says(fault_of(missing), "not in the font"));
  Parts placed = sound();
  placed.glyphs[2] = composite({Part{1, 30000, 0, 0x0003, {0x7FFF, 0, 0, 0x7FFF}}});  // nearly twice, then moved far
  CHECK(says(fault_of(placed), "coordinates' range"));
  Parts scaled = sound();
  scaled.glyphs[2] = composite({Part{1, 10, 0, 0x0003, {0x2000}}, Part{1, -5, 3, 0x0002}});  // half size; byte offsets
  CHECK(fault_of(scaled) == nullptr);
  Parts cut = sound();
  cut.glyphs[2].resize(cut.glyphs[2].size() - 2);
  CHECK(says(fault_of(cut), "past its end"));
  Parts heavy = sound();
  heavy.glyphs[1] = simple(std::vector<int>(1000, 0), std::vector<int>(1000, 0));
  heavy.glyphs[2] = composite(std::vector<Part>(9, Part{1}));  // nine of its thousand points
  CHECK(says(fault_of(heavy), "more points"));
}

TEST_CASE("GraceUI's own fonts all pass, and their cells at the menu's size are close to their glyphs") {
#ifdef GRACE_TEST_FONT_DIR
  const char* names[] = {"NotoSans-Regular.ttf",   "NotoSans-SemiBold.ttf", "NotoSansMono-Regular.ttf",
                         "Cinzel-Regular.ttf",     "Cinzel-Bold.ttf",       "EBGaramond-Regular.ttf",
                         "EBGaramond-Medium.ttf",  "EBGaramond-SemiBold.ttf", "EBGaramond-Italic.ttf"};
  for (const char* name : names) {
    const std::string path = std::string(GRACE_TEST_FONT_DIR) + "/" + name;
    std::FILE* file = std::fopen(path.c_str(), "rb");
    REQUIRE_MESSAGE(file != nullptr, path);
    Bytes font;
    unsigned char chunk[65536];
    for (std::size_t got = 0; (got = std::fread(chunk, 1, sizeof chunk, file)) != 0;) {
      font.insert(font.end(), chunk, chunk + got);
    }
    std::fclose(file);
    INFO(name);
    const char* fault = font_fault(font.data(), font.size());
    CHECK_MESSAGE(fault == nullptr, (fault != nullptr ? fault : ""));
    // Its widths, for grace-dev (D380): every character the font maps, each at most two lines wide; a blank draws
    // nothing; the mono's letters all one width, another face's not.
    float ascent = 0;
    const std::vector<grace::abi::FaceWidth> widths =
        grace::abi::face_widths(font.data(), font.size(), nullptr, ascent);
    CHECK(widths.size() == grace::abi::mapped_code_points(font.data(), font.size(), nullptr));
    CHECK(ascent > 0.5f);
    CHECK(ascent < 1.0f);
    const auto width_of = [&](std::uint32_t c) {
      const auto at = std::find_if(widths.begin(), widths.end(), [&](const auto& w) { return w.code_point == c; });
      REQUIRE(at != widths.end());
      CHECK(at->advance > 0);
      CHECK(at->advance < 2);
      CHECK(at->drawn == (c != ' '));
      return at->advance;
    };
    (void)width_of(' ');
    CHECK((width_of('i') == width_of('W')) == (std::string(name) == "NotoSansMono-Regular.ttf"));
    const std::uint64_t glyphs = grace::abi::mapped_code_points(font.data(), font.size(), nullptr);
    const std::uint64_t cells = face_cells(font.data(), font.size(), nullptr, 18.0f);
    CHECK(cells >= glyphs);
    CHECK(cells <= glyphs + glyphs / 4);
  }
#else
  MESSAGE("GraceUI's fonts are not in this build tree: the check of them is left out");
#endif
}
