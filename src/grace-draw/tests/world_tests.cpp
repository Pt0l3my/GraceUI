// SPDX-License-Identifier: MIT
// world.h (D519): a panel standing in the world is as large on the display as it is flat, reads from left to right in a
// world of either handedness, faces the character and not the camera, takes the side the camera sees better, fades away
// from behind, gives the pointer its own pixels back, keeps to its clips, and allocates nothing.
#include <doctest/doctest.h>

#include <atomic>
#include <cmath>
#include <limits>
#include <thread>

#include "alloc_counter.h"
#include "grace/draw/places.h"
#include "grace/draw/world.h"

namespace {

using namespace grace;
using draw::Vec3;
using draw::WorldPlace;
using draw::WorldScreen;
using draw::WorldState;

constexpr float kWide = 1920;
constexpr float kHigh = 1080;
constexpr float kW = 640;  // the panel's
constexpr float kH = 480;
constexpr float kRad = 0.01745329f;

// The camera `distance` behind the character at the origin and turned `orbit` degrees about them; the person 2 m ahead.
WorldPlace orbiting(float orbit, float distance = 4, float person = 2, bool left_handed = true) {
  const float hand = left_handed ? 1.0f : -1.0f;  // a right-handed world is this one with x turned round
  const float a = orbit * kRad;
  const float b = 9 * kRad;
  WorldPlace p;
  p.forward = Vec3{std::sin(a) * std::cos(b) * hand, -std::sin(b), std::cos(a) * std::cos(b)};
  p.right = Vec3{std::cos(a) * hand, 0, -std::sin(a)};
  p.up = Vec3{std::sin(a) * std::sin(b) * hand, std::cos(b), std::cos(a) * std::sin(b)};
  p.camera = Vec3{-p.forward.x * distance, 1.5f - p.forward.y * distance, -p.forward.z * distance};
  p.fov_y = 0.84f;
  p.world_up = Vec3{0, 1, 0};
  p.beside = Vec3{0, 0, person};
  p.height = 1.75f;
  p.faces = Vec3{0, 0, 0};
  return p;
}

// As it stands once faded in, from nothing.
WorldScreen settled(const WorldPlace& p, float width = kW, float height = kH, WorldState* kept = nullptr) {
  WorldState state;
  WorldState& s = kept != nullptr ? *kept : state;
  WorldScreen screen;
  for (int i = 0; i < 300; ++i) {
    screen = draw::stand(p, width, height, kWide, kHigh, 1.0f / 60, s);
  }
  return screen;
}

float across(const WorldScreen& s, float y = kH / 2) {
  float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  REQUIRE(draw::to_display(s, 0, y, x0, y0));
  REQUIRE(draw::to_display(s, kW, y, x1, y1));
  return x1 - x0;
}

GraceUiDrawVert at(float x, float y, std::uint32_t colour = 0xFFFFFFFFu) {
  GraceUiDrawVert v{};
  v.x = x;
  v.y = y;
  v.u = x / kW;
  v.v = y / kH;
  v.colour = colour;
  return v;
}

abi::DrawListData quad(float x0, float y0, float x1, float y1, float cx0, float cy0, float cx1, float cy1) {
  abi::DrawListData list;
  list.vertices = {at(x0, y0), at(x1, y0), at(x1, y1), at(x0, y1)};
  list.indices = {0, 1, 2, 0, 2, 3};
  GraceUiDrawCommand c{};
  c.clip_x0 = cx0;
  c.clip_y0 = cy0;
  c.clip_x1 = cx1;
  c.clip_y1 = cy1;
  c.texture = 1;
  c.vertex_count = 4;
  c.index_count = 6;
  list.commands = {c};
  return list;
}

void room(abi::DrawListData& out, std::size_t vertices = 1024, std::size_t indices = 4096) {
  out.vertices.reserve(vertices);
  out.indices.reserve(indices);
  out.commands.reserve(8);
}

}  // namespace

TEST_CASE("a panel in the world is as large as flat, and reads from left to right in either kind of world (D519)") {
  for (const bool left_handed : {true, false}) {
    for (const float orbit : {-30.0f, 0.0f, 30.0f, 40.0f}) {
      const WorldPlace p = orbiting(orbit, 4, 2, left_handed);
      REQUIRE(draw::valid_place(p));
      const WorldScreen s = settled(p);
      REQUIRE(s.visible);
      CAPTURE(orbit);
      CHECK(s.alpha == doctest::Approx(1));
      const float shown = across(s);
      CHECK(shown > 0);  // never mirrored
      CHECK(shown == doctest::Approx(kW * std::cos(s.angle)).epsilon(0.25));
    }
  }
}

