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
              static_cast<unsigned>(Tap::choose) == GRACEUI_TAP_CHOOSE &&
              static_cast<unsigned>(Tap::talk) == GRACEUI_TAP_TALK && static_cast<unsigned>(Tap::left) == GRACEUI_TAP_LEFT &&
              static_cast<unsigned>(Tap::right) == GRACEUI_TAP_RIGHT && static_cast<unsigned>(Tap::back) == GRACEUI_TAP_BACK &&
              static_cast<unsigned>(Tap::previous_kind) == GRACEUI_TAP_PREVIOUS_KIND &&
              static_cast<unsigned>(Tap::next_kind) == GRACEUI_TAP_NEXT_KIND);
static_assert(static_cast<unsigned>(TapAnswer::taken) == GRACEUI_TAP_TAKEN &&
              static_cast<unsigned>(TapAnswer::not_allowed) == GRACEUI_TAP_NOT_ALLOWED &&
              static_cast<unsigned>(TapAnswer::input_held) == GRACEUI_TAP_INPUT_HELD &&
              static_cast<unsigned>(TapAnswer::player) == GRACEUI_TAP_PLAYER &&
              static_cast<unsigned>(TapAnswer::under_way) == GRACEUI_TAP_UNDER_WAY &&
              static_cast<unsigned>(TapAnswer::not_held_back) == GRACEUI_TAP_NOT_HELD_BACK &&
              static_cast<unsigned>(TapAnswer::too_many) == GRACEUI_TAP_TOO_MANY &&
              static_cast<unsigned>(TapAnswer::not_now) == GRACEUI_TAP_NOT_NOW &&
              static_cast<unsigned>(TapAnswer::no_press) == GRACEUI_TAP_NO_PRESS);
static_assert(static_cast<unsigned>(TapEnd::given) == GRACEUI_TAP_END_GIVEN &&
              static_cast<unsigned>(TapEnd::player) == GRACEUI_TAP_END_PLAYER &&
              static_cast<unsigned>(TapEnd::unread) == GRACEUI_TAP_END_UNREAD &&
              static_cast<unsigned>(TapEnd::stopped) == GRACEUI_TAP_END_STOPPED);
static_assert(grace::input::kTapOwners == GRACEUI_MODS_MAX + 1);

constinit grace::input::ListTaps g_taps;
constinit grace::input::GoodsPass g_pass;  // the player's press of a list's button, which taps on a page of goods go by
// The mods that asked while the player had not allowed them, one bit each: told to the player once a connection.
constinit std::atomic<std::uint32_t> g_asked{0};
constinit std::atomic<std::uint32_t> g_asked_goods{0};

// The allowed ids, under a lock that no reader of the game's input ever takes.
constinit SRWLOCK g_lock = SRWLOCK_INIT;
constinit std::vector<std::string>* g_granted[3] = {};  // by Grant: made at the first id; never destroyed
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

bool names_cap(std::string_view caps, std::string_view cap) noexcept {
  for (std::size_t at = 0; at < caps.size();) {
    const std::size_t end = std::min(caps.find(' ', at), caps.size());
    if (caps.substr(at, end - at) == cap) {
      return true;
    }
    at = end + 1;
  }
  return false;
}

// Under the lock, shared or alone.
bool has_locked(Grant grant, std::string_view id) noexcept {
  const std::vector<std::string>* const ids = g_granted[static_cast<std::size_t>(grant)];
  return ids != nullptr && std::find(ids->begin(), ids->end(), id) != ids->end();
}

// What both asks weigh first: taken, or why not.
TapAnswer may(std::uint32_t owner) noexcept {
  grace::abi::ConsumerInfo info;
  if (!session::consumers().info_of(owner, info)) {
    return TapAnswer::not_now;
  }
  if (!allowed(info.id, info.caps)) {
    const std::uint32_t bit = bit_of(owner);
    if ((g_asked.fetch_or(bit, std::memory_order_acq_rel) & bit) == 0) {
      session::own_notice(session::kOwnKeyTaps, GRACEUI_TONE_NORMAL,
                          wants_talk(info.caps) ? "%s would like to begin talks and answer the game's lists for you. You "
                                                  "can allow it in the menu: GraceUI, Installed mods."
                                                : "%s would like to answer the game's lists for you. You can allow it in "
                                                  "the menu: GraceUI, Installed mods.",
                          info.name);
      log_line("%s asked for a tap for the game's list, which the player has not allowed it", info.id);
      hooks::wake();  // the Installed mods page lists it
    }
    return TapAnswer::not_allowed;
  }
  return input::tap_now() ? TapAnswer::taken : TapAnswer::not_now;
}

