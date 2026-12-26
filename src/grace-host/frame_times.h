// What GraceUI costs the game's frames, in every build (D487): the Present detour counts each frame of the bound swap
// chain, and GraceUI's own thread tells it in the log, after 1, 3, 5 and 10 minutes of frames, every 10 from then on,
// and once more as the game's window or its swap chain ends.
#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>

namespace grace::host::frame_times {

// What draw.cpp adds up within one frame, in the performance counter's ticks; the Present detour takes them while the
// frame is its thread's (D490).
inline constinit std::atomic<std::int64_t> driver_ticks{0};  // inside ExecuteCommandLists and Signal on GraceUI's frame
inline constinit std::atomic<std::int64_t> mods_ticks{0};    // inside the mods' on_present callbacks
inline constinit std::atomic<bool> drew_panels{false};       // it drew at least one mod's panel

std::int64_t ticks() noexcept;                      // the performance counter
std::uint64_t ns_of(std::int64_t ticks) noexcept;  // 0 for none, or less

// The presenting thread, after each frame of the bound swap chain: when its Present came, GraceUI's own part of it, and
// in that the driver's and the mods' callbacks', in ticks; the generation of the holder whose menu it drew, 0 for none;
// and whether GraceUI's renderer and faces are made: the frames until then, that one among them, are the start's. No
// wait, no allocation (invariant 10).
void count(std::int64_t start, std::int64_t own, std::int64_t driver, std::int64_t mods, std::uint32_t menu,
           bool panels, bool made) noexcept;

// Any thread: the game's window or the bound swap chain ends, so what was counted is told now.
void ending() noexcept;

// GraceUI's own thread: how long it may sleep, and the lines when they are due.
DWORD wait_ms() noexcept;
void serve() noexcept;

}  // namespace grace::host::frame_times
