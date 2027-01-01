// SPDX-License-Identifier: MIT
// The wheel and the buttons heard twice (mouse_words.h, D496): each given once, whichever side speaks, and by the mouse
// alone where another window takes the game's messages.
#include <doctest/doctest.h>

#include <vector>

#include "grace/input/mouse_words.h"

using grace::input::MouseWord;
using grace::input::MouseWords;

namespace {

MouseWord wheel(int amount) { return {MouseWord::kWheel, amount}; }
MouseWord press(unsigned button = 0) { return {MouseWord::down(button), 1}; }
MouseWord release(unsigned button = 0) { return {MouseWord::up(button), 1}; }

// What a frame at `now` gives the holder by the mouse's word.
std::vector<MouseWord> frame(MouseWords& words, std::int64_t now) {
  std::vector<MouseWord> out;
  for (MouseWord word; words.missing(now, word);) {
    out.push_back(word);
  }
  return out;
}

}  // namespace

TEST_CASE("where the window hears the wheel, its messages alone are given, whichever comes first") {
  MouseWords words;
  std::int64_t now = 1000;
  for (int i = 0; i < 40; ++i, now += 16) {
    if (i % 2 == 0) {
      words.mouse(wheel(-120), now);
      CHECK(frame(words, now + 5).empty());
      CHECK(words.window(wheel(-120), now + 8).amount == -120);
    } else {
      CHECK(words.window(wheel(-120), now).amount == -120);
      words.mouse(wheel(-120), now + 8);
    }
    CHECK(frame(words, now + 200).empty());
  }
  // Several notches in one word of the mouse's (DirectInput, read once a frame), and a fine wheel's small steps.
  CHECK(words.window(wheel(120), now).amount == 120);
  CHECK(words.window(wheel(120), now).amount == 120);
  words.mouse(wheel(240), now + 10);
  words.mouse(wheel(45), now + 20);
  CHECK(words.window(wheel(30), now + 21).amount == 30);
  CHECK(words.window(wheel(15), now + 22).amount == 15);
  CHECK(frame(words, now + 500).empty());
}

TEST_CASE("where another window takes them, the mouse's word is given: the first after a moment, the next at once") {
  MouseWords words;
  words.mouse(wheel(-120), 1000);
  CHECK(frame(words, 1040).empty());
  std::vector<MouseWord> given = frame(words, 1000 + MouseWords::kLateMs);
  REQUIRE(given.size() == 1);
  CHECK(given[0].amount == -120);
  words.mouse(wheel(-120), 1100);
  words.mouse(wheel(120), 1100);
  given = frame(words, 1100);
  REQUIRE(given.size() == 2);
  CHECK(given[1].amount == 120);
  // The other window goes: the message now comes after the word already given, and is not given again.
  words.mouse(wheel(-120), 1200);
  CHECK(frame(words, 1200).size() == 1);
  CHECK(words.window(wheel(-120), 1203).amount == 0);
  // Or before it, though messages lost a moment ago never came: what is given stays as much as the hand turned.
  CHECK(words.window(wheel(-120), 1250).amount == 0);
  words.mouse(wheel(-120), 1251);
  CHECK(frame(words, 1251).size() == 1);
  // Half of it already given: the rest is.
  words.forget();
  words.mouse(wheel(-60), 1300);
  CHECK(frame(words, 1360).size() == 1);
  CHECK(words.window(wheel(-120), 1363).amount == -60);
  words.mouse(wheel(-60), 1364);
  CHECK(frame(words, 1364).empty());
  // A while with nothing lost: patient again.
  CHECK(words.window(wheel(-120), 6000).amount == -120);
  words.mouse(wheel(-120), 6001);
  words.mouse(wheel(-120), 6100);
  CHECK(frame(words, 6120).empty());
}

TEST_CASE("a click another window took, and a release it took from a drag") {
  MouseWords words;
  words.mouse(press(), 1000);
  words.mouse(release(), 1090);
  std::vector<MouseWord> given = frame(words, 1100);
  REQUIRE(given.size() == 2);
  CHECK(given[0].pressed());
  CHECK_FALSE(given[1].pressed());
  CHECK(given[1].button() == 0);
  // Pressed over the game, let go over the other window: the drag ends.
  words.forget();
  CHECK(words.window(press(1), 2000).amount == 1);
  words.mouse(press(1), 2001);
  CHECK(frame(words, 2200).empty());
  words.mouse(release(1), 2500);
  given = frame(words, 2560);
  REQUIRE(given.size() == 1);
  CHECK(given[0].what == MouseWord::up(1));
}

TEST_CASE("a release of a press from before the holder is nobody's") {
  MouseWords words;
  words.mouse(release(), 1000);
  CHECK(frame(words, 2000).empty());
}

TEST_CASE("a click nobody asked for while the holder had let the mouse go is not given long after (D534)") {
  MouseWords words;
  words.mouse(press(), 1000);
  CHECK(frame(words, 1000 + MouseWords::kForgetMs + 1).empty());
  CHECK(words.unheard() == 0);  // not one the window missed: nobody was there to hear
  words.mouse(press(), 9000);
  CHECK(frame(words, 9000 + MouseWords::kLateMs).size() == 1);
}

TEST_CASE("one side alone: a game that gives no word of the mouse's, and more than the ledger holds") {
  MouseWords words;
  for (int i = 0; i < 500; ++i) {
    CHECK(words.window(wheel(120), 1000 + i).amount == 120);
  }
  CHECK(frame(words, 5000).empty());
  words.forget();
  for (int i = 0; i < 500; ++i) {
    words.mouse(wheel(120), 1000);  // no frame meanwhile: the newest are kept
  }
  CHECK(frame(words, 1100).size() == 48);
}

TEST_CASE("a message that is only late counts once and is no lost one; one that never comes is told as such") {
  MouseWords words;
  // A long frame: the mouse's word is given, and the message comes after all.
  words.mouse(press(), 1000);
  REQUIRE(frame(words, 1300).size() == 1);
  CHECK(words.window(press(), 1310).amount == 0);
  CHECK(frame(words, 1310 + 2 * MouseWords::kForgetMs).empty());
  CHECK(words.unheard() == 0);
  // None at all: known once it would have been forgotten, and gone with the holder.
  words.mouse(wheel(120), 9000);
  REQUIRE(frame(words, 9100).size() == 1);
  CHECK(words.unheard() == 0);
  CHECK(frame(words, 9100 + MouseWords::kForgetMs).empty());
  CHECK(words.unheard() == 0);
  CHECK(frame(words, 9101 + MouseWords::kForgetMs).empty());
  CHECK(words.unheard() == 1);
  words.forget();
  CHECK(words.unheard() == 0);
}
