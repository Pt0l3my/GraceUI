// SPDX-License-Identifier: MIT
// desktop.cpp: the GraceUI desktop's model (G46, proposal 0019): see desktop.h.
#include "grace/desktop/desktop.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace grace::desktop {

namespace {

constexpr float kSideMax = 16384;      // a panel's greatest side (D76)
constexpr float kDeadZone = 0.25f;     // a stick's, as the menu's pad map has it
constexpr float kNudgeSpeed = 900;     // pixels a second at scale 1, a stick held fully over
constexpr float kPointerSpeed = 1400;  // the virtual pointer's

bool finite_side(float v) noexcept { return std::isfinite(v) && v >= 1 && v <= kSideMax; }
bool finite_offset(float v) noexcept { return std::isfinite(v) && std::fabs(v) <= kSideMax; }
bool size_or_none(float v) noexcept { return v == 0 || finite_side(v); }

// A stick's travel past its dead zone, squared for a fine start, signed.
float travel(float v) noexcept {
  if (!std::isfinite(v)) {
    return 0;
  }
  const float a = std::min(std::fabs(v), 1.0f);
  if (a <= kDeadZone) {
    return 0;
  }
  const float t = (a - kDeadZone) / (1 - kDeadZone);
  return std::copysign(t * t, v);
}

}  // namespace

Chrome Chrome::at(float scale) noexcept {
  const float s = std::isfinite(scale) && scale > 0 ? scale : 1.0f;
  Chrome c;
  c.title = std::max(16.0f, std::round(30 * s));
  c.border = std::max(1.0f, std::round(s));
  c.grip = std::max(10.0f, std::round(16 * s));
  c.area_title = std::max(18.0f, std::round(34 * s));
  c.area_grip = std::max(12.0f, std::round(18 * s));
  c.area_min_w = std::round(900 * s);
  c.area_min_h = std::round(560 * s);
  return c;
}

bool valid_key(std::string_view key) noexcept {
  if (key.empty() || key.size() > kKeyBytes) {
    return false;
  }
  for (const char c : key) {
    const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
    if (!ok) {
      return false;
    }
  }
  return true;
}

void Desktop::set_display(float width, float height, float scale) noexcept {
  if (!(std::isfinite(width) && std::isfinite(height) && width >= 1 && height >= 1)) {
    return;
  }
  display_w_ = width;
  display_h_ = height;
  scale_ = std::isfinite(scale) && scale > 0 ? scale : 1.0f;
  chrome_ = Chrome::at(scale_);
  if (layout_ == Layout::windowed && !area_set_) {
    area_ = first_area();
    area_set_ = true;
  }
  clamp_area();
  for (Window& w : windows_) {
    if (w.used && w.open) {
      settle(w, w.w, w.h);
    }
  }
}

void Desktop::set_layout(Layout layout) noexcept {
  layout_ = layout;
  if (layout_ == Layout::windowed && !area_set_ && display_w_ > 0) {  // else set_display makes it, once there is one (D507)
    area_ = first_area();
    area_set_ = true;
  }
  clamp_area();
  for (Window& w : windows_) {
    if (w.used && w.open) {
      settle(w, w.w, w.h);
    }
  }
}

void Desktop::set_area(Rect area) noexcept {
  if (!(std::isfinite(area.x) && std::isfinite(area.y) && std::isfinite(area.w) && std::isfinite(area.h))) {
    return;
  }
  area_ = area;
  area_set_ = true;
  clamp_area();
  for (Window& w : windows_) {
    if (w.used && w.open) {
      settle(w, w.w, w.h);
    }
  }
}

Rect Desktop::first_area() const noexcept {
  Rect r;
  r.w = std::min(display_w_, std::max(std::round(display_w_ * 0.8f), chrome_.area_min_w));
  r.h = std::min(display_h_, std::max(std::round(display_h_ * 0.8f), chrome_.area_min_h));
  r.x = std::round((display_w_ - r.w) / 2);
  r.y = std::round((display_h_ - r.h) / 2);
  return r;
}

void Desktop::clamp_area() noexcept {
  if (display_w_ <= 0 || display_h_ <= 0) {
    return;
  }
  area_.w = std::clamp(area_.w, std::min(chrome_.area_min_w, display_w_), display_w_);
  area_.h = std::clamp(area_.h, std::min(chrome_.area_min_h, display_h_), display_h_);
  area_.x = std::clamp(area_.x, 0.0f, display_w_ - area_.w);
  area_.y = std::clamp(area_.y, 0.0f, display_h_ - area_.h);
}

