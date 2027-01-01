// holder.h: the input holder (D77): one in the process at a time, answered at once, ended by one close routine for
// every exit path (invariants 7, 8 and 17). Lock-free: a consumer's thread asks and releases, the window procedure
// watches the menu key and Escape, the input detours and the present thread call tick(), and any of them may run the
// close routine; nothing here ever waits. Pure: times are milliseconds from the caller's monotonic clock.
#pragma once

#include <atomic>
#include <cstdint>

namespace grace::input {

enum class Kind : std::uint8_t { none = 0, menu = 1, panel = 2, modal = 3 };

// What a holder takes from the game while it holds input (one capture state for every holder, §5.2).
enum Want : std::uint8_t { want_keyboard = 1, want_mouse = 2, want_pad = 4, want_all = 7 };

enum class Phase : std::uint8_t {
  none = 0,     // nobody holds input
  active = 1,   // a holder has input
  closing = 2,  // the close routine is ending it: input is still captured until it completes
};

enum class Answer : std::uint8_t { granted = 0, refused = 1, not_now = 2 };

enum class NotNow : std::uint8_t {
  none = 0,
  not_ready = 1,  // the overlay cannot show the holder's view yet (or has not drawn for 2 s), or input is off
  danger = 2,     // a world-state provider reports danger (D78)
  loading = 3,    // a provider reports a loading screen, death, quitting to the title, travel or a multiplayer gate
  game_menu = 4,  // a provider reports a game menu or the game's own text entry open
  invalid = 5,    // no kind, or nothing wanted
};

// Why a holder's input ended: what the holder is told (D77).
enum class Closed : std::uint8_t {
  none = 0,
  released = 1,    // the holder gave it back
  menu_key = 2,    // the menu key while the menu holds input
  danger = 3,      // invariant 9
  loading = 4,
  focus_lost = 5,  // the game's window lost the keyboard focus (Alt+Tab)
  no_render = 6,   // 2 s without an overlay frame
  fault = 7,       // a fault in GraceUI's frame or in its input handling
  player = 8,      // the player's exit: a second menu-key press within 2 s, or Escape held 1 s
  page_key = 9,    // a page key pressed while the menu showed its page: the press is the game's (D306)
  open_page = 10,  // the holder's own open_page: its input handed to GraceUI's menu, opened on its page (D375)
};

struct Holder {
  std::uint32_t generation = 0;  // grants so far: each holder has its own number
  std::uint16_t owner = 0;       // the consumer that asked (S10.4.b's ids; the test exports' in GraceUI 0.1)
  Kind kind = Kind::none;
  std::uint8_t wants = 0;
  Phase phase = Phase::none;

  constexpr bool holds() const noexcept { return phase != Phase::none; }
  constexpr bool takes(std::uint8_t want) const noexcept { return holds() && (wants & want) != 0; }
  // A panel with the mouse and nothing else, such as a screen in the world that is only clicked (D550): the keys and the
  // pad are the game's, so the mods' hotkeys and chords go on, and the menu's key opens the menu over it at once.
  constexpr bool mouse_alone() const noexcept {
    return phase == Phase::active && kind == Kind::panel && wants == want_mouse;
  }
  constexpr bool operator==(const Holder&) const noexcept = default;
};

struct Request {
  Answer answer = Answer::not_now;
  NotNow why = NotNow::none;  // for not_now
  Holder holder{};            // granted: the new holder; refused: the one that holds input
};

// What request() weighs besides the holder: whether the overlay is live, and the world-state providers' claims (D78).
struct Conditions {
  bool ready = false;
  bool danger = false;
  bool loading = false;
  bool game_menu = false;
  bool off = false;  // input or the overlay is off for the session: never ready again (a holder found then ends: fault)
};

// The conditions as they are now, read from the words other threads write (the providers' combined claims, the
// overlay's state). Called with the context the caller gave; never waits.
using ReadConditions = Conditions (*)(const void* context) noexcept;

// What a fresh press of the menu key did.
enum class MenuKey : std::uint8_t {
  nothing = 0,
  open_menu = 1,    // no holder, or one with the mouse alone (D550): the menu opens (D167)
  closed_menu = 2,  // the menu held input: it closed
  notice = 3,       // another holder has input: "‹Mod› has the controls", and the 2 s for the player's exit start
  player_exit = 4,  // the second press within 2 s: the player's exit
};

// Where an Escape press was seen: each source keeps its own timer for the player's exit.
enum class Source : std::uint8_t { messages = 0, direct_input = 1 };

struct LastClose {
  Holder holder{};  // as it was while it held (active), or none before the first close
  Closed why = Closed::none;
};

inline constexpr std::int64_t kExitPressWindowMs = 2000;  // the second menu-key press (EST, S4 checks)
inline constexpr std::int64_t kEscapeHoldMs = 1000;       // Escape held (EST, S4 checks)
inline constexpr std::int64_t kNoRenderMs = 2000;         // the watchdog (EldenNet DESIGN §8.1)
inline constexpr std::int64_t kHoldBackMs = 150;          // the player's input held back for a mod's look (G56, D530)
inline constexpr std::int64_t kHoldBackRestMs = 500;      // ... and not again for this long after it (EST)

class Capture {
 public:
  constexpr Capture() = default;
  Capture(const Capture&) = delete;
  Capture& operator=(const Capture&) = delete;

