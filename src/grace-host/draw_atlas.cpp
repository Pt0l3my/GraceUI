// draw_atlas.cpp: the shared atlas's faces (draw_atlas.h; §3.16, D80, D117).
//
// SAFETY: the casts here give GetModuleHandleExW an address to find graceui.dll by (a function of this module), and hand
// Dear ImGui a font's data as the non-const pointer its API takes: with FontDataOwnedByAtlas off it neither writes nor
// frees it, and the data (GraceUI's own file, read by the init thread, or a mod's copy, which the registry keeps for the
// session once its table is sealed) outlives the atlas, which is never destroyed. The glyph tables handed to mods point
// at vectors made once at warm-up and never changed or freed.
#include "draw_atlas.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <iterator>
#include <span>
#include <string_view>
#include <type_traits>
#include <vector>

#include "folder.h"
#include "grace/abi/face_edge.h"
#include "grace/abi/font_check.h"
#include "grace/abi/glyph_pairs.h"
#include "grace/abi/registry.h"
#include "grace/draw/world.h"
#include "grace/tokens.h"
#include "grace/view/faces.h"
#include "grace/view/map_sprites.h"
#include "grace/view/text.h"
#include "imgui.h"
#include "imgui_internal.h"  // ImFontAtlasBuildMain, ImFontBaked's glyphs
#include "log.h"
#include "session.h"

