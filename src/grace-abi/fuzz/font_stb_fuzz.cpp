// font_stb_fuzz.cpp: a libFuzzer target that gives stb_truetype itself every font the deep check passes (font_check.h,
// D329), and calls it as Dear ImGui does when it bakes a face, under AddressSanitizer and UndefinedBehaviorSanitizer:
// a read outside the file, undefined behaviour, a glyph id outside the font or a bitmap larger than the check's bounds,
// for a font the check passed, is a gap in the check. An assertion of stb_truetype's is thrown, as GraceUI's IM_ASSERT
// throws it, and caught, as the atlas's bake catches it and bakes again without the mods' faces (draw.cpp): GraceUI
// survives it, and the check keeps out what it reasonably can of it (D329). With GRACE_FONT_FUZZ_STRICT set, it aborts
// instead, to show which assertions a font that passes can still reach. Test only (D329): stb_truetype
// is Dear ImGui's own copy at its pinned commit (cmake/imgui_pin.cmake), fetched into the fuzz build; GraceUI's own
// code never includes it. The input's first byte is the face's size, its top bit the mode: clear, eight code points of
// three bytes each follow, then a font file (a real font's mutations); set, the rest builds a small font, its glyphs'
// points, flags and parts and its character map chosen by the bytes (stb_truetype's glyph code, many times a second).
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <iterator>
#include <utility>
#include <vector>

#include "grace/abi/font_check.h"

namespace {
struct StbAssertion : std::exception {};
const bool g_strict = std::getenv("GRACE_FONT_FUZZ_STRICT") != nullptr;
}  // namespace

#define STBTT_assert(x)      \
  do {                       \
    if (!(x)) {              \
      if (g_strict) {        \
        std::abort();        \
      }                      \
      throw StbAssertion{};  \
    }                        \
  } while (0)
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "imstb_truetype.h"

namespace {

using Bytes = std::vector<unsigned char>;

// The code points Dear ImGui looks up whatever a face's ranges: its fallbacks and the ellipsis's, and two letters.
constexpr std::uint32_t kAlways[] = {0xFFFD, '?', ' ', 0x2026, 0x0085, '.', 'A', 'g'};
constexpr int kShapes = 2048;  // glyphs whose shape is read by id: all of a crafted font's, quick for a real one

class Reader {
 public:
  Reader(const std::uint8_t* data, std::size_t size) : data_(data), size_(size) {}
  std::uint32_t u8() { return at_ < size_ ? data_[at_++] : 0u; }
  std::uint32_t u16() { return (u8() << 8) | u8(); }

