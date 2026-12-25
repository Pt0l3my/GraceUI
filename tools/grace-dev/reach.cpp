// SPDX-License-Identifier: MIT
// reach.cpp: the stops a player without a mouse cannot come to (reach.h).
#include "reach.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <map>
#include <set>
#include <string_view>
#include <utility>

#include "grace/view/page_view.h"
#include "grace/view/structure.h"
#include "widths.h"

namespace grace::dev {
namespace {

constexpr std::size_t kStops = 2000;  // a page's, before the walk gives up on it
constexpr int kReads = 40;            // presses of one direction that only scroll, before the next stop (D383)

struct PageWalk {
  std::string where;
  std::vector<std::string> names;             // as the structure lists them
  std::map<std::string, std::string> labels;  // every stop named, by its name
  std::set<std::string> reached;
  std::set<std::string> sends;
};

// Each direction from every stop it leads to, on copies of the view, with a layout after each press as in the game.
void walk(const view::PageView& opened, const view::Viewport& port, const view::Fonts& fonts, PageWalk& page) {
  view::DisplayList list;
  std::deque<view::PageView> open{opened};
  open.front().layout(port, fonts, list);
  page.reached.insert(open.front().focused());
  while (!open.empty() && page.reached.size() < kStops) {
    const view::PageView at = std::move(open.front());
    open.pop_front();
    for (const view::Key key : {view::Key::down, view::Key::up, view::Key::right, view::Key::left}) {
      view::PageView next = at;
      for (int i = 0; i < kReads; ++i) {
        const std::string from = next.focused();
        const float scrolled = next.scroll();
        const view::Action action = next.input(view::Input{key, false, true, false});
        next.layout(port, fonts, list);
        if (action.kind == view::Action::Kind::command && (key == view::Key::down || key == view::Key::up)) {
          page.sends.insert(from);
        }
        if (next.focused() != from || next.scroll() == scrolled) {
          break;
        }
      }
      if (page.reached.insert(next.focused()).second) {
        open.push_back(std::move(next));
      }
    }
  }
}

}  // namespace

bool reach(const SpaceData& space, const CutRequest& request, ReachResult& out, std::string& why) {
  out = {};
  Widths widths;
  if (!widths.load(request.fonts, request.plain, why)) {
    return false;
  }
  const view::Viewport port{request.width, request.height,
                            request.height / 1080.0f * static_cast<float>(request.ui_scale)};
  std::vector<PageWalk> pages;
  const auto visit = [&](view::PageView& view, const std::vector<view::PageView::Element>& elements,
                         std::string_view where) {
    const std::string page(where.substr(where.find(' ') + 1));
    if (pages.empty() || pages.back().where != page) {  // the frame's stops, the first call of each page or tab
      pages.push_back({});
      pages.back().where = page;
      walk(view, port, widths.fonts(), pages.back());
      return;
    }
    PageWalk& now = pages.back();
    now.reached.insert(view.focused());
    for (const view::PageView::Element& e : elements) {
      if (now.labels.emplace(e.name, e.label).second) {
        now.names.push_back(e.name);
      }
    }
  };
  const view::StructureData data = published(space);
  std::string dump;
  if (!view::structure_dump(space.pages, space.settings, request.increment, dump, why, visit, &data)) {
    why = space.origin + ": " + why;
    return false;
  }
  for (const PageWalk& page : pages) {
    out.stops += page.names.size();
    for (const std::string& name : page.names) {
      if (!page.reached.contains(name)) {
        out.unreached.push_back({page.where, name, page.labels.at(name)});
      }
    }
    for (const std::string& name : page.sends) {
      const auto label = page.labels.find(name);
      out.sends.push_back({page.where, name, label != page.labels.end() ? label->second : std::string()});
    }
  }
  return true;
}

std::string reach_text(const SpaceData& space, const CutRequest& request, const ReachResult& result) {
  std::string out;
  for (const Unreached& one : result.unreached) {
    out += one.where + "\t" + one.name + "\t" + one.label + "\n";
  }
  for (const Unreached& one : result.sends) {
    out += one.where + "\t" + one.name + "\t" + one.label + "\tup or down sends a command here\n";
  }
  out += "# " + space.id + " at " + std::to_string(static_cast<int>(request.width)) + "x" +
         std::to_string(static_cast<int>(request.height)) + ", ui.scale " + std::to_string(request.ui_scale).substr(0, 4) +
         (request.plain ? ", Plain text" : "") + ": " + std::to_string(result.unreached.size()) + " of " +
         std::to_string(result.stops) + " stops out of reach without a mouse\n";
  return out;
}

}  // namespace grace::dev