Rect Desktop::area() const noexcept {
  return layout_ == Layout::windowed ? area_ : Rect{0, 0, display_w_, display_h_};
}

Rect Desktop::area_content() const noexcept {
  if (layout_ != Layout::windowed) {
    return area();
  }
  const float b = chrome_.border;
  return Rect{area_.x + b, area_.y + chrome_.area_title, std::max(0.0f, area_.w - 2 * b),
              std::max(0.0f, area_.h - chrome_.area_title - b)};
}

Rect Desktop::area_title_box() const noexcept {
  return layout_ == Layout::windowed ? Rect{area_.x, area_.y, area_.w, chrome_.area_title} : Rect{};
}

Rect Desktop::area_grip_box() const noexcept {
  if (layout_ != Layout::windowed) {
    return Rect{};
  }
  const float g = chrome_.area_grip;
  return Rect{area_.right() - g, area_.bottom() - g, g, g};
}

std::size_t Desktop::find(std::uint32_t owner, std::uint64_t id) const noexcept {
  for (std::size_t i = 0; i < kMaxWindows; ++i) {
    if (windows_[i].used && windows_[i].owner == owner && windows_[i].id == id) {
      return i;
    }
  }
  return kMaxWindows;
}

bool Desktop::add(const WindowSpec& spec) noexcept {
  if (spec.owner == 0 || spec.id == 0 || !valid_key(spec.key) || spec.title.size() > kTitleBytes ||
      !finite_side(spec.width) || !finite_side(spec.height) || !size_or_none(spec.min_w) ||
      !size_or_none(spec.min_h) || !size_or_none(spec.max_w) || !size_or_none(spec.max_h) ||
      spec.anchor >= kAnchors || !finite_offset(spec.x) || !finite_offset(spec.y) ||
      (spec.max_w != 0 && spec.min_w > spec.max_w) || (spec.max_h != 0 && spec.min_h > spec.max_h) ||
      find(spec.owner, spec.id) != kMaxWindows) {
    return false;
  }
  std::size_t free = kMaxWindows;
  for (std::size_t i = 0; i < kMaxWindows; ++i) {
    const Window& w = windows_[i];
    if (w.used && w.owner == spec.owner && std::string_view(w.key.data(), w.key_length) == spec.key) {
      return false;  // two windows of a mod by one name would share a place
    }
    if (!w.used && free == kMaxWindows) {
      free = i;
    }
  }
  if (free == kMaxWindows) {
    return false;
  }
  Window& w = windows_[free];
  w = Window{};
  w.used = true;
  w.owner = spec.owner;
  w.id = spec.id;
  std::copy(spec.key.begin(), spec.key.end(), w.key.begin());
  w.key_length = static_cast<std::uint8_t>(spec.key.size());
  std::copy(spec.title.begin(), spec.title.end(), w.title.begin());
  w.title_length = static_cast<std::uint8_t>(spec.title.size());
  w.first_w = spec.width;
  w.first_h = spec.height;
  w.w = spec.width;
  w.h = spec.height;
  w.min_w = spec.min_w != 0 ? spec.min_w : (spec.resizable ? std::min(spec.width, 120.0f) : spec.width);
  w.min_h = spec.min_h != 0 ? spec.min_h : (spec.resizable ? std::min(spec.height, 60.0f) : spec.height);
  w.max_w = spec.max_w != 0 ? spec.max_w : (spec.resizable ? kSideMax : spec.width);
  w.max_h = spec.max_h != 0 ? spec.max_h : (spec.resizable ? kSideMax : spec.height);
  w.anchor = spec.anchor;
  w.first_x = spec.x;
  w.first_y = spec.y;
  w.resizable = spec.resizable;
  w.takes_escape = spec.takes_escape;
  return true;
}

void Desktop::remove(std::uint32_t owner, std::uint64_t id) noexcept {
  const std::size_t slot = find(owner, id);
  if (slot == kMaxWindows) {
    return;
  }
  close(owner, id, Why::mod);
  windows_[slot] = Window{};
}

