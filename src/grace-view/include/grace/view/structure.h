// SPDX-License-Identifier: MIT
// structure.h: a space's structure as the in-game menu shows it, for the parity check with the browser view (§9.3, U6,
// D333, D334). For each page the menu shows (a browser-only one is the browser's alone, D258), and each of its tabs or
// a flow's steps, a block: a line "== <space> <page>[#<tab or step>]", the frame (PageView::frame()), then every focus
// stop (PageView::structure()), walked as a player walks it with ↑ and ↓, each folded section, Advanced and row drawer
// opened as it is reached, each element's state as it first showed. Nothing is published but a flow's step, unless
// the dump is given what its space published (StructureData, D336): then each page shows it, its page commands
// answered a page at a time. An element is a line: its name, label, value and state, tab-separated, the state's words
// joined by "; ". The browser view's check writes the same lines from its own elements
// (web/tests/support/structure.ts).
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

// What a space published, for a dump with its data in (D336): its topics, by name, each body as the space publishes
// it (fixtures/<id>/topics.json), and the rows its page commands answer, by command (fixtures/<id>/paged.json's
// "commands"), each {page_size, columns, rows}.
struct StructureData {
  protocol::Json topics = protocol::Json::object();
  protocol::Json paged = protocol::Json::object();
};

// The dump over a space's pages and settings at their defaults. `increment` as PageView::set_increment takes it (empty:
// every page); a page absent at it is left out, as from the menu. With `data`, each page shows what it published, and
// each page command it asks is answered by answer_page(); a command it does not hold is accepted with nothing, as the
// browser's fixture transport accepts it. `beside` is another space's view, as the menu holds one for each: its search
// words are this one's too (D508). False with `why` if the pages do not load.
bool structure_dump(const protocol::SpacePages& pages, const protocol::SettingsDescription& settings,
                    std::string_view increment, std::string& out, std::string& why, const StructureVisit& visit = {},
                    const StructureData* data = nullptr, const PageView* beside = nullptr);

// A page of a paged command's rows (D254), as the browser's fixture transport answers it (web/src/model/paging.ts's
// answerPage): its rows of the scope asked for, filtered by each column's value, searched in every column, sorted as
// asked and cut `page_size` rows at a time (1 to 200); the cursor ("o" and the next row's place) is opaque to the view.
protocol::Json answer_page(const protocol::Json& fixture, const protocol::Json& args);

// One element's line, with the state given (the state it first showed).
std::string structure_line(const PageView::Element& element, const std::vector<std::string>& state);

}  // namespace grace::view
