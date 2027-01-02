// The taps for the game's own list (taps.h, G56, D530), by timelines of the game's reads: one press and one release for
// each ask, never mixed with the player's own keys, never left down; and the player's input held back around the choice.
#include <doctest/doctest.h>

#include <atomic>
#include <thread>
#include <vector>

#include "grace/input/devices.h"
#include "grace/input/taps.h"

namespace {

using namespace grace::input;

constexpr Conditions kReady{true, false, false, false};
constexpr std::int64_t kStart = 100000;
constexpr Key kDown = 0xD0;   // DIK_DOWN
constexpr Key kE = 0x12;      // DIK_E
constexpr Key kW = 0x11;
constexpr std::uint16_t kMod = 3;
constexpr std::uint16_t kOther = 4;

// The game's keyboard, mouse and pads behind GraceUI's rules, and a list of its own that goes by its reads: a line is
// gone down at each fresh press of Down, and chosen at one of E.
struct Game {
  Capture capture;
  KeyboardLedger keyboard;
  MouseLedger mouse;
  PadLedger pads;
  ListTaps taps;
  KeyBits real;             // what the player holds
  std::uint8_t button = 0;  // their mouse's first button
  std::uint16_t pad = 0;    // their pad's buttons
  std::uint16_t chord = 0;  // what the chords hide of them after the ledger
  std::int64_t now = kStart;
  bool was_down = false;
  bool was_e = false;
  int line = 0;
  int chosen = -1;
  int w_reads = 0;
  int ended = 0;
  EndedTap last;
  std::uint64_t press = 0;  // the player's press of a list's button that is open (GoodsPass)

  bool player() const { return mouse.given() != 0 || pads.given() || keys_given; }
  bool keys_given = false;

  void read(std::int64_t step = 16) {
    now += step;
    MouseState m;
    m.buttons[0] = button;
    mouse.filter(m, capture, now);
    Pad p;
    p.buttons = pad;
    std::uint32_t packet = 1;
    pads.filter(0, packet, p, capture, now);
    p.buttons = static_cast<std::uint16_t>(p.buttons & ~chord);
    pads.handed(0, p);
    std::uint8_t state[256] = {};
    for (int k = 0; k < 256; ++k) {
      state[k] = real.test(static_cast<Key>(k)) ? 0x80 : 0;
    }
    keyboard.filter(state, capture, kF5, now);
    keys_given = false;
    for (const std::uint8_t key : state) {
      keys_given = keys_given || key != 0;
    }
    if (taps.filter(state, capture, mouse.given() != 0 || pads.given(), now, last, press)) {
      ++ended;
      if (decides(last.tap)) {
        capture.end_hold_back(last.owner, now);
      }
    }
    line += (state[kDown] & 0x80) != 0 && !was_down ? 1 : 0;
    if ((state[kE] & 0x80) != 0 && !was_e) {
      chosen = line;
    }
    was_down = (state[kDown] & 0x80) != 0;
    was_e = (state[kE] & 0x80) != 0;
    w_reads += (state[kW] & 0x80) != 0 ? 1 : 0;
    capture.tick(now);
    if (taps.tick(now, last)) {
      ++ended;
    }
  }

  TapAnswer ask(Tap tap, Key key, std::uint16_t owner = kMod, std::uint64_t by = 0) {
    std::uint32_t serial = 0;
    const TapAnswer answer = taps.ask(owner, tap, key, capture, player(), now, serial, by);
    if (answer == TapAnswer::taken && decides(tap)) {
      capture.extend_hold_back(owner, now + kTapWaitMs + kTapMostMs);
    }
    return answer;
  }
};

}  // namespace

