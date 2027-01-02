// SPDX-License-Identifier: MIT
// depth_points.h (D560): where the depth test reads the picture, and what it makes of the numbers. On a scene worked out
// here, ray by ray, the known points lie where they should, whichever way the game writes its depths; a picture of
// another moment, another camera or no scene at all is told from it; and nothing is allocated.
#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include "alloc_counter.h"
#include "grace/draw/depth_points.h"

namespace {

using namespace grace::draw;

constexpr float kWide = 1920;
constexpr float kHigh = 1080;
constexpr float kRad = 0.01745329f;

// The player at the origin, the camera 5 m behind and turned `orbit` degrees about them, the person 2 m ahead.
WorldPlace talk(float orbit) {
  const float a = orbit * kRad;
  const float b = 9 * kRad;
  WorldPlace p;
  p.forward = Vec3{std::sin(a) * std::cos(b), -std::sin(b), std::cos(a) * std::cos(b)};
  p.right = Vec3{std::cos(a), 0, -std::sin(a)};
  p.up = Vec3{std::sin(a) * std::sin(b), std::cos(b), std::cos(a) * std::sin(b)};
  p.camera = Vec3{-p.forward.x * 5, 1.5f - p.forward.y * 5, -p.forward.z * 5};
  p.fov_y = 0.84f;
  p.world_up = Vec3{0, 1, 0};
  p.beside = Vec3{0, 0, 2};
  p.height = 1.75f;
  p.object_size = 1;
  p.front.at[0] = Capsule{Vec3{0, 0.95f, 0}, Vec3{0, 1.35f, 0}, 0.17f};
  p.front.at[1] = Capsule{Vec3{0, 1.55f, 0}, Vec3{0, 1.68f, 0}, 0.11f};
  p.front.at[2] = Capsule{Vec3{0.1f, 0.1f, 0}, Vec3{0.1f, 0.9f, 0}, 0.08f};
  p.front.at[3] = Capsule{Vec3{-0.1f, 0.1f, 0.15f}, Vec3{-0.1f, 0.9f, 0}, 0.08f};
  p.front.at[4] = Capsule{Vec3{0.25f, 1.35f, 0}, Vec3{0.35f, 0.85f, 0.1f}, 0.06f};
  p.front.count = 5;
  return p;
}

WorldScreen screen_of(const WorldPlace& p) {
  WorldState state;
  WorldScreen screen;
  for (int i = 0; i < 300; ++i) {
    screen = stand(p, 560, 420, kWide, kHigh, 1.0f / 60, state);
  }
  return screen;
}

// How deep the scene is under a point of the display, by small steps along its ray: a body round each of the player's
// rods, 3 cm thicker than it, the person as one of 20 cm, the ground, and a wall 30 m ahead. Nothing of the code under
// test is used.
float deep(const WorldPlace& p, float x, float y) {
  const float lens = kHigh / 2 / std::tan(p.fov_y / 2);
  const float across = (x * kWide - kWide / 2) / lens;
  const float down = (y * kHigh - kHigh / 2) / lens;
  const Vec3 per{p.forward.x + p.right.x * across - p.up.x * down, p.forward.y + p.right.y * across - p.up.y * down,
                 p.forward.z + p.right.z * across - p.up.z * down};  // per metre of depth
  const auto from_rod = [](const Vec3& at, const Capsule& c, float radius) {
    const Vec3 ab{c.b.x - c.a.x, c.b.y - c.a.y, c.b.z - c.a.z};
    const Vec3 ap{at.x - c.a.x, at.y - c.a.y, at.z - c.a.z};
    const float t = std::clamp((ap.x * ab.x + ap.y * ab.y + ap.z * ab.z) /
                                   std::max(ab.x * ab.x + ab.y * ab.y + ab.z * ab.z, 1e-6f), 0.0f, 1.0f);
    return std::hypot(ap.x - ab.x * t, ap.y - ab.y * t, ap.z - ab.z * t) - radius;
  };
  const Capsule person{Vec3{p.beside.x, 0.2f, p.beside.z}, Vec3{p.beside.x, p.height - 0.2f, p.beside.z}, 0.2f};
  for (float z = 0.2f; z < 200; z += 0.005f) {
    const Vec3 at{p.camera.x + per.x * z, p.camera.y + per.y * z, p.camera.z + per.z * z};
    if (at.y < 0 || at.z > 30 || from_rod(at, person, person.radius) < 0) {
      return z;
    }
    for (std::uint32_t i = 0; i < p.front.count; ++i) {
      if (from_rod(at, p.front.at[i], p.front.at[i].radius + 0.03f) < 0) {
        return z;
      }
    }
  }
  return 1.0e9f;
}

std::vector<float> read_of(const DepthPoints& points, const WorldPlace& scene, bool reversed, float near_m) {
  std::vector<float> out;
  constexpr float kFar = 1500;
  for (std::uint32_t i = 0; i < points.count; ++i) {
    const float z = std::min(deep(scene, points.at[i].x, points.at[i].y), kFar);
    const double a = static_cast<double>(near_m) / (static_cast<double>(kFar) - static_cast<double>(near_m));
    const double r = a * (static_cast<double>(kFar) / static_cast<double>(z) - 1);  // 1 at the near end, 0 at the far
    out.push_back(static_cast<float>(reversed ? r : 1 - r));
  }
  return out;
}

std::uint32_t on(const DepthPoints& points, DepthPoint::On what) {
  return static_cast<std::uint32_t>(std::count_if(points.at.begin(), points.at.begin() + points.count,
                                                  [&](const DepthPoint& p) { return p.on == what; }));
}

std::string words_of(const DepthFit& fit) {
  char text[1024];
  const std::size_t length = depth_fit_words(fit, text, sizeof text);
  CHECK(length == std::strlen(text));
  return text;
}

TEST_CASE("the known points fit the scene's own depths, whichever way they are written (D560)") {
  for (const float orbit : {20.0f, 35.0f, -35.0f, 60.0f, -60.0f}) {
    for (const bool reversed : {false, true}) {
      for (const float near_m : {0.02f, 0.05f, 0.3f}) {
        CAPTURE(orbit);
        CAPTURE(reversed);
        CAPTURE(near_m);
        const WorldPlace p = talk(orbit);
        const DepthPoints points = depth_points(screen_of(p), kWide, kHigh);
        CHECK(on(points, DepthPoint::On::figure) >= 10);
        CHECK(on(points, DepthPoint::On::person) >= 3);
        CHECK(on(points, DepthPoint::On::grid) == kDepthAcross * kDepthDown);
        const DepthFit fit = depth_fit(points, read_of(points, p, reversed, near_m));
        CAPTURE(words_of(fit));
        CHECK(depth_verdict(fit) == DepthVerdict::yes);
        CHECK(fit.reversed == reversed);
        CHECK(fit.near_m == doctest::Approx(near_m).epsilon(0.03));
        CHECK(fit.near_figure == doctest::Approx(near_m).epsilon(0.03));
        CHECK(fit.near_person == doctest::Approx(near_m).epsilon(0.04));
        CHECK(fit.agree == fit.known);
        CHECK(fit.person_agree == fit.person);
        CHECK(fit.off_m < 0.1f);
        CHECK(fit.middle_m > 2);
        CHECK(fit.unusable == 0);
      }
    }
  }
}

TEST_CASE("a point is taken only where what it was chosen for is the nearest that is known (D560)") {
  // Straight behind the player: nothing of the person shows at the player's own height, and no point claims it.
  const DepthPoints behind = depth_points(screen_of(talk(0)), kWide, kHigh);
  const WorldPlace p = talk(0);
  for (std::uint32_t i = 0; i < behind.count; ++i) {
    if (const DepthPoint& one = behind.at[i]; one.on != DepthPoint::On::grid) {
      CAPTURE(one.x);
      CAPTURE(one.y);
      CHECK(std::fabs(deep(p, one.x, one.y) - one.away) < 0.15f);
    }
  }
  // The camera in front of the two, the person nearer: the player's points behind them are left out.
  const WorldPlace round = talk(180);
  const DepthPoints before = depth_points(screen_of(round), kWide, kHigh);
  CHECK(on(before, DepthPoint::On::person) == kDepthUp);
  for (std::uint32_t i = 0; i < before.count; ++i) {
    if (const DepthPoint& one = before.at[i]; one.on != DepthPoint::On::grid) {
      CHECK(std::fabs(deep(round, one.x, one.y) - one.away) < 0.15f);
    }
  }
  // Nobody's figure given, or a screen that stands nowhere.
  WorldPlace bare = talk(35);
  bare.front = Front{};
  CHECK(on(depth_points(screen_of(bare), kWide, kHigh), DepthPoint::On::figure) == 0);
  CHECK(depth_points(WorldScreen{}, kWide, kHigh).count == 0);
  CHECK(depth_points(screen_of(talk(35)), 0, kHigh).count == 0);
}

TEST_CASE("a picture of another moment, another camera or of nothing is told from the scene's (D560)") {
  const WorldPlace p = talk(35);
  const DepthPoints points = depth_points(screen_of(p), kWide, kHigh);
  // Some frames old while the camera turned, or the player somewhere else.
  CHECK(depth_verdict(depth_fit(points, read_of(points, talk(15), true, 0.05f))) == DepthVerdict::no);
  WorldPlace gone = p;
  for (Capsule& rod : gone.front.at) {
    rod.a.x += 3;
    rod.b.x += 3;
  }
  CHECK(depth_verdict(depth_fit(points, read_of(points, gone, true, 0.05f))) == DepthVerdict::no);
  // A few of the figure's points off it, as where a cloak ends: still told by the nearest being 1, never by a camera whose
  // near distance is metres away, which would fit any numbers as small as these.
  std::vector<float> some = read_of(points, p, true, 0.05f);
  for (std::uint32_t i = 0; i < points.count; ++i) {
    if (points.at[i].on == DepthPoint::On::person || i % 5 == 0) {
      some[i] = 0.05f / 30;
    }
  }
  const DepthFit partly = depth_fit(points, some);
  CHECK(depth_verdict(partly) == DepthVerdict::no);
  CHECK(partly.reversed);
  CHECK(partly.near_m == doctest::Approx(0.05f).epsilon(0.03));
  // All of one depth, as a picture just cleared is; words for it.
  for (const float same : {0.0f, 0.5f, 1.0f}) {
    const DepthFit fit = depth_fit(points, std::vector<float>(points.count, same));
    CHECK(depth_verdict(fit) == DepthVerdict::no);
    CHECK(fit.different == 1);
    CHECK(words_of(fit).starts_with("no scene, "));
  }
  // No depths at all.
  const DepthFit none = depth_fit(points, std::vector<float>(points.count, std::numeric_limits<float>::quiet_NaN()));
  CHECK(depth_verdict(none) == DepthVerdict::no);
  CHECK(none.unusable == points.count);
  CHECK(words_of(none).find("no depth at all") != std::string::npos);
  // Fewer numbers than points, and a room too small for the words.
  CHECK(depth_verdict(depth_fit(points, std::vector<float>(2, 0.5f))) == DepthVerdict::no);
  char little[8];
  CHECK(depth_fit_words(none, little, sizeof little) == 7);
  CHECK(depth_fit_words(none, nullptr, 0) == 0);
  const std::string words = words_of(depth_fit(points, read_of(points, p, true, 0.05f)));
  CAPTURE(words);
  CHECK(words.starts_with("a scene, "));
  CHECK(words.find("the nearest is 1; near distance 0.05") != std::string::npos);
}

// The player by fifteen rods, as EldenNet gives them: many more points than the person's.
WorldPlace fifteen(float orbit) {
  WorldPlace p = talk(orbit);
  for (std::uint32_t i = 5; i < 15; ++i) {
    const float up = 0.1f + 0.12f * static_cast<float>(i - 5);
    p.front.at[i] = Capsule{Vec3{i % 2 == 0 ? 0.12f : -0.12f, up, 0.02f}, Vec3{i % 2 == 0 ? 0.14f : -0.14f, up + 0.1f, 0}, 0.06f};
  }
  p.front.count = 15;
  return p;
}

TEST_CASE("a wall behind the player passes for nobody: both of them have to fit (D560)") {
  const WorldPlace p = fifteen(30);
  const DepthPoints points = depth_points(screen_of(p), kWide, kHigh);
  const std::uint32_t figure = on(points, DepthPoint::On::figure);
  REQUIRE(figure >= 30);
  REQUIRE(on(points, DepthPoint::On::person) >= 3);
  CHECK(depth_verdict(depth_fit(points, read_of(points, p, true, 0.05f))) == DepthVerdict::yes);
  // The same scene with nobody in it: the figure's points all agree with a camera of another near distance.
  WorldPlace empty = p;
  empty.front = Front{};
  empty.beside = Vec3{500, 0, 0};
  std::vector<float> wall = read_of(points, empty, true, 0.05f);
  for (std::uint32_t i = 0; i < points.count; ++i) {
    if (points.at[i].on != DepthPoint::On::grid) {
      wall[i] = 0.05f / 30;  // one flat wall behind the two
    }
  }
  const DepthFit fit = depth_fit(points, wall);
  CHECK(fit.agree * 10 >= fit.known * 8);
  CHECK(depth_verdict(fit) == DepthVerdict::no);
  CHECK(depth_person_found(fit) == DepthVerdict::no);
}

TEST_CASE("where too little is known the answer is that, not no (D560)") {
  const auto verdict = [](const WorldPlace& p) {
    const DepthPoints points = depth_points(screen_of(p), kWide, kHigh);
    return depth_verdict(depth_fit(points, read_of(points, p, true, 0.05f)));
  };
  WorldPlace bare = talk(35);
  bare.front = Front{};
  CHECK(verdict(bare) == DepthVerdict::unknown);  // a mod that gives no figure
  WorldPlace alone = talk(35);
  alone.beside = Vec3{-9, 0, 0};
  CHECK(verdict(alone) == DepthVerdict::unknown);  // the person off the display
  CHECK(verdict(talk(-75)) == DepthVerdict::unknown);  // seen from the side: about as far away as each other
  CHECK(verdict(talk(35)) == DepthVerdict::yes);
}

TEST_CASE("how far the person goes on the display says how fast the picture changes (D560)") {
  float x = 0;
  float y = 0;
  float then_x = 0;
  float then_y = 0;
  REQUIRE(depth_person(screen_of(talk(30)), kHigh, x, y));
  REQUIRE(depth_person(screen_of(talk(31)), kHigh, then_x, then_y));
  const Vec3 middle{0, 1.75f / 2, 2};
  const WorldPlace p = talk(30);
  const Vec3 to{middle.x - p.camera.x, middle.y - p.camera.y, middle.z - p.camera.z};
  const float z = to.x * p.forward.x + to.y * p.forward.y + to.z * p.forward.z;
  CHECK(x == doctest::Approx((to.x * p.right.x + to.z * p.right.z) / z / 2 / std::tan(p.fov_y / 2)).epsilon(0.001));
  CHECK(std::fabs(then_x - x) > 0.002f);  // two pixels of 1080 and more for a degree
  CHECK(std::fabs(then_x - x) < 0.02f);
  WorldPlace behind = p;
  behind.beside = Vec3{-p.forward.x * 20, 0, -p.forward.z * 20};
  CHECK_FALSE(depth_person(screen_of(behind), kHigh, x, y));
}

TEST_CASE("the depth test's points and sums allocate nothing (D560)") {
  const WorldPlace p = talk(35);
  const WorldScreen screen = screen_of(p);
  const std::vector<float> read = read_of(depth_points(screen, kWide, kHigh), p, true, 0.05f);
  char text[1024];
  DepthFit fit;
  grace::abi::test::Counts counts;
  {
    const grace::abi::test::Counting counting;
    fit = depth_fit(depth_points(screen, kWide, kHigh), read);
    (void)depth_fit_words(fit, text, sizeof text);
    counts = counting.counts();
  }
  CHECK(counts.allocations == 0);
  CHECK(depth_verdict(fit) == DepthVerdict::yes);
}

}  // namespace