void Desktop::remove_owner(std::uint32_t owner) noexcept {
  for (std::size_t i = 0; i < kMaxWindows; ++i) {
    if (windows_[i].used && windows_[i].owner == owner) {
      remove(owner, windows_[i].id);
    }
  }
}

void Desktop::unlink(std::size_t slot) noexcept {
  std::size_t out = 0;
  for (std::size_t i = 0; i < order_count_; ++i) {
    if (order_[i] != slot) {
      order_[out++] = order_[i];
    }
  }
  order_count_ = out;
}

void Desktop::raise(std::size_t slot) noexcept {
  unlink(slot);
  order_[order_count_++] = slot;
}

void Desktop::emit(Event::Kind kind, const Window& w, Why why) noexcept {
  Event e;
  e.kind = kind;
  e.owner = w.owner;
  e.id = w.id;
  e.why = why;
  e.width = w.w;
  e.height = w.h;
  if (event_count_ == kEvents) {  // the oldest goes: the host drains at every wake, so this is a bound, not a path
    event_head_ = (event_head_ + 1) % kEvents;
    --event_count_;
  }
  events_[(event_head_ + event_count_) % kEvents] = e;
  ++event_count_;
}

bool Desktop::next_event(Event& out) noexcept {
  if (event_count_ == 0) {
    return false;
  }
  out = events_[event_head_];
  event_head_ = (event_head_ + 1) % kEvents;
  --event_count_;
  return true;
}

void Desktop::focus(std::size_t target) noexcept {
  if (target == focus_) {
    return;
  }
  if (focus_ != kMenu && windows_[focus_].used && windows_[focus_].open) {
    emit(Event::Kind::unfocused, windows_[focus_]);
  }
  focus_ = target;
  if (focus_ != kMenu) {
    emit(Event::Kind::focused, windows_[focus_]);
  }
}

bool Desktop::focused(std::size_t& slot) const noexcept {
  if (focus_ == kMenu) {
    return false;
  }
  slot = focus_;
  return true;
}

void Desktop::clamp(Window& w) noexcept {
  const Rect c = area_content();
  const float b = chrome_.border;
  const float t = chrome_.title;
  // The content fits the area with its frame, between its least and greatest sizes; the area wins over its least.
  const float room_w = std::max(1.0f, c.w - 2 * b);
  const float room_h = std::max(1.0f, c.h - t - 2 * b);
  w.w = std::clamp(w.w, std::min(w.min_w, room_w), std::max(std::min(w.max_w, room_w), std::min(w.min_w, room_w)));
  w.h = std::clamp(w.h, std::min(w.min_h, room_h), std::max(std::min(w.max_h, room_h), std::min(w.min_h, room_h)));
  // Its whole frame inside the area's content.
  w.x = std::clamp(w.x, b, std::max(b, c.w - w.w - b));
  w.y = std::clamp(w.y, t + b, std::max(t + b, c.h - w.h - b));
}

void Desktop::settle(Window& w, float old_w, float old_h) noexcept {
  clamp(w);
  if (w.open && (w.w != old_w || w.h != old_h)) {
    emit(Event::Kind::resized, w);
  }
}

void Desktop::place_first(Window& w) noexcept {
  const Rect c = area_content();
  const float b = chrome_.border;
  const float t = chrome_.title;
  const float fw = w.w + 2 * b;
  const float fh = w.h + t + 2 * b;
  const auto start = [](std::uint32_t where, float offset, float size, float room) {
    switch (where) {
      case 0: return offset;
      case 1: return (room - size) * 0.5f + offset;
      default: return room - size - offset;
    }
  };
  w.x = std::round(start(w.anchor % 3, w.first_x, fw, c.w)) + b;
  w.y = std::round(start(w.anchor / 3, w.first_y, fh, c.h)) + t + b;
}

bool Desktop::open(std::uint32_t owner, std::uint64_t id, Placed place) noexcept {
  const std::size_t slot = find(owner, id);
  if (slot == kMaxWindows) {
    return false;
  }
  Window& w = windows_[slot];
  if (!w.open) {
    if (place.given && finite_offset(place.x) && finite_offset(place.y) && finite_side(place.w) &&
        finite_side(place.h)) {
      w.x = place.x;
      w.y = place.y;
      w.w = place.w;
      w.h = place.h;
    } else {
      w.w = w.first_w;
      w.h = w.first_h;
      place_first(w);
    }
    clamp(w);  // its first size is in the opened event: no resized before it
    w.open = true;
    w.opened = ++opened_;
    order_[order_count_++] = slot;
    emit(Event::Kind::opened, w);
  } else {
    raise(slot);
  }
  focus(slot);
  return true;
}

