// SPDX-License-Identifier: MIT
// hdr.cpp: the in-game HDR path's choice and arithmetic (hdr.h; D321).
#include "grace/view/hdr.h"

#include <algorithm>
#include <cmath>

namespace grace::view {

namespace {

// SMPTE ST 2084's constants.
constexpr float kM1 = 2610.0f / 16384.0f;
constexpr float kM2 = 2523.0f / 4096.0f * 128.0f;
constexpr float kC1 = 3424.0f / 4096.0f;
constexpr float kC2 = 2413.0f / 4096.0f * 32.0f;
constexpr float kC3 = 2392.0f / 4096.0f * 32.0f;

// BT.709's primaries to BT.2020's, in linear light (BT.2087).
constexpr float k709To2020[3][3] = {{0.6274039f, 0.3292830f, 0.0433131f},
                                    {0.0690973f, 0.9195404f, 0.0113623f},
                                    {0.0163914f, 0.0880133f, 0.8955953f}};

}  // namespace

HdrChoice hdr_choice(BufferFormat format, DisplaySpace display, GameSpace game, HdrSetting setting,
                     float paper_white) noexcept {
  const float white = clamp_paper_white(paper_white);
  switch (format) {
    case BufferFormat::rgba16f:
      // Linear light always; at paper white only where it can be shown: on an SDR display (or one not known) scRGB is
      // clipped above 1.0, so sRGB white there is 1.0, sRGB's 80 nits (the review of 0.2.97, D324).
      if (setting == HdrSetting::on || (setting == HdrSetting::automatic && display == DisplaySpace::hdr10)) {
        return {HdrPath::scrgb, white, true};
      }
      return {HdrPath::scrgb, kSrgbWhite, false};
    case BufferFormat::rgb10a2:
      if (setting == HdrSetting::on ||
          (setting == HdrSetting::automatic &&
           (game == GameSpace::hdr10 || (game == GameSpace::unknown && display == DisplaySpace::hdr10)))) {
        return {HdrPath::hdr10, white, true};
      }
      return {};
    case BufferFormat::rgba8:
    case BufferFormat::other: break;
  }
  return {};
}

float clamp_paper_white(float nits) noexcept {
  if (!std::isfinite(nits)) {
    return kPaperWhiteDefault;
  }
  return std::clamp(nits, kPaperWhiteMin, kPaperWhiteMax);
}

bool opaque_backdrop(Backdrop backdrop, const HdrChoice& choice) noexcept {
  switch (backdrop) {
    case Backdrop::dim: return false;
    case Backdrop::opaque: return true;
    case Backdrop::automatic: break;
  }
  return choice.hdr;
}

float srgb_to_linear(float c) noexcept {
  c = std::clamp(c, 0.0f, 1.0f);
  return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

float pq_encode(float nits) noexcept {
  const float y = std::clamp(nits / 10000.0f, 0.0f, 1.0f);
  const float p = std::pow(y, kM1);
  return std::pow((kC1 + kC2 * p) / (1.0f + kC3 * p), kM2);
}

float pq_decode(float signal) noexcept {
  const float e = std::pow(std::clamp(signal, 0.0f, 1.0f), 1.0f / kM2);
  const float y = std::pow(std::max(e - kC1, 0.0f) / (kC2 - kC3 * e), 1.0f / kM1);
  return y * 10000.0f;
}

float composite_scale(const HdrChoice& choice) noexcept {
  switch (choice.path) {
    case HdrPath::scrgb: return choice.paper_white / kSrgbWhite;
    case HdrPath::hdr10: return choice.paper_white;
    case HdrPath::direct: break;
  }
  return 1.0f;
}

Texel composite(Texel texel, const HdrChoice& choice) noexcept {
  if (choice.path == HdrPath::direct || texel.a <= 0.0f) {
    return choice.path == HdrPath::direct ? texel : Texel{};
  }
  // The frame holds premultiplied values: its colour, unpremultiplied, linearised, then premultiplied again.
  const float lin[3] = {srgb_to_linear(texel.r / texel.a), srgb_to_linear(texel.g / texel.a),
                        srgb_to_linear(texel.b / texel.a)};
  const float scale = composite_scale(choice);
  float out[3];
  if (choice.path == HdrPath::scrgb) {
    for (int i = 0; i < 3; ++i) {
      out[i] = lin[i] * scale;
    }
  } else {
    for (int i = 0; i < 3; ++i) {
      const float wide = k709To2020[i][0] * lin[0] + k709To2020[i][1] * lin[1] + k709To2020[i][2] * lin[2];
      out[i] = pq_encode(wide * scale);
    }
  }
  return {out[0] * texel.a, out[1] * texel.a, out[2] * texel.a, texel.a};
}

float nits_of(std::uint32_t rgb, float paper_white) noexcept {
  const float r = srgb_to_linear(static_cast<float>((rgb >> 16) & 0xFF) / 255.0f);
  const float g = srgb_to_linear(static_cast<float>((rgb >> 8) & 0xFF) / 255.0f);
  const float b = srgb_to_linear(static_cast<float>(rgb & 0xFF) / 255.0f);
  return (0.2126f * r + 0.7152f * g + 0.0722f * b) * paper_white;
}

// The shader: `composite` above, on the texel under each pixel. Root constants b0: x the scale, y the path.
const char kCompositeHlsl[] = R"hlsl(
cbuffer Composite : register(b0) {
  float scale;
  float path;
  float unused0;
  float unused1;
};
Texture2D<float4> frame : register(t0);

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

float3 pq(float3 nits) {
  float3 p = pow(saturate(nits / 10000.0), 0.1593017578125);
  return pow((0.8359375 + 18.8515625 * p) / (1.0 + 18.6875 * p), 78.84375);
}

float4 ps_main(float4 position : SV_Position) : SV_Target {
  float4 t = frame.Load(int3((int)position.x, (int)position.y, 0));
  if (t.a <= 0.0) {
    return float4(0.0, 0.0, 0.0, 0.0);
  }
  float3 lin = to_linear(t.rgb / t.a);
  float3 c = lin * scale;
  if (path > 1.5) {
    float3 wide;
    wide.r = dot(float3(0.6274039, 0.3292830, 0.0433131), lin);
    wide.g = dot(float3(0.0690973, 0.9195404, 0.0113623), lin);
    wide.b = dot(float3(0.0163914, 0.0880133, 0.8955953), lin);
    c = pq(wide * scale);
  }
  return float4(c * t.a, t.a);
}
)hlsl";
const unsigned kCompositeHlslLength = sizeof kCompositeHlsl - 1;

}  // namespace grace::view
