// taps.cpp: the taps for the game's own list (taps.h).
#include "grace/input/taps.h"

#include <algorithm>

namespace grace::input {
namespace {

constexpr int kTries = 64;  // a reader keeps the lock for some tens of instructions; an ask never waits longer than these

// EndedTap in one word: serial 32, reads 8, tap 4, end 3, owner 6, ms 10, and a bit that is always set.
constexpr std::uint64_t kSet = std::uint64_t{1} << 63;

}  // namespace

bool tap_key(Key key) noexcept {
  switch (key) {
    case kNoKey:
    case kEscape:
    case 0x1D:  // Ctrl
    case 0x9D:
    case 0x2A:  // Shift
    case 0x36:
    case 0x38:  // Alt
    case 0xB8:
    case 0x57:  // F11, F12
    case 0x58:
    case 0x64:  // F13 to F24
    case 0x65:
    case 0x66:
    case 0x67:
    case 0x68:
    case 0x69:
    case 0x6A:
    case 0x6B:
    case 0x6C:
    case 0x6D:
    case 0x6E:
    case 0x76:
    case 0xB7:  // Print Screen
    case 0xDB:  // Windows
    case 0xDC:
    case 0xDD:  // the menu key beside it
    case 0xDE:  // power, sleep, wake
    case 0xDF:
    case 0xE3:
      return false;
    default:
      return key < 0x3B || key > 0x44;  // F1 to F10
  }
}

void GoodsPass::pressed(std::uint16_t owner, std::int64_t now_ms) noexcept {
  if (owner == 0 || owner >= kTapOwners || now_ms < 0) {
    return;
  }
  ++count_;
  word_.store((static_cast<std::uint64_t>(now_ms + kGoodsMs) & kUntil) | (std::uint64_t{kGoodsChoices} << kChoicesAt) |
                  (std::uint64_t{owner} << kOwnerAt) | (std::uint64_t{count_ & 0x3Fu} << kCountAt),
              std::memory_order_seq_cst);
}

void GoodsPass::close(std::uint16_t owner) noexcept {
  std::uint64_t word = word_.load(std::memory_order_seq_cst);
  while (word != 0 && (owner == 0 || ((word >> kOwnerAt) & 0x3Fu) == owner) &&
         !word_.compare_exchange_weak(word, 0, std::memory_order_seq_cst, std::memory_order_seq_cst)) {
  }
}

std::uint64_t GoodsPass::press_for(std::uint16_t owner, std::int64_t now_ms) const noexcept {
  const std::uint64_t word = word_.load(std::memory_order_seq_cst);
  return word != 0 && ((word >> kOwnerAt) & 0x3Fu) == owner && now_ms < static_cast<std::int64_t>(word & kUntil)
             ? press_of(word)
             : 0;
}

bool GoodsPass::take_choice(std::uint64_t press, std::int64_t now_ms) noexcept {
  std::uint64_t word = word_.load(std::memory_order_seq_cst);
  for (;;) {
    if (press == 0 || press_of(word) != press || now_ms >= static_cast<std::int64_t>(word & kUntil) ||
        (word & kChoices) == 0) {
      return false;
    }
    if (word_.compare_exchange_weak(word, word - (std::uint64_t{1} << kChoicesAt), std::memory_order_seq_cst,
                                    std::memory_order_seq_cst)) {
      return true;
    }
  }
}

void GoodsPass::give_back(std::uint64_t press) noexcept {
  std::uint64_t word = word_.load(std::memory_order_seq_cst);
  while (press != 0 && press_of(word) == press && ((word & kChoices) >> kChoicesAt) < kGoodsChoices &&
         !word_.compare_exchange_weak(word, word + (std::uint64_t{1} << kChoicesAt), std::memory_order_seq_cst,
                                      std::memory_order_seq_cst)) {
  }
}

std::uint64_t ListTaps::pack(const EndedTap& ended) noexcept {
  return kSet | std::uint64_t{ended.serial} | (std::uint64_t{std::min<std::uint16_t>(ended.reads, 0xFF)} << 32) |
         (std::uint64_t{static_cast<std::uint8_t>(ended.tap)} << 40) |
         (std::uint64_t{static_cast<std::uint8_t>(ended.end)} << 44) | (std::uint64_t{ended.owner & 0x3Fu} << 47) |
         (std::uint64_t{std::min<std::uint16_t>(ended.ms, 0x3FF)} << 53);
}

EndedTap ListTaps::unpack(std::uint64_t word) noexcept {
  EndedTap out;
  out.serial = static_cast<std::uint32_t>(word);
  out.reads = static_cast<std::uint16_t>((word >> 32) & 0xFFu);
  out.tap = static_cast<Tap>((word >> 40) & 0xFu);
  out.end = static_cast<TapEnd>((word >> 44) & 0x7u);
  out.owner = static_cast<std::uint16_t>((word >> 47) & 0x3Fu);
  out.ms = static_cast<std::uint16_t>((word >> 53) & 0x3FFu);
  return out;
}

bool ListTaps::covered(const Capture& capture, std::uint16_t owner) noexcept {
  const Holder holder = capture.holder();
  const bool holds_all = holder.owner == owner && holder.takes(want_keyboard) && holder.takes(want_mouse) &&
                         holder.takes(want_pad);
  return holds_all || capture.held_back_for(owner);
}

TapAnswer ListTaps::ask(std::uint16_t owner, Tap tap, Key key, const Capture& capture, bool player, std::int64_t now_ms,
                        std::uint32_t& serial, std::uint64_t press) noexcept {
  if (owner == 0 || owner >= kTapOwners || tap == Tap::none) {
    return TapAnswer::not_now;
  }
  if (const Holder holder = capture.holder(); holder.holds() && holder.owner != owner) {
    return TapAnswer::input_held;
  }
  if (capture.held_back_for_another(owner)) {
    return TapAnswer::under_way;  // that one is looking at the line it will choose (D533)
  }
  if (capture.turns_camera()) {
    return TapAnswer::player;  // the mouse's movement reaches the game: it moves the line too (D540)
  }
  const bool kept = covered(capture, owner);
  if (decides(tap) && !kept) {
    return TapAnswer::not_held_back;
  }
  if (player && !kept) {
    return TapAnswer::player;
  }
  int tries = 0;
  while (busy_.test_and_set(std::memory_order_acquire)) {
    if (++tries == kTries) {
      return TapAnswer::under_way;
    }
  }
  TapAnswer answer = TapAnswer::taken;
  if (phase_ != Phase::idle) {
    answer = TapAnswer::under_way;
  } else {
    if (in_window_ == 0 || now_ms - window_from_ >= kTapsWindowMs) {
      window_from_ = now_ms;
      in_window_ = 0;
    }
    if (in_window_ >= kTapsMost) {
      answer = TapAnswer::too_many;
    }
  }
  if (answer == TapAnswer::taken) {
    ++in_window_;
    std::uint32_t number = serial_.load(std::memory_order_relaxed) + 1;
    number = number == 0 ? 1 : number;
    serial_.store(number, std::memory_order_relaxed);
    phase_ = Phase::waiting;
    owner_ = owner;
    tap_ = tap;
    key_ = key;
    number_ = number;
    press_ = press;
    clear_ = !player;
    reads_ = 0;
    asked_at_ = now_ms;
    shown_at_ = now_ms;
    last_[owner].store(0, std::memory_order_release);  // an end of an earlier one, never taken, is not this one's
    under_way_.store(owner, std::memory_order_release);
    serial = number;
  }
  busy_.clear(std::memory_order_release);
  return answer;
}

void ListTaps::finish(TapEnd end, std::int64_t now_ms, EndedTap& ended) noexcept {
  show_.store(kNoKey, std::memory_order_release);
  ended.owner = owner_;
  ended.tap = tap_;
  ended.end = end;
  ended.serial = number_;
  ended.reads = static_cast<std::uint16_t>(std::min<std::uint32_t>(reads_, 0xFFFF));
  ended.ms = reads_ == 0 ? std::uint16_t{0}
                         : static_cast<std::uint16_t>(std::clamp<std::int64_t>(now_ms - shown_at_, 0, 0xFFFF));
  phase_ = Phase::idle;
  last_[owner_].store(pack(ended), std::memory_order_release);
  under_way_.store(0, std::memory_order_release);
}

bool ListTaps::filter(std::uint8_t (&state)[256], const Capture& capture, bool others, std::int64_t now_ms,
                      EndedTap& ended, std::uint64_t press) noexcept {
  if (!under_way()) {
    return false;  // nearly every read there is
  }
  bool player = others || capture.turns_camera();
  for (const std::uint8_t key : state) {
    player = player || (key & 0x80u) != 0;
  }
  bool over = false;
  if (!busy_.test_and_set(std::memory_order_acquire)) {
    if (phase_ != Phase::idle) {
      const Holder holder = capture.holder();
      const bool kept = covered(capture, owner_);
      // Held back since its last reads: a mouse or a pad that has not been read since still says what it said then.
      const bool settling = phase_ == Phase::waiting && kept && now_ms - asked_at_ <= kTapWaitMs;
      if ((holder.holds() && holder.owner != owner_) || (decides(tap_) && !kept) ||
          capture.held_back_for_another(owner_)) {
        finish(TapEnd::stopped, now_ms, ended);
        over = true;
      } else if (press_ != 0 && press_ != press) {
        finish(player ? TapEnd::player : TapEnd::stopped, now_ms, ended);  // what the player gives closed it: say so
        over = true;
      } else if (player && settling) {
        clear_ = false;
      } else if (player) {
        finish(TapEnd::player, now_ms, ended);
        over = true;
      } else if (phase_ == Phase::waiting) {
        if (now_ms - asked_at_ > kTapWaitMs) {
          finish(TapEnd::unread, now_ms, ended);  // too late: the list may be another by now
          over = true;
        } else if (!clear_) {
          clear_ = true;  // this read shows all of it up
        } else {
          phase_ = Phase::down;
          shown_at_ = now_ms;
          reads_ = 1;
          show_.store(key_, std::memory_order_release);
        }
      } else if ((reads_ >= kTapReads && now_ms - shown_at_ >= kTapMs) || now_ms - shown_at_ >= kTapMostMs) {
        finish(TapEnd::given, now_ms, ended);  // and this read shows it up
        over = true;
      } else {
        ++reads_;
      }
    }
    busy_.clear(std::memory_order_release);
  }
  if (const Key key = show_.load(std::memory_order_acquire); key != kNoKey && !player) {
    state[key] = 0x80;
  }
  return over;
}

bool ListTaps::tick(std::int64_t now_ms, EndedTap& ended) noexcept {
  if (!under_way() || busy_.test_and_set(std::memory_order_acquire)) {
    return false;
  }
  bool over = false;
  if (phase_ == Phase::waiting && now_ms - asked_at_ > kTapWaitMs) {
    finish(TapEnd::unread, now_ms, ended);
    over = true;
  } else if (phase_ == Phase::down && now_ms - shown_at_ > kTapMostMs) {
    finish(TapEnd::given, now_ms, ended);  // the game stopped reading while it was down: its next read shows it up
    over = true;
  }
  busy_.clear(std::memory_order_release);
  return over;
}

bool ListTaps::stop(std::uint16_t owner, std::int64_t now_ms, EndedTap& ended) noexcept {
  if (!under_way()) {
    return false;
  }
  int tries = 0;
  while (busy_.test_and_set(std::memory_order_acquire)) {
    if (++tries == kTries) {
      return false;  // its own times end it, 400 ms from its ask at most
    }
  }
  const bool over = phase_ != Phase::idle && (owner == 0 || owner == owner_);
  if (over) {
    finish(TapEnd::stopped, now_ms, ended);
  }
  busy_.clear(std::memory_order_release);
  return over;
}

bool ListTaps::take(std::uint16_t owner, EndedTap& out) noexcept {
  if (owner == 0 || owner >= kTapOwners || last_[owner].load(std::memory_order_relaxed) == 0) {
    return false;
  }
  const std::uint64_t word = last_[owner].exchange(0, std::memory_order_acq_rel);
  if (word == 0) {
    return false;
  }
  out = unpack(word);
  return true;
}

}  // namespace grace::input