TEST_CASE("it faces the character, not the camera; its middle is at their head's height, its foot off the ground") {
  for (const float orbit : {-50.0f, 0.0f, 35.0f}) {
    const WorldPlace p = orbiting(orbit);
    const WorldScreen s = settled(p);
    const Vec3 middle{s.corner.x + s.across.x * kW / 2 + s.down.x * kH / 2,
                      s.corner.y + s.across.y * kW / 2 + s.down.y * kH / 2,
                      s.corner.z + s.across.z * kW / 2 + s.down.z * kH / 2};
    // The way to the character is square to its width, whatever the camera does.
    const float dx = p.faces.x - middle.x;
    const float dz = p.faces.z - middle.z;
    CHECK(std::fabs(dx * s.across.x + dz * s.across.z) < 1.0e-4f);
    CHECK(s.across.y == doctest::Approx(0));  // upright
    CHECK(middle.y >= p.height * draw::kWorldAtHead - 1.0e-3f);
    CHECK(s.corner.y + s.down.y * kH >= draw::kWorldGround - 1.0e-3f);
  }
}

TEST_CASE("the pointer's place on it is the panel's own") {
  for (const float orbit : {-60.0f, -20.0f, 0.0f, 25.0f, 70.0f}) {
    const WorldScreen s = settled(orbiting(orbit));
    REQUIRE(s.visible);
    for (const float x : {0.0f, 13.5f, 320.0f, 639.0f}) {
      for (const float y : {0.0f, 101.0f, 479.5f}) {
        float dx = 0, dy = 0, px = 0, py = 0;
        REQUIRE(draw::to_display(s, x, y, dx, dy));
        REQUIRE(draw::from_display(s, dx, dy, px, py));
        CHECK(px == doctest::Approx(x).epsilon(0.001));
        CHECK(std::fabs(py - y) < 0.05f);
      }
    }
  }
}

TEST_CASE("it stands where the camera sees it better, changes sides through a fade, and not for a glance") {
  CHECK(across(settled(orbiting(40))) > 0);
  WorldState state;
  settled(orbiting(35), kW, kH, &state);
  const int first = state.side;
  WorldState other;
  settled(orbiting(-35), kW, kH, &other);
  CHECK(other.side == -first);
  // Half a second on the other side changes nothing; a second does, and it is never seen to jump.
  WorldState glance = state;
  for (int i = 0; i < 30; ++i) {
    CHECK(draw::stand(orbiting(-35), kW, kH, kWide, kHigh, 1.0f / 60, glance).visible);
  }
  CHECK(glance.side == first);
  settled(orbiting(35), kW, kH, &glance);
  CHECK(glance.side == first);
  float before = 1;
  for (int i = 0; i < 120; ++i) {
    const int side = state.side;
    const WorldScreen s = draw::stand(orbiting(-35), kW, kH, kWide, kHigh, 1.0f / 60, state);
    if (state.side != side) {
      CHECK(before < 0.2f);
      CHECK(s.alpha < 0.2f);
    }
    before = s.alpha;
  }
  CHECK(state.side == -first);
  CHECK(before == doctest::Approx(1));
}

TEST_CASE("from behind there is nothing, edge-on nearly nothing, and it comes back") {
  int seen = 0;
  for (int orbit = 0; orbit < 360; orbit += 5) {
    const WorldScreen s = settled(orbiting(static_cast<float>(orbit)));
    seen += s.visible && s.alpha > 0.99f ? 1 : 0;
    if (s.angle > draw::kWorldGone) {
      CHECK_FALSE(s.visible);
    }
    if (s.visible) {
      CHECK(across(s) > 0);  // its face, never its back
    }
  }
  CHECK(seen >= 72 * 6 / 10);  // from six of ten directions at the least
  WorldState state;
  CHECK_FALSE(settled(orbiting(180), kW, kH, &state).visible);
  CHECK(settled(orbiting(0), kW, kH, &state).visible);
}

TEST_CASE("far away it stands no higher than its most, and grows smaller") {
  const WorldScreen near = settled(orbiting(35, 4, 2));
  const WorldScreen far = settled(orbiting(35, 4, 30));
  CHECK(std::sqrt(far.down.x * far.down.x + far.down.y * far.down.y + far.down.z * far.down.z) * kH ==
        doctest::Approx(draw::kWorldTallest));
  CHECK(across(far) < across(near) / 2);
}

