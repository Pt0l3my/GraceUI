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
#include "standing.h"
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

constexpr float kWidth = 460.0f;    // of a list, in design pixels
constexpr float kMostHigh = 0.46f;  // of the display's height
constexpr std::uint64_t kMailToken = 1;  // the lists' mailbox is GraceUI's for good: no connection empties it
constexpr std::size_t kWaitingMax = 64;  // what a mod's poll may leave waiting: past that the oldest choice goes
// The pad's pace, the menu's own (menu.cpp).
constexpr float kStickPress = 16384.0f;
constexpr std::int64_t kRepeatDelayMs = 400;
constexpr std::int64_t kRepeatEveryMs = 80;
constexpr std::uint32_t kPadLookMs = 16;

// What waits for a mod's poll.
struct Said {
  GraceUiConsumer consumer = 0;
  std::uint64_t panel = 0;
  std::uint32_t kind = 0;  // GRACEUI_EVENT_LIST or _INPUT_ENDED
  std::uint32_t what = 0;  // GRACEUI_LIST_*, or why it ended
  std::string id;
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
};

struct Shared {
  std::mutex lock;  // the mods' threads and GraceUI's: never the present thread's
  std::array<Asked, kMaxPanels> asked;
  std::vector<Held> granted;  // not yet taken by GraceUI's thread
  std::array<std::deque<Said>, grace::abi::kMaxConsumers + 1> said;
};

// The panels with a list, and the size GraceUI gave each, read without the lock.
constinit std::atomic<std::uint64_t> g_listed[kMaxPanels] = {};
constinit std::atomic<float> g_width[kMaxPanels] = {};
constinit std::atomic<float> g_height[kMaxPanels] = {};
constinit std::atomic<bool> g_any{false};  // a list was ever given: until then GraceUI's thread has nothing to do here
constinit std::atomic<std::uint32_t> g_wait{0};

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
  float width = 0;
  float height = 0;
  std::uint32_t layouts = 0;
};

struct Look {
  float scale = 0;
  float most = 0;
  bool plain = false;
  bool clear = false;
  std::uint32_t atlas = 0;
  friend bool operator==(const Look&, const Look&) = default;
};

struct Pad {
  std::uint32_t generation = 0;  // the holder it is looked at for
  std::uint8_t inert = 0;       // what the stick held when that holder began: nothing until it is let go (invariant 8)
  std::uint8_t buttons = 0;     // the d-pad's directions held, as the holder's mail tells them
  std::uint8_t directions = 0;  // with the stick's
  std::uint8_t repeat = 0;      // the one that repeats
  std::int64_t next = 0;
};

struct Own {
  std::array<Shown, kMaxPanels> shown;
  std::vector<Held> held;  // the holders whose end has not come yet, the newest last
  Pad pad;
  Look look;
  std::vector<grace::input::Key> hotkeys_down;  // the mods' hotkeys pressed while a list held the keyboard
};

Own& own() {
  static Own* const o = new Own();
  return *o;
}

void say(const Held& to, std::uint32_t kind, std::uint32_t what, std::string id) {
  Shared& s = shared();
  {
    const std::lock_guard<std::mutex> guard(s.lock);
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
    waiting.push_back(Said{to.consumer, to.panel, kind, what, std::move(id)});
  }
  wake::signal(to.owner);
}

