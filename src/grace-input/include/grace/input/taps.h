// taps.h: the taps for the game's own list (G56, D530): for a mod the player has allowed it, one tap of one key, given to
// the game in DirectInput's keyboard reads: a line up, a line down, the choice, or the talk the game offers (D542). One at a time, timed here, so that no
// key can stay down when the mod falls silent: shown from the first read that comes, for kTapReads of the game's reads
// and kTapMs, then up. It is never mixed with what the player presses: it is shown only while nothing of theirs reaches
// the game, and ends at the first read in which something does; the camera turned under the mod's own holder is such a
// something too (D540). The choice and the talk need more: the player's keyboard, mouse and
// pads held back from the game all the while, by the mod's own holder or by Capture::hold_back; what the player held as
// that began has no say, and the tap waits for one read with nothing down, so that it is a press of its own (D533).
//
// Pure: no Win32, so the rules are tested on Linux by timelines of reads. One reader at a time under a try-lock, as the
// pad chords' (chords.h): a second reader meanwhile never waits, and gives the game what the last read decided.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>

#include "grace/input/holder.h"
#include "grace/input/keys.h"

namespace grace::input {

inline constexpr std::int64_t kTapMs = 50;         // a tap is shown at least this long (EST, the owner's test checks)
inline constexpr std::uint32_t kTapReads = 2;      // ... and for at least this many of the game's reads
inline constexpr std::int64_t kTapWaitMs = 200;    // no read of the keyboard for this long: it never reached the game
inline constexpr std::int64_t kTapMostMs = 200;    // shown at most this long, however slowly the game reads
inline constexpr std::uint32_t kTapsMost = 40;     // taps in kTapsWindowMs at most, of every mod together (EST): a mod
inline constexpr std::int64_t kTapsWindowMs = 10000;  // whose reading of the list is stuck does not walk it for ever
inline constexpr std::size_t kTapOwners = 33;      // the mods' numbers, 1 to 32 (GRACEUI_MODS_MAX)

// Left, right, back and the kind of goods before and after are for a page of goods alone (G58 (c), D556).
enum class Tap : std::uint8_t {
  none = 0,
  up = 1,
  down = 2,
  choose = 3,
  talk = 4,
  left = 5,
  right = 6,
  back = 7,
  previous_kind = 8,
  next_kind = 9,
};

// The taps that do something at once, and so are given only while nothing of the player's can reach the game.
constexpr bool decides(Tap tap) noexcept { return tap == Tap::choose || tap == Tap::talk || tap == Tap::back; }

enum class TapAnswer : std::uint8_t {
  taken = 0,
  not_allowed = 1,    // the player has not allowed the mod (the host's to know)
  input_held = 2,     // another holds input
  player = 3,         // the player holds a key, a mouse button or a pad's control that reaches the game
  under_way = 4,      // the last tap is not over, or the player is held back for another mod
  not_held_back = 5,  // the choice or the talk, while the player's own input could reach the game
  too_many = 6,       // kTapsMost, or a hold-back too soon after the last
  not_now = 7,        // danger, loading, the game not in front, GraceUI not drawing (the host's to know)
  no_press = 8,       // on a page of goods, with no press of the player's to go by (GoodsPass)
};

enum class TapEnd : std::uint8_t {
  none = 0,
  given = 1,    // the game read it, down and up again
  player = 2,   // the player pressed something: let go at once; the game may have read the tap or not
  unread = 3,   // the game never read its keyboard
  stopped = 4,  // danger, a load, the focus lost, another holder, or no longer held back: as for `player`
};

struct EndedTap {
  std::uint16_t owner = 0;
  Tap tap = Tap::none;
  TapEnd end = TapEnd::none;
  std::uint32_t serial = 0;
  std::uint16_t reads = 0;  // how many of the game's reads showed it down
  std::uint16_t ms = 0;     // from the first of them to its end
};

// The keys a tap may never be: Escape, the modifiers, the Windows and menu keys, the function keys, Print Screen and the
// keys that put a PC to sleep. The host adds the menu key and the mods' hotkeys.
bool tap_key(Key key) noexcept;

inline constexpr std::int64_t kGoodsMs = 30000;     // how long a press of the player's goes for taps on a page of goods
inline constexpr std::uint32_t kGoodsChoices = 2;   // and how many of them may choose: the good, and the box that says 1

// What a tap on a page of goods needs besides the player's yes (G58 (c), D556): their own press of a button in a list of
// that mod's, seen by GraceUI itself. It goes for kGoodsMs and kGoodsChoices choices, and is over as soon as a tap of the
// mod's ends early, the player presses something that reaches the game, or danger, a load or the window left stops all
// taps. So neither a fault of the mod's nor what a model wrote can buy or sell, and one press never does it twice.
class GoodsPass {
 public:
  constexpr GoodsPass() = default;
  GoodsPass(const GoodsPass&) = delete;
  GoodsPass& operator=(const GoodsPass&) = delete;

