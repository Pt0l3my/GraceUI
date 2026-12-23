// SPDX-License-Identifier: MIT
// shown.cpp: the kept picture each mod shows in its own panels (shown.h; proposal 0022, D434).
#include "grace/pictures/shown.h"

#include <algorithm>

namespace grace::pictures {

Shown::Entry* Shown::of(std::uint64_t mod) noexcept {
  const auto found = std::find_if(slots_.begin(), slots_.end(), [mod](const Entry& e) { return e.mod == mod; });
  return mod != 0 && found != slots_.end() ? &*found : nullptr;
}

std::uint32_t Shown::slot_of(std::uint64_t mod) const noexcept {
  for (std::uint32_t slot = 0; slot < kShownSlots; ++slot) {
    if (mod != 0 && slots_[slot].mod == mod) {
      return slot;
    }
  }
  return kShownSlots;
}

std::uint32_t Shown::ask(std::uint64_t mod, std::string_view id, std::string_view key, std::uint32_t side) {
  if (mod == 0) {
    return kShownSlots;
  }
  Entry* e = of(mod);
  if (e == nullptr) {
    const auto free = std::find_if(slots_.begin(), slots_.end(), [](const Entry& s) { return s.mod == 0; });
    if (free == slots_.end()) {
      return kShownSlots;
    }
    e = &*free;
  }
  Entry made;  // whole before it takes the entry's place: a string that could not be made changes nothing
  made.mod = mod;
  made.id = id;
  made.key = key;
  made.side = side;
  last_ = last_ == UINT32_MAX ? 1 : last_ + 1;
  made.serial = last_;
  made.phase = Phase::asked;
  *e = std::move(made);
  return static_cast<std::uint32_t>(e - slots_.data());
}

void Shown::let_go(std::uint64_t mod) noexcept {
  if (Entry* const e = of(mod); e != nullptr) {
    e->phase = Phase::idle;
    e->serial = 0;
    e->told_ready = false;
    e->event = ShownEvent{};
  }
}

void Shown::drop_mod(std::uint64_t mod) noexcept {
  if (Entry* const e = of(mod); e != nullptr) {
    *e = Entry{};
  }
}

// The entry's picture ends: told `after` if the mod knows it was drawn, else `before`.
void Shown::end(Entry& e, ShownEnd before, ShownEnd after) noexcept {
  const bool knows = e.told_ready && e.event.how != ShownEnd::ready;
  e.event = ShownEvent{knows ? after : before, 0, 0};
  e.phase = Phase::idle;
  e.serial = 0;
  e.told_ready = false;
}

bool Shown::forgotten(std::uint64_t mod, std::string_view prefix) noexcept {
  Entry* const e = of(mod);
  if (e == nullptr || e->phase == Phase::idle || std::string_view(e->key).substr(0, prefix.size()) != prefix) {
    return false;
  }
  end(*e, ShownEnd::not_there, ShownEnd::gone);
  return true;
}

std::uint64_t Shown::turned_off(std::string_view id) noexcept {
  for (Entry& e : slots_) {
    if (e.mod != 0 && e.phase != Phase::idle && e.id == id) {
      end(e, ShownEnd::off, ShownEnd::gone);
      return e.mod;
    }
  }
  return 0;
}

bool Shown::next(ShownJob& out) {
  for (std::uint32_t slot = 0; slot < kShownSlots; ++slot) {
    Entry& e = slots_[slot];
    if (e.phase == Phase::asked) {
      out = ShownJob{slot, e.serial, e.id, e.key, e.side};
      e.phase = Phase::reading;
      return true;
    }
  }
  return false;
}

bool Shown::coming(std::uint32_t slot, std::uint32_t serial, std::uint32_t width, std::uint32_t height) noexcept {
  if (slot >= kShownSlots || serial == 0 || slots_[slot].serial != serial || slots_[slot].phase != Phase::reading) {
    return false;
  }
  Entry& e = slots_[slot];
  e.phase = Phase::coming;
  e.width = width;
  e.height = height;
  return true;
}

std::uint64_t Shown::failed(std::uint32_t slot, std::uint32_t serial, ShownEnd how) noexcept {
  if (slot >= kShownSlots || serial == 0 || slots_[slot].serial != serial) {
    return 0;
  }
  end(slots_[slot], how, ShownEnd::gone);
  return slots_[slot].mod;
}

bool Shown::on_its_way(std::uint32_t slot, std::uint32_t serial) const noexcept {
  return slot < kShownSlots && serial != 0 && slots_[slot].serial == serial && slots_[slot].phase == Phase::coming;
}

std::uint64_t Shown::drawn(std::uint32_t slot, std::uint32_t serial) noexcept {
  if (!on_its_way(slot, serial)) {
    return 0;
  }
  Entry& e = slots_[slot];
  e.phase = Phase::shown;
  if (e.told_ready) {
    return 0;  // drawn again after the device went
  }
  e.told_ready = true;
  e.event = ShownEvent{ShownEnd::ready, e.width, e.height};
  return e.mod;
}

void Shown::device_lost() noexcept {
  for (Entry& e : slots_) {
    if (e.phase == Phase::coming || e.phase == Phase::shown) {
      e.phase = Phase::asked;
    }
  }
}

std::uint32_t Shown::wanted(std::uint32_t slot) const noexcept {
  return slot < kShownSlots && slots_[slot].phase != Phase::idle ? slots_[slot].serial : 0;
}

bool Shown::take(std::uint64_t mod, ShownEvent& out) noexcept {
  Entry* const e = of(mod);
  if (e == nullptr || e->event.how == ShownEnd::none) {
    return false;
  }
  out = e->event;
  e->event = ShownEvent{};
  return true;
}

}  // namespace grace::pictures
