// messages.h: the rules of GraceUI's filter on the game's window procedure (§5.2, D69, D125): which window messages
// reach the game, which go to the holder, and what the menu key and Escape do. The window's own thread only.
//
// While a holder takes the keyboard, its messages are GraceUI's: keys, characters and IME messages never reach the
// game (Alt+F4 excepted, so the game can always be closed). A press that began while the holder had input stays the
// holder's to its end: its repeats, characters and release are kept from the game after the holder ends (invariant
// 8), and a release the game saw begin always reaches it. A holder gets a key's messages only from a press it saw
// begin, so the press held when it took input does nothing in it until released (the opening press). The menu key
// never reaches the game (§5.1) and never a holder: it is the host's. The mouse and raw input follow the same way.
//
// The mods' hotkeys (D77, D155), once set_hotkeys() names their table: with no holder, a fresh press of a hotkey's key
// with exactly its modifiers fires it (Decision::hotkey), and the press, its repeats, characters and release are the
// hotkey's, never the game's. A key bound with no modifier is never the game's while bound, whatever the modifiers and
// whether or not a holder has input; with a holder that takes the keyboard it goes to the holder as any key does, and
// fires nothing (hotkeys stand aside, but under a panel with the mouse alone, D550). A press the game saw begin keeps reaching the game to its release.
#pragma once

#include <atomic>

#include <cstdint>

#include "grace/input/devices.h"
#include "grace/input/holder.h"
#include "grace/input/hotkeys.h"
#include "grace/input/keys.h"

namespace grace::input {

enum class Route : std::uint8_t {
  game = 0,          // to the game's window procedure, as if GraceUI were not there
  consume = 1,       // GraceUI's: the game never sees it
  default_proc = 2,  // to DefWindowProc only, never to the game (IME messages and raw input while a holder has input)
};

struct Decision {
  Route route = Route::game;
  bool to_holder = false;
  MenuKey menu = MenuKey::nothing;  // what a fresh press of the menu key did
  Holder closed{};                  // a holder this message ended (the menu key, the player's exit, focus loss)
  std::uint32_t hotkey = 0;         // the hotkey this fresh press fired (counted already), or 0
  // A page key's fresh press (D306): the host opens the menu on its page, or, while the menu shows another, goes to it;
  // the press is masked. If the menu cannot open, the host calls refuse_page_key and the press is the game's.
  std::uint32_t page_key = 0;
  // A page key pressed while the menu showed its page: the menu closed (`closed`), and the press is the game's
  // (G25 (a), invariant 8's one exception).
  bool page_passed = false;
};

class MessageRules {
 public:
  constexpr MessageRules(Capture& capture, const KeyboardLedger& keyboard, const MouseLedger& mouse,
                         Hotkeys* hotkeys = nullptr) noexcept
      : capture_(&capture), keyboard_(&keyboard), mouse_(&mouse), hotkeys_(hotkeys) {}
  MessageRules(const MessageRules&) = delete;
  MessageRules& operator=(const MessageRules&) = delete;

  // Any thread: the player may move the menu's key while the window thread reads it (D208).
  void set_menu_key(Key key) noexcept { menu_key_.store(key, std::memory_order_release); }
  Key menu_key() const noexcept { return menu_key_.load(std::memory_order_acquire); }
  void set_hotkeys(Hotkeys* hotkeys) noexcept { hotkeys_ = hotkeys; }
  // GraceUI's thread: the page key whose page the menu shows now, or 0 (D306); its next press closes the menu.
  void set_shown_page_key(std::uint32_t id) noexcept { shown_page_key_.store(id, std::memory_order_release); }
  std::uint32_t shown_page_key() const noexcept { return shown_page_key_.load(std::memory_order_acquire); }
  // The window's thread, at once after a decision with page_key: the menu could not open (danger, loading, a game menu,
  // another holder), so the press goes to the game untouched, to its release, as if the key were the game's (D306).
  void refuse_page_key(Key key) noexcept;