void answer(const Held& held, ListAnswer&& given) {
  std::uint32_t what = 0;
  switch (given.kind) {
    case ListAnswer::Kind::none: return;
    case ListAnswer::Kind::row: what = GRACEUI_LIST_ROW; break;
    case ListAnswer::Kind::tab: what = GRACEUI_LIST_TAB; break;
    case ListAnswer::Kind::back: what = GRACEUI_LIST_BACK; break;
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

grace::input::Key place_of(std::uint32_t vk) noexcept {
  const UINT scan = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC_EX);
  return grace::input::key_from_message((scan & 0xFFu) << 16 | ((scan & 0xFF00u) != 0 ? 1u << 24 : 0u), vk);
}

// The mod's own hotkey, pressed while its list has the keyboard: it comes to the mod as ever, so that the key that
// opened a list closes it. The window's rules leave hotkeys to the holder (§5.2), and this holder is GraceUI.
void mods_hotkey(Own& o, const Held& held, const grace::input::Mail& mail) {
  const grace::input::Key key = place_of(mail.key);
  if (key == grace::input::kNoKey) {
    return;
  }
  grace::input::Hotkeys& hotkeys = input::hotkeys();
  if (mail.pressed == 0) {
    if (std::erase(o.hotkeys_down, key) != 0) {
      hotkeys.released(key);
      wake::signal_owners(hotkeys.take_released_owners());
    }
    return;
  }
  if (mail.repeat != 0) {
    return;
  }
  const std::uint32_t id = hotkeys.match(key, static_cast<std::uint8_t>(mail.modifiers));
  if (id != 0 && hotkeys.owner_of(id) == held.owner && !hotkeys.page_key(id) && hotkeys.pressed(id)) {
    o.hotkeys_down.push_back(key);
    wake::signal(held.owner);
  }
}

void input_to(Own& o, const Held& held, const Input& in) {
  Shown& shown = o.shown[held.index];
  if (shown.panel != held.panel) {
    return;  // its list was taken away
  }
  answer(held, shown.view.input(in));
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

// The d-pad's directions with the left stick's past half its travel, and the repeats of the one held.
void follow_pad(Own& o, const Held& held) {
  std::uint8_t now = o.pad.buttons;
  if (grace::input::HolderPad view; input::pads().holder_view(held.generation, view)) {
    const auto stick = static_cast<std::uint8_t>(
        (view.pad.left_y > kStickPress ? 1 : 0) | (view.pad.left_y < -kStickPress ? 2 : 0) |
        (view.pad.left_x < -kStickPress ? 4 : 0) | (view.pad.left_x > kStickPress ? 8 : 0));
    if (o.pad.generation != held.generation) {
      o.pad.generation = held.generation;
      o.pad.inert = stick;  // walking up to somebody turns no row
    }
    o.pad.inert = static_cast<std::uint8_t>(o.pad.inert & stick);
    now = static_cast<std::uint8_t>(now | (stick & ~o.pad.inert));
  }
  const auto fresh = static_cast<std::uint8_t>(now & ~o.pad.directions);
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
  if ((button & 0x000Fu) != 0) {
    o.pad.buttons = static_cast<std::uint8_t>(down ? o.pad.buttons | button : o.pad.buttons & ~button);
    return;  // follow_pad's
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

// The pointer in the panel's own pixels, wherever the panel is.
bool on_panel(const Held& held, float display_x, float display_y, float& x, float& y) noexcept {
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

void pointer_to(Own& o, const Held& held, const grace::input::Mail& mail) {
  Shown& shown = o.shown[held.index];
  if (shown.panel != held.panel) {
    return;
  }
  Pointer p;
  if (!on_panel(held, mail.x, mail.y, p.x, p.y)) {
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
  answer(held, shown.view.pointer(p));
  shown.dirty = true;
}

void take_granted(Own& o) {
  Shared& s = shared();
  const std::lock_guard<std::mutex> guard(s.lock);
  o.held.insert(o.held.end(), s.granted.begin(), s.granted.end());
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
        if (const std::optional<Key> key = mail.pressed != 0 ? key_of(mail.key) : std::nullopt;
            key && (mail.modifiers & GRACEUI_MOD_CTRL) == 0) {
          input_to(o, held, Input{*key, (mail.modifiers & GRACEUI_MOD_SHIFT) != 0, false, mail.repeat != 0});
        } else {
          mods_hotkey(o, held, mail);
        }
        break;
      case grace::input::MailKind::pointer: pointer_to(o, held, mail); break;
      case grace::input::MailKind::pad:
        pad_button(o, held, mail.button, mail.pressed != 0);
        follow_pad(o, held);
        break;
      case grace::input::MailKind::ended:
        for (const grace::input::Key key : o.hotkeys_down) {
          input::hotkeys().released(key);  // still down, perhaps: nobody tells of its end from here on
        }
        o.hotkeys_down.clear();
        wake::signal_owners(input::hotkeys().take_released_owners());
        o.held.erase(at);
        o.pad = Pad{};
        if (held.told) {
          say(held, GRACEUI_EVENT_INPUT_ENDED, mail.why, {});
        }
        break;
      default: break;
    }
  }
}

void lay_out(Shown& shown, std::uint32_t index, const Look& look) {
  const grace::view::Fonts* fonts = atlas::menu_fonts(look.plain);
  if (fonts == nullptr) {
    return;  // the atlas is not baked yet: it is laid out once it is
  }
  shown.width = std::round(kWidth * look.scale);
  shown.view.layout(shown.width, look.most, look.scale, *fonts, shown.list);
  shown.height = std::ceil(shown.view.height());
  ++shown.layouts;
  g_width[index].store(shown.width, std::memory_order_relaxed);
  g_height[index].store(shown.height, std::memory_order_relaxed);
  grace::abi::Panels& panels = session::panels();
  grace::abi::PanelDesc desc;
  std::uint32_t slot = 0;
  if (panels.find(shown.consumer, shown.panel, desc, slot) != grace::abi::PanelResult::ok) {
    return;  // its panel went meanwhile
  }
  if (desc.width != shown.width || desc.height != shown.height) {
    desc.width = shown.width;
    desc.height = shown.height;
    panels.set_bounds(shown.consumer, shown.panel, desc);
  }
  grace::draw::Atlas atlas{grace::abi::kAtlasTexture, 0.0f, 0.0f};
  atlas::white_pixel(atlas.white_u, atlas.white_v);
  grace::abi::DrawListBuffers& buffers = panels.lists(index);
  const grace::abi::SpinGuard guard(buffers.writer_lock());
  if (!panels.alive(index, shown.panel)) {
    return;
  }
  grace::abi::DrawListData& out = buffers.back();
  grace::draw::tessellate(shown.list, look.clear ? grace::tokens::kClear.colour : grace::tokens::kGrace.colour, atlas,
                          out, 0, 0, shown.stands);
  out.panel_generation = static_cast<std::uint32_t>(shown.panel >> 8);
  out.atlas_generation = atlas::generation();
  out.placed_x = 0.0f;
  out.placed_y = 0.0f;
  buffers.publish();
}

void serve_all() {
  Own& o = own();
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
  look.most = std::round(kMostHigh * static_cast<float>(size.height));
  look.plain = menu::bake_plain();
  look.clear = menu::clear_theme();
  look.atlas = atlas::generation();
  const bool changed = !(look == o.look);
  o.look = look;
  for (std::uint32_t i = 0; i < kMaxPanels; ++i) {
    Shown& shown = o.shown[i];
    if (shown.panel == 0) {
      continue;
    }
    const bool held = holder != nullptr && holder->index == i && holder->panel == shown.panel;
    if (held != shown.view.held()) {
      shown.view.set_held(held);
      shown.dirty = true;
    }
    if (const bool stands = standing::stands(i, shown.panel); stands != shown.stands) {
      shown.stands = stands;
      shown.dirty = true;
    }
    if (shown.dirty || changed) {
      lay_out(shown, i, look);
      shown.dirty = false;
    }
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
    if (g_listed[index].exchange(panel, std::memory_order_acq_rel) != panel) {
      g_width[index].store(0, std::memory_order_relaxed);
      g_height[index].store(0, std::memory_order_relaxed);
    }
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
  hooks::wake();
}

void granted(GraceUiConsumer consumer, std::uint32_t owner, std::uint32_t index, std::uint64_t panel,
             std::uint32_t generation, bool told) {
  Shared& s = shared();
  {
    const std::lock_guard<std::mutex> guard(s.lock);
    s.granted.push_back(Held{generation, index, panel, consumer, owner, told});
  }
  input::holder_mail()->enable(kOwner, kMailToken, generation);
  input::holder_mail_enabled(generation);
  hooks::wake();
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

void keep_size(std::uint32_t index, std::uint64_t panel, grace::abi::PanelDesc& desc) noexcept {
  if (!has_list(index, panel)) {
    return;
  }
  const float width = g_width[index].load(std::memory_order_relaxed);
  const float height = g_height[index].load(std::memory_order_relaxed);
  if (width >= 1 && height >= 1) {
    desc.width = width;
    desc.height = height;
  }
}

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
  out.held = shown.view.held() ? 1 : 0;
  out.width = shown.width;
  out.height = shown.height;
  out.scroll = shown.view.scroll();
  out.layouts = shown.layouts;
  const std::string_view focused = shown.view.focused();
  std::memcpy(out.focused, focused.data(), std::min(focused.size(), sizeof out.focused - 1));
  return true;
}

bool test_box(std::uint32_t index, std::uint64_t panel, const char* id, float (&out)[4]) noexcept {
  if (!has_list(index, panel) || own().shown[index].panel != panel || id == nullptr) {
    return false;
  }
  const grace::view::ListView& view = own().shown[index].view;
  std::optional<grace::view::Rect> box = view.row_box(id);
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
