// SPDX-License-Identifier: MIT
// trail.h (D522): a panel in the world glides while the camera turns, whatever the beat of the game's frames and the
// display's; it jumps where the camera does; and it waits for nothing and allocates nothing.
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "alloc_counter.h"
#include "grace/draw/trail.h"

namespace {

using namespace grace;
using draw::PlacedPanel;
using draw::Trail;
using draw::Vec3;
using draw::WorldPlace;

constexpr float kRad = 0.01745329f;

// A camera 4 m behind the character at the origin, turned `degrees` about them; the person 2 m ahead.
WorldPlace turned(double degrees) {
  const float a = static_cast<float>(degrees) * kRad;
  WorldPlace p;
  p.forward = Vec3{std::sin(a), 0, std::cos(a)};
  p.right = Vec3{std::cos(a), 0, -std::sin(a)};
  p.up = Vec3{0, 1, 0};
  p.camera = Vec3{-4 * p.forward.x, 1.5f, -4 * p.forward.z};
  p.fov_y = 0.84f;
  p.world_up = Vec3{0, 1, 0};
  p.beside = Vec3{0, 0, 2};
  p.height = 1.75f;
  return p;
}

// Where the panel's middle is on a 1920 by 1080 display, on the side it took first.
float middle_of(const WorldPlace& p) {
  draw::WorldState state;
  state.side = 1;
  state.shown = 1;
  state.beside = p.beside;
  const draw::WorldScreen s = draw::stand(p, 460, 300, 1920, 1080, 0, state);
  float x = 0, y = 0;
  REQUIRE(draw::to_display(s, 230, 150, x, y));
  return x;
}

// A steady turn of 40 degrees a second, read by the mod once in each of the game's frames, `game_us` long give or take
// `game_off`, and shown in pictures `shown_us` apart, give or take `shown_off`. How far the panel strays from its even
// way, in pixels, and in how many pictures it stands still: with the trail, or with the newest place alone.
struct Way {
  float strays = 0;
  int still = 0;
  int pictures = 0;
};
Way turn(double game_us, double game_off, double shown_us, double shown_off, bool trail_kept) {
  const auto degrees = [](double us) { return -20 + us * 40e-6; };
  std::uint32_t seed = 7;
  const auto off = [&](double most) {
    seed = seed * 1664525u + 1013904223u;
    return (static_cast<double>(seed >> 8) / 16777215.0 * 2 - 1) * most;
  };
  Trail trail;
  PlacedPanel newest;
  Way way;
  float before = 0;
  double read_at = 0;
  std::uint64_t frame = 0;
  float gap = 0;
  for (double beat = 0; beat < 1'000'000; beat += shown_us) {
    const double now = beat + 5000 + off(shown_off);
    while (read_at <= now) {
      newest = PlacedPanel{9, static_cast<std::int64_t>(read_at), ++frame, turned(degrees(std::floor(read_at)))};
      read_at = static_cast<double>(frame) * game_us + off(game_off);
    }
    WorldPlace seen = newest.place;
    if (trail_kept) {
      trail.take(newest);
      REQUIRE(trail.at(static_cast<std::int64_t>(now), seen));
      gap = trail.delay_us();
    }
    const float x = middle_of(seen);
    if (beat > 300'000) {  // the beat is known by then
      const float even = middle_of(turned(degrees(now - (trail_kept ? static_cast<double>(gap) : 0))));
      way.strays = std::max(way.strays, std::fabs(x - even));
      way.still += std::fabs(x - before) < 0.01f ? 1 : 0;
      ++way.pictures;
    }
    before = x;
  }
  return way;
}

// The same turn of a camera that moves once in each of the game's frames, read by a mod on a beat of its own, `read_us`
// apart give or take `read_off`: how long a step from one picture to the next is at the shortest and at the longest, in
// steps of an even way, once the beat is known, and how far behind the camera the panel is. `watched`: the mod says a
// place only where the camera has moved since it looked last.
struct Steps {
  float shortest = 1000;
  float longest = 0;
  float behind_ms = 0;
};
Steps read_apart(double read_us, double read_off, double shown_us, bool watched) {
  constexpr double kGameUs = 16667;
  std::uint32_t seed = 7;
  const auto off = [&](double most) {
    seed = seed * 1664525u + 1013904223u;
    return (static_cast<double>(seed >> 8) / 16777215.0 * 2 - 1) * most;
  };
  Trail trail;
  PlacedPanel newest;
  Steps steps;
  double read_at = 0;
  double told = -1;
  double before = 0;
  std::uint64_t readings = 0;
  for (double now = 3000; now < 3'000'000; now += shown_us) {
    while (read_at <= now) {
      const double frame = std::floor(read_at / kGameUs);
      if (!watched || frame != told) {
        newest = PlacedPanel{9, static_cast<std::int64_t>(read_at), ++readings, turned(-60 + frame * kGameUs * 40e-6)};
        told = frame;
      }
      read_at += read_us + off(read_off);
    }
    trail.take(newest);
    WorldPlace seen;
    REQUIRE(trail.at(static_cast<std::int64_t>(now), seen));
    const double degrees = static_cast<double>(std::atan2(seen.forward.x, seen.forward.z) / kRad);
    if (now > 1'000'000) {
      const auto step = static_cast<float>((degrees - before) / (shown_us * 40e-6));
      steps.longest = std::max(steps.longest, step);
      steps.shortest = std::min(steps.shortest, step);
      steps.behind_ms = std::max(steps.behind_ms, static_cast<float>((-60 + now * 40e-6 - degrees) / 40 * 1000));
    }
    before = degrees;
  }
  return steps;
}

// The same watching mod, which says the place again every `again_ms` while nothing moves (docs/modders/world.md): a second
// of turning, `stood_ms` of standing still, then turning again. From there on: how far behind the camera the panel is at
// the most once it has set off, and its longest step, in steps of an even way.
Steps set_off(double again_ms, double again_off, double stood_ms, double first_ms) {
  constexpr double kGameUs = 16667;
  constexpr double kShownUs = 8333;
  std::uint32_t seed = 7;
  const auto off = [&](double most) {
    seed = seed * 1664525u + 1013904223u;
    return (static_cast<double>(seed >> 8) / 16777215.0 * 2 - 1) * most;
  };
  const double from = first_ms * 1000;
  const double until = from + 60 * kGameUs;
  const double again = until + stood_ms * 1000;
  const auto degrees_at = [&](double us) {
    const double frame = std::floor(us / kGameUs) * kGameUs;
    return -60 + 40e-6 * (std::max(0.0, std::min(frame, until) - from) + std::max(0.0, frame - again));
  };
  Trail trail;
  PlacedPanel newest;
  Steps steps;
  double read_at = 0, told = -1000, said_at = 0, due = 0, before = 0;
  std::uint64_t readings = 0;
  for (double now = 3000; now < again + 2'000'000; now += kShownUs) {
    while (read_at <= now) {
      const double degrees = degrees_at(read_at);
      if (degrees != told || read_at - said_at >= due) {
        newest = PlacedPanel{9, static_cast<std::int64_t>(read_at), ++readings, turned(degrees)};
        told = degrees;
        said_at = read_at;
        due = again_ms * 1000 + off(again_off * 1000);
      }
      read_at += 2000 + off(200);
    }
    trail.take(newest);
    WorldPlace seen;
    REQUIRE(trail.at(static_cast<std::int64_t>(now), seen));
    const double degrees = static_cast<double>(std::atan2(seen.forward.x, seen.forward.z) / kRad);
    if (now > again) {
      steps.longest = std::max(steps.longest, static_cast<float>((degrees - before) / (kShownUs * 40e-6)));
      steps.shortest = std::min(steps.shortest, static_cast<float>((degrees - before) / (kShownUs * 40e-6)));
      steps.behind_ms = std::max(steps.behind_ms, trail.delay_us() / 1000);
    }
    before = degrees;
  }
  return steps;
}

}  // namespace

