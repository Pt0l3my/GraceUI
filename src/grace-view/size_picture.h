// SPDX-License-Identifier: MIT
// size_picture.h: the small picture under a slider of what size its number gives (protocol 1.45, D543): a person with a
// screen beside them, or the display with a box at its foot, as large as the value says, and the default's size in a faint
// edge behind it. The browser draws the same (web/src/ui/size-picture.tsx): the numbers here are its numbers.
#pragma once

#include "cursor.h"
#include "grace/protocol/messages.h"
#include "grace/view/display.h"

namespace grace::view {

inline constexpr float kSizePictureW = 184.0f;  // in design pixels
inline constexpr float kSizePictureH = 112.0f;

// `size` is the value as a share of its default, 1 for the default itself.
void size_picture(Cursor& c, protocol::SettingPreview what, Rect at, float size, float s, std::uint8_t alpha);

}  // namespace grace::view