void Desktop::close(std::uint32_t owner, std::uint64_t id, Why why) noexcept {
  const std::size_t slot = find(owner, id);
  if (slot == kMaxWindows || !windows_[slot].open) {
    return;
  }
  Window& w = windows_[slot];
  if (nudged_ == slot) {
    nudge_rests();
  }
  unlink(slot);
  w.open = false;
  if (drag_ != Drag::none && drag_ != Drag::area && drag_ != Drag::area_resize && drag_slot_ == slot) {
    drag_ = Drag::none;
    held_ = 0;
  }
  emit(Event::Kind::closed, w, why);
  if (focus_ == slot) {
    focus_ = kMenu;  // closed, not unfocused: the front window, or the menu, has it now
    if (order_count_ > 0) {
      focus(order_[order_count_ - 1]);
    }
  }
}

void Desktop::close_all(Why why) noexcept {
  while (order_count_ > 0) {
    const Window& w = windows_[order_[order_count_ - 1]];
    close(w.owner, w.id, why);
  }
  focus_ = kMenu;
  let_go();
}

bool Desktop::set_bounds(std::uint32_t owner, std::uint64_t id, std::uint32_t anchor, float x, float y, float w,
                         float h) noexcept {
  const std::size_t slot = find(owner, id);
  if (slot == kMaxWindows || anchor >= kAnchors || !finite_offset(x) || !finite_offset(y) || !finite_side(w) ||
      !finite_side(h)) {
    return false;
  }
  Window& win = windows_[slot];
  const float old_w = win.w;
  const float old_h = win.h;
  // Its first place from now, as the mod's latest word on it; the player's moves stand until it asks again.
  win.anchor = anchor;
  win.first_x = x;
  win.first_y = y;
  win.first_w = w;
  win.first_h = h;
  if (!win.resizable) {  // the player cannot resize it; its mod can, and its new size is its only one
    win.min_w = win.max_w = w;
    win.min_h = win.max_h = h;
  }
  if (!win.open) {
    return true;
  }
  win.w = w;
  win.h = h;
  place_first(win);
  settle(win, old_w, old_h);
  return true;
}

bool Desktop::is_open(std::uint32_t owner, std::uint64_t id) const noexcept {
  const std::size_t slot = find(owner, id);
  return slot != kMaxWindows && windows_[slot].open;
}

Rect Desktop::client(std::size_t slot) const noexcept {
  const Window& w = windows_[slot];
  const Rect c = area_content();
  return Rect{c.x + w.x, c.y + w.y, w.w, w.h};
}

Rect Desktop::frame(std::size_t slot) const noexcept {
  const Rect r = client(slot);
  const float b = chrome_.border;
  const float t = chrome_.title;
  return Rect{r.x - b, r.y - t - b, r.w + 2 * b, r.h + t + 2 * b};
}

Rect Desktop::close_box(std::size_t slot) const noexcept {
  const Rect f = frame(slot);
  const float b = chrome_.border;
  const float t = chrome_.title;
  return Rect{f.right() - b - t, f.y + b, t, t};
}

Rect Desktop::grip_box(std::size_t slot) const noexcept {
  if (!windows_[slot].resizable) {
    return Rect{};
  }
  const Rect r = client(slot);
  const float g = chrome_.grip;
  return Rect{r.right() - g, r.bottom() - g, g, g};
}

std::string_view Desktop::title(std::size_t slot) const noexcept {
  return std::string_view(windows_[slot].title.data(), windows_[slot].title_length);
}

std::string_view Desktop::key(std::size_t slot) const noexcept {
  return std::string_view(windows_[slot].key.data(), windows_[slot].key_length);
}

