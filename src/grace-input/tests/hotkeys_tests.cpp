// The mods' hotkeys (hotkeys.h) and what the window procedure's filter and DirectInput's view do with them (D155).
#include <doctest/doctest.h>

#include <algorithm>
#include <atomic>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "grace/input/devices.h"
#include "grace/input/hotkeys.h"
#include "grace/input/kept_bindings.h"
#include "grace/input/messages.h"

namespace {

using namespace grace::input;

constexpr Conditions kReady{true, false, false, false};
constexpr std::int64_t kStart = 100000;
constexpr Key kA = 0x1E;
constexpr Key kK = 0x25;
constexpr Key kG = 0x22;
constexpr Key kF4 = 0x3E;
constexpr Key kF11 = 0x57;
constexpr Key kLeftCtrl = 0x1D;
constexpr std::uint32_t kVkA = 'A';
constexpr std::uint32_t kVkK = 'K';
constexpr std::uint32_t kVkG = 'G';
constexpr std::uint32_t kVkF11 = 0x7A;

struct World {
  Capture capture;
  KeyboardLedger keyboard;
  MouseLedger mouse;
  Hotkeys hotkeys;
  MessageRules rules{capture, keyboard, mouse};

  World() { rules.set_hotkeys(&hotkeys); }

  Decision press(Key key, std::uint32_t vk, std::uint8_t modifiers = 0, bool repeat = false) {
    return rules.key(key, vk, true, false, repeat, kStart, modifiers);
  }
  Decision release(Key key, std::uint32_t vk, std::uint8_t modifiers = 0) {
    return rules.key(key, vk, false, false, false, kStart, modifiers);
  }
  // DirectInput's view of a state with `key` down, as GraceUI's host filters it: the menu key and a hotkey's press under
  // way hidden, a key bound with no modifier hidden from a press the game was not shown begin (D280).
  bool game_reads(Key key) {
    std::uint8_t state[256] = {};
    state[key] = 0x80;
    KeyBits hidden = hotkeys.held();
    hidden.set(rules.menu_key());
    keyboard.filter(state, capture, hidden, hotkeys.bare(), kStart);
    return (state[key] & 0x80u) != 0;
  }
  // The same, with the keys a page key let through shown (D306), as the host passes them.
  bool game_reads_passing(Key key) {
    std::uint8_t state[256] = {};
    state[key] = 0x80;
    KeyBits hidden = hotkeys.held();
    hidden.set(rules.menu_key());
    keyboard.filter(state, capture, hidden, hotkeys.bare(), kStart, hotkeys.passing());
    return (state[key] & 0x80u) != 0;
  }
  // DirectInput's read with every key up.
  void game_reads_none() {
    std::uint8_t state[256] = {};
    KeyBits hidden = hotkeys.held();
    hidden.set(rules.menu_key());
    keyboard.filter(state, capture, hidden, hotkeys.bare(), kStart);
  }
};

}  // namespace

TEST_CASE("a hotkey is bound, unbound when its default is taken, and refused for a reserved key") {
  Hotkeys hotkeys;
  std::uint32_t id = 0;
  CHECK(hotkeys.add(1, "debug-view", kF11, 0, kF5, id) == Added::bound);
  CHECK(id != 0);
  std::uint32_t other = 0;
  CHECK(hotkeys.add(2, "other-view", kF11, 0, kF5, other) == Added::unbound);  // taken by mod 1
  CHECK(other != 0);
  CHECK(other != id);
  CHECK(hotkeys.add(2, "with-ctrl", kF11, kModCtrl, kF5, other) == Added::bound);  // other modifiers: free
  CHECK(hotkeys.add(2, "menu", kF5, kModShift, kF5, other) == Added::unbound);     // the menu key is the host's
  CHECK(hotkeys.add(2, "none", kNoKey, 0, kF5, other) == Added::unbound);          // no default
  CHECK(hotkeys.add(2, "escape", kEscape, 0, kF5, other) == Added::invalid);
  CHECK(hotkeys.add(2, "ctrl", kLeftCtrl, 0, kF5, other) == Added::invalid);
  CHECK(hotkeys.add(2, "alt-f4", kF4, kModAlt, kF5, other) == Added::invalid);
  CHECK(hotkeys.add(2, "f4", kF4, 0, kF5, other) == Added::bound);
  CHECK(hotkeys.add(2, "bad-mods", kA, 8, kF5, other) == Added::invalid);
  CHECK(hotkeys.add(1, "debug-view", kA, 0, kF5, other) == Added::invalid);  // the mod's own action again
  CHECK(hotkeys.add(1, "", kA, 0, kF5, other) == Added::invalid);
  CHECK(hotkeys.match(kF11, 0) == id);
  CHECK(hotkeys.match(kF11, kModShift) == 0);
  CHECK(hotkeys.match(kF5, kModShift) == 0);
  CHECK(hotkeys.bare().test(kF11));
  CHECK(hotkeys.bare().test(kF4));
  CHECK_FALSE(hotkeys.bare().test(kF5));
  CHECK(hotkeys.bound_keys().test(kF11));
  CHECK(hotkeys.bound_keys().test(kF4));
  CHECK_FALSE(hotkeys.bound_keys().test(kF5));  // unbound
  CHECK_FALSE(hotkeys.bound_keys().test(kA));
}

TEST_CASE("a mod's hotkeys are bounded, and the session's") {
  Hotkeys hotkeys;
  std::uint32_t id = 0;
  char action[] = "action-0";
  for (std::uint32_t i = 0; i < kHotkeysPerMod; ++i) {
    action[7] = static_cast<char>('0' + i);
    CHECK(hotkeys.add(1, action, kNoKey, 0, kF5, id) == Added::unbound);
  }
  CHECK(hotkeys.add(1, "one-more", kNoKey, 0, kF5, id) == Added::full);
  for (std::uint16_t owner = 2; owner <= kMaxHotkeys / kHotkeysPerMod; ++owner) {
    for (std::uint32_t i = 0; i < kHotkeysPerMod; ++i) {
      action[7] = static_cast<char>('0' + i);
      CHECK(hotkeys.add(owner, action, kNoKey, 0, kF5, id) == Added::unbound);
    }
  }
  CHECK(hotkeys.count() == kMaxHotkeys);
  CHECK(hotkeys.add(99, "late", kNoKey, 0, kF5, id) == Added::full);
  hotkeys.remove_owner(1);
  CHECK(hotkeys.count() == kMaxHotkeys - kHotkeysPerMod);
  CHECK(hotkeys.add(99, "late", kNoKey, 0, kF5, id) == Added::unbound);
}

TEST_CASE("presses are counted for their hotkey and taken by its mod alone") {
  Hotkeys hotkeys;
  std::uint32_t f11 = 0;
  std::uint32_t k = 0;
  REQUIRE(hotkeys.add(1, "debug-view", kF11, 0, kF5, f11) == Added::bound);
  REQUIRE(hotkeys.add(2, "chat", kK, kModCtrl, kF5, k) == Added::bound);
  Press press;
  CHECK_FALSE(hotkeys.take(1, press));
  CHECK(hotkeys.pressed(f11));
  CHECK(hotkeys.pressed(f11));
  CHECK(hotkeys.pressed(k));
  CHECK_FALSE(hotkeys.take(3, press));
  REQUIRE(hotkeys.take(1, press));
  CHECK(press.id == f11);
  CHECK(press.count == 2);
  CHECK_FALSE(hotkeys.take(1, press));
  REQUIRE(hotkeys.take(2, press));
  CHECK(press.id == k);
  CHECK(press.count == 1);
  CHECK_FALSE(hotkeys.pressed(0));
  CHECK_FALSE(hotkeys.pressed(0xFFFFu));
}

