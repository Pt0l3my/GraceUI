// SPDX-License-Identifier: MIT
// widths.h: GraceUI's faces by their widths alone, read from its fonts folder, for laying a page out as the in-game menu
// does with no atlas to bake: a glyph's quad is a box of no matter, for only what is drawn, and where, is looked at.
#pragma once

#include <array>
#include <filesystem>
#include <string>
#include <vector>

#include "grace/view/faces.h"
#include "grace/view/page_view.h"

namespace grace::dev {

class Widths {
 public:
  // `plain`: Plain text (ui.plain_text). False with `why` for a folder without GraceUI's faces.
  bool load(const std::filesystem::path& folder, bool plain, std::string& why);
  const view::Fonts& fonts() const noexcept { return fonts_; }

 private:
  std::array<std::vector<view::Glyph>, view::kMenuFiles> glyphs_;
  std::array<view::Face, view::kMenuFiles> faces_{};
  view::Fonts fonts_;
};

}  // namespace grace::dev