Hit Desktop::hit(float px, float py) const noexcept {
  Hit h;
  if (!std::isfinite(px) || !std::isfinite(py)) {
    return h;
  }
  if (layout_ == Layout::windowed) {
    if (!area_.contains(px, py)) {
      return h;
    }
    if (area_grip_box().contains(px, py)) {
      h.part = Part::area_grip;
      return h;
    }
  }
  for (std::size_t i = order_count_; i-- > 0;) {
    const std::size_t slot = order_[i];
    if (!frame(slot).contains(px, py)) {
      continue;
    }
    h.window = slot;
    const Rect r = client(slot);
    if (grip_box(slot).contains(px, py)) {
      h.part = Part::grip;
    } else if (close_box(slot).contains(px, py)) {
      h.part = Part::close;
    } else if (r.contains(px, py)) {
      h.part = Part::client;
      h.x = px - r.x;
      h.y = py - r.y;
    } else if (py < r.y && px >= r.x && px < r.right()) {
      h.part = Part::title;
    } else {
      h.part = Part::border;
    }
    return h;
  }
  if (layout_ == Layout::windowed && area_title_box().contains(px, py)) {
    h.part = Part::area_title;
    return h;
  }
  h.part = Part::menu;
  return h;
}

Route Desktop::to_window(std::size_t slot, float px, float py) const noexcept {
  Route r;
  r.to = Route::To::window;
  r.window = slot;
  r.owner = windows_[slot].owner;
  r.id = windows_[slot].id;
  const Rect c = client(slot);
  r.x = px - c.x;
  r.y = py - c.y;
  return r;
}

Route Desktop::to_menu(float px, float py) const noexcept {
  Route r;
  r.to = Route::To::menu;
  r.x = px;
  r.y = py;
  return r;
}

Route Desktop::under(float px, float py) const noexcept {
  const Hit h = hit(px, py);
  if (h.part == Part::client) {
    return to_window(h.window, px, py);
  }
  return h.part == Part::menu ? to_menu(px, py) : Route{};
}

bool Desktop::next_owed(Route& out, std::uint32_t& button) noexcept {
  if (drag_ != Drag::client || held_ == 0) {
    return false;
  }
  button = static_cast<std::uint32_t>(std::countr_zero(held_));
  held_ = static_cast<std::uint8_t>(held_ & (held_ - 1u));
  out = to_window(drag_slot_, pointer_x_, pointer_y_);
  return true;
}

void Desktop::let_go() noexcept {
  const Drag was = drag_;
  drag_ = Drag::none;
  held_ = 0;
  menu_held_ = 0;
  if ((was == Drag::window || was == Drag::resize) && windows_[drag_slot_].open) {
    emit(Event::Kind::moved, windows_[drag_slot_]);
  } else if (was == Drag::area || was == Drag::area_resize) {
    Window area_marker;
    emit(Event::Kind::moved, area_marker);
  }
  nudge_rests();
}

Route Desktop::press(float px, float py, std::uint32_t button) noexcept {
  pointer_x_ = px;
  pointer_y_ = py;
  pointer_placed_ = true;
  const bool left = button == 0;
  const auto bit = static_cast<std::uint8_t>(1u << std::min(button, 7u));
  // Another button while something holds the pointer is that one's too; the same button again means its release was
  // lost (another application took it), and the hold with it. A frame's drag is the left button's alone.
  if (drag_ == Drag::client && (held_ & bit) == 0) {
    held_ |= bit;
    return to_window(drag_slot_, px, py);
  }
  if (menu_held_ != 0 && (menu_held_ & bit) == 0) {
    menu_held_ |= bit;
    return to_menu(px, py);
  }
  if (drag_ != Drag::none && drag_ != Drag::client && !left) {
    return Route{};
  }
  let_go();
  const Hit h = hit(px, py);
  Route route;
  switch (h.part) {
    case Part::none:
      return route;
    case Part::menu:
      focus(kMenu);
      menu_held_ = bit;
      return to_menu(px, py);
    case Part::area_title:
    case Part::area_grip:
      focus(kMenu);
      if (left) {
        drag_ = h.part == Part::area_title ? Drag::area : Drag::area_resize;
        drag_dx_ = h.part == Part::area_title ? px - area_.x : area_.right() - px;
        drag_dy_ = h.part == Part::area_title ? py - area_.y : area_.bottom() - py;
      }
      return route;
    default:
      break;
  }
  raise(h.window);
  focus(h.window);
  const Rect r = client(h.window);
  if (h.part == Part::client) {
    drag_ = Drag::client;  // the window holds the pointer until the release, wherever it goes
    drag_slot_ = h.window;
    held_ = bit;
    return to_window(h.window, px, py);
  }
  if (!left) {
    return route;
  }
  drag_slot_ = h.window;
  drag_px_ = px;
  drag_py_ = py;
  switch (h.part) {
    case Part::title:
      drag_ = Drag::window;
      drag_dx_ = px - r.x;
      drag_dy_ = py - r.y;
      break;
    case Part::grip:
      drag_ = Drag::resize;
      drag_dx_ = r.right() - px;
      drag_dy_ = r.bottom() - py;
      break;
    case Part::close:
      drag_ = Drag::close;
      break;
    default:
      break;
  }
  return route;
}