namespace grace::host::atlas {
namespace {

static_assert(std::is_same_v<ImWchar, std::uint32_t>,
              "Dear ImGui's characters are 32-bit (grace_imconfig.h), so a face's ranges reach it as they are");

// Of a mod's face that asks for them, the sizes after its own (D548), near enough to each other that words of any size
// down to 0.3 of it are drawn from letters at most a fifth larger or smaller, where no stroke falls between two pixels.
constexpr float kSmaller[] = {0.71f, 0.5f, 0.35f};
// Each mod face's, its soft edges' (D491) and its smaller sizes'.
constexpr std::uint32_t kMaxTables = 1 + (2 + std::size(kSmaller)) * grace::abi::kMaxFaces;
constexpr DWORD kPathUnits = 32768;
constexpr wchar_t kNoticeFile[] = L"fonts\\NotoSans-Regular.ttf";
constexpr char kNoticeFileName[] = "fonts\\NotoSans-Regular.ttf";  // as logged: relative to GraceUI's folder (PV5)

// The menu's files (§3.4, D167; faces.h), as paths in GraceUI's folder.
using grace::view::has_arrows;
using grace::view::kMenuFiles;
using grace::view::kMenuRanges;
using grace::view::menu_file;
using grace::view::MenuFile;
using grace::view::noto_mono;
using grace::view::noto_regular;
using grace::view::noto_semibold;
using grace::view::plain_file;
using grace::view::serif_role;
constexpr const wchar_t* kMenuPaths[kMenuFiles] = {
    L"fonts\\NotoSans-Regular.ttf",    L"fonts\\NotoSans-SemiBold.ttf",   L"fonts\\NotoSansMono-Regular.ttf",
    L"fonts\\Cinzel-Regular.ttf",      L"fonts\\Cinzel-Bold.ttf",         L"fonts\\EBGaramond-Regular.ttf",
    L"fonts\\EBGaramond-Medium.ttf",   L"fonts\\EBGaramond-SemiBold.ttf", L"fonts\\EBGaramond-Italic.ttf"};
constexpr const char* kMenuNames[kMenuFiles] = {  // as logged: relative to GraceUI's folder (PV5)
    "fonts\\NotoSans-Regular.ttf",    "fonts\\NotoSans-SemiBold.ttf",   "fonts\\NotoSansMono-Regular.ttf",
    "fonts\\Cinzel-Regular.ttf",      "fonts\\Cinzel-Bold.ttf",         "fonts\\EBGaramond-Regular.ttf",
    "fonts\\EBGaramond-Medium.ttf",   "fonts\\EBGaramond-SemiBold.ttf", "fonts\\EBGaramond-Italic.ttf"};

// The largest atlas that holds Plain text's faces too (§3.16's budget at 4K or 150%, D267).
constexpr int kPlainAtlasMax = 4096;

// The menu's characters are faces.h's kMenuRanges; the four arrows are merged in from Noto Sans Mono for the faces that
// lack them (Noto Sans and Cinzel).
constexpr ImWchar kArrowRanges[] = {0x2190, 0x2193, 0};

// A list in the world is drawn between the display's pixels, tilted (D519), where a bake at its own size looks soft. Its
// roles are baked twice as large, up to kStandingPixels, past which letters need less: one bake for each file, by the
// role that needs it largest, in place of the ordinary bakes' two samples across. Measured at 1080 lines (D523): two
// thirds more contrast at the letters' edges, and no more wavering as they move.
constexpr grace::tokens::TypeRole kStandingRoles[] = {grace::tokens::TypeRole::ui, grace::tokens::TypeRole::tab,
                                                      grace::tokens::TypeRole::num, grace::tokens::TypeRole::display_md,
                                                      grace::tokens::TypeRole::prose, grace::tokens::TypeRole::title};
static_assert(std::size(kStandingRoles) == kStandingGrid, "a grid's two serif roles come last (D524)");
constexpr float kStandingTimes = 2.0f;
constexpr float kStandingPixels = 48.0f;
// And once more for each size of grace-draw's kLetters after the first (D544), for a screen seen that small: with two
// samples across and down, so that a stroke thinner than one of the display's pixels is paler, never lost between two.
constexpr std::size_t kStandingSizes = grace::draw::kLetters.size();

struct Table {
  std::uint32_t face_id;
  float pixel_height;
  float ascent;
  float descent;
  float line_gap;
  const std::vector<GraceUiGlyph>* glyphs;
  const std::vector<GraceUiPair>* pairs;  // null with none (D493)
};

constinit std::vector<unsigned char>* g_notice_data = nullptr;  // the init thread's, then read-only
constinit std::atomic<bool> g_notice_loaded{false};
constinit Table g_tables[kMaxTables] = {};
constinit std::uint32_t g_table_count = 0;
constinit std::uint32_t g_edge_tables = 0;  // of those, soft edges' (D491)
constinit std::uint32_t g_small_tables = 0;  // and smaller sizes' (D548)
constinit std::uint32_t g_pairs = 0;        // every face's pairs that need room (D493), for the log
constinit std::atomic<std::uint32_t> g_generation{0};
constinit ImFont* g_notice_font = nullptr;
constinit bool g_notice_grace = false;
constinit std::vector<unsigned char>* g_menu_data[kMenuFiles] = {};  // the init thread's, then read-only
constinit std::atomic<bool> g_menu_loaded{false};
constinit grace::view::Fonts* g_menu_fonts = nullptr;  // made at the bake, never changed or freed after it
constinit grace::view::Face* g_menu_faces = nullptr;   // kTypeCount of them
// Plain text's table (D267): the serif and display roles in Noto Sans, each from its own bake when Plain text was on at
// the bake, else from the nearest sans role's bake, scaled; every other role as g_menu_fonts has it.
constinit grace::view::Fonts* g_plain_fonts = nullptr;
constinit grace::view::Face* g_plain_faces = nullptr;  // kTypeCount of them, the serif and display roles' only
constinit bool g_plain_baked = false;
// The two tables of a list that stands in the world (D523), for each of its letters' sizes (D544): its roles from their
// own bakes, every other role as the menu's or Plain text's has it.
constinit grace::view::Fonts* g_standing_fonts = nullptr;  // kStandingSizes of them
constinit grace::view::Fonts* g_standing_plain = nullptr;  // and of them
constinit grace::view::Face* g_standing_faces = nullptr;   // kStandingRoles for each of them
constinit std::size_t g_standing_baked = 0;                // how many sizes there are, the large one first
constinit float g_white_u = 0.0f;
constinit float g_white_v = 0.0f;
constinit float g_menu_scale = 0.0f;
constinit grace::view::MapSprites* g_map_sprites = nullptr;  // made at the bake, never changed or freed after it

// The map's marks (D313): a rectangle for every sprite grace-view names for the menu's scale, packed into the atlas
// once its faces are baked; none, with one log line, where the atlas has no room for them all, and the map draws its
// marks as shapes (D312). Before the glyph tables are read, and with nothing drawn yet: a rectangle that grows the
// atlas repacks it, moving the glyphs and the other rectangles.
std::vector<ImFontAtlasRectId> pack_map_sprites(ImFontAtlas* fonts, float scale, bool again) {
  const std::vector<grace::view::MapSpriteShape> shapes = grace::view::map_sprite_shapes(scale);
  std::vector<ImFontAtlasRectId> ids;
  ids.reserve(shapes.size());
  for (const grace::view::MapSpriteShape& shape : shapes) {
    const int side = grace::view::map_sprite_side(shape);
    const ImFontAtlasRectId id = fonts->AddCustomRect(side, side);
    if (id == ImFontAtlasRectId_Invalid) {
      break;
    }
    ids.push_back(id);
  }
  const ImTextureData* texture = fonts->TexData;
  if (ids.size() != shapes.size() || texture == nullptr || texture->Pixels == nullptr ||
      texture->Format != ImTextureFormat_RGBA32) {
    for (const ImFontAtlasRectId id : ids) {
      fonts->RemoveCustomRect(id);
    }
    ids.clear();
    if (!again) {
      log_line("the shared atlas has no room for the map's marks: they are drawn as shapes, the walk's item alone with "
               "its icon");
    }
  }
  return ids;
}

// The marks, drawn as coverage in white once every rectangle is in the atlas.
bool bake_map_sprites(ImFontAtlas* fonts, float scale, const std::vector<ImFontAtlasRectId>& ids) {
  const std::vector<grace::view::MapSpriteShape> shapes = grace::view::map_sprite_shapes(scale);
  ImTextureData* texture = fonts->TexData;
  if (ids.empty() || ids.size() != shapes.size() || texture == nullptr || texture->Pixels == nullptr) {
    return false;
  }
  if (g_map_sprites == nullptr) {
    g_map_sprites = new grace::view::MapSprites();
  }
  *g_map_sprites = grace::view::MapSprites{};
  std::vector<std::uint8_t> coverage;
  for (std::size_t i = 0; i < shapes.size(); ++i) {
    const grace::view::MapSpriteShape& shape = shapes[i];
    ImFontAtlasRect rect;
    if (!fonts->GetCustomRect(ids[i], &rect)) {
      return false;  // not reached: each was packed above; the table stays without a texture, so it is not drawn from
    }
    const int side = grace::view::map_sprite_side(shape);
    coverage.assign(static_cast<std::size_t>(side) * static_cast<std::size_t>(side), 0);
    grace::view::map_sprite_raster(shape, side, coverage);
    for (int y = 0; y < side; ++y) {
      for (int x = 0; x < side; ++x) {
        auto* pixel = static_cast<unsigned char*>(texture->GetPixelsAt(rect.x + x, rect.y + y));
        pixel[0] = 255;
        pixel[1] = 255;
        pixel[2] = 255;
        pixel[3] = coverage[static_cast<std::size_t>(y) * static_cast<std::size_t>(side) + static_cast<std::size_t>(x)];
      }
    }
    const grace::view::Rect uv{rect.uv0.x, rect.uv0.y, rect.uv1.x - rect.uv0.x, rect.uv1.y - rect.uv0.y};
    const grace::view::MapSpriteUv entry = grace::view::map_sprite_uv(shape, side, uv);
    if (shape.orb) {
      g_map_sprites->orbs[shape.size][shape.which] = entry;  // a graph's nodes (D362)
    } else if (shape.icon) {
      g_map_sprites->icons[shape.size][shape.which] = entry;
    } else {
      g_map_sprites->discs[shape.size][shape.which] = entry;
    }
  }
  g_map_sprites->texture = grace::abi::kAtlasTexture;
  return true;
}

// A glyph's own bitmap in the atlas; false where it has none, or none that can be read.
bool bitmap_of(ImTextureData* texture, const ImFontGlyph& glyph, grace::abi::GlyphBitmap& bitmap) {
  if (texture == nullptr || texture->Pixels == nullptr || texture->Format != ImTextureFormat_RGBA32) {
    return false;
  }
  const int left = static_cast<int>(std::lround(glyph.U0 * static_cast<float>(texture->Width)));
  const int top = static_cast<int>(std::lround(glyph.V0 * static_cast<float>(texture->Height)));
  const int right = static_cast<int>(std::lround(glyph.U1 * static_cast<float>(texture->Width)));
  const int bottom = static_cast<int>(std::lround(glyph.V1 * static_cast<float>(texture->Height)));
  if (left < 0 || top < 0 || right <= left || bottom <= top || right > texture->Width || bottom > texture->Height) {
    return false;
  }
  // SAFETY: the glyph's rectangle lies within the texture's pixels, checked above; its coverage is the alpha.
  bitmap.coverage = static_cast<const unsigned char*>(texture->GetPixelsAt(left, top)) + 3;
  bitmap.width = right - left;
  bitmap.height = bottom - top;
  bitmap.step = texture->BytesPerPixel;
  bitmap.pitch = texture->GetPitch();
  bitmap.x0 = glyph.X0;
  bitmap.y0 = glyph.Y0;
  bitmap.x1 = glyph.X1;
  bitmap.y1 = glyph.Y1;
  return true;
}

// The pairs of a bake's glyphs that need room between them (D493), kept for the session, or null with none.
const std::vector<GraceUiPair>* pairs_of(ImFontAtlas* fonts, const ImFontBaked* baked) {
  std::vector<grace::abi::PairGlyph> glyphs;
  glyphs.reserve(static_cast<std::size_t>(baked->Glyphs.Size));
  for (const ImFontGlyph& glyph : baked->Glyphs) {
    grace::abi::PairGlyph one;
    one.code_point = glyph.Codepoint;
    one.advance = glyph.AdvanceX;
    if (bitmap_of(fonts->TexData, glyph, one.bitmap)) {
      glyphs.push_back(one);
    }
  }
  std::stable_sort(glyphs.begin(), glyphs.end(), [](const grace::abi::PairGlyph& a, const grace::abi::PairGlyph& b) {
    return a.code_point < b.code_point;
  });
  glyphs.erase(std::unique(glyphs.begin(), glyphs.end(),
                           [](const grace::abi::PairGlyph& a, const grace::abi::PairGlyph& b) {
                             return a.code_point == b.code_point;
                           }),
               glyphs.end());
  std::vector<GraceUiPair> pairs = grace::abi::glyph_pairs(glyphs, baked->Size);
  g_pairs += static_cast<std::uint32_t>(pairs.size());
  return pairs.empty() ? nullptr : new std::vector<GraceUiPair>(std::move(pairs));
}

// A glyph table kept for the session: its glyphs sorted by code point, its measures the bake's. There is room for it:
// its caller has looked.
void keep_table(const ImFontBaked* baked, std::uint32_t face_id, std::vector<GraceUiGlyph>* glyphs,
                const std::vector<GraceUiPair>* pairs) {
  std::stable_sort(glyphs->begin(), glyphs->end(),
                   [](const GraceUiGlyph& a, const GraceUiGlyph& b) { return a.code_point < b.code_point; });
  glyphs->erase(std::unique(glyphs->begin(), glyphs->end(),
                            [](const GraceUiGlyph& a, const GraceUiGlyph& b) { return a.code_point == b.code_point; }),
                glyphs->end());
  Table& table = g_tables[g_table_count++];
  table.face_id = face_id;
  table.pixel_height = baked->Size;
  table.ascent = baked->Ascent;
  table.descent = baked->Descent;
  table.line_gap = std::max(0.0f, baked->Size - (baked->Ascent - baked->Descent));
  table.glyphs = glyphs;
  table.pairs = pairs;
}

// A mod's face whose soft edges are baked beside it (D491): each glyph that draws something, with its edge's quad and
// its rectangle in the atlas.
struct EdgedGlyph {
  int glyph = 0;  // its place among the bake's glyphs
  grace::abi::EdgeQuad quad;
  ImFontAtlasRectId rect = ImFontAtlasRectId_Invalid;
};
struct EdgedFace {
  std::uint32_t face_id = 0;
  ImFontBaked* baked = nullptr;
  bool no_room = false;
  std::vector<EdgedGlyph> glyphs;
};

// The edges' rectangles, packed once the atlas's glyphs are baked. A rectangle that grows the atlas repacks it, so
// nothing is drawn or read until every one is in. A face whose edges find no room has none, with one log line: its
// glyphs stay. `again`: the atlas is then baked once more with more room, and nothing is said yet.
EdgedFace pack_edges(ImFontAtlas* fonts, ImFont* font, std::uint32_t face_id, bool again) {
  EdgedFace edged;
  edged.face_id = face_id;
  edged.baked = font != nullptr ? font->GetFontBaked(font->LegacySize) : nullptr;
  if (edged.baked == nullptr) {
    return edged;
  }
  const float pixels = edged.baked->Size;
  edged.glyphs.reserve(static_cast<std::size_t>(edged.baked->Glyphs.Size));
  for (int i = 0; i < edged.baked->Glyphs.Size; ++i) {
    const ImFontGlyph& glyph = edged.baked->Glyphs[i];
    const grace::abi::EdgeQuad quad = grace::abi::edge_quad(glyph.X0, glyph.Y0, glyph.X1, glyph.Y1, pixels);
    if (quad.width == 0) {
      continue;  // a space
    }
    const ImFontAtlasRectId rect = fonts->AddCustomRect(quad.width, quad.height);
    if (rect == ImFontAtlasRectId_Invalid) {
      for (const EdgedGlyph& packed : edged.glyphs) {
        fonts->RemoveCustomRect(packed.rect);
      }
      edged.glyphs.clear();
      edged.baked = nullptr;
      edged.no_room = true;
      if (!again) {
        log_line("the shared atlas has no room for the soft edges of face %u: its mod draws without them (D491)",
                 face_id);
      }
      return edged;
    }
    edged.glyphs.push_back(EdgedGlyph{i, quad, rect});
  }
  return edged;
}

// The edges' coverage, each from its glyph's own in the atlas, in white as the glyphs are; then their glyph table.
void bake_edges(ImFontAtlas* fonts, const EdgedFace& edged, std::vector<float>& scratch,
                std::vector<unsigned char>& coverage) {
  ImTextureData* texture = fonts->TexData;
  if (edged.baked == nullptr || g_table_count >= kMaxTables || texture == nullptr || texture->Pixels == nullptr ||
      texture->Format != ImTextureFormat_RGBA32) {
    return;
  }
  const float pixels = edged.baked->Size;
  auto* glyphs = new std::vector<GraceUiGlyph>();
  glyphs->reserve(static_cast<std::size_t>(edged.baked->Glyphs.Size));
  std::size_t next = 0;
  for (int i = 0; i < edged.baked->Glyphs.Size; ++i) {
    const ImFontGlyph& glyph = edged.baked->Glyphs[i];
    GraceUiGlyph edge{glyph.Codepoint, glyph.AdvanceX, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    ImFontAtlasRect rect;
    if (next < edged.glyphs.size() && edged.glyphs[next].glyph == i) {
      const EdgedGlyph& packed = edged.glyphs[next++];
      grace::abi::GlyphBitmap bitmap;
      if (fonts->GetCustomRect(packed.rect, &rect) && bitmap_of(texture, glyph, bitmap)) {
        grace::abi::edge_raster(bitmap, packed.quad, pixels, scratch, coverage);
        for (int y = 0; y < packed.quad.height; ++y) {
          for (int x = 0; x < packed.quad.width; ++x) {
            auto* pixel = static_cast<unsigned char*>(texture->GetPixelsAt(rect.x + x, rect.y + y));
            pixel[0] = 255;
            pixel[1] = 255;
            pixel[2] = 255;
            pixel[3] = coverage[static_cast<std::size_t>(y) * static_cast<std::size_t>(packed.quad.width) +
                                static_cast<std::size_t>(x)];
          }
        }
        edge = GraceUiGlyph{glyph.Codepoint, glyph.AdvanceX, packed.quad.x0, packed.quad.y0, packed.quad.x1,
                            packed.quad.y1, rect.uv0.x, rect.uv0.y, rect.uv1.x, rect.uv1.y};
      }
    }
    glyphs->push_back(edge);
  }
  const std::vector<GraceUiPair>* pairs = nullptr;  // its face's own
  for (std::uint32_t i = 0; i < g_table_count; ++i) {
    pairs = g_tables[i].face_id == edged.face_id ? g_tables[i].pairs : pairs;
  }
  keep_table(edged.baked, GRACEUI_FACE_EDGES_OF(edged.face_id), glyphs, pairs);
  ++g_edge_tables;
}

// GraceUI's folder (the folder of graceui.dll), with its last separator.
bool own_folder(std::vector<wchar_t>& path, DWORD& length) {
  HMODULE module = nullptr;
  // SAFETY: the address of a function in this module, read only to find the module; no reference is taken.
  if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          reinterpret_cast<LPCWSTR>(&own_folder), &module)) {
    return false;
  }
  path.assign(kPathUnits, L'\0');
  length = GetModuleFileNameW(module, path.data(), kPathUnits);
  if (length == 0 || length >= kPathUnits) {
    return false;
  }
  while (length > 0 && path[length - 1] != L'\\' && path[length - 1] != L'/') {
    --length;
  }
  return length > 0;
}

// The whole file, if it is no larger than a face may be.
bool read_font_file(const wchar_t* path, std::vector<unsigned char>& out) {
  const HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    return false;
  }
  LARGE_INTEGER size{};
  bool ok = GetFileSizeEx(file, &size) && size.QuadPart > 0 &&
            static_cast<std::uint64_t>(size.QuadPart) <= grace::abi::kFaceBytesMax;
  if (ok) {
    out.resize(static_cast<std::size_t>(size.QuadPart));
    DWORD read = 0;
    ok = ReadFile(file, out.data(), static_cast<DWORD>(out.size()), &read, nullptr) && read == out.size();
  }
  CloseHandle(file);
  return ok;
}

