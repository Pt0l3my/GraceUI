#include "frame_times.h"

#include <algorithm>
#include <cwchar>

#include "grace/abi/frame_times.h"
#include "hooks.h"
#include "log.h"

namespace grace::host::frame_times {
namespace {

constexpr std::uint64_t kEndFrames = 60;  // an end is told only with so many frames since the last lines

constinit grace::abi::FrameTimes g_times;
constinit std::atomic<std::uint64_t> g_first_ms{0};  // when the first frame was counted; 0 before it
constinit std::atomic<bool> g_ending{false};
constinit std::atomic<bool> g_started{false};  // the frame before found GraceUI's renderer and faces made
// GraceUI's own thread's alone.
constinit std::uint64_t g_next_ms = 0;      // when the next lines are due; 0 before the first frame
constinit std::uint64_t g_told_frames = 0;  // counted when the last ones were told

// When lines are due after `passed_ms` of frames; in a test build, GRACEUI_TEST_FRAME_TIMES_MS after the last.
std::uint64_t due_after(std::uint64_t passed_ms) noexcept {
#if defined(GRACEUI_TEST_EXPORTS)
  static const unsigned long every = [] {
    wchar_t text[16] = {};
    const DWORD length = GetEnvironmentVariableW(L"GRACEUI_TEST_FRAME_TIMES_MS", text, 16);
    const unsigned long ms = length > 0 && length < 16 ? std::wcstoul(text, nullptr, 10) : 0;
    return ms >= 200 && ms <= 600'000 ? ms : 0;
  }();
  if (every != 0) {
    return passed_ms + every;
  }
#endif
  return grace::abi::next_told(passed_ms / 1000) * 1000;
}

void tell(std::uint64_t passed_ms) noexcept {
  grace::abi::TimeLines lines;
  const std::size_t count = grace::abi::time_lines(g_times.read(), (passed_ms + 500) / 1000, lines);
  for (std::size_t i = 0; i < count; ++i) {
    log_line("%s", lines[i]);
  }
}

}  // namespace

std::int64_t ticks() noexcept {
  LARGE_INTEGER now{};
  QueryPerformanceCounter(&now);
  return now.QuadPart;
}

std::uint64_t ns_of(std::int64_t ticks) noexcept {
  LARGE_INTEGER frequency{};
  QueryPerformanceFrequency(&frequency);
  const double ns = static_cast<double>(ticks) * 1e9 / static_cast<double>(frequency.QuadPart);
  return ns > 0 ? static_cast<std::uint64_t>(ns) : 0;
}

void count(std::int64_t start, std::int64_t own, std::int64_t driver, std::uint32_t menu, bool panels,
           bool made) noexcept {
  const std::int64_t mods = mods_ticks.exchange(0, std::memory_order_relaxed);
  g_times.add({ns_of(start), ns_of(own - driver), ns_of(driver), ns_of(mods), menu, panels,
               !g_started.exchange(made, std::memory_order_relaxed)});
  if (g_first_ms.load(std::memory_order_relaxed) == 0) {
    g_first_ms.store(GetTickCount64(), std::memory_order_release);
    hooks::wake();  // GraceUI's own thread counts the minutes from here
  }
}

void ending() noexcept {
  g_ending.store(true, std::memory_order_release);
  hooks::wake();
}

DWORD wait_ms() noexcept {
  if (g_next_ms == 0) {
    return INFINITE;  // the first frame wakes the thread
  }
  const std::uint64_t now = GetTickCount64();
  return now >= g_next_ms ? 1 : static_cast<DWORD>(std::min<std::uint64_t>(g_next_ms - now, 600'000));
}

void serve() noexcept {
  const std::uint64_t first = g_first_ms.load(std::memory_order_acquire);
  if (first == 0) {
    return;
  }
  const std::uint64_t now = GetTickCount64();
  const std::uint64_t passed = now - std::min(first, now);
  if (g_next_ms == 0) {
    g_next_ms = first + due_after(0);
  }
  const bool ends = g_ending.exchange(false, std::memory_order_acq_rel);
  const std::uint64_t frames = g_times.frames();
  if (now < g_next_ms && !(ends && frames >= g_told_frames + kEndFrames)) {
    return;
  }
  if (now >= g_next_ms) {
    g_next_ms = first + due_after(passed);
  }
  if (frames != g_told_frames) {  // a game that shows no frame has nothing new to tell
    g_told_frames = frames;
    tell(passed);
  }
}

}  // namespace grace::host::frame_times