TEST_CASE("what pressed a hotkey is taken with its presses: its key, its chord or both (D243)") {
  Hotkeys hotkeys;
  std::uint32_t talk = 0;
  REQUIRE(hotkeys.add(1, "talk", kK, 0, kF5, talk) == Added::bound);
  Press press;
  CHECK(hotkeys.pressed(talk));  // by its key, as the window filter counts it
  REQUIRE(hotkeys.take(1, press));
  CHECK(press.count == 1);
  CHECK(press.by == kByKey);
  CHECK(hotkeys.pressed(talk, kByChord));
  REQUIRE(hotkeys.take(1, press));
  CHECK(press.by == kByChord);
  CHECK(hotkeys.pressed(talk, kByChord));
  CHECK(hotkeys.pressed(talk, kByKey));
  REQUIRE(hotkeys.take(1, press));
  CHECK(press.count == 2);
  CHECK(press.by == (kByKey | kByChord));
  CHECK_FALSE(hotkeys.take(1, press));  // taken with the presses: nothing left to say for the next
  CHECK(hotkeys.pressed(talk));
  REQUIRE(hotkeys.take(1, press));
  CHECK(press.by == kByKey);
  // The rebinding of its key keeps the press waiting and what made it.
  CHECK(hotkeys.pressed(talk, kByChord));
  Taken other;
  CHECK(hotkeys.rebind_key(talk, kF11, 0, kF5, false, other) == Rebound::done);
  REQUIRE(hotkeys.take(1, press));
  CHECK(press.count == 1);
  CHECK(press.by == kByChord);
}

TEST_CASE("a hotkey removed, or its slot given to another, counts no press of the old one") {
  Hotkeys hotkeys;
  std::uint32_t old_id = 0;
  REQUIRE(hotkeys.add(1, "debug-view", kF11, 0, kF5, old_id) == Added::bound);
  hotkeys.remove_owner(1);
  CHECK_FALSE(hotkeys.pressed(old_id));
  CHECK(hotkeys.match(kF11, 0) == 0);
  CHECK_FALSE(hotkeys.bare().test(kF11));
  std::uint32_t new_id = 0;
  REQUIRE(hotkeys.add(2, "debug-view", kF11, 0, kF5, new_id) == Added::bound);
  CHECK(new_id != old_id);
  CHECK_FALSE(hotkeys.pressed(old_id));
  Press press;
  CHECK_FALSE(hotkeys.take(2, press));
}

TEST_CASE("a hotkey's press fires it once and never reaches the game, its repeats, characters and release neither") {
  World world;
  std::uint32_t id = 0;
  REQUIRE(world.hotkeys.add(1, "debug-view", kF11, 0, kF5, id) == Added::bound);
  Decision decision = world.press(kF11, kVkF11);
  CHECK(decision.route == Route::consume);
  CHECK(decision.hotkey == id);
  CHECK_FALSE(decision.to_holder);
  decision = world.press(kF11, kVkF11, 0, true);
  CHECK(decision.route == Route::consume);
  CHECK(decision.hotkey == 0);
  CHECK(world.rules.character(kF11).route == Route::consume);
  CHECK_FALSE(world.game_reads(kF11));
  CHECK(world.release(kF11, kVkF11).route == Route::consume);
  CHECK_FALSE(world.game_reads(kF11));  // a bare key stays hidden while bound
  Press press;
  REQUIRE(world.hotkeys.take(1, press));
  CHECK(press.count == 1);
  // With other modifiers a bare-bound key fires nothing and is still not the game's.
  decision = world.press(kF11, kVkF11, kModShift);
  CHECK(decision.route == Route::consume);
  CHECK(decision.hotkey == 0);
  CHECK(world.release(kF11, kVkF11, kModShift).route == Route::consume);
  CHECK_FALSE(world.hotkeys.take(1, press));
}

TEST_CASE("a hotkey with modifiers takes its own press alone, and hides it from DirectInput until released") {
  World world;
  std::uint32_t id = 0;
  REQUIRE(world.hotkeys.add(1, "chat", kK, kModCtrl, kF5, id) == Added::bound);
  // K alone is the game's.
  CHECK(world.press(kK, kVkK).route == Route::game);
  CHECK(world.game_reads(kK));
  CHECK(world.release(kK, kVkK).route == Route::game);
  // Ctrl+K is the hotkey's, from its press to its release, whatever happens to Ctrl meanwhile.
  Decision decision = world.press(kK, kVkK, kModCtrl);
  CHECK(decision.route == Route::consume);
  CHECK(decision.hotkey == id);
  CHECK_FALSE(world.game_reads(kK));
  CHECK(world.press(kK, kVkK, 0, true).route == Route::consume);
  CHECK(world.rules.character(kK).route == Route::consume);
  CHECK(world.release(kK, kVkK).route == Route::consume);
  CHECK(world.game_reads(kK));
  CHECK_FALSE(world.rules.hotkey_down().test(kK));
}

TEST_CASE("a press the game saw begin reaches it to its release, though a hotkey binds its key meanwhile") {
  World world;
  CHECK(world.press(kF11, kVkF11).route == Route::game);
  std::uint32_t id = 0;
  REQUIRE(world.hotkeys.add(1, "debug-view", kF11, 0, kF5, id) == Added::bound);
  CHECK(world.press(kF11, kVkF11, 0, true).route == Route::game);
  CHECK(world.release(kF11, kVkF11).route == Route::game);
  const Decision decision = world.press(kF11, kVkF11);  // the next press is the hotkey's
  CHECK(decision.route == Route::consume);
  CHECK(decision.hotkey == id);
}

TEST_CASE("hotkeys stand aside while a holder has input") {
  World world;
  std::uint32_t id = 0;
  REQUIRE(world.hotkeys.add(1, "debug-view", kF11, 0, kF5, id) == Added::bound);
  REQUIRE(world.capture.request(2, Kind::panel, want_all, kReady, kStart).answer == Answer::granted);
  Decision decision = world.press(kF11, kVkF11);
  CHECK(decision.hotkey == 0);
  CHECK(decision.route == Route::consume);
  CHECK(decision.to_holder);  // a holder that takes the keyboard gets it as any key
  CHECK(world.release(kF11, kVkF11).route == Route::consume);
  world.capture.close(Closed::released, kStart);
  // A holder that takes the mouse and the pad: the key fires nothing, and is still not the game's. So does a modal's.
  REQUIRE(world.capture.request(2, Kind::panel, want_mouse | want_pad, kReady, kStart).answer == Answer::granted);
  decision = world.press(kF11, kVkF11);
  CHECK(decision.hotkey == 0);
  CHECK(decision.route == Route::consume);
  CHECK_FALSE(decision.to_holder);
  CHECK(world.release(kF11, kVkF11).route == Route::consume);
  Press press;
  CHECK_FALSE(world.hotkeys.take(1, press));
  world.capture.close(Closed::released, kStart);
  REQUIRE(world.capture.request(2, Kind::modal, want_mouse, kReady, kStart).answer == Answer::granted);
  CHECK(world.press(kF11, kVkF11).hotkey == 0);
  CHECK(world.release(kF11, kVkF11).route == Route::consume);
  CHECK_FALSE(world.hotkeys.take(1, press));
}

