// What GraceUI costs the game's frames, as graceui.log tells it (frame_times.h, D487).
#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "alloc_counter.h"
#include "grace/abi/frame_times.h"

using grace::abi::FrameCost;
using grace::abi::FrameTimes;
using grace::abi::TimeHistogram;

namespace {

std::vector<std::string> lines_of(const FrameTimes& times, std::uint64_t seconds) {
  grace::abi::TimeLines lines;
  const std::size_t count = grace::abi::time_lines(times.read(), seconds, lines);
  REQUIRE(count <= grace::abi::kTimeLines);
  return {lines, lines + count};
}

FrameCost frame(std::uint64_t start_us, std::uint64_t own_us, std::uint32_t menu = 0, bool panels = false,
                std::uint64_t driver_us = 0, std::uint64_t mods_us = 0) {
  return {start_us * 1000, own_us * 1000, driver_us * 1000, mods_us * 1000, menu, panels};
}

}  // namespace

TEST_CASE("the buckets follow each other without a gap, each a sixteenth of its time or 256 ns wide") {
  std::uint64_t from = 0;
  for (std::uint32_t i = 0; i < TimeHistogram::kBuckets; ++i) {
    const std::uint64_t to = TimeHistogram::end_of(i);
    REQUIRE(to > from);
    CHECK(TimeHistogram::bucket_of(from) == i);
    CHECK(TimeHistogram::bucket_of(to - 1) == i);
    CHECK(to - from <= std::max<std::uint64_t>(TimeHistogram::kUnitNs, from / TimeHistogram::kPerOctave));
    from = to;
  }
  CHECK(from == std::uint64_t{1} << 30);
  CHECK(TimeHistogram::bucket_of(from) == TimeHistogram::kBuckets - 1);
  CHECK(TimeHistogram::bucket_of(~std::uint64_t{0}) == TimeHistogram::kBuckets - 1);
}

