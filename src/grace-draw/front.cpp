// SPDX-License-Identifier: MIT
// front.cpp: what stands before a screen in the world (front.h).
#include "grace/draw/front.h"

#include <algorithm>
#include <cmath>

#include "vec3.h"

namespace grace::draw {
namespace {

constexpr float kNearest = 0.05f;  // in front of the camera, at the least

float smooth(float t) noexcept {
  const float s = std::clamp(t, 0.0f, 1.0f);
  return s * s * (3 - 2 * s);
}

}  // namespace

FrontSeen front_seen(const WorldScreen& s) noexcept {
  FrontSeen out;
  if (s.seen.front.count == 0 || !s.visible || !(s.lens > 0)) {
    return out;
  }
  const Vec3 normal = cross(s.across, s.down);
  const float off = dot(s.corner - s.seen.camera, normal);
  if (!(std::fabs(off) > 1.0e-12f)) {
    return out;  // seen from its edge: nothing of it shows
  }
  out.plane[0] = dot(s.seen.right, normal) / (s.lens * off);
  out.plane[1] = -dot(s.seen.up, normal) / (s.lens * off);
  out.plane[2] = dot(s.seen.forward, normal) / off - out.plane[0] * s.middle_x - out.plane[1] * s.middle_y;
  out.edge = kFrontEdge * s.lens;
  // The part of the display the screen takes, and how near it comes.
  float left = 1.0e9f;
  float top = 1.0e9f;
  float right = -1.0e9f;
  float bottom = -1.0e9f;
  float farthest = 1.0e9f;  // the least 1 by its depth
  for (const float x : {0.0f, s.width}) {
    for (const float y : {0.0f, s.height}) {
      float at_x = 0;
      float at_y = 0;
      if (!to_display(s, x, y, at_x, at_y)) {
        return out;
      }
      left = std::min(left, at_x);
      right = std::max(right, at_x);
      top = std::min(top, at_y);
      bottom = std::max(bottom, at_y);
      farthest = std::min(farthest, out.plane[0] * at_x + out.plane[1] * at_y + out.plane[2]);
    }
  }
  for (std::uint32_t i = 0; i < std::min<std::uint32_t>(s.seen.front.count, kFrontMost); ++i) {
    const Capsule& c = s.seen.front.at[i];
    Vec3 a = c.a - s.seen.camera;
    Vec3 b = c.b - s.seen.camera;
    float depth_a = dot(a, s.seen.forward);
    float depth_b = dot(b, s.seen.forward);
    if (depth_a < kNearest && depth_b < kNearest) {
      continue;  // behind the camera
    }
    if (depth_a < kNearest || depth_b < kNearest) {  // one end is: what of it lies before the camera
      const Vec3 on = a + (b - a) * ((kNearest - depth_a) / (depth_b - depth_a));
      (depth_a < kNearest ? a : b) = on;
      (depth_a < kNearest ? depth_a : depth_b) = kNearest;
    }
    FrontRod rod;
    rod.near_a = 1 / depth_a;
    rod.near_b = 1 / depth_b;
    rod.ax = s.middle_x + dot(a, s.seen.right) * s.lens * rod.near_a;
    rod.ay = s.middle_y - dot(a, s.seen.up) * s.lens * rod.near_a;
    rod.bx = s.middle_x + dot(b, s.seen.right) * s.lens * rod.near_b;
    rod.by = s.middle_y - dot(b, s.seen.up) * s.lens * rod.near_b;
    rod.radius = c.radius * s.lens;
    const float nearer = std::max(rod.near_a, rod.near_b);
    const float reach = (rod.radius + out.edge) * nearer;
    if (nearer <= farthest || std::max(rod.ax, rod.bx) + reach < left || std::min(rod.ax, rod.bx) - reach > right ||
        std::max(rod.ay, rod.by) + reach < top || std::min(rod.ay, rod.by) - reach > bottom) {
      continue;  // wholly behind the screen, or beside it
    }
    out.rods[out.count++] = rod;
  }
  return out;
}

float left_of_it(const FrontSeen& f, float x, float y) noexcept {
  float left = 1;
  const float screen = f.plane[0] * x + f.plane[1] * y + f.plane[2];
  for (std::uint32_t i = 0; i < f.count; ++i) {
    const FrontRod& rod = f.rods[i];
    const float dx = rod.bx - rod.ax;
    const float dy = rod.by - rod.ay;
    const float t = std::clamp(((x - rod.ax) * dx + (y - rod.ay) * dy) / std::max(dx * dx + dy * dy, 1.0e-4f), 0.0f, 1.0f);
    const float from_x = x - rod.ax - dx * t;
    const float from_y = y - rod.ay - dy * t;
    const float away = std::sqrt(from_x * from_x + from_y * from_y);
    const float nearness = rod.near_a + (rod.near_b - rod.near_a) * t;
    const float outside = smooth((away - rod.radius * nearness) / (f.edge * nearness));
    const float before = std::clamp((nearness - screen) / (kFrontNearer * screen), 0.0f, 1.0f);
    left = std::min(left, 1 - (1 - outside) * before);
  }
  return left;
}

float taken(const WorldScreen& s) noexcept {
  const FrontSeen front = front_seen(s);
  if (front.count == 0) {
    return 0;
  }
  constexpr int kAcross = 6;
  constexpr int kDown = 4;
  float sum = 0;
  for (int row = 0; row < kDown; ++row) {
    for (int column = 0; column < kAcross; ++column) {
      float x = 0;
      float y = 0;
      if (to_display(s, s.width * (static_cast<float>(column) + 0.5f) / kAcross,
                     s.height * (static_cast<float>(row) + 0.5f) / kDown, x, y)) {
        sum += 1 - left_of_it(front, x, y);
      }
    }
  }
  return sum / (kAcross * kDown);
}

// left_of_it's sums, and FrontSeen's members as b1 lays them out.
const char kFrontHlsl[] = R"(
cbuffer Projection : register(b0) { float4x4 projection; };
cbuffer Front : register(b1) {
  float4 rods[32];
  float4 plane;
  uint count;
  uint3 unused;
};
struct VS_IN { float2 pos : POSITION; float4 col : COLOR0; float2 uv : TEXCOORD0; };
struct PS_IN { float4 pos : SV_POSITION; float4 col : COLOR0; float2 uv : TEXCOORD0; };
SamplerState linear_sampler : register(s0);
Texture2D picture : register(t0);
PS_IN vs_main(VS_IN input) {
  PS_IN output;
  output.pos = mul(projection, float4(input.pos.xy, 0.0f, 1.0f));
  output.col = input.col;
  output.uv = input.uv;
  return output;
}
float4 ps_main(PS_IN input) : SV_Target {
  float2 at = input.pos.xy;
  float left = 1.0f;
  float screen = plane.x * at.x + plane.y * at.y + plane.z;
  for (uint i = 0; i < count; ++i) {
    float4 ends = rods[2 * i];
    float4 rod = rods[2 * i + 1];
    float2 along = ends.zw - ends.xy;
    float t = saturate(dot(at - ends.xy, along) / max(dot(along, along), 1.0e-4f));
    float away = length(at - ends.xy - along * t);
    float nearness = lerp(rod.y, rod.z, t);
    float outside = smoothstep(0.0f, 1.0f, (away - rod.x * nearness) / (plane.w * nearness));
    float before = saturate((nearness - screen) / (0.02f * screen));
    left = min(left, 1.0f - (1.0f - outside) * before);
  }
  float4 colour = input.col * picture.Sample(linear_sampler, input.uv);
  colour.a *= left;
  return colour;
}
)";
const std::size_t kFrontHlslLength = sizeof kFrontHlsl - 1;
static_assert(kFrontNearer == 0.02f && kFrontMost == 16, "the shader says both in numbers");

}  // namespace grace::draw