  Holder holder() const noexcept;

  // request_input (D77): granted, refused naming the holder, or not_now with the reason; never queued, never deposing.
  // The holder asking again for the same kind is told it holds input (granted, unchanged).
  Request request(std::uint16_t owner, Kind kind, std::uint8_t wants, const Conditions& conditions,
                  std::int64_t now_ms) noexcept;

  // The same, with the conditions read by `read`: once before the grant, and again after it behind a full fence. A
  // condition that ends a holder (danger, loading, input or the overlay off) found the second time ends the new holder
  // at once, and the answer is not_now with that reason, its `holder` the holder this ended (phase none if a writer's
  // settle() ended it first). With settle() on the writers' side, a writer that changed a condition and then looked
  // for a holder to end, and a request that read the condition before the change and then granted, cannot both miss
  // each other (the store-buffer pattern, both sides fenced), so no holder outlives a danger claim (invariant 9).
  Request request(std::uint16_t owner, Kind kind, std::uint8_t wants, ReadConditions read, const void* context,
                  std::int64_t now_ms) noexcept;

  // A writer's side, after it changed what `read` answers: a full fence, then the conditions read now; input or the
  // overlay off ends the holder (fault), danger or loading ends it with its reason. Answers the holder it ended, as
  // close() does. Each call reads the newest conditions, so the last writer's settle() decides, whatever order the
  // writers' changes and their settle() calls interleave in.
  Holder settle(ReadConditions read, const void* context, std::int64_t now_ms) noexcept;

  // The holder's own release: the close routine with `released`, if `owner` holds input. Answers whether it did.
  bool release(std::uint16_t owner, std::int64_t now_ms) noexcept;

  // set_input_wants (D374): the holder `owner` takes `wants` from now on without ending its hold, its generation kept.
  // What it drops goes back to the game, anything of it held then hidden from the game until released, as at a close
  // (invariant 8); what it takes back reaches it only once released, as at a grant. Answers the holder as it is now, or
  // a Holder whose phase is none, nothing changed, if `owner` does not hold input (active) or `wants` is empty or names
  // a device outside want_all.
  Holder set_wants(std::uint16_t owner, std::uint8_t wants, std::int64_t now_ms) noexcept;

  // open_page (D375): the holder `owner` hands its input to GraceUI's menu in one step. The holder ends with open_page,
  // as the close routine ends it (its devices then mask what was held until it is released, invariant 8), and the menu
  // holds input under a generation of its own, so no other request comes between the two. While the menu could not be
  // granted, the answer is not_now with the reason and the holder is kept. With the conditions read again after the
  // grant, as request() reads them, a claim made meanwhile ends the menu at once (not_now, its `holder` the menu that
  // ended). If `owner` holds nothing (or is 0), this is the menu's request(): granted unchanged while the menu holds,
  // refused naming another holder. `ended` is the holder that handed over, phase none if none did.
  struct Handover {
    Request request{};
    Holder ended{};
    Closed why = Closed::open_page;  // of `ended`: the claim's own reason where one came during the handover (D378)
  };
  // `way`: why it ends, open_page or, where the player opened the menu over it, menu_key (D550).
  Handover hand_to_menu(std::uint16_t owner, ReadConditions read, const void* context, std::int64_t now_ms,
                        Closed way = Closed::open_page) noexcept;

