// SPDX-License-Identifier: MIT
// structure.cpp: a space's structure as the in-game menu shows it (structure.h).
#include "grace/view/structure.h"

#include <algorithm>
#include <map>

namespace grace::view {
namespace {

using protocol::Json;

Action press(PageView& view, Key key) { return view.input(Input{key, false}); }

bool closed(const PageView::Element& e) {
  return std::find(e.state.begin(), e.state.end(), "closed") != e.state.end();
}

}  // namespace

std::string structure_line(const PageView::Element& element, const std::vector<std::string>& state) {
  std::string words;
  for (const std::string& w : state) {
    words += (words.empty() ? "" : "; ") + w;
  }
  return element.name + "\t" + element.label + "\t" + element.value + "\t" + words + "\n";
}

bool structure_dump(const protocol::SpacePages& pages, const protocol::SettingsDescription& settings,
                    std::string_view increment, std::string& out, std::string& why, const StructureVisit& visit) {
  out.clear();
  for (const protocol::Page& page : pages.pages) {
    if (page.browser_only.value_or(false)) {
      continue;  // in the browser alone (D258)
    }
    const std::size_t tabs = page.tabs && !page.tabs->empty() ? page.tabs->size() : 1;
    for (std::size_t t = 0; t < tabs; ++t) {
      PageView view;
      if (!view.load(pages, settings, why)) {
        return false;
      }
      view.set_increment(increment);
      if (!view.present(page.id) || !view.open(page.id)) {
        break;  // absent at this increment (D173), or not shown with its switch at its default (D258)
      }
      if (page.flow && page.tabs) {
        // A flow's step is its space's to choose (D278): published, as the space would.
        view.set_topic(page.flow->topic, Json::object({{"step", Json((*page.tabs)[t].id)}}));
      } else {
        for (std::size_t i = 0; i < t; ++i) {
          press(view, Key::next_tab);
        }
      }
      const std::string where =
          pages.space + " " + page.id + (page.tabs && !page.tabs->empty() ? "#" + (*page.tabs)[t].id : std::string());
      out += "== " + where + "\n";
      std::map<std::string, std::vector<std::string>> first;  // each element's state as it first showed
      const auto seen = [&] {
        for (const PageView::Element& e : view.structure()) {
          first.emplace(e.name, e.state);
        }
      };
      seen();
      const std::vector<PageView::Element> frame = view.frame();
      if (visit) {
        visit(view, frame, where);
      }
      for (int i = 0; i < 400; ++i) {
        press(view, Key::up);  // to the first element of the page's focus order
      }
      std::string last;
      for (int guard = 0; guard < 2000; ++guard) {
        const std::string f = view.focused();
        if (f == last) {
          break;  // ↓ at the end of the order stays
        }
        last = f;
        seen();
        const std::vector<PageView::Element> now = view.structure();
        if (visit) {
          visit(view, now, where);
        }
        for (const PageView::Element& e : now) {
          if (e.name == f && closed(e)) {
            press(view, Key::activate);  // opens a folded section or Advanced
            seen();
          }
        }
        press(view, Key::down);
      }
      for (const PageView::Element& e : frame) {
        out += structure_line(e, e.state);
      }
      for (const PageView::Element& e : view.structure()) {
        out += structure_line(e, first[e.name]);
      }
    }
  }
  return true;
}

}  // namespace grace::view