ImFontConfig face_config() {
  ImFontConfig config;
  config.FontDataOwnedByAtlas = false;  // the data is GraceUI's or the registry's, kept for the session
  config.OversampleH = 2;
  config.OversampleV = 1;
  return config;
}

// A face's glyph table, made once from its bake at its own size.
void add_table(ImFontAtlas* fonts, ImFont* font, std::uint32_t face_id) {
  if (font == nullptr || g_table_count >= kMaxTables) {
    return;
  }
  ImFontBaked* baked = font->GetFontBaked(font->LegacySize);
  if (baked == nullptr) {
    return;
  }
  auto* glyphs = new std::vector<GraceUiGlyph>();
  glyphs->reserve(static_cast<std::size_t>(baked->Glyphs.Size));
  for (const ImFontGlyph& glyph : baked->Glyphs) {
    glyphs->push_back(GraceUiGlyph{glyph.Codepoint, glyph.AdvanceX, glyph.X0, glyph.Y0, glyph.X1, glyph.Y1, glyph.U0,
                                   glyph.V0, glyph.U1, glyph.V1});
  }
  keep_table(baked, face_id, glyphs, pairs_of(fonts, baked));
}

// One of a mod's face's smaller sizes (D548), with the face's own measures in proportion, as make_small_face below does for
// a list's: what a mod laid out by one of them stands as it did by another.
void add_small_table(ImFont* font, std::uint32_t face_id, std::uint32_t step) {
  ImFontBaked* const baked = font != nullptr ? font->GetFontBaked(font->LegacySize) : nullptr;
  const auto end = g_tables + g_table_count;
  const auto own = std::find_if(g_tables, end, [&](const Table& table) { return table.face_id == face_id; });
  if (baked == nullptr || own == end || g_table_count >= kMaxTables || own->pixel_height <= 0) {
    return;
  }
  const float times = baked->Size / own->pixel_height;
  const float down = std::round(own->ascent) * times - std::round(baked->Ascent);
  auto* glyphs = new std::vector<GraceUiGlyph>();
  glyphs->reserve(own->glyphs->size());
  for (const GraceUiGlyph& as : *own->glyphs) {
    GraceUiGlyph one{as.code_point, as.advance * times, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    if (const ImFontGlyph* const glyph = baked->FindGlyphNoFallback(static_cast<ImWchar>(as.code_point))) {
      one = GraceUiGlyph{as.code_point, one.advance, glyph->X0, glyph->Y0 + down, glyph->X1, glyph->Y1 + down,
                         glyph->U0, glyph->V0, glyph->U1, glyph->V1};
    }
    glyphs->push_back(one);
  }
  std::vector<GraceUiPair>* pairs = nullptr;
  if (own->pairs != nullptr) {
    pairs = new std::vector<GraceUiPair>(*own->pairs);
    for (GraceUiPair& pair : *pairs) {
      pair.room *= times;
    }
  }
  g_tables[g_table_count++] = Table{GRACEUI_FACE_SMALLER_OF(face_id, step), baked->Size, own->ascent * times,
                                    own->descent * times, own->line_gap * times, glyphs, pairs};
  ++g_small_tables;
}

// A menu face from its bake, for grace-view's text layout: its glyphs copied once, sorted by code point.
void make_menu_face(ImFontAtlas* fonts, ImFont* font, grace::view::Face& face) {
  ImFontBaked* baked = font != nullptr ? font->GetFontBaked(font->LegacySize) : nullptr;
  if (baked == nullptr) {
    return;
  }
  auto* glyphs = new std::vector<grace::view::Glyph>();
  glyphs->reserve(static_cast<std::size_t>(baked->Glyphs.Size));
  for (const ImFontGlyph& glyph : baked->Glyphs) {
    glyphs->push_back(grace::view::Glyph{glyph.Codepoint, glyph.AdvanceX, glyph.X0, glyph.Y0, glyph.X1, glyph.Y1,
                                         glyph.U0, glyph.V0, glyph.U1, glyph.V1});
  }
  std::stable_sort(glyphs->begin(), glyphs->end(), [](const grace::view::Glyph& a, const grace::view::Glyph& b) {
    return a.code_point < b.code_point;
  });
  glyphs->erase(std::unique(glyphs->begin(), glyphs->end(),
                            [](const grace::view::Glyph& a, const grace::view::Glyph& b) {
                              return a.code_point == b.code_point;
                            }),
                glyphs->end());
  face.pixel_height = baked->Size;
  face.ascent = baked->Ascent;
  face.descent = baked->Descent;
  face.texture = grace::abi::kAtlasTexture;
  face.glyphs = std::span<const grace::view::Glyph>(glyphs->data(), glyphs->size());
  if (const std::vector<GraceUiPair>* measured = pairs_of(fonts, baked)) {
    auto* pairs = new std::vector<grace::view::Pair>();
    pairs->reserve(measured->size());
    for (const GraceUiPair& pair : *measured) {
      pairs->push_back(grace::view::Pair{pair.first, pair.second, pair.room, pair.joined});
    }
    delete measured;
    face.pairs = std::span<const grace::view::Pair>(pairs->data(), pairs->size());
    face.pairs_at = *new std::vector<std::uint32_t>(grace::view::index_pairs(face.glyphs, face.pairs));
  }
}

// One of a standing list's smaller bakes, laid out just as its large one is (D544): the same room between its letters and
// the same line under them, so that nothing in a list moves when the other is taken. Dear ImGui rounds a bake's line to
// whole pixels, and a small bake's pairs are measured too coarsely to be told apart from the large one's.
void make_small_face(ImFont* font, const grace::view::Face& large, grace::view::Face& face) {
  ImFontBaked* baked = font != nullptr ? font->GetFontBaked(font->LegacySize) : nullptr;
  if (baked == nullptr || large.glyphs.empty() || large.pixel_height <= 0) {
    return;
  }
  const float times = baked->Size / large.pixel_height;
  const float down = std::round(large.ascent) * times - std::round(baked->Ascent);
  auto* glyphs = new std::vector<grace::view::Glyph>();
  glyphs->reserve(large.glyphs.size());
  for (const grace::view::Glyph& as : large.glyphs) {
    const ImFontGlyph* const glyph = baked->FindGlyphNoFallback(static_cast<ImWchar>(as.code_point));
    if (glyph != nullptr) {
      glyphs->push_back(grace::view::Glyph{as.code_point, as.advance * times, glyph->X0, glyph->Y0 + down, glyph->X1,
                                           glyph->Y1 + down, glyph->U0, glyph->V0, glyph->U1, glyph->V1});
    }
  }
  face.pixel_height = baked->Size;
  face.ascent = large.ascent * times;
  face.descent = large.descent * times;
  face.texture = grace::abi::kAtlasTexture;
  face.glyphs = std::span<const grace::view::Glyph>(glyphs->data(), glyphs->size());
  auto* pairs = new std::vector<grace::view::Pair>(large.pairs.begin(), large.pairs.end());
  for (grace::view::Pair& pair : *pairs) {
    pair.room *= times;
  }
  face.pairs = std::span<const grace::view::Pair>(pairs->data(), pairs->size());
  face.pairs_at = *new std::vector<std::uint32_t>(grace::view::index_pairs(face.glyphs, face.pairs));
}

void load_menu_fonts(const std::vector<wchar_t>& folder_path, DWORD folder) {
  bool any = false;
  for (int i = 0; i < kMenuFiles; ++i) {
    std::vector<wchar_t> path(folder_path.begin(), folder_path.begin() + folder);
    const std::wstring_view name(kMenuPaths[i]);
    path.insert(path.end(), name.begin(), name.end());
    path.push_back(L'\0');
    if (folder::failed(kMenuNames[i])) {
      continue;  // it does not match graceui.toml, and its check said so (D335): left out as a missing one is
    }
    auto* data = new std::vector<unsigned char>();
    if (!read_font_file(path.data(), *data) || grace::abi::font_fault(data->data(), data->size()) != nullptr) {
      delete data;
      log_line("%s is missing or not a font stb_truetype can read safely (D329): the menu draws its roles in Noto Sans "
               "Regular", kMenuNames[i]);
      continue;
    }
    g_menu_data[i] = data;
    any = true;
  }
  g_menu_loaded.store(any, std::memory_order_release);
}

}  // namespace

