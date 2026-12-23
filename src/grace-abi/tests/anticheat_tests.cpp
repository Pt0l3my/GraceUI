// The anti-cheat check's matching (anticheat.h): the module clause by prefix and the parent clause by name, ASCII
// letters without their case, nothing else.
#include <doctest/doctest.h>

#include "grace/abi/anticheat.h"
#include "grace/abi/serve_only.h"

using namespace grace::abi;

TEST_CASE("the module clause: a file name that starts with the prefix, in any case") {
  CHECK(anti_cheat_module(u"EasyAntiCheat.dll"));
  CHECK(anti_cheat_module(u"easyanticheat_x64.dll"));
  CHECK(anti_cheat_module(u"EASYANTICHEAT_EOS.DLL"));
  CHECK(anti_cheat_module(u"EasyAntiCheat"));
  CHECK_FALSE(anti_cheat_module(u"EasyAntiChea.dll"));    // one letter short
  CHECK_FALSE(anti_cheat_module(u"NotEasyAntiCheat.dll"));  // the prefix inside, not at the start
  CHECK_FALSE(anti_cheat_module(u"graceui.dll"));
  CHECK_FALSE(anti_cheat_module(u"eldenring.exe"));
  CHECK_FALSE(anti_cheat_module(u""));
  // Only ASCII letters fold: a fullwidth letter is another letter.
  CHECK_FALSE(anti_cheat_module(u"ＥasyAntiCheat.dll"));
}

TEST_CASE("the parent clause: the image name exactly, in any case") {
  CHECK(anti_cheat_parent(u"start_protected_game.exe"));
  CHECK(anti_cheat_parent(u"START_PROTECTED_GAME.EXE"));
  CHECK_FALSE(anti_cheat_parent(u"start_protected_game.exe.bak"));
  CHECK_FALSE(anti_cheat_parent(u"start_protected_game"));
  CHECK_FALSE(anti_cheat_parent(u"steam.exe"));
  CHECK_FALSE(anti_cheat_parent(u""));
}

TEST_CASE("a test build's names: the same rules for other names") {
  CHECK(anti_cheat_module(u"grace-harness-shield.dll", u"GRACE-HARNESS-SHIELD"));
  CHECK_FALSE(anti_cheat_module(u"EasyAntiCheat.dll", u"grace-harness-shield"));
  CHECK(anti_cheat_parent(u"Grace-Harness.exe", u"grace-harness.exe"));
  CHECK_FALSE(anti_cheat_module(u"anything.dll", u""));  // an empty prefix matches nothing
  CHECK_FALSE(anti_cheat_parent(u"", u""));
}

TEST_CASE("a list refused is asked for again for 200 ms, and no longer (D401)") {
  int asks = 0;
  unsigned waited = 0;
  const auto wait = [&](unsigned ms) { waited += ms; };
  CHECK(answered([&] { return ++asks == 1; }, wait));  // answered at once: nothing waited for
  CHECK(waited == 0);
  asks = 0;
  CHECK(answered([&] { return ++asks == 6; }, wait));
  CHECK(asks == 6);
  CHECK(waited == 50);
  asks = 0;
  waited = 0;
  CHECK_FALSE(answered([&] { return ++asks == 0; }, wait));
  CHECK(asks == kAntiCheatAsks);
  CHECK(waited == 200);
}

static_assert(anti_cheat_module(u"EasyAntiCheat_EOS.dll"));
static_assert(!anti_cheat_parent(u"eldenring.exe"));

TEST_CASE("the game's own programs, by a file's name alone and in any case (D408)") {
  using grace::abi::game_program;
  CHECK(game_program(u"eldenring.exe"));
  CHECK(game_program(u"EldenRing.EXE"));
  CHECK(game_program(u"start_protected_game.exe"));
  CHECK_FALSE(game_program(u"eldenring.exe.bak"));
  CHECK_FALSE(game_program(u"eldenring"));
  CHECK_FALSE(game_program(u"example-dashboard.exe"));
  CHECK_FALSE(game_program(u""));
}

TEST_CASE("what a process's GraceUI is for is chosen once: before the first request, or by it (D408)") {
  grace::abi::Purpose game;
  CHECK_FALSE(game.is_serve_only());
  game.requested();
  CHECK_FALSE(game.serve_only());  // too late
  CHECK_FALSE(game.is_serve_only());
  grace::abi::Purpose alone;
  CHECK(alone.serve_only());
  CHECK(alone.serve_only());  // again, the same
  alone.requested();
  CHECK(alone.is_serve_only());
  CHECK(alone.serve_only());
}
