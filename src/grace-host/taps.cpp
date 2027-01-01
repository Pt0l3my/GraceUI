// taps.cpp: the taps for the game's own list (taps.h).
#include "taps.h"

#include <windows.h>

#include <algorithm>
#include <atomic>

#include "grace/abi/consumers.h"
#include "graceui.h"
#include "hooks.h"
#include "input.h"
#include "log.h"
#include "session.h"
#include "wake.h"

namespace grace::host::taps {
namespace {

using grace::input::EndedTap;
using grace::input::Tap;
using grace::input::TapAnswer;
using grace::input::TapEnd;

static_assert(static_cast<unsigned>(Tap::up) == GRACEUI_TAP_UP && static_cast<unsigned>(Tap::down) == GRACEUI_TAP_DOWN &&
              static_cast<unsigned>(Tap::choose) == GRACEUI_TAP_CHOOSE);
static_assert(static_cast<unsigned>(TapAnswer::taken) == GRACEUI_TAP_TAKEN &&
              static_cast<unsigned>(TapAnswer::not_allowed) == GRACEUI_TAP_NOT_ALLOWED &&
              static_cast<unsigned>(TapAnswer::input_held) == GRACEUI_TAP_INPUT_HELD &&
              static_cast<unsigned>(TapAnswer::player) == GRACEUI_TAP_PLAYER &&
              static_cast<unsigned>(TapAnswer::under_way) == GRACEUI_TAP_UNDER_WAY &&
              static_cast<unsigned>(TapAnswer::not_held_back) == GRACEUI_TAP_NOT_HELD_BACK &&
              static_cast<unsigned>(TapAnswer::too_many) == GRACEUI_TAP_TOO_MANY &&
              static_cast<unsigned>(TapAnswer::not_now) == GRACEUI_TAP_NOT_NOW);
static_assert(static_cast<unsigned>(TapEnd::given) == GRACEUI_TAP_END_GIVEN &&
              static_cast<unsigned>(TapEnd::player) == GRACEUI_TAP_END_PLAYER &&
              static_cast<unsigned>(TapEnd::unread) == GRACEUI_TAP_END_UNREAD &&
              static_cast<unsigned>(TapEnd::stopped) == GRACEUI_TAP_END_STOPPED);
static_assert(grace::input::kTapOwners == GRACEUI_MODS_MAX + 1);

constinit grace::input::ListTaps g_taps;
// The mods that asked while the player had not allowed them, one bit each: told to the player once a connection.
constinit std::atomic<std::uint32_t> g_asked{0};

// The allowed ids, under a lock that no reader of the game's input ever takes.
constinit SRWLOCK g_lock = SRWLOCK_INIT;
constinit std::vector<std::string>* g_allowed = nullptr;  // made at the first id; never destroyed
constinit std::uint64_t g_revision = 1;
constexpr std::size_t kAllowedMax = GRACEUI_MODS_MAX * 4;

struct Shared {
  Shared() noexcept { AcquireSRWLockShared(&g_lock); }
  ~Shared() { ReleaseSRWLockShared(&g_lock); }
  Shared(const Shared&) = delete;
  Shared& operator=(const Shared&) = delete;
};
struct Alone {
  Alone() noexcept { AcquireSRWLockExclusive(&g_lock); }
  ~Alone() { ReleaseSRWLockExclusive(&g_lock); }
  Alone(const Alone&) = delete;
  Alone& operator=(const Alone&) = delete;
};

std::uint32_t bit_of(std::uint32_t owner) noexcept {
  return owner >= 1 && owner <= GRACEUI_MODS_MAX ? std::uint32_t{1} << (owner - 1) : 0u;
}

bool names_cap(std::string_view caps) noexcept {
  for (std::size_t at = 0; at < caps.size();) {
    const std::size_t end = std::min(caps.find(' ', at), caps.size());
    if (caps.substr(at, end - at) == GRACEUI_CAP_LIST_TAPS) {
      return true;
    }
    at = end + 1;
  }
  return false;
}

// What both asks weigh first: taken, or why not.
TapAnswer may(std::uint32_t owner) noexcept {
  grace::abi::ConsumerInfo info;
  if (!session::consumers().info_of(owner, info)) {
    return TapAnswer::not_now;
  }
  if (!allowed(info.id)) {
    const std::uint32_t bit = bit_of(owner);
    if ((g_asked.fetch_or(bit, std::memory_order_acq_rel) & bit) == 0) {
      session::own_notice(session::kOwnKeyTaps, GRACEUI_TONE_NORMAL,
                          "%s would like to answer the game's lists for you. You can allow it in the menu: GraceUI, "
                          "Installed mods.",
                          info.name);
      log_line("%s asked for a tap for the game's list, which the player has not allowed it", info.id);
      hooks::wake();  // the Installed mods page lists it
    }
    return TapAnswer::not_allowed;
  }
  return input::tap_now() ? TapAnswer::taken : TapAnswer::not_now;
}

const char* tap_word(Tap tap) noexcept {
  return tap == Tap::up ? "up" : tap == Tap::down ? "down" : "choose";
}

// A tap ended: its mod's poll has it, the choice's holding back ends with it, and the log has a line. Any thread.
void ended(const EndedTap& tap, std::int64_t now_ms) noexcept {
  if (tap.tap == Tap::choose) {
    input::capture().end_hold_back(tap.owner, now_ms);
  }
  wake::signal(tap.owner);
  grace::abi::ConsumerInfo info;
  const char* const id = session::consumers().info_of(tap.owner, info) ? info.id : "a mod";
  const char* const how = tap.end == TapEnd::given    ? "read by the game"
                          : tap.end == TapEnd::player ? "let go, for the player pressed something"
                          : tap.end == TapEnd::unread ? "never read by the game"
                                                      : "stopped";
  log_line("%s's tap for the game's list, %s: %s (%u reads, %u ms)", id, tap_word(tap.tap), how,
           static_cast<unsigned>(tap.reads), static_cast<unsigned>(tap.ms));
}

bool others_given() noexcept { return input::mouse().given() != 0 || input::pads().given(); }

}  // namespace

TapAnswer ask(std::uint32_t owner, Tap tap, grace::input::Key key, std::uint32_t& serial) noexcept {
  if (const TapAnswer first = may(owner); first != TapAnswer::taken) {
    return first;
  }
  const auto mod = static_cast<std::uint16_t>(owner);
  const std::int64_t now = input::now_ms();
  const bool player = others_given() || input::keyboard().given(now);
  const TapAnswer answer = g_taps.ask(mod, tap, key, input::capture(), player, now, serial);
  if (answer != TapAnswer::taken) {
    return answer;
  }
  if (tap == Tap::choose) {
    input::capture().extend_hold_back(mod, now + grace::input::kTapWaitMs + grace::input::kTapMostMs);
  }
  // Danger or a load that came in between ended none (it found no tap): it does now.
  if (!input::tap_now()) {
    stop();
  }
  return answer;
}

TapAnswer hold_back(std::uint32_t owner) noexcept {
  if (const TapAnswer first = may(owner); first != TapAnswer::taken) {
    return first;
  }
  const auto mod = static_cast<std::uint16_t>(owner);
  grace::input::Capture& capture = input::capture();
  if (const grace::input::Holder holder = capture.holder(); holder.holds() && holder.owner != mod) {
    return TapAnswer::input_held;
  }
  if (g_taps.under_way_for_another(mod)) {
    return TapAnswer::under_way;  // the lit line may still move
  }
  if (!capture.hold_back(mod, input::now_ms())) {
    return capture.withheld(0) ? TapAnswer::under_way : TapAnswer::too_many;
  }
  if (!input::tap_now()) {
    stop();
    return TapAnswer::not_now;
  }
  return TapAnswer::taken;
}

bool take(std::uint32_t owner, EndedTap& out) noexcept {
  return g_taps.take(static_cast<std::uint16_t>(owner), out);
}

void read(std::uint8_t (&keys)[256], std::int64_t now_ms) noexcept {
  if (!g_taps.under_way()) {
    return;
  }
  EndedTap over;
  if (g_taps.filter(keys, input::capture(), others_given(), now_ms, over)) {
    ended(over, now_ms);
  }
}

void tick(std::int64_t now_ms) noexcept {
  EndedTap over;
  if (g_taps.tick(now_ms, over)) {
    ended(over, now_ms);
  }
}

void stop() noexcept {
  const std::int64_t now = input::now_ms();
  EndedTap over;
  if (g_taps.stop(0, now, over)) {
    ended(over, now);
  }
  input::capture().end_hold_back(0, now);
}

void drop(std::uint32_t owner) noexcept {
  const auto mod = static_cast<std::uint16_t>(owner);
  if (mod == 0) {
    return;
  }
  const std::int64_t now = input::now_ms();
  EndedTap over;
  if (g_taps.stop(mod, now, over)) {
    ended(over, now);
  }
  input::capture().end_hold_back(mod, now);
  g_taps.take(mod, over);  // never told to the next mod given this number
  g_asked.fetch_and(~bit_of(owner), std::memory_order_acq_rel);
}

bool allowed(std::string_view id) noexcept {
  const Shared shared;
  return g_allowed != nullptr && std::find(g_allowed->begin(), g_allowed->end(), id) != g_allowed->end();
}

bool set_allowed(std::string_view id, bool on) noexcept {
  try {
    const Alone alone;
    if (g_allowed == nullptr) {
      g_allowed = new std::vector<std::string>();
    }
    const auto found = std::find(g_allowed->begin(), g_allowed->end(), id);
    if (on == (found != g_allowed->end())) {
      return true;
    }
    if (!on) {
      g_allowed->erase(found);
    } else if (g_allowed->size() >= kAllowedMax) {
      return false;
    } else {
      g_allowed->emplace_back(id);
      std::sort(g_allowed->begin(), g_allowed->end());
    }
    ++g_revision;
    return true;
  } catch (...) {
    return false;
  }
}

std::vector<std::string> allowed_ids() {
  const Shared shared;
  return g_allowed != nullptr ? *g_allowed : std::vector<std::string>();
}

std::size_t restore_allowed(const std::vector<std::string>& ids) {
  std::size_t taken = 0;
  for (const std::string& id : ids) {
    taken += !allowed(id) && set_allowed(id, true) ? 1 : 0;
  }
  return taken;
}

std::uint64_t allowed_revision() noexcept {
  const Shared shared;
  return g_revision;
}

bool listed(std::uint32_t owner, std::string_view id, std::string_view caps) noexcept {
  return names_cap(caps) || (g_asked.load(std::memory_order_acquire) & bit_of(owner)) != 0 || allowed(id);
}

}  // namespace grace::host::taps