void load_own_fonts() noexcept {
  try {
    std::vector<wchar_t> path;
    DWORD folder = 0;
    if (!own_folder(path, folder)) {
      log_line("GraceUI's own folder could not be named: notices use Dear ImGui's own font");
      return;
    }
    path.resize(folder);
    load_menu_fonts(path, folder);
    path.insert(path.end(), std::begin(kNoticeFile), std::end(kNoticeFile));  // with its terminating NUL
    if (folder::failed(kNoticeFileName)) {
      log_line("%s does not match graceui.toml (D335): notices use Dear ImGui's own font", kNoticeFileName);
      return;
    }
    auto* data = new std::vector<unsigned char>();
    if (!read_font_file(path.data(), *data) || grace::abi::font_fault(data->data(), data->size()) != nullptr) {
      delete data;
      log_line("%s is missing or not a font stb_truetype can read safely (D329): notices use Dear ImGui's own font",
               kNoticeFileName);
      return;
    }
    g_notice_data = data;
    g_notice_loaded.store(true, std::memory_order_release);
  } catch (...) {
    log_line("GraceUI's own fonts could not be read (an exception): notices use Dear ImGui's own font");
  }
}

#if defined(GRACEUI_TEST_EXPORTS)
namespace {
constinit std::atomic<std::uint32_t> g_test_limit{0};
}  // namespace
void test_set_limit(std::uint32_t side) noexcept { g_test_limit.store(side, std::memory_order_relaxed); }
#endif

