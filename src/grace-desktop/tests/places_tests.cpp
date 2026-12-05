// SPDX-License-Identifier: MIT
// places_tests.cpp: the windows' remembered places (G46, proposal 0019 §6): the file read and written, what it refuses,
// and a place to a window's bounds and back.
#include <doctest/doctest.h>

#include <string>

#include "grace/desktop/places.h"

using grace::desktop::Desktop;
using grace::desktop::Place;
using grace::desktop::Places;
using grace::desktop::Rect;

TEST_CASE("places are written and read back") {
  Places p;
  p.set_area(Place{0.1f, 0.1f, 1536, 864});
  CHECK(p.set("eldennet", "debug-view", Place{0.25f, 0.3f, 480, 320}));
  CHECK(p.set("hello-windows", "notes.2", Place{0, 1, 1, 16384}));
  CHECK(p.set("eldennet", "debug-view", Place{0.5f, 0.5f, 500, 300}));  // replaced, not added
  CHECK(p.size() == 2);
  const std::string text = p.write();
  Places q;
  REQUIRE(q.parse(text));
  CHECK(q.size() == 2);
  Place got;
  REQUIRE(q.find("eldennet", "debug-view", got));
  CHECK(got.x == doctest::Approx(0.5));
  CHECK(got.w == doctest::Approx(500));
  REQUIRE(q.area(got));
  CHECK(got.h == doctest::Approx(864));
  CHECK_FALSE(q.find("eldennet", "other", got));
}

TEST_CASE("a line GraceUI did not write is skipped, the rest kept") {
  Places p;
  REQUIRE(p.parse("# GraceUI's windows\n"
                  "\n"
                  "window Eldennet debug 0.1 0.1 10 10\n"  // an id is lower case
                  "window eldennet debug 1.5 0.1 10 10\n"  // a fraction past 1
                  "window eldennet debug 0.1 0.1 0 10\n"   // no size
                  "window eldennet debug -0.1 0.1 10 10\n"  // no sign
                  "window eldennet debug 1e-1 0.1 10 10\n"  // no exponent
                  "window eldennet de!bug 0.1 0.1 10 10\n"
                  "window eldennet debug 0.1 0.1 10\n"
                  "window eldennet debug 0.1 0.1 10 10 11\n"
                  "area 0.1 0.1 10\n"
                  "something else\n"
                  "window eldennet good 0.2 0.3 40 50\r\n"));
  CHECK(p.size() == 1);
  Place got;
  CHECK(p.find("eldennet", "good", got));
  CHECK_FALSE(p.area(got));
}

TEST_CASE("a file past its bounds keeps nothing") {
  std::string many;
  for (int i = 0; i <= 256; ++i) {
    many += "window mod w" + std::to_string(i) + " 0.1 0.1 10 10\n";
  }
  Places p;
  CHECK_FALSE(p.parse(many));
  CHECK(p.size() == 0);
  CHECK_FALSE(p.parse(std::string(64 * 1024 + 1, '#')));
  for (int i = 0; i < 256; ++i) {
    CHECK(p.set("mod", "w" + std::to_string(i), Place{0, 0, 1, 1}));
  }
  CHECK_FALSE(p.set("mod", "one-more", Place{0, 0, 1, 1}));
  CHECK_FALSE(p.set("Mod", "w", Place{0, 0, 1, 1}));
  CHECK_FALSE(p.set("mod", "w w", Place{0, 0, 1, 1}));
  CHECK_FALSE(p.set("mod", "w0", Place{0, 0, 0, 1}));
}

TEST_CASE("a place is fractions of the area and a size at scale 1, and comes back so") {
  const Rect content{100, 50, 1000, 800};
  const Place p = grace::desktop::place_of(content, Rect{350, 250, 400, 300}, 2);
  CHECK(p.x == doctest::Approx(0.25));
  CHECK(p.y == doctest::Approx(0.25));
  CHECK(p.w == doctest::Approx(200));
  CHECK(p.h == doctest::Approx(150));
  const Desktop::Placed back = grace::desktop::placed_from(p, Rect{0, 0, 2000, 1000}, 1.5f);
  CHECK(back.given);
  CHECK(back.x == 500);
  CHECK(back.y == 250);
  CHECK(back.w == 300);
  CHECK(back.h == 225);
  CHECK_FALSE(grace::desktop::placed_from(Place{2, 0, 1, 1}, content, 1).given);
  const Place area = grace::desktop::area_place_of(Rect{192, 108, 1536, 864}, 1920, 1080, 1);
  const Rect again = grace::desktop::area_from(area, 1920, 1080, 1);
  CHECK(again.x == 192);
  CHECK(again.y == 108);
  CHECK(again.w == 1536);
  CHECK(again.h == 864);
}
