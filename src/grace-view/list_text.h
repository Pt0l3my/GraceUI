// SPDX-License-Identifier: MIT
// list_text.h: words on several lines, as a list's rows and a grid's foot both have them (list_view.cpp, list_grid.cpp).
#pragma once

#include <cmath>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "cursor.h"

namespace grace::view {

inline constexpr float kFootCap = 22.0f;     // a key's cap at a list's foot
inline constexpr float kFootButton = 30.0f;  // and its button, where it has one (D541)
// How high the foot is at scale `s`: the keys' words while the list holds the input, else a little room.
inline float foot_high(float s, bool held, bool button) noexcept {
  return std::round(10 * s) + (held ? std::round((button ? kFootButton : kFootCap) * s) + std::round(12 * s) : 0.0f);
}

struct Lines {
  std::vector<std::string> at;
};

// `text` on as many lines as it needs within `w`, the last of `most` holding the rest, which is cut there.
Lines wrapped(const Cursor& c, std::string_view text, TypeRole role, float w, std::size_t most);

}  // namespace grace::view
