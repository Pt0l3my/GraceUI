// A table's row drawer's member (protocol 1.27, D330): fixtures/parts-cases.json, which the browser view's
// web/tests/unit/parts.test.ts runs too, and the size limits.
#include <doctest/doctest.h>

#include <fstream>
#include <sstream>
#include <string>

#include "grace/view/parts.h"

using namespace grace::view;
using grace::protocol::Json;

TEST_CASE("the shared member cases: the same parts as the browser's (D330)") {
  std::ifstream file(GRACE_PARTS_CASES);
  REQUIRE(file.good());
  std::stringstream text;
  text << file.rdbuf();
  const Json cases = Json::parse(text.str());
  for (const Json& c : cases["cases"]) {
    INFO(c["name"].get<std::string>());
    CHECK(member_json(parse_member(c["body"])) == c["expect"]);
  }
}

TEST_CASE("a member's limits: 32 parts, 16 fields, 512 runs, 64 KiB a text (D330)") {
  Json many = Json::object({{"parts", Json::array()}});
  for (int i = 0; i < 40; ++i) {
    many["parts"].push_back(Json::object({{"label", "Part " + std::to_string(i)}, {"text", "a"}}));
  }
  CHECK(parse_member(many).parts.size() == kPartsMax);
  Json fields = Json::array();
  for (std::size_t i = 0; i <= kPartFieldsMax; ++i) {
    fields.push_back(Json::object({{"label", "F"}, {"value", "v"}}));
  }
  Json body = Json::object({{"parts", Json::array({Json::object({{"label", "Too many"}, {"fields", fields}})})}});
  CHECK(parse_member(body).parts[0].kind == DrawerPart::Kind::invalid);
  fields.erase(fields.size() - 1);
  body["parts"][0]["fields"] = fields;
  CHECK(parse_member(body).parts[0].kind == DrawerPart::Kind::fields);
  const std::string big(kPartTextMax, 'x');
  body = Json::object({{"parts", Json::array({Json::object({{"label", "Big"}, {"text", big}})})}});
  CHECK(parse_member(body).parts[0].kind == DrawerPart::Kind::text);
  body["parts"][0]["text"] = big + "x";
  CHECK(parse_member(body).parts[0].kind == DrawerPart::Kind::invalid);
  // Runs: 64 KiB in all, whatever their number.
  Json runs = Json::array({Json::object({{"text", std::string(kPartTextMax / 2, 'a')}}),
                           Json::object({{"text", std::string(kPartTextMax / 2, 'b')}, {"mark", "muted"},
                                         {"note", "Aside"}})});
  body = Json::object({{"parts", Json::array({Json::object({{"label", "Runs"}, {"runs", runs}})})}});
  const DrawerMember fits = parse_member(body);
  REQUIRE(fits.parts[0].kind == DrawerPart::Kind::text);
  CHECK(part_text(fits.parts[0]).size() == kPartTextMax);
  body["parts"][0]["runs"].push_back(Json::object({{"text", "c"}}));
  CHECK(parse_member(body).parts[0].kind == DrawerPart::Kind::invalid);
  Json short_runs = Json::array();
  for (std::size_t i = 0; i <= kPartRunsMax; ++i) {
    short_runs.push_back(Json::object({{"text", "a"}}));
  }
  body["parts"][0]["runs"] = short_runs;
  CHECK(parse_member(body).parts[0].kind == DrawerPart::Kind::invalid);
}
