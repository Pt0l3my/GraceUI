// SPDX-License-Identifier: MIT
// A transcript's turns (D427): fixtures/transcript-cases.json, which the browser view's transcript.test.ts reads too.
#include <doctest/doctest.h>

#include <fstream>
#include <sstream>

#include "grace/view/transcript.h"

using grace::protocol::Json;
using namespace grace::view;

TEST_CASE("a transcript's turns: a speaker once, their lines under them, as the browser view reads them (D427)") {
  std::ifstream file(GRACE_TRANSCRIPT_CASES);
  REQUIRE(file.good());
  std::stringstream text;
  text << file.rdbuf();
  const Json shared = Json::parse(text.str());
  REQUIRE(shared["cases"].size() >= 8);
  for (const Json& one : shared["cases"]) {
    CAPTURE(one["name"].get<std::string>());
    std::vector<TranscriptTurn> want;
    for (const Json& turn : one["turns"]) {
      want.push_back({turn["who"].get<std::string>(), turn["to"].get<std::string>(), turn["own"].get<bool>(), {}});
      for (const Json& line : turn["lines"]) {
        want.back().lines.push_back({line["text"].get<std::string>(), line["when"].get<std::string>()});
      }
    }
    CHECK(transcript_turns(one["body"]) == want);
  }
  CHECK(transcript_turns(Json()).empty());
  CHECK(transcript_turns(Json::array()).empty());
}