TEST_CASE("after the player stood still the panel is no further behind than before, and sets off as evenly (D532)") {
  for (const double stood : {400.0, 3000.0}) {
    for (const double again : {33.0, 50.0, 90.0, 98.0, 110.0, 1e9}) {
      CAPTURE(stood);
      CAPTURE(again);
      const Steps s = set_off(again, again < 1e6 ? 4 : 0, stood, 200);
      CHECK(s.behind_ms < 22);
      CHECK(s.longest < 1.35f);
      CHECK(s.shortest >= -0.001f);  // never back
    }
  }
  // The first thing a panel hears is a place a while before the camera moves: that wait is no measure either.
  for (const double first : {20.0, 70.0, 95.0}) {
    CAPTURE(first);
    Trail trail;
    WorldPlace out;
    trail.take(PlacedPanel{9, 1000, 1, turned(0)});
    REQUIRE(trail.at(2000, out));
    std::int64_t now = 1000 + static_cast<std::int64_t>(first * 1000);
    for (std::uint64_t i = 2; i < 32; ++i, now += 16'667) {
      trail.take(PlacedPanel{9, now, i, turned(static_cast<double>(i))});
      REQUIRE(trail.at(now + 3000, out));
    }
    CHECK(trail.delay_us() < 25'000);
  }
}

TEST_CASE("a mod that reads the game on a beat of its own: the more often it looks, the evener its panel's turn (D526)") {
  for (const double shown : {16667.0, 8333.0}) {
    const Steps apart = read_apart(33600, 1000, shown, false);
    const Steps watched = read_apart(2000, 200, shown, true);
    std::printf("  %.0f pictures a second: read every 33 ms, a step is %.2f to %.2f of an even one, %.0f ms behind at the "
                "most; watched every 2 ms, %.2f to %.2f, %.0f ms\n",
                1e6 / shown, static_cast<double>(apart.shortest), static_cast<double>(apart.longest),
                static_cast<double>(apart.behind_ms), static_cast<double>(watched.shortest),
                static_cast<double>(watched.longest), static_cast<double>(watched.behind_ms));
    CHECK(apart.shortest > 0.4f);  // it never stands still, and never runs back
    CHECK(apart.longest < 1.6f);
    CHECK(watched.shortest > 0.8f);
    CHECK(watched.longest < 1.2f);
    CHECK(watched.behind_ms < 0.6f * apart.behind_ms);
  }
}

TEST_CASE("the camera turns and the panel glides, whatever the beat of the game's frames and the display's (D522)") {
  struct Beat {
    const char* name;
    double game, game_off, shown, shown_off;
  };
  for (const Beat& b : {Beat{"60 of each, out of step", 16667, 1500, 16667, 1500},
                        Beat{"60 of the game's, 120 shown: frame generation", 16667, 1500, 8333, 800},
                        Beat{"40 of the game's, 160 shown", 25000, 2500, 6250, 700},
                        Beat{"a mod that says it 20 times a second", 50000, 2000, 16667, 1500}}) {
    CAPTURE(b.name);
    const Way kept = turn(b.game, b.game_off, b.shown, b.shown_off, true);
    const Way alone = turn(b.game, b.game_off, b.shown, b.shown_off, false);
    std::printf("  %s: strays %.2f px, still in %d of %d pictures; with the newest place alone %.2f px, %d\n", b.name,
                static_cast<double>(kept.strays), kept.still, kept.pictures, static_cast<double>(alone.strays), alone.still);
    CHECK(kept.still == 0);
    CHECK(kept.strays < 1.0f);
    CHECK(alone.strays > 5 * kept.strays);  // what it is for
  }
}

TEST_CASE("between two places the camera stays a camera") {
  const WorldPlace a = turned(0);
  WorldPlace b = turned(12);
  b.fov_y = 0.9f;
  b.beside = Vec3{1, 0, 2};
  const WorldPlace half = draw::between(a, b, 0.5f);
  CHECK(draw::valid_place(half));
  CHECK(half.forward.x == doctest::Approx(std::sin(6 * kRad)).epsilon(0.001));
  CHECK(half.fov_y == doctest::Approx(0.87f));
  CHECK(half.beside.x == doctest::Approx(0.5f));
  for (const float t : {0.0f, 1.0f}) {
    const WorldPlace end = draw::between(a, b, t);
    CHECK(end.right.z == doctest::Approx((t > 0 ? b : a).right.z));
    CHECK(end.camera.x == doctest::Approx((t > 0 ? b : a).camera.x));
  }
  // A right-handed world's stays right-handed.
  WorldPlace c = a;
  WorldPlace d = b;
  c.right = Vec3{-c.right.x, 0, -c.right.z};
  d.right = Vec3{-d.right.x, 0, -d.right.z};
  CHECK(draw::between(c, d, 0.5f).right.x == doctest::Approx(-half.right.x));
}

TEST_CASE("where the camera jumps, the panel jumps with it; another panel, a second word for a frame, a clock gone back") {
  Trail trail;
  WorldPlace out;
  CHECK_FALSE(trail.at(0, out));
  const auto put = [&](std::int64_t us, std::uint64_t frame, const WorldPlace& place, std::uint64_t panel = 3) {
    trail.take(PlacedPanel{panel, us, frame, place});
  };
  const auto forward_at = [&](std::int64_t us) {
    REQUIRE(trail.at(us, out));
    return std::atan2(out.forward.x, out.forward.z) / kRad;
  };
  put(10'000, 1, turned(0));
  CHECK(forward_at(9'000) == doctest::Approx(0));
  put(20'000, 2, turned(4));
  CHECK(trail.gap_us() == doctest::Approx(10'000));
  CHECK(forward_at(25'000) == doctest::Approx(2).epsilon(0.01));
  CHECK(forward_at(30'000) == doctest::Approx(4));
  CHECK(forward_at(90'000) == doctest::Approx(4));  // its mod is silent: it holds, and never runs ahead
  put(20'000, 2, turned(4));                        // read again, as at each picture the game has not moved on in
  CHECK(forward_at(25'000) == doctest::Approx(2).epsilon(0.01));
  put(21'000, 2, turned(5));  // the same frame said twice: the same moment
  CHECK(trail.gap_us() == doctest::Approx(10'000));
  CHECK(forward_at(25'000) == doctest::Approx(2.5).epsilon(0.01));
  put(900'000, 2, turned(5));  // a pause, the mod still saying so for the same frame: heard, so it stays in sight
  CHECK(trail.heard_us() == 900'000);
  CHECK(trail.gap_us() == doctest::Approx(10'000));
  CHECK(forward_at(900'500) == doctest::Approx(5));

  put(30'000, 3, turned(90));  // a cut
  CHECK(forward_at(34'000) == doctest::Approx(5));
  CHECK(forward_at(36'000) == doctest::Approx(90));

  WorldPlace moved = turned(90);
  moved.beside.x += 5;
  put(40'000, 4, moved);  // the person is somewhere else at once
  REQUIRE(trail.at(44'000, out));
  CHECK(out.beside.x == doctest::Approx(0));
  REQUIRE(trail.at(46'000, out));
  CHECK(out.beside.x == doctest::Approx(5));

  put(15'000, 0, turned(1));  // a clock that went back
  CHECK(forward_at(16'000) == doctest::Approx(1));
  put(500'000, 5, turned(2));  // a hitch is no measure
  CHECK(trail.gap_us() == doctest::Approx(10'000));
  put(510'000, 1, turned(50), 4);  // another panel in the slot
  CHECK(trail.gap_us() == 0);
  CHECK(forward_at(510'000) == doctest::Approx(50));
  CHECK(trail.panel() == 4);
}

TEST_CASE("the trail allocates nothing") {
  Trail trail;
  WorldPlace out;
  const abi::test::Counting counting;
  for (int i = 1; i < 500; ++i) {
    trail.take(PlacedPanel{1, i * 8000, static_cast<std::uint64_t>(i), turned(i * 0.1)});
    trail.at(i * 8000 + 3000, out);
  }
  CHECK(counting.counts().allocations == 0);
}
