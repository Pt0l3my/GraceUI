// face_edge.h: a face's soft edge (D491, GRACEUI_FACE_EDGE), pure. Beside a glyph's own bitmap the shared atlas holds a
// second one: whole on the letter and at its outline, fading evenly to nothing at kEdgeReach of the face's height. Text
// over the game drawn once with the edges in black and once with the glyphs in its ink reads on any ground, with no
// steps as moved copies of the letters have.
//
// It is made from the glyph's own bitmap, as the atlas has it: no second reader of the mod's font. An edge has no fine
// detail, so it is kept at kEdgeTexels texels to the face's height whatever the face's size, and the sampler's own
// smoothing does the rest: a face's edges take about the room of a 32 px face.
#pragma once

#include <cstdint>
#include <vector>

namespace grace::abi {

inline constexpr int kEdgeTexels = 32;         // to the face's pixel height
inline constexpr float kEdgeReach = 0.16f;     // of the face's pixel height: where the edge ends
inline constexpr float kEdgeSoftness = 0.07f;  // ... and the width of its fall: a half at about 0.08
inline constexpr int kEdgeSideMax = 1024;      // texels: a glyph that needs more has no edge

// A glyph's bitmap in the atlas: `width` x `height` pixels of coverage, `step` bytes from one to the next and `pitch`
// from row to row, drawn as the quad below (which need not be `width` px wide: Dear ImGui samples twice across).
struct GlyphBitmap {
  const unsigned char* coverage = nullptr;
  int width = 0;
  int height = 0;
  int step = 1;
  int pitch = 0;
  float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
};

// The edge of a glyph whose quad is (x0, y0) to (x1, y1), in pixels at `pixel_height`: its bitmap's size in texels, its
// outermost ring of texels empty, and its quad in the same pixels. 0 x 0 for a glyph with nothing to draw, or one whose
// edge would be larger than kEdgeSideMax.
struct EdgeQuad {
  int width = 0;
  int height = 0;
  float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
};
EdgeQuad edge_quad(float x0, float y0, float x1, float y1, float pixel_height) noexcept;

// The edge's bitmap: `quad.width` x `quad.height` bytes of coverage, rows packed. `scratch` is kept from glyph to glyph
// to spare allocations. May throw std::bad_alloc.
void edge_raster(const GlyphBitmap& glyph, const EdgeQuad& quad, float pixel_height, std::vector<float>& scratch,
                 std::vector<unsigned char>& out);

// The room a face's edges are counted to take in the shared atlas (registry.h's face_area), beside its glyphs' own.
std::uint64_t edge_area(const unsigned char* data, std::uint64_t length, const std::uint32_t* ranges) noexcept;

}  // namespace grace::abi
