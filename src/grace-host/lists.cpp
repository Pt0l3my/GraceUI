// lists.cpp: the lists GraceUI draws on the mods' own panels (lists.h).
#include "lists.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <deque>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

#include "display.h"
#include "draw_atlas.h"
#include "grace/draw/tessellate.h"
#include "grace/input/holder_mail.h"
#include "grace/tokens.h"
#include "grace/view/list_view.h"
#include "hooks.h"
#include "input.h"
#include "log.h"
#include "menu.h"
#include "session.h"
#include "sheets.h"
#include "standing.h"
#include "taps.h"
#include "wake.h"

namespace grace::host::lists {
namespace {

using grace::abi::kMaxPanels;
using grace::view::Input;
using grace::view::Key;
using grace::view::ListAnswer;
using grace::view::Pointer;

static_assert(kOwner > grace::abi::kMaxConsumers && kOwner < grace::input::kMailBoxes,
              "the lists' mailbox is none of a mod's");

constexpr std::uint64_t kMailToken = 1;  // the lists' mailbox is GraceUI's for good: no connection empties it
constexpr std::size_t kWaitingMax = 64;  // what a mod's poll may leave waiting: past that the oldest choice goes
// The pad's pace, the menu's own (menu.cpp).
constexpr float kStickPress = 16384.0f;
constexpr std::int64_t kRepeatDelayMs = 400;
constexpr std::int64_t kRepeatEveryMs = 80;
constexpr std::uint32_t kPadLookMs = 16;
constexpr std::uint32_t kSheetLookMs = 50;
constexpr std::uint32_t kRestLookMs = 50;  // a screen in the world moves under a pointer that rests

// What waits for a mod's poll.
struct Said {
  GraceUiConsumer consumer = 0;
  std::uint64_t panel = 0;
  std::uint32_t kind = 0;  // GRACEUI_EVENT_LIST, _LOOK or _INPUT_ENDED
  std::uint32_t what = 0;  // GRACEUI_LIST_*, whether the turning began, or why it ended
  std::string id;
  std::uint32_t generation = 0;  // the holder it is of
  std::uint32_t order = 0;       // the holder's mail it came of (Mail::order), for a list beside its holder; else 0
};

// What a mod asked of a panel and GraceUI's thread has not taken yet.
struct Asked {
  std::uint64_t panel = 0;
  GraceUiConsumer consumer = 0;
  std::uint32_t owner = 0;
  std::optional<grace::view::ListBody> body;  // a newer list
};

struct Held {
  std::uint32_t generation = 0;
  std::uint32_t index = 0;
  std::uint64_t panel = 0;
  GraceUiConsumer consumer = 0;
  std::uint32_t owner = 0;
  bool told = false;
  std::uint32_t order = 0;  // Said::order, for what is answered now
};

struct Shared {
  std::mutex lock;  // the mods' threads and GraceUI's: never the present thread's
  std::array<Asked, kMaxPanels> asked;
  std::vector<Held> granted;  // not yet taken by GraceUI's thread; with panel 0, one that is no longer the lists'
  Held holding;               // the newest of them, as the mods' threads left it
  std::uint32_t over = 0;     // the newest holder whose mod has heard its end: nothing more of it or of one before it
  std::array<std::deque<Said>, grace::abi::kMaxConsumers + 1> said;
};

// The panels with a list, read without the lock.
constinit std::atomic<std::uint64_t> g_listed[kMaxPanels] = {};
constinit std::atomic<bool> g_any{false};  // a list was ever given: until then GraceUI's thread has nothing to do here
constinit std::atomic<std::uint32_t> g_wait{0};

// The pointer alone (D549): the panel each mod named for it, by the mod's number, and whether any ever did.
constinit std::atomic<std::uint64_t> g_pointed[grace::abi::kMaxConsumers + 1] = {};
constinit std::atomic<bool> g_any_pointed{false};
// Whose left button is down since a press the list took, and since one the holder kept: the holder's number, or 0.
constinit std::atomic<std::uint32_t> g_list_press{0};
constinit std::atomic<std::uint32_t> g_holder_press{0};
constinit std::atomic<std::uint64_t> g_holder_pressed{0};  // ... and the panel the holder had then
constinit std::atomic<bool> g_pointed_over{false};  // the pointer was on the list at the last event
constexpr std::uint32_t kAway = 1;                  // in a mail's `why`: the pointer left the list, or something covers it

Shared& shared() {
  static Shared* const s = new Shared();  // never freed: GraceUI never unloads
  return *s;
}

// GraceUI's thread's own: one list as it is shown.
struct Shown {
  std::uint64_t panel = 0;
  GraceUiConsumer consumer = 0;
  grace::view::ListView view;
  grace::view::DisplayList list;
  bool dirty = true;
  bool stands = false;  // it was drawn for a panel that stands in the world (soft edges, D519)
  int letters = 0;      // and with letters and lines of this size (D544)
  float width = 0;
  float height = 0;
  std::uint32_t layouts = 0;
  // Where the pointer last was, in the back buffer's pixels, on a list that has it (D549, D550, D554).
  bool rests = false;
  bool own = false;  // as its own panel's, and not beside another's
  float rest_x = 0;
  float rest_y = 0;
};

struct Look {
  float scale = 0;
  float high = 0;  // the display's height
  bool plain = false;
  bool clear = false;
  std::uint32_t atlas = 0;
  friend bool operator==(const Look&, const Look&) = default;
};

struct Pad {
  std::uint8_t taps = 0;        // the d-pad's presses the holder's mail told of since the last look, however short
  std::uint8_t directions = 0;  // held at the last look, with the stick's
  std::uint8_t repeat = 0;      // the one that repeats
  std::int64_t next = 0;
};

struct Own {
  std::array<Shown, kMaxPanels> shown;
  std::vector<Held> held;  // the holders whose end has not come yet, the newest last
  Pad pad;
  Look look;
  bool turning = false;  // the player turned the camera at the last look: no pointer on any list (D558)
  std::vector<grace::input::Key> hotkeys_down;  // the mods' hotkeys pressed while a list held the keyboard
};

Own& own() {
  static Own* const o = new Own();
  return *o;
}

// Under the lock.
void say_locked(Shared& s, const Held& to, std::uint32_t kind, std::uint32_t what, std::string id) {
  if (to.generation <= s.over) {
    return;  // its end was said as the next holder came (superseded): that is the last of it
  }
  if (kind == GRACEUI_EVENT_INPUT_ENDED) {
    s.over = to.generation;
  }
  std::deque<Said>& waiting = s.said[to.owner];
  if (waiting.size() >= kWaitingMax) {
    // A mod that never polls: a choice made long ago goes, never a holder's end.
    const auto old = std::find_if(waiting.begin(), waiting.end(),
                                  [](const Said& one) { return one.kind == GRACEUI_EVENT_LIST; });
    if (old == waiting.end()) {
      return;
    }
    waiting.erase(old);
  }
  waiting.push_back(Said{to.consumer, to.panel, kind, what, std::move(id), to.generation, to.order});
}

void say(const Held& to, std::uint32_t kind, std::uint32_t what, std::string id) {
  Shared& s = shared();
  {
    const std::lock_guard<std::mutex> guard(s.lock);
    say_locked(s, to, kind, what, std::move(id));
  }
  wake::signal(to.owner);
}

// What the list answers to the player's own key, button or click. `button`: it is one whose rows a button presses (D541).
void answer(const Held& held, bool button, ListAnswer&& given) {
  std::uint32_t what = 0;
  switch (given.kind) {
    case ListAnswer::Kind::none: return;
    case ListAnswer::Kind::row: what = GRACEUI_LIST_ROW; break;
    case ListAnswer::Kind::tab: what = GRACEUI_LIST_TAB; break;
    case ListAnswer::Kind::back: what = GRACEUI_LIST_BACK; break;
  }
  if (given.kind == ListAnswer::Kind::row && button) {
    taps::goods_pressed(held.consumer, held.generation);  // before its mod hears of it, which then asks for the taps (D556)
  }
  if (held.told) {
    say(held, GRACEUI_EVENT_LIST, what, std::move(given.id));
  }
}

// The menu's keys for a list (§5.3), by the virtual key.
std::optional<Key> key_of(std::uint32_t vk) noexcept {
  switch (vk) {
    case VK_UP: return Key::up;
    case VK_DOWN: return Key::down;
    case VK_LEFT: return Key::left;
    case VK_RIGHT: return Key::right;
    case VK_RETURN:
    case VK_SPACE: return Key::activate;
    case VK_ESCAPE: return Key::back;
    case 'Q': return Key::previous_tab;
    case 'E': return Key::next_tab;
    case VK_PRIOR: return Key::previous_page;
    case VK_NEXT: return Key::next_page;
    default: return std::nullopt;
  }
}

// The mod's own hotkey, pressed while its list has the keyboard: it comes to the mod as ever, before the list's own keys,
// so that the key that opened a list closes it, whichever it is. The window's rules leave hotkeys to the holder (§5.2),
// and this holder is GraceUI. True if the key was a hotkey's, its repeats and its release with it.
bool mods_hotkey(Own& o, const Held& held, const grace::input::Mail& mail) {
  const auto key = static_cast<grace::input::Key>(mail.place);
  if (key == grace::input::kNoKey) {
    return false;
  }
  grace::input::Hotkeys& hotkeys = input::hotkeys();
  const bool down = std::find(o.hotkeys_down.begin(), o.hotkeys_down.end(), key) != o.hotkeys_down.end();
  if (mail.pressed == 0) {
    if (down) {
      std::erase(o.hotkeys_down, key);
      hotkeys.released(key);
      wake::signal_owners(hotkeys.take_released_owners());
    }
    return down;
  }
  if (mail.repeat != 0) {
    return down;
  }
  const std::uint32_t id = hotkeys.match(key, static_cast<std::uint8_t>(mail.modifiers));
  if (id == 0 || hotkeys.owner_of(id) != held.owner || hotkeys.page_key(id) || !hotkeys.pressed(id)) {
    return false;
  }
  if (!down) {
    o.hotkeys_down.push_back(key);
  }
  wake::signal(held.owner);
  return true;
}

// What a holder leaves behind when it ends, or its panel's list goes: the pad at rest, and the hotkeys it pressed let go
// if they are up by now. One still down is let go by the window's rules, as any (messages.cpp).
void clear_input(Own& o) {
  for (const grace::input::Key key : o.hotkeys_down) {
    if (!input::hotkeys().key_down(key)) {
      input::hotkeys().released(key);
    }
  }
  o.hotkeys_down.clear();
  wake::signal_owners(input::hotkeys().take_released_owners());
  o.pad = Pad{};
}

// Whether a list's own holder has keys or a pad to walk it with; with the mouse alone it is pointed at, as beside another
// panel's holder (D550).
bool walks(const grace::input::Holder& holder) noexcept {
  return holder.takes(grace::input::want_keyboard) || holder.takes(grace::input::want_pad);
}

// `shown` as `held` has it, its holder's input about to reach it: the first of it may come in the very look that finds
// the holder granted, before the lists are gone through, and a view that isn't held would drop it.
void hold(Shown& shown) noexcept {
  if (!shown.view.held()) {
    shown.view.set_held(true);
    shown.dirty = true;
  }
}

void input_to(Own& o, const Held& held, const Input& in) {
  Shown& shown = o.shown[held.index];
  if (shown.panel != held.panel) {
    return;  // its list was taken away
  }
  hold(shown);
  shown.view.set_now(input::now_ms());
  answer(held, !shown.view.body().press.empty(), shown.view.input(in));
  shown.dirty = true;
}

constexpr std::array<Key, 4> kDirections = {Key::up, Key::down, Key::left, Key::right};

void direction(Own& o, const Held& held, std::uint8_t bit, bool repeat) {
  for (std::size_t i = 0; i < kDirections.size(); ++i) {
    if (bit == (1u << i)) {
      input_to(o, held, Input{kDirections[i], false, true, repeat});
    }
  }
}

// The directions held: the d-pad's, and the left stick's past half its travel, as the pad's own rules give them to the
// holder (without what was held when it began, such as a stick that walks; none for a pad pulled out, or one the mod no
// longer takes), and the repeats of the one held.
void follow_pad(Own& o, const Held& held) {
  std::uint8_t now = 0;
  const grace::input::Holder holder = input::capture().holder();
  if (grace::input::HolderPad view; holder.generation == held.generation && holder.takes(grace::input::want_pad) &&
                                    input::pads().holder_view(held.generation, view)) {
    now = static_cast<std::uint8_t>((view.pad.buttons & 0x000Fu) | (view.pad.left_y > kStickPress ? 1u : 0u) |
                                    (view.pad.left_y < -kStickPress ? 2u : 0u) |
                                    (view.pad.left_x < -kStickPress ? 4u : 0u) |
                                    (view.pad.left_x > kStickPress ? 8u : 0u));
  }
  const auto fresh = static_cast<std::uint8_t>((now | o.pad.taps) & ~o.pad.directions);
  o.pad.taps = 0;
  o.pad.directions = now;
  const std::int64_t at = input::now_ms();
  if (fresh != 0) {
    const auto first = static_cast<std::uint8_t>(fresh & (~fresh + 1u));  // of several at once, up, down, left, right
    direction(o, held, first, false);
    o.pad.repeat = first;
    o.pad.next = at + kRepeatDelayMs;
  } else if ((now & o.pad.repeat) == 0) {
    o.pad.repeat = 0;
  } else if (at >= o.pad.next) {
    direction(o, held, o.pad.repeat, true);
    o.pad.next = at + kRepeatEveryMs;
  }
}

void pad_button(Own& o, const Held& held, std::uint32_t button, bool down) {
  if (const auto way = static_cast<std::uint8_t>(button & 0x000Fu); way != 0) {
    // follow_pad's; told here too, so that a tap shorter than the time between two looks is not missed.
    o.pad.taps = static_cast<std::uint8_t>(down ? o.pad.taps | way : o.pad.taps);
    o.pad.directions = static_cast<std::uint8_t>(down ? o.pad.directions : o.pad.directions & ~way);
    return;
  }
  if (!down) {
    return;
  }
  switch (button) {
    case 0x1000: input_to(o, held, Input{Key::activate, false, true, false}); break;      // A
    case 0x2000: input_to(o, held, Input{Key::back, false, true, false}); break;          // B
    case 0x0100: input_to(o, held, Input{Key::previous_tab, false, true, false}); break;  // LB
    case 0x0200: input_to(o, held, Input{Key::next_tab, false, true, false}); break;      // RB
    default: break;
  }
}

// The pointer in the panel's own pixels, wherever the panel is; false where it is hidden, or the camera doesn't see it.
bool on_panel(const Held& held, float display_x, float display_y, float& x, float& y) noexcept {
  if (!session::panels().shown(held.consumer, held.panel)) {
    return false;  // a button let go on a list that its mod has just put away chooses nothing
  }
  if (standing::stands(held.index, held.panel)) {
    return standing::to_panel(held.index, held.panel, display_x, display_y, x, y);
  }
  grace::abi::PanelDesc desc;
  std::uint32_t index = 0;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  input::buffer_size(width, height);
  if (session::panels().find(held.consumer, held.panel, desc, index) != grace::abi::PanelResult::ok) {
    return false;
  }
  const grace::abi::Rect rect = grace::abi::place(desc, static_cast<float>(width), static_cast<float>(height));
  x = display_x - rect.x0;
  y = display_y - rect.y0;
  return true;
}

void pointer_at(Own& o, const Held& held, const grace::input::Mail& mail) {
  Shown& shown = o.shown[held.index];
  Pointer p;
  // While the player turns the camera the pointer is hidden: a button that comes up then chooses nothing (D558).
  const bool hidden = mail.button_event != 0 && input::capture().looking();
  if (hidden || !on_panel(held, mail.x, mail.y, p.x, p.y)) {
    p.x = p.y = -1;
  }
  const bool within = p.x >= 0 && p.y >= 0 && p.x < shown.width && p.y < shown.height;
  if (mail.button_event != 0) {
    if (mail.button != GRACEUI_BUTTON_LEFT || (mail.pressed != 0 && !within)) {
      return;  // a press beside the list chooses nothing
    }
    p.kind = mail.pressed != 0 ? Pointer::Kind::press : Pointer::Kind::release;
  } else if (mail.wheel_y != 0) {
    p.kind = Pointer::Kind::wheel;
    p.wheel = mail.wheel_y;
  } else {
    p.kind = Pointer::Kind::move;
  }
  shown.view.set_now(input::now_ms());
  answer(held, !shown.view.body().press.empty(), shown.view.pointer(p));
  shown.dirty = true;
}

// The pointer comes to the list by another road from now on, as its own holder's or beside another's: nothing half
// pressed or dragged goes along, since the button's end comes by the old one or not at all.
void comes_by(Shown& shown, bool own) noexcept {
  if (own != shown.own) {
    shown.own = own;
    shown.rests = false;  // dark until the pointer moves again
    shown.view.set_pointed(false);
    shown.dirty = true;
  }
}

void rest(Shown& shown, const grace::input::Mail& mail) noexcept {
  shown.rests = true;
  shown.rest_x = mail.x;
  shown.rest_y = mail.y;
}

void pointer_to(Own& o, const Held& held, const grace::input::Mail& mail) {
  if (Shown& shown = o.shown[held.index]; shown.panel == held.panel) {
    if (walks(input::capture().holder())) {
      hold(shown);
    } else {
      comes_by(shown, true);
      if (!shown.view.pointed()) {
        shown.view.set_held(false);
        shown.view.set_pointed(true);
      }
    }
    rest(shown, mail);
    pointer_at(o, held, mail);
  }
}

// The list that has the pointer alone beside `holder`, and its slot: the one its mod named, on another panel than the
// holder's; 0 for none (D549). Any thread; it never waits.
std::uint64_t beside(const grace::input::Holder& holder, std::uint32_t& index) noexcept {
  if (holder.phase != grace::input::Phase::active || holder.kind != grace::input::Kind::panel || holder.owner == 0 ||
      holder.owner > grace::abi::kMaxConsumers || !holder.takes(grace::input::want_mouse)) {
    return 0;
  }
  const std::uint64_t panel = g_pointed[holder.owner].load(std::memory_order_acquire);
  if (panel == 0 || panel == session::panel_of_holder(holder.generation)) {
    return 0;
  }
  index = static_cast<std::uint32_t>((panel & 0xFFu) - 1);
  return has_list(index, panel) ? panel : 0;
}

// What the pointer does on a list that has it alone, as pointer_took sent it.
void pointer_beside(Own& o, const grace::input::Mail& mail) {
  const grace::input::Holder holder = input::capture().holder();
  std::uint32_t index = 0;
  if (holder.generation != mail.generation || beside(holder, index) != mail.panel || mail.panel == 0) {
    return;  // the holder has ended since, or the list is another
  }
  Shown& shown = o.shown[index];
  if (shown.panel != mail.panel) {
    return;  // its list is taken with the next look (take_asked)
  }
  comes_by(shown, false);
  if (!shown.view.pointed()) {
    shown.view.set_pointed(true);
  }
  shown.dirty = true;
  if (mail.why == kAway) {
    shown.rests = false;
    shown.view.pointer(Pointer{Pointer::Kind::leave});
    return;
  }
  rest(shown, mail);
  pointer_at(o, Held{mail.generation, index, mail.panel, shown.consumer, holder.owner, true, mail.order}, mail);
}

// The pointer rests while the list under it changes, or the screen it is on moves (the player walks, the camera turns):
// what it lies on now. True if the list looks different for it.
bool still_there(Shown& shown, std::uint32_t index) {
  if (!shown.rests) {
    return false;
  }
  const Held at{0, index, shown.panel, shown.consumer, 0, false};
  float x = 0;
  float y = 0;
  // While the player turns the camera the pointer is hidden, and what comes by under it is nobody's choice; as the button
  // comes up it counts again, from where it is (D558).
  const bool on = !input::capture().looking() && on_panel(at, shown.rest_x, shown.rest_y, x, y);
  const grace::view::ListView::Under was = shown.view.under();
  shown.view.pointer_rests(on, x, y);
  return shown.view.under() != was;
}

void take_granted(Own& o) {
  Shared& s = shared();
  const std::lock_guard<std::mutex> guard(s.lock);
  for (const Held& one : s.granted) {
    // One entry a holder: asked again, it may be on another panel; given to a panel without a list, it is not ours.
    std::erase_if(o.held, [&](const Held& old) { return old.generation == one.generation; });
    if (one.panel != 0) {
      o.held.push_back(one);
    } else {
      clear_input(o);
    }
  }
  s.granted.clear();
}

void take_asked(Own& o) {
  Shared& s = shared();
  const std::lock_guard<std::mutex> guard(s.lock);
  for (std::uint32_t i = 0; i < kMaxPanels; ++i) {
    Asked& asked = s.asked[i];
    Shown& shown = o.shown[i];
    if (shown.panel != 0 && shown.panel != g_listed[i].load(std::memory_order_acquire)) {
      shown = Shown{};  // taken away, or its panel gone
    }
    if (!asked.body) {
      continue;
    }
    if (shown.panel != asked.panel) {
      shown = Shown{};
      shown.panel = asked.panel;
      shown.consumer = asked.consumer;
    }
    shown.view.set_now(input::now_ms());
    shown.view.set(std::move(*asked.body));
    asked.body.reset();
    shown.dirty = true;
  }
}

void take_mail(Own& o) {
  grace::input::HolderMail* mails = input::holder_mail();
  if (mails == nullptr) {
    return;
  }
  grace::input::Mail mail;
  std::uint32_t dropped = 0;
  for (std::size_t n = 0; n < 1024 && mails->take(kOwner, kMailToken, mail, dropped); ++n) {
    if (mail.panel != 0) {
      pointer_beside(o, mail);  // of a holder on another panel (D549)
      continue;
    }
    const auto of_it = [&](const Held& one) { return one.generation == mail.generation; };
    auto at = std::find_if(o.held.begin(), o.held.end(), of_it);
    if (at == o.held.end()) {
      take_granted(o);  // granted since the last look, with its first events already here
      at = std::find_if(o.held.begin(), o.held.end(), of_it);
      if (at == o.held.end()) {
        continue;
      }
    }
    const Held held = *at;
    switch (mail.kind) {
      case grace::input::MailKind::key:
        if (mods_hotkey(o, held, mail)) {
          break;
        }
        if (const std::optional<Key> key = mail.pressed != 0 ? key_of(mail.key) : std::nullopt;
            key && (mail.modifiers & GRACEUI_MOD_CTRL) == 0) {
          input_to(o, held, Input{*key, (mail.modifiers & GRACEUI_MOD_SHIFT) != 0, false, mail.repeat != 0});
        }
        break;
      case grace::input::MailKind::pointer: pointer_to(o, held, mail); break;
      case grace::input::MailKind::pad:
        pad_button(o, held, mail.button, mail.pressed != 0);
        follow_pad(o, held);
        break;
      case grace::input::MailKind::look:
        if (held.told) {
          say(held, GRACEUI_EVENT_LOOK, mail.pressed, {});
        }
        break;
      case grace::input::MailKind::ended: {
        clear_input(o);
        // Any before it have ended too, though a full mailbox may have lost their word: one holder at a time.
        const std::vector<Held> over(o.held.begin(), at + 1);
        o.held.erase(o.held.begin(), at + 1);
        for (const Held& one : over) {
          if (one.told) {
            say(one, GRACEUI_EVENT_INPUT_ENDED,
                one.generation == mail.generation ? mail.why : std::uint32_t{GRACEUI_CLOSED_RELEASED}, {});
          }
        }
        break;
      }
      default: break;
    }
  }
}

void lay_out(Shown& shown, std::uint32_t index, const Look& look) {
  const grace::view::Fonts* fonts = atlas::menu_fonts(look.plain, shown.stands ? shown.letters : -1);
  if (fonts == nullptr) {
    return;  // the atlas is not baked yet: it is laid out once it is
  }
  const float seen_at = shown.stands ? grace::draw::kLetters[static_cast<std::size_t>(shown.letters)] : 1.0f;  // (D544)
  shown.view.set_seen_at(seen_at);
  shown.width = std::round(shown.view.design_width() * look.scale);
  shown.view.layout(shown.width, std::round(shown.view.most_high() * look.high), look.scale, *fonts, shown.list);
  shown.height = std::ceil(shown.view.height());
  ++shown.layouts;
  grace::abi::Panels& panels = session::panels();
  grace::draw::Atlas atlas{grace::abi::kAtlasTexture, 0.0f, 0.0f};
  atlas::white_pixel(atlas.white_u, atlas.white_v);
  grace::abi::DrawListBuffers& buffers = panels.lists(index);
  const grace::abi::SpinGuard guard(buffers.writer_lock());
  grace::abi::DrawListData& out = buffers.back();
  grace::draw::tessellate(shown.list, look.clear ? grace::tokens::kClear.colour : grace::tokens::kGrace.colour, atlas,
                          out, 0, 0,
                          shown.stands ? 1.0f / seen_at : 0.0f);
  out.panel_generation = static_cast<std::uint32_t>(shown.panel >> 8);
  out.atlas_generation = atlas::generation();
  out.placed_x = 0.0f;
  out.placed_y = 0.0f;
  // Under the writer's lock, as a mod's submit is: a list its mod took away meanwhile, perhaps because of the very choice
  // this layout shows, is never drawn over what the mod draws there now. And its new size only once it is ready to be
  // seen, or a picture in between would have the old list in a panel of the new size (D534).
  if (panels.alive(index, shown.panel) && has_list(index, shown.panel) &&
      panels.set_size(shown.consumer, shown.panel, shown.width, shown.height) == grace::abi::PanelResult::ok) {
    buffers.publish();
  }
}

// Whether the back buffer's point (x, y) lies on panel `panel` of slot `index` as it is shown; `unread` where the panel is
// being moved at this moment and can't be read. Any thread; never waits.
bool lies_in(std::uint32_t index, std::uint64_t panel, float x, float y, bool unread) noexcept {
  grace::abi::PanelView view;
  if (panel == 0 || index >= kMaxPanels) {
    return false;
  }
  if (!session::panels().view(index, view)) {
    return unread;  // nothing asked under the panels' lock here, which could wait
  }
  if (view.id != panel || !view.visible) {
    return false;
  }
  if (standing::stands(index, panel)) {
    if (!standing::to_panel(index, panel, x, y, x, y)) {
      return false;
    }
  } else {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    input::buffer_size(width, height);
    const grace::abi::Rect rect = grace::abi::place(view.desc, static_cast<float>(width), static_cast<float>(height));
    x -= rect.x0;
    y -= rect.y0;
  }
  return x >= 0 && y >= 0 && x < view.desc.width && y < view.desc.height;
}

// ... and isn't covered there by the holder's own panel, whose pointer it is first.
bool lies_on(const grace::input::Holder& holder, std::uint32_t index, std::uint64_t panel, float x, float y) noexcept {
  const std::uint64_t own = session::panel_of_holder(holder.generation);
  return !lies_in(static_cast<std::uint32_t>((own & 0xFFu) - 1), own, x, y, true) && lies_in(index, panel, x, y, false);
}

void serve_all() {
  Own& o = own();
  sheets::serve();
  take_asked(o);
  take_granted(o);
  take_mail(o);
  const Held* const holder = o.held.empty() ? nullptr : &o.held.back();
  if (holder != nullptr) {
    follow_pad(o, *holder);
  }
  g_wait.store(holder != nullptr && input::capture().holder().takes(grace::input::want_pad) ? kPadLookMs : 0,
               std::memory_order_relaxed);
  const display::Snapshot size = display::read();
  if (size.height == 0 || atlas::generation() == 0) {
    return;  // nothing to lay out for yet
  }
  Look look;
  look.scale = menu::bake_scale(size.height);
  look.high = static_cast<float>(size.height);
  look.plain = menu::bake_plain();
  look.clear = menu::clear_theme();
  look.atlas = atlas::generation();
  const bool turning = input::capture().looking();  // the pointer goes, or comes back (still_there)
  const bool changed = !(look == o.look) || turning != o.turning;
  o.look = look;
  o.turning = turning;
  std::uint32_t pointed_at = 0;
  const grace::input::Holder now = input::capture().holder();
  const std::uint64_t pointed = beside(now, pointed_at);
  // ... and the holder's own, if it has the mouse alone (D550): both at once, each where the pointer is on it.
  const bool walked = holder != nullptr && walks(now);
  const std::uint64_t own_pointed =
      holder != nullptr && !walked && holder->generation == now.generation && now.holds() ? holder->panel : 0;
  bool rests = false;
  for (std::uint32_t i = 0; i < kMaxPanels; ++i) {
    Shown& shown = o.shown[i];
    if (shown.panel == 0) {
      continue;
    }
    const bool held = walked && holder->index == i && holder->panel == shown.panel;
    if (held != shown.view.held()) {
      shown.view.set_held(held);
      shown.rests = false;  // dark until the pointer moves again, as in comes_by
      shown.dirty = true;
    }
    const bool alone = !held && (pointed == shown.panel || own_pointed == shown.panel);
    comes_by(shown, alone && own_pointed == shown.panel);
    shown.rests = shown.rests && (alone || held);
    if (alone != shown.view.pointed()) {
      shown.view.set_pointed(alone);
      shown.dirty = true;
    }
    if (const bool stands = standing::stands(i, shown.panel); stands != shown.stands) {
      shown.stands = stands;
      shown.dirty = true;
    }
    if (const int letters = standing::letters(i, shown.panel); shown.stands && letters != shown.letters) {
      shown.letters = letters;
      shown.dirty = true;
    }
    if (const grace::view::ListPictures pictures = sheets::shown(shown.consumer); !(pictures == shown.view.pictures())) {
      shown.view.set_pictures(pictures);
      shown.dirty = true;
    }
    if (shown.rests && shown.stands) {
      rests = true;
      shown.dirty = still_there(shown, i) || shown.dirty;
    }
    if (shown.dirty || changed) {
      lay_out(shown, i, look);
      if (still_there(shown, i)) {
        lay_out(shown, i, look);
      }
      shown.dirty = false;
    }
  }
  static_assert(kSheetLookMs == kRestLookMs);
  const bool sheet = sheets::laid_out();  // asked in any case: no list names an older sheet now
  if ((sheet || rests) && g_wait.load(std::memory_order_relaxed) == 0) {
    g_wait.store(kSheetLookMs, std::memory_order_relaxed);
  }
}

}  // namespace

bool give(GraceUiConsumer consumer, std::uint32_t owner, std::uint32_t index, std::uint64_t panel, std::string_view json,
          std::string& why) {
  grace::view::ListBody body;
  if (!grace::view::read_list(json, body, why)) {
    return false;
  }
  Shared& s = shared();
  {
    const std::lock_guard<std::mutex> guard(s.lock);
    Asked& asked = s.asked[index];
    asked.panel = panel;
    asked.consumer = consumer;
    asked.owner = owner;
    asked.body = std::move(body);
    g_listed[index].store(panel, std::memory_order_release);
  }
  g_any.store(true, std::memory_order_release);
  hooks::wake();
  return true;
}

void take_away(std::uint32_t index, std::uint64_t panel) noexcept {
  if (index >= kMaxPanels || !has_list(index, panel)) {
    return;
  }
  Shared& s = shared();
  const std::lock_guard<std::mutex> guard(s.lock);
  if (g_listed[index].load(std::memory_order_relaxed) == panel) {
    g_listed[index].store(0, std::memory_order_release);
    s.asked[index] = Asked{};
  }
  hooks::wake();
}

void forget(GraceUiConsumer consumer, std::uint32_t owner) noexcept {
  if (!g_any.load(std::memory_order_acquire) || owner > grace::abi::kMaxConsumers) {
    return;
  }
  Shared& s = shared();
  const std::lock_guard<std::mutex> guard(s.lock);
  for (std::uint32_t i = 0; i < kMaxPanels; ++i) {
    if (s.asked[i].consumer == consumer && s.asked[i].panel != 0) {
      g_listed[i].store(0, std::memory_order_release);
      s.asked[i] = Asked{};
    }
  }
  s.said[owner].clear();
  g_pointed[owner].store(0, std::memory_order_release);
  hooks::wake();
}

void point_at(std::uint32_t owner, std::uint64_t panel) noexcept {
  if (owner > grace::abi::kMaxConsumers) {
    return;
  }
  if (panel != 0) {
    try {
      input::holder_mail()->open_box(kOwner, kMailToken);
    } catch (...) {
      return;  // no memory for the lists' mailbox: the pointer stays the holder's
    }
  }
  g_pointed[owner].store(panel, std::memory_order_release);
  if (panel != 0) {
    g_any_pointed.store(true, std::memory_order_release);
  }
  hooks::wake();
}

bool any_pointed() noexcept { return g_any_pointed.load(std::memory_order_acquire); }

bool pointer_took(const grace::input::Mail& mail) noexcept {
  if (mail.kind != grace::input::MailKind::pointer || mail.generation == 0) {
    return false;
  }
  const grace::input::Holder holder = input::capture().holder();
  std::uint32_t index = 0;
  const std::uint64_t panel = holder.generation == mail.generation ? beside(holder, index) : 0;
  const auto send = [&](bool away) {
    grace::input::Mail told = mail;
    told.panel = panel;
    told.why = away ? kAway : 0;
    input::holder_mail()->post_window(kOwner, kMailToken, told);
  };
  const bool left = mail.button_event != 0 && mail.button == GRACEUI_BUTTON_LEFT;
  if (left && mail.pressed == 0) {
    const bool holders = g_holder_press.exchange(0, std::memory_order_relaxed) == mail.generation;
    if (g_list_press.exchange(0, std::memory_order_relaxed) != mail.generation) {
      // Pressed on the holder's own list, and the mod has since taken its hold to another panel: GraceUI took the press
      // for that list, so its end is no news to the mod either.
      const std::uint64_t then = g_holder_pressed.load(std::memory_order_relaxed);
      return holders && then != 0 && then != session::panel_of_holder(mail.generation) &&
             has_list(static_cast<std::uint32_t>((then & 0xFFu) - 1), then);
    }
    if (panel != 0) {
      send(false);
    }
    return true;  // the holder never heard of the press
  }
  const bool its = g_list_press.load(std::memory_order_relaxed) == mail.generation;  // pressed there: a drag goes on
  const bool over = panel != 0 && g_holder_press.load(std::memory_order_relaxed) != mail.generation &&
                    lies_on(holder, index, panel, mail.x, mail.y);
  if (mail.button_event != 0) {
    if (left && !over) {
      g_holder_pressed.store(session::panel_of_holder(mail.generation), std::memory_order_relaxed);
      g_holder_press.store(mail.generation, std::memory_order_relaxed);
      g_list_press.store(0, std::memory_order_relaxed);  // whose release never came
    }
    if (!left || !over) {
      return false;
    }
    g_list_press.store(mail.generation, std::memory_order_relaxed);
    send(false);
    return true;
  }
  if (mail.wheel_x != 0.0f || mail.wheel_y != 0.0f) {
    if (over) {
      send(false);
    }
    return over;
  }
  // A move: the holder hears each, so that what of its own was under the pointer goes dark.
  const bool was = g_pointed_over.exchange(over || its, std::memory_order_relaxed);  // a drag's end beside it is told too
  if (panel != 0 && (over || was || its)) {
    send(!over && !its);
  }
  return false;
}

void granted(GraceUiConsumer consumer, std::uint32_t owner, std::uint32_t index, std::uint64_t panel,
             std::uint32_t generation, bool told) {
  Shared& s = shared();
  {
    const std::lock_guard<std::mutex> guard(s.lock);
    // Asked again without the flag, or given a list while its mod heard its events: the mod still does.
    told = told || (s.holding.generation == generation
                        ? s.holding.told
                        : input::holder_mail()->active_for(static_cast<std::uint16_t>(owner), generation));
    s.holding = Held{generation, index, panel, consumer, owner, told};
    s.granted.push_back(s.holding);
  }
  input::holder_mail()->enable(kOwner, kMailToken, generation);
  input::holder_mail_enabled(generation);
  hooks::wake();
}

void superseded(std::uint32_t generation) {
  if (!g_any.load(std::memory_order_acquire)) {
    return;
  }
  Shared& s = shared();
  std::uint32_t owner = 0;
  {
    const std::lock_guard<std::mutex> guard(s.lock);
    const Held was = s.holding;
    if (was.panel == 0 || was.generation >= generation) {
      return;
    }
    s.holding = Held{};
    if (was.told && was.generation > s.over) {
      const grace::input::LastClose last = input::capture().last_close();
      const bool its = last.holder.generation == was.generation && last.why != grace::input::Closed::none;
      say_locked(s, was, GRACEUI_EVENT_INPUT_ENDED,
                 its ? static_cast<std::uint32_t>(last.why) : std::uint32_t{GRACEUI_CLOSED_RELEASED}, {});
      owner = was.owner;
    }
  }
  if (owner != 0) {
    wake::signal(owner);
  }
}

grace::input::Before waiting_of(GraceUiConsumer consumer, std::uint32_t owner) noexcept {
  if (!g_any.load(std::memory_order_acquire) || owner > grace::abi::kMaxConsumers) {
    return {};
  }
  Shared& s = shared();
  const std::lock_guard<std::mutex> guard(s.lock);
  for (const Said& one : s.said[owner]) {
    if (one.consumer == consumer) {
      return {one.generation, one.order};
    }
  }
  return {};
}

bool let_go(std::uint32_t generation) {
  if (!g_any.load(std::memory_order_acquire)) {
    return false;
  }
  Shared& s = shared();
  const std::lock_guard<std::mutex> guard(s.lock);
  if (s.holding.generation != generation || s.holding.panel == 0) {
    return false;
  }
  const bool told = s.holding.told;
  s.holding = Held{};
  Held gone;
  gone.generation = generation;
  s.granted.push_back(gone);
  hooks::wake();
  return told;
}

bool take(GraceUiConsumer consumer, std::uint32_t owner, GraceUiEvent& out, GraceUiStatus& status) noexcept {
  if (!g_any.load(std::memory_order_acquire) || owner > grace::abi::kMaxConsumers) {
    return false;
  }
  Shared& s = shared();
  const std::lock_guard<std::mutex> guard(s.lock);
  std::deque<Said>& waiting = s.said[owner];
  while (!waiting.empty() && waiting.front().consumer != consumer) {
    waiting.pop_front();  // an earlier mod's of this number
  }
  if (waiting.empty()) {
    return false;
  }
  const Said& next = waiting.front();
  out.kind = next.kind;
  out.panel_id = next.kind == GRACEUI_EVENT_LIST ? next.panel : 0;  // a holder's own events name no panel
  if (next.kind == GRACEUI_EVENT_INPUT_ENDED) {
    out.why = next.what;
  } else if (next.kind == GRACEUI_EVENT_LOOK) {
    out.pressed = next.what;
  } else {
    out.list_event = next.what;
    out.frame_length = next.id.size();
    if (next.id.size() > out.frame_capacity) {
      status = GRACEUI_FULL;  // it waits for a buffer that holds it
      return true;
    }
    if (!next.id.empty()) {
      std::memcpy(out.frame, next.id.data(), next.id.size());  // SAFETY: the mod's buffer, of frame_capacity bytes
    }
  }
  waiting.pop_front();
  status = GRACEUI_OK;
  return true;
}

bool has_list(std::uint32_t index, std::uint64_t panel) noexcept {
  return index < kMaxPanels && panel != 0 && g_listed[index].load(std::memory_order_acquire) == panel;
}

void wanted() noexcept { g_any.store(true, std::memory_order_release); }

void serve() noexcept {
  if (!g_any.load(std::memory_order_acquire)) {
    return;
  }
  try {
    serve_all();
  } catch (...) {
    g_wait.store(0, std::memory_order_relaxed);
    log_line("a mod's list could not be laid out: no memory for it");
  }
}

std::uint32_t wait_ms() noexcept { return g_wait.load(std::memory_order_relaxed); }

#if defined(GRACEUI_TEST_EXPORTS)
// On GraceUI's thread's own state, read while it sleeps: a test asks between its inputs, never beside them.
bool test_view(std::uint32_t index, std::uint64_t panel, TestView& out) noexcept {
  out = TestView{};
  if (!has_list(index, panel)) {
    return false;
  }
  const Shown& shown = own().shown[index];
  if (shown.panel != panel) {
    return false;
  }
  out.list = shown.layouts != 0 ? 1 : 0;
  out.held = shown.view.held() ? 1 : shown.view.pointed() ? 2 : 0;
  out.width = shown.width;
  out.height = shown.height;
  out.scroll = shown.view.scroll();
  out.layouts = shown.layouts;
  const std::string_view focused = shown.view.focused();
  std::memcpy(out.focused, focused.data(), std::min(focused.size(), sizeof out.focused - 1));
  if (const std::size_t row = shown.view.under().row; row < shown.view.body().rows.size()) {
    const std::string& id = shown.view.body().rows[row].id;
    std::memcpy(out.under, id.data(), std::min(id.size(), sizeof out.under - 1));
  }
  return true;
}

bool test_box(std::uint32_t index, std::uint64_t panel, const char* id, float (&out)[4]) noexcept {
  if (!has_list(index, panel) || own().shown[index].panel != panel || id == nullptr) {
    return false;
  }
  const grace::view::ListView& view = own().shown[index].view;
  std::optional<grace::view::Rect> box =
      std::string_view(id) == "*button" ? view.button_box() : view.row_box(id);  // its foot's button (D541)
  if (!box) {
    box = view.tab_box(id);
  }
  if (!box) {
    return false;
  }
  out[0] = box->x;
  out[1] = box->y;
  out[2] = box->w;
  out[3] = box->h;
  return true;
}
#endif

}  // namespace grace::host::lists