Route Desktop::move(float px, float py) noexcept {
  pointer_x_ = px;
  pointer_y_ = py;
  pointer_placed_ = true;
  if (!std::isfinite(px) || !std::isfinite(py)) {
    return Route{};
  }
  if (menu_held_ != 0) {
    return to_menu(px, py);
  }
  const Rect c = area_content();
  switch (drag_) {
    case Drag::window: {
      Window& w = windows_[drag_slot_];
      w.x = std::round(px - drag_dx_ - c.x);
      w.y = std::round(py - drag_dy_ - c.y);
      clamp(w);
      return Route{};
    }
    case Drag::resize: {
      Window& w = windows_[drag_slot_];
      const Rect r = client(drag_slot_);
      const float old_w = w.w;
      const float old_h = w.h;
      w.w = std::round(std::max(1.0f, px + drag_dx_ - r.x));
      w.h = std::round(std::max(1.0f, py + drag_dy_ - r.y));
      settle(w, old_w, old_h);
      return Route{};
    }
    case Drag::area:
      area_.x = std::round(px - drag_dx_);
      area_.y = std::round(py - drag_dy_);
      clamp_area();
      return Route{};
    case Drag::area_resize:
      area_.w = std::round(px + drag_dx_ - area_.x);
      area_.h = std::round(py + drag_dy_ - area_.y);
      clamp_area();
      for (Window& w : windows_) {
        if (w.used && w.open) {
          settle(w, w.w, w.h);
        }
      }
      return Route{};
    case Drag::client:
      return to_window(drag_slot_, px, py);
    case Drag::close:
      return Route{};
    case Drag::none:
      break;
  }
  return under(px, py);
}

Route Desktop::release(float px, float py, std::uint32_t button) noexcept {
  pointer_x_ = px;
  pointer_y_ = py;
  const Drag was = drag_;
  const std::size_t slot = drag_slot_;
  const auto bit = static_cast<std::uint8_t>(1u << std::min(button, 7u));
  if ((menu_held_ & bit) != 0) {
    menu_held_ = static_cast<std::uint8_t>(menu_held_ & ~bit);
    return to_menu(px, py);
  }
  if (was == Drag::client) {
    if ((held_ & bit) == 0) {
      return Route{};  // its press was nobody's here
    }
    held_ = static_cast<std::uint8_t>(held_ & ~bit);
    if (held_ == 0) {
      drag_ = Drag::none;
    }
    return to_window(slot, px, py);
  }
  if (button != 0 || was == Drag::none) {
    return Route{};
  }
  drag_ = Drag::none;
  switch (was) {
    case Drag::close: {
      const Hit h = hit(px, py);
      if (h.part == Part::close && h.window == slot) {
        close(windows_[slot].owner, windows_[slot].id, Why::close_button);
      }
      break;
    }
    case Drag::window:
    case Drag::resize:
      emit(Event::Kind::moved, windows_[slot]);  // a place to keep
      break;
    case Drag::area:
    case Drag::area_resize: {
      Window area_marker;  // owner 0: the windowed area's place
      emit(Event::Kind::moved, area_marker);
      break;
    }
    default:
      break;
  }
  return Route{};
}

Route Desktop::wheel(float px, float py) const noexcept { return under(px, py); }

Route Desktop::keys() const noexcept {
  Route r;
  if (focus_ == kMenu) {
    r.to = Route::To::menu;
    return r;
  }
  r.to = Route::To::window;
  r.window = focus_;
  r.owner = windows_[focus_].owner;
  r.id = windows_[focus_].id;
  return r;
}