TEST_CASE("One ask is one press and one release of the key, over by itself") {
  Game game;
  game.read();
  REQUIRE(game.ask(Tap::down, kDown) == TapAnswer::taken);
  CHECK(game.taps.under_way());
  CHECK(game.ask(Tap::down, kDown) == TapAnswer::under_way);
  for (int i = 0; i < 20; ++i) {
    game.read();
  }
  CHECK(game.line == 1);
  CHECK(game.ended == 1);
  CHECK(game.last.end == TapEnd::given);
  CHECK(game.last.reads >= kTapReads);
  CHECK(game.last.ms >= kTapMs);
  CHECK(game.last.ms <= kTapMs + 32);
  CHECK_FALSE(game.taps.under_way());
  EndedTap told;
  REQUIRE(game.taps.take(kMod, told));
  CHECK(told.end == TapEnd::given);
  CHECK(told.tap == Tap::down);
  CHECK(told.owner == kMod);
  CHECK(told.serial == game.last.serial);
  CHECK(told.reads == game.last.reads);
  CHECK(told.ms == game.last.ms);
  CHECK_FALSE(game.taps.take(kMod, told));  // once
  CHECK_FALSE(game.taps.take(kOther, told));
}

TEST_CASE("Asked as fast as they are taken, each is a press of its own") {
  Game game;
  game.read();
  int asked = 0;
  while (asked < 6) {
    if (game.ask(Tap::down, kDown) == TapAnswer::taken) {
      ++asked;
    }
    game.read();
  }
  for (int i = 0; i < 10; ++i) {
    game.read();
  }
  CHECK(game.line == 6);
  CHECK(game.ended == 6);
  EndedTap newest;  // the mod that never polled hears of the newest alone
  REQUIRE(game.taps.take(kMod, newest));
  CHECK(newest.serial == game.last.serial);
  CHECK_FALSE(game.taps.take(kMod, newest));
}

TEST_CASE("At a slow game's reads too: two reads at least, 200 ms at most") {
  for (const std::int64_t step : {std::int64_t{7}, std::int64_t{33}, std::int64_t{90}, std::int64_t{150}}) {
    CAPTURE(step);
    Game game;
    game.read(step);
    REQUIRE(game.ask(Tap::down, kDown) == TapAnswer::taken);
    for (int i = 0; i < 60; ++i) {
      game.read(step);
    }
    CHECK(game.line == 1);
    CHECK(game.last.end == TapEnd::given);
    CHECK(game.last.ms <= kTapMostMs + step);
    CHECK_FALSE(game.was_down);
  }
}

TEST_CASE("A game that reads nothing: it never arrived, and it does not come late") {
  Game game;
  game.read();
  REQUIRE(game.ask(Tap::down, kDown) == TapAnswer::taken);
  EndedTap ended;
  CHECK_FALSE(game.taps.tick(game.now + kTapWaitMs, ended));
  REQUIRE(game.taps.tick(game.now + kTapWaitMs + 1, ended));
  CHECK(ended.end == TapEnd::unread);
  CHECK(ended.reads == 0);
  CHECK(ended.ms == 0);
  game.now += 5000;
  game.read();
  CHECK(game.line == 0);
  // Without a tick between, the first late read says so itself.
  REQUIRE(game.ask(Tap::down, kDown) == TapAnswer::taken);
  game.read(kTapWaitMs + 1);
  CHECK(game.last.end == TapEnd::unread);
  CHECK(game.line == 0);
}

TEST_CASE("Reads that stop while it is down: it ends, and the next read shows it up") {
  Game game;
  game.read();
  REQUIRE(game.ask(Tap::down, kDown) == TapAnswer::taken);
  game.read();
  CHECK(game.was_down);
  EndedTap ended;
  REQUIRE(game.taps.tick(game.now + kTapMostMs + 1, ended));
  CHECK(ended.end == TapEnd::given);
  CHECK(ended.reads == 1);
  game.read(1000);
  CHECK_FALSE(game.was_down);
  CHECK(game.line == 1);
}

