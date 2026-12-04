// SPDX-License-Identifier: MIT
// structure.h: a space's structure as the in-game menu shows it, for the parity check with the browser view (§9.3, U6,
// D333, D334). For each page the menu shows (a browser-only one is the browser's alone, D258), and each of its tabs or
// a flow's steps, a block: a line "== <space> <page>[#<tab or step>]", the frame (PageView::frame()), then every focus
// stop (PageView::structure()), with nothing published but a flow's step, walked as a player walks it with ↑ and ↓,
// each folded section and Advanced opened as it is reached, each element's state as it first showed. An element is a
// line: its name, label, value and state, tab-separated, the state's words joined by "; ". The browser view's check
// writes the same lines from its own elements (web/tests/support/structure.ts).
#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "grace/protocol/messages.h"
#include "grace/view/page_view.h"

namespace grace::view {

// Called at each stop of the walk, the frame's first, with the view and the elements then shown, and the block's
// heading ("<space> <page>[#<tab>]"): for a check of what the layout drew there.
using StructureVisit =
    std::function<void(PageView& view, const std::vector<PageView::Element>& elements, std::string_view where)>;

// The dump over a space's pages and settings at their defaults. `increment` as PageView::set_increment takes it (empty:
// every page); a page absent at it is left out, as from the menu. False with `why` if the pages do not load.
bool structure_dump(const protocol::SpacePages& pages, const protocol::SettingsDescription& settings,
                    std::string_view increment, std::string& out, std::string& why, const StructureVisit& visit = {});

// One element's line, with the state given (the state it first showed).
std::string structure_line(const PageView::Element& element, const std::vector<std::string>& state);

}  // namespace grace::view
