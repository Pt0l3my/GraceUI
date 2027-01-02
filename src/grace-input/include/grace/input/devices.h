// devices.h: what the game reads through the input detours (§5.2, D69): DirectInput's keyboard and mouse states and
// XInput's pads, each rewritten in place to what the game may see. While a holder takes a device, the game sees it at
// rest: no key, no movement or button, a pad untouched. When the holder ends, whatever was held stays hidden from the
// game until it is released (invariant 8: the closing press never reaches the game). The pads also feed the holder's
// own view (Dear ImGui's pad navigation), in which the press that was held when the holder took input does nothing
// until it is released (the opening press, invariant 8). Every function here may run on any thread, two at once.
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "grace/input/holder.h"
#include "grace/input/keys.h"
#include "grace/input/queue.h"

namespace grace::input {

// After a close, or a holder's drop of the device (set_wants), a key held at the first read is masked if it was held at
// the read before too (held through the close), or if the close was this recent, since the closing press may not have
// been read yet (EST). The same window after a grant, or a device taken back, marks the opening press on a pad.
inline constexpr std::int64_t kTransitionWindowMs = 250;

// The devices of one kind, each by itself (D558): a game may read two mice, and another mod one beside the game's, and a
// read of one says nothing of what is held on another. A device is a name here and is never used. Four at once: a fifth
// takes the place of one not read for a second, or shares the last one's. `One` has `device` and `read_at`, and forget().
template <class One>
class PerDevice {
 public:
  static constexpr std::size_t kMost = 4;
  static constexpr std::int64_t kSilentMs = 1000;
  constexpr PerDevice() = default;

  One& of(const void* device, std::int64_t now_ms) noexcept {
    const void* const name = device != nullptr ? device : this;
    for (One& one : ones_) {
      const void* at = one.device.load(std::memory_order_acquire);
      if (at == nullptr && one.device.compare_exchange_strong(at, name, std::memory_order_acq_rel)) {
        at = name;
      }
      if (at == name) {
        return read(one, now_ms);
      }
    }
    for (One& one : ones_) {
      const void* at = one.device.load(std::memory_order_acquire);
      if (now_ms - one.read_at.load(std::memory_order_acquire) > kSilentMs &&
          one.device.compare_exchange_strong(at, name, std::memory_order_acq_rel)) {
        one.forget();
        return read(one, now_ms);
      }
    }
    return read(ones_.back(), now_ms);
  }

  // What `say` answers for each device that is still read, the newest read's a second ago or less, or-ed together.
  template <class Bits, class Say>
  Bits all(const Say& say) const noexcept {
    std::int64_t newest = 0;
    for (const One& one : ones_) {
      newest = std::max(newest, one.read_at.load(std::memory_order_acquire));
    }
    Bits out{};
    for (const One& one : ones_) {
      if (one.device.load(std::memory_order_acquire) != nullptr &&
          newest - one.read_at.load(std::memory_order_acquire) <= kSilentMs) {
        out = static_cast<Bits>(out | say(one));
      }
    }
    return out;
  }

  template <class Do>
  void each(const Do& act) noexcept {
    for (One& one : ones_) {
      act(one);
    }
  }

  std::uint32_t count() const noexcept {
    std::uint32_t n = 0;
    for (const One& one : ones_) {
      n += one.device.load(std::memory_order_acquire) != nullptr ? 1u : 0u;
    }
    return n;
  }

 private:
  static One& read(One& one, std::int64_t now_ms) noexcept {
    one.read_at.store(now_ms, std::memory_order_release);
    return one;
  }

  std::array<One, kMost> ones_{};
};

// DirectInput's keyboard as c_dfDIKeyboard lays it out: 256 bytes, bit 7 set while the key is down.
class KeyboardLedger {
 public:
  constexpr KeyboardLedger() = default;
  KeyboardLedger(const KeyboardLedger&) = delete;
  KeyboardLedger& operator=(const KeyboardLedger&) = delete;