TEST_CASE("Never while the player presses something the game sees, and theirs ends it at once") {
  Game game;
  SUBCASE("a key held") { game.real.set(kW); }
  SUBCASE("a mouse button held") { game.button = 0x80; }
  SUBCASE("a pad's button held") { game.pad = 0x1000; }
  game.read();
  CHECK(game.ask(Tap::down, kDown) == TapAnswer::player);
  const KeyBits keys = game.real;
  const std::uint8_t button = game.button;
  const std::uint16_t pad = game.pad;
  game.real = KeyBits{};
  game.button = 0;
  game.pad = 0;
  game.read();
  REQUIRE(game.ask(Tap::down, kDown) == TapAnswer::taken);
  game.read();
  CHECK(game.was_down);
  game.real = keys;
  game.button = button;
  game.pad = pad;
  game.read();
  CHECK(game.last.end == TapEnd::player);
  CHECK_FALSE(game.was_down);
  CHECK(game.line == 1);
}

TEST_CASE("The mod's own holder: the player's keys are the holder's, and the tap reaches the game all the same") {
  Game game;
  game.real.set(kW);
  game.read();
  CHECK(game.w_reads == 1);
  REQUIRE(game.capture.request(kMod, Kind::panel, want_all, kReady, game.now).answer == Answer::granted);
  game.capture.rendered(game.now);
  game.read();
  CHECK(game.w_reads == 1);
  REQUIRE(game.ask(Tap::down, kDown) == TapAnswer::taken);
  for (int i = 0; i < 8; ++i) {
    game.read();
  }
  CHECK(game.line == 1);
  // The choice needs nothing more: nothing of the player's reaches the game while the holder has all three.
  REQUIRE(game.ask(Tap::choose, kE) == TapAnswer::taken);
  for (int i = 0; i < 8; ++i) {
    game.read();
  }
  CHECK(game.chosen == 1);
  CHECK(game.w_reads == 1);
  // A holder that gave the mouse to the game holds back too little for a choice.
  game.capture.set_wants(kMod, want_keyboard | want_pad, game.now);
  CHECK(game.ask(Tap::choose, kE) == TapAnswer::not_held_back);
  CHECK(game.ask(Tap::down, kDown) == TapAnswer::taken);
}

TEST_CASE("Another's holder: refused, and one granted meanwhile stops it") {
  Game game;
  REQUIRE(game.capture.request(kOther, Kind::panel, want_all, kReady, game.now).answer == Answer::granted);
  CHECK(game.ask(Tap::down, kDown) == TapAnswer::input_held);
  game.capture.release(kOther, game.now);
  game.read();
  REQUIRE(game.ask(Tap::down, kDown) == TapAnswer::taken);
  game.read();
  CHECK(game.was_down);
  REQUIRE(game.capture.request(0, Kind::menu, want_all, kReady, game.now).answer == Answer::granted);
  game.capture.rendered(game.now);
  game.read();
  CHECK(game.last.end == TapEnd::stopped);
  CHECK_FALSE(game.was_down);
}

TEST_CASE("The choice: only while the player's input is held back, whose keys then never answer") {
  Game game;
  game.read();
  CHECK(game.ask(Tap::choose, kE) == TapAnswer::not_held_back);
  REQUIRE(game.capture.hold_back(kMod, game.now));
  CHECK(game.capture.hold_back(kMod, game.now));  // it stands already
  CHECK_FALSE(game.capture.hold_back(kOther, game.now));
  CHECK_FALSE(ListTaps::covered(game.capture, kOther));
  // The player goes down a line and presses E in that very moment: neither reaches the game.
  game.real.set(kDown);
  game.real.set(kE);
  for (int i = 0; i < 3; ++i) {
    game.read();
  }
  CHECK(game.line == 0);
  CHECK(game.chosen == -1);
  REQUIRE(game.ask(Tap::choose, kE) == TapAnswer::taken);
  for (int i = 0; i < 6; ++i) {
    game.read();
  }
  CHECK(game.last.end == TapEnd::given);
  CHECK(game.chosen == 0);
  CHECK(game.line == 0);
  CHECK_FALSE(game.capture.held_back_for(kMod));  // over with the tap
  // What they still hold answers nothing that comes next, until pressed anew.
  game.chosen = -1;
  for (int i = 0; i < 60; ++i) {
    game.read();
  }
  CHECK(game.line == 0);
  CHECK(game.chosen == -1);
  game.real = KeyBits{};
  game.read();
  game.real.set(kE);
  game.read();
  CHECK(game.chosen == 0);
}