TEST_CASE("a picture with bars around it keeps its own field of view") {
  WorldPlace p = orbiting(35);
  const WorldScreen full = settled(p);
  p.aspect = kWide / 540;  // a picture half as high as the display
  WorldState state;
  WorldScreen half;
  for (int i = 0; i < 60; ++i) {
    half = draw::stand(p, kW, kH, kWide, kHigh, 1.0f / 60, state);
  }
  CHECK(half.lens == doctest::Approx(full.lens / 2));
}

TEST_CASE("its list is cut at its clips before it tilts, and fades with it") {
  WorldScreen s = settled(orbiting(35));
  abi::DrawListData out;
  room(out);
  // Whole: four corners, where to_display has them.
  abi::DrawListData flat = quad(10, 10, 200, 60, 0, 0, kW, kH);
  REQUIRE(draw::place_list(flat, s, kWide, kHigh, out));
  REQUIRE(out.vertices.size() == 4);
  CHECK(out.indices.size() == 6);
  float dx = 0, dy = 0;
  REQUIRE(draw::to_display(s, 200, 60, dx, dy));
  CHECK(out.vertices[2].x == doctest::Approx(dx));
  CHECK(out.vertices[2].y == doctest::Approx(dy));
  CHECK(out.commands[0].clip_x1 == kWide);
  // Half behind its clip: every point drawn lies within the clip, and its texture goes with it.
  flat = quad(100, 100, 300, 200, 150, 120, 250, 400);
  REQUIRE(draw::place_list(flat, s, kWide, kHigh, out));
  REQUIRE(out.commands.size() == 1);
  float least = 1.0e9f;
  float most = -1.0e9f;
  for (const std::uint16_t i : out.indices) {
    const GraceUiDrawVert& v = out.vertices[i];
    float x = 0, y = 0;
    REQUIRE(draw::from_display(s, v.x, v.y, x, y));
    CHECK(x > 149.9f);
    CHECK(x < 250.1f);
    CHECK(y > 119.9f);
    CHECK(y < 200.1f);
    CHECK(v.u == doctest::Approx(x / kW).epsilon(0.002));
    least = std::min(least, x);
    most = std::max(most, x);
  }
  CHECK(least == doctest::Approx(150));
  CHECK(most == doctest::Approx(250));
  // A list of GraceUI's own may have a soft edge past the panel's (D544), and no more than that; a mod's may not.
  for (const float beyond : {0.0f, 0.7f, 50.0f}) {
    flat = quad(-9, -9, kW + 9, kH + 9, 0, 0, kW, kH);
    flat.beyond = beyond;
    REQUIRE(draw::place_list(flat, s, kWide, kHigh, out));
    least = 1.0e9f;
    most = -1.0e9f;
    for (const std::uint16_t i : out.indices) {
      float x = 0, y = 0;
      REQUIRE(draw::from_display(s, out.vertices[i].x, out.vertices[i].y, x, y));
      least = std::min(least, std::min(x, y));
      most = std::max(most, x);
    }
    CHECK(least == doctest::Approx(-std::min(beyond, 2.0f)).epsilon(0.02));
    CHECK(most == doctest::Approx(kW + std::min(beyond, 2.0f)).epsilon(0.0002));
    flat.commands[0].clip_x0 = 150;  // a clip within the panel cuts where it says
    REQUIRE(draw::place_list(flat, s, kWide, kHigh, out));
    least = 1.0e9f;
    for (const std::uint16_t i : out.indices) {
      float x = 0, y = 0;
      REQUIRE(draw::from_display(s, out.vertices[i].x, out.vertices[i].y, x, y));
      least = std::min(least, x);
    }
    CHECK(least == doctest::Approx(150).epsilon(0.001));
  }
  // Wholly outside: nothing.
  flat = quad(10, 10, 40, 40, 150, 120, 250, 400);
  REQUIRE(draw::place_list(flat, s, kWide, kHigh, out));
  CHECK(out.commands.empty());
  s.alpha = 0.5f;
  REQUIRE(draw::place_list(quad(10, 10, 200, 60, 0, 0, kW, kH), s, kWide, kHigh, out));
  CHECK((out.vertices[0].colour >> 24) == 128);
  // Without the room it draws nothing rather than half, and never grows.
  abi::DrawListData small;
  small.vertices.reserve(3);
  small.indices.reserve(64);
  small.commands.reserve(1);
  CHECK_FALSE(draw::place_list(quad(10, 10, 200, 60, 0, 0, kW, kH), s, kWide, kHigh, small));
  CHECK(small.vertices.empty());
}

