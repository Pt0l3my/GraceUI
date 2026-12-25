// SPDX-License-Identifier: MIT
// reach.h: the stops of a space's pages that a player without a mouse cannot come to in the in-game menu (D462). Every
// page and tab is laid out as --cut-words lays it out, its fixtures published; from where it opens each of the four
// directions is pressed, from every stop they come to in turn, and the structure dump's own walk opens each folded part
// with Enter as it comes to it (structure.h). A stop the structure names that neither focused is a mouse's alone.
// (The walk is EldenNet's, 2026-12-25: it found a page's action above a master list, D461.)
#pragma once

#include <string>
#include <vector>

#include "cut_words.h"

namespace grace::dev {

struct Unreached {
  std::string where;  // "<page>[#<tab>]"
  std::string name;   // the stop's, as --structure has it: "action:forget"
  std::string label;
};

struct ReachResult {
  std::vector<Unreached> unreached;  // in the pages' order
  std::vector<Unreached> sends;      // a stop where up or down alone sent the space a command
  std::size_t stops = 0;             // the pages' stops, each once a page or tab; the rail and the top bar are left out
};

// False with `why` for a fonts folder without GraceUI's faces, or a space whose pages do not load.
bool reach(const SpaceData& space, const CutRequest& request, ReachResult& out, std::string& why);

// A line for each, tab-separated: where, the stop, its label; and a last line of counts.
std::string reach_text(const SpaceData& space, const CutRequest& request, const ReachResult& result);

}  // namespace grace::dev
