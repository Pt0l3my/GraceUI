// What a test build of graceui.dll counts for the harness (GRACEUI_TEST_EXPORTS): allocations and frees on the present
// thread while the detours run GraceUI's own work (invariant 10's test), and each frame's detour cost, one by one. A
// release build has frame_times.h's counts alone (D487), and CountingScope is empty.
#pragma once

#include <atomic>
#include <cstdint>

namespace grace::host::counters {

#if defined(GRACEUI_TEST_EXPORTS)

inline constinit std::atomic<std::uint64_t> allocations{0};
inline constinit std::atomic<std::uint64_t> frees{0};

// True on a thread while a detour runs GraceUI's own work there: the allocation functions count only then
// (draw_alloc.cpp).
extern constinit thread_local bool t_counting;

class CountingScope {
 public:
  CountingScope() noexcept : previous_(t_counting) { t_counting = true; }
  ~CountingScope() { t_counting = previous_; }
  CountingScope(const CountingScope&) = delete;
  CountingScope& operator=(const CountingScope&) = delete;

 private:
  bool previous_;
};

// The newest per-frame detour costs, in nanoseconds: the detour's whole time less the original Present's, and the part
// of it spent inside the runtime's ExecuteCommandLists and Signal on GraceUI's own submission (under Wine on Mesa's
// software Vulkan a submission can run the "GPU" work on the calling thread).
inline constexpr std::uint32_t kCostSamples = 4096;
inline constinit std::atomic<std::uint32_t> costs_total_ns[kCostSamples]{};
inline constinit std::atomic<std::uint32_t> costs_submit_ns[kCostSamples]{};
inline constinit std::atomic<std::uint64_t> cost_count{0};
// D524: and the part spent in the runtime's command allocator and list, reset and recorded, which under Wine is
// vkd3d's; what is left of a frame without it and the submission is GraceUI's own code and Dear ImGui's.
inline constinit std::atomic<std::uint32_t> costs_record_ns[kCostSamples]{};
inline constinit std::atomic<std::uint64_t> record_ns{0};  // of the frame being drawn: the present thread's

inline std::uint32_t clamp_ns(std::uint64_t ns) noexcept {
  return ns > 0xFFFFFFFFu ? 0xFFFFFFFFu : static_cast<std::uint32_t>(ns);
}

// D338: the same, of the frames that drew the menu (open, or fading in or out), for U4's menu-open budget in game: a
// spike's state lines read these, where the ring above mixes the menu open and closed.
inline constinit std::atomic<std::uint32_t> menu_costs_total_ns[kCostSamples]{};
inline constinit std::atomic<std::uint32_t> menu_costs_submit_ns[kCostSamples]{};
inline constinit std::atomic<std::uint64_t> menu_cost_count{0};
// D340: and of the frames that drew at least one mod's panel with the menu not drawn, for U4's menu-closed budget (all
// panels together).
inline constinit std::atomic<std::uint32_t> panel_costs_total_ns[kCostSamples]{};
inline constinit std::atomic<std::uint32_t> panel_costs_submit_ns[kCostSamples]{};
inline constinit std::atomic<std::uint64_t> panel_cost_count{0};
// D342: §8's first frames after F5, within 1.5 x the menu's budget: how many times the menu began to be drawn (a frame
// that drew a list of a holder's other than the last frame's: a reopen while the last holder's list fades out counts,
// D346), and GraceUI's own work at its worst over the first kOpeningFrames frames of each. `menu` is the generation of
// the holder whose list the frame drew, 0 for none. opening_left and menu_last_generation are the present thread's.
inline constexpr std::uint32_t kOpeningFrames = 5;
inline constinit std::atomic<std::uint32_t> menu_openings{0};
inline constinit std::atomic<std::uint32_t> menu_opening_max_ns{0};
inline constinit std::uint32_t opening_left = 0;
inline constinit std::uint32_t menu_last_generation = 0;
// A reset the harness's thread asks for (test_reset_counters), done by the present thread at its next record_cost, so
// that only the present thread writes the rings' counts and the openings' state: a frame being recorded as the reset
// is asked is cleared with the rest, and an opening's frames before it are not credited after it (D352).
inline constinit std::atomic<std::uint32_t> reset_asked{0};
inline constinit std::uint32_t reset_done = 0;
inline void record_cost(std::uint64_t total_ns, std::uint64_t submit_ns, std::uint32_t menu, bool panels) noexcept {
  if (const std::uint32_t asked = reset_asked.load(std::memory_order_acquire); asked != reset_done) {
    reset_done = asked;
    cost_count.store(0, std::memory_order_release);
    menu_cost_count.store(0, std::memory_order_release);
    panel_cost_count.store(0, std::memory_order_release);
    menu_openings.store(0, std::memory_order_relaxed);
    menu_opening_max_ns.store(0, std::memory_order_relaxed);
    opening_left = 0;
  }
  const std::uint64_t n = cost_count.load(std::memory_order_relaxed);
  costs_total_ns[n % kCostSamples].store(clamp_ns(total_ns), std::memory_order_relaxed);
  costs_submit_ns[n % kCostSamples].store(clamp_ns(submit_ns), std::memory_order_relaxed);
  costs_record_ns[n % kCostSamples].store(clamp_ns(record_ns.exchange(0, std::memory_order_relaxed)),
                                          std::memory_order_relaxed);
  cost_count.store(n + 1, std::memory_order_release);
  if (menu != 0) {
    const std::uint64_t m = menu_cost_count.load(std::memory_order_relaxed);
    menu_costs_total_ns[m % kCostSamples].store(clamp_ns(total_ns), std::memory_order_relaxed);
    menu_costs_submit_ns[m % kCostSamples].store(clamp_ns(submit_ns), std::memory_order_relaxed);
    menu_cost_count.store(m + 1, std::memory_order_release);
    if (menu != menu_last_generation) {
      opening_left = kOpeningFrames;
      menu_openings.fetch_add(1, std::memory_order_relaxed);
    }
    if (opening_left > 0) {
      --opening_left;
      const std::uint32_t own = clamp_ns(total_ns > submit_ns ? total_ns - submit_ns : 0);
      if (own > menu_opening_max_ns.load(std::memory_order_relaxed)) {
        menu_opening_max_ns.store(own, std::memory_order_relaxed);
      }
    }
  } else if (panels) {
    const std::uint64_t m = panel_cost_count.load(std::memory_order_relaxed);
    panel_costs_total_ns[m % kCostSamples].store(clamp_ns(total_ns), std::memory_order_relaxed);
    panel_costs_submit_ns[m % kCostSamples].store(clamp_ns(submit_ns), std::memory_order_relaxed);
    panel_cost_count.store(m + 1, std::memory_order_release);
  }
  menu_last_generation = menu;
}

// The input half's own work per call, in nanoseconds, by kind (GRACEUI_TEST_COST_*): the window procedure's filter
// for one message, and the DirectInput and XInput detours for one read, each without the original's time.
inline constexpr std::uint32_t kInputCostKinds = 3;
inline constinit std::atomic<std::uint32_t> input_costs_ns[kInputCostKinds][kCostSamples]{};
inline constinit std::atomic<std::uint64_t> input_cost_count[kInputCostKinds]{};

// D239: each kind's longest call since load (a maximum, which a ring of samples and its p99 would lose), and its calls
// over 2 ms and over 8 ms.
inline constinit std::atomic<std::uint64_t> input_cost_max_ns[kInputCostKinds]{};
inline constinit std::atomic<std::uint32_t> input_over_2ms[kInputCostKinds]{};
inline constinit std::atomic<std::uint32_t> input_over_8ms[kInputCostKinds]{};

inline void raise_max(std::atomic<std::uint64_t>& max, std::uint64_t value) noexcept {
  std::uint64_t seen = max.load(std::memory_order_relaxed);
  while (value > seen && !max.compare_exchange_weak(seen, value, std::memory_order_relaxed)) {
  }
}

inline void record_input_cost(std::uint32_t kind, std::uint64_t ns) noexcept {
  const std::uint64_t n = input_cost_count[kind].fetch_add(1, std::memory_order_relaxed);
  input_costs_ns[kind][n % kCostSamples].store(clamp_ns(ns), std::memory_order_relaxed);
  raise_max(input_cost_max_ns[kind], ns);
  if (ns > 2'000'000) {
    input_over_2ms[kind].fetch_add(1, std::memory_order_relaxed);
  }
  if (ns > 8'000'000) {
    input_over_8ms[kind].fetch_add(1, std::memory_order_relaxed);
  }
}

// D239: the longest gap between one thread's DirectInput reads of the keyboard, and of the mouse (the game's polls: a
// press shorter than a late poll's gap is lost to a game that reads state), and the gaps over 100 ms; and the heap
// guard's longest time inside a detour (its lock is the one thing of GraceUI's a detour could wait on).
enum Poll : std::uint32_t { poll_keyboard, poll_mouse, kPollKinds };
inline constinit std::atomic<std::uint64_t> poll_gap_max_us[kPollKinds]{};
inline constinit std::atomic<std::uint32_t> poll_gaps_over_100ms[kPollKinds]{};
inline constinit std::atomic<std::uint64_t> guard_in_detour_max_ns{0};

inline void record_poll_gap(Poll kind, std::uint64_t us) noexcept {
  raise_max(poll_gap_max_us[kind], us);
  if (us > 100'000) {
    poll_gaps_over_100ms[kind].fetch_add(1, std::memory_order_relaxed);
  }
}

// What Dear ImGui received from the holder: the code points after each NewFrame, oldest first, and its state after the
// last frame.
inline constexpr std::uint32_t kCharSamples = 1024;
inline constinit std::atomic<std::uint32_t> chars[kCharSamples]{};
inline constinit std::atomic<std::uint32_t> char_count{0};
inline constinit std::atomic<std::uint32_t> imgui_keys_down{0};
inline constinit std::atomic<std::int32_t> imgui_mouse_x{0};
inline constinit std::atomic<std::int32_t> imgui_mouse_y{0};
inline constinit std::atomic<std::uint32_t> imgui_draws_cursor{0};
// The shape the last frame drew the holder's pointer in (GRACEUI_POINTER_*, D374), or kNoPointer.
inline constexpr std::uint32_t kNoPointer = 0xFFFFFFFFu;
inline constinit std::atomic<std::uint32_t> pointer_shape{kNoPointer};
inline constinit std::atomic<std::uint64_t> frames_fed{0};
// The wheel's turns and the buttons' presses and releases given by the mouse's own word (D496).
inline constinit std::atomic<std::uint32_t> mouse_words_given{0};

inline void record_char(std::uint32_t code_point) noexcept {
  const std::uint32_t n = char_count.load(std::memory_order_relaxed);
  if (n < kCharSamples) {
    chars[n].store(code_point, std::memory_order_relaxed);
    char_count.store(n + 1, std::memory_order_release);
  }
}

// The input half as the in-game spikes read it (S0-E's input half, S4; D175): input of a device the holder takes that
// still reached the game, by kind (a press, a release the game saw begin, a character, the mouse, raw input), and the
// DirectInput and XInput reads GraceUI changed, while a holder held and after it closed (the closing press, until it
// is released).
enum Passed : std::uint32_t { press, release, character, mouse, raw, kPassedKinds };
enum Masked : std::uint32_t { dinput_keyboard, dinput_mouse, xinput, kMaskedKinds };
inline constinit std::atomic<std::uint32_t> passed_held[kPassedKinds]{};
inline constinit std::atomic<std::uint32_t> masked_held[kMaskedKinds]{};
inline constinit std::atomic<std::uint32_t> masked_after[kMaskedKinds]{};

inline void count_passed(Passed kind) noexcept { passed_held[kind].fetch_add(1, std::memory_order_relaxed); }

// D238: the game window's focus messages as its filter saw them, and the presses that reached the game while no one
// held input: a key or button down in a DirectInput read (after GraceUI's filter, against the same thread's previous
// read), and a WM_KEYDOWN or WM_SYSKEYDOWN (not a repeat) or a button-down message.
enum Focus : std::uint32_t { focus_gained, focus_lost, app_active, app_inactive, kFocusKinds };
enum FreeDown : std::uint32_t { dinput_key, dinput_button, window_key, window_button, kFreeDownKinds };
inline constinit std::atomic<std::uint32_t> focus_events[kFocusKinds]{};
inline constinit std::atomic<std::uint32_t> free_downs[kFreeDownKinds]{};
inline void count_focus(Focus kind) noexcept { focus_events[kind].fetch_add(1, std::memory_order_relaxed); }
inline void count_free_down(FreeDown kind, std::uint32_t count = 1) noexcept {
  free_downs[kind].fetch_add(count, std::memory_order_relaxed);
}
inline void count_masked(Masked kind, bool held) noexcept {
  (held ? masked_held : masked_after)[kind].fetch_add(1, std::memory_order_relaxed);
}

#else

class CountingScope {
 public:
  CountingScope() noexcept {}  // user-provided, so that an unused scope is not a warning
};

#endif

}  // namespace grace::host::counters