TEST_CASE("it allocates nothing, and refuses a place that is none") {
  WorldState state;
  const WorldPlace p = orbiting(20);
  const abi::DrawListData flat = quad(100, 100, 300, 200, 150, 120, 250, 400);
  abi::DrawListData out;
  room(out);
  {
    const abi::test::Counting counting;
    for (int i = 0; i < 100; ++i) {
      const WorldScreen s = draw::stand(p, kW, kH, kWide, kHigh, 1.0f / 60, state);
      draw::place_list(flat, s, kWide, kHigh, out);
    }
    CHECK(counting.counts().allocations == 0);
  }
  const float nan = std::numeric_limits<float>::quiet_NaN();
  WorldPlace bad = p;
  bad.camera.x = nan;
  CHECK_FALSE(draw::valid_place(bad));
  bad = p;
  bad.fov_y = nan;
  CHECK_FALSE(draw::valid_place(bad));
  bad = p;
  bad.right = Vec3{2, 0, 0};
  CHECK_FALSE(draw::valid_place(bad));
  bad = p;
  bad.up = p.forward;
  CHECK_FALSE(draw::valid_place(bad));
  bad = p;
  bad.height = 0;
  CHECK_FALSE(draw::valid_place(bad));
  // Someone behind the camera, or in the very place it faces: nothing falls over.
  bad = p;
  bad.beside = p.camera;
  CHECK_FALSE(settled(bad).visible);
  bad = p;
  bad.faces = p.beside;
  settled(bad);
}

TEST_CASE("beside a giant the screen stands clear of them and no higher than anybody looks") {
  WorldPlace giant = orbiting(0, 6, 5);
  giant.height = 8;
  giant.radius = 1.8f;
  const WorldScreen s = settled(giant);
  REQUIRE(s.visible);
  const Vec3 middle{s.corner.x + s.across.x * kW / 2 + s.down.x * kH / 2, s.corner.y + s.across.y * kW / 2 + s.down.y * kH / 2,
                    s.corner.z + s.across.z * kW / 2 + s.down.z * kH / 2};
  CHECK(middle.y <= draw::kWorldHighest + 0.01f);
  // Its near edge: no point of it within the giant's own width.
  for (const float x : {0.0f, kW}) {
    const float px = s.corner.x + s.across.x * x - giant.beside.x;
    const float pz = s.corner.z + s.across.z * x - giant.beside.z;
    CHECK(std::sqrt(px * px + pz * pz) >= giant.radius);
  }
  giant.radius = -1;
  CHECK_FALSE(draw::valid_place(giant));
}

TEST_CASE("the store of places: a slot's panel alone, the newest frame, lifted once, and where it was last drawn") {
  draw::Places<4> places;
  const WorldPlace here = orbiting(0);
  WorldPlace later = here;
  later.height = 1.9f;
  draw::PlacedPanel got;
  CHECK(places.standing(1) == 0);
  CHECK_FALSE(places.read(1, 257, got));

  places.put(1, 257, here, 10, 1000);
  REQUIRE(places.read(1, 257, got));
  CHECK(got.at_us == 1000);
  CHECK(got.place.height == doctest::Approx(1.75f));
  CHECK_FALSE(places.read(1, 513, got));  // the slot's next panel stands nowhere
  CHECK_FALSE(places.read(0, 257, got));

  places.put(1, 257, later, 9, 2000);  // late: the frame before
  REQUIRE(places.read(1, 257, got));
  CHECK(got.at_us == 1000);
  places.put(1, 257, later, 11, 2000);
  REQUIRE(places.read(1, 257, got));
  CHECK(got.place.height == doctest::Approx(1.9f));
  places.put(1, 257, here, 0, 3000);  // without a number: always taken, and the numbers go on from where they were
  REQUIRE(places.read(1, 257, got));
  CHECK(got.at_us == 3000);
  places.put(1, 257, later, 5, 4000);
  REQUIRE(places.read(1, 257, got));
  CHECK(got.at_us == 3000);

  places.lift(1, 513);  // not the one that stands
  CHECK(places.standing(1) == 257);
  places.lift(1, 257);
  CHECK(places.standing(1) == 0);
  CHECK_FALSE(places.read(1, 257, got));
  places.put(1, 257, later, 1, 5000);  // put there again: its numbers start anew
  CHECK(places.read(1, 257, got));
  places.put(1, 513, here, 1, 6000);  // and another panel's are its own
  CHECK(places.read(1, 513, got));
  places.put(9, 1, here, 0, 0);  // no such slot
  CHECK(places.standing(9) == 0);

  draw::SeenPanel seen;
  CHECK_FALSE(places.last_seen(1, 513, seen));
  places.seen(1, 513, settled(here), 7000);
  REQUIRE(places.last_seen(1, 513, seen));
  CHECK(seen.screen.visible);
  CHECK_FALSE(places.last_seen(1, 257, seen));
}