  // Rewrites `state` (what GetDeviceState returned) to what the game may see: nothing while a holder takes the
  // keyboard; after it ends, nothing of a key held at the close until it is released; never the menu key (§5.1).
  void filter(std::uint8_t (&state)[256], const Capture& capture, Key menu_key, std::int64_t now_ms) noexcept;
  // The same, hiding every key of `hidden` as the menu key is hidden: the menu key and the mods' hotkeys' (D155).
  void filter(std::uint8_t (&state)[256], const Capture& capture, const KeyBits& hidden, std::int64_t now_ms) noexcept;
  // The same, also hiding each key of `fresh` but one the game was shown held at the last read and holds still, until
  // it is released: the keys bound with no modifier, so that a hotkey resumed while the game holds its key leaves that
  // press whole (D280). A last read more than kShownForMs ago (reads stopped: focus lost, a load, GraceUI off) counts
  // as none, so a key released meanwhile is hidden from its next press. A key of `passing` (a page key's press let
  // through, D306) is shown whatever else would hide it, once no holder takes the keyboard, and never masked after the
  // close it made.
  static constexpr std::int64_t kShownForMs = 1000;
  void filter(std::uint8_t (&state)[256], const Capture& capture, const KeyBits& hidden, const KeyBits& fresh,
              std::int64_t now_ms, const KeyBits& passing = KeyBits{}, const void* device = nullptr) noexcept;

  // What the newest read of every keyboard shows down (PerDevice), less what a message has said released since: that read
  // is older than the release, and no other release will come to say so (D515).
  KeyBits down() const noexcept {
    return ones_.all<KeyBits>([](const One& one) { return one.down.load(); });
  }
  // A message said that a key came up: no read so far says it is down; each keyboard's own next read counts again.
  void came_up(Key key) noexcept {
    KeyBits up;
    up.set(key);
    ones_.each([&](One& one) { one.down.and_with(~up); });
  }
  KeyBits masked() const noexcept {
    return ones_.all<KeyBits>([](const One& one) { return one.masked.load(); });
  }
  // Whether the game was shown a key of the player's held at its last read, if that was within kShownForMs.
  bool given(std::int64_t now_ms) const noexcept {
    return ones_.all<unsigned>([&](const One& one) {
      return now_ms - one.read_at.load(std::memory_order_acquire) <= kShownForMs && one.shown.load().any() ? 1u : 0u;
    }) != 0;
  }

 private:
  struct One {
    std::atomic<const void*> device{nullptr};
    std::atomic<std::int64_t> read_at{0};
    AtomicKeyBits latest;  // the last read, whole
    AtomicKeyBits down;    // and less what came up since by a message
    AtomicKeyBits masked;
    AtomicKeyBits shown;  // the keys the game was shown held at the last read (D280)
    std::atomic<std::int64_t> shown_at{0};  // ... and when
    std::atomic<std::uint64_t> armed_for{0};  // the keyboard's release count the masks were last armed for
    void forget() noexcept {
      latest.store(KeyBits{});
      down.store(KeyBits{});
      masked.store(KeyBits{});
      shown.store(KeyBits{});
      armed_for.store(0, std::memory_order_release);
    }
  };
  PerDevice<One> ones_;
};

// DirectInput's mouse as c_dfDIMouse or c_dfDIMouse2 lays it out: relative axes and 4 or 8 buttons.
struct MouseState {
  std::int32_t x = 0;
  std::int32_t y = 0;
  std::int32_t z = 0;
  std::array<std::uint8_t, 8> buttons{};
  std::uint8_t button_count = 4;
};

class MouseLedger {
 public:
  constexpr MouseLedger() = default;
  MouseLedger(const MouseLedger&) = delete;
  MouseLedger& operator=(const MouseLedger&) = delete;

  // While a holder takes the mouse: no movement, wheel or button; or the movement alone, while the player turns the camera
  // under it (Capture::looking, D540). After it ends or drops the mouse, a button held then stays hidden until it is
  // released; movement reaches the game at once. Each mouse by itself (PerDevice). Answers the buttons that this read
  // found held as the holder let go, hidden from now on.
  std::uint8_t filter(MouseState& state, const Capture& capture, std::int64_t now_ms,
                      const void* device = nullptr) noexcept;

  // The buttons down at the newest read of every mouse, one bit each, less what a message has said came up since (D515).
  std::uint8_t down() const noexcept { return all(&One::down); }
  void came_up(std::uint8_t buttons) noexcept {
    ones_.each([&](One& one) { one.down.fetch_and(static_cast<std::uint8_t>(~buttons), std::memory_order_acq_rel); });
  }
  std::uint8_t masked() const noexcept { return all(&One::masked); }
  std::uint8_t given() const noexcept { return all(&One::given); }  // what the game last saw down
  std::uint32_t devices() const noexcept { return ones_.count(); }  // the mice read so far, four at most

