// SPDX-License-Identifier: MIT
// Which member of a family a page draws, and what a tab shown with a topic counts as something (D429, D432):
// fixtures/member-cases.json, which the browser view's member.test.ts reads too.
#include <doctest/doctest.h>

#include <fstream>
#include <sstream>

#include "grace/view/member.h"

using grace::protocol::Json;
using grace::protocol::Naming;
using namespace grace::view;

namespace {

std::optional<Naming> naming_of(const Json& value) {
  Naming out{};
  return value.is_string() && from_string(value.get<std::string>(), out) ? std::optional(out) : std::nullopt;
}

}  // namespace

TEST_CASE("a family's member and a tab's something, as the browser view reads them (D429, D432)") {
  std::ifstream file(GRACE_MEMBER_CASES);
  REQUIRE(file.good());
  std::stringstream text;
  text << file.rdbuf();
  const Json shared = Json::parse(text.str());
  REQUIRE(shared["naming"].size() >= 8);
  for (const Json& one : shared["naming"]) {
    CAPTURE(one["name"].get<std::string>());
    grace::protocol::TopicInfo topic;
    topic.id = "people";
    topic.of = naming_of(one["of"]);
    grace::protocol::Page page;
    page.scoped = one["scoped"].get<bool>();
    if (one["detail"].is_string()) {
      page.master.emplace().detail = one["detail"].get<std::string>();
    }
    CHECK(names_member(topic, page) == naming_of(one["by"]));
  }
  REQUIRE(shared["members"].size() >= 8);
  for (const Json& one : shared["members"]) {
    CAPTURE(one.dump());
    CHECK(member_topic(one["family"].get<std::string>(), *naming_of(one["by"]), one["scope"].get<std::string>(),
                       one["key"].get<std::string>()) == one["topic"].get<std::string>());
  }
  REQUIRE(shared["something"].size() >= 8);
  for (const Json& one : shared["something"]) {
    CAPTURE(one.dump());
    CHECK(holds_something(&one["value"]) == one["holds"].get<bool>());
  }
  CHECK_FALSE(holds_something(nullptr));
}