TEST_CASE("a place is never read half written") {
  draw::Places<1> places;
  WorldPlace p = orbiting(0);
  std::atomic<bool> done{false};
  std::thread writer([&] {
    for (std::uint32_t i = 1; i <= 20000; ++i) {
      p.camera = Vec3{static_cast<float>(i), static_cast<float>(i), static_cast<float>(i)};
      p.faces = p.camera;
      places.put(0, 257, p, i, i);
    }
    done = true;
  });
  std::uint32_t torn = 0;
  std::uint32_t read = 0;
  std::int64_t last = 0;
  std::uint32_t back = 0;
  while (!done) {
    draw::PlacedPanel got;
    if (places.read(0, 257, got)) {
      ++read;
      torn += got.place.camera.x != got.place.faces.z || static_cast<std::int64_t>(got.place.camera.x) != got.at_us ? 1 : 0;
      back += got.at_us < last ? 1 : 0;
      last = got.at_us;
    }
  }
  writer.join();
  CHECK(torn == 0);
  CHECK(back == 0);
  CHECK((read > 0 || places.standing(0) == 257));
}

TEST_CASE("beside somebody else it fades in there, and beside one who walks it stays") {
  WorldPlace p = orbiting(0);
  WorldState state;
  settled(p, kW, kH, &state);
  REQUIRE(state.shown == doctest::Approx(1));
  for (int i = 0; i < 60; ++i) {  // walking, and even running
    p.beside.x += 0.12f;
    draw::stand(p, kW, kH, kWide, kHigh, 1.0f / 60, state);
    CHECK(state.shown == doctest::Approx(1));
  }
  p.beside.x -= 5;  // another person
  const WorldScreen there = draw::stand(p, kW, kH, kWide, kHigh, 1.0f / 60, state);
  CHECK(state.shown < 0.2f);
  CHECK(there.alpha < 0.2f);
  CHECK(settled(p, kW, kH, &state).visible);
}

TEST_CASE("off the display it is not seen, however well it faces the camera") {
  WorldPlace p = orbiting(0);
  // The camera turned 70 degrees aside where it stands: the person and the screen are out of the picture.
  const float a = 70 * kRad;
  p.forward = Vec3{std::sin(a), 0, std::cos(a)};
  p.right = Vec3{std::cos(a), 0, -std::sin(a)};
  p.up = Vec3{0, 1, 0};
  REQUIRE(draw::valid_place(p));
  const WorldScreen s = settled(p);
  CHECK(s.angle < 40 * kRad);
  CHECK_FALSE(s.visible);
  // Turned back a little at a time, it is seen once a strip of it is on the display, and never a hair of it.
  bool seen = false;
  for (float turn = 70; turn >= 0; turn -= 1) {
    const float b = turn * kRad;
    p.forward = Vec3{std::sin(b), 0, std::cos(b)};
    p.right = Vec3{std::cos(b), 0, -std::sin(b)};
    const WorldScreen now = settled(p);
    float left = 1e9f;
    float right = -1e9f;
    for (const float x : {0.0f, kW}) {
      for (const float y : {0.0f, kH}) {
        float dx = 0;
        float dy = 0;
        if (draw::to_display(now, x, y, dx, dy)) {
          left = std::min(left, dx);
          right = std::max(right, dx);
        }
      }
    }
    if (now.visible) {
      CHECK(std::min(right, kWide) - std::max(left, 0.0f) >= draw::kWorldSliver - 0.01f);
    }
    seen = now.visible;
  }
  CHECK(seen);
}

TEST_CASE("from high above an upright screen is as thin as from its edge, and fades as it does") {
  WorldPlace p = orbiting(0);
  const float down = 85 * kRad;
  p.forward = Vec3{0, -std::sin(down), std::cos(down)};
  p.right = Vec3{1, 0, 0};
  p.up = Vec3{0, std::cos(down), std::sin(down)};
  p.camera = Vec3{0, 30, 1.0f};
  REQUIRE(draw::valid_place(p));
  const WorldScreen s = settled(p);
  CHECK(s.angle > draw::kWorldGone);
  CHECK_FALSE(s.visible);
}

