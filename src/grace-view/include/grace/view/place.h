// SPDX-License-Identifier: MIT
// place.h: how two numbers move on the screen while an arrow is held (protocol 1.42, D506). A tap moves by one step; held,
// the steps come slowly at first and faster and faster, at their fastest 3 s after the press. The browser's
// web/src/model/place-hold.ts does the same, both on fixtures/place-cases.json.
#pragma once

#include <cstdint>

namespace grace::view {

inline constexpr std::int64_t kPlaceWaitMs = 300;   // a press this short is a tap
inline constexpr std::int64_t kPlaceFullMs = 3000;  // held this long, it is at its fastest
inline constexpr double kPlaceSlow = 8;             // steps a second as it begins

// The most steps a second a number between `lo` and `hi` moves at: a quarter of its way, between 20 and 600.
double place_fastest(double lo, double hi, double step) noexcept;

// The steps an arrow has made since its press, held for `ms`: 1 for a tap.
std::int64_t place_steps(std::int64_t ms, double fastest) noexcept;

}  // namespace grace::view
