// The game's cursor judged free, and the mouse's motion watched while it is put aside (D442).
#include <doctest/doctest.h>

#include <initializer_list>

#include "grace/input/cursor.h"

using grace::input::CursorEcho;
using grace::input::FreeCursor;
using grace::input::MotionWatch;

TEST_CASE("a cursor that rests off the centre, or goes along with the mouse, is free; one kept at the centre never is (D442)") {
  FreeCursor title;
  for (int i = 0; i < 4; ++i) {
    CHECK_FALSE(title.look(700, 420, 1280, 720, 0, 0));
  }
  CHECK(title.look(700, 420, 1280, 720, 0, 0));
  CHECK(title.look(640, 360, 1280, 720, 0, 0));  // judged once
  FreeCursor moving;
  bool judged = false;
  int looks = 0;
  for (int x = 90; x < 600 && !judged; x += 20, ++looks) {
    judged = moving.look(x, 60 + x / 4, 1280, 720, 16, 4);  // Windows' own speed is not one pixel a count
  }
  CHECK(judged);
  CHECK(looks <= 8);
  // In play, looked at between two frames: off the centre by what the hand moved in one, slow or fast, steady or not, and
  // for as long as a slow frame lasts.
  for (const int step : {1, 6, 40, 170}) {
    FreeCursor play;
    for (int i = 0; i < 400; ++i) {
      const int wobble = i % 7 - 3;
      CHECK_FALSE(play.look(640 + step + wobble, 360 - step / 2, 1280, 720, 2 * step, -step));
    }
    for (int round = 0; round < 50; ++round) {  // a move, then three looks before the game's next frame
      CHECK_FALSE(play.look(640 + step, 360, 1280, 720, step, 0));
      CHECK_FALSE(play.look(640 + step, 360, 1280, 720, 0, 0));
      CHECK_FALSE(play.look(640 + step, 360, 1280, 720, 0, 0));
    }
    CHECK_FALSE(play.look(640, 360, 1280, 720, 0, 0));
    for (int i = 0; i < 100; ++i) {
      CHECK_FALSE(play.look(640, 360, 1280, 720, 0, 0));
    }
  }
}

TEST_CASE("a cursor set to a place that comes back as the mouse's motion is told from a hand's (D442)") {
  CursorEcho echo;
  CHECK_FALSE(echo.heard(-962, -512, 100));
  echo.moved(962, 512, 1000);
  CHECK_FALSE(echo.heard(6, 3, 1005));
  CHECK(echo.heard(-956, -509, 1020));
  CHECK_FALSE(echo.heard(-956, -509, 1040));  // once
  echo.moved(962, 512, 2000);
  CHECK_FALSE(echo.heard(962, 512, 3500));  // long after: a hand's
  echo.moved(1, 2, 4000);
  CHECK_FALSE(echo.heard(1, 2, 4001));
}

TEST_CASE("motion that no longer comes while the cursor still moves is missed after a moment, late motion is not (D442)") {
  MotionWatch watch;
  CHECK(watch.moved(1000, 990));   // the same move's
  CHECK(watch.moved(5000, 1000));  // the first move after a rest: its motion may come a frame later
  CHECK(watch.moved(5016, 5010));
  CHECK(watch.moved(9000, 5010));
  CHECK(watch.moved(9100, 5010));
  CHECK_FALSE(watch.moved(9200, 5010));
  CHECK_FALSE(watch.moved(9300, 5010));
  CHECK(watch.moved(9400, 9390));  // it comes again
  watch.moved(20000, 9390);
  watch.forget();
  CHECK(watch.moved(20300, 9390));
  CHECK(watch.moved(30000, 9390));  // one long after the last, as from a game that hung between: a first move again
  CHECK(watch.moved(30100, 9390));
  CHECK_FALSE(watch.moved(30200, 9390));
}