TEST_CASE("a share is never told as less than it was, nor more than a sixteenth over it; the budget's count is exact") {
  std::mt19937_64 random(7);
  for (int round = 0; round < 40; ++round) {
    TimeHistogram times(800'000);
    std::vector<std::uint64_t> all(1 + random() % 5000);
    std::lognormal_distribution<double> spread(11.0 + round % 5, 0.2 + 0.05 * (round % 12));
    for (std::uint64_t& ns : all) {
      ns = static_cast<std::uint64_t>(spread(random));
      times.add(ns);
    }
    std::sort(all.begin(), all.end());
    const TimeHistogram::Read read = times.read();
    CHECK(read.count == all.size());
    CHECK(read.worst_ns == all.back());
    const auto over = std::count_if(all.begin(), all.end(), [](std::uint64_t ns) { return ns > 800'000; });
    CHECK(read.over == static_cast<std::uint64_t>(over));
    const auto near = [&](std::uint64_t told, std::uint64_t percent) {
      const std::uint64_t was = all[(all.size() * percent + 99) / 100 - 1];
      return told >= was && told <= was + std::max<std::uint64_t>(was / 16, 256);
    };
    CHECK(near(read.median_ns, 50));
    CHECK(near(read.p99_ns, 99));
  }
}

TEST_CASE("nothing counted tells nothing") {
  const TimeHistogram none(1);
  const TimeHistogram::Read read = none.read();
  CHECK(read.count == 0);
  CHECK(read.p99_ns == 0);
  const auto times = std::make_unique<FrameTimes>();
  CHECK(lines_of(*times, 60).empty());
}

TEST_CASE("each frame counts for what it drew, and the lines say it in fixed forms") {
  const auto times = std::make_unique<FrameTimes>();
  std::uint64_t at = 1'000'000;
  for (int i = 0; i < 3; ++i) {  // GraceUI makes its renderer and its faces
    FrameCost first = frame(at += 16'667, i == 0 ? 220'000 : 20);
    first.starting = true;
    times->add(first);
  }
  for (int i = 0; i < 300; ++i) {
    times->add(frame(at += 16'667, 10));
  }
  for (int i = 0; i < 600; ++i) {
    times->add(frame(at += 16'667, 60, 0, true, 30, 40));
  }
  for (int i = 0; i < 200; ++i) {  // the menu opens: its first frame 1.2 ms, one later frame 0.9
    times->add(frame(at += 20'000, i == 0 ? 1200 : i == 100 ? 900 : 300, 4, true, 100));
  }
  at += 5'000'000;  // a pause: a tab-out, no frame rate
  for (int i = 0; i < 100; ++i) {  // opened again
    times->add(frame(at += 20'000, 300, 5, false, 100));
  }
  CHECK(times->frames() == 1203);
  const std::vector<std::string> lines = lines_of(*times, 600);
  REQUIRE(lines.size() == 7);
  CHECK(lines[0] == "frame times in 600 s: the start: 3 frames, 220.00 ms worst");
  CHECK(lines[1] ==
        "frame times in 600 s: the menu open: 300 frames, 0.31 ms median, 0.31 p99, 1.20 worst, 2 over 0.80; the driver "
        "0.10 p99");
  CHECK(lines[2] ==
        "frame times in 600 s: panels alone: 600 frames, 0.06 ms median, 0.06 p99, 0.06 worst, 0 over 1.00; the driver "
        "0.03 p99");
  CHECK(lines[3] == "frame times in 600 s: neither: 300 frames, 0.01 ms median, 0.01 p99, 0.01 worst");
  CHECK(lines[4] == "frame times in 600 s: the menu's openings: 2, 1.20 ms worst in their first 5 frames");
  CHECK(lines[5] == "frame times in 600 s: the mods' own drawing: 600 frames, 0.04 ms median, 0.04 p99, 0.04 worst");
  CHECK(lines[6] ==
        "frame times in 600 s: the game: 60.0 frames a second with the menu closed, 50.0 with it open");
}

TEST_CASE("an opening while the last one fades out counts, and only an opening's first frames are its own") {
  FrameTimes times;
  std::uint64_t at = 1'000'000;
  for (int i = 0; i < 10; ++i) {
    times.add(frame(at += 1000, i == 5 ? 700 : 100, 7));  // the sixth frame is no longer the opening's
  }
  CHECK(times.read().openings == 1);
  CHECK(times.read().opening_worst_ns == 100'000);
  times.add(frame(at += 1000, 200, 8));  // another holder at once
  CHECK(times.read().openings == 2);
  CHECK(times.read().opening_worst_ns == 200'000);
  times.add(frame(at += 1000, 10));
  times.add(frame(at += 1000, 300, 8));
  CHECK(times.read().openings == 3);
}

TEST_CASE("the longest lines fit the log's room") {
  FrameTimes::Read read;
  const TimeHistogram::Read most{99'999'999, 99'999'999, 999'990'000, 999'990'000, 999'990'000'000};
  read.menu = read.menu_driver = read.panels = read.panels_driver = read.rest = read.mods = most;
  read.openings = 99'999;
  read.start = 99'999'999;
  read.start_worst_ns = 999'990'000'000;
  read.opening_worst_ns = 999'990'000'000;
  read.closed = read.open = {99'999'999, 9999.9};
  grace::abi::TimeLines lines;
  const std::size_t count = grace::abi::time_lines(read, 999'999, lines);
  REQUIRE(count == grace::abi::kTimeLines);
  for (std::size_t i = 0; i < count; ++i) {
    CAPTURE(lines[i]);
    CHECK(std::string_view(lines[i]).size() < grace::abi::kTimeLineBytes - 1);
  }
}

TEST_CASE("the lines are told at 1, 3, 5 and 10 minutes, then every 10") {
  std::vector<std::uint64_t> told;
  for (std::uint64_t at = 0; at < 3000;) {
    told.push_back(at = grace::abi::next_told(at));
  }
  CHECK(told == std::vector<std::uint64_t>{60, 180, 300, 600, 1200, 1800, 2400, 3000});
  CHECK(grace::abi::next_told(61) == 180);  // a thread that woke late
  CHECK(grace::abi::next_told(599) == 600);
}

TEST_CASE("counting allocates nothing, and may be read meanwhile") {
  const auto times = std::make_unique<FrameTimes>();
  std::thread presenting([&] {
    const grace::abi::test::Counting counting;
    for (std::uint64_t i = 1; i <= 20'000; ++i) {
      times->add(frame(i * 100, i % 900, i % 400 < 100 ? 1 : 0, true, 5, i % 3));
    }
    CHECK(counting.counts().allocations == 0);
    CHECK(counting.counts().frees == 0);
  });
  for (int i = 0; i < 50; ++i) {
    const FrameTimes::Read read = times->read();
    CHECK(read.menu.count + read.panels.count <= 20'001);
    CHECK(read.menu.over <= read.menu.count);
  }
  presenting.join();
  CHECK(times->frames() == 20'000);
}