Route Desktop::escape() noexcept {
  if (focus_ == kMenu) {
    Route r;
    r.to = Route::To::menu;
    return r;
  }
  const Window& w = windows_[focus_];
  if (w.takes_escape) {
    return keys();
  }
  close(w.owner, w.id, Why::escape);
  return Route{};
}

void Desktop::cycle(int step) noexcept {
  // The menu, then the open windows in the order they opened.
  std::array<std::size_t, kMaxWindows + 1> list{};
  std::size_t n = 0;
  list[n++] = kMenu;
  std::array<std::size_t, kMaxWindows> open{};
  std::size_t m = 0;
  for (std::size_t i = 0; i < order_count_; ++i) {
    open[m++] = order_[i];
  }
  std::sort(open.begin(), open.begin() + static_cast<std::ptrdiff_t>(m),
            [&](std::size_t a, std::size_t b) { return windows_[a].opened < windows_[b].opened; });
  for (std::size_t i = 0; i < m; ++i) {
    list[n++] = open[i];
  }
  std::size_t at = 0;
  for (std::size_t i = 0; i < n; ++i) {
    if (list[i] == focus_) {
      at = i;
    }
  }
  const auto count = static_cast<std::ptrdiff_t>(n);
  const std::ptrdiff_t next = ((static_cast<std::ptrdiff_t>(at) + (step < 0 ? -1 : 1)) % count + count) % count;
  const std::size_t target = list[static_cast<std::size_t>(next)];
  if (target != kMenu) {
    raise(target);
  }
  focus(target);
}

void Desktop::reset_places() noexcept {
  if (layout_ == Layout::windowed) {
    area_ = first_area();
    area_set_ = true;
    clamp_area();
    Window area_marker;
    emit(Event::Kind::moved, area_marker);
  }
  for (std::size_t i = 0; i < order_count_; ++i) {
    Window& w = windows_[order_[i]];
    const float old_w = w.w;
    const float old_h = w.h;
    w.w = w.first_w;
    w.h = w.first_h;
    place_first(w);
    settle(w, old_w, old_h);
    emit(Event::Kind::moved, w);
  }
}

void Desktop::nudge(float stick_x, float stick_y, float ms) noexcept {
  const float dt = std::isfinite(ms) ? std::clamp(ms, 0.0f, 100.0f) / 1000 : 0;
  const float dx = std::round(travel(stick_x) * kNudgeSpeed * scale_ * dt);
  const float dy = std::round(travel(stick_y) * kNudgeSpeed * scale_ * dt);
  if (travel(stick_x) == 0 && travel(stick_y) == 0) {
    nudge_rests();
    return;
  }
  if (nudged_ != kNobody && nudged_ != focus_) {
    nudge_rests();  // the focus moved while the stick was held: the last one's place is kept
  }
  if (dx == 0 && dy == 0) {
    return;
  }
  if (focus_ != kMenu) {
    Window& w = windows_[focus_];
    w.x += dx;
    w.y += dy;
    clamp(w);
    nudged_ = focus_;
  } else if (layout_ == Layout::windowed) {
    area_.x += dx;
    area_.y += dy;
    clamp_area();
    nudged_ = kMenu;
  }
}

void Desktop::nudge_rests() noexcept {
  const std::size_t was = nudged_;
  nudged_ = kNobody;
  if (was == kMenu) {
    Window area_marker;
    emit(Event::Kind::moved, area_marker);
  } else if (was < kMaxWindows && windows_[was].open) {
    emit(Event::Kind::moved, windows_[was]);
  }
}

void Desktop::steer(float stick_x, float stick_y, float ms) noexcept {
  const Rect a = area();
  if (!pointer_placed_) {
    pointer_x_ = a.x + a.w / 2;
    pointer_y_ = a.y + a.h / 2;
    pointer_placed_ = true;
  }
  const float dt = std::isfinite(ms) ? std::clamp(ms, 0.0f, 100.0f) / 1000 : 0;
  pointer_x_ += travel(stick_x) * kPointerSpeed * scale_ * dt;
  pointer_y_ += travel(stick_y) * kPointerSpeed * scale_ * dt;
  pointer_x_ = std::clamp(pointer_x_, a.x, std::max(a.x, a.right() - 1));
  pointer_y_ = std::clamp(pointer_y_, a.y, std::max(a.y, a.bottom() - 1));
}

}  // namespace grace::desktop
