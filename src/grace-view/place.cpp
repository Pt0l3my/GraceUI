// SPDX-License-Identifier: MIT
// place.cpp: see place.h.
#include "grace/view/place.h"

#include <algorithm>
#include <cmath>

namespace grace::view {

double place_fastest(double lo, double hi, double step) noexcept {
  const double steps = step > 0 ? (hi - lo) / step : 0;
  return std::clamp(steps / 4, 20.0, 600.0);
}

std::int64_t place_steps(std::int64_t ms, double fastest) noexcept {
  if (ms <= kPlaceWaitMs) {
    return 1;
  }
  // The rate goes from slow to fastest as the square of the time held, so that the first second stays fine: its sum.
  constexpr double full = static_cast<double>(kPlaceFullMs - kPlaceWaitMs) / 1000;
  const double held = static_cast<double>(ms - kPlaceWaitMs) / 1000;
  const double rising = std::min(held, full);
  const double steps = kPlaceSlow * rising + (fastest - kPlaceSlow) * rising * rising * rising / (3 * full * full) +
                       fastest * (held - rising);
  return 1 + static_cast<std::int64_t>(std::floor(steps + 1e-9));
}

}  // namespace grace::view
