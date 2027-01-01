// messages.cpp: the window procedure's filter rules (messages.h).
#include "grace/input/messages.h"

namespace grace::input {

KeyBits MessageRules::read_down() noexcept {
  if (const std::uint32_t reads = keyboard_->reads(); reads != released_after_) {
    released_after_ = reads;
    released_.clear_all();
  }
  return keyboard_->latest() & ~released_;
}

std::uint8_t MessageRules::read_down_buttons() noexcept {
  if (const std::uint32_t reads = mouse_->reads(); reads != released_buttons_after_) {
    released_buttons_after_ = reads;
    released_buttons_ = 0;
  }
  return static_cast<std::uint8_t>(mouse_->latest() & ~released_buttons_);
}

Holder MessageRules::follow() noexcept {
  const Holder holder = capture_->holder();
  const std::uint8_t wants = holder.holds() ? holder.wants : 0;
  if (holder.generation != followed_) {
    // A new holder took input since the last message: whatever is down now, by any account, is its opening press.
    followed_ = holder.generation;
    holder_down_.clear_all();
    holder_buttons_ = 0;
    holder_inert_ = game_down_ | captured_down_ | read_down();
    holder_inert_buttons_ = static_cast<std::uint8_t>(game_buttons_ | captured_buttons_ | read_down_buttons());
  } else if (const auto taken = static_cast<std::uint8_t>(wants & ~followed_wants_); taken != 0) {
    // The holder took a device back (set_wants, D374): what is down now and not its own press is the game's, and none
    // of it reaches the holder until released, as at a grant.
    if ((taken & want_keyboard) != 0) {
      holder_inert_ = holder_inert_ | ((game_down_ | read_down()) & ~holder_down_);
    }
    if ((taken & want_mouse) != 0) {
      holder_inert_buttons_ = static_cast<std::uint8_t>(holder_inert_buttons_ |
                                                         ((game_buttons_ | read_down_buttons()) & ~holder_buttons_));
    }
  }
  followed_wants_ = wants;
  return holder;
}

bool MessageRules::hotkey_key(Key key, bool down, bool repeat, const Holder& holder, std::uint8_t modifiers,
                              Decision& decision) noexcept {
  if (hotkeys_ == nullptr || key == kNoKey) {
    return false;
  }
  if (hotkey_down_.test(key)) {
    if (!down || repeat) {
      decision.route = Route::consume;  // the rest of a hotkey's press: its repeats and its release
      if (!down) {
        hotkey_down_.clear(key);
        hotkeys_->let_go(key);
        holder_inert_.clear(key);  // the opening press is over: the next one is the holder's
      }
      return true;
    }
    hotkey_down_.clear(key);  // a fresh press: the last one's release was lost
    hotkeys_->let_go(key);
    holder_inert_.clear(key);  // and this one is no more the opening press than it would be after it
  }
  if (game_down_.test(key)) {
    return false;  // a press the game saw begin reaches it to its release
  }
  const auto fire = [&](std::uint8_t with) {
    const std::uint32_t id = hotkeys_->match(key, with);
    if (id != 0 && hotkeys_->page_key(id)) {
      // A page key (D306): no event to its mod; the host opens the menu on its page, the press masked as the menu
      // key's is, unless the host refuses it (refuse_page_key).
      hotkey_down_.set(key);
      hotkeys_->hold(key);
      decision.route = Route::consume;
      decision.page_key = id;
      return true;
    }
    if (id == 0 || !hotkeys_->pressed(id)) {
      return false;
    }
    hotkey_down_.set(key);
    hotkeys_->hold(key);  // hidden from DirectInput's readers too, until its release
    decision.route = Route::consume;
    decision.hotkey = id;
    return true;
  };
  const bool fresh = down && !repeat && (!holder.holds() || holder.mouse_alone());  // (D550)
  if (fresh && fire(modifiers)) {
    return true;
  }
  if (hotkeys_->bare().test(key) && !holder.takes(want_keyboard)) {
    // A key bound with no modifier, pressed alone yet unmatched a moment ago: a hotkey resumed meanwhile (D280), whose
    // press it is. Matched once more, so that the press fires rather than being kept from the game for nothing.
    if (fresh && (modifiers & kModAll) == 0 && fire(0)) {
      return true;
    }
    decision.route = Route::consume;  // a key bound with no modifier is never the game's while bound
    return true;
  }
  return false;
}

Decision MessageRules::key(Key key, std::uint32_t vk, bool down, bool system, bool repeat, std::int64_t now_ms,
                           std::uint8_t modifiers, bool typed) noexcept {
  const Holder holder = follow();
  Decision decision;
  if (key != kNoKey) {
    (void)read_down();  // forgets what an older read made worth keeping
    if (down) {
      released_.clear(key);
    } else {
      released_.set(key);
    }
  }
  if (key == kEscape) {
    capture_->escape(Source::messages, down, now_ms);
  }
  if (key != kNoKey && key == menu_key()) {
    decision.route = Route::consume;  // the menu key never reaches the game, and is the host's, never a holder's
    if (down && !repeat) {
      decision.menu = capture_->menu_key(now_ms);
      if (decision.menu == MenuKey::closed_menu || decision.menu == MenuKey::player_exit) {
        decision.closed = capture_->last_close().holder;
      }
    }
    return decision;
  }
  if (hotkeys_ != nullptr && key != kNoKey) {
    hotkeys_->note_key(key, down);
    if (!down) {
      hotkeys_->released(key);  // a hotkey it held down is let go, whoever has the input by now (D521)
      hotkeys_->end_pass(key);  // a press a page key let through: its release ends it (D306)
    } else if (!repeat && !typed && holder.kind == Kind::menu && holder.phase == Phase::active) {
      // A page key while the menu holds input (D306): with its own page shown, the menu closes and the press is the
      // game's, the one exception to invariant 8 (G25 (a)); with another page, the menu goes to its page.
      const std::uint32_t id = hotkeys_->match(key, modifiers);
      if (id != 0 && hotkeys_->page_key(id)) {
        if (shown_page_key() == id) {
          decision.closed = capture_->close(Closed::page_key, now_ms, holder.generation);
          captured_down_.clear(key);
          game_down_.set(key);
          hotkeys_->pass(key);
          decision.route = Route::game;
          decision.page_passed = true;
        } else {
          hotkey_down_.set(key);
          hotkeys_->hold(key);
          decision.route = Route::consume;
          decision.page_key = id;
        }
        return decision;
      }
    }
  }
  if (hotkey_key(key, down, repeat, holder, modifiers, decision)) {
    return decision;
  }
  const bool capturing = holder.takes(want_keyboard);
  if (down) {
    if (capturing && !(system && vk == kVkF4)) {
      decision.route = Route::consume;
      if (key == kNoKey) {
        decision.to_holder = !repeat;
      } else if (!repeat) {
        captured_down_.set(key);
        if (!holder_inert_.test(key)) {
          holder_down_.set(key);
          decision.to_holder = true;
        }
      } else {
        decision.to_holder = holder_down_.test(key);
      }
    } else if (key != kNoKey && captured_down_.test(key) && repeat) {
      decision.route = Route::consume;  // the rest of a press the game never saw begin
    } else {
      if (key != kNoKey) {
        captured_down_.clear(key);  // a fresh press: an older one's release was lost
        game_down_.set(key);
      }
      decision.route = Route::game;
    }
    return decision;
  }
  // A press the holder saw has its release, even after it dropped the keyboard (D374).
  decision.to_holder = key == kNoKey ? capturing : holder.holds() && holder_down_.test(key);
  if (key == kNoKey) {
    decision.route = capturing ? Route::consume : Route::game;
    return decision;
  }
  holder_down_.clear(key);
  holder_inert_.clear(key);
  if (game_down_.test(key)) {
    game_down_.clear(key);
    captured_down_.clear(key);
    decision.route = Route::game;  // a release the game saw begin always reaches it
  } else if (captured_down_.test(key)) {
    captured_down_.clear(key);
    decision.route = Route::consume;
  } else {
    decision.route = capturing ? Route::consume : Route::game;
  }
  return decision;
}

void MessageRules::refuse_page_key(Key key) noexcept {
  if (hotkeys_ == nullptr || key == kNoKey) {
    return;
  }
  hotkey_down_.clear(key);
  hotkeys_->let_go(key);
  hotkeys_->pass(key);  // shown to the game's readers too, until released
  game_down_.set(key);
}

Decision MessageRules::character(Key key) noexcept {
  const Holder holder = follow();
  Decision decision;
  const bool menu = key != kNoKey && key == menu_key();
  if (holder.takes(want_keyboard)) {
    decision.route = Route::consume;
    decision.to_holder = !menu && (key == kNoKey || holder_down_.test(key));
  } else if (menu || (key != kNoKey && captured_down_.test(key))) {
    decision.route = Route::consume;
  } else if (hotkeys_ != nullptr && key != kNoKey && !game_down_.test(key) &&
             (hotkey_down_.test(key) || hotkeys_->bare().test(key))) {
    decision.route = Route::consume;  // a hotkey's character, or a bound key's
  }
  return decision;
}

Decision MessageRules::other_character(Key key) noexcept {
  Decision decision = character(key);
  decision.to_holder = false;
  return decision;
}

Decision MessageRules::mouse_button(unsigned button, bool down) noexcept {
  const Holder holder = follow();
  Decision decision;
  if (button >= 8) {
    return decision;
  }
  const auto bit = static_cast<std::uint8_t>(1u << button);
  const auto clear = static_cast<std::uint8_t>(~bit);
  const bool capturing = holder.takes(want_mouse);
  (void)read_down_buttons();
  released_buttons_ = static_cast<std::uint8_t>(down ? released_buttons_ & clear : released_buttons_ | bit);
  if (down) {
    if (capturing) {
      decision.route = Route::consume;
      captured_buttons_ |= bit;
      if ((holder_inert_buttons_ & bit) == 0) {
        holder_buttons_ |= bit;
        decision.to_holder = true;
      }
    } else {
      captured_buttons_ &= clear;  // buttons do not repeat: a press is always a new one
      game_buttons_ |= bit;
    }
    return decision;
  }
  decision.to_holder = holder.holds() && (holder_buttons_ & bit) != 0;  // its release, even after a drop (D374)
  holder_buttons_ &= clear;
  holder_inert_buttons_ &= clear;
  if ((game_buttons_ & bit) != 0) {
    game_buttons_ &= clear;
    decision.route = Route::game;
  } else if ((captured_buttons_ & bit) != 0) {
    captured_buttons_ &= clear;
    decision.route = Route::consume;
  } else {
    decision.route = capturing ? Route::consume : Route::game;
  }
  return decision;
}

Decision MessageRules::mouse_motion() noexcept {
  Decision decision;
  if (follow().takes(want_mouse)) {
    decision.route = Route::consume;
    decision.to_holder = true;
  }
  return decision;
}

Decision MessageRules::ime() noexcept {
  Decision decision;
  if (follow().takes(want_keyboard)) {
    decision.route = Route::default_proc;
  }
  return decision;
}

Decision MessageRules::raw_input(std::uint8_t device, bool moves_only) noexcept {
  Decision decision;
  if (follow().takes(device) && !(device == want_mouse && moves_only && capture_->turns_camera())) {
    decision.route = Route::default_proc;
  }
  return decision;
}

Holder MessageRules::focus_lost(std::int64_t now_ms) noexcept {
  const Holder closed = capture_->close(Closed::focus_lost, now_ms);
  // Both of Escape's timers: an unfocused game's DirectInput reads may fail, and none would report the release.
  capture_->escape(Source::messages, false, now_ms);
  capture_->escape(Source::direct_input, false, now_ms);
  game_down_.clear_all();
  captured_down_.clear_all();
  holder_down_.clear_all();
  holder_inert_.clear_all();
  released_.clear_all();
  hotkey_down_.clear_all();
  if (hotkeys_ != nullptr) {
    hotkeys_->let_go_all();
    hotkeys_->released_all();
  }
  game_buttons_ = 0;
  captured_buttons_ = 0;
  holder_buttons_ = 0;
  holder_inert_buttons_ = 0;
  released_buttons_ = 0;
  return closed;
}

}  // namespace grace::input
