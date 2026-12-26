// SPDX-License-Identifier: MIT
// faces.h: which of GraceUI's own font files each type role is drawn in (§3.4, D167, D267), by family and weight, for
// the host's bake and for grace-dev's check of words cut short (D380). Pure: names only, no file is read here.
#pragma once

#include <array>
#include <cstdint>
#include <string_view>

#include "grace/tokens.h"

namespace grace::view {

// The files in GraceUI's fonts folder; Cinzel publishes no static 500 or 600, so Regular and Bold serve.
enum MenuFile : std::uint8_t {
  noto_regular, noto_semibold, noto_mono, cinzel_regular, cinzel_bold, garamond_regular, garamond_medium,
  garamond_semibold, garamond_italic, kMenuFiles
};
inline constexpr std::array<std::string_view, kMenuFiles> kMenuFileNames = {
    "NotoSans-Regular.ttf",   "NotoSans-SemiBold.ttf",   "NotoSansMono-Regular.ttf",
    "Cinzel-Regular.ttf",     "Cinzel-Bold.ttf",         "EBGaramond-Regular.ttf",
    "EBGaramond-Medium.ttf",  "EBGaramond-SemiBold.ttf", "EBGaramond-Italic.ttf"};

constexpr MenuFile menu_file(const tokens::Type& type) noexcept {
  switch (type.font) {
    case tokens::Font::display: return type.weight >= 600 ? cinzel_bold : cinzel_regular;
    case tokens::Font::serif:
      if (type.italic) {
        return garamond_italic;  // a quotation's (1.31, D372); the tokens give the serif alone an italic
      }
      return type.weight >= 600 ? garamond_semibold : type.weight >= 500 ? garamond_medium : garamond_regular;
    case tokens::Font::sans: return type.weight >= 600 ? noto_semibold : noto_regular;
    case tokens::Font::mono: return noto_mono;
  }
  return noto_regular;
}

// Whether a role is drawn in a serif or display face, which Plain text draws in Noto Sans instead (§3.4, D267).
constexpr bool serif_role(const tokens::Type& type) noexcept {
  return type.font == tokens::Font::display || type.font == tokens::Font::serif;
}

// A serif or display role's Noto Sans in Plain text: SemiBold for Cinzel's titles and for a weight of 600 or more, as
// the browser view draws them (§3.4); Regular for the rest (no Noto Sans Medium ships).
constexpr MenuFile plain_file(const tokens::Type& type) noexcept {
  return type.font == tokens::Font::display || type.weight >= 600 ? noto_semibold : noto_regular;
}

// Whether a file holds the four arrows of the menu's key hints and Related links; the others take them from the mono.
constexpr bool has_arrows(MenuFile file) noexcept {
  return file == noto_mono || file == garamond_regular || file == garamond_medium || file == garamond_semibold ||
         file == garamond_italic;
}

// The menu's characters, in Dear ImGui's form (pairs, then 0): the default ranges (with the joined fi and fl, D493) and
// the arrows.
inline constexpr std::uint32_t kMenuRanges[] = {0x0020, 0x007E, 0x00A0, 0x00FF, 0x0100, 0x017F, 0x2000, 0x206F,
                                                0x2190, 0x2193, 0xFB01, 0xFB02, 0xFFFD, 0xFFFD, 0};

}  // namespace grace::view