 private:
  const std::uint8_t* data_;
  std::size_t size_;
  std::size_t at_ = 0;
};

void put16(Bytes& out, std::uint32_t v) {
  out.push_back(static_cast<unsigned char>(v >> 8));
  out.push_back(static_cast<unsigned char>(v));
}

void put32(Bytes& out, std::uint32_t v) {
  put16(out, v >> 16);
  put16(out, v & 0xFFFFu);
}

// A glyph's header: its contours (or -1) and a box near the em, sometimes not its points'.
void header(Reader& r, Bytes& out, std::uint32_t contours) {
  put16(out, contours);
  put16(out, static_cast<std::uint16_t>(-static_cast<int>(r.u8() * 8)));
  put16(out, static_cast<std::uint16_t>(-static_cast<int>(r.u8() * 8)));
  put16(out, r.u16() % 4200);
  put16(out, r.u16() % 4200);
}

// A simple glyph whose flags and points are as long as its flags say: any shape, any coordinates.
Bytes simple(Reader& r) {
  const std::uint32_t contours = 1 + r.u8() % 3;
  Bytes out;
  header(r, out, contours);
  std::uint32_t points = 0;
  for (std::uint32_t c = 0; c < contours; ++c) {
    points += 1 + r.u8() % 6;
    put16(out, points - 1);
  }
  put16(out, 0);  // no instructions
  Bytes flags;
  Bytes xs;
  Bytes ys;
  for (std::uint32_t i = 0; i < points; ++i) {
    const std::uint32_t f = r.u8() & 0x37;  // on the curve, short x and y, their signs or "the same": no repeats
    flags.push_back(static_cast<unsigned char>(f));
    if ((f & 2) != 0) {
      xs.push_back(static_cast<unsigned char>(r.u8()));
    } else if ((f & 16) == 0) {
      put16(xs, r.u16());
    }
    if ((f & 4) != 0) {
      ys.push_back(static_cast<unsigned char>(r.u8()));
    } else if ((f & 32) == 0) {
      put16(ys, r.u16());
    }
  }
  out.insert(out.end(), flags.begin(), flags.end());
  out.insert(out.end(), xs.begin(), xs.end());
  out.insert(out.end(), ys.begin(), ys.end());
  return out;
}

// A composite glyph of one to three parts, each with its offsets and any of the three kinds of scale.
Bytes composite(Reader& r, std::uint32_t glyphs) {
  const std::uint32_t parts = 1 + r.u8() % 3;
  Bytes out;
  header(r, out, 0xFFFF);
  for (std::uint32_t p = 0; p < parts; ++p) {
    std::uint32_t flags = (r.u16() & 0x01C9u) | 2u | (p + 1 < parts ? 0x20u : 0u);
    put16(out, flags);
    put16(out, r.u8() % glyphs);
    if ((flags & 1) != 0) {
      put16(out, r.u16());
      put16(out, r.u16());
    } else {
      out.push_back(static_cast<unsigned char>(r.u8()));
      out.push_back(static_cast<unsigned char>(r.u8()));
    }
    const int scales = (flags & 8) != 0 ? 1 : (flags & 64) != 0 ? 2 : (flags & 128) != 0 ? 4 : 0;
    for (int i = 0; i < scales; ++i) {
      put16(out, r.u16());
    }
  }
  return out;
}

// A small TrueType font from the bytes: up to eight glyphs, 'A' to 'H' mapped to them by a format 4 map.
Bytes built_font(Reader& r) {
  const std::uint32_t glyphs = 1 + r.u8() % 8;
  std::vector<Bytes> outlines;
  for (std::uint32_t g = 0; g < glyphs; ++g) {
    const std::uint32_t kind = r.u8() % 4;
    outlines.push_back(kind == 0 ? Bytes{} : kind == 3 ? composite(r, glyphs) : simple(r));
  }
  const bool long_loca = (r.u8() & 1) != 0;
  Bytes glyf;
  Bytes loca;
  for (const Bytes& g : outlines) {
    long_loca ? put32(loca, static_cast<std::uint32_t>(glyf.size()))
              : put16(loca, static_cast<std::uint32_t>(glyf.size() / 2));
    glyf.insert(glyf.end(), g.begin(), g.end());
    if (glyf.size() % 2 != 0) {
      glyf.push_back(0);
    }
  }
  long_loca ? put32(loca, static_cast<std::uint32_t>(glyf.size()))
            : put16(loca, static_cast<std::uint32_t>(glyf.size() / 2));
  Bytes map;
  put16(map, 4);
  put16(map, 16 + 8 * 9);
  put16(map, 0);
  put16(map, 18);  // eight letters and the closing segment
  put16(map, 16);
  put16(map, 3);
  put16(map, 2);
  std::uint32_t chosen[8] = {};
  for (std::uint32_t i = 0; i < 8; ++i) {
    chosen[i] = r.u8() % glyphs;
    put16(map, 0x41 + i);
  }
  put16(map, 0xFFFF);
  put16(map, 0);
  for (std::uint32_t i = 0; i < 8; ++i) {
    put16(map, 0x41 + i);
  }
  put16(map, 0xFFFF);
  for (std::uint32_t i = 0; i < 8; ++i) {
    put16(map, (chosen[i] - (0x41 + i)) & 0xFFFFu);
  }
  put16(map, 1);
  for (int i = 0; i < 9; ++i) {
    put16(map, 0);
  }
  Bytes cmap;
  put16(cmap, 0);
  put16(cmap, 1);
  put16(cmap, 3);
  put16(cmap, 1);
  put32(cmap, 12);
  cmap.insert(cmap.end(), map.begin(), map.end());
  Bytes head(54, 0);
  head[1] = 1;
  head[18] = 1000 >> 8;
  head[19] = 1000 & 0xFF;
  head[51] = long_loca ? 1 : 0;
  Bytes hhea(36, 0);
  hhea[1] = 1;
  const std::uint32_t ascent = 200 + r.u8() * 8;
  const std::uint32_t descent = (0x10000u - r.u8() * 4) & 0xFFFFu;
  const std::uint32_t long_metrics = 1 + r.u8() % glyphs;
  hhea[4] = static_cast<unsigned char>(ascent >> 8);
  hhea[5] = static_cast<unsigned char>(ascent);
  hhea[6] = static_cast<unsigned char>(descent >> 8);
  hhea[7] = static_cast<unsigned char>(descent);
  hhea[34] = static_cast<unsigned char>(long_metrics >> 8);
  hhea[35] = static_cast<unsigned char>(long_metrics);
  Bytes hmtx;
  for (std::uint32_t g = 0; g < glyphs; ++g) {
    if (g < long_metrics) {
      put16(hmtx, r.u16());
    }
    put16(hmtx, r.u16());
  }
  Bytes maxp;
  put32(maxp, 0x00005000u);
  put16(maxp, glyphs);
  const std::pair<const char*, const Bytes*> tables[] = {{"cmap", &cmap}, {"glyf", &glyf}, {"head", &head},
                                                        {"hhea", &hhea}, {"hmtx", &hmtx}, {"loca", &loca},
                                                        {"maxp", &maxp}};
  Bytes out;
  put32(out, 0x00010000u);
  put16(out, static_cast<std::uint32_t>(std::size(tables)));
  put16(out, 0);
  put16(out, 0);
  put16(out, 0);
  Bytes body;
  const std::size_t start = 12 + 16 * std::size(tables);
  for (const auto& [name, data] : tables) {
    out.insert(out.end(), name, name + 4);
    put32(out, 0);
    put32(out, static_cast<std::uint32_t>(start + body.size()));
    put32(out, static_cast<std::uint32_t>(data->size()));
    body.insert(body.end(), data->begin(), data->end());
    while (body.size() % 4 != 0) {
      body.push_back(0);
    }
  }
  out.insert(out.end(), body.begin(), body.end());
  return out;
}

}  // namespace

