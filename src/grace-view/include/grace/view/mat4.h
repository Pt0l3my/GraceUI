// SPDX-License-Identifier: MIT
// mat4.h: the small 3D maths the in-game map and graph share (D305, D362), pure: column-major 4 × 4 matrices, as the
// browser's web/src/map/camera.ts, so that both views project a point to the same pixel.
#pragma once

#include <array>
#include <cmath>
#include <cstddef>

namespace grace::view::m4 {

using Vec3 = std::array<float, 3>;
using Mat4 = std::array<float, 16>;  // column-major, as the browser's

inline Vec3 sub(const Vec3& a, const Vec3& b) noexcept { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
inline Vec3 cross(const Vec3& a, const Vec3& b) noexcept {
  return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
inline float dot(const Vec3& a, const Vec3& b) noexcept { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline Vec3 normalise(const Vec3& a) noexcept {
  const float l = std::sqrt(dot(a, a));
  return l > 0 ? Vec3{a[0] / l, a[1] / l, a[2] / l} : a;
}

inline Mat4 multiply(const Mat4& a, const Mat4& b) noexcept {
  Mat4 out{};
  for (std::size_t c = 0; c < 4; ++c) {
    for (std::size_t r = 0; r < 4; ++r) {
      float sum = 0;
      for (std::size_t k = 0; k < 4; ++k) {
        sum += a[k * 4 + r] * b[c * 4 + k];
      }
      out[c * 4 + r] = sum;
    }
  }
  return out;
}

inline Mat4 perspective(float fov_y, float aspect, float z_near, float z_far) noexcept {
  const float f = 1 / std::tan(fov_y / 2);
  Mat4 m{};
  m[0] = f / aspect;
  m[5] = f;
  m[10] = (z_far + z_near) / (z_near - z_far);
  m[11] = -1;
  m[14] = (2 * z_far * z_near) / (z_near - z_far);
  return m;
}

inline Mat4 look_at(const Vec3& eye, const Vec3& target, const Vec3& up) noexcept {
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

// A point through a matrix: its clip coordinates' x, y and w.
struct Clip {
  float x = 0;
  float y = 0;
  float w = 0;
};
inline Clip transform(const Mat4& m, float x, float y, float z) noexcept {
  return {m[0] * x + m[4] * y + m[8] * z + m[12], m[1] * x + m[5] * y + m[9] * z + m[13],
          m[3] * x + m[7] * y + m[11] * z + m[15]};
}

}  // namespace grace::view::m4
