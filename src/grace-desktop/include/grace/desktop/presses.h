// SPDX-License-Identifier: MIT
// presses.h: which window saw each key and pad button go down (G46, D378), so that its release goes to that window
// wherever the focus is by then, a held key's repeats only to the window that saw its press, and a release whose press
// went elsewhere to nobody. The mouse's buttons are the desktop's own (desktop.h): one window holds the pointer until
// the last of them is let go. Pure; the host keeps one under its desktop's lock.
#ifndef GRACE_DESKTOP_PRESSES_H
#define GRACE_DESKTOP_PRESSES_H

#include <array>
#include <cstddef>
#include <cstdint>

namespace grace::desktop {

class Presses {
 public:
  static constexpr std::size_t kKeys = 256;  // a key's code is its virtual key
  static constexpr std::size_t kPads = 4;
  static constexpr std::size_t kCodes = kKeys + kPads * 16;
  struct Window {
    std::uint32_t owner = 0;
    std::uint64_t id = 0;  // 0: none
    bool operator==(const Window&) const = default;
  };

  // A pad's button as a code: the bit of XInput's mask, 0 to 15.
  static constexpr std::size_t pad_code(std::uint32_t user, std::uint32_t bit) noexcept {
    return kKeys + (user % kPads) * 16 + bit % 16;
  }

  void down(std::size_t code, Window window) noexcept {
    if (code < kCodes) {
      by_[code] = window;
    }
  }
  // The window that saw the press now let go, forgotten here; its id 0 if none did.
  Window up(std::size_t code) noexcept {
    if (code >= kCodes) {
      return {};
    }
    const Window window = by_[code];
    by_[code] = {};
    return window;
  }
  bool held_by(std::size_t code, Window window) const noexcept {
    return code < kCodes && window.id != 0 && by_[code] == window;
  }
  // The next press still held, from `code` on, or kCodes: for the releases no message will bring (an Alt+Tab).
  std::size_t next(std::size_t code) const noexcept {
    while (code < kCodes && by_[code].id == 0) {
      ++code;
    }
    return code;
  }
  void clear() noexcept { by_.fill({}); }

 private:
  std::array<Window, kCodes> by_{};
};

}  // namespace grace::desktop

#endif  // GRACE_DESKTOP_PRESSES_H
