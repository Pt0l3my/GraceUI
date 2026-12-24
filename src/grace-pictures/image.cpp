// SPDX-License-Identifier: MIT
// image.cpp: a captured picture's pixels: the readback's rows, the thumbnail and its file, the JPEG, and the capture
// pass's arithmetic and HLSL (image.h; proposal 0021 §3.2, D369).
#include "grace/pictures/image.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

#include "stb_image_write.h"

namespace grace::pictures {
namespace {

constexpr std::array<std::uint8_t, 4> kThumbMark = {'G', 'U', 'T', 'B'};
constexpr std::array<std::uint8_t, 4> kPanelMark = {'G', 'U', 'P', 'P'};
constexpr std::uint8_t kThumbVersion = 1;

void put16(std::uint8_t* at, std::uint32_t value) noexcept {
  at[0] = static_cast<std::uint8_t>(value & 0xFF);
  at[1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
}

void put32(std::uint8_t* at, std::uint32_t value) noexcept {
  put16(at, value & 0xFFFF);
  put16(at + 2, value >> 16);
}

std::uint32_t get16(const std::uint8_t* at) noexcept {
  return static_cast<std::uint32_t>(at[0]) | (static_cast<std::uint32_t>(at[1]) << 8);
}

std::uint32_t get32(const std::uint8_t* at) noexcept { return get16(at) | (get16(at + 2) << 16); }

// One axis of an area resample: for each of `out` cells, the source pixels it covers and how much of each, as the
// first pixel and weights summing to 1.
struct Cover {
  std::uint32_t first = 0;
  std::vector<float> weights;
};

std::vector<Cover> covers(std::uint32_t in, std::uint32_t out) {
  std::vector<Cover> all(out);
  const double scale = static_cast<double>(in) / static_cast<double>(out);
  for (std::uint32_t d = 0; d < out; ++d) {
    const double start = d * scale;
    const double end = (d + 1) * scale;
    Cover& cover = all[d];
    cover.first = static_cast<std::uint32_t>(std::floor(start));
    double total = 0.0;
    for (auto i = cover.first; i < in && static_cast<double>(i) < end; ++i) {
      const double weight = std::min(end, i + 1.0) - std::max(start, static_cast<double>(i));
      cover.weights.push_back(static_cast<float>(weight));
      total += weight;
    }
    for (float& w : cover.weights) {
      w = static_cast<float>(w / total);
    }
  }
  return all;
}

std::uint8_t byte_of(float c) noexcept {
  return static_cast<std::uint8_t>(std::lround(std::clamp(c, 0.0f, 1.0f) * 255.0f));
}

bool whole(const Image& picture) noexcept {
  return picture.width != 0 && picture.height != 0 &&
         picture.rgb.size() == std::size_t{picture.width} * picture.height * 3;
}

// The part of `picture` at (x0, y0), `w` by `h` pixels, scaled to `out_w` by `out_h` by the area each pixel covers, in
// linear light. The part is within the picture, which is whole; no side is 0.
Image resampled(const Image& picture, std::uint32_t x0, std::uint32_t y0, std::uint32_t w, std::uint32_t h,
                std::uint32_t out_w, std::uint32_t out_h) {
  std::array<float, 256> linear{};
  for (std::size_t i = 0; i < linear.size(); ++i) {
    linear[i] = srgb_to_linear(static_cast<float>(i) / 255.0f);
  }
  const std::vector<Cover> across = covers(w, out_w);
  const std::vector<Cover> down = covers(h, out_h);
  // Across first, each source row, into linear light.
  std::vector<float> rows(std::size_t{h} * out_w * 3, 0.0f);
  for (std::uint32_t y = 0; y < h; ++y) {
    const std::uint8_t* row = picture.rgb.data() + (std::size_t{y0 + y} * picture.width + x0) * 3;
    for (std::uint32_t d = 0; d < out_w; ++d) {
      float* to = rows.data() + (std::size_t{y} * out_w + d) * 3;
      const Cover& cover = across[d];
      for (std::size_t k = 0; k < cover.weights.size(); ++k) {
        const std::uint8_t* px = row + (cover.first + k) * 3;
        for (int c = 0; c < 3; ++c) {
          to[c] += linear[px[c]] * cover.weights[k];
        }
      }
    }
  }
  // Then down.
  Image out;
  out.width = out_w;
  out.height = out_h;
  out.rgb.resize(std::size_t{out_w} * out_h * 3);
  for (std::uint32_t d = 0; d < out_h; ++d) {
    const Cover& cover = down[d];
    for (std::uint32_t x = 0; x < out_w; ++x) {
      float sum[3] = {0.0f, 0.0f, 0.0f};
      for (std::size_t k = 0; k < cover.weights.size(); ++k) {
        const float* from = rows.data() + ((cover.first + k) * out_w + x) * 3;
        for (int c = 0; c < 3; ++c) {
          sum[c] += from[c] * cover.weights[k];
        }
      }
      std::uint8_t* to = out.rgb.data() + (std::size_t{d} * out_w + x) * 3;
      for (int c = 0; c < 3; ++c) {
        to[c] = byte_of(linear_to_srgb(sum[c]));
      }
    }
  }
  return out;
}

void append(void* context, void* data, int size) {
  auto* out = static_cast<std::vector<std::uint8_t>*>(context);
  const auto* bytes = static_cast<const std::uint8_t*>(data);
  out->insert(out->end(), bytes, bytes + size);
}

}  // namespace

Image from_rgba_rows(const std::uint8_t* rows, std::size_t row_pitch, std::uint32_t width, std::uint32_t height) {
  Image out;
  out.width = width;
  out.height = height;
  out.rgb.resize(std::size_t{width} * height * 3);
  for (std::uint32_t y = 0; y < height; ++y) {
    const std::uint8_t* row = rows + y * row_pitch;
    std::uint8_t* to = out.rgb.data() + std::size_t{y} * width * 3;
    for (std::uint32_t x = 0; x < width; ++x) {
      to[x * 3] = row[x * 4];
      to[x * 3 + 1] = row[x * 4 + 1];
      to[x * 3 + 2] = row[x * 4 + 2];
    }
  }
  return out;
}

Image thumbnail(const Image& picture, std::uint32_t side) {
  if (!whole(picture) || side == 0) {
    return Image{};
  }
  const std::uint32_t square = std::min(picture.width, picture.height);
  return resampled(picture, (picture.width - square) / 2, (picture.height - square) / 2, square, square, side, side);
}

Image scaled(const Image& picture, std::uint32_t longest) {
  if (!whole(picture) || longest == 0) {
    return Image{};
  }
  const Size size = picture_size(picture.width, picture.height, longest);
  return size.w == picture.width && size.h == picture.height
             ? picture
             : resampled(picture, 0, 0, picture.width, picture.height, size.w, size.h);
}

std::uint32_t fnv1a(const std::uint8_t* bytes, std::size_t length) noexcept {
  std::uint32_t hash = 2166136261u;
  for (std::size_t i = 0; i < length; ++i) {
    hash ^= bytes[i];
    hash *= 16777619u;
  }
  return hash;
}

std::vector<std::uint8_t> encode_thumb(const Image& thumb) {
  if (thumb.width != kThumbSide || thumb.height != kThumbSide || thumb.rgb.size() != kThumbFile - kThumbHeader) {
    return {};
  }
  std::vector<std::uint8_t> out(kThumbFile, 0);
  std::memcpy(out.data(), kThumbMark.data(), kThumbMark.size());
  out[4] = kThumbVersion;
  put16(out.data() + 6, thumb.width);
  put16(out.data() + 8, thumb.height);
  put32(out.data() + 12, fnv1a(thumb.rgb.data(), thumb.rgb.size()));
  std::memcpy(out.data() + kThumbHeader, thumb.rgb.data(), thumb.rgb.size());
  return out;
}

bool decode_thumb(const std::uint8_t* bytes, std::size_t length, Image& out) {
  out = Image{};
  if (bytes == nullptr || length != kThumbFile || std::memcmp(bytes, kThumbMark.data(), kThumbMark.size()) != 0 ||
      bytes[4] != kThumbVersion || bytes[5] != 0 || get16(bytes + 6) != kThumbSide ||
      get16(bytes + 8) != kThumbSide || get16(bytes + 10) != 0) {
    return false;
  }
  const std::uint8_t* pixels = bytes + kThumbHeader;
  if (fnv1a(pixels, kThumbFile - kThumbHeader) != get32(bytes + 12)) {
    return false;
  }
  out.width = kThumbSide;
  out.height = kThumbSide;
  out.rgb.assign(pixels, pixels + (kThumbFile - kThumbHeader));
  return true;
}

std::vector<std::uint8_t> encode_panel(const Image& picture) {
  if (!whole(picture) || picture.width > kPictureSide || picture.height > kPictureSide) {
    return {};
  }
  std::vector<std::uint8_t> out(kThumbHeader + picture.rgb.size(), 0);
  std::memcpy(out.data(), kPanelMark.data(), kPanelMark.size());
  out[4] = kThumbVersion;
  put16(out.data() + 6, picture.width);
  put16(out.data() + 8, picture.height);
  put32(out.data() + 12, fnv1a(picture.rgb.data(), picture.rgb.size()));
  std::memcpy(out.data() + kThumbHeader, picture.rgb.data(), picture.rgb.size());
  return out;
}

bool decode_panel(const std::uint8_t* bytes, std::size_t length, Image& out) {
  out = Image{};
  if (bytes == nullptr || length <= kThumbHeader || length > kPanelFileMax ||
      std::memcmp(bytes, kPanelMark.data(), kPanelMark.size()) != 0 || bytes[4] != kThumbVersion || bytes[5] != 0 ||
      get16(bytes + 10) != 0) {
    return false;
  }
  const std::uint32_t width = get16(bytes + 6);
  const std::uint32_t height = get16(bytes + 8);
  const std::uint8_t* pixels = bytes + kThumbHeader;
  const std::size_t size = length - kThumbHeader;
  if (width == 0 || height == 0 || width > kPictureSide || height > kPictureSide ||
      size != std::size_t{width} * height * 3 || fnv1a(pixels, size) != get32(bytes + 12)) {
    return false;
  }
  out.width = width;
  out.height = height;
  out.rgb.assign(pixels, pixels + size);
  return true;
}

std::vector<std::uint8_t> to_rgba(const Image& picture) {
  if (!whole(picture)) {
    return {};
  }
  const std::size_t count = std::size_t{picture.width} * picture.height;
  std::vector<std::uint8_t> out(count * 4, 255);
  for (std::size_t i = 0; i < count; ++i) {
    std::memcpy(out.data() + i * 4, picture.rgb.data() + i * 3, 3);
  }
  return out;
}

std::vector<std::uint8_t> encode_jpeg(const Image& picture, int quality) {
  std::vector<std::uint8_t> out;
  if (picture.width == 0 || picture.height == 0 || picture.width > 65535 || picture.height > 65535 ||
      picture.rgb.size() != std::size_t{picture.width} * picture.height * 3 || quality < 1 || quality > 100) {
    return out;
  }
  out.reserve(std::size_t{picture.width} * picture.height / 2);
  if (stbi_write_jpg_to_func(append, &out, static_cast<int>(picture.width), static_cast<int>(picture.height), 3,
                             picture.rgb.data(), quality) == 0) {
    out.clear();
  }
  return out;
}

float srgb_to_linear(float c) noexcept {
  c = std::clamp(c, 0.0f, 1.0f);
  return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

float linear_to_srgb(float c) noexcept {
  c = std::clamp(c, 0.0f, 1.0f);
  return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
}

float pq_to_nits(float signal) noexcept {
  constexpr float m1 = 0.1593017578125f;
  constexpr float m2 = 78.84375f;
  constexpr float c1 = 0.8359375f;
  constexpr float c2 = 18.8515625f;
  constexpr float c3 = 18.6875f;
  const float p = std::pow(std::clamp(signal, 0.0f, 1.0f), 1.0f / m2);
  const float n = std::max(p - c1, 0.0f) / (c2 - c3 * p);
  return 10000.0f * std::pow(n, 1.0f / m1);
}

float source_factor(Source source, float paper_white) noexcept {
  const float white = std::isfinite(paper_white) && paper_white > 0.0f ? paper_white : 80.0f;
  switch (source) {
    case Source::srgb:
      return 1.0f;
    case Source::scrgb:
      return 80.0f / white;
    case Source::hdr10:
      return 1.0f / white;
  }
  return 1.0f;
}

Rgb decoded(Rgb t, Source source, float factor) noexcept {
  switch (source) {
    case Source::srgb:
      return {srgb_to_linear(t.r), srgb_to_linear(t.g), srgb_to_linear(t.b)};
    case Source::scrgb:
      return {std::max(t.r, 0.0f) * factor, std::max(t.g, 0.0f) * factor, std::max(t.b, 0.0f) * factor};
    case Source::hdr10: {
      const float r = pq_to_nits(t.r);
      const float g = pq_to_nits(t.g);
      const float b = pq_to_nits(t.b);
      // BT.2020 to BT.709 (BT.2087), the inverse of the composite's matrix (grace/view/hdr.cpp).
      const float nr = 1.6604910f * r - 0.5876411f * g - 0.0728499f * b;
      const float ng = -0.1245505f * r + 1.1328999f * g - 0.0083494f * b;
      const float nb = -0.0181508f * r - 0.1005789f * g + 1.1187297f * b;
      return {std::max(nr, 0.0f) * factor, std::max(ng, 0.0f) * factor, std::max(nb, 0.0f) * factor};
    }
  }
  return {};
}

Rgb picture_of(Rgb lin) noexcept {
  const float m = std::max(lin.r, std::max(lin.g, lin.b));
  if (m > kRollStart) {
    const float k = kRollStart;
    const float f = k + (1.0f - k) * (1.0f - std::exp(-(m - k) / (1.0f - k)));
    const float s = f / m;
    lin = {lin.r * s, lin.g * s, lin.b * s};
  }
  return {linear_to_srgb(lin.r), linear_to_srgb(lin.g), linear_to_srgb(lin.b)};
}

Span span_of(std::uint32_t at, std::uint32_t crop, std::uint32_t out) noexcept {
  Span span;
  if (out == 0 || crop == 0) {
    return span;
  }
  span.first = static_cast<std::uint32_t>(std::uint64_t{at} * crop / out);
  span.last = std::max(span.first + 1, static_cast<std::uint32_t>(std::uint64_t{at + 1} * crop / out));
  span.taps = std::min<std::uint32_t>(span.last - span.first, 16);
  return span;
}

std::uint32_t tap_of(const Span& span, std::uint32_t i) noexcept {
  return span.first + i * (span.last - span.first) / span.taps;
}

const char kCaptureHlsl[] = R"hlsl(
cbuffer Capture : register(b0) {
  uint crop_w;
  uint crop_h;
  uint out_w;
  uint out_h;
  float source;
  float factor;
  float unused0;
  float unused1;
};
Texture2D<float4> crop : register(t0);

float4 vs_main(uint id : SV_VertexID) : SV_Position {
  float2 uv = float2((float)((id << 1) & 2), (float)(id & 2));
  return float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
}

float3 to_linear(float3 c) {
  c = saturate(c);
  float3 low = c / 12.92;
  float3 high = pow((c + 0.055) / 1.055, 2.4);
  return lerp(high, low, step(c, float3(0.04045, 0.04045, 0.04045)));
}

float3 to_srgb(float3 c) {
  c = saturate(c);
  float3 low = c * 12.92;
  float3 high = 1.055 * pow(c, 1.0 / 2.4) - 0.055;
  return lerp(high, low, step(c, float3(0.0031308, 0.0031308, 0.0031308)));
}

float3 pq_to_nits(float3 s) {
  float3 p = pow(saturate(s), 1.0 / 78.84375);
  float3 n = max(p - 0.8359375, 0.0) / (18.8515625 - 18.6875 * p);
  return 10000.0 * pow(n, 1.0 / 0.1593017578125);
}

float3 decoded(float3 t) {
  if (source < 0.5) {
    return to_linear(t);
  }
  if (source < 1.5) {
    return max(t, 0.0) * factor;
  }
  float3 nits = pq_to_nits(t);
  float3 narrow;
  narrow.r = dot(float3(1.6604910, -0.5876411, -0.0728499), nits);
  narrow.g = dot(float3(-0.1245505, 1.1328999, -0.0083494), nits);
  narrow.b = dot(float3(-0.0181508, -0.1005789, 1.1187297), nits);
  return max(narrow, 0.0) * factor;
}

float3 rolled(float3 lin) {
  float m = max(lin.r, max(lin.g, lin.b));
  if (m <= 0.8) {
    return lin;
  }
  float f = 0.8 + 0.2 * (1.0 - exp(-(m - 0.8) / 0.2));
  return lin * (f / m);
}

uint3 span_of(uint at, uint size, uint wide) {
  uint first = at * size / wide;
  uint last = max(first + 1, (at + 1) * size / wide);
  return uint3(first, last, min(last - first, 16u));
}

float4 ps_main(float4 position : SV_Position) : SV_Target {
  uint3 sx = span_of((uint)position.x, crop_w, out_w);
  uint3 sy = span_of((uint)position.y, crop_h, out_h);
  float3 sum = float3(0.0, 0.0, 0.0);
  [loop] for (uint j = 0; j < sy.z; ++j) {
    uint y = sy.x + j * (sy.y - sy.x) / sy.z;
    [loop] for (uint i = 0; i < sx.z; ++i) {
      uint x = sx.x + i * (sx.y - sx.x) / sx.z;
      sum += decoded(crop.Load(int3(x, y, 0)).rgb);
    }
  }
  return float4(to_srgb(rolled(sum / (float)(sx.z * sy.z))), 1.0);
}
)hlsl";
const unsigned kCaptureHlslLength = sizeof kCaptureHlsl - 1;

}  // namespace grace::pictures

namespace grace::pictures {

std::vector<std::uint8_t> empty_batch() { return std::vector<std::uint8_t>(std::size_t{kBatchWidth} * kBatchHeight * 4); }

bool put_cell(std::vector<std::uint8_t>& batch, std::size_t cell, const Image& thumb) {
  if (cell >= kBatchCells || batch.size() != std::size_t{kBatchWidth} * kBatchHeight * 4 || thumb.width != kThumbSide ||
      thumb.height != kThumbSide || thumb.rgb.size() != std::size_t{kThumbSide} * kThumbSide * 3) {
    return false;
  }
  const std::size_t x0 = (cell % kBatchColumns) * kThumbSide;
  const std::size_t y0 = (cell / kBatchColumns) * kThumbSide;
  for (std::size_t y = 0; y < kThumbSide; ++y) {
    std::uint8_t* row = batch.data() + ((y0 + y) * kBatchWidth + x0) * 4;
    const std::uint8_t* from = thumb.rgb.data() + y * kThumbSide * 3;
    for (std::size_t x = 0; x < kThumbSide; ++x) {
      row[x * 4 + 0] = from[x * 3 + 0];
      row[x * 4 + 1] = from[x * 3 + 1];
      row[x * 4 + 2] = from[x * 3 + 2];
      row[x * 4 + 3] = 255;
    }
  }
  return true;
}

CellUv cell_uv(std::size_t cell) noexcept {
  if (cell >= kBatchCells) {
    return {};
  }
  const float x0 = static_cast<float>((cell % kBatchColumns) * kThumbSide) + 0.5f;
  const float y0 = static_cast<float>((cell / kBatchColumns) * kThumbSide) + 0.5f;
  const float side = static_cast<float>(kThumbSide) - 1.0f;
  return CellUv{x0 / kBatchWidth, y0 / kBatchHeight, side / kBatchWidth, side / kBatchHeight};
}

}  // namespace grace::pictures
