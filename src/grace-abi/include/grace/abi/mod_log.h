// mod_log.h: the log slot's rules (ABI 1.14, D323): a mod's line made into one of GraceUI's log lines, and each mod's
// budget of lines, so that a mod that logs in a loop cannot crowd GraceUI's own lines out of the ring. Pure: no Win32,
// no allocation; the budget's spin lock is held only for its arithmetic, and the budget is constinit, a static of
// graceui.dll's with no constructor or destructor to run.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "grace/abi/consumers.h"
#include "grace/abi/spin.h"
#include "graceui.h"

namespace grace::abi {

inline constexpr std::size_t kModLogTextMax = 4096;  // the most a mod may hand in; a longer text is refused
inline constexpr std::uint32_t kModLogBurst = 32;    // lines a mod may log at once (EST)
inline constexpr std::uint32_t kModLogPerSecond = 8; // and then a second, on average (EST)

// Why a line is refused, or none.
enum class ModLogCheck : std::uint8_t { ok, level, text };

// `id`'s line at `level`, "<id> <info|warning|error>: <text>", into `out`, NUL-terminated; `length` its bytes. Control
// characters (a line feed among them) become spaces, so that one call is one line; a text too long for `out` is cut at
// a character's start and ends with "…". Refused: a level that is not one of GRACEUI_LOG_*, and a text that is empty,
// longer than kModLogTextMax or not UTF-8. GraceUI's log then leaves out a line that seems to name a place on the
// player's PC, as it does its own (PV3, D282).
ModLogCheck mod_log_line(std::string_view id, std::uint32_t level, std::string_view text, char* out,
                         std::size_t room, std::size_t& length) noexcept;

// Each mod's budget: kModLogBurst lines, refilled at kModLogPerSecond. A line over it is dropped and counted; the next
// line the budget takes reports how many were dropped before it, once.
class ModLogBudget {
 public:
  constexpr ModLogBudget() = default;
  struct Taken {
    bool ok = false;
    std::uint32_t dropped_before = 0;  // lines of this mod's dropped since its last taken line
  };
  // `owner` 1 to kMaxConsumers, at `now_ms`, a clock that does not go back.
  Taken take(std::uint32_t owner, std::int64_t now_ms) noexcept;
  // A mod's budget made whole again, as when it disconnects and another takes its number.
  void forget(std::uint32_t owner) noexcept;

 private:
  struct Bucket {
    std::uint32_t tokens = kModLogBurst;
    std::int64_t refilled_ms = -1;  // when its tokens were last counted; -1 before its first line
    std::uint32_t dropped = 0;
  };
  SpinLock lock_;
  std::array<Bucket, kMaxConsumers + 1> buckets_{};  // by owner; 0 unused
};

}  // namespace grace::abi