  // The one close routine (invariant 7): ends the holder with `why` and answers it, or answers a Holder whose phase is
  // none if nobody held input, another close got there first, or `generation` (when not 0) names an earlier holder.
  // The devices then mask what was held at the close until it is released (invariant 8): they read releases() at their
  // next read.
  Holder close(Closed why, std::int64_t now_ms, std::uint32_t generation = 0) noexcept;

  // The player's own input held back from the game for a moment, for `owner`'s look at the game's list and its choice
  // (G56, D530): no holder, so no pointer, no panel and no events; the game's reads of the keyboard, the mouse and the
  // pads come back at rest for kHoldBackMs, and what is held at its end stays hidden until released, as after any
  // capture (invariant 8). The window's messages go on, so the menu key and the keyboard's hotkeys work as ever. True if it stands
  // for `owner` now, one it asked for already among them (which is not made longer); false while another's stands or
  // within kHoldBackRestMs of the last one's end.
  bool hold_back(std::uint16_t owner, std::int64_t now_ms) noexcept;
  // It goes on until `until_ms` if it stands for `owner` and would end sooner: for the tap that chooses.
  void extend_hold_back(std::uint16_t owner, std::int64_t until_ms) noexcept;
  void end_hold_back(std::uint16_t owner, std::int64_t now_ms) noexcept;  // owner 0: whoever's it is
  bool held_back_for(std::uint16_t owner) const noexcept;
  bool held_back_for_another(std::uint16_t owner) const noexcept;
  // How many times one began or ended: the pads' packet number changes with it.
  std::uint32_t hold_backs() const noexcept { return hold_backs_.load(std::memory_order_relaxed); }
  // Whether the game sees `device` at rest now: a holder takes it, or the player's input is held back.
  bool withheld(std::uint8_t device) const noexcept {
    return holder().takes(device) || back_.load(std::memory_order_acquire) != 0;
  }

  // The camera turned while a holder has the mouse (GRACEUI_INPUT_LOOK, D540). The holder `generation` lets the player
  // do so, or no longer does.
  void let_look(std::uint32_t generation, bool may) noexcept {
    if (may) {
      may_look_.store(generation, std::memory_order_release);
    } else {
      std::uint32_t its = generation;
      may_look_.compare_exchange_strong(its, 0, std::memory_order_acq_rel);
    }
  }
  bool may_look(std::uint32_t generation) const noexcept {
    return generation != 0 && may_look_.load(std::memory_order_acquire) == generation;
  }
  // That holder's right button went down, or up. Answers whether the turning began or ended by it.
  bool look(std::uint32_t generation, bool down) noexcept {
    if (!down) {
      std::uint32_t its = generation;
      return generation != 0 && looking_.compare_exchange_strong(its, 0, std::memory_order_acq_rel);
    }
    return may_look(generation) && looking_.exchange(generation, std::memory_order_acq_rel) != generation;
  }
  // Whether the player turns the camera now: the mouse's movement is the camera's, not the pointer's. It ends with its
  // holder, and with the holder's hold on the mouse, whatever became of the button.
  bool looking() const noexcept {
    const std::uint32_t its = looking_.load(std::memory_order_acquire);
    if (its == 0) {
      return false;
    }
    const Holder now = holder();
    return now.generation == its && now.phase == Phase::active && now.takes(want_mouse) && may_look(its);
  }
  // Whether the game gets that movement, and nothing else of the mouse: not while the player is held back from it (D533).
  bool turns_camera() const noexcept { return looking() && back_.load(std::memory_order_acquire) == 0; }

  // The player's exit and the watchdog. menu_key() takes a fresh press of the menu key, from the window procedure.
  MenuKey menu_key(std::int64_t now_ms) noexcept;
  void escape(Source source, bool down, std::int64_t now_ms) noexcept;
  void rendered(std::int64_t now_ms) noexcept;
  // Closes on the player's exit (Escape held 1 s while the holder has input) or after 2 s without an overlay frame, and
  // ends a hold-back whose time is up;
  // answers the holder it ended, as close() does. Any thread, as often as it likes.
  Holder tick(std::int64_t now_ms) noexcept;