  // By the player, on one thread: whoever's went before is over.
  void pressed(std::uint16_t owner, std::int64_t now_ms) noexcept;
  void close(std::uint16_t owner) noexcept;  // 0: whoever's
  // The press that is open now, told from every other; 0 for none. One that is past its time is still that press: a tap
  // that it went for is shown to its end.
  std::uint64_t press() const noexcept { return press_of(word_.load(std::memory_order_seq_cst)); }
  std::uint64_t press_for(std::uint16_t owner, std::int64_t now_ms) const noexcept;  // ... that goes for `owner` now
  // One of `press`'s choices, taken before the tap is asked for, and given back to it if the tap wasn't taken.
  bool take_choice(std::uint64_t press, std::int64_t now_ms) noexcept;
  void give_back(std::uint64_t press) noexcept;

 private:
  static constexpr int kChoicesAt = 48;
  static constexpr int kOwnerAt = 52;
  static constexpr int kCountAt = 58;
  static constexpr std::uint64_t kUntil = (std::uint64_t{1} << kChoicesAt) - 1;
  static constexpr std::uint64_t kChoices = std::uint64_t{0xF} << kChoicesAt;
  static constexpr std::uint64_t press_of(std::uint64_t word) noexcept { return word & ~kChoices; }

  std::atomic<std::uint64_t> word_{0};  // until when 48 bits, the choices left 4, whose it is 6, a count 6; 0: none
  std::uint32_t count_ = 0;             // pressed()'s thread alone
};

class ListTaps {
 public:
  constexpr ListTaps() = default;
  ListTaps(const ListTaps&) = delete;
  ListTaps& operator=(const ListTaps&) = delete;

  // Whether `owner` holds back all of the player's input from the game, by its own holder or by hold_back.
  static bool covered(const Capture& capture, std::uint16_t owner) noexcept;

  // Asks for one tap of `key`. `player`: something of the player's reached the game at its last reads. `serial` is its
  // number, for its end, never 0. `press`: of a tap on a page of goods, the player's press that it goes by (GoodsPass);
  // such a tap is stopped by the first read that finds another open, or none. Any thread; it never waits.
  TapAnswer ask(std::uint16_t owner, Tap tap, Key key, const Capture& capture, bool player, std::int64_t now_ms,
                std::uint32_t& serial, std::uint64_t press = 0) noexcept;

  // One read of the keyboard, after the ledger's: `state` as the game would get it, with the tap put in while it is
  // shown. `others`: a mouse button or a pad's control of the player's reaches the game; `press`: GoodsPass::press() now.
  // Answers true when this read ended a tap, told in `ended`.
  bool filter(std::uint8_t (&state)[256], const Capture& capture, bool others, std::int64_t now_ms, EndedTap& ended,
              std::uint64_t press = 0) noexcept;

  // A tap that no read ends: called as often as the holder's tick. True when it ended one.
  bool tick(std::int64_t now_ms, EndedTap& ended) noexcept;
  // Danger, a load, the focus lost, or `owner` (0: whoever it is) gone: any tap ends, stopped.
  bool stop(std::uint16_t owner, std::int64_t now_ms, EndedTap& ended) noexcept;

  // The newest end of `owner`'s taps, once: for its poll.
  bool take(std::uint16_t owner, EndedTap& out) noexcept;

  bool under_way() const noexcept { return under_way_.load(std::memory_order_acquire) != 0; }
  bool under_way_for_another(std::uint16_t owner) const noexcept {
    const std::uint16_t whose = under_way_.load(std::memory_order_acquire);
    return whose != 0 && whose != owner;
  }
  std::uint32_t asked() const noexcept { return serial_.load(std::memory_order_relaxed); }  // taps taken so far

 private:
  enum class Phase : std::uint8_t { idle = 0, waiting = 1, down = 2 };

  static std::uint64_t pack(const EndedTap& ended) noexcept;
  static EndedTap unpack(std::uint64_t word) noexcept;
  void finish(TapEnd end, std::int64_t now_ms, EndedTap& ended) noexcept;  // under busy_

  std::atomic_flag busy_{};
  std::atomic<std::uint16_t> under_way_{0};  // whose
  std::atomic<Key> show_{kNoKey};  // what the game is given now
  std::atomic<std::uint32_t> serial_{0};
  // Under busy_:
  Phase phase_ = Phase::idle;
  std::uint16_t owner_ = 0;
  Tap tap_ = Tap::none;
  Key key_ = kNoKey;
  bool clear_ = false;  // the game has seen nothing of the player's down since it was asked
  std::uint32_t number_ = 0;
  std::uint64_t press_ = 0;  // what it goes by on a page of goods
  std::uint32_t reads_ = 0;
  std::int64_t asked_at_ = 0;
  std::int64_t shown_at_ = 0;
  std::int64_t window_from_ = 0;
  std::uint32_t in_window_ = 0;

  std::array<std::atomic<std::uint64_t>, kTapOwners> last_{};  // each mod's newest end, 0 once taken
};

}  // namespace grace::input