TEST_CASE("a panel made smaller cuts its older list; a corner that is no number costs its own triangles alone") {
  const WorldPlace p = orbiting(0);
  const WorldScreen s = settled(p, 200, 100);
  REQUIRE(s.visible);
  abi::DrawListData out;
  room(out);
  REQUIRE(draw::place_list(quad(0, 0, kW, kH, 0, 0, kW, kH), s, kWide, kHigh, out));
  REQUIRE_FALSE(out.commands.empty());
  for (const std::uint16_t i : out.indices) {
    float x = 0;
    float y = 0;
    REQUIRE(draw::from_display(s, out.vertices[i].x, out.vertices[i].y, x, y));
    CHECK(x <= 200.5f);
    CHECK(y <= 100.5f);
  }
  abi::DrawListData broken = quad(10, 10, 60, 60, 0, 0, kW, kH);
  const abi::DrawListData whole = quad(80, 10, 120, 60, 0, 0, kW, kH);
  broken.vertices[2].x = std::numeric_limits<float>::quiet_NaN();
  for (const std::uint16_t i : whole.indices) {
    broken.indices.push_back(static_cast<std::uint16_t>(i + 4));
  }
  broken.vertices.insert(broken.vertices.end(), whole.vertices.begin(), whole.vertices.end());
  broken.commands[0].vertex_count = 8;
  broken.commands[0].index_count = 12;
  REQUIRE(draw::place_list(broken, s, kWide, kHigh, out));
  CHECK(out.indices.size() == 6);  // the whole one's
}

TEST_CASE("a list too long for the room is refused whether or not anything of it is cut") {
  WorldState state;
  const WorldScreen s = settled(orbiting(20), kW, kH, &state);
  for (const float right : {200.0f, 5000.0f}) {  // whole within its clip, and not
    const abi::DrawListData flat = quad(10, 10, right, 60, 0, 0, kW, kH);
    abi::DrawListData small;
    small.vertices.reserve(64);
    small.indices.reserve(4);
    small.commands.reserve(4);
    CHECK_FALSE(draw::place_list(flat, s, kWide, kHigh, small));
    CHECK(small.vertices.empty());
    CHECK(small.indices.empty());
  }
}

TEST_CASE("a screen of a fixed size in the world grows and shrinks on the display as the person beside it does (D539)") {
  const auto one = [](float distance, float size, float high = kHigh) {
    WorldPlace p = orbiting(0, distance - 2);
    p.fov_y = 48 * kRad;
    p.object_size = size;
    WorldState state;
    WorldScreen s;
    for (int i = 0; i < 60; ++i) {
      s = draw::stand(p, kW * high / kHigh, kH * high / kHigh, kWide * high / kHigh, high, 1.0f / 60, state);
    }
    REQUIRE(s.visible);
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    REQUIRE(draw::to_display(s, 0, 0, x0, y0));
    REQUIRE(draw::to_display(s, 0, s.height, x1, y1));
    return (y1 - y0) / high;  // its near edge's height, of the picture's
  };
  const float talk = one(5.5f, 1);
  CHECK(talk == doctest::Approx(0.75f * kH / kHigh).epsilon(0.12));  // a quarter less than it was at a talk's distance
  CHECK(one(11, 1) == doctest::Approx(talk / 2).epsilon(0.08));      // twice as far, half as large
  CHECK(one(22, 1) == doctest::Approx(talk / 4).epsilon(0.08));
  CHECK(one(5.5f, 0.5f) == doctest::Approx(talk / 2).epsilon(0.05));
  CHECK(one(11, 2) == doctest::Approx(talk).epsilon(0.08));
  CHECK(one(5.5f, 1, 2160) == doctest::Approx(talk).epsilon(0.01));  // on twice the lines its own pixels are twice as many
  // Close by, or made large, it never outgrows the picture.
  for (const float distance : {3.0f, 4.0f, 5.5f}) {
    CHECK(one(distance, 4) < 0.91f);
    CHECK(one(distance, 4) > 0.45f);  // and no smaller than that asks
  }
  // As before without one: as large at any distance.
  CHECK(one(11, 0) == doctest::Approx(one(5.5f, 0)).epsilon(0.1));
}