  std::uint64_t closes() const noexcept { return closes_.load(std::memory_order_acquire); }
  std::int64_t closed_at() const noexcept { return closed_at_.load(std::memory_order_relaxed); }
  std::int64_t granted_at() const noexcept { return granted_at_.load(std::memory_order_relaxed); }
  // A device's (want_keyboard, want_mouse or want_pad) every end of capture, by a close or a drop (set_wants), counted
  // before the holder lets it go: at a change of its count the device masks what is held of it (invariant 8). Each
  // device has its own count, so a drop and a close between two of its reads never hide each other.
  std::uint64_t releases(std::uint8_t device) const noexcept {
    const std::size_t d = device_index(device);
    return d < kDevices ? releases_[d].load(std::memory_order_acquire) : 0;
  }
  std::int64_t released_at(std::uint8_t device) const noexcept {
    const std::size_t d = device_index(device);
    return d < kDevices ? released_at_[d].load(std::memory_order_relaxed) : 0;
  }
  // When the holder last took a device: its grant, or a set_wants that took one back.
  std::int64_t taken_at() const noexcept { return taken_at_.load(std::memory_order_relaxed); }
  // How many times set_wants changed a holder's wants: the pad's packet number changes with it.
  std::uint32_t changes() const noexcept { return changes_.load(std::memory_order_relaxed); }
  std::int64_t last_render() const noexcept { return last_render_.load(std::memory_order_relaxed); }
  LastClose last_close() const noexcept;
  // How many holders of a kind each way out has ended (D339): the in-game spikes' record of the close matrix (U3).
  std::uint32_t closes_by(Kind kind, Closed why) const noexcept {
    const auto k = static_cast<std::size_t>(kind);
    const auto w = static_cast<std::size_t>(why);
    return k < kKinds && w < kWays ? closes_by_[k][w].load(std::memory_order_relaxed) : 0;
  }
  std::uint32_t notices() const noexcept { return notices_.load(std::memory_order_relaxed); }
  static constexpr std::size_t kKinds = 4;  // none, menu, panel, modal
  static constexpr std::size_t kWays = 11;  // Closed's values
  static constexpr std::size_t kDevices = 3;  // keyboard, mouse, pad

 private:
  static constexpr std::size_t device_index(std::uint8_t device) noexcept {
    return device == want_keyboard ? 0 : device == want_mouse ? 1 : device == want_pad ? 2 : kDevices;
  }
  void count_release(std::uint8_t devices, std::int64_t now_ms) noexcept;

  // A hold-back in one word: when it ends (the rules' clock, 47 bits) and whose it is; kBackEnding while it is ended.
  static constexpr std::uint64_t kBackEnding = ~std::uint64_t{0};
  static constexpr std::uint64_t pack_back(std::uint16_t owner, std::int64_t until_ms) noexcept {
    return (static_cast<std::uint64_t>(until_ms) << 16) | owner;
  }

  std::atomic<std::uint64_t> state_{0};
  std::atomic<std::uint64_t> back_{0};
  std::atomic<std::int64_t> back_rest_{0};  // no new one before this
  std::atomic<std::uint32_t> hold_backs_{0};
  std::atomic<std::uint32_t> may_look_{0};  // the holder that lets the camera be turned...
  std::atomic<std::uint32_t> looking_{0};   // ... and the one under which it is
  std::atomic<std::uint64_t> closes_{0};
  std::atomic<std::uint64_t> last_close_{0};
  std::atomic<std::uint32_t> closes_by_[kKinds][kWays]{};
  std::atomic<std::int64_t> closed_at_{0};
  std::atomic<std::int64_t> granted_at_{0};
  std::atomic<std::uint64_t> releases_[kDevices]{};
  std::atomic<std::int64_t> released_at_[kDevices]{};
  std::atomic<std::int64_t> taken_at_{0};
  std::atomic<std::uint32_t> changes_{0};
  std::atomic<std::int64_t> last_render_{0};
  std::atomic<std::int64_t> escape_since_[2]{};  // per Source: when Escape went down, 0 while it is up
  std::atomic<std::int64_t> notice_at_{0};
  std::atomic<std::uint32_t> notice_generation_{0};
  std::atomic<bool> notice_told_{false};  // a word about who has the controls, and not the menu asked for over the mouse alone
  std::atomic<std::uint32_t> notices_{0};
};

}  // namespace grace::input