// The same for a tap on a page of goods: the mod's own switch for it, and the player's press, in `press`.
TapAnswer may_on_goods(std::uint32_t owner, std::int64_t now_ms, std::uint64_t& press) noexcept {
  grace::abi::ConsumerInfo info;
  if (!session::consumers().info_of(owner, info)) {
    return TapAnswer::not_now;
  }
  if (!wants_goods(info.caps) || !goods_allowed(info.id)) {
    const std::uint32_t bit = bit_of(owner);
    if ((g_asked_goods.fetch_or(bit, std::memory_order_acq_rel) & bit) == 0) {
      if (wants_goods(info.caps)) {
        session::own_notice(session::kOwnKeyGoods, GRACEUI_TONE_NORMAL,
                            "%s would like to buy and sell for you when you press its button for it. You can allow it in "
                            "the menu: GraceUI, Installed mods.",
                            info.name);
      }
      log_line("%s asked for a tap on a page of goods, which the player has not allowed it", info.id);
      hooks::wake();
    }
    return TapAnswer::not_allowed;
  }
  if (!input::tap_now()) {
    return TapAnswer::not_now;
  }
  press = g_pass.press_for(static_cast<std::uint16_t>(owner), now_ms);
  return press != 0 ? TapAnswer::taken : TapAnswer::no_press;
}

const char* tap_word(Tap tap) noexcept {
  switch (tap) {
    case Tap::up: return "up";
    case Tap::down: return "down";
    case Tap::talk: return "talk";
    case Tap::left: return "left";
    case Tap::right: return "right";
    case Tap::back: return "back";
    case Tap::previous_kind: return "the kind before";
    case Tap::next_kind: return "the next kind";
    case Tap::choose:
    case Tap::none: break;
  }
  return "choose";
}

