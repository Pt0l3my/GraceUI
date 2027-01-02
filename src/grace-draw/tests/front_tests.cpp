// SPDX-License-Identifier: MIT
// front.h (D551): what stands before a screen in the world. Its outline on the display is the figure's own, with an edge
// of a pixel or two (D559); only what is nearer than the screen counts; it glides with the camera; the screen takes the
// side it covers less; numbers stay numbers whatever it does; and nothing is allocated.
#include <doctest/doctest.h>

#include <cmath>
#include <limits>
#include <string>

#include "alloc_counter.h"
#include "grace/draw/front.h"
#include "grace/draw/trail.h"

namespace {

using namespace grace::draw;

constexpr float kWide = 1920;
constexpr float kHigh = 1080;
constexpr float kRad = 0.01745329f;

// The camera 5 m behind the character at the origin and a little over them, turned `orbit` degrees about them; the person
// 2 m ahead, the screen beside them.
WorldPlace talk(float orbit = 0, bool left_handed = true) {
  const float hand = left_handed ? 1.0f : -1.0f;
  const float a = orbit * kRad;
  const float b = 9 * kRad;
  WorldPlace p;
  p.forward = Vec3{std::sin(a) * std::cos(b) * hand, -std::sin(b), std::cos(a) * std::cos(b)};
  p.right = Vec3{std::cos(a) * hand, 0, -std::sin(a)};
  p.up = Vec3{std::sin(a) * std::sin(b) * hand, std::cos(b), std::cos(a) * std::sin(b)};
  p.camera = Vec3{-p.forward.x * 5, 1.5f - p.forward.y * 5, -p.forward.z * 5};
  p.fov_y = 0.84f;
  p.world_up = Vec3{0, 1, 0};
  p.beside = Vec3{0, 0, 2};
  p.height = 1.75f;
  p.faces = Vec3{0, 0, 0};
  p.object_size = 1;
  return p;
}

// Somebody upright at (x, z), as a trunk and a head.
Front figure(float x, float z) {
  Front f;
  f.at[0] = Capsule{Vec3{x, 0.2f, z}, Vec3{x, 1.35f, z}, 0.25f};
  f.at[1] = Capsule{Vec3{x, 1.55f, z}, Vec3{x, 1.68f, z}, 0.16f};
  f.count = 2;
  return f;
}

WorldScreen settled(const WorldPlace& p, WorldState* kept = nullptr, int frames = 300) {
  WorldState state;
  WorldState& s = kept != nullptr ? *kept : state;
  WorldScreen screen;
  for (int i = 0; i < frames; ++i) {
    screen = stand(p, 560, 420, kWide, kHigh, 1.0f / 60, s);
  }
  return screen;
}

// Where a point of the world is on the display, and how deep: worked out here anew.
struct Seen {
  float x = 0;
  float y = 0;
  float depth = 0;
};
Seen look(const WorldScreen& s, const Vec3& at) {
  const WorldPlace& p = s.seen;
  const Vec3 d{at.x - p.camera.x, at.y - p.camera.y, at.z - p.camera.z};
  const auto dot = [](const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
  const float lens = kHigh / 2 / std::tan(p.fov_y / 2);
  Seen out;
  out.depth = dot(d, p.forward);
  out.x = kWide / 2 + dot(d, p.right) * lens / out.depth;
  out.y = kHigh / 2 - dot(d, p.up) * lens / out.depth;
  return out;
}

Vec3 on_screen(const WorldScreen& s, float x, float y) {
  return {s.corner.x + s.across.x * x + s.down.x * y, s.corner.y + s.across.y * x + s.down.y * y,
          s.corner.z + s.across.z * x + s.down.z * y};
}

}  // namespace

TEST_CASE("the screen's own depth runs evenly over the display, as 1 by it (D551)") {
  for (const bool left_handed : {true, false}) {
    for (const float orbit : {-40.0f, 0.0f, 35.0f}) {
      WorldPlace p = talk(orbit, left_handed);
      p.front = figure(0, 0);
      WorldScreen s = settled(p);
      REQUIRE(s.visible);
      const FrontSeen f = front_seen(s);
      for (const float x : {0.0f, 200.0f, 560.0f}) {
        for (const float y : {0.0f, 310.0f, 420.0f}) {
          const Seen at = look(s, on_screen(s, x, y));
          CHECK(f.plane[0] * at.x + f.plane[1] * at.y + f.plane[2] == doctest::Approx(1 / at.depth).epsilon(0.001));
        }
      }
    }
  }
}

TEST_CASE("the figure's outline is left free of the screen, and nothing beside it (D551, D559)") {
  for (const bool left_handed : {true, false}) {
    CAPTURE(left_handed);
    WorldPlace p = talk(0, left_handed);
    const WorldScreen without = settled(p);
    CHECK(front_seen(without).count == 0);
    // Somebody before the screen's middle, a metre nearer to the camera.
    const Vec3 middle = on_screen(without, 280, 210);
    p.front = figure(middle.x, middle.z - 1);
    WorldScreen s = without;
    s.seen = p;  // the same screen: the side is another test's
    const FrontSeen f = front_seen(s);
    REQUIRE(f.count == 2);
    const float lens = kHigh / 2 / std::tan(p.fov_y / 2);
    const Seen chest = look(s, Vec3{middle.x, 1.2f, middle.z - 1});
    const float radius = 0.25f * lens / chest.depth;
    CHECK(left_of_it(f, chest.x, chest.y) == 0);
    CHECK(left_of_it(f, chest.x + radius - 1, chest.y) < 0.02f);
    const float half = left_of_it(f, chest.x + radius, chest.y);  // on the outline itself, to smooth it
    CHECK(half > 0.3f);
    CHECK(half < 0.7f);
    CHECK(left_of_it(f, chest.x + radius + 1, chest.y) == 1);  // and whole a pixel past it, near and far alike
    CHECK(left_of_it(f, chest.x - radius - 1, chest.y) == 1);
    const Seen head = look(s, Vec3{middle.x, 1.6f, middle.z - 1});
    CHECK(left_of_it(f, head.x, head.y) == 0);
    CHECK(left_of_it(f, head.x + 0.22f * lens / head.depth, head.y) == 1);  // the head is narrower than the trunk
    // No seam where two rods meet: along the spine nothing of the screen shows.
    for (float y = 0.3f; y < 1.66f; y += 0.02f) {
      const Seen at = look(s, Vec3{middle.x, y, middle.z - 1});
      CHECK(left_of_it(f, at.x, at.y) < 0.25f);
    }
  }
}

TEST_CASE("only what is nearer than the screen takes of it (D551)") {
  WorldPlace p = talk();
  const WorldScreen without = settled(p);
  const Vec3 middle = on_screen(without, 280, 210);
  WorldScreen s = without;
  s.seen.front = figure(middle.x, middle.z + 1);  // behind it
  CHECK(front_seen(s).count == 0);
  CHECK(taken(s) == 0);
  s.seen.front = figure(middle.x - 4, middle.z - 1);  // before it, and well beside it
  CHECK(front_seen(s).count == 0);
  // A rod through the screen: its near half takes, its far half doesn't.
  s.seen.front = Front{};
  s.seen.front.at[0] = Capsule{Vec3{middle.x, middle.y, middle.z - 1.5f}, Vec3{middle.x + 0.4f, middle.y, middle.z + 1.5f}, 0.1f};
  s.seen.front.count = 1;
  const FrontSeen f = front_seen(s);
  REQUIRE(f.count == 1);
  const Seen near_end = look(s, Vec3{middle.x, middle.y, middle.z - 1.4f});
  const Seen far_end = look(s, Vec3{middle.x + 0.39f, middle.y, middle.z + 1.4f});
  CHECK(left_of_it(f, near_end.x, near_end.y) < 0.02f);
  CHECK(left_of_it(f, far_end.x, far_end.y) == 1);
}

TEST_CASE("a figure at the camera, behind it, or all around it gives numbers (D551)") {
  WorldPlace p = talk();
  WorldScreen s = settled(p);
  const float places[] = {-4.9f, -5.0f, -5.3f, -7.0f};
  for (const float z : places) {
    s.seen.front = figure(0.1f, z);
    s.seen.front.at[2] = Capsule{Vec3{0, 1, z}, Vec3{0, 1, 3}, 0.3f};  // from there to past the person
    s.seen.front.at[3] = Capsule{Vec3{0, 1, 0}, Vec3{0, 1, 0}, 0.3f};  // no length
    s.seen.front.count = 4;
    const FrontSeen f = front_seen(s);
    for (float x = 0; x <= kWide; x += 240) {
      for (float y = 0; y <= kHigh; y += 180) {
        const float left = left_of_it(f, x, y);
        CHECK(std::isfinite(left));
        CHECK(left >= 0);
        CHECK(left <= 1);
      }
    }
    CHECK(std::isfinite(taken(s)));
  }
}

TEST_CASE("a front of a thousand rods, of none's thickness or of no number is refused with its place (D551)") {
  WorldPlace p = talk();
  p.front = figure(0, 0);
  CHECK(valid_place(p));
  p.front.count = kFrontMost + 1;
  CHECK_FALSE(valid_place(p));
  p.front = figure(0, 0);
  p.front.at[1].radius = 0;
  CHECK_FALSE(valid_place(p));
  p.front.at[1].radius = 2.5f;
  CHECK_FALSE(valid_place(p));
  p.front.at[1].radius = std::numeric_limits<float>::quiet_NaN();
  CHECK_FALSE(valid_place(p));
  p.front = figure(0, 0);
  p.front.at[0].b.y = std::numeric_limits<float>::infinity();
  CHECK_FALSE(valid_place(p));
  p.front.count = 0;  // what lies past the count is nobody's
  CHECK(valid_place(p));
}

TEST_CASE("the screen takes the side of the person that the figure covers less, and not for a moment's sake (D551)") {
  WorldPlace p = talk(6);  // a little off: without a figure one side is the better by some degrees
  WorldState state;
  const WorldScreen first = settled(p, &state);
  const int side = state.side;
  const Vec3 middle = on_screen(first, 280, 210);
  p.front = figure(middle.x, middle.z - 1);  // right before where it stands
  WorldScreen covered = first;
  covered.seen = p;
  REQUIRE(taken(covered) >= 0.25f);
  settled(p, &state, 30);
  CHECK(state.side == side);  // half a second: it stays
  const WorldScreen after = settled(p, &state, 120);
  CHECK(state.side == -side);
  CHECK(taken(after) < 0.1f);
  settled(p, &state, 600);
  CHECK(state.side == -side);  // and there it rests
  // Anew beside somebody, it begins on the better side.
  WorldState fresh;
  settled(p, &fresh);
  CHECK(fresh.side == -side);
}

TEST_CASE("a figure never drives the screen past the display's edge (D551)") {
  // The camera a metre behind the character, whose body fills the picture's middle; somebody near and to the left: one
  // side is wholly behind the character, the other's middle past the edge.
  WorldPlace p = talk();
  p.camera = Vec3{0, 1.5f, -1.0f};
  p.forward = Vec3{0, 0, 1};
  p.up = Vec3{0, 1, 0};
  p.right = Vec3{1, 0, 0};
  p.beside = Vec3{-0.9f, 0, 1.2f};
  p.object_size = 0.5f;
  WorldState state;
  const WorldScreen free = settled(p, &state, 240);
  REQUIRE(free.visible);
  float x = 0;
  float y = 0;
  REQUIRE(to_display(free, free.width / 2, free.height / 2, x, y));
  CHECK(x > 0);
  const int side = state.side;
  p.front = Front{};
  p.front.at[0] = Capsule{Vec3{0, 0.8f, -0.2f}, Vec3{0, 1.6f, -0.2f}, 0.45f};
  p.front.at[1] = Capsule{Vec3{-0.35f, 0.8f, -0.2f}, Vec3{-0.35f, 1.6f, -0.2f}, 0.3f};
  p.front.count = 2;
  const WorldScreen after = settled(p, &state, 300);
  CHECK(taken(after) > 0.7f);
  CHECK(state.side == side);
  REQUIRE(to_display(after, after.width / 2, after.height / 2, x, y));
  CHECK(x > 0);
  CHECK(x < kWide);
}

TEST_CASE("the figure glides with the camera, each rod with its own; another number of them is taken at once (D551)") {
  WorldPlace a = talk();
  WorldPlace b = talk();
  a.front = figure(0, 0);
  b.front = figure(0.1f, 0.2f);
  const WorldPlace half = between(a, b, 0.5f);
  REQUIRE(half.front.count == 2);
  CHECK(half.front.at[1].a.x == doctest::Approx(0.05f));
  CHECK(half.front.at[0].b.z == doctest::Approx(0.1f));
  CHECK(half.front.at[0].radius == doctest::Approx(0.25f));
  a.front.count = 1;
  CHECK(between(a, b, 0.25f).front.at[0].a.x == doctest::Approx(0.1f));
  CHECK_FALSE(same_place(a, b));
}

TEST_CASE("it allocates nothing, and the shader says the sums' own numbers (D551)") {
  WorldPlace p = talk();
  p.front = figure(0, 0);
  WorldState state;
  WorldScreen s = settled(p, &state);
  float sum = 0;
  grace::abi::test::Counts counts;
  {
    const grace::abi::test::Counting counting;
    s = stand(p, 560, 420, kWide, kHigh, 1.0f / 60, state);
    sum = taken(s) + left_of_it(front_seen(s), 900, 500);
    counts = counting.counts();
  }
  CHECK(sum >= 0);
  CHECK(counts.allocations == 0);
  const std::string hlsl(kFrontHlsl, kFrontHlslLength);
  CHECK(hlsl.find("float4 rods[" + std::to_string(2 * kFrontMost) + "]") != std::string::npos);
  CHECK(hlsl.find("ps_main") != std::string::npos);
}