  // WM_KEYDOWN, WM_KEYUP and their system forms. `repeat` is bit 30 of a key-down's lParam (the key was already down);
  // `modifiers` the Ctrl, Shift and Alt keys held as the message came (kModCtrl and the rest). `typed`: the press is
  // meant for what has the keyboard inside the menu's holder, a desktop's window, a field being edited or a key being
  // chosen (D378), so a page key's press (D306) is that one's as any other key's is.
  Decision key(Key key, std::uint32_t vk, bool down, bool system, bool repeat, std::int64_t now_ms,
               std::uint8_t modifiers = 0, bool typed = false) noexcept;

  // A character for the holder (WM_CHAR, WM_UNICHAR, an ANSI window's WM_IME_CHAR), by the key that made it, or kNoKey.
  Decision character(Key key) noexcept;

  // WM_SYSCHAR, WM_DEADCHAR and WM_SYSDEADCHAR: routed as characters, but never a holder's (a dead key's character
  // arrives with the WM_CHAR after it).
  Decision other_character(Key key) noexcept;

  // WM_xBUTTONDOWN, WM_xBUTTONDBLCLK and WM_xBUTTONUP: 0 left, 1 right, 2 middle, 3 and 4 the X buttons.
  Decision mouse_button(unsigned button, bool down) noexcept;

  Decision mouse_motion() noexcept;               // WM_MOUSEMOVE, WM_MOUSEWHEEL, WM_MOUSEHWHEEL
  Decision ime() noexcept;                        // WM_IME_*
  // WM_INPUT from a device of this kind (want_keyboard, want_mouse). `moves_only`: a mouse's that says it moved, and
  // nothing of a button or the wheel: the game's while the player turns the camera under a holder (D540).
  Decision raw_input(std::uint8_t device, bool moves_only = false) noexcept;

  // The window lost the keyboard focus: the holder ends (focus_lost), and every key and button seen held is forgotten,
  // since no release will come for it. Answers the holder it ended.
  Holder focus_lost(std::int64_t now_ms) noexcept;

  // For the tests: the keys each account holds as down.
  KeyBits game_down() const noexcept { return game_down_; }
  KeyBits captured_down() const noexcept { return captured_down_; }
  KeyBits holder_down() const noexcept { return holder_down_; }
  KeyBits holder_inert() const noexcept { return holder_inert_; }
  KeyBits hotkey_down() const noexcept { return hotkey_down_; }
  // The mouse's buttons pressed while a holder had them and not yet let go, one bit each: a message that reaches the game
  // since says nothing of them (invariant 8, D558). The window's own thread.
  std::uint8_t hidden_buttons() const noexcept { return captured_buttons_; }

 private:
  Holder follow() noexcept;  // the holder now; a new one starts its own view of what is down
  // What the game's newest read shows down, less what a message has said released since: such a read is older than the
  // release, and no other release will come to say so (D515).
  KeyBits read_down() noexcept;
  std::uint8_t read_down_buttons() noexcept;
  bool hotkey_key(Key key, bool down, bool repeat, const Holder& holder, std::uint8_t modifiers,
                  Decision& decision) noexcept;

  Capture* capture_;
  const KeyboardLedger* keyboard_;
  const MouseLedger* mouse_;
  Hotkeys* hotkeys_ = nullptr;
  KeyBits hotkey_down_;    // a hotkey's press, from its press to its release: never the game's
  std::atomic<Key> menu_key_{kF5};
  std::atomic<std::uint32_t> shown_page_key_{0};
  std::uint32_t followed_ = 0;  // the holder's generation the holder sets below belong to
  std::uint8_t followed_wants_ = 0;  // what it took at the last message: a device taken back since is armed afresh

  KeyBits game_down_;      // pressed with the game seeing it, not yet released
  KeyBits captured_down_;  // pressed while a holder had input, not yet released: never the game's
  KeyBits holder_down_;    // pressed with the holder seeing it
  KeyBits holder_inert_;   // down when the holder took input, or the keyboard back: none of it its until released
  KeyBits released_;       // released by message since the game's read numbered released_after_
  std::uint32_t released_after_ = 0;
  std::uint8_t game_buttons_ = 0;
  std::uint8_t captured_buttons_ = 0;
  std::uint8_t holder_buttons_ = 0;
  std::uint8_t holder_inert_buttons_ = 0;
  std::uint8_t released_buttons_ = 0;
  std::uint32_t released_buttons_after_ = 0;
};

}  // namespace grace::input
