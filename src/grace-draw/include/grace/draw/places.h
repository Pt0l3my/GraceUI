// SPDX-License-Identifier: MIT
// places.h: where the mods' panels stand in the world (ABI 1.27, D519), a value for each panel's slot that its mod's
// thread writes once a frame and the present thread reads, and where each was last drawn, which the present thread
// writes and any thread reads (the pointer's way back into the panel). Each value sits behind a counter that is odd
// while it is written: a reader that meets a write tries again a few times and then does without, and nobody ever waits
// for a reader (invariant 10). Pure, tested on Linux.
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

#include "grace/abi/spin.h"
#include "grace/draw/world.h"

namespace grace::draw {

// The newest value of a plain struct of words. One writer at a time (the caller's business), any number of readers.
template <class T>
class Newest {
  static_assert(std::is_trivially_copyable_v<T> && sizeof(T) % sizeof(std::uint32_t) == 0);
  static constexpr std::size_t kWords = sizeof(T) / sizeof(std::uint32_t);

 public:
  void store(const T& value) noexcept {
    std::array<std::uint32_t, kWords> words;
    std::memcpy(words.data(), &value, sizeof value);
    const std::uint32_t before = sequence_.load(std::memory_order_relaxed);
    sequence_.store(before + 1, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    for (std::size_t i = 0; i < kWords; ++i) {
      words_[i].store(words[i], std::memory_order_relaxed);
    }
    sequence_.store(before + 2, std::memory_order_release);
  }

  // False if none was ever stored, or a writer was met every time.
  bool load(T& out) const noexcept {
    for (int attempt = 0; attempt < 8; ++attempt) {
      const std::uint32_t before = sequence_.load(std::memory_order_acquire);
      if (before == 0) {
        return false;
      }
      if ((before & 1u) != 0) {
        continue;
      }
      std::array<std::uint32_t, kWords> words;
      for (std::size_t i = 0; i < kWords; ++i) {
        words[i] = words_[i].load(std::memory_order_relaxed);
      }
      std::atomic_thread_fence(std::memory_order_acquire);
      if (sequence_.load(std::memory_order_relaxed) == before) {
        std::memcpy(static_cast<void*>(&out), words.data(), sizeof out);  // trivially copyable, checked above
        return true;
      }
    }
    return false;
  }

 private:
  std::atomic<std::uint32_t> sequence_{0};
  std::array<std::atomic<std::uint32_t>, kWords> words_{};
};

inline constexpr std::int64_t kPlaceStaleUs = 250'000;  // a place this old is no longer true, and its panel is hidden

// One panel's place, by its id: a slot's next panel never stands where the last one did.
struct PlacedPanel {
  std::uint64_t panel = 0;  // 0: it lies on the display
  std::int64_t at_us = 0;   // when its mod said so, on the host's steady clock
  std::uint64_t frame = 0;  // the game's frame it was read in, 0 for unsaid
  WorldPlace place;
};

// Where a panel was last drawn.
struct SeenPanel {
  std::uint64_t panel = 0;
  std::int64_t at_us = 0;
  WorldScreen screen;
};

template <std::size_t kSlots>
class Places {
 public:
  // The mods' threads: `panel` (never 0), in slot `index`, stands there now. A place of an earlier `frame` than the last
  // one this panel was given is let go; 0 is always taken.
  void put(std::size_t index, std::uint64_t panel, const WorldPlace& place, std::uint64_t frame,
           std::int64_t now_us) noexcept {
    write(index, {panel, now_us, frame, place});
  }
  // `panel`, if it stands from slot `index`, lies on the display again, or is gone.
  void lift(std::size_t index, std::uint64_t panel) noexcept {
    if (index >= kSlots) {
      return;
    }
    Slot& slot = slots_[index];
    slot.writing.lock();
    if (slot.panel.load(std::memory_order_relaxed) == panel) {
      slot.newest_frame = 0;
      slot.panel.store(0, std::memory_order_release);
    }
    slot.writing.unlock();
  }
  // The panel that stands from slot `index`, 0 for none. Any thread.
  std::uint64_t standing(std::size_t index) const noexcept {
    return index < kSlots ? slots_[index].panel.load(std::memory_order_acquire) : 0;
  }

  // The present thread: where `panel` stands. False if it does not.
  bool read(std::size_t index, std::uint64_t panel, PlacedPanel& out) const noexcept {
    return standing(index) == panel && slots_[index].put.load(out) && out.panel == panel;
  }
  // ... and where it has just been drawn, or `screen.visible` false: that it was not.
  void seen(std::size_t index, std::uint64_t panel, const WorldScreen& screen, std::int64_t now_us) noexcept {
    slots_[index].seen.store({panel, now_us, screen});
  }
  // Any thread: how `panel` was last drawn. False if it never was.
  bool last_seen(std::size_t index, std::uint64_t panel, SeenPanel& out) const noexcept {
    return index < kSlots && slots_[index].seen.load(out) && out.panel == panel;
  }

 private:
  struct Slot {
    abi::SpinLock writing;
    std::atomic<std::uint64_t> panel{0};
    std::uint64_t newest_frame = 0;  // under `writing`: the panel's newest numbered place's
    Newest<PlacedPanel> put;
    Newest<SeenPanel> seen;
  };

  void write(std::size_t index, const PlacedPanel& value) noexcept {
    if (index >= kSlots) {
      return;
    }
    Slot& slot = slots_[index];
    slot.writing.lock();
    const bool same = slot.panel.load(std::memory_order_relaxed) == value.panel;
    if (!same || value.frame == 0 || value.frame >= slot.newest_frame) {
      slot.newest_frame = value.frame != 0 ? value.frame : same ? slot.newest_frame : 0;
      slot.put.store(value);
      slot.panel.store(value.panel, std::memory_order_release);
    }
    slot.writing.unlock();
  }

  std::array<Slot, kSlots> slots_{};
};

}  // namespace grace::draw
