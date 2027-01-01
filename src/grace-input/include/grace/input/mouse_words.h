// SPDX-License-Identifier: MIT
// mouse_words.h: the wheel and the buttons while a holder of GraceUI's has the mouse, heard twice (D496). Windows sends a
// window's messages for them to whatever window lies under the system's cursor, which the player does not see then; with
// another window there, one kept on top, the game's never hears them. The mouse's own word comes all the same, by raw
// input or DirectInput, to the program in front. Each thing the hand did is given to the holder once: by the window's
// message as a rule, and by the mouse's word when that message does not come. Pure: no Win32, no allocation.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

namespace grace::input {

struct MouseWord {
  static constexpr std::uint8_t kWheel = 0;
  static constexpr std::uint8_t kSideWheel = 1;
  static constexpr unsigned kButtons = 5;
  static constexpr std::uint8_t down(unsigned button) noexcept { return static_cast<std::uint8_t>(2 + 2 * button); }
  static constexpr std::uint8_t up(unsigned button) noexcept { return static_cast<std::uint8_t>(3 + 2 * button); }

  std::uint8_t what = kWheel;
  std::int32_t amount = 0;  // a wheel's travel, 120 a notch, either way; 1 for a button

  bool wheel() const noexcept { return what < 2; }
  unsigned button() const noexcept { return (what - 2u) / 2u; }
  bool pressed() const noexcept { return what >= 2 && what % 2 == 0; }
};

class MouseWords {
 public:
  static constexpr std::int64_t kLateMs = 60;     // the window's message comes well within this of the mouse's word
  static constexpr std::int64_t kLostMs = 2000;   // once one was lost, the next are not waited for, for so long
  static constexpr std::int64_t kForgetMs = 2000;  // how long one side's word waits for the other's

  // The mouse's own word, at `now`.
  void mouse(MouseWord word, std::int64_t now) noexcept {
    expire(now);
    if (!word.wheel() && !follow_button(word, true)) {
      return;  // a release whose press this holder never had
    }
    match(word, Side::window, now);
    if (word.amount != 0) {
      add(word, Side::mouse, now);
    }
  }

  // The window's message, at `now`: what of it is still to be given, amount 0 for nothing.
  MouseWord window(MouseWord word, std::int64_t now) noexcept {
    expire(now);
    if (!word.wheel()) {
      follow_button(word, false);
    }
    match(word, Side::given, now);  // given by the mouse's word already
    MouseWord rest = word;
    if (rest.amount != 0) {
      match(rest, Side::mouse, now);
      if (rest.amount != 0) {
        add(rest, Side::window, now);  // the mouse's word is still to come
      }
    }
    return word;
  }

  // Once a frame, until false: a word of the mouse's whose message has not come, now given.
  bool missing(std::int64_t now, MouseWord& out) noexcept {
    expire(now);
    const std::int64_t patience = lost_at_ != 0 && now - lost_at_ < kLostMs ? 0 : kLateMs;
    for (std::size_t i = 0; i < count_; ++i) {
      Heard& heard = heard_[i];
      if (heard.side == Side::mouse && now - heard.at >= patience) {
        heard.side = Side::given;
        heard.at = now;
        lost_at_ = now;
        out = heard.word;
        return true;
      }
    }
    return false;
  }

  // How many of the words given so had no message at all, not one that was only late (a long frame's).
  std::uint32_t unheard() const noexcept { return unheard_; }

  void forget() noexcept { *this = MouseWords{}; }

 private:
  enum class Side : std::uint8_t { mouse, window, given };
  struct Heard {
    MouseWord word;
    Side side = Side::mouse;
    std::int64_t at = 0;
  };

  // Whether the holder has the press this release ends; a press begins it.
  bool follow_button(const MouseWord& word, bool mouse) noexcept {
    std::uint8_t& held = mouse ? held_mouse_ : held_window_;
    const auto bit = static_cast<std::uint8_t>(1u << (word.button() & 7u));
    const bool had = ((held_mouse_ | held_window_) & bit) != 0;
    held = static_cast<std::uint8_t>(word.pressed() ? held | bit : held & ~bit);
    return word.pressed() || had;
  }

  // Takes from `word` what `side` has of the same, the oldest first.
  void match(MouseWord& word, Side side, std::int64_t) noexcept {
    for (std::size_t i = 0; i < count_ && word.amount != 0;) {
      Heard& heard = heard_[i];
      if (heard.side != side || heard.word.what != word.what || (heard.word.amount < 0) != (word.amount < 0)) {
        ++i;
        continue;
      }
      const std::int32_t size = std::min(std::abs(heard.word.amount), std::abs(word.amount));
      const std::int32_t both = word.amount < 0 ? -size : size;
      word.amount -= both;
      heard.word.amount -= both;
      if (heard.word.amount == 0) {
        remove(i);
      } else {
        ++i;
      }
    }
  }

  void add(const MouseWord& word, Side side, std::int64_t now) noexcept {
    if (count_ == heard_.size()) {
      remove(0);
    }
    heard_[count_++] = Heard{word, side, now};
  }

  void expire(std::int64_t now) noexcept {
    for (std::size_t i = 0; i < count_;) {
      // The mouse's own too: nobody asked for it in all that time, the holder having let the mouse go meanwhile, and a
      // click is not given long after (D534).
      if (now - heard_[i].at > kForgetMs) {
        unheard_ += heard_[i].side == Side::given ? 1u : 0u;
        remove(i);
      } else {
        ++i;
      }
    }
  }

  void remove(std::size_t i) noexcept {
    std::move(heard_.begin() + static_cast<std::ptrdiff_t>(i) + 1, heard_.begin() + static_cast<std::ptrdiff_t>(count_),
              heard_.begin() + static_cast<std::ptrdiff_t>(i));
    --count_;
  }

  std::array<Heard, 48> heard_{};
  std::size_t count_ = 0;
  std::int64_t lost_at_ = 0;
  std::uint32_t unheard_ = 0;
  std::uint8_t held_mouse_ = 0;
  std::uint8_t held_window_ = 0;
};

}  // namespace grace::input
