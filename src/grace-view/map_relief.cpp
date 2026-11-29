// SPDX-License-Identifier: MIT
// map_relief.cpp: the in-game map in 3D (D305): the browser's orbit camera, the ground's grid under its view projected
// onto the frame, its cells farthest first. Pure.
#include "grace/view/map_relief.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <utility>

namespace grace::view {
namespace {

constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
constexpr float kPi = 3.14159265358979f;
constexpr float kExaggeration = 1.5f;  // as the browser's and the texture's (D300, D301)

using Vec3 = std::array<float, 3>;
using Mat4 = std::array<float, 16>;  // column-major, as the browser's

Vec3 sub(const Vec3& a, const Vec3& b) noexcept { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 cross(const Vec3& a, const Vec3& b) noexcept {
  return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
float dot(const Vec3& a, const Vec3& b) noexcept { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec3 normalise(const Vec3& a) noexcept {
  const float l = std::sqrt(dot(a, a));
  return l > 0 ? Vec3{a[0] / l, a[1] / l, a[2] / l} : a;
}

Mat4 multiply(const Mat4& a, const Mat4& b) noexcept {
  Mat4 out{};
  for (int c = 0; c < 4; ++c) {
    for (int r = 0; r < 4; ++r) {
      float sum = 0;
      for (int k = 0; k < 4; ++k) {
        sum += a[static_cast<std::size_t>(k * 4 + r)] * b[static_cast<std::size_t>(c * 4 + k)];
      }
      out[static_cast<std::size_t>(c * 4 + r)] = sum;
    }
  }
  return out;
}

Mat4 perspective(float fov_y, float aspect, float near, float far) noexcept {
  const float f = 1 / std::tan(fov_y / 2);
  Mat4 m{};
  m[0] = f / aspect;
  m[5] = f;
  m[10] = (far + near) / (near - far);
  m[11] = -1;
  m[14] = (2 * far * near) / (near - far);
  return m;
}

Mat4 look_at(const Vec3& eye, const Vec3& target, const Vec3& up) noexcept {
  const Vec3 f = normalise(sub(target, eye));
  const Vec3 s = normalise(cross(f, up));
  const Vec3 u = cross(s, f);
  Mat4 m{};
  m[0] = s[0]; m[4] = s[1]; m[8] = s[2];
  m[1] = u[0]; m[5] = u[1]; m[9] = u[2];
  m[2] = -f[0]; m[6] = -f[1]; m[10] = -f[2];
  m[12] = -dot(s, eye);
  m[13] = -dot(u, eye);
  m[14] = dot(f, eye);
  m[15] = 1;
  return m;
}

struct Eye {
  Vec3 eye;
  Vec3 target;
  Vec3 up;
};

// The ground under the target, as drawn (exaggerated): 0 where the map shows none there.
float ground_of(const Orbit& o, const ReliefField& field) noexcept {
  const float h = field.at(o.x / field.metres_w, o.z / field.metres_h);
  return std::isnan(h) ? 0.0f : h * kExaggeration;
}

Eye eye_of(const Orbit& o, float ground) noexcept {
  const float s = std::sin(o.pitch);
  const float c = std::cos(o.pitch);
  const float sy = std::sin(o.yaw);
  const float cy = std::cos(o.yaw);
  return Eye{{o.x - o.distance * s * sy, ground + o.distance * c, o.z + o.distance * s * cy},
             {o.x, ground, o.z},
             {c * sy, s, -c * cy}};
}

Mat4 view_projection(const Orbit& o, float ground, float aspect, float extent) noexcept {
  const Eye e = eye_of(o, ground);
  const float near = std::max(1.0f, o.distance * 0.02f);
  const float far = o.distance * 4 + extent * 2;
  return multiply(perspective(kReliefFovY, aspect, near, far), look_at(e.eye, e.target, e.up));
}

}  // namespace

float ReliefField::at(float u, float v) const noexcept {
  if (columns < 2 || rows < 2) {
    return samples.empty() ? kNaN : samples[0];
  }
  const float fx = std::clamp(u, 0.0f, 1.0f) / span_x * static_cast<float>(columns - 1);
  const float fy = std::clamp(v, 0.0f, 1.0f) / span_y * static_cast<float>(rows - 1);
  const auto x0 = std::min<std::uint32_t>(columns - 2, static_cast<std::uint32_t>(fx));
  const auto y0 = std::min<std::uint32_t>(rows - 2, static_cast<std::uint32_t>(fy));
  const float tx = fx - static_cast<float>(x0);
  const float ty = fy - static_cast<float>(y0);
  // A corner of no weight counts for nothing, even NaN: a sample on the edge of land not shown is its own height.
  float sum = 0;
  for (std::uint32_t j = 0; j < 2; ++j) {
    for (std::uint32_t i = 0; i < 2; ++i) {
      const float weight = (i == 0 ? 1 - tx : tx) * (j == 0 ? 1 - ty : ty);
      if (weight > 0) {
        sum += samples[std::size_t{y0 + j} * columns + x0 + i] * weight;
      }
    }
  }
  return sum;
}

Orbit relief_home(const ReliefField& field, float aspect) noexcept {
  const float fit = std::max(field.metres_h, field.metres_w / std::max(aspect, 0.1f));
  Orbit o;
  o.x = field.metres_w / 2;
  o.z = field.metres_h / 2;
  o.distance = (fit / 2) / std::tan(kReliefFovY / 2) * 1.08f;
  return o;
}

Orbit relief_clamp(const Orbit& o, const ReliefField& field) noexcept {
  const float longest = std::max(field.metres_w, field.metres_h);
  const float far = longest / std::tan(kReliefFovY / 2) * 1.2f;
  const float near = longest / 400;
  Orbit out = o;
  out.x = std::clamp(o.x, 0.0f, field.metres_w);
  out.z = std::clamp(o.z, 0.0f, field.metres_h);
  out.distance = std::clamp(o.distance, near, far);
  out.yaw = std::fmod(std::fmod(o.yaw, 2 * kPi) + 2 * kPi, 2 * kPi);
  out.pitch = std::clamp(o.pitch, 0.0f, kReliefPitchMax);
  return out;
}

Orbit relief_pan(const Orbit& o, float right, float ahead) noexcept {
  const float step = o.distance * 0.1f;
  const float sy = std::sin(o.yaw);
  const float cy = std::cos(o.yaw);
  Orbit out = o;
  out.x = o.x + (right * cy + ahead * sy) * step;
  out.z = o.z + (right * sy - ahead * cy) * step;
  return out;
}

float relief_zoom(const Orbit& o, const ReliefField& field, float aspect) noexcept {
  return relief_home(field, aspect).distance / std::max(o.distance, 1e-3f);
}

std::string relief_status(const Orbit& o) {
  static constexpr const char* kWords[] = {"north", "north-east", "east",  "south-east",
                                           "south", "south-west", "west", "north-west"};
  const float turn = std::fmod(std::fmod(o.yaw, 2 * kPi) + 2 * kPi, 2 * kPi);
  const int i = static_cast<int>(std::lround(turn / (kPi / 4))) % 8;
  const int tilt = static_cast<int>(std::lround(o.pitch * 180 / kPi));
  char out[64];
  if (tilt > 0) {
    std::snprintf(out, sizeof out, "Facing %s, tilted %d°.", kWords[i], tilt);
  } else {
    std::snprintf(out, sizeof out, "Facing %s, from straight above.", kWords[i]);
  }
  return out;
}

bool relief_ground_at(const Orbit& o, const ReliefField& field, Rect frame, float px, float py, float& x,
                      float& z) noexcept {
  if (frame.w <= 0 || frame.h <= 0) {
    return false;
  }
  const float ground = ground_of(o, field);
  const Eye e = eye_of(o, ground);
  const Vec3 f = normalise(sub(e.target, e.eye));
  const Vec3 s = normalise(cross(f, e.up));
  const Vec3 u = cross(s, f);
  const float t = std::tan(kReliefFovY / 2);
  const float nx = (px - frame.x) / frame.w * 2 - 1;
  const float ny = 1 - (py - frame.y) / frame.h * 2;
  const float aspect = frame.w / frame.h;
  const Vec3 dir{f[0] + s[0] * nx * t * aspect + u[0] * ny * t, f[1] + s[1] * nx * t * aspect + u[1] * ny * t,
                 f[2] + s[2] * nx * t * aspect + u[2] * ny * t};
  if (dir[1] >= -1e-6f) {
    return false;  // level with the horizon or above it: no ground
  }
  const float along = (ground - e.eye[1]) / dir[1];
  x = e.eye[0] + dir[0] * along;
  z = e.eye[2] + dir[2] * along;
  return true;
}

ReliefProjection relief_projection(const ReliefField& field, const Orbit& o, Rect frame) noexcept {
  ReliefProjection p;
  p.frame = frame;
  p.field = &field;
  if (frame.w > 0 && frame.h > 0) {
    p.m = view_projection(o, ground_of(o, field), frame.w / frame.h, std::max(field.metres_w, field.metres_h));
  }
  return p;
}

bool ReliefProjection::project(float x, float z, float& px, float& py) const noexcept {
  if (field == nullptr || frame.w <= 0 || frame.h <= 0) {
    return false;
  }
  const float h = field->at(x / field->metres_w, z / field->metres_h);
  const float y = std::isnan(h) ? 0.0f : h * kExaggeration;  // not shown: at the datum, flat, never guessed
  const float cx = m[0] * x + m[4] * y + m[8] * z + m[12];
  const float cy = m[1] * x + m[5] * y + m[9] * z + m[13];
  const float cw = m[3] * x + m[7] * y + m[11] * z + m[15];
  if (cw <= 1e-4f) {
    return false;
  }
  px = frame.x + (cx / cw + 1) / 2 * frame.w;
  py = frame.y + (1 - cy / cw) / 2 * frame.h;
  return true;
}

Item relief_mesh(const ReliefField& field, const Orbit& o, Rect frame, std::uint64_t texture, DisplayList& out) {
  Item item;
  item.shape = Shape::mesh;
  item.colour = tokens::Colour::ink_hi;
  item.rect = frame;
  item.texture = texture;
  item.mesh_first = static_cast<std::uint32_t>(out.mesh_vertices.size());
  item.index_first = static_cast<std::uint32_t>(out.mesh_indices.size());
  if (frame.w <= 0 || frame.h <= 0 || field.columns < 2 || field.rows < 2) {
    return item;
  }
  const float aspect = frame.w / frame.h;
  const float ground = ground_of(o, field);
  const Mat4 m = view_projection(o, ground, aspect, std::max(field.metres_w, field.metres_h));
  const Eye e = eye_of(o, ground);

  // The ground seen: where the frame's edges and middle meet it, with a margin, kept to the map.
  float x0 = field.metres_w;
  float z0 = field.metres_h;
  float x1 = 0;
  float z1 = 0;
  bool any = false;
  for (int j = 0; j <= 2; ++j) {
    for (int i = 0; i <= 2; ++i) {
      float gx = 0;
      float gz = 0;
      if (relief_ground_at(o, field, frame, frame.x + frame.w * static_cast<float>(i) / 2,
                           frame.y + frame.h * static_cast<float>(j) / 2, gx, gz)) {
        x0 = std::min(x0, gx);
        z0 = std::min(z0, gz);
        x1 = std::max(x1, gx);
        z1 = std::max(z1, gz);
        any = true;
      }
    }
  }
  if (!any) {
    x0 = 0;
    z0 = 0;
    x1 = field.metres_w;
    z1 = field.metres_h;
  }
  // A margin for land that rises into view from beyond the ground seen at the target's height.
  const float mx = std::max(x1 - x0, 1.0f) * 0.15f;
  const float mz = std::max(z1 - z0, 1.0f) * 0.15f;
  x0 = std::clamp(x0 - mx, 0.0f, field.metres_w);
  z0 = std::clamp(z0 - mz, 0.0f, field.metres_h);
  x1 = std::clamp(x1 + mx, 0.0f, field.metres_w);
  z1 = std::clamp(z1 + mz, 0.0f, field.metres_h);
  if (x1 - x0 < 1.0f || z1 - z0 < 1.0f) {
    return item;
  }
  // The grid: kReliefCells along the longer side of the ground seen, never finer than the field's own samples.
  const float sample_w = field.metres_w * field.span_x / static_cast<float>(field.columns - 1);
  const float sample_h = field.metres_h * field.span_y / static_cast<float>(field.rows - 1);
  const float longer = std::max(x1 - x0, z1 - z0);
  const float cell = std::max({longer / static_cast<float>(kReliefCells), sample_w, sample_h});
  const auto nx = std::clamp<std::uint32_t>(static_cast<std::uint32_t>(std::ceil((x1 - x0) / cell)), 1, kReliefCells);
  const auto nz = std::clamp<std::uint32_t>(static_cast<std::uint32_t>(std::ceil((z1 - z0) / cell)), 1, kReliefCells);

  // The vertices: on the display, with the texture's uv (the texture covers the whole map); a hole where the land is
  // not shown or the point is behind the eye.
  const std::size_t first = out.mesh_vertices.size();
  std::vector<std::uint8_t>& ok = out.mesh_scratch_ok;
  std::vector<float>& depth = out.mesh_scratch_depth;
  ok.assign(std::size_t{nx + 1} * (nz + 1), 0);
  depth.assign(ok.size(), 0);
  for (std::uint32_t j = 0; j <= nz; ++j) {
    for (std::uint32_t i = 0; i <= nx; ++i) {
      const float wx = x0 + (x1 - x0) * static_cast<float>(i) / static_cast<float>(nx);
      const float wz = z0 + (z1 - z0) * static_cast<float>(j) / static_cast<float>(nz);
      const float u = wx / field.metres_w;
      const float v = wz / field.metres_h;
      const float h = field.at(u, v);
      const float wy = std::isnan(h) ? 0.0f : h * kExaggeration;
      const float cx = m[0] * wx + m[4] * wy + m[8] * wz + m[12];
      const float cy = m[1] * wx + m[5] * wy + m[9] * wz + m[13];
      const float cw = m[3] * wx + m[7] * wy + m[11] * wz + m[15];
      const std::size_t k = std::size_t{j} * (nx + 1) + i;
      MeshVertex vertex{frame.x, frame.y, u, v};
      if (!std::isnan(h) && cw > 1e-4f) {
        vertex.x = frame.x + (cx / cw + 1) / 2 * frame.w;
        vertex.y = frame.y + (1 - cy / cw) / 2 * frame.h;
        ok[k] = 1;
        const Vec3 d = sub(Vec3{wx, wy, wz}, e.eye);
        depth[k] = dot(d, d);
      }
      out.mesh_vertices.push_back(vertex);
    }
  }
  // The cells, farthest first: a cell's depth is its corners' mean squared distance from the eye.
  std::vector<std::pair<float, std::uint32_t>>& order = out.mesh_scratch_order;
  order.clear();
  for (std::uint32_t j = 0; j < nz; ++j) {
    for (std::uint32_t i = 0; i < nx; ++i) {
      const std::size_t a = std::size_t{j} * (nx + 1) + i;
      const std::size_t b = a + 1;
      const std::size_t c = a + nx + 1;
      const std::size_t d = c + 1;
      if (ok[a] == 0 || ok[b] == 0 || ok[c] == 0 || ok[d] == 0) {
        continue;
      }
      order.emplace_back((depth[a] + depth[b] + depth[c] + depth[d]) / 4, static_cast<std::uint32_t>(a));
    }
  }
  std::sort(order.begin(), order.end(), [](const auto& l, const auto& r) { return l.first > r.first; });
  for (const auto& [unused, a] : order) {
    const auto b = a + 1;
    const auto c = a + nx + 1;
    const auto d = c + 1;
    for (const std::uint32_t index : {a, c, b, b, c, d}) {
      out.mesh_indices.push_back(static_cast<std::uint16_t>(index));
    }
  }
  item.mesh_count = static_cast<std::uint32_t>(out.mesh_vertices.size() - first);
  item.index_count = static_cast<std::uint32_t>(out.mesh_indices.size()) - item.index_first;
  return item;
}

}  // namespace grace::view
