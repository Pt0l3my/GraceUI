// SPDX-License-Identifier: MIT
// mod_log.cpp: the log slot's rules (mod_log.h; ABI 1.14, D323).
#include "grace/abi/mod_log.h"

#include <algorithm>
#include <cstring>

#include "grace/abi/text.h"

namespace grace::abi {

namespace {

const char* level_word(std::uint32_t level) noexcept {
  switch (level) {
    case GRACEUI_LOG_INFO: return "info";
    case GRACEUI_LOG_WARNING: return "warning";
    case GRACEUI_LOG_ERROR: return "error";
    default: return nullptr;
  }
}

constexpr std::string_view kCut = "\xE2\x80\xA6";  // …

}  // namespace

ModLogCheck mod_log_line(std::string_view id, std::uint32_t level, std::string_view text, char* out, std::size_t room,
                         std::size_t& length) noexcept {
  length = 0;
  if (out != nullptr && room != 0) {
    out[0] = '\0';  // empty unless the line is made
  }
  const char* word = level_word(level);
  if (word == nullptr) {
    return ModLogCheck::level;
  }
  if (text.empty() || text.size() > kModLogTextMax || !valid_utf8(text)) {
    return ModLogCheck::text;
  }
  if (out == nullptr || room == 0) {
    return ModLogCheck::ok;
  }
  std::size_t at = 0;
  const auto put = [&](std::string_view part) {
    const std::size_t n = std::min(part.size(), room - 1 - at);
    std::memcpy(out + at, part.data(), n);
    at += n;
  };
  put(id);
  put(" ");
  put(word);
  put(": ");
  // The text, a character at a time: all of it where it fits (a control character, one byte or two, becomes one space,
  // so it never grows), else as much as fits before the cut's mark.
  const bool whole = text.size() <= room - 1 - at;
  const std::size_t limit = whole ? room - 1 : (room - 1 >= at + kCut.size() ? room - 1 - kCut.size() : at);
  std::size_t read = 0;
  while (read < text.size()) {
    std::size_t next = read;
    char32_t point = 0;
    next_code_point(text, next, point);  // valid: checked above
    const std::size_t bytes = next - read;
    const bool control = point < 0x20 || point == 0x7F || (point >= 0x80 && point < 0xA0);
    const std::size_t written = control ? 1 : bytes;
    if (at + written > limit) {
      break;
    }
    if (control) {
      out[at++] = ' ';  // one line for one call
    } else {
      std::memcpy(out + at, text.data() + read, bytes);
      at += bytes;
    }
    read = next;
  }
  if (!whole && at + kCut.size() <= room - 1) {
    std::memcpy(out + at, kCut.data(), kCut.size());
    at += kCut.size();
  }
  out[at] = '\0';
  length = at;
  return ModLogCheck::ok;
}

ModLogBudget::Taken ModLogBudget::take(std::uint32_t owner, std::int64_t now_ms) noexcept {
  Taken taken;
  if (owner == 0 || owner > kMaxConsumers) {
    return taken;
  }
  const SpinGuard guard(lock_);
  Bucket& b = buckets_[owner];
  if (b.refilled_ms < 0) {
    b.refilled_ms = now_ms;
  } else if (now_ms > b.refilled_ms) {
    const std::int64_t earned = (now_ms - b.refilled_ms) * kModLogPerSecond / 1000;
    if (earned > 0) {
      b.tokens = static_cast<std::uint32_t>(std::min<std::int64_t>(kModLogBurst, b.tokens + earned));
      b.refilled_ms += earned * 1000 / kModLogPerSecond;  // the remainder of a token kept for the next
    }
  }
  if (b.tokens == 0) {
    ++b.dropped;
    return taken;
  }
  --b.tokens;
  taken.ok = true;
  taken.dropped_before = b.dropped;
  b.dropped = 0;
  return taken;
}

void ModLogBudget::forget(std::uint32_t owner) noexcept {
  if (owner == 0 || owner > kMaxConsumers) {
    return;
  }
  const SpinGuard guard(lock_);
  buckets_[owner] = Bucket{};
}

}  // namespace grace::abi