TEST_CASE("under a panel with the mouse alone the keys are as with no holder: hotkeys, the game's, the menu's (D550)") {
  World world;
  std::uint32_t id = 0;
  REQUIRE(world.hotkeys.add(1, "chat", kF11, 0, kF5, id) == Added::bound);
  const Request held = world.capture.request(1, Kind::panel, want_mouse, kReady, kStart);
  REQUIRE(held.answer == Answer::granted);
  CHECK(held.holder.mouse_alone());
  Decision decision = world.press(kF11, kVkF11);
  CHECK(decision.hotkey == id);
  CHECK(decision.route == Route::consume);
  Press press;
  REQUIRE(world.hotkeys.take(1, press));
  CHECK(press.count == 1);
  // The chat box it opened has the keyboard now: the key that opened it is none of its, until pressed anew.
  REQUIRE(world.capture.set_wants(1, want_all, kStart + 5).holds());
  CHECK(world.release(kF11, kVkF11).route == Route::consume);
  CHECK(world.press(kF11, kVkF11).to_holder);
  CHECK(world.release(kF11, kVkF11).to_holder);
  CHECK_FALSE(world.hotkeys.take(1, press));
  REQUIRE(world.capture.set_wants(1, want_mouse, kStart + 9).holds());
  CHECK(world.press(kG, kVkG).route == Route::game);
  CHECK(world.release(kG, kVkG).route == Route::game);
  decision = world.press(kF5, 0x74  /* F5 */);
  CHECK(decision.menu == MenuKey::open_menu);  // at once, and with no word about who has the controls
  CHECK(decision.route == Route::consume);
  CHECK_FALSE(decision.closed.holds());
  CHECK(world.capture.holder().mouse_alone());  // until the menu takes over
}

TEST_CASE("a hotkey's press that a holder's grant interrupts stays the hotkey's to its release") {
  World world;
  std::uint32_t id = 0;
  REQUIRE(world.hotkeys.add(1, "chat", kK, kModCtrl, kF5, id) == Added::bound);
  REQUIRE(world.press(kK, kVkK, kModCtrl).hotkey == id);
  REQUIRE(world.capture.request(2, Kind::panel, want_all, kReady, kStart).answer == Answer::granted);
  const Decision decision = world.release(kK, kVkK);
  CHECK(decision.route == Route::consume);
  CHECK_FALSE(decision.to_holder);
}

TEST_CASE("focus loss forgets a hotkey's press") {
  World world;
  std::uint32_t id = 0;
  REQUIRE(world.hotkeys.add(1, "chat", kK, kModCtrl, kF5, id) == Added::bound);
  REQUIRE(world.press(kK, kVkK, kModCtrl).hotkey == id);
  CHECK(world.hotkeys.held().test(kK));
  world.rules.focus_lost(kStart);
  CHECK_FALSE(world.hotkeys.held().test(kK));
  CHECK(world.press(kK, kVkK).route == Route::game);
}

TEST_CASE("with no hotkey table, keys route as before") {
  Capture capture;
  KeyboardLedger keyboard;
  MouseLedger mouse;
  MessageRules rules{capture, keyboard, mouse};
  CHECK(rules.key(kF11, kVkF11, true, false, false, kStart, 0).route == Route::game);
  CHECK(rules.key(kA, kVkA, true, false, false, kStart, kModCtrl).route == Route::game);
}

TEST_CASE("presses counted on one thread while another adds, removes and takes are never lost or misplaced") {
  Hotkeys hotkeys;
  std::uint32_t id = 0;
  REQUIRE(hotkeys.add(1, "debug-view", kF11, 0, kF5, id) == Added::bound);
  constexpr int kPresses = 20000;
  std::atomic<bool> done{false};
  std::thread window([&] {
    for (int i = 0; i < kPresses; ++i) {
      const std::uint32_t matched = hotkeys.match(kF11, 0);
      CHECK(matched == id);
      hotkeys.pressed(matched);
    }
    done.store(true);
  });
  std::uint64_t taken = 0;
  std::uint32_t churn = 0;
  Press press;
  while (!done.load()) {
    if (hotkeys.take(1, press)) {
      CHECK(press.id == id);
      taken += press.count;
    }
    // Another mod's hotkeys come and go meanwhile.
    std::uint32_t other = 0;
    hotkeys.add(2, "other", static_cast<Key>(0x10 + (churn++ % 8)), 0, kF5, other);
    hotkeys.remove_owner(2);
  }
  window.join();
  while (hotkeys.take(1, press)) {
    taken += press.count;
  }
  CHECK(taken == kPresses);
}

TEST_CASE("the Hotkeys page's list: each hotkey's mod, name, defaults and which of them are bound (D206)") {
  Hotkeys hotkeys;
  std::uint32_t f11 = 0;
  std::uint32_t taken = 0;
  std::uint32_t talk = 0;
  Binding binding;
  REQUIRE(hotkeys.add(1, "debug-view", kF11, 0, 0, kF5, f11, &binding, "Debug view") == Added::bound);
  REQUIRE(hotkeys.add(2, "debug", kF11, 0, 0, kF5, taken, &binding, "Debug") == Added::unbound);
  const std::uint32_t chord = 0x0020u | (0x0001u << 16);
  REQUIRE(hotkeys.add(2, "talk", kNoKey, 0, chord, kF5, talk, &binding, "Talk") == Added::bound);
  Listed listed[kMaxHotkeys];
  REQUIRE(hotkeys.list(listed, kMaxHotkeys) == 3);
  CHECK(listed[0].id == f11);
  CHECK(listed[0].owner == 1);
  CHECK(listed[0].name() == "Debug view");
  CHECK(listed[0].action() == "debug-view");
  CHECK(listed[0].key == kF11);
  CHECK(listed[0].key_bound);
  CHECK(listed[1].name() == "Debug");
  CHECK_FALSE(listed[1].key_bound);
  CHECK(listed[2].chord == chord);
  CHECK(listed[2].chord_bound);
  CHECK(listed[2].key == kNoKey);
  CHECK(hotkeys.list(listed, 1) == 1);  // at most its capacity
  hotkeys.remove_owner(2);
  REQUIRE(hotkeys.list(listed, kMaxHotkeys) == 1);
  CHECK(listed[0].name() == "Debug view");
  std::uint32_t again = 0;
  REQUIRE(hotkeys.add(3, "again", kK, 0, 0, kF5, again, &binding, "") == Added::bound);
  REQUIRE(hotkeys.list(listed, kMaxHotkeys) == 2);
  CHECK(listed[1].name().empty());  // a freed slot keeps no name of its last hotkey's
}