TEST_CASE("its letters go by how large it is seen, and no breath of the camera's changes them back and forth (D544)") {
  const auto at = [](float distance) {
    WorldPlace p = orbiting(0, distance - 2);
    p.fov_y = 48 * kRad;
    p.object_size = 1;
    return draw::drawn_at(settled(p));
  };
  CHECK(at(11) == doctest::Approx(at(5.5f) / 2).epsilon(0.08));
  CHECK(at(5.5f) == doctest::Approx(0.75f).epsilon(0.12));  // as it was before, less a quarter
  CHECK(draw::drawn_at(WorldScreen{}) == 0);                // nobody sees it
  // Near its own size the large ones; further off each smaller one, for what is about as small; then the smallest.
  CHECK(draw::letters_for(1.0f, 0) == 0);
  CHECK(draw::letters_for(0.8f, 0) == 0);
  CHECK(draw::letters_for(0.7f, 0) == 1);
  CHECK(draw::letters_for(0.5f, 0) == 2);
  CHECK(draw::letters_for(0.35f, 0) == 3);
  CHECK(draw::letters_for(0.05f, 0) == 3);
  CHECK(draw::letters_for(1.0f, 3) == 0);
  CHECK(draw::letters_for(0, 2) == 2);  // not seen: as it is
  CHECK(draw::letters_for(std::nanf(""), 2) == 2);
  CHECK(draw::letters_for(1.0f, 99) == 0);
  CHECK(draw::letters_for(0.05f, -1) == 3);
  // Whatever it has, a bake is never drawn much larger than it is, nor at less than 0.6 of it; and a tremble of a
  // hundredth either way never changes it twice.
  for (float k = 0.25f; k < 1.5f; k += 0.003f) {
    for (int now = 0; now < 4; ++now) {
      const int took = draw::letters_for(k, now);
      CHECK(draw::letters_for(k, took) == took);
      if (took > 0) {
        CHECK(k <= draw::kLetters[static_cast<std::size_t>(took)] * 1.14f);
      }
      if (took < 3) {
        CHECK(k >= draw::kLetters[static_cast<std::size_t>(took) + 1]);
      }
      const int less = draw::letters_for(k * 0.99f, took);
      CHECK((less == took || draw::letters_for(k * 1.01f, less) == less));
      const int more = draw::letters_for(k * 1.01f, took);
      CHECK((more == took || draw::letters_for(k * 0.99f, more) == more));
    }
  }
}

TEST_CASE("its size in the world is one of 0.25 to 4, or none") {
  WorldPlace p = orbiting(0);
  for (const float good : {0.0f, 0.25f, 0.5f, 1.0f, 2.0f, 4.0f}) {
    p.object_size = good;
    CHECK(draw::valid_place(p));
  }
  for (const float bad : {-1.0f, 0.1f, 4.1f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()}) {
    p.object_size = bad;
    CHECK_FALSE(draw::valid_place(p));
  }
}

TEST_CASE("in use it slides just so far that all of it is seen, and stays where it stands while it is only shown (D539)") {
  const auto edges = [](const WorldScreen& s, float& top, float& bottom) {
    top = 1.0e9f;
    bottom = -1.0e9f;
    for (const float x : {0.0f, s.width}) {
      for (const float y : {0.0f, s.height}) {
        float dx = 0, dy = 0;
        REQUIRE(draw::to_display(s, x, y, dx, dy));
        top = std::min(top, dy);
        bottom = std::max(bottom, dy);
      }
    }
  };
  for (const float tilt : {-14.0f, -8.0f, 0.0f, 6.0f, 12.0f}) {
    CAPTURE(tilt);
    WorldPlace p = orbiting(0, 2.5f);
    p.fov_y = 48 * kRad;
    p.object_size = 1;
    const float b = (9 + tilt) * kRad;  // the camera looks further down, or up, from where it is
    p.forward = Vec3{0, -std::sin(b), std::cos(b)};
    p.up = Vec3{0, std::cos(b), std::sin(b)};
    WorldState state;
    WorldScreen still;
    for (int i = 0; i < 60; ++i) {
      still = draw::stand(p, 700, 760, kWide, kHigh, 1.0f / 60, state, false);
    }
    WorldScreen used = still;
    float before = still.corner.y;
    float most = 0;
    for (int i = 0; i < 60; ++i) {
      used = draw::stand(p, 700, 760, kWide, kHigh, 1.0f / 60, state, true);
      most = std::max(most, std::fabs(used.corner.y - before));
      before = used.corner.y;
    }
    float top = 0, bottom = 0;
    edges(used, top, bottom);
    CHECK(top >= draw::kWorldMargin * kHigh - 1);
    CHECK(bottom <= kHigh - draw::kWorldMargin * kHigh + 1);
    edges(still, top, bottom);
    const bool whole = top >= draw::kWorldMargin * kHigh && bottom <= kHigh * (1 - draw::kWorldMargin);
    CHECK((std::fabs(used.corner.y - still.corner.y) < 0.001f) == whole);  // no further than it has to
    CHECK(most < 0.25f);  // it glides there, and does not jump
    for (int i = 0; i < 60; ++i) {
      used = draw::stand(p, 700, 760, kWide, kHigh, 1.0f / 60, state, false);
    }
    CHECK(used.corner.y == doctest::Approx(still.corner.y));  // and back, once it is let go
  }
  // One whose size is kept on the display is never slid: it stood there before this came.
  WorldPlace p = orbiting(0, 2.5f);
  WorldState a;
  WorldState b;
  for (int i = 0; i < 60; ++i) {
    draw::stand(p, 700, 1000, kWide, kHigh, 1.0f / 60, a, false);
    draw::stand(p, 700, 1000, kWide, kHigh, 1.0f / 60, b, true);
  }
  CHECK(draw::stand(p, 700, 1000, kWide, kHigh, 0, a, false).corner.y ==
        doctest::Approx(draw::stand(p, 700, 1000, kWide, kHigh, 0, b, true).corner.y));
}

