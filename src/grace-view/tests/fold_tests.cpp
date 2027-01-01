// Words as a search compares them (D505): fixtures/fold-cases.json, which the browser view's
// web/tests/unit/fold.test.ts runs too, so that both views find the same.
#include <doctest/doctest.h>

#include <fstream>
#include <sstream>
#include <string>

#include "grace/protocol/messages.h"
#include "grace/view/fold.h"

using grace::protocol::Json;
using grace::view::fold;

namespace {

Json shared_cases() {
  std::ifstream file(GRACE_FOLD_CASES);
  REQUIRE(file.good());
  std::stringstream text;
  text << file.rdbuf();
  return Json::parse(text.str());
}

}  // namespace

TEST_CASE("every letter of Latin-1 and Latin Extended-A folds to its plain form (D505)") {
  std::size_t letters = 0;
  const Json cases = shared_cases();
  for (const auto& [plain, all] : cases["letters"].items()) {
    CHECK(fold(plain) == plain);
    const std::string text = all.get<std::string>();
    for (std::size_t i = 0; i < text.size(); i += 2, ++letters) {  // two bytes each, U+00C0 to U+017F
      CAPTURE(text.substr(i, 2));
      CHECK(fold(text.substr(i, 2)) == plain);
    }
  }
  CHECK(letters == 190);  // the 192 but for the signs for times and divided by
}

TEST_CASE("whole words fold as the browser's do (D505)") {
  const Json cases = shared_cases();
  for (const Json& c : cases["words"]) {
    CHECK(fold(c[0].get<std::string>()) == c[1].get<std::string>());
  }
}

TEST_CASE("what is typed is looked for word by word, as in the browser (D537)") {
  const Json cases = shared_cases();
  for (const Json& c : cases["typed"]) {
    CAPTURE(c.dump());
    CHECK(Json(grace::view::typed_words(c[0].get<std::string>())) == c[1]);
  }
}

TEST_CASE("bytes that are no whole letter stay as they are, and nothing past the end is read (D505)") {
  CHECK(fold("\xC3") == "\xC3");
  CHECK(fold("a\xE2\x80") == "a\xE2\x80");
  CHECK(fold("\x89\xC3\x28") == "\x89\xC3\x28");
  CHECK(fold("\xC3\xC3\x89Z") == "\xC3" "ez");
  CHECK(fold(std::string_view("\xC3\x89", 1)) == "\xC3");
  CHECK(fold(std::string_view("A\0B", 3)) == std::string_view("a\0b", 3));
}
