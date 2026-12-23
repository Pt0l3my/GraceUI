// SPDX-License-Identifier: MIT
// serve_only.h: GraceUI in a process that is not the game (D408): which program is the game, by its file's name, and the
// one choice a process makes, before its first request, between the game's GraceUI and one that serves pages alone.
// Pure: the host hands in the name, and its stop and its state are the host's.
#pragma once

#include <atomic>
#include <cstdint>
#include <string_view>

namespace grace::abi {

// The game's own programs: the game, and the starter that runs it with its anti-cheat.
inline constexpr std::u16string_view kGamePrograms[] = {u"eldenring.exe", u"start_protected_game.exe"};

// Whether a program's file name, with no folder, is one of them, in any case.
constexpr bool game_program(std::u16string_view name) noexcept {
  for (const std::u16string_view one : kGamePrograms) {
    bool same = name.size() == one.size();
    for (std::size_t i = 0; same && i < one.size(); ++i) {
      const char16_t c = name[i] >= u'A' && name[i] <= u'Z' ? static_cast<char16_t>(name[i] - u'A' + u'a') : name[i];
      same = c == one[i];
    }
    if (same) {
      return true;
    }
  }
  return false;
}

// What this process's GraceUI is for, chosen once: by GraceUI_ServeOnly, or by the first request without it.
class Purpose {
 public:
  // GraceUI_ServeOnly: whether it is chosen, now or before; false after a request made it the game's.
  bool serve_only() noexcept {
    std::uint32_t now = kOpen;
    return chosen_.compare_exchange_strong(now, kServeOnly, std::memory_order_acq_rel) || now == kServeOnly;
  }
  // The first request: the game's from now on, unless it was chosen otherwise.
  void requested() noexcept {
    std::uint32_t now = kOpen;
    chosen_.compare_exchange_strong(now, kGame, std::memory_order_acq_rel);
  }
  bool is_serve_only() const noexcept { return chosen_.load(std::memory_order_acquire) == kServeOnly; }

 private:
  static constexpr std::uint32_t kOpen = 0;
  static constexpr std::uint32_t kServeOnly = 1;
  static constexpr std::uint32_t kGame = 2;
  std::atomic<std::uint32_t> chosen_{kOpen};
};

}  // namespace grace::abi
