// SPDX-License-Identifier: MIT
// The stops a player without a mouse cannot come to in the game's menu (D462): none on GraceUI's own pages or the
// demo's, nor on a page whose actions stand above a master list (D461).
#include <doctest/doctest.h>

#include <string>

#include "cli.h"
#include "reach.h"
#include "space_data.h"

namespace {

using namespace grace::dev;

[[maybe_unused]] SpaceData builtin(const char* id) {  // unused where the fonts are not at hand: Windows
  SpaceData space;
  std::string why;
  REQUIRE_MESSAGE(load_builtin(id, space, why), why);
  return space;
}

}  // namespace

TEST_CASE("GraceUI's own pages and the demo's: every stop within reach of the directions and Enter (D462)") {
#ifdef GRACE_TEST_FONT_DIR
  for (const char* id : {"graceui", "demo"}) {
    SpaceData space = builtin(id);
    for (const bool deck : {false, true}) {
      CutRequest request;
      request.fonts = GRACE_TEST_FONT_DIR;
      if (deck) {
        request.width = 1280;
        request.height = 800;
        request.ui_scale = 1.35;
      }
      ReachResult result;
      std::string why;
      REQUIRE_MESSAGE(reach(space, request, result, why), why);
      CHECK(result.stops > 40);
      CHECK_MESSAGE((result.unreached.empty() && result.sends.empty()), reach_text(space, request, result));
    }
  }
#else
  MESSAGE("built without GraceUI's fonts: skipped");
#endif
}

TEST_CASE("a page's actions above its master list are within reach, with a filter bar between or none (D461)") {
#ifdef GRACE_TEST_FONT_DIR
  for (const bool bar : {true, false}) {
    SpaceData space = builtin("demo");
    for (grace::protocol::Page& page : space.pages.pages) {
      if (page.id == "demo.lamps") {
        grace::protocol::PageAction action;
        action.id = "trim";
        action.label = "Trim the wick";
        action.command = "lantern.trim";
        page.actions = {action};
        REQUIRE(page.master);
        if (!bar) {
          page.master->filter_bar.reset();
        }
      }
    }
    CutRequest request;
    request.fonts = GRACE_TEST_FONT_DIR;
    ReachResult result;
    std::string why;
    REQUIRE_MESSAGE(reach(space, request, result, why), why);
    CHECK_MESSAGE(result.unreached.empty(), reach_text(space, request, result));
  }
#endif
}

TEST_CASE("--reach's command line: --cut-words' options, and --fonts it needs (D462)") {
  Cli cli;
  std::string why;
  REQUIRE_MESSAGE(parse_cli({"--reach", "demo", "--fonts", "fonts", "--size", "1280x800"}, cli, why), why);
  CHECK(cli.mode == Cli::Mode::reach);
  CHECK(cli.dump_space == "demo");
  CHECK(cli.cut.width == 1280);
  CHECK_FALSE(parse_cli({"--reach", "demo"}, cli, why));
  CHECK(why == "--reach needs --fonts DIR, GraceUI's fonts folder");
  CHECK_FALSE(parse_cli({"--reach", "demo", "--fonts", "fonts", "--theme", "clear"}, cli, why));
}
