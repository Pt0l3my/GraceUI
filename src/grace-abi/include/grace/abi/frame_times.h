// frame_times.h: what GraceUI costs the game's frames, counted in every build and told in graceui.log (§8, U4, D487),
// so that an evening of play answers it by itself. The presenting thread adds each frame, without waiting or allocating
// (invariant 10); any thread reads. Numbers alone (PV3). Pure.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <initializer_list>

namespace grace::abi {

// Times, each counted in the bucket it falls in: sixteen to an octave above 4 us, so that a share of them is known to
// within a sixteenth, and never told as less than it was. Past a second all are alike.
class TimeHistogram {
 public:
  static constexpr std::uint32_t kUnitNs = 256;  // the narrowest bucket
  static constexpr std::uint32_t kPerOctave = 16;
  static constexpr std::uint32_t kBuckets = 304;

  // Times over `budget_ns` are counted apart, exactly; 0 for no budget.
  explicit constexpr TimeHistogram(std::uint32_t budget_ns) noexcept : budget_ns_(budget_ns) {}

  void add(std::uint64_t ns) noexcept;

  struct Read {
    std::uint64_t count = 0;
    std::uint64_t over = 0;  // of them, over the budget
    std::uint64_t median_ns = 0;
    std::uint64_t p99_ns = 0;  // 99 in 100 took no longer
    std::uint64_t worst_ns = 0;
  };
  Read read() const noexcept;

  static std::uint32_t bucket_of(std::uint64_t ns) noexcept;
  static std::uint64_t end_of(std::uint32_t bucket) noexcept;  // the first time past it, in ns

 private:
  std::uint32_t budget_ns_;
  std::atomic<std::uint32_t> buckets_[kBuckets] = {};
  std::atomic<std::uint64_t> over_{0};
  std::atomic<std::uint64_t> worst_ns_{0};
};

// One of the game's frames, as GraceUI's Present detour saw it.
struct FrameCost {
  std::uint64_t start_ns = 0;   // when the game's Present came, by a steady clock
  std::uint64_t own_ns = 0;     // GraceUI's own work on the presenting thread, the mods' callbacks included
  std::uint64_t driver_ns = 0;  // beside it, inside the driver's ExecuteCommandLists and Signal for GraceUI's frame
  std::uint64_t mods_ns = 0;    // of own_ns, inside the mods' on_present callbacks
  std::uint32_t menu = 0;       // the generation of the holder whose menu the frame drew; 0 for none
  bool panels = false;          // the frame drew a mod's panel
  bool starting = false;        // GraceUI was still making its renderer or its faces: counted apart, no frame of play
};

inline constexpr std::uint32_t kMenuBudgetNs = 800'000;     // §8: the menu open, 1440p, 99 frames in 100
inline constexpr std::uint32_t kPanelsBudgetNs = 1'000'000; // §8: all panels together, the menu closed
inline constexpr std::uint32_t kFirstFrames = 5;            // an opening's first frames (D342)

class FrameTimes {
 public:
  constexpr FrameTimes() noexcept = default;

  // The presenting thread's, one frame at a time.
  void add(const FrameCost& frame) noexcept;

  // How often the game showed a frame, pauses of a tenth of a second and more left out (a loading screen, a tab-out).
  struct Rate {
    std::uint64_t frames = 0;
    double per_second = 0.0;
  };
  struct Read {
    std::uint64_t start = 0;                    // the start's frames, and the longest of them
    std::uint64_t start_worst_ns = 0;
    TimeHistogram::Read menu, menu_driver;      // frames that drew the menu: open, or fading in or out
    TimeHistogram::Read panels, panels_driver;  // the others that drew a mod's panel
    TimeHistogram::Read rest;                   // and those that drew neither (a notice, or nothing)
    TimeHistogram::Read mods;                   // the callbacks together, in frames where any ran
    std::uint64_t openings = 0;                 // of the menu
    std::uint64_t opening_worst_ns = 0;         // over the first kFirstFrames of each
    Rate closed, open;                          // the game's frames with the menu closed, and open
  };
  Read read() const noexcept;
  std::uint64_t frames() const noexcept { return frames_.load(std::memory_order_relaxed); }

 private:
  struct Gaps {
    std::atomic<std::uint64_t> count{0};
    std::atomic<std::uint64_t> ns{0};
  };
  static Rate rate_of(const Gaps& gaps) noexcept;

  TimeHistogram menu_{kMenuBudgetNs}, menu_driver_{0};
  TimeHistogram panels_{kPanelsBudgetNs}, panels_driver_{0};
  TimeHistogram rest_{0}, mods_{0};
  Gaps closed_, open_;
  std::atomic<std::uint64_t> start_{0};
  std::atomic<std::uint64_t> start_worst_ns_{0};
  std::atomic<std::uint64_t> openings_{0};
  std::atomic<std::uint64_t> opening_worst_ns_{0};
  std::atomic<std::uint64_t> frames_{0};
  // The frame before, the presenting thread's own; atomic because a game may present from one thread and then another.
  std::atomic<std::uint64_t> last_start_ns_{0};
  std::atomic<std::uint32_t> last_menu_{0};
  std::atomic<std::uint32_t> opening_left_{0};
};

// The log's lines for what was counted in `seconds`, each beginning "frame times in N s: ", none for a kind no frame
// was of; answers how many. The forms are fixed: tools read them (docs/modders/troubleshooting.md).
inline constexpr std::size_t kTimeLines = 7;
inline constexpr std::size_t kTimeLineBytes = 150;
using TimeLines = char[kTimeLines][kTimeLineBytes];
std::size_t time_lines(const FrameTimes::Read& read, std::uint64_t seconds, TimeLines& out) noexcept;

// When the lines are next told, in seconds from the first frame, after `passed` of them: at 1, 3, 5 and 10 minutes, so
// that a short session has them too, then every 10 (EST).
constexpr std::uint64_t next_told(std::uint64_t passed) noexcept {
  for (const std::uint64_t at : {60u, 180u, 300u}) {
    if (passed < at) {
      return at;
    }
  }
  return (passed / 600 + 1) * 600;
}

}  // namespace grace::abi