TEST_CASE("Held back, looked at and chosen in one go, whatever the player was holding (D533)") {
  Game game;
  SUBCASE("a key") { game.real.set(kW); }
  SUBCASE("the very key that chooses") { game.real.set(kE); }
  SUBCASE("a mouse button") { game.button = 0x80; }
  SUBCASE("a pad's button") { game.pad = 0x1000; }
  game.read();
  game.read();
  game.chosen = -1;
  CHECK(game.ask(Tap::down, kDown) == TapAnswer::player);  // nothing is held back: theirs reaches the game
  REQUIRE(game.capture.hold_back(kMod, game.now));
  CHECK(game.ask(Tap::choose, kE) == TapAnswer::taken);  // before the game's next read
  game.read();
  CHECK_FALSE(game.was_e);  // everything up first, so that what follows is a press of its own
  CHECK(game.chosen == -1);
  for (int i = 0; i < 10; ++i) {
    game.read();
  }
  CHECK(game.chosen == 0);
  CHECK(game.ended == 1);
  CHECK(game.last.end == TapEnd::given);
  CHECK_FALSE(game.was_e);  // still held by the player, perhaps: hidden until let go
}

TEST_CASE("Held back for one mod, another's taps are refused, and one under way stops (D533)") {
  Game game;
  REQUIRE(game.capture.hold_back(kMod, game.now));
  CHECK(game.ask(Tap::down, kDown, kOther) == TapAnswer::under_way);
  CHECK(game.ask(Tap::choose, kE, kOther) == TapAnswer::under_way);
  CHECK(game.ask(Tap::down, kDown) == TapAnswer::taken);  // the one that looks may still move
  CHECK(game.taps.under_way_for_another(kOther));
  CHECK_FALSE(game.taps.under_way_for_another(kMod));
  game.capture.end_hold_back(kMod, game.now);
  for (int i = 0; i < 60; ++i) {
    game.read();
  }
  CHECK(game.line == 1);
  // Asked on another thread at the same moment: the tap stops before the game reads it.
  CHECK(game.ask(Tap::down, kDown, kOther) == TapAnswer::taken);
  REQUIRE(game.capture.hold_back(kMod, game.now));
  game.read();
  CHECK(game.last.end == TapEnd::stopped);
  CHECK(game.last.owner == kOther);
  CHECK(game.line == 1);
}

TEST_CASE("A pad chord held down hides its buttons, so it is nothing the game sees (D533)") {
  Game game;
  game.pad = 0x4100;
  game.chord = 0x4100;
  game.read();
  CHECK(game.ask(Tap::down, kDown) == TapAnswer::taken);
  for (int i = 0; i < 10; ++i) {
    game.read();
  }
  CHECK(game.line == 1);
  game.chord = 0;  // one of them given back to the game
  game.read();
  CHECK(game.ask(Tap::down, kDown) == TapAnswer::player);
}

TEST_CASE("Held back and nothing chosen: 150 ms, then the player's again, and not at once once more") {
  Game game;
  game.read();
  game.button = 0x80;
  game.pad = 0x1000;
  REQUIRE(game.capture.hold_back(kMod, game.now));
  game.read();
  CHECK_FALSE(game.player());
  const std::int64_t from = game.now;
  while (game.capture.held_back_for(kMod)) {
    game.read();
    REQUIRE(game.now - from <= kHoldBackMs + 16);
  }
  game.read();
  CHECK_FALSE(game.player());  // held since before it ended: hidden until released
  CHECK_FALSE(game.capture.hold_back(kMod, game.now));
  game.button = 0;
  game.pad = 0;
  game.read();
  game.button = 0x80;
  game.read();
  CHECK(game.player());
  game.button = 0;
  game.read(kHoldBackRestMs);
  CHECK(game.capture.hold_back(kOther, game.now));
}