 private:
  struct One {
    std::atomic<const void*> device{nullptr};
    std::atomic<std::int64_t> read_at{0};
    std::atomic<std::uint8_t> given{0};
    std::atomic<std::uint8_t> latest{0};  // the last read, whole
    std::atomic<std::uint8_t> down{0};    // and less what came up since by a message
    std::atomic<std::uint8_t> masked{0};
    std::atomic<std::uint64_t> armed_for{0};
    void forget() noexcept {
      given.store(0, std::memory_order_release);
      latest.store(0, std::memory_order_release);
      down.store(0, std::memory_order_release);
      masked.store(0, std::memory_order_release);
      armed_for.store(0, std::memory_order_release);
    }
  };
  std::uint8_t all(std::atomic<std::uint8_t> One::*what) const noexcept {
    return ones_.all<std::uint8_t>([what](const One& one) { return (one.*what).load(std::memory_order_acquire); });
  }
  PerDevice<One> ones_;
};

// XINPUT_GAMEPAD's fields.
struct Pad {
  std::uint16_t buttons = 0;
  std::uint8_t left_trigger = 0;
  std::uint8_t right_trigger = 0;
  std::int16_t left_x = 0;
  std::int16_t left_y = 0;
  std::int16_t right_x = 0;
  std::int16_t right_y = 0;

  constexpr bool operator==(const Pad&) const noexcept = default;
};

// A pad's controls as a ledger counts them: bits 0 to 15 its buttons (XINPUT_GAMEPAD_* masks), then its two triggers
// and its two sticks, each held once past XInput's own thresholds.
using PadControls = std::uint32_t;
inline constexpr PadControls kLeftTrigger = 1u << 16;
inline constexpr PadControls kRightTrigger = 1u << 17;
inline constexpr PadControls kLeftStick = 1u << 18;
inline constexpr PadControls kRightStick = 1u << 19;
inline constexpr std::uint8_t kTriggerThreshold = 30;        // XINPUT_GAMEPAD_TRIGGER_THRESHOLD
inline constexpr std::int32_t kLeftStickDeadzone = 7849;     // XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE
inline constexpr std::int32_t kRightStickDeadzone = 8689;    // XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE

PadControls held_controls(const Pad& pad) noexcept;
Pad without(const Pad& pad, PadControls hidden) noexcept;  // the hidden controls at rest

// The holder's view of one pad, for the present thread.
struct HolderPad {
  std::uint32_t generation = 0;  // the holder it was made for
  std::uint32_t stamp = 0;       // when this pad last changed, against the others: the newest feeds the holder
  Pad pad{};
  std::uint8_t index = 0;
  std::uint8_t connected = 0;
};

inline constexpr unsigned kPads = 4;  // XUSER_MAX_COUNT

class PadLedger {
 public:
  constexpr PadLedger() = default;
  PadLedger(const PadLedger&) = delete;
  PadLedger& operator=(const PadLedger&) = delete;

  // Rewrites one pad's state (XInputGetState's answer for user `index`) to what the game may see: at rest while a holder
  // takes the pad, then a held control hidden until it is released. The packet number changes at every grant, close
  // and change of a holder's wants, so that the game reads the change (EldenNet NPC §5.5), and otherwise follows the
  // pad's own. Publishes the holder's view as well.
  void filter(unsigned index, std::uint32_t& packet, Pad& pad, const Capture& capture, std::int64_t now_ms) noexcept;

  // What the game is handed in the end, after the chords had their say (D204): what given() goes by.
  void handed(unsigned index, const Pad& pad) noexcept;

  // XInputGetState answered that user `index` has no pad.
  void disconnected(unsigned index) noexcept;

  // The holder's view of its newest pad: false if no pad has reported for this holder.
  bool holder_view(std::uint32_t generation, HolderPad& out) const noexcept;

  bool given() const noexcept;  // whether the game last saw a control of any pad held

  PadControls masked(unsigned index) const noexcept { return pads_[index].masked.load(std::memory_order_acquire); }
  PadControls inert(unsigned index) const noexcept { return pads_[index].inert.load(std::memory_order_acquire); }

 private:
  struct One {
    std::atomic<PadControls> latest{0};
    std::atomic<PadControls> masked{0};
    std::atomic<PadControls> inert{0};
    std::atomic<PadControls> given{0};          // what the game last saw held
    std::atomic<std::uint64_t> armed_for{0};    // the pad's release count the game's masks were armed for
    std::atomic<std::uint32_t> inert_for{0};    // the holder the opening press was marked for, 0 while none takes it
    std::atomic<std::uint32_t> last_packet{0};
    std::atomic<std::uint32_t> stamp{0};
    Latest<HolderPad> view;
  };

  std::array<One, kPads> pads_{};
  std::atomic<std::uint32_t> stamps_{0};
};

}  // namespace grace::input