TEST_CASE("a screen too far off its height to be slid whole, or behind the camera, gives numbers all the same") {
  for (const float tilt : {-80.0f, -50.0f, 50.0f, 80.0f}) {
    WorldPlace p = orbiting(0, 2.5f);
    p.object_size = 4;
    const float b = tilt * kRad;
    p.forward = Vec3{0, -std::sin(b), std::cos(b)};
    p.up = Vec3{0, std::cos(b), std::sin(b)};
    REQUIRE(draw::valid_place(p));
    const WorldScreen still = settled(p, 700, 760);
    WorldState state;
    WorldScreen used;
    for (int i = 0; i < 60; ++i) {
      used = draw::stand(p, 700, 760, kWide, kHigh, 1.0f / 60, state, true);
    }
    CHECK(std::isfinite(used.corner.y));
    CHECK(std::fabs(used.corner.y - still.corner.y) <= draw::kWorldSlideMost + 0.01f);
  }
}

TEST_CASE("in use it never jumps, however steeply the camera looks down or up at it (D546)") {
  // The camera round the character from under the ground to high above, a quarter of a degree a frame.
  const auto steepest = [](bool in_use, float fov, float distance, float yaw) {
    WorldState state;
    bool seen = false;
    float last_x = 0;
    float last_y = 0;
    float most = 0;
    for (float pitch = -60; pitch <= 75; pitch += 0.25f) {
      const float a = yaw * kRad;
      const float b = pitch * kRad;
      WorldPlace p;
      p.forward = Vec3{-std::sin(a) * std::cos(b), -std::sin(b), std::cos(a) * std::cos(b)};
      p.right = Vec3{std::cos(a), 0, std::sin(a)};
      p.up = Vec3{-std::sin(a) * std::sin(b), std::cos(b), std::cos(a) * std::sin(b)};
      p.camera = Vec3{-p.forward.x * distance, 1.4f - p.forward.y * distance, -p.forward.z * distance};
      p.fov_y = fov * kRad;
      p.world_up = Vec3{0, 1, 0};
      p.beside = Vec3{0, 0, 1.5f};
      p.height = 1.75f;
      p.faces = Vec3{0, 0, 0};
      p.object_size = 1;
      REQUIRE(draw::valid_place(p));
      WorldScreen s;
      for (int i = 0; i < (seen ? 1 : 200); ++i) {
        s = draw::stand(p, 700, 760, kWide, kHigh, 1.0f / 60, state, in_use);
      }
      float x = 0;
      float y = 0;
      if (!s.visible || s.alpha < 0.3f || !draw::to_display(s, 350, 0, x, y)) {
        seen = false;
        continue;
      }
      most = seen ? std::max(most, std::hypot(x - last_x, y - last_y)) : most;
      last_x = x;
      last_y = y;
      seen = true;
    }
    return most;
  };
  for (const float fov : {48.0f, 65.0f}) {
    for (const float distance : {2.0f, 3.0f, 5.0f}) {
      for (const float yaw : {0.0f, 25.0f, 50.0f}) {
        CAPTURE(fov);
        CAPTURE(distance);
        CAPTURE(yaw);
        CHECK(steepest(false, fov, distance, yaw) < 9);
        CHECK(steepest(true, fov, distance, yaw) < 16);  // it was up to 840 pixels, at 54 to 62 degrees down
      }
    }
  }
}
