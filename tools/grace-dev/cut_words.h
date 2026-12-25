// SPDX-License-Identifier: MIT
// cut_words.h: the words of a space's pages that the in-game menu cuts short (D380). GraceUI lays each page out as the
// menu does, every tab and step, walked to every focus stop with its folded parts opened (structure.h's walk), with the
// space's fixtures published and GraceUI's own faces' widths, read from its fonts folder; and lists each text that ends
// in an ellipsis because its room ran out. The browser view wraps such words, or shows them whole under the pointer; the
// menu has no pointer to rest there, so what it cuts a player cannot read.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "grace/view/structure.h"
#include "space_data.h"

namespace grace::dev {

// How a space's pages are laid out for a check over all of them: the words cut short here, and --reach (reach.h).
struct CutRequest {
  std::filesystem::path fonts;  // GraceUI's fonts folder
  float width = 1920;
  float height = 1080;
  double ui_scale = 1.25;
  bool plain = false;     // Plain text (ui.plain_text): Noto Sans for the serif and display faces
  std::string increment;  // as --structure's
};

struct CutWords {
  std::string where;  // "<page>[#<tab>]"
  std::string words;  // whole
  float width = 0;    // whole, on the display
  float room = 0;     // what was drawn, the ellipsis included
};

struct CutResult {
  std::vector<CutWords> cut;  // in the pages' order, each text once a page
  std::size_t texts = 0;      // the different texts looked at
};

// What a space's fixtures publish, as the structure dump takes it (D336).
view::StructureData published(const SpaceData& space);

// False with `why` for a fonts folder without GraceUI's faces, or a space whose pages do not load.
bool cut_words(const SpaceData& space, const CutRequest& request, CutResult& out, std::string& why);

// A line for each, tab-separated: where, the room and the whole width in pixels, the words; and a last line of counts.
std::string cut_words_text(const SpaceData& space, const CutRequest& request, const CutResult& result);

}  // namespace grace::dev