bool bake(ImFontAtlas* fonts, std::uint32_t mod_faces, float menu_scale, float content_scale, bool plain,
          std::uint32_t standing, bool smaller_too) {
  grace::abi::Registry& registry = session::registry();  // sealed by the present thread before this runs (D80)
  // A fresh start: an earlier attempt that failed left nothing GraceUI keeps.
  g_table_count = 0;
  g_edge_tables = 0;
  g_small_tables = 0;
  g_pairs = 0;
  g_notice_font = nullptr;
  g_notice_grace = false;
#if defined(GRACEUI_TEST_EXPORTS)
  if (const std::uint32_t side = g_test_limit.load(std::memory_order_relaxed); side != 0) {
    fonts->TexMaxWidth = static_cast<int>(side);
    fonts->TexMaxHeight = static_cast<int>(side);
  }
#endif

  // GraceUI's own face first: Dear ImGui's default font is the first added.
  if (g_notice_loaded.load(std::memory_order_acquire)) {
    const ImFontConfig config = face_config();
    // SAFETY: Dear ImGui reads the data and keeps the pointer; it never writes or frees it (FontDataOwnedByAtlas).
    g_notice_font = fonts->AddFontFromMemoryTTF(g_notice_data->data(), static_cast<int>(g_notice_data->size()),
                                                kNoticeFacePixels, &config, grace::abi::default_ranges());
    g_notice_grace = g_notice_font != nullptr;
  }
  if (g_notice_font == nullptr) {
    g_notice_font = fonts->AddFontDefaultBitmap();
  }

  // The menu's faces (D167): one for each type role, at its size times the effective scale, each from its file, or from
  // Noto Sans Regular where its own is missing; left out when the menu's faces are not asked for or not loaded.
  ImFont* menu_fonts[grace::tokens::kTypeCount] = {};
  const bool menu = menu_scale > 0.0f && g_menu_loaded.load(std::memory_order_acquire) &&
                    (g_menu_data[noto_regular] != nullptr || g_notice_loaded.load(std::memory_order_acquire));
  if (menu) {
    for (int role = 0; role < grace::tokens::kTypeCount; ++role) {
      const grace::tokens::Type& type = grace::tokens::kTypes[role];
      MenuFile file = menu_file(type);
      const std::vector<unsigned char>* data = g_menu_data[file];
      if (data == nullptr) {
        data = g_menu_data[noto_regular] != nullptr ? g_menu_data[noto_regular] : g_notice_data;
        file = noto_regular;
      }
      const ImFontConfig config = face_config();
      const float pixels = std::clamp(type.size * menu_scale, 6.0f, 128.0f);
      // SAFETY: as above: GraceUI's own file, read by the init thread and kept for the session.
      menu_fonts[role] = fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(data->data()),
                                                     static_cast<int>(data->size()), pixels, &config, kMenuRanges);
      if (const std::vector<unsigned char>* mono = g_menu_data[noto_mono];
          menu_fonts[role] != nullptr && !has_arrows(file) && mono != nullptr) {
        ImFontConfig merge = face_config();
        merge.MergeMode = true;
        // SAFETY: as above.
        fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(mono->data()), static_cast<int>(mono->size()), pixels,
                                    &merge, kArrowRanges);
      }
    }
  }
  // Plain text's faces (§3.4, D267), only when it is on at the bake: the serif and display roles once more, in Noto
  // Sans at their own sizes, a role that shares another's file and size sharing its bake (prose and rail). The atlas
  // that holds them is held to §3.16's largest budget, 4096 by 4096: past it this attempt fails, and the caller's next
  // leaves them out.
  ImFont* plain_fonts[grace::tokens::kTypeCount] = {};
  if (menu && plain) {
    fonts->TexMaxWidth = std::min(fonts->TexMaxWidth, kPlainAtlasMax);
    fonts->TexMaxHeight = std::min(fonts->TexMaxHeight, kPlainAtlasMax);
    for (int role = 0; role < grace::tokens::kTypeCount; ++role) {
      const grace::tokens::Type& type = grace::tokens::kTypes[role];
      if (!serif_role(type)) {
        continue;
      }
      const MenuFile file = plain_file(type);
      const float pixels = std::clamp(type.size * menu_scale, 6.0f, 128.0f);
      for (int earlier = 0; earlier < role && plain_fonts[role] == nullptr; ++earlier) {
        const grace::tokens::Type& other = grace::tokens::kTypes[earlier];
        if (plain_fonts[earlier] != nullptr && plain_file(other) == file && other.size == type.size) {
          plain_fonts[role] = plain_fonts[earlier];
        }
      }
      const std::vector<unsigned char>* data = g_menu_data[file] != nullptr ? g_menu_data[file] : g_menu_data[noto_regular];
      if (plain_fonts[role] != nullptr || data == nullptr) {
        continue;
      }
      const ImFontConfig config = face_config();
      // SAFETY: as above.
      plain_fonts[role] = fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(data->data()),
                                                      static_cast<int>(data->size()), pixels, &config, kMenuRanges);
      if (const std::vector<unsigned char>* mono = g_menu_data[noto_mono]; plain_fonts[role] != nullptr && mono != nullptr) {
        ImFontConfig merge = face_config();
        merge.MergeMode = true;
        // SAFETY: as above.
        fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(mono->data()), static_cast<int>(mono->size()), pixels,
                                    &merge, kArrowRanges);
      }
    }
  }

  // The larger letters of a list in the world (D523), and its smaller ones (D544), held to the same budget.
  ImFont* standing_fonts[kStandingSizes][std::size(kStandingRoles)] = {};
  g_standing_baked = 0;
  const std::size_t sizes = !menu || standing == 0 ? 0 : smaller_too ? kStandingSizes : 1;
  if (sizes != 0) {
    fonts->TexMaxWidth = std::min(fonts->TexMaxWidth, kPlainAtlasMax);
    fonts->TexMaxHeight = std::min(fonts->TexMaxHeight, kPlainAtlasMax);
  }
  for (std::size_t at = 0; at < sizes; ++at) {
    for (std::size_t k = 0; k < standing; ++k) {
      const grace::tokens::Type& type = grace::tokens::kTypes[static_cast<std::size_t>(kStandingRoles[k])];
      // A number's letters there are Noto Sans, whose figures are all as wide as each other: its mono strikes its noughts
      // through, and seen small a 0 then reads as an 8 (D544).
      const MenuFile file = kStandingRoles[k] == grace::tokens::TypeRole::num ? noto_regular : menu_file(type);
      const std::vector<unsigned char>* data = g_menu_data[file];
      if (data == nullptr) {
        continue;  // its role keeps the ordinary bake, which says what is missing
      }
      const float size = type.size * menu_scale;
      const float pixels =
          at == 0 ? std::clamp(std::min(size * kStandingTimes, std::max(size, kStandingPixels)), 6.0f, 128.0f)
                  : std::clamp(size * grace::draw::kLetters[at], 4.0f, 128.0f);
      ImFontConfig config = face_config();
      config.OversampleH = at == 0 ? 1 : 2;
      config.OversampleV = at == 0 ? 1 : 2;
      // SAFETY: as above.
      standing_fonts[at][k] = fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(data->data()),
                                                          static_cast<int>(data->size()), pixels, &config, kMenuRanges);
      if (const std::vector<unsigned char>* mono = g_menu_data[noto_mono];
          standing_fonts[at][k] != nullptr && !has_arrows(file) && mono != nullptr) {
        config.MergeMode = true;
        // SAFETY: as above.
        fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(mono->data()), static_cast<int>(mono->size()), pixels,
                                    &config, kArrowRanges);
      }
    }
  }

  // The mods' faces, in registration order. A file Dear ImGui cannot parse is a mod's error, not GraceUI's: while they
  // are added, its recoverable errors are logged and answered rather than thrown (D121 stays for everything else).
  ImFont* mod_fonts[grace::abi::kMaxFaces] = {};
  std::uint32_t mod_ids[grace::abi::kMaxFaces] = {};
  bool mod_edged[grace::abi::kMaxFaces] = {};
  ImFont* mod_small[grace::abi::kMaxFaces][std::size(kSmaller)] = {};  // (D548)
  bool any_small = false;
  std::uint32_t mod_count = 0;
  ImGuiIO& io = ImGui::GetIO();
  const bool asserts = io.ConfigErrorRecoveryEnableAssert;
  io.ConfigErrorRecoveryEnableAssert = false;
  grace::abi::FaceData face;
  std::uint32_t i = 0;
  for (; i < mod_faces && registry.face(i, face) && mod_count < grace::abi::kMaxFaces; ++i) {
    const ImFontConfig config = face_config();
    const std::uint32_t* ranges = face.ranges->empty() ? grace::abi::default_ranges() : face.ranges->data();
    // A scaled face at its pixel height times the content scale (D180); any other at its pixel height.
    const float pixels = face.scaled ? std::clamp(std::round(face.pixel_height * content_scale),
                                                  grace::abi::kFacePixelsMin, grace::abi::kFacePixelsMax)
                                     : face.pixel_height;
    // SAFETY: as above; the registry keeps the face's data and ranges for the session once its table is sealed.
    ImFont* font = fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(face.data->data()),
                                               static_cast<int>(face.data->size()), pixels, &config, ranges);
    if (font == nullptr) {
      log_line("face %u could not be loaded from its mod's file: it is left out of the atlas", face.id);
      continue;
    }
    mod_fonts[mod_count] = font;
    mod_ids[mod_count] = face.id;
    mod_edged[mod_count] = face.edged;
    for (std::size_t step = 0; smaller_too && face.smaller && step < std::size(kSmaller); ++step) {
      if (!any_small) {
        fonts->TexMaxWidth = std::min(fonts->TexMaxWidth, kPlainAtlasMax);
        fonts->TexMaxHeight = std::min(fonts->TexMaxHeight, kPlainAtlasMax);
        any_small = true;
      }
      // As the face itself is baked: twice the samples down, as a tilted list's letters have (D544), made these paler.
      const ImFontConfig less = face_config();
      // SAFETY: as above.
      mod_small[mod_count][step] = fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(face.data->data()),
                                                               static_cast<int>(face.data->size()),
                                                               std::max(pixels * kSmaller[step], 4.0f), &less, ranges);
    }
    ++mod_count;
  }
  io.ConfigErrorRecoveryEnableAssert = asserts;
  if (registry.face(i, face)) {
    log_line("the shared atlas leaves out the mods' faces from face %u on: they did not fit in one bake", face.id);
  }

  ImFontAtlasBuildMain(fonts);  // static mode (D117): every glyph of every range baked now, at each face's own size
  // The map's marks (D313) and the mods' faces' soft edges (D491): every rectangle first, since one that grows the
  // atlas moves the others, the marks before the edges where room is short; then what is drawn in them, before the
  // tables.
  // What finds no room has it once the smaller letters are left out (D546), a list's and the mods' faces' (D548).
  const bool again = sizes > 1 || any_small;
  const std::vector<ImFontAtlasRectId> marks =
      menu ? pack_map_sprites(fonts, menu_scale, again) : std::vector<ImFontAtlasRectId>();
  std::vector<EdgedFace> edges;
  for (std::uint32_t k = 0; k < mod_count; ++k) {
    if (mod_edged[k]) {
      edges.push_back(pack_edges(fonts, mod_fonts[k], mod_ids[k], again));
    }
  }
  if (again && ((menu && marks.empty()) ||
                std::any_of(edges.begin(), edges.end(), [](const EdgedFace& face) { return face.no_room; }))) {
    return false;
  }
  const bool sprites = menu && bake_map_sprites(fonts, menu_scale, marks);
  // Marks or edges that did not fit grew the texture, which repacks every glyph into a new one and leaves the atlas
  // marked as not built; with no texture path of the renderer's (D117) Dear ImGui would then refuse the first frame.
  // The new texture holds every glyph and every mark, and GraceUI uploads it whole: it is built (0.2.137's italic face
  // made the menu's atlas full enough to grow at a small display).
  if (fonts->TexData != nullptr && fonts->TexData->Pixels != nullptr) {
    fonts->TexIsBuilt = true;
  }
  add_table(fonts, g_notice_font, kNoticeFace);
  for (std::uint32_t i = 0; i < mod_count; ++i) {
    add_table(fonts, mod_fonts[i], mod_ids[i]);
    for (std::uint32_t step = 0; step < std::size(kSmaller); ++step) {
      add_small_table(mod_small[i][step], mod_ids[i], step + 1);
    }
  }
  if (g_small_tables > 0) {
    log_line("the atlas holds %u of the mods' faces in three smaller sizes too (D548)",
             g_small_tables / static_cast<std::uint32_t>(std::size(kSmaller)));
  }
  if (!edges.empty()) {
    std::vector<float> scratch;
    std::vector<unsigned char> coverage;
    for (const EdgedFace& edged : edges) {
      bake_edges(fonts, edged, scratch, coverage);
    }
    if (g_edge_tables > 0) {
      log_line("the atlas holds the soft edges of %u of the mods' faces", g_edge_tables);
    }
  }
  g_white_u = fonts->TexUvWhitePixel.x;
  g_white_v = fonts->TexUvWhitePixel.y;
  if (menu) {
    if (g_menu_faces == nullptr) {
      g_menu_faces = new grace::view::Face[grace::tokens::kTypeCount]();
      g_menu_fonts = new grace::view::Fonts();
    }
    bool whole = true;
    for (int role = 0; role < grace::tokens::kTypeCount; ++role) {
      g_menu_faces[role] = grace::view::Face{};
      make_menu_face(fonts, menu_fonts[role], g_menu_faces[role]);
      whole = whole && !g_menu_faces[role].glyphs.empty();
      g_menu_fonts->by_role[static_cast<std::size_t>(role)] = &g_menu_faces[role];
    }
    g_menu_fonts->generation = 1;
    g_menu_fonts->map_sprites = sprites ? g_map_sprites : nullptr;  // Plain text's table copies it (D313)
    // Plain text's table (D267): a serif or display role from its own plain bake, or from the sans role of the same
    // weight nearest its size (a larger one on a tie), scaled, until a bake with Plain text on.
    if (g_plain_faces == nullptr) {
      g_plain_faces = new grace::view::Face[grace::tokens::kTypeCount]();
      g_plain_fonts = new grace::view::Fonts();
    }
    *g_plain_fonts = *g_menu_fonts;
    g_plain_baked = false;
    bool plain_whole = plain;
    for (int role = 0; role < grace::tokens::kTypeCount; ++role) {
      const grace::tokens::Type& type = grace::tokens::kTypes[role];
      g_plain_faces[role] = grace::view::Face{};
      if (!serif_role(type)) {
        continue;
      }
      if (plain_fonts[role] != nullptr) {
        for (int earlier = 0; earlier < role; ++earlier) {
          if (plain_fonts[earlier] == plain_fonts[role]) {
            g_plain_fonts->by_role[static_cast<std::size_t>(role)] = g_plain_fonts->by_role[static_cast<std::size_t>(earlier)];
          }
        }
        if (g_plain_fonts->by_role[static_cast<std::size_t>(role)] == &g_menu_faces[role]) {
          make_menu_face(fonts, plain_fonts[role], g_plain_faces[role]);
          if (!g_plain_faces[role].glyphs.empty()) {
            g_plain_fonts->by_role[static_cast<std::size_t>(role)] = &g_plain_faces[role];
            continue;
          }
        } else {
          continue;
        }
      }
      plain_whole = false;
      const bool semibold = plain_file(type) == noto_semibold;
      int nearest = -1;
      for (int other = 0; other < grace::tokens::kTypeCount; ++other) {
        const grace::tokens::Type& sans = grace::tokens::kTypes[other];
        if (sans.font != grace::tokens::Font::sans || (sans.weight >= 600) != semibold) {
          continue;
        }
        const float gap = std::fabs(sans.size - type.size);
        if (nearest < 0 || gap < std::fabs(grace::tokens::kTypes[nearest].size - type.size) ||
            (gap == std::fabs(grace::tokens::kTypes[nearest].size - type.size) && sans.size > grace::tokens::kTypes[nearest].size)) {
          nearest = other;
        }
      }
      if (nearest >= 0) {
        g_plain_fonts->by_role[static_cast<std::size_t>(role)] = &g_menu_faces[nearest];
      }
    }
    g_plain_baked = plain && plain_whole;
    if (plain) {
      log_line(g_plain_baked ? "the menu's Plain text faces were baked too (Noto Sans for its serif roles)"
                             : "the menu's Plain text faces could not all be baked: its serif roles take the nearest "
                               "Noto Sans, scaled");
    }
    if (sizes != 0 && g_standing_faces == nullptr) {
      g_standing_faces = new grace::view::Face[kStandingSizes * std::size(kStandingRoles)]();
      g_standing_fonts = new grace::view::Fonts[kStandingSizes]();
      g_standing_plain = new grace::view::Fonts[kStandingSizes]();
    }
    bool all = true;
    for (std::size_t at = 0; at < sizes; ++at) {
      grace::view::Fonts& own_look = g_standing_fonts[at];
      grace::view::Fonts& plain_look = g_standing_plain[at];
      own_look = *g_menu_fonts;
      plain_look = *g_plain_fonts;
      const auto take = [](grace::view::Fonts& table, grace::tokens::TypeRole role, const grace::view::Face& face) {
        table.by_role[static_cast<std::size_t>(role)] = &face;
      };
      for (std::size_t k = 0; k < standing; ++k) {
        grace::view::Face& face = g_standing_faces[at * std::size(kStandingRoles) + k];
        face = grace::view::Face{};
        if (at == 0) {
          make_menu_face(fonts, standing_fonts[at][k], face);
        } else {
          make_small_face(standing_fonts[at][k], g_standing_faces[k], face);
        }
        if (face.glyphs.empty()) {
          all = false;
          continue;
        }
        const grace::tokens::TypeRole role = kStandingRoles[k];
        take(own_look, role, face);
        if (!serif_role(grace::tokens::kTypes[static_cast<std::size_t>(role)])) {
          take(plain_look, role, face);
        }
        if (role == grace::tokens::TypeRole::ui) {
          take(own_look, grace::tokens::TypeRole::ui_sm, face);  // the same file, a little smaller
          take(plain_look, grace::tokens::TypeRole::ui_sm, face);
          take(plain_look, grace::tokens::TypeRole::prose, face);
        }
        if (role == grace::tokens::TypeRole::tab) {
          take(plain_look, grace::tokens::TypeRole::display_md, face);  // Plain text's titles are Noto Sans SemiBold
          take(plain_look, grace::tokens::TypeRole::title, face);
        }
      }
    }
    g_standing_baked = sizes;
    if (sizes != 0) {
      log_line("the letters of lists in the world were baked too, larger (D523)%s%s",
               sizes > 1 ? " and in three smaller sizes (D544)" : "", all ? "" : ", where their files are there");
    }
    g_menu_scale = whole ? menu_scale : 0.0f;
    if (!whole) {
      log_line("the menu's faces could not all be baked");
    }
  }
  g_generation.store(1, std::memory_order_release);
  log_line("%u pairs of characters that would run into each other are set apart in the faces baked (D493)", g_pairs);
  log_line("the atlas holds %s, %s and %u of the mods' faces",
           g_notice_grace ? "GraceUI's notices' face" : "Dear ImGui's own font for notices",
           g_menu_scale > 0.0f ? "the menu's eleven" : "none of the menu's", mod_count);
  if (menu_lack() == MenuLack::files) {
    log_line("the menu cannot open this session: fonts/NotoSans-Regular.ttf in GraceUI's folder is missing or damaged "
             "(D484)");
  } else if (menu_lack() == MenuLack::room) {
    log_line("the menu cannot open this session: its faces found no room in the atlas (D484)");
  }
  return true;
}

