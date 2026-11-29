// SPDX-License-Identifier: MIT
// The in-game map in 3D (D305): the browser's orbit camera (web/src/map/camera.ts), the ground under a point of the
// frame, and the relief's mesh, projected onto the frame with its cells painted farthest first and a hole wherever the
// space showed no height.
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

#include "grace/view/map_relief.h"

using namespace grace::view;

namespace {

constexpr float kPi = 3.14159265358979f;

// A field of `n` × `n` samples over `metres` a side, from a function of the map's fractions.
template <typename F>
ReliefField field_of(std::uint32_t n, float metres, F height) {
  ReliefField f;
  f.columns = n;
  f.rows = n;
  f.metres_w = metres;
  f.metres_h = metres;
  f.samples.resize(std::size_t{n} * n);
  for (std::uint32_t j = 0; j < n; ++j) {
    for (std::uint32_t i = 0; i < n; ++i) {
      const float h = height(static_cast<float>(i) / static_cast<float>(n - 1),
                             static_cast<float>(j) / static_cast<float>(n - 1));
      f.samples[std::size_t{j} * n + i] = h;
      if (h > f.top) {
        f.top = h;
      }
    }
  }
  return f;
}

ReliefField flat(float metres) {
  return field_of(5, metres, [](float, float) { return 0.0f; });
}

// A hill in the middle, 400 m high.
ReliefField hill() {
  return field_of(65, 8000, [](float u, float v) {
    const float d = std::hypot(u - 0.5f, v - 0.5f);
    return std::max(0.0f, 400 * (1 - d * 3));
  });
}

constexpr Rect kFrame{100, 50, 800, 600};

}  // namespace

TEST_CASE("a relief field: bilinear between its samples, NaN where one is missing (D305)") {
  ReliefField f = field_of(3, 100, [](float u, float) { return u * 10; });
  CHECK(f.at(0, 0) == doctest::Approx(0));
  CHECK(f.at(0.25f, 0.5f) == doctest::Approx(2.5));
  CHECK(f.at(1, 1) == doctest::Approx(10));
  CHECK(f.at(-1, 2) == doctest::Approx(0));  // kept to the map
  f.samples[4] = std::numeric_limits<float>::quiet_NaN();  // the middle sample
  CHECK(std::isnan(f.at(0.4f, 0.4f)));
  CHECK(f.at(1, 0) == doctest::Approx(10));
  // A grid that overhangs the map: its span stretches it.
  ReliefField wide = field_of(3, 100, [](float u, float) { return u * 10; });
  wide.span_x = 2;
  CHECK(wide.at(1, 0) == doctest::Approx(5));
}

TEST_CASE("the home view: the whole land from straight above, north up, as the browser's (D305, D300)") {
  const ReliefField f = flat(8000);
  const Orbit home = relief_home(f, kFrame.w / kFrame.h);
  CHECK(home.x == doctest::Approx(4000));
  CHECK(home.z == doctest::Approx(4000));
  CHECK(home.yaw == 0);
  CHECK(home.pitch == 0);
  CHECK(relief_status(home) == "Facing north, from straight above.");
  CHECK(relief_zoom(home, f, kFrame.w / kFrame.h) == doctest::Approx(1));
  // The frame's middle is the target; its top edge is just past the map's north edge, its bottom just past its south.
  float x = 0;
  float z = 0;
  REQUIRE(relief_ground_at(home, f, kFrame, kFrame.x + kFrame.w / 2, kFrame.y + kFrame.h / 2, x, z));
  CHECK(x == doctest::Approx(4000).epsilon(0.001));
  CHECK(z == doctest::Approx(4000).epsilon(0.001));
  REQUIRE(relief_ground_at(home, f, kFrame, kFrame.x + kFrame.w / 2, kFrame.y, x, z));
  CHECK(z < 0);
  CHECK(z > -400);
  REQUIRE(relief_ground_at(home, f, kFrame, kFrame.x + kFrame.w / 2, kFrame.bottom(), x, z));
  CHECK(z > 8000);
  CHECK(z < 8400);
  // East is to the right.
  REQUIRE(relief_ground_at(home, f, kFrame, kFrame.right(), kFrame.y + kFrame.h / 2, x, z));
  CHECK(x > 8000);
}

TEST_CASE("the orbit is kept to the map: target on the land, tilt to 60°, a whole turn, near and far (D305)") {
  const ReliefField f = flat(8000);
  Orbit o{-50, 9000, 1e9f, -kPi / 2, 2.0f};
  o = relief_clamp(o, f);
  CHECK(o.x == 0);
  CHECK(o.z == 8000);
  CHECK(o.pitch == doctest::Approx(kReliefPitchMax));
  CHECK(o.yaw == doctest::Approx(3 * kPi / 2));
  CHECK(o.distance < 1e9f);
  CHECK(relief_zoom(o, f, 4.0f / 3) < 1);
  o.distance = 0;
  o.pitch = -1;
  o = relief_clamp(o, f);
  CHECK(o.distance == doctest::Approx(8000.0f / 400));
  CHECK(o.pitch == 0);
}

TEST_CASE("a step across the screen goes the way the eye faces: north at first, east once turned (D305)") {
  Orbit o{4000, 4000, 1000, 0, 0};
  Orbit ahead = relief_pan(o, 0, 1);
  CHECK(ahead.x == doctest::Approx(4000));
  CHECK(ahead.z == doctest::Approx(3900));  // north is −Z
  Orbit right = relief_pan(o, 1, 0);
  CHECK(right.x == doctest::Approx(4100));
  o.yaw = kPi / 2;  // facing east
  ahead = relief_pan(o, 0, 1);
  CHECK(ahead.x == doctest::Approx(4100));
  CHECK(ahead.z == doctest::Approx(4000));
  right = relief_pan(o, 1, 0);
  CHECK(right.z == doctest::Approx(4100));  // the right of east is south
}

