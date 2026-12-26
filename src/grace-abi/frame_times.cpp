#include "grace/abi/frame_times.h"

#include <algorithm>
#include <bit>
#include <cstdio>

namespace grace::abi {
namespace {

constexpr std::uint64_t kMostNs = std::uint64_t{1} << 30;    // longer is counted as this: about a second
constexpr std::uint64_t kPauseNs = 100'000'000;              // a gap between two frames that is a pause, not a rate
constexpr std::uint64_t kRateFrames = 60;                    // fewer say nothing of a rate

void raise_to(std::atomic<std::uint64_t>& worst, std::uint64_t value) noexcept {
  std::uint64_t seen = worst.load(std::memory_order_relaxed);
  while (value > seen && !worst.compare_exchange_weak(seen, value, std::memory_order_relaxed)) {
  }
}

double ms(std::uint64_t ns) noexcept { return static_cast<double>(ns) / 1e6; }

}  // namespace

std::uint32_t TimeHistogram::bucket_of(std::uint64_t ns) noexcept {
  const std::uint64_t units = std::min(ns, kMostNs - 1) / kUnitNs;
  if (units < kPerOctave) {
    return static_cast<std::uint32_t>(units);
  }
  const int shift = std::bit_width(units) - std::bit_width(kPerOctave);
  return kPerOctave * static_cast<std::uint32_t>(shift + 1) + static_cast<std::uint32_t>((units >> shift) % kPerOctave);
}

std::uint64_t TimeHistogram::end_of(std::uint32_t bucket) noexcept {
  if (bucket < kPerOctave) {
    return std::uint64_t{bucket + 1} * kUnitNs;
  }
  const std::uint32_t shift = bucket / kPerOctave - 1;
  return (std::uint64_t{kPerOctave + bucket % kPerOctave + 1} << shift) * kUnitNs;
}

void TimeHistogram::add(std::uint64_t ns) noexcept {
  buckets_[bucket_of(ns)].fetch_add(1, std::memory_order_relaxed);
  if (budget_ns_ != 0 && ns > budget_ns_) {
    over_.fetch_add(1, std::memory_order_relaxed);
  }
  raise_to(worst_ns_, ns);
}

TimeHistogram::Read TimeHistogram::read() const noexcept {
  std::uint32_t seen[kBuckets];
  Read out;
  for (std::uint32_t i = 0; i < kBuckets; ++i) {
    seen[i] = buckets_[i].load(std::memory_order_relaxed);
    out.count += seen[i];
  }
  out.over = std::min(over_.load(std::memory_order_relaxed), out.count);
  out.worst_ns = worst_ns_.load(std::memory_order_relaxed);
  const auto share = [&](std::uint64_t percent) -> std::uint64_t {
    const std::uint64_t rank = (out.count * percent + 99) / 100;  // so many took no longer
    std::uint64_t passed = 0;
    for (std::uint32_t i = 0; i < kBuckets; ++i) {
      passed += seen[i];
      if (passed >= rank) {
        return std::min(end_of(i), out.worst_ns);
      }
    }
    return out.worst_ns;
  };
  if (out.count > 0) {
    out.median_ns = share(50);
    out.p99_ns = share(99);
  }
  return out;
}

void FrameTimes::add(const FrameCost& frame) noexcept {
  frames_.fetch_add(1, std::memory_order_relaxed);
  if (frame.starting) {
    start_.fetch_add(1, std::memory_order_relaxed);
    raise_to(start_worst_ns_, frame.own_ns);
    return;
  }
  const std::uint32_t last_menu = last_menu_.exchange(frame.menu, std::memory_order_relaxed);
  const std::uint64_t last_start = last_start_ns_.exchange(frame.start_ns, std::memory_order_relaxed);
  if (last_start != 0 && frame.start_ns > last_start && frame.start_ns - last_start < kPauseNs &&
      (last_menu != 0) == (frame.menu != 0)) {
    Gaps& gaps = frame.menu != 0 ? open_ : closed_;
    gaps.count.fetch_add(1, std::memory_order_relaxed);
    gaps.ns.fetch_add(frame.start_ns - last_start, std::memory_order_relaxed);
  }
  if (frame.menu != 0) {
    menu_.add(frame.own_ns);
    menu_driver_.add(frame.driver_ns);
    if (frame.menu != last_menu) {
      openings_.fetch_add(1, std::memory_order_relaxed);
      opening_left_.store(kFirstFrames, std::memory_order_relaxed);
    }
    if (const std::uint32_t left = opening_left_.load(std::memory_order_relaxed); left > 0) {
      opening_left_.store(left - 1, std::memory_order_relaxed);
      raise_to(opening_worst_ns_, frame.own_ns);
    }
  } else if (frame.panels) {
    panels_.add(frame.own_ns);
    panels_driver_.add(frame.driver_ns);
  } else {
    rest_.add(frame.own_ns);
  }
  if (frame.mods_ns > 0) {
    mods_.add(frame.mods_ns);
  }
}

FrameTimes::Rate FrameTimes::rate_of(const Gaps& gaps) noexcept {
  Rate out;
  out.frames = gaps.count.load(std::memory_order_relaxed);
  const std::uint64_t ns = gaps.ns.load(std::memory_order_relaxed);
  out.per_second = ns > 0 ? static_cast<double>(out.frames) * 1e9 / static_cast<double>(ns) : 0.0;
  return out;
}

FrameTimes::Read FrameTimes::read() const noexcept {
  Read out;
  out.start = start_.load(std::memory_order_relaxed);
  out.start_worst_ns = start_worst_ns_.load(std::memory_order_relaxed);
  out.menu = menu_.read();
  out.menu_driver = menu_driver_.read();
  out.panels = panels_.read();
  out.panels_driver = panels_driver_.read();
  out.rest = rest_.read();
  out.mods = mods_.read();
  out.openings = openings_.load(std::memory_order_relaxed);
  out.opening_worst_ns = opening_worst_ns_.load(std::memory_order_relaxed);
  out.closed = rate_of(closed_);
  out.open = rate_of(open_);
  return out;
}

std::size_t time_lines(const FrameTimes::Read& read, std::uint64_t seconds, TimeLines& out) noexcept {
  std::size_t lines = 0;
  const auto told = [&](const char* what, const TimeHistogram::Read& own, const TimeHistogram::Read& driver,
                        std::uint32_t budget_ns) {
    if (own.count == 0) {
      return;
    }
    std::snprintf(out[lines++], kTimeLineBytes,
                  "frame times in %llu s: %s: %llu frames, %.2f ms median, %.2f p99, %.2f worst, %llu over %.2f; the "
                  "driver %.2f p99",
                  static_cast<unsigned long long>(seconds), what, static_cast<unsigned long long>(own.count),
                  ms(own.median_ns), ms(own.p99_ns), ms(own.worst_ns), static_cast<unsigned long long>(own.over),
                  ms(budget_ns), ms(driver.p99_ns));
  };
  if (read.start > 0) {
    std::snprintf(out[lines++], kTimeLineBytes, "frame times in %llu s: the start: %llu frames, %.2f ms worst",
                  static_cast<unsigned long long>(seconds), static_cast<unsigned long long>(read.start),
                  ms(read.start_worst_ns));
  }
  told("the menu open", read.menu, read.menu_driver, kMenuBudgetNs);
  told("panels alone", read.panels, read.panels_driver, kPanelsBudgetNs);
  if (read.rest.count > 0) {
    std::snprintf(out[lines++], kTimeLineBytes,
                  "frame times in %llu s: neither: %llu frames, %.2f ms median, %.2f p99, %.2f worst",
                  static_cast<unsigned long long>(seconds), static_cast<unsigned long long>(read.rest.count),
                  ms(read.rest.median_ns), ms(read.rest.p99_ns), ms(read.rest.worst_ns));
  }
  if (read.openings > 0) {
    std::snprintf(out[lines++], kTimeLineBytes,
                  "frame times in %llu s: the menu's openings: %llu, %.2f ms worst in their first %u frames",
                  static_cast<unsigned long long>(seconds), static_cast<unsigned long long>(read.openings),
                  ms(read.opening_worst_ns), kFirstFrames);
  }
  if (read.mods.count > 0) {
    std::snprintf(out[lines++], kTimeLineBytes,
                  "frame times in %llu s: the mods' own drawing: %llu frames, %.2f ms median, %.2f p99, %.2f worst",
                  static_cast<unsigned long long>(seconds), static_cast<unsigned long long>(read.mods.count),
                  ms(read.mods.median_ns), ms(read.mods.p99_ns), ms(read.mods.worst_ns));
  }
  if (read.closed.frames >= kRateFrames) {
    if (read.open.frames >= kRateFrames) {
      std::snprintf(out[lines++], kTimeLineBytes,
                    "frame times in %llu s: the game: %.1f frames a second with the menu closed, %.1f with it open",
                    static_cast<unsigned long long>(seconds), read.closed.per_second, read.open.per_second);
    } else {
      std::snprintf(out[lines++], kTimeLineBytes,
                    "frame times in %llu s: the game: %.1f frames a second with the menu closed",
                    static_cast<unsigned long long>(seconds), read.closed.per_second);
    }
  }
  return lines;
}

}  // namespace grace::abi