std::uint32_t generation() noexcept { return g_generation.load(std::memory_order_acquire); }

bool glyph_table(std::uint32_t face_id, GraceUiGlyphTable& out) noexcept {
  if (g_generation.load(std::memory_order_acquire) == 0) {
    return false;
  }
  for (std::uint32_t i = 0; i < g_table_count; ++i) {
    const Table& table = g_tables[i];
    if (table.face_id == face_id) {
      out.generation = 1;
      out.face_id = face_id;
      out.glyph_count = static_cast<std::uint32_t>(table.glyphs->size());
      out.pixel_height = table.pixel_height;
      out.ascent = table.ascent;
      out.descent = table.descent;
      out.line_gap = table.line_gap;
      out.atlas = grace::abi::kAtlasTexture;
      out.glyphs = table.glyphs->data();
      out.pair_count = table.pairs != nullptr ? static_cast<std::uint32_t>(table.pairs->size()) : 0;
      out.pairs = table.pairs != nullptr ? table.pairs->data() : nullptr;
      return true;
    }
  }
  return false;
}

ImFont* notice_font() noexcept { return g_notice_font; }
bool notice_face_is_grace() noexcept { return g_generation.load(std::memory_order_acquire) != 0 && g_notice_grace; }
float notice_room(std::uint32_t first, std::uint32_t second) noexcept {
  if (!notice_face_is_grace() || g_table_count == 0 || g_tables[0].face_id != kNoticeFace ||
      g_tables[0].pairs == nullptr) {
    return 0.0f;
  }
  const std::vector<GraceUiPair>& pairs = *g_tables[0].pairs;
  const auto it = std::lower_bound(pairs.begin(), pairs.end(), GraceUiPair{first, second, 0.0f, 0},
                                   [](const GraceUiPair& a, const GraceUiPair& b) {
                                     return a.first != b.first ? a.first < b.first : a.second < b.second;
                                   });
  return it != pairs.end() && it->first == first && it->second == second ? it->room : 0.0f;
}
std::uint32_t faces_baked() noexcept {
  return g_generation.load(std::memory_order_acquire) != 0 ? g_table_count - g_edge_tables - g_small_tables : 0;
}