TEST_CASE("The choice stops when the holding back does") {
  Game game;
  game.read();
  REQUIRE(game.capture.hold_back(kMod, game.now));
  REQUIRE(game.ask(Tap::choose, kE) == TapAnswer::taken);
  game.capture.end_hold_back(kMod, game.now);  // danger, say
  game.read();
  CHECK(game.last.end == TapEnd::stopped);
  CHECK(game.chosen == -1);
}

TEST_CASE("Stopped by the host: danger, the focus lost, or the mod gone") {
  Game game;
  game.read();
  REQUIRE(game.ask(Tap::down, kDown) == TapAnswer::taken);
  EndedTap ended;
  CHECK_FALSE(game.taps.stop(kOther, game.now, ended));
  REQUIRE(game.taps.stop(kMod, game.now, ended));
  CHECK(ended.end == TapEnd::stopped);
  CHECK_FALSE(game.taps.stop(0, game.now, ended));
  game.read();
  CHECK(game.line == 0);
}

TEST_CASE("Too many in a row are refused, and taken again later") {
  Game game;
  std::uint32_t taken = 0;
  bool full = false;
  for (int i = 0; i < 2000 && !full; ++i) {
    game.read();
    const TapAnswer answer = game.ask(Tap::down, kDown);
    taken += answer == TapAnswer::taken ? 1 : 0;
    full = answer == TapAnswer::too_many;
  }
  CHECK(full);
  CHECK(taken == kTapsMost);
  game.now += kTapsWindowMs;
  CHECK(game.ask(Tap::down, kDown) == TapAnswer::taken);
}

TEST_CASE("The keys a tap may be") {
  for (const Key key : {Key{0xC8}, kDown, kE, Key{0x1C}, Key{0x9C}, Key{0x39}, Key{0x02}, Key{0x4B}, Key{0x29}}) {
    CAPTURE(static_cast<int>(key));
    CHECK(tap_key(key));
  }
  for (const Key key : {kNoKey, kEscape, Key{0x1D}, Key{0x9D}, Key{0x2A}, Key{0x36}, Key{0x38}, Key{0xB8}, Key{0x3B},
                        kF5, Key{0x44}, Key{0x57}, Key{0x58}, Key{0xB7}, Key{0xDB}, Key{0xDC}, Key{0xDD}, Key{0xDE}}) {
    CAPTURE(static_cast<int>(key));
    CHECK_FALSE(tap_key(key));
  }
}

TEST_CASE("No function key is a tap, to the last of them") {
  for (const int key : {0x3B, 0x44, 0x57, 0x58, 0x64, 0x66, 0x67, 0x6A, 0x6E, 0x76}) {
    CHECK_FALSE(tap_key(static_cast<Key>(key)));
  }
}

TEST_CASE("The keys whose place is the same on every layout: an arrow is no key of the numpad") {
  CHECK(fixed_key_of_virtual(0x28) == 0xD0);  // VK_DOWN, DIK_DOWN
  CHECK(fixed_key_of_virtual(0x26) == 0xC8);
  CHECK(fixed_key_of_virtual(0x62) == 0x50);  // VK_NUMPAD2
  CHECK(fixed_key_of_virtual(0x45) == kNoKey);  // E: the layout's to say
  CHECK(fixed_key_of_virtual(0) == kNoKey);
  CHECK(virtual_of_fixed_key(kNoKey) == 0);
  int fixed = 0;
  for (std::uint32_t vk = 1; vk < 0xFF; ++vk) {
    if (const Key key = fixed_key_of_virtual(vk); key != kNoKey) {
      ++fixed;
      CHECK(virtual_of_fixed_key(key) == vk);
      CAPTURE(vk);
      CHECK((!tap_key(key) || !key_name(key).empty()));  // the right Windows key alone has no name: it is no one's
    }
  }
  CHECK(fixed == 33);
}