TEST_CASE("keys' names: one per key, as the settings' key names allow, and modifiers before them (D206)") {
  CHECK(key_name(kF5) == "F5");
  CHECK(key_name(kF11) == "F11");
  CHECK(key_name(kA) == "A");
  CHECK(key_name(0x02) == "1");
  CHECK(key_name(0xC9) == "PageUp");
  for (unsigned code = 0; code < 256; ++code) {
    CHECK(key_name(static_cast<Key>(code)).size() <= 20);  // a notice's room for {menu_key} counts on it (D393)
  }
  CHECK(key_name(0x9C) == "NumpadEnter");
  CHECK(key_name(0xD3) == "Delete");
  CHECK(key_name(kNoKey).empty());
  CHECK(key_name(0xFF).empty());
  CHECK(key_text(kK, kModCtrl) == "Ctrl+K");
  CHECK(key_text(kK, kModCtrl | kModShift | kModAlt) == "Ctrl+Shift+Alt+K");
  std::vector<std::string_view> seen;
  for (int code = 0; code < 256; ++code) {
    const std::string_view name = key_name(static_cast<Key>(code));
    if (name.empty()) {
      continue;
    }
    CHECK(name.size() <= 12);
    for (const char c : name) {
      CHECK(((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')));
    }
    CHECK(std::find(seen.begin(), seen.end(), name) == seen.end());
    seen.push_back(name);
  }
  CHECK(seen.size() >= 100);
}

TEST_CASE("a key's name read back, with its modifiers; anything else is not a key (D208)") {
  Key key = 0;
  std::uint8_t modifiers = 0;
  CHECK(key_from_text("Ctrl+Shift+K", key, modifiers));
  CHECK(key == kK);
  CHECK(modifiers == (kModCtrl | kModShift));
  CHECK(key_from_text("F11", key, modifiers));
  CHECK(key == kF11);
  CHECK(modifiers == 0);
  CHECK(key_from_text("", key, modifiers));
  CHECK(key == kNoKey);
  CHECK_FALSE(key_from_text("Ctrl+", key, modifiers));
  CHECK_FALSE(key_from_text("Hyper+K", key, modifiers));
  CHECK_FALSE(key_from_text("k", key, modifiers));
  for (int code = 1; code < 256; ++code) {
    if (!key_name(static_cast<Key>(code)).empty()) {
      CHECK(key_from_text(key_text(static_cast<Key>(code), kModAlt), key, modifiers));
      CHECK(key == code);
    }
  }
}

TEST_CASE("the player rebinds a hotkey: a taken key is named and changes nothing, unless moved (G37, D208)") {
  Hotkeys hotkeys;
  std::uint32_t f11 = 0;
  std::uint32_t k = 0;
  Binding binding;
  REQUIRE(hotkeys.add(1, "debug-view", kF11, 0, 0, kF5, f11, &binding, "Debug view") == Added::bound);
  REQUIRE(hotkeys.add(2, "chat", kK, kModCtrl, 0, kF5, k, &binding, "Chat") == Added::bound);
  Taken other;
  CHECK(hotkeys.rebind_key(k, kF11, 0, kF5, false, other) == Rebound::taken);
  CHECK(other.id == f11);
  CHECK(hotkeys.match(kF11, 0) == f11);  // nothing changed
  CHECK(hotkeys.match(kK, kModCtrl) == k);
  CHECK(hotkeys.rebind_key(k, kF5, 0, kF5, true, other) == Rebound::taken);  // never the menu's key
  CHECK(other.menu);
  CHECK(hotkeys.rebind_key(k, kEscape, 0, kF5, true, other) == Rebound::invalid);
  CHECK(hotkeys.rebind_key(k, kF11, 0, kF5, true, other) == Rebound::done);  // moved
  CHECK(other.id == f11);
  CHECK(hotkeys.match(kF11, 0) == k);
  CHECK(hotkeys.match(kK, kModCtrl) == 0);
  CHECK(hotkeys.bare().test(kF11));
  Listed lost;
  REQUIRE(hotkeys.find(f11, lost));
  CHECK(lost.key == kNoKey);  // the other lost its key altogether, kept so across sessions by the host
  CHECK_FALSE(lost.key_bound);
  CHECK(lost.defaults.key == kF11);
  std::uint32_t changed = 0;
  CHECK(hotkeys.take_changed(1, changed));
  CHECK(changed == f11);
  CHECK_FALSE(hotkeys.take_changed(1, changed));
  CHECK(hotkeys.take_changed(2, changed));
  CHECK(changed == k);
  // A reset gives a default back only where it is free.
  CHECK(hotkeys.reset(f11, kF5) == Rebound::done);
  REQUIRE(hotkeys.find(f11, lost));
  CHECK(lost.key == kF11);
  CHECK_FALSE(lost.key_bound);  // the second hotkey has F11 now
  CHECK(hotkeys.reset(k, kF5) == Rebound::done);
  CHECK(hotkeys.match(kK, kModCtrl) == k);
  CHECK(hotkeys.reset(f11, kF5) == Rebound::done);
  CHECK(hotkeys.match(kF11, 0) == f11);
  // No key at all, and a press of the old one fires nothing.
  CHECK(hotkeys.rebind_key(f11, kNoKey, kModCtrl, kF5, false, other) == Rebound::done);
  CHECK(hotkeys.match(kF11, 0) == 0);
  CHECK_FALSE(hotkeys.bare().test(kF11));
  hotkeys.remove(f11);
  CHECK(hotkeys.rebind_key(f11, kA, 0, kF5, false, other) == Rebound::gone);
}

TEST_CASE("a chord rebound and moved; the menu's key moved unbinds the hotkey on it (G37, D208)") {
  Hotkeys hotkeys;
  constexpr std::uint32_t kChord = 0x0020u | (0x0001u << 16);
  constexpr std::uint32_t kOther = 0x1000u | (0x0002u << 16);
  std::uint32_t talk = 0;
  std::uint32_t wave = 0;
  Binding binding;
  REQUIRE(hotkeys.add(1, "talk", kNoKey, 0, kChord, kF5, talk, &binding, "Talk") == Added::bound);
  REQUIRE(hotkeys.add(2, "wave", kA, 0, kOther, kF5, wave, &binding, "Wave") == Added::bound);
  Taken other;
  CHECK(hotkeys.rebind_chord(wave, kChord, false, other) == Rebound::taken);
  CHECK(other.id == talk);
  CHECK(hotkeys.rebind_chord(wave, 0x0003u, false, other) == Rebound::invalid);
  CHECK(hotkeys.rebind_chord(wave, kChord, true, other) == Rebound::done);
  CHECK(hotkeys.match_chord(0x0001, 0x0020) == wave);
  CHECK(hotkeys.match_chord(0x0002, 0x1000) == 0);
  Listed talk_now;
  REQUIRE(hotkeys.find(talk, talk_now));
  CHECK(talk_now.chord == 0);
  std::uint32_t lost[4] = {};
  CHECK(hotkeys.menu_key_moved(kA, lost, 4) == 1);  // the menu's key is A now: Wave's A goes
  CHECK(lost[0] == wave);
  CHECK(hotkeys.match(kA, 0) == 0);
  CHECK(hotkeys.match_chord(0x0001, 0x0020) == wave);  // its chord stays
}

TEST_CASE("a hotkey registered with the player's binding takes it, and keeps its mod's defaults for a reset (D208)") {
  Hotkeys hotkeys;
  std::uint32_t id = 0;
  Binding binding;
  const Chosen chosen{kK, kModAlt, 0};
  REQUIRE(hotkeys.add(1, "debug-view", kF11, 0, 0x0020u | (0x0001u << 16), kF5, id, &binding, "Debug view", &chosen) ==
          Added::bound);
  CHECK(hotkeys.match(kK, kModAlt) == id);
  CHECK(hotkeys.match(kF11, 0) == 0);
  CHECK(hotkeys.chord_keys() == 0);  // the player left it no chord
  const Chosen reserved{kEscape, 0, 0};
  std::uint32_t second = 0;
  REQUIRE(hotkeys.add(2, "other", kA, 0, 0, kF5, second, &binding, "Other", &reserved) == Added::bound);
  CHECK(hotkeys.match(kA, 0) == second);  // a kept binding no longer valid: the defaults
  CHECK(hotkeys.reset(id, kF5) == Rebound::done);
  CHECK(hotkeys.match(kF11, 0) == id);
  CHECK(hotkeys.chord_keys() == 0x0020);
}

TEST_CASE("the player's bindings kept: by mod and action, replaced, forgotten, bounded (D208)") {
  KeptBindings kept;
  CHECK(kept.revision() == 0);
  CHECK(kept.keep("eldennet", "talk", Chosen{kK, 0, 0}));
  const std::uint64_t after_one = kept.revision();
  CHECK(after_one > 0);
  CHECK(kept.keep("eldennet", "talk", Chosen{kK, 0, 0}));
  CHECK(kept.revision() == after_one);  // nothing changed: nothing to write again
  CHECK(kept.keep("eldennet", "talk", Chosen{kA, kModCtrl, 0x0020u | (0x0001u << 16)}));
  CHECK(kept.revision() > after_one);
  Chosen got;
  REQUIRE(kept.find("eldennet", "talk", got));
  CHECK(got.key == kA);
  CHECK(got.modifiers == kModCtrl);
  CHECK(got.chord == (0x0020u | (0x0001u << 16)));
  CHECK_FALSE(kept.find("eldennet", "debug", got));
  CHECK_FALSE(kept.keep("", "talk", got));
  CHECK_FALSE(kept.keep(std::string(33, 'a'), "talk", got));
  kept.forget("eldennet", "talk");
  CHECK_FALSE(kept.find("eldennet", "talk", got));
  for (std::size_t i = 0; i < kKeptBindings; ++i) {
    CHECK(kept.keep("mod-" + std::to_string(i), "a", Chosen{}));
  }
  CHECK_FALSE(kept.keep("one-more", "a", Chosen{}));
  KeptBindings::Entry all[kKeptBindings];
  CHECK(kept.all(all, kKeptBindings) == kKeptBindings);
  kept.forget_all();
  CHECK(kept.all(all, kKeptBindings) == 0);
}

TEST_CASE("a hotkey's owner without the lock, and the owners with a change waiting, for their wait handles (D212)") {
  Hotkeys hotkeys;
  std::uint32_t a = 0;
  std::uint32_t b = 0;
  Binding binding;
  REQUIRE(hotkeys.add(3, "one", kF11, 0, 0, kF5, a, &binding, "One") == Added::bound);
  REQUIRE(hotkeys.add(7, "two", kK, 0, 0, kF5, b, &binding, "Two") == Added::bound);
  CHECK(hotkeys.owner_of(a) == 3);
  CHECK(hotkeys.owner_of(b) == 7);
  CHECK(hotkeys.owner_of(0) == 0);
  CHECK(hotkeys.changed_owners() == 0);
  Taken other;
  REQUIRE(hotkeys.rebind_key(a, kK, 0, kF5, true, other) == Rebound::done);  // moved from 7's
  CHECK(hotkeys.changed_owners() == ((std::uint64_t{1} << 3) | (std::uint64_t{1} << 7)));
  std::uint32_t id = 0;
  CHECK(hotkeys.take_changed(3, id));
  CHECK(hotkeys.changed_owners() == (std::uint64_t{1} << 7));
  hotkeys.remove(b);
  CHECK(hotkeys.owner_of(b) == 0);
  CHECK(hotkeys.changed_owners() == 0);
}

TEST_CASE("a hotkey its mod pauses neither fires nor keeps its key or chord; resumed, it does again (D280)") {
  World world;
  std::uint32_t id = 0;
  std::uint32_t other = 0;
  Binding binding;
  REQUIRE(world.hotkeys.add(1, "debug-view", kF11, 0, 0x00010020u, kF5, id, &binding, "Debug view") == Added::bound);
  REQUIRE(world.hotkeys.add(2, "chat", kK, kModCtrl, kF5, other) == Added::bound);
  CHECK_FALSE(world.hotkeys.set_enabled(2, id, false));  // another mod's
  CHECK_FALSE(world.hotkeys.set_enabled(1, 0, false));
  CHECK_FALSE(world.hotkeys.set_enabled(1, id + 1, false));
  REQUIRE(world.hotkeys.set_enabled(1, id, false));
  CHECK(world.hotkeys.set_enabled(1, id, false));  // so already: taken
  CHECK_FALSE(world.hotkeys.bare().test(kF11));
  CHECK_FALSE(world.hotkeys.bound_keys().test(kF11));
  CHECK(world.hotkeys.bound_keys().test(kK));
  CHECK(world.hotkeys.chord_keys() == 0);
  CHECK(world.hotkeys.match(kF11, 0) == 0);
  CHECK(world.hotkeys.match_chord(0x0001, 0x0020) == 0);
  CHECK_FALSE(world.hotkeys.pressed(id, kByChord));  // a chord held back meanwhile is no press of it
  Listed listed;
  REQUIRE(world.hotkeys.find(id, listed));
  CHECK(listed.paused);
  CHECK(listed.key_bound);  // its binding stays, held against others
  std::uint32_t late = 0;
  CHECK(world.hotkeys.add(2, "late", kF11, 0, kF5, late) == Added::unbound);
  // F11 is the game's: its press, its repeats, its character and its release; nothing counted.
  Decision decision = world.press(kF11, kVkF11);
  CHECK(decision.route == Route::game);
  CHECK(decision.hotkey == 0);
  CHECK(world.game_reads(kF11));
  CHECK(world.rules.character(kF11).route == Route::game);
  CHECK(world.release(kF11, kVkF11).route == Route::game);
  world.game_reads_none();
  Press press;
  CHECK_FALSE(world.hotkeys.take(1, press));
  // Resumed: the next press is the hotkey's, as before.
  REQUIRE(world.hotkeys.set_enabled(1, id, true));
  CHECK(world.hotkeys.bare().test(kF11));
  CHECK(world.hotkeys.chord_keys() == 0x0020);
  REQUIRE(world.hotkeys.find(id, listed));
  CHECK_FALSE(listed.paused);
  decision = world.press(kF11, kVkF11);
  CHECK(decision.route == Route::consume);
  CHECK(decision.hotkey == id);
  CHECK_FALSE(world.game_reads(kF11));
  CHECK(world.release(kF11, kVkF11).route == Route::consume);
  REQUIRE(world.hotkeys.take(1, press));
  CHECK(press.count == 1);
}

TEST_CASE("a press under way when its hotkey is paused or resumed stays whole on the side that saw it begin (D280)") {
  World world;
  std::uint32_t id = 0;
  REQUIRE(world.hotkeys.add(1, "debug-view", kF11, 0, kF5, id) == Added::bound);
  // The hotkey's press, paused while held: its repeats and release stay the hotkey's, hidden from the game, and the
  // press counted stays to be taken.
  Decision decision = world.press(kF11, kVkF11);
  REQUIRE(decision.hotkey == id);
  REQUIRE(world.hotkeys.set_enabled(1, id, false));
  CHECK(world.press(kF11, kVkF11, 0, true).route == Route::consume);
  CHECK(world.rules.character(kF11).route == Route::consume);
  CHECK_FALSE(world.game_reads(kF11));
  CHECK(world.release(kF11, kVkF11).route == Route::consume);
  world.game_reads_none();
  Press press;
  REQUIRE(world.hotkeys.take(1, press));
  CHECK(press.count == 1);
  // The game's press, resumed while held: the game keeps it to its release, in DirectInput and in messages, and it
  // fires nothing.
  decision = world.press(kF11, kVkF11);
  CHECK(decision.route == Route::game);
  CHECK(world.game_reads(kF11));
  REQUIRE(world.hotkeys.set_enabled(1, id, true));
  CHECK(world.game_reads(kF11));
  decision = world.press(kF11, kVkF11, 0, true);
  CHECK(decision.route == Route::game);
  CHECK(decision.hotkey == 0);
  CHECK(world.rules.character(kF11).route == Route::game);
  CHECK(world.game_reads(kF11));
  CHECK(world.release(kF11, kVkF11).route == Route::game);
  world.game_reads_none();
  CHECK_FALSE(world.hotkeys.take(1, press));
  // Released and pressed again: the hotkey's, hidden from the game.
  decision = world.press(kF11, kVkF11);
  CHECK(decision.route == Route::consume);
  CHECK(decision.hotkey == id);
  CHECK_FALSE(world.game_reads(kF11));
  world.release(kF11, kVkF11);
}

TEST_CASE("a slot a paused hotkey left starts live for the next one (D280)") {
  Hotkeys hotkeys;
  std::uint32_t id = 0;
  REQUIRE(hotkeys.add(1, "debug-view", kF11, 0, kF5, id) == Added::bound);
  REQUIRE(hotkeys.set_enabled(1, id, false));
  hotkeys.remove(id);
  CHECK_FALSE(hotkeys.set_enabled(1, id, true));  // gone
  std::uint32_t next = 0;
  REQUIRE(hotkeys.add(3, "map", kF11, 0, kF5, next) == Added::bound);
  CHECK(next != id);
  CHECK(hotkeys.match(kF11, 0) == next);
  CHECK(hotkeys.bare().test(kF11));
  hotkeys.remove_owner(3);
  REQUIRE(hotkeys.add(1, "debug-view", kF11, 0, kF5, id) == Added::bound);
  REQUIRE(hotkeys.set_enabled(1, id, false));
  hotkeys.remove_owner(1);  // the mod went: its paused hotkey with it
  CHECK(hotkeys.count() == 0);
  CHECK_FALSE(hotkeys.bare().test(kF11));
}

TEST_CASE("a page key: unarmed its key is the game's; armed its press is masked with no event to its mod (D306)") {
  World world;
  std::uint32_t id = 0;
  REQUIRE(world.hotkeys.add(1, "map", kG, 0, kF5, id) == Added::bound);
  CHECK_FALSE(world.hotkeys.page_key(id));
  CHECK_FALSE(world.hotkeys.set_page(2, id));  // another mod's
  REQUIRE(world.hotkeys.set_page(1, id));
  CHECK(world.hotkeys.page_key(id));
  // Unarmed (its page not there yet): matched by nothing, kept from nothing.
  CHECK(world.press(kG, kVkG).route == Route::game);
  CHECK(world.game_reads_passing(kG));
  CHECK(world.release(kG, kVkG).route == Route::game);
  // Armed: its press opens its page, masked to its release, and its mod hears nothing of it.
  world.hotkeys.set_armed(id, true);
  Decision decision = world.press(kG, kVkG);
  CHECK(decision.route == Route::consume);
  CHECK(decision.page_key == id);
  CHECK(decision.hotkey == 0);
  CHECK_FALSE(world.game_reads_passing(kG));
  CHECK(world.press(kG, kVkG, 0, true).route == Route::consume);
  CHECK(world.release(kG, kVkG).route == Route::consume);
  Press press;
  CHECK_FALSE(world.hotkeys.take(1, press));
  // The menu cannot open (danger, loading, a game menu): the host refuses it, and the press is the game's to its
  // release.
  decision = world.press(kG, kVkG);
  REQUIRE(decision.page_key == id);
  world.rules.refuse_page_key(kG);
  CHECK(world.game_reads_passing(kG));
  CHECK(world.press(kG, kVkG, 0, true).route == Route::game);
  CHECK(world.release(kG, kVkG).route == Route::game);
  CHECK_FALSE(world.hotkeys.passing().test(kG));
  world.game_reads_none();                    // DirectInput sees it released
  CHECK_FALSE(world.game_reads_passing(kG));  // bound with no modifier: hidden again from the next press
  // Paused by its mod, it is the game's, as any paused hotkey is.
  REQUIRE(world.hotkeys.set_enabled(1, id, false));
  CHECK(world.press(kG, kVkG).route == Route::game);
  CHECK(world.release(kG, kVkG).route == Route::game);
  REQUIRE(world.hotkeys.set_enabled(1, id, true));
  // Disarmed (its page gone), the same.
  world.hotkeys.set_armed(id, false);
  CHECK(world.press(kG, kVkG).route == Route::game);
  CHECK(world.release(kG, kVkG).route == Route::game);
}

TEST_CASE("a page key while the menu shows its page closes it, the press the game's; on another page, goes to it "
          "(G25 (a), D306)") {
  World world;
  std::uint32_t id = 0;
  REQUIRE(world.hotkeys.add(1, "map", kG, 0, kF5, id) == Added::bound);
  REQUIRE(world.hotkeys.set_page(1, id));
  world.hotkeys.set_armed(id, true);
  REQUIRE(world.capture.request(0, Kind::menu, want_all, kReady, kStart).answer == Answer::granted);
  // The menu on another page: the key takes it to its own, masked, the menu still open.
  world.rules.set_shown_page_key(0);
  Decision decision = world.press(kG, kVkG);
  CHECK(decision.route == Route::consume);
  CHECK(decision.page_key == id);
  CHECK_FALSE(decision.page_passed);
  CHECK(world.capture.holder().kind == Kind::menu);
  CHECK(world.release(kG, kVkG).route == Route::consume);
  // The menu on its page: pressed again, the menu closes by its one routine and the press is the game's (invariant 8's
  // one exception), never masked as a key held through a close would be.
  world.rules.set_shown_page_key(id);
  decision = world.press(kG, kVkG);
  CHECK(decision.route == Route::game);
  CHECK(decision.page_passed);
  CHECK(decision.page_key == 0);
  CHECK(decision.closed.kind == Kind::menu);
  CHECK_FALSE(world.capture.holder().holds());
  CHECK(world.capture.last_close().why == Closed::page_key);
  CHECK(world.game_reads_passing(kG));
  CHECK(world.press(kG, kVkG, 0, true).route == Route::game);
  CHECK(world.game_reads_passing(kG));
  CHECK(world.release(kG, kVkG).route == Route::game);
  CHECK_FALSE(world.hotkeys.passing().test(kG));
  // Any other key held through that close is masked as ever.
  REQUIRE(world.capture.request(0, Kind::menu, want_all, kReady, kStart).answer == Answer::granted);
  world.rules.set_shown_page_key(id);
  std::uint8_t state[256] = {};
  state[kA] = 0x80;
  state[kG] = 0x80;
  world.keyboard.filter(state, world.capture, world.hotkeys.held(), world.hotkeys.bare(), kStart);
  decision = world.press(kG, kVkG);
  REQUIRE(decision.page_passed);
  std::uint8_t after[256] = {};
  after[kA] = 0x80;
  after[kG] = 0x80;
  world.keyboard.filter(after, world.capture, world.hotkeys.held(), world.hotkeys.bare(), kStart,
                        world.hotkeys.passing());
  CHECK(after[kA] == 0);     // held through the close: masked until released (invariant 8)
  CHECK(after[kG] == 0x80);  // the page key's press: the game's
}

TEST_CASE("a page key typed into a window, a field or a key's capture is that one's, never the menu's (D378)") {
  World world;
  std::uint32_t id = 0;
  REQUIRE(world.hotkeys.add(1, "map", kG, 0, kF5, id) == Added::bound);
  REQUIRE(world.hotkeys.set_page(1, id));
  world.hotkeys.set_armed(id, true);
  REQUIRE(world.capture.request(0, Kind::menu, want_all, kReady, kStart).answer == Answer::granted);
  for (const std::uint32_t shown : {0u, id}) {  // the menu on another page, then on the key's own
    CAPTURE(shown);
    world.rules.set_shown_page_key(shown);
    const Decision down = world.rules.key(kG, kVkG, true, false, false, kStart, 0, true);
    CHECK(down.route == Route::consume);
    CHECK(down.to_holder);
    CHECK(down.page_key == 0);
    CHECK_FALSE(down.page_passed);
    CHECK(world.capture.holder().kind == Kind::menu);  // the desktop stays open
    CHECK_FALSE(world.game_reads_passing(kG));         // and the letter never reaches the game (invariant 8)
    const Decision up = world.rules.key(kG, kVkG, false, false, false, kStart, 0, true);
    CHECK(up.route == Route::consume);
    CHECK(up.to_holder);
  }
  // Typed into nothing, it is the menu's again.
  CHECK(world.press(kG, kVkG).page_passed);
}

TEST_CASE("a hotkey that opens a panel: its key types from its next press on") {
  // The press fires, its mod asks for input, and the key is still down for DirectInput's readers when the panel is
  // granted input. Its release ends the hotkey's press; the next press is the panel's.
  World world;
  std::uint32_t id = 0;
  REQUIRE(world.hotkeys.add(1, "talk", kG, 0, kF5, id) == Added::bound);
  CHECK(world.press(kG, kVkG).hotkey == id);
  CHECK_FALSE(world.game_reads(kG));  // hidden from the game, and down in the ledger's own view
  REQUIRE(world.capture.request(1, Kind::panel, want_all, kReady, kStart).answer == Answer::granted);
  SUBCASE("released once the panel holds input") {
    CHECK_FALSE(world.press(kG, kVkG, 0, true).to_holder);  // held a moment longer: no stray letter
    CHECK_FALSE(world.rules.character(kG).to_holder);
    CHECK(world.release(kG, kVkG).route == Route::consume);
  }
  SUBCASE("released as the first message after the grant") { CHECK(world.release(kG, kVkG).route == Route::consume); }
  SUBCASE("its release never arriving, as when another window takes it") {}
  world.game_reads_none();
  CHECK(world.press(kG, kVkG).to_holder);
  CHECK(world.rules.character(kG).to_holder);
}

TEST_CASE("a page key that opens the menu types from its next press on, into the search (D306, D513)") {
  World world;
  std::uint32_t id = 0;
  REQUIRE(world.hotkeys.add(1, "map", kG, 0, kF5, id) == Added::bound);
  REQUIRE(world.hotkeys.set_page(1, id));
  world.hotkeys.set_armed(id, true);
  CHECK(world.press(kG, kVkG).page_key == id);
  CHECK_FALSE(world.game_reads(kG));
  REQUIRE(world.capture.request(0, Kind::menu, want_all, kReady, kStart).answer == Answer::granted);
  CHECK_FALSE(world.rules.key(kG, kVkG, true, false, true, kStart, 0, true).to_holder);  // held a moment longer
  CHECK(world.rules.key(kG, kVkG, false, false, false, kStart, 0, true).route == Route::consume);
  world.game_reads_none();
  const Decision typed = world.rules.key(kG, kVkG, true, false, false, kStart, 0, true);
  CHECK(typed.to_holder);
  CHECK(world.rules.character(kG).to_holder);
}

TEST_CASE("a key released before a grant types, though the game's last read still shows it down (D515)") {
  // A quick tap: its release comes before the panel is granted input, and the mouse moves before the game reads the
  // keyboard again. The older read must not make the key the opening press, whose release will never come.
  World world;
  SUBCASE("the hotkey's own key") {
    std::uint32_t id = 0;
    REQUIRE(world.hotkeys.add(1, "talk", kG, 0, kF5, id) == Added::bound);
    CHECK(world.press(kG, kVkG).hotkey == id);
    CHECK_FALSE(world.game_reads(kG));
    CHECK(world.release(kG, kVkG).route == Route::consume);
  }
  SUBCASE("a key of the game's") {
    CHECK(world.press(kG, kVkG).route == Route::game);
    CHECK(world.game_reads(kG));
    CHECK(world.release(kG, kVkG).route == Route::game);
  }
  REQUIRE(world.capture.request(1, Kind::panel, want_all, kReady, kStart).answer == Answer::granted);
  (void)world.rules.mouse_motion();
  CHECK_FALSE(world.rules.holder_inert().test(kG));
  world.game_reads_none();
  CHECK(world.press(kG, kVkG).to_holder);
  CHECK(world.rules.character(kG).to_holder);
}

TEST_CASE("a read newer than a key's release counts again: the opening press is seen before its message (D515)") {
  // The key went up, and is pressed anew: DirectInput has it before its message comes. A mod that opens its panel by
  // that read is granted input, and the message that follows is the opening press, nothing of the panel's.
  World world;
  CHECK(world.press(kG, kVkG).route == Route::game);
  CHECK(world.release(kG, kVkG).route == Route::game);
  CHECK(world.game_reads(kG));
  REQUIRE(world.capture.request(1, Kind::panel, want_all, kReady, kStart).answer == Answer::granted);
  Decision decision = world.press(kG, kVkG);
  CHECK(decision.route == Route::consume);
  CHECK_FALSE(decision.to_holder);
  CHECK_FALSE(world.rules.character(kG).to_holder);
  (void)world.release(kG, kVkG);
  CHECK(world.press(kG, kVkG).to_holder);  // and the next one is the panel's
}

TEST_CASE("the same with the keyboard taken back, and with a mouse button (D515)") {
  World world;
  const auto reads_button = [&](std::uint8_t down) {
    MouseState state;
    state.button_count = 8;
    state.buttons[0] = down;
    world.mouse.filter(state, world.capture, kStart);
  };
  SUBCASE("a key released before the keyboard is taken back") {
    REQUIRE(world.capture.request(1, Kind::panel, want_mouse, kReady, kStart).answer == Answer::granted);
    CHECK(world.press(kG, kVkG).route == Route::game);
    CHECK(world.game_reads(kG));
    CHECK(world.release(kG, kVkG).route == Route::game);
    REQUIRE(world.capture.set_wants(1, want_keyboard | want_mouse, kStart + 20).holds());
    CHECK(world.press(kG, kVkG).to_holder);
  }
  SUBCASE("a click let go before a grant: the next one is the panel's") {
    CHECK(world.rules.mouse_button(0, true).route == Route::game);
    reads_button(0x80);
    CHECK(world.rules.mouse_button(0, false).route == Route::game);
    REQUIRE(world.capture.request(1, Kind::panel, want_all, kReady, kStart).answer == Answer::granted);
    (void)world.rules.mouse_motion();
    CHECK(world.rules.mouse_button(0, true).to_holder);
  }
  SUBCASE("a click let go before the mouse is taken back") {
    REQUIRE(world.capture.request(1, Kind::panel, want_keyboard, kReady, kStart).answer == Answer::granted);
    CHECK(world.rules.mouse_button(0, true).route == Route::game);
    reads_button(0x80);
    CHECK(world.rules.mouse_button(0, false).route == Route::game);
    REQUIRE(world.capture.set_wants(1, want_keyboard | want_mouse, kStart + 20).holds());
    CHECK(world.rules.mouse_button(0, true).to_holder);
  }
  SUBCASE("a button pressed anew, read before its message, is the opening press") {
    CHECK(world.rules.mouse_button(0, true).route == Route::game);
    CHECK(world.rules.mouse_button(0, false).route == Route::game);
    reads_button(0x80);
    REQUIRE(world.capture.request(1, Kind::panel, want_all, kReady, kStart).answer == Answer::granted);
    CHECK_FALSE(world.rules.mouse_button(0, true).to_holder);
    CHECK_FALSE(world.rules.mouse_button(0, false).to_holder);
    CHECK(world.rules.mouse_button(0, true).to_holder);
  }
}

TEST_CASE("a release told by a message counts for every device read before it, whichever is read next (D515, D558)") {
  // Two mice, or two keyboards: the one with the button is read, the button comes up by its message, and then the other
  // is read, before a panel is granted input. That later read says nothing of the first one's, whose last is older than
  // the release.
  World world;
  const int devices[2] = {};
  const auto read_mouse = [&](int device, bool left) {
    MouseState state;
    state.buttons[0] = left ? 0x80 : 0;
    world.mouse.filter(state, world.capture, kStart, &devices[device]);
  };
  const auto read_keyboard = [&](int device, bool g) {
    std::uint8_t state[256] = {};
    state[kG] = g ? 0x80 : 0;
    world.keyboard.filter(state, world.capture, KeyBits{}, KeyBits{}, kStart, KeyBits{}, &devices[device]);
  };
  read_mouse(1, false);
  read_keyboard(1, false);
  CHECK(world.rules.mouse_button(0, true).route == Route::game);
  CHECK(world.press(kG, kVkG).route == Route::game);
  read_mouse(0, true);
  read_keyboard(0, true);
  SUBCASE("come up before the other is read") {
    CHECK(world.rules.mouse_button(0, false).route == Route::game);
    CHECK(world.release(kG, kVkG).route == Route::game);
    read_mouse(1, false);
    read_keyboard(1, false);
    REQUIRE(world.capture.request(1, Kind::panel, want_all, kReady, kStart).answer == Answer::granted);
    (void)world.rules.mouse_motion();
    CHECK(world.rules.mouse_button(0, true).to_holder);
    CHECK(world.press(kG, kVkG).to_holder);
  }
  SUBCASE("pressed anew, and read on the first before the message") {
    CHECK(world.rules.mouse_button(0, false).route == Route::game);
    CHECK(world.release(kG, kVkG).route == Route::game);
    read_mouse(0, true);
    read_keyboard(0, true);
    read_mouse(1, false);
    read_keyboard(1, false);
    REQUIRE(world.capture.request(1, Kind::panel, want_all, kReady, kStart).answer == Answer::granted);
    CHECK_FALSE(world.rules.mouse_button(0, true).to_holder);
    CHECK_FALSE(world.press(kG, kVkG).to_holder);
  }
}

TEST_CASE("a hotkey's release is told once, after its press, when nothing holds it any more (D521)") {
  World w;
  std::uint32_t menu = 0;
  std::uint32_t other = 0;
  REQUIRE(w.hotkeys.add(1, "menu", kK, 0, kF5, menu) == Added::bound);
  REQUIRE(w.hotkeys.add(2, "other", kG, kModCtrl, kF5, other) == Added::bound);
  Press press;
  std::uint32_t id = 0;
  CHECK_FALSE(w.hotkeys.take_release(1, id));

  CHECK(w.press(kK, kVkK).hotkey == menu);
  CHECK_FALSE(w.hotkeys.take_release(1, id));  // held
  w.press(kK, kVkK, 0, true);                  // its repeats end nothing
  CHECK(w.hotkeys.take_released_owners() == 0);
  w.release(kK, kVkK);
  CHECK(w.hotkeys.take_released_owners() == 1u << 1);
  CHECK(w.hotkeys.take_released_owners() == 0);
  CHECK_FALSE(w.hotkeys.take_release(1, id));  // its press is told first
  REQUIRE(w.hotkeys.take(1, press));
  CHECK_FALSE(w.hotkeys.take_release(2, id));  // and to its own mod alone
  REQUIRE(w.hotkeys.take_release(1, id));
  CHECK(id == menu);
  CHECK_FALSE(w.hotkeys.take_release(1, id));  // once

  // Let go and pressed again before its mod looked: it is held, so nothing has ended.
  w.press(kK, kVkK);
  w.release(kK, kVkK);
  w.press(kK, kVkK);
  REQUIRE(w.hotkeys.take(1, press));
  CHECK(press.count == 2);
  CHECK_FALSE(w.hotkeys.take_release(1, id));
  w.release(kK, kVkK);
  CHECK(w.hotkeys.take_release(1, id));

  // With a modifier: the key's own release ends it, Ctrl's does not.
  CHECK(w.press(kG, kVkG, kModCtrl).hotkey == other);
  REQUIRE(w.hotkeys.take(2, press));
  w.release(kLeftCtrl, 0x11);
  CHECK_FALSE(w.hotkeys.take_release(2, id));
  w.release(kG, kVkG);
  CHECK(w.hotkeys.take_release(2, id));

  // A key no hotkey was pressed by ends none.
  w.press(kA, kVkA);
  w.release(kA, kVkA);
  CHECK(w.hotkeys.take_released_owners() == (1u << 1 | 1u << 2));
}

TEST_CASE("a hotkey held while a holder takes input, is rebound, loses the focus or goes (D521)") {
  World w;
  std::uint32_t menu = 0;
  REQUIRE(w.hotkeys.add(1, "menu", kK, 0, kF5, menu) == Added::bound);
  Press press;
  std::uint32_t id = 0;
  // The key that shows something is still down when its mod takes the input: its release ends it all the same.
  w.press(kK, kVkK);
  REQUIRE(w.capture.request(1, Kind::panel, want_keyboard, kReady, kStart).answer == Answer::granted);
  w.release(kK, kVkK);
  REQUIRE(w.hotkeys.take(1, press));
  CHECK(w.hotkeys.take_release(1, id));
  w.capture.close(Closed::released, kStart);

  // Rebound while it is held: the key that was pressed ends it.
  w.press(kK, kVkK);
  Taken taken;
  REQUIRE(w.hotkeys.rebind_key(menu, kG, 0, kF5, false, taken) == Rebound::done);
  w.release(kG, kVkG);
  REQUIRE(w.hotkeys.take(1, press));
  CHECK_FALSE(w.hotkeys.take_release(1, id));
  w.release(kK, kVkK);
  CHECK(w.hotkeys.take_release(1, id));

  // Alt+Tab: no release comes, and everything is let go.
  w.press(kG, kVkG);
  REQUIRE(w.hotkeys.take(1, press));
  w.rules.focus_lost(kStart);
  CHECK(w.hotkeys.take_release(1, id));
  w.release(kG, kVkG);
  CHECK_FALSE(w.hotkeys.take_release(1, id));

  // Its mod gone with it held: the slot's next hotkey starts with nothing held or let go.
  w.press(kG, kVkG);
  w.hotkeys.remove_owner(1);
  w.release(kG, kVkG);
  std::uint32_t next = 0;
  REQUIRE(w.hotkeys.add(1, "next", kA, 0, kF5, next) == Added::bound);
  CHECK_FALSE(w.hotkeys.take_release(1, id));
}

TEST_CASE("whether a key is down by the window's messages, for a press counted on another thread (D521)") {
  World w;
  CHECK_FALSE(w.hotkeys.key_down(kK));
  w.press(kK, kVkK);
  CHECK(w.hotkeys.key_down(kK));
  CHECK_FALSE(w.hotkeys.key_down(kG));
  w.release(kK, kVkK);
  CHECK_FALSE(w.hotkeys.key_down(kK));
  w.press(kK, kVkK);
  w.rules.focus_lost(kStart);
  CHECK_FALSE(w.hotkeys.key_down(kK));
}