bool own_folder(std::wstring& out) noexcept {
  try {
    std::vector<wchar_t> path;
    DWORD length = 0;
    if (!own_folder(path, length)) {
      return false;
    }
    out.assign(path.data(), length);
    return true;
  } catch (...) {
    return false;
  }
}

const grace::view::Fonts* menu_fonts(bool plain, int standing) noexcept {
  if (g_generation.load(std::memory_order_acquire) == 0 || g_menu_scale <= 0.0f) {
    return nullptr;
  }
  if (standing >= 0 && g_standing_baked != 0) {  // the large ones at any distance where the smaller were left out (D544)
    const auto at = static_cast<std::size_t>(standing) < g_standing_baked ? static_cast<std::size_t>(standing) : 0;
    return plain ? &g_standing_plain[at] : &g_standing_fonts[at];
  }
  return plain && g_plain_fonts != nullptr ? g_plain_fonts : g_menu_fonts;
}

namespace {

// Whether there is a face to draw the menu's roles with: each role's own, or Noto Sans Regular in its place.
bool menu_files() noexcept {
  return g_menu_loaded.load(std::memory_order_acquire) &&
         (g_menu_data[noto_regular] != nullptr || g_notice_loaded.load(std::memory_order_acquire));
}

}  // namespace

MenuLack menu_lack() noexcept {
  if (g_generation.load(std::memory_order_acquire) == 0 || g_menu_scale > 0.0f) {
    return MenuLack::none;
  }
  return menu_files() ? MenuLack::room : MenuLack::files;
}

bool plain_baked() noexcept { return g_generation.load(std::memory_order_acquire) != 0 && g_plain_baked; }

void white_pixel(float& u, float& v) noexcept {
  u = g_white_u;
  v = g_white_v;
}

float menu_scale() noexcept { return g_generation.load(std::memory_order_acquire) != 0 ? g_menu_scale : 0.0f; }

}  // namespace grace::host::atlas