TEST_CASE("An ended tap keeps what it was in one word") {
  Game game;
  game.read();
  for (std::uint16_t owner : {std::uint16_t{1}, std::uint16_t{32}}) {
    REQUIRE(game.ask(Tap::down, kDown, owner) == TapAnswer::taken);
    for (int i = 0; i < 8; ++i) {
      game.read();
    }
    EndedTap told;
    REQUIRE(game.taps.take(owner, told));
    CHECK(told.owner == owner);
    CHECK(told.tap == Tap::down);
    CHECK(told.end == TapEnd::given);
    CHECK(told.serial == game.last.serial);
    CHECK(told.reads == game.last.reads);
    CHECK(told.ms == game.last.ms);
  }
  CHECK(game.ask(Tap::down, kDown, 0) != TapAnswer::taken);
  CHECK(game.ask(Tap::down, kDown, 33) != TapAnswer::taken);
}

TEST_CASE("Two readers, a mod that asks and a host that stops: every tap ends once, and nothing stays down") {
  Capture capture;
  ListTaps taps;
  std::atomic<std::int64_t> clock{kStart};
  std::atomic<bool> done{false};
  std::atomic<std::uint32_t> ended{0};
  std::atomic<std::uint32_t> taken{0};
  std::vector<std::thread> threads;
  for (int reader = 0; reader < 2; ++reader) {
    threads.emplace_back([&] {
      while (!done.load()) {
        std::uint8_t state[256] = {};
        EndedTap over;
        ended += taps.filter(state, capture, false, clock.fetch_add(3), over) ? 1 : 0;
      }
    });
  }
  threads.emplace_back([&] {
    std::uint32_t serial = 0;
    while (taken.load() < 400) {
      const std::int64_t now = clock.fetch_add(1);
      taken += taps.ask(kMod, Tap::down, kDown, capture, false, now, serial) == TapAnswer::taken ? 1 : 0;
      EndedTap over;
      if (taken.load() % 7 == 3) {
        ended += taps.stop(0, clock.load(), over) ? 1 : 0;
      }
      ended += taps.tick(clock.load(), over) ? 1 : 0;
    }
    done = true;
  });
  for (std::thread& thread : threads) {
    thread.join();
  }
  EndedTap over;
  ended += taps.stop(0, clock.load(), over) ? 1 : 0;
  CHECK(ended.load() == taken.load());
  std::uint8_t state[256] = {};
  taps.filter(state, capture, false, clock.load() + 1, over);
  CHECK(state[kDown] == 0);
}

TEST_CASE("The talk the game offers: by the choice's rules, and told as itself (D542)") {
  Game game;
  game.read();
  CHECK(game.ask(Tap::talk, kE) == TapAnswer::not_held_back);
  REQUIRE(game.capture.hold_back(kMod, game.now));
  game.real.set(kE);  // the player presses it in that very moment: theirs never answers
  REQUIRE(game.ask(Tap::talk, kE) == TapAnswer::taken);
  for (int i = 0; i < 10; ++i) {
    game.read();
  }
  CHECK(game.last.end == TapEnd::given);
  CHECK(game.chosen == 0);
  CHECK_FALSE(game.capture.held_back_for(kMod));
  EndedTap told;
  REQUIRE(game.taps.take(kMod, told));
  CHECK(told.tap == Tap::talk);
  CHECK(told.owner == kMod);
  CHECK(told.end == TapEnd::given);
  CHECK(told.serial == game.last.serial);
  CHECK(told.reads == game.last.reads);
  CHECK(told.ms == game.last.ms);
}

TEST_CASE("A mod that holds the keyboard and the pad alone holds the mouse back as well for its choice (Support's ESG48)") {
  for (const Tap tap : {Tap::choose, Tap::talk}) {
    Game game;
    game.read();
    REQUIRE(game.capture.request(kMod, Kind::panel, want_keyboard | want_pad, Conditions{true}, game.now).answer ==
            Answer::granted);
    game.button = 0x80;  // the player's own, which reaches the game
    game.capture.rendered(game.now);
    game.read();
    CHECK(game.ask(tap, kE) == TapAnswer::not_held_back);
    REQUIRE(game.capture.hold_back(kMod, game.now));
    REQUIRE(game.ask(tap, kE) == TapAnswer::taken);
    for (int i = 0; i < 10; ++i) {
      game.capture.rendered(game.now);
      game.read();
    }
    CHECK(game.last.end == TapEnd::given);
    CHECK(game.chosen == 0);
    CHECK(game.capture.holder().holds());  // its own hold goes on
  }
}