// A tap ended: its mod's poll has it, the choice's holding back ends with it, and the log has a line. Any thread.
void ended(const EndedTap& tap, std::int64_t now_ms) noexcept {
  if (grace::input::decides(tap.tap)) {
    input::capture().end_hold_back(tap.owner, now_ms);
  }
  if (tap.end != TapEnd::given) {
    g_pass.close(tap.owner);  // whatever ends one early ends all that the player's press went for (D556)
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

TapAnswer ask(std::uint32_t owner, Tap tap, grace::input::Key key, bool goods, std::uint32_t& serial) noexcept {
  std::uint64_t press = 0;
  if (const TapAnswer first = goods ? may_on_goods(owner, input::now_ms(), press) : may(owner);
      first != TapAnswer::taken) {
    return first;
  }
  if (grace::abi::ConsumerInfo info;
      tap == Tap::talk && !(session::consumers().info_of(owner, info) && wants_talk(info.caps))) {
    return TapAnswer::not_allowed;  // the player was never told that it would
  }
  const auto mod = static_cast<std::uint16_t>(owner);
  const std::int64_t now = input::now_ms();
  const bool player = others_given() || input::keyboard().given(now);
  if (goods && player) {
    g_pass.close(mod);  // on a page of goods also what came just before the holding back: it may have moved the light
    return TapAnswer::player;
  }
  const bool spends = goods && tap == Tap::choose;
  if (spends && !g_pass.take_choice(press, now)) {
    return TapAnswer::no_press;  // both have been made: another piece takes another press
  }
  const TapAnswer answer = g_taps.ask(mod, tap, key, input::capture(), player, now, serial, press);
  if (answer != TapAnswer::taken) {
    if (spends) {
      g_pass.give_back(press);
    }
    return answer;
  }
  if (grace::input::decides(tap)) {
    input::capture().extend_hold_back(mod, now + grace::input::kTapWaitMs + grace::input::kTapMostMs);
  }
  // Danger or a load that came in between ended none (it found no tap): it does now.
  if (!input::tap_now()) {
    stop();
  }
  return answer;
}

void goods_pressed(GraceUiConsumer consumer, std::uint32_t generation) noexcept {
  g_pass.close(0);  // the player has done something else: an earlier press, of whosever button, goes for nothing more
  const std::uint32_t owner = session::consumers().owner_of(consumer);
  grace::abi::ConsumerInfo info;
  if (owner == 0 || !session::consumers().info_of(owner, info) || !wants_goods(info.caps) || !goods_allowed(info.id)) {
    return;
  }
  g_pass.pressed(static_cast<std::uint16_t>(owner), input::now_ms());
  // Pressed and only now answered, perhaps: the danger, the window left, the switch or the mod's end that came in between
  // found nothing to close. Each of them writes its word before it closes, and this reads them after it opened, so one of
  // the two sees the other.
  const grace::input::Holder holder = input::capture().holder();
  if (!input::tap_now() || !holder.holds() || holder.generation != generation || !goods_allowed(info.id) ||
      session::consumers().owner_of(consumer) != owner) {
    g_pass.close(0);
    return;
  }
  log_line("%s: the player pressed the button of its list; its taps on a page of goods are taken for %d s, %u of them a "
           "choice",
           info.id, static_cast<int>(grace::input::kGoodsMs / 1000), static_cast<unsigned>(grace::input::kGoodsChoices));
}

// hold_back_player for a mod that the player allowed goods and no lists goes by the goods' rules.
TapAnswer may_hold_back(std::uint32_t owner) noexcept {
  grace::abi::ConsumerInfo info;
  std::uint64_t press = 0;
  return session::consumers().info_of(owner, info) && !allowed(info.id, info.caps) && wants_goods(info.caps) &&
                 goods_allowed(info.id)
             ? may_on_goods(owner, input::now_ms(), press)
             : may(owner);
}

TapAnswer hold_back(std::uint32_t owner) noexcept {
  if (const TapAnswer first = may_hold_back(owner); first != TapAnswer::taken) {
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
  if (g_pass.press() != 0 &&
      (others_given() || input::capture().turns_camera() ||
       std::any_of(std::begin(keys), std::end(keys), [](std::uint8_t key) { return (key & 0x80u) != 0; }))) {
    g_pass.close(0);  // the player does something in the game themselves: it is theirs again (D556)
  }
  if (!g_taps.under_way()) {
    return;
  }
  EndedTap over;
  if (g_taps.filter(keys, input::capture(), others_given(), now_ms, over, g_pass.press())) {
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
  std::atomic_thread_fence(std::memory_order_seq_cst);  // its caller's word first (goods_pressed)
  g_pass.close(0);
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
  g_pass.close(mod);
  if (g_taps.stop(mod, now, over)) {
    ended(over, now);
  }
  input::capture().end_hold_back(mod, now);
  g_taps.take(mod, over);  // never told to the next mod given this number
  g_asked.fetch_and(~bit_of(owner), std::memory_order_acq_rel);
  g_asked_goods.fetch_and(~bit_of(owner), std::memory_order_acq_rel);
}

void goods_off(std::uint32_t owner) noexcept {
  std::atomic_thread_fence(std::memory_order_seq_cst);
  g_pass.close(static_cast<std::uint16_t>(owner));
}

bool wants_talk(std::string_view caps) noexcept { return names_cap(caps, GRACEUI_CAP_TAP_TALK); }

bool wants_goods(std::string_view caps) noexcept { return names_cap(caps, GRACEUI_CAP_TAP_GOODS); }

bool goods_allowed(std::string_view id) noexcept {
  const Shared shared;
  return has_locked(Grant::goods, id);
}

bool goods_listed(std::string_view id, std::string_view caps) noexcept { return wants_goods(caps) || goods_allowed(id); }

bool allowed(std::string_view id, std::string_view caps) noexcept {
  const Shared shared;
  return has_locked(Grant::lists, id) && (!wants_talk(caps) || has_locked(Grant::talk, id));
}

bool set_granted(Grant grant, std::string_view id, bool on) noexcept {
  try {
    const Alone alone;
    std::vector<std::string>*& ids = g_granted[static_cast<std::size_t>(grant)];
    if (ids == nullptr) {
      ids = new std::vector<std::string>();
    }
    const auto found = std::find(ids->begin(), ids->end(), id);
    if (on == (found != ids->end())) {
      return true;
    }
    if (!on) {
      ids->erase(found);
    } else if (ids->size() >= kAllowedMax) {
      return false;
    } else {
      ids->emplace_back(id);
      std::sort(ids->begin(), ids->end());
    }
    ++g_revision;
    return true;
  } catch (...) {
    return false;
  }
}

bool set_allowed(std::string_view id, std::string_view caps, bool on) noexcept {
  // Off takes both away; on gives what the page names for this mod, and no more.
  const bool talk = set_granted(Grant::talk, id, on && wants_talk(caps));
  return set_granted(Grant::lists, id, on) && talk;
}

std::vector<std::string> granted_ids(Grant grant) {
  const Shared shared;
  const std::vector<std::string>* const ids = g_granted[static_cast<std::size_t>(grant)];
  return ids != nullptr ? *ids : std::vector<std::string>();
}

std::size_t restore_granted(Grant grant, const std::vector<std::string>& ids) {
  std::size_t taken = 0;
  for (const std::string& id : ids) {
    const bool had = [&] {
      const Shared shared;
      return has_locked(grant, id);
    }();
    taken += !had && set_granted(grant, id, true) ? 1 : 0;
  }
  return taken;
}

std::uint64_t allowed_revision() noexcept {
  const Shared shared;
  return g_revision;
}

bool listed(std::uint32_t owner, std::string_view id, std::string_view caps) noexcept {
  if (names_cap(caps, GRACEUI_CAP_LIST_TAPS) || (g_asked.load(std::memory_order_acquire) & bit_of(owner)) != 0) {
    return true;
  }
  const Shared shared;
  return has_locked(Grant::lists, id);
}

}  // namespace grace::host::taps
