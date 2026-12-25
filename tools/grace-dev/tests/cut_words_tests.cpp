// SPDX-License-Identifier: MIT
// The words the game's menu cuts short (D380), with GraceUI's own faces' widths: none on GraceUI's own pages or the
// demo's, at the sizes and scales players use; and a page with words no room holds, listed.
#include <doctest/doctest.h>

#include <set>
#include <string>

#include "cli.h"
#include "cut_words.h"
#include "space_data.h"

namespace {

using namespace grace::dev;

SpaceData builtin(const char* id) {
  SpaceData space;
  std::string why;
  REQUIRE_MESSAGE(load_builtin(id, space, why), why);
  return space;
}

}  // namespace

TEST_CASE("GraceUI's own pages and the demo's: no words cut short, at 1080p, on a Deck, wide, small and in Plain text "
          "(D380)") {
#ifdef GRACE_TEST_FONT_DIR
  struct Setup {
    float width, height;
    double ui_scale;
    bool plain;
  };
  constexpr Setup kSetups[] = {{1920, 1080, 1.25, false}, {1920, 1080, 1.5, false}, {1280, 800, 1.35, false},
                               {3440, 1440, 1.25, false}, {1280, 720, 1.0, false},  {1920, 1080, 1.5, true}};
  for (const char* id : {"graceui", "demo"}) {
    const SpaceData space = builtin(id);
    for (const Setup& setup : kSetups) {
      CutRequest request;
      request.fonts = GRACE_TEST_FONT_DIR;
      request.width = setup.width;
      request.height = setup.height;
      request.ui_scale = setup.ui_scale;
      request.plain = setup.plain;
      CutResult result;
      std::string why;
      REQUIRE_MESSAGE(cut_words(space, request, result, why), why);
      CHECK(result.texts > 200);
      CHECK_MESSAGE(result.cut.empty(), cut_words_text(space, request, result));
    }
  }
#else
  MESSAGE("built without GraceUI's fonts: skipped");
#endif
}

TEST_CASE("words no room holds are listed with their page and their width, once a page (D380)") {
#ifdef GRACE_TEST_FONT_DIR
  SpaceData space = builtin("demo");
  // A master list's row names its item on one line: past the list's width it is cut.
  const std::string name(120, 'W');
  bool found = false;
  for (auto& [topic, body] : space.fixtures.items()) {
    if (topic == "lantern.lamps") {
      body["rows"][0][body["columns"][0]["id"].get<std::string>()] = name;
      found = true;
    }
  }
  REQUIRE(found);
  CutRequest request;
  request.fonts = GRACE_TEST_FONT_DIR;
  CutResult result;
  std::string why;
  REQUIRE_MESSAGE(cut_words(space, request, result, why), why);
  REQUIRE(!result.cut.empty());
  std::set<std::string> pages;
  for (const CutWords& c : result.cut) {
    if (c.words == name) {
      CHECK_MESSAGE(pages.insert(c.where).second, c.where);
      CHECK(c.where.rfind("demo.", 0) == 0);
      CHECK(c.width > 2 * c.room);
    }
  }
  CHECK(!pages.empty());
  const std::string text = cut_words_text(space, request, result);
  CHECK(text.find("\t" + name + "\n") != std::string::npos);
  CHECK(text.find("# demo at 1920x1080, ui.scale 1.25: ") != std::string::npos);
#endif
}

TEST_CASE("--cut-words' command line, and a fonts folder without GraceUI's faces (D380)") {
  Cli cli;
  std::string why;
  CHECK_FALSE(parse_cli({"--cut-words", "demo"}, cli, why));
  CHECK(why == "--cut-words needs --fonts DIR, GraceUI's fonts folder");
  CHECK_FALSE(parse_cli({"--dump", "demo", "demo.log", "--size", "800x600", "--fonts", "fonts"}, cli, why));
  CHECK(why == "--fonts and --plain-text are for --cut-words and --reach");
  CHECK_FALSE(parse_cli({"--cut-words", "demo", "--fonts", "fonts", "--theme", "clear"}, cli, why));
  REQUIRE_MESSAGE(parse_cli({"--cut-words", "demo", "--fonts", "no-such-folder", "--size", "1280x800", "--scale",
                             "1.35", "--plain-text", "--increment", "0.3"},
                            cli, why),
                  why);
  CHECK(cli.mode == Cli::Mode::cut_words);
  CHECK(cli.cut.width == 1280);
  CHECK(cli.cut.ui_scale == doctest::Approx(1.35));
  CHECK(cli.cut.plain);
  CHECK(cli.cut.increment == "0.3");
  CutResult result;
  CHECK_FALSE(cut_words(builtin("demo"), cli.cut, result, why));
  CHECK(why == "the fonts folder has no NotoSans-Regular.ttf, or it is not a font");
}