TEST_CASE("While the camera is turned under the mod's own holder no tap is given, and one under way is let go (D540)") {
  Game game;
  game.read();
  const Request asked = game.capture.request(kMod, Kind::panel, want_all, Conditions{true}, game.now);
  REQUIRE(asked.answer == Answer::granted);
  game.capture.let_look(asked.holder.generation, true);
  REQUIRE(game.capture.look(asked.holder.generation, true));
  for (const Tap tap : {Tap::up, Tap::down, Tap::choose, Tap::talk}) {
    CHECK(game.ask(tap, kDown) == TapAnswer::player);
  }
  CHECK(game.capture.look(asked.holder.generation, false));
  REQUIRE(game.ask(Tap::down, kDown) == TapAnswer::taken);
  for (int i = 0; i < 2; ++i) {
    game.capture.rendered(game.now);
    game.read();
  }
  REQUIRE(game.was_down);
  REQUIRE(game.capture.look(asked.holder.generation, true));
  game.capture.rendered(game.now);
  game.read();
  CHECK_FALSE(game.was_down);
  CHECK(game.last.end == TapEnd::player);
}

TEST_CASE("A page of goods goes by the player's own press alone: thirty seconds, two choices, one mod (G58 (c), D556)") {
  using grace::input::GoodsPass;
  using grace::input::kGoodsMs;
  GoodsPass pass;
  CHECK(pass.press() == 0);
  CHECK(pass.press_for(kMod, 1000) == 0);
  CHECK_FALSE(pass.take_choice(0, 1000));
  pass.give_back(0);  // nothing to give back to
  CHECK(pass.press() == 0);

  pass.pressed(kMod, 1000);
  const std::uint64_t first = pass.press_for(kMod, 1000);
  CHECK(first != 0);
  CHECK(pass.press() == first);
  CHECK(pass.press_for(kMod + 1, 1000) == 0);
  CHECK(pass.press_for(kMod, 1000 + kGoodsMs - 1) == first);
  CHECK(pass.press_for(kMod, 1000 + kGoodsMs) == 0);
  CHECK(pass.press() == first);  // past its time, and still told from another
  CHECK_FALSE(pass.take_choice(first, 1000 + kGoodsMs));

  // Two choices and no third; one that was asked for and not taken is given back, and never makes three of two.
  CHECK(pass.take_choice(first, 2000));
  CHECK(pass.press() == first);
  pass.give_back(first);
  pass.give_back(first);
  CHECK(pass.take_choice(first, 2000));
  CHECK(pass.take_choice(first, 2000));
  CHECK_FALSE(pass.take_choice(first, 2000));
  CHECK(pass.press_for(kMod, 2000) == first);  // the way off the page still goes

  // Another press is another piece, in the same millisecond too: nothing of the first goes for it, or is given back to it.
  pass.pressed(kMod, 1000);
  const std::uint64_t second = pass.press();
  CHECK(second != first);
  CHECK_FALSE(pass.take_choice(first, 2000));
  CHECK(pass.take_choice(second, 2000));
  CHECK(pass.take_choice(second, 2000));
  pass.give_back(first);
  CHECK_FALSE(pass.take_choice(second, 2000));

  // Another mod's press ends it; and closing closes only whose it is.
  pass.close(kMod + 1);
  CHECK(pass.press() == second);
  pass.pressed(kMod + 1, 4000);
  CHECK(pass.press_for(kMod, 4000) == 0);
  CHECK(pass.press_for(kMod + 1, 4000) != 0);
  pass.close(0);
  CHECK(pass.press() == 0);
  pass.pressed(0, 5000);
  pass.pressed(grace::input::kTapOwners, 5000);
  CHECK(pass.press() == 0);
}