// stb_truetype on a font the check passed, as Dear ImGui calls it when it bakes a face.
static void bake(Bytes& font, float pixels, const std::uint32_t (&points)[8 + std::size(kAlways)]) {
  stbtt_fontinfo info;
  if (stbtt_GetFontOffsetForIndex(font.data(), 0) != 0 || stbtt_InitFont(&info, font.data(), 0) == 0) {
    std::abort();  // the check passed a font stb_truetype will not open
  }
  const float scale = stbtt_ScaleForPixelHeight(&info, pixels);
  int ascent = 0;
  int descent = 0;
  int gap = 0;
  stbtt_GetFontVMetrics(&info, &ascent, &descent, &gap);
  for (int glyph = 0; glyph < info.numGlyphs && glyph < kShapes; ++glyph) {
    stbtt_vertex* vertices = nullptr;
    const int count = stbtt_GetGlyphShape(&info, glyph, &vertices);
    stbtt_FreeShape(&info, vertices);
    if (count < 0 || count > static_cast<int>(grace::abi::kGlyphVerticesMax)) {
      std::abort();
    }
  }
  // As ImGui_ImplStbTrueType_FontBakedLoadGlyph bakes a glyph, oversampled twice across (GraceUI's faces, D80).
  for (const std::uint32_t point : points) {
    const int glyph = stbtt_FindGlyphIndex(&info, static_cast<int>(point));
    if (glyph == 0) {
      continue;
    }
    if (glyph < 0 || glyph >= info.numGlyphs) {
      std::abort();
    }
    int x0 = 0;
    int y0 = 0;
    int x1 = 0;
    int y1 = 0;
    stbtt_GetGlyphBitmapBoxSubpixel(&info, glyph, scale * 2.0f, scale, 0.0f, 0.0f, &x0, &y0, &x1, &y1);
    int advance = 0;
    int bearing = 0;
    stbtt_GetGlyphHMetrics(&info, glyph, &advance, &bearing);
    if (x0 == x1 || y0 == y1) {
      continue;
    }
    const int w = x1 - x0 + 1;
    const int h = y1 - y0;
    const auto lines = static_cast<float>(grace::abi::kGlyphBoxLines);
    if (w <= 0 || h <= 0 || static_cast<float>(w) > 2.0f * lines * pixels + 4.0f ||
        static_cast<float>(h) > lines * pixels + 3.0f) {
      std::abort();  // a rectangle out of the check's bounds
    }
    std::vector<unsigned char> bitmap(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0);
    float sub_x = 0.0f;
    float sub_y = 0.0f;
    stbtt_MakeGlyphBitmapSubpixelPrefilter(&info, bitmap.data(), w, h, w, scale * 2.0f, scale, 0.0f, 0.0f, 2, 1,
                                          &sub_x, &sub_y, glyph);
  }
}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  if (size < 2) {
    return 0;
  }
  const bool build = (data[0] & 0x80) != 0;
  const float pixels = 6.0f + static_cast<float>((data[0] & 0x7F) % 123);  // a face's size, 6 to 128 pixels
  std::uint32_t points[8 + std::size(kAlways)] = {};
  for (std::size_t i = 0; i < std::size(kAlways); ++i) {
    points[8 + i] = kAlways[i];
  }
  Bytes font;
  if (build) {
    Reader reader(data + 1, size - 1);
    font = built_font(reader);
    for (std::uint32_t i = 0; i < 8; ++i) {
      points[i] = 0x41 + i;
    }
  } else {
    if (size < 25) {
      return 0;
    }
    for (std::size_t i = 0; i < 8; ++i) {
      const std::uint8_t* at = data + 1 + 3 * i;
      points[i] = ((std::uint32_t{at[0]} << 16) | (std::uint32_t{at[1]} << 8) | at[2]) % 0x110000u;
    }
    // The file in a buffer of its own size, so that AddressSanitizer catches a read past its end.
    font.assign(data + 25, data + size);
  }
  if (grace::abi::font_fault(font.data(), font.size()) != nullptr) {
    return 0;
  }
  font.shrink_to_fit();
  try {
    bake(font, pixels, points);
  } catch (const StbAssertion&) {
    // GraceUI's bake catches it too, and bakes again without the mods' faces.
  }
  return 0;
}
