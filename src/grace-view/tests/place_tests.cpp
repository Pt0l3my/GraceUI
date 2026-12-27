// SPDX-License-Identifier: MIT
// How far an arrow held moves a number on the screen (D506): fixtures/place-cases.json, which the browser view's
// web/tests/unit/place-hold.test.ts runs too, so that both views move alike.
#include <doctest/doctest.h>

#include <fstream>
#include <sstream>

#include "grace/protocol/messages.h"
#include "grace/view/place.h"

using grace::protocol::Json;
using grace::view::place_fastest;
using grace::view::place_steps;

TEST_CASE("an arrow's fastest, and its steps as it is held, as the browser's (D506)") {
  std::ifstream file(GRACE_PLACE_CASES);
  REQUIRE(file.good());
  std::stringstream text;
  text << file.rdbuf();
  const Json cases = Json::parse(text.str());
  for (const Json& c : cases["fastest"]) {
    CHECK(place_fastest(c[0].get<double>(), c[1].get<double>(), c[2].get<double>()) == doctest::Approx(c[3].get<double>()));
  }
  for (const Json& c : cases["steps"]) {
    CAPTURE(c.dump());
    CHECK(place_steps(c[0].get<std::int64_t>(), c[1].get<double>()) == c[2].get<std::int64_t>());
  }
  CHECK(place_steps(-5, 480) == 1);  // a clock that went back
}