TEST_CASE("the view in words: which way it faces, and its tilt (D305)") {
  CHECK(relief_status(Orbit{0, 0, 1, kPi / 2, 40 * kPi / 180}) == "Facing east, tilted 40°.");
  CHECK(relief_status(Orbit{0, 0, 1, kPi, 0}) == "Facing south, from straight above.");
  CHECK(relief_status(Orbit{0, 0, 1, 7 * kPi / 4, 0.1f}) == "Facing north-west, tilted 6°.");
  CHECK(relief_status(Orbit{0, 0, 1, 2 * kPi - 0.01f, 0}) == "Facing north, from straight above.");
}

TEST_CASE("the relief's mesh: on the frame, the texture's uv, its indices within it (D305)") {
  const ReliefField f = hill();
  DisplayList out;
  const Orbit home = relief_home(f, kFrame.w / kFrame.h);
  const Item item = relief_mesh(f, home, kFrame, 77, out);
  CHECK(item.shape == Shape::mesh);
  CHECK(item.texture == 77);
  CHECK(item.mesh_first == 0);
  REQUIRE(item.mesh_count == out.mesh_vertices.size());
  CHECK(item.mesh_count <= (kReliefCells + 1) * (kReliefCells + 1));
  CHECK(item.mesh_count > 1000);
  CHECK(item.index_count % 6 == 0);
  CHECK(item.index_count == out.mesh_indices.size());
  for (const std::uint16_t i : out.mesh_indices) {
    REQUIRE(i < item.mesh_count);
  }
  // From straight above, the map's middle is at the frame's middle, and the map's north-west corner up and to the left.
  bool middle = false;
  for (const MeshVertex& v : out.mesh_vertices) {
    if (std::abs(v.u - 0.5f) < 0.01f && std::abs(v.v - 0.5f) < 0.01f) {
      middle = true;
      CHECK(v.x == doctest::Approx(kFrame.x + kFrame.w / 2).epsilon(0.02));
      CHECK(v.y == doctest::Approx(kFrame.y + kFrame.h / 2).epsilon(0.02));
    }
    if (v.u == 0 && v.v == 0) {
      CHECK(v.x < kFrame.x + kFrame.w / 2);
      CHECK(v.y < kFrame.y + kFrame.h / 2);
    }
  }
  CHECK(middle);
  // A second mesh in the same list counts from its own first vertex and index.
  const Item second = relief_mesh(f, home, kFrame, 77, out);
  CHECK(second.mesh_first == item.mesh_count);
  CHECK(second.index_first == item.index_count);
  CHECK(second.index_count == item.index_count);
}

TEST_CASE("tilted, the far land is painted first and the near land over it (D305)") {
  const ReliefField f = hill();
  Orbit o = relief_home(f, kFrame.w / kFrame.h);
  o.pitch = kReliefPitchMax;
  o.distance *= 0.6f;
  DisplayList out;
  const Item item = relief_mesh(f, o, kFrame, 77, out);
  REQUIRE(item.index_count >= 12);
  // Facing north, tilted: the farthest cells are to the north (low v, high on the frame), the nearest to the south.
  const auto mean_v = [&](std::uint32_t triangle) {
    float sum = 0;
    for (std::uint32_t k = 0; k < 3; ++k) {
      sum += out.mesh_vertices[out.mesh_indices[triangle * 3 + k]].v;
    }
    return sum / 3;
  };
  const std::uint32_t triangles = item.index_count / 3;
  CHECK(mean_v(0) < mean_v(triangles - 1));
  CHECK(mean_v(0) < o.z / f.metres_h);
  CHECK(mean_v(triangles - 1) > o.z / f.metres_h);
}

TEST_CASE("no cell is drawn where the space showed no height (invariant 2, D297, D305)") {
  ReliefField f = hill();
  DisplayList whole;
  const Orbit home = relief_home(f, kFrame.w / kFrame.h);
  const Item all = relief_mesh(f, home, kFrame, 77, whole);
  // The east half not shown.
  for (std::uint32_t j = 0; j < f.rows; ++j) {
    for (std::uint32_t i = f.columns / 2 + 1; i < f.columns; ++i) {
      f.samples[std::size_t{j} * f.columns + i] = std::numeric_limits<float>::quiet_NaN();
    }
  }
  DisplayList half;
  const Item some = relief_mesh(f, home, kFrame, 77, half);
  CHECK(some.index_count < all.index_count * 6 / 10);
  CHECK(some.index_count > all.index_count * 4 / 10);
  for (std::uint32_t t = 0; t < some.index_count; ++t) {
    CHECK(half.mesh_vertices[half.mesh_indices[t]].u <= 0.5f + 1.0f / 64);
  }
}

TEST_CASE("an empty frame or field draws nothing (D305)") {
  DisplayList out;
  CHECK(relief_mesh(hill(), Orbit{}, Rect{0, 0, 0, 100}, 77, out).index_count == 0);
  CHECK(relief_mesh(ReliefField{}, Orbit{}, kFrame, 77, out).index_count == 0);
  CHECK(out.mesh_vertices.empty());
  float x = 0;
  float z = 0;
  CHECK_FALSE(relief_ground_at(Orbit{}, hill(), Rect{}, 0, 0, x, z));
}
