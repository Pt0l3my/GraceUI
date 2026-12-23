// SPDX-License-Identifier: MIT
// image.h: a captured picture's pixels, pure (proposal 0021 §3.2, D369). The host's capture pass (its HLSL is here)
// crops the game's frame, scales it to the picture's size and maps it to SDR on the GPU; GraceUI's thread then reads
// the pixels back and makes, with what is here, the JPEG and the thumbnail it writes. The thumbnail is a format of
// GraceUI's own, which the game's menu reads with no decoder (§3.5): a header, 96 by 96 pixels of 8-bit RGB, and a
// checksum.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "grace/pictures/pictures.h"

namespace grace::pictures {

struct Image {
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::vector<std::uint8_t> rgb;  // width x height x 3, rows top to bottom, sRGB
};

// Rows of RGBA8 (a readback's, `row_pitch` bytes apart) as an image, alpha let go of.
Image from_rgba_rows(const std::uint8_t* rows, std::size_t row_pitch, std::uint32_t width, std::uint32_t height);

// The picture's square middle, scaled to `side` by `side` by the area each pixel covers, in linear light.
Image thumbnail(const Image& picture, std::uint32_t side = kThumbSide);

// ---- The thumbnail's file (<key>.thumb): 16 bytes of header, then the pixels.
//   0  "GUTB"   its mark
//   4  1        its version (one byte), then a byte 0
//   6  width    two bytes, little-endian: 96
//   8  height   two bytes, little-endian: 96
//  10  0        two bytes
//  12  check    four bytes, little-endian: FNV-1a (32 bits) of the pixels
//  16  pixels   width x height x 3, RGB
inline constexpr std::size_t kThumbHeader = 16;
inline constexpr std::size_t kThumbFile = kThumbHeader + std::size_t{kThumbSide} * kThumbSide * 3;

std::uint32_t fnv1a(const std::uint8_t* bytes, std::size_t length) noexcept;
// A thumbnail's file, for an image of 96 by 96 pixels; empty for any other.
std::vector<std::uint8_t> encode_thumb(const Image& thumb);
// A thumbnail's file read back: false, and `out` empty, for one that is not whole (its size, its mark, its version, its
// sides or its check).
bool decode_thumb(const std::uint8_t* bytes, std::size_t length, Image& out);

// The whole picture scaled so that its longer side is `longest` at most, as thumbnail scales; as it is when it is that
// small already. Empty for a picture that is not whole, or a side of 0.
Image scaled(const Image& picture, std::uint32_t longest);

// ---- A picture kept for a mod's own panels (<key>.panel, GRACEUI_CAPTURE_PANEL, D434): its pixels as they are, so that
// GraceUI needs no decoder in the game's process. The thumbnail's header, with its own mark, "GUPP", and the picture's
// own sides, 1 to 512 each; then its pixels.
inline constexpr std::size_t kPanelFileMax = kThumbHeader + std::size_t{kPictureSide} * kPictureSide * 3;
// The file for a picture; empty for one that is not whole or has a longer side.
std::vector<std::uint8_t> encode_panel(const Image& picture);
// It read back, as decode_thumb: false, and `out` empty, for one that is not whole.
bool decode_panel(const std::uint8_t* bytes, std::size_t length, Image& out);
// An image as opaque RGBA8, a texture's pixels.
std::vector<std::uint8_t> to_rgba(const Image& picture);

// ---- The menu's batch (§3.5, G47, D371): the thumbnails of the newest 210 pictures a graph names, one a cell of 96 by
// 96 pixels, 21 a row and 10 rows, in one RGBA8 texture of 2048 by 1024 pixels (8 MiB), uploaded once at the page's
// opening. The cells fill from the top left, row by row, in the order the pictures are named; the rest is clear.
inline constexpr std::uint32_t kBatchWidth = 2048;
inline constexpr std::uint32_t kBatchHeight = 1024;
inline constexpr std::uint32_t kBatchColumns = kBatchWidth / kThumbSide;  // 21
inline constexpr std::uint32_t kBatchRows = kBatchHeight / kThumbSide;    // 10
inline constexpr std::size_t kBatchCells = std::size_t{kBatchColumns} * kBatchRows;  // 210
// A batch's pixels, all clear: kBatchWidth x kBatchHeight x 4.
std::vector<std::uint8_t> empty_batch();
// `thumb` (96 by 96) into cell `cell` of `batch`, opaque: false, with nothing written, for a cell past the last, a
// batch that is not kBatchWidth x kBatchHeight x 4, or a thumbnail of another size.
bool put_cell(std::vector<std::uint8_t>& batch, std::size_t cell, const Image& thumb);
// Cell `cell`'s part of the texture, in its fractions (u0, v0, width, height), half a texel in from each edge so that
// a filtered read never takes its neighbour's colour; all 0 past the last cell.
struct CellUv {
  float u = 0;
  float v = 0;
  float w = 0;
  float h = 0;
};
CellUv cell_uv(std::size_t cell) noexcept;

// The picture's JPEG at `quality` (1 to 100), by stb_image_write; empty if it could not be made.
inline constexpr int kJpegQuality = 85;
std::vector<std::uint8_t> encode_jpeg(const Image& picture, int quality = kJpegQuality);

// ---- The capture pass's arithmetic, here for its tests: what the back buffer's texels hold, and how one becomes the
// picture's sRGB. The frame's texels are decoded to linear light relative to the player's paper white (an SDR buffer's
// white is 1), averaged over the texels each picture pixel covers (at most 16 a side, evenly spaced), and a highlight
// above 0.8 is rolled off towards 1 by its brightest channel, its hue kept; then encoded as sRGB.
enum class Source : std::uint8_t {
  srgb,   // an SDR buffer: sRGB values (8-bit, or a 10-bit buffer drawn as SDR)
  scrgb,  // a 16-bit float buffer: linear, 1.0 at 80 nits
  hdr10,  // a 10-bit buffer in HDR10: BT.2020, encoded with PQ
};

struct Rgb {
  float r = 0.0f;
  float g = 0.0f;
  float b = 0.0f;
};

inline constexpr float kRollStart = 0.8f;

// The shader's `factor`: what a decoded value is multiplied by to be relative to paper white: 1 for sRGB, 80 / paper
// white for scRGB, 1 / paper white (in nits) for HDR10.
float source_factor(Source source, float paper_white) noexcept;
// One texel decoded to linear light relative to paper white, as the shader's `decoded`.
Rgb decoded(Rgb texel, Source source, float factor) noexcept;
// Linear light, relative to paper white, to the picture's sRGB values (0 to 1), as the shader's `encoded(rolled(...))`.
Rgb picture_of(Rgb linear) noexcept;
float pq_to_nits(float signal) noexcept;
float linear_to_srgb(float c) noexcept;
float srgb_to_linear(float c) noexcept;

// The pass a picture pixel `at` takes its texels from, along one axis: [first, last), at most 16 of them read.
struct Span {
  std::uint32_t first = 0;
  std::uint32_t last = 0;
  std::uint32_t taps = 0;
};
Span span_of(std::uint32_t at, std::uint32_t crop, std::uint32_t out) noexcept;
// The texel the pass reads for tap `i` of a span.
std::uint32_t tap_of(const Span& span, std::uint32_t i) noexcept;

// The capture pass's HLSL: a full-screen triangle, and a pixel shader that does the above for each pixel of the picture
// from the crop's copy, with the crop's and the picture's sizes, the source (0 sRGB, 1 scRGB, 2 HDR10) and the factor
// as root constants. Compiled at GraceUI's warm-up as the composite's is (vs_5_0, ps_5_0).
extern const char kCaptureHlsl[];
extern const unsigned kCaptureHlslLength;

}  // namespace grace::pictures