TEST_CASE("Choices asked for by many threads at once are two and no more, and a press that closes stays closed") {
  using grace::input::GoodsPass;
  for (int round = 0; round < 200; ++round) {
    GoodsPass pass;
    pass.pressed(kMod, 1000);
    const std::uint64_t press = pass.press();
    std::atomic<int> taken{0};
    std::vector<std::thread> threads;
    for (int i = 0; i < 4; ++i) {
      threads.emplace_back([&] {
        for (int k = 0; k < 20; ++k) {
          taken += pass.take_choice(press, 1000) ? 1 : 0;
        }
      });
    }
    for (std::thread& one : threads) {
      one.join();
    }
    CHECK(taken.load() == 2);
    std::thread closes([&] { pass.close(0); });
    pass.give_back(press);
    closes.join();
    CHECK(pass.press() == 0);
  }
}

TEST_CASE("A tap on a page of goods ends with the press it goes by, before it is shown or while it is (D556)") {
  for (const int reads_before : {0, 1, 3}) {
    CAPTURE(reads_before);
    Game game;
    game.press = 77;
    game.read();
    REQUIRE(game.capture.hold_back(kMod, game.now));
    REQUIRE(game.ask(Tap::choose, kE, kMod, 77) == TapAnswer::taken);
    for (int i = 0; i < reads_before; ++i) {
      game.read();
    }
    game.chosen = -1;
    game.press = reads_before == 1 ? 78 : 0;  // closed, or another press is open
    game.read();
    CHECK(game.last.end == TapEnd::stopped);
    CHECK_FALSE(game.was_e);
    for (int i = 0; i < 10; ++i) {
      game.read();
    }
    CHECK(game.chosen == -1);
  }
  // What the player gives closes the press in the same read: the end names them, not a stop, shown already or not.
  for (const int reads_before : {0, 3}) {
    CAPTURE(reads_before);
    Game game;
    game.press = 77;
    game.read();
    REQUIRE(game.ask(Tap::down, kDown, kMod, 77) == TapAnswer::taken);
    for (int i = 0; i < reads_before; ++i) {
      game.read();
    }
    game.real.set(kW);
    game.press = 0;
    game.read();
    CHECK(game.last.end == TapEnd::player);
    CHECK_FALSE(game.was_down);
  }
  // One for a list knows of no press, and one whose press goes on is given.
  Game game;
  game.read();
  REQUIRE(game.ask(Tap::down, kDown) == TapAnswer::taken);
  for (int i = 0; i < 10; ++i) {
    game.read();
  }
  CHECK(game.last.end == TapEnd::given);
  game.press = 5;
  REQUIRE(game.ask(Tap::right, kE, kMod, 5) == TapAnswer::taken);
  for (int i = 0; i < 10; ++i) {
    game.read();
  }
  CHECK(game.last.end == TapEnd::given);
  CHECK(game.last.tap == Tap::right);
}

TEST_CASE("The taps of a page of goods are told as themselves, and the one that leaves it goes by the choice's rules") {
  Game game;
  game.read();
  CHECK(game.ask(Tap::back, kE) == TapAnswer::not_held_back);
  for (const Tap tap : {Tap::left, Tap::right, Tap::previous_kind, Tap::next_kind, Tap::back}) {
    if (tap == Tap::back) {
      REQUIRE(game.capture.hold_back(kMod, game.now));
    }
    REQUIRE(game.ask(tap, kE) == TapAnswer::taken);
    for (int i = 0; i < 10; ++i) {
      game.read();
    }
    EndedTap told;
    REQUIRE(game.taps.take(kMod, told));
    CHECK(told.tap == tap);
    CHECK(told.end == TapEnd::given);
    CHECK(told.owner == kMod);
  }
  CHECK_FALSE(game.capture.held_back_for(kMod));  // it ends the holding back, as a choice does
}
