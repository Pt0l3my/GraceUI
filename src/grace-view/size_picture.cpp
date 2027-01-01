// SPDX-License-Identifier: MIT
// size_picture.cpp: what size a number gives, drawn (size_picture.h).
#include "size_picture.h"

#include <algorithm>
#include <cmath>

namespace grace::view {

void size_picture(Cursor& c, protocol::SettingPreview what, Rect at, float size, float s, std::uint8_t alpha) {
  const float k = std::clamp(size, 0.1f, 2.5f);
  const float edge = std::max(1.0f, std::round(s));
  const auto box = [&](float x, float y, float w, float h) {
    return Rect{at.x + std::round(x * s), at.y + std::round(y * s), std::round(w * s), std::round(h * s)};
  };
  // The screen or the box itself: its ground, its edge, a title in gold and three rows, or one line of words.
  const auto panel = [&](const Rect& r, int rows) {
    c.fill(r, Colour::ground_4, std::round(2 * s), alpha);
    c.stroke(r, Colour::gold, edge, std::round(2 * s), alpha);
    const float in = std::max(edge, std::round(r.w * 0.1f));
    const float line = std::max(edge, std::round(r.h * (rows > 1 ? 0.05f : 0.1f)));
    if (rows > 1) {
      c.fill(Rect{r.x + in, r.y + std::round(r.h * 0.13f), std::round(r.w * 0.5f), line}, Colour::gold, 0, alpha);
      for (int i = 0; i < rows; ++i) {
        c.fill(Rect{r.x + in, r.y + std::round(r.h * (0.36f + 0.18f * static_cast<float>(i))), r.w - 2 * in, line},
               Colour::ink_faint, 0, alpha);
      }
    } else {
      c.fill(Rect{r.x + in, r.y + std::round((r.h - line) / 2), std::round(r.w * 0.55f), line}, Colour::ink_faint, 0, alpha);
    }
  };
  if (what == protocol::SettingPreview::beside) {
    // A person of 1.75 m is 40 high; the screen is about as high and as wide as they are at the default's size, with its
    // middle at their head, and never in the ground.
    constexpr float kGround = 106;
    constexpr float kPerson = 40;
    constexpr float kScreen = 40;
    const auto stands = [&](float share) {
      const float side = kScreen * share;
      const float middle = std::max(kPerson * 0.83f, side / 2 + 4);
      return box(52, kGround - middle - side / 2, side, side);
    };
    c.fill(box(4, kGround, kSizePictureW - 8, 1), Colour::edge, 0, alpha);
    c.circle(box(24, kGround - kPerson, 11, 11), Colour::ink_mute, alpha);
    c.fill(box(21, kGround - kPerson + 13, 17, kPerson - 13), Colour::ink_mute, std::round(5 * s), alpha);
    panel(stands(k), 3);
    if (std::fabs(k - 1) > 0.01f) {
      c.stroke(stands(1), Colour::ink_faint, edge, std::round(2 * s), alpha);
    }
    return;
  }
  // The display, 16 by 9, and the box at its foot.
  constexpr float kWide = 176;
  constexpr float kHigh = 99;
  const auto lies = [&](float share) {
    const float w = std::min(kWide - 8, 72 * share);
    const float h = std::min(kHigh - 8, 22 * share);
    return box(4 + (kWide - w) / 2, 6 + kHigh - 5 - h, w, h);
  };
  c.fill(box(4, 6, kWide, kHigh), Colour::ground_well, std::round(3 * s), alpha);
  c.stroke(box(4, 6, kWide, kHigh), Colour::edge, edge, std::round(3 * s), alpha);
  panel(lies(k), 1);
  if (std::fabs(k - 1) > 0.01f) {
    c.stroke(lies(1), Colour::ink_faint, edge, std::round(2 * s), alpha);
  }
}

}  // namespace grace::view
