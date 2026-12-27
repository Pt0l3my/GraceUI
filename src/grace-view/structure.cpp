// SPDX-License-Identifier: MIT
// structure.cpp: a space's structure as the in-game menu shows it (structure.h).
#include "grace/view/structure.h"

#include <algorithm>
#include <map>

#include "grace/view/filter.h"

namespace grace::view {
namespace {

using protocol::Json;

// Each page command the view asks is answered as the browser's fixture transport answers it: from the fixture's rows,
// or accepted with nothing where it holds none (web/src/transport/fixture-space.ts).
void answer_pages(PageView& view, const StructureData* data) {
  if (data == nullptr) {
    return;  // nothing published: a page asked for stays loading, as in the browser's check, which answers nothing
  }
  for (int round = 0; round < 16; ++round) {
    const std::vector<PageView::PageRequest> asked = view.take_page_requests();
    if (asked.empty()) {
      return;
    }
    for (const PageView::PageRequest& a : asked) {
      protocol::Result result;
      result.space = a.command.space;
      result.ok = true;
      if (const auto fixture = data->paged.find(a.command.name); fixture != data->paged.end()) {
        result.body = answer_page(*fixture, a.command.args);
      }
      view.page_answer(a.where, result);
    }
  }
}

// The moment a page waits for what its space may never publish, over (D431, D432): all it published is given already.
void wait_over(PageView& view, std::int64_t& now) {
  view.tick(now += 1000);
  view.tick(now += 1000);
}

Action press(PageView& view, Key key, const StructureData* data) {
  Action action = view.input(Input{key, false});
  answer_pages(view, data);
  return action;
}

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

Json answer_page(const Json& fixture, const Json& args) {
  const Json none = Json::array();
  const Json& all =
      fixture.is_object() && fixture.contains("rows") && fixture["rows"].is_array() ? fixture["rows"] : none;
  const Json columns = fixture.is_object() && fixture.contains("columns") ? fixture["columns"] : Json::array();
  const bool scoped = args.is_object() && args.contains("scope") && args["scope"].is_string();
  Json rows = Json::array();
  for (const Json& r : all) {
    if (!scoped || (r.is_object() && r.contains("scope") && r["scope"] == args["scope"])) {
      rows.push_back(r);
    }
  }
  protocol::FilterBar bar;
  FilterState state;
  if (args.is_object() && args.contains("filters") && args["filters"].is_object()) {
    bar.filters.emplace();
    for (const auto& [column, value] : args["filters"].items()) {
      bar.filters->push_back(protocol::FilterOption{column, column, std::nullopt, std::nullopt});
      state.chosen.push_back(value.is_string() ? std::optional<std::string>(value.get<std::string>()) : std::nullopt);
    }
  }
  if (args.is_object() && args.contains("sort") && args["sort"].is_object() && args["sort"].contains("key") &&
      args["sort"]["key"].is_string()) {
    const Json& sort = args["sort"];
    const bool down = sort.contains("direction") && sort["direction"] == "descending";
    bar.sort = std::vector<protocol::SortOption>{
        {sort["key"].get<std::string>(), sort["key"].get<std::string>(),
         down ? protocol::SortDirection::descending : protocol::SortDirection::ascending}};
  }
  if (args.is_object() && args.contains("search") && args["search"].is_string()) {
    bar.search.emplace();
    for (const Json& c : columns) {
      if (c.is_object() && c.contains("id") && c["id"].is_string()) {
        bar.search->columns.push_back(c["id"].get<std::string>());
      }
    }
    state.search = args["search"].get<std::string>();
  }
  const std::vector<std::size_t> order = visible_rows(rows, bar, state);
  std::size_t cursor = 0;
  if (args.is_object() && args.contains("cursor") && args["cursor"].is_string()) {
    const std::string& c = args["cursor"].get_ref<const std::string&>();
    if (c.size() >= 2 && c.size() <= 7 && c[0] == 'o' &&
        std::all_of(c.begin() + 1, c.end(), [](char d) { return d >= '0' && d <= '9'; })) {
      cursor = static_cast<std::size_t>(std::stoul(c.substr(1)));
    }
  }
  const double asked = fixture.is_object() && fixture.contains("page_size") && fixture["page_size"].is_number()
                           ? fixture["page_size"].get<double>()
                           : 1.0;
  const auto size = static_cast<std::size_t>(std::clamp(asked, 1.0, 200.0));
  Json page = Json::array();
  for (std::size_t i = cursor; i < order.size() && i < cursor + size; ++i) {
    page.push_back(rows[order[i]]);
  }
  Json out = Json::object({{"columns", columns}, {"rows", page}, {"total", order.size()}});
  if (cursor + size < order.size()) {
    out["next"] = "o" + std::to_string(cursor + size);
  }
  return out;
}

bool structure_dump(const protocol::SpacePages& pages, const protocol::SettingsDescription& settings,
                    std::string_view increment, std::string& out, std::string& why, const StructureVisit& visit,
                    const StructureData* data, const PageView* beside) {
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
      if (beside != nullptr) {
        view.set_search_others({{std::string(), std::string(), beside}});
      }
      if (data != nullptr) {
        for (const auto& [topic, body] : data->topics.items()) {
          view.set_topic(topic, body);  // what the space published, before the page opens (D336)
        }
      }
      if (!view.present(page.id) || !view.open(page.id)) {
        break;  // absent at this increment (D173), or not shown with its switch at its default (D258)
      }
      answer_pages(view, data);
      std::int64_t now = 0;
      wait_over(view, now);
      if (page.flow && page.tabs) {
        // A flow's step is its space's to choose (D278): published, as the space would.
        Json step = data != nullptr && data->topics.contains(page.flow->topic) &&
                            data->topics[page.flow->topic].is_object()
                        ? data->topics[page.flow->topic]
                        : Json::object();
        step["step"] = (*page.tabs)[t].id;
        view.set_topic(page.flow->topic, step);
        wait_over(view, now);  // its sections shown with a topic (D443)
      } else if (page.tabs && !page.tabs->empty()) {
        // A tab shown with a topic (D432) is there for some of the list's rows alone: the first that has it, or none.
        const std::string& id = (*page.tabs)[t].id;
        for (std::string chosen = view.focused(); page.master && !view.tab_there(id);) {
          press(view, Key::down, data);
          wait_over(view, now);
          if (view.focused() == chosen || view.focused().rfind("item:", 0) != 0) {
            break;  // past the list's last row
          }
          chosen = view.focused();
        }
        if (!view.tab_there(id)) {
          continue;
        }
        for (std::size_t i = 0; i < t && view.tab() != id; ++i) {
          press(view, Key::next_tab, data);
        }
        wait_over(view, now);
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
        press(view, Key::up, data);  // to the first element of the page's focus order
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
            press(view, Key::activate, data);  // opens a folded section, Advanced or a row's drawer
            seen();
          }
        }
        // A master list's first row goes into its detail (D215): the walk keeps it chosen, as the browser's first row
        // stays chosen, where ↓ through the list would choose each row in turn.
        const Key on = f.rfind("item:", 0) == 0 ? Key::right : Key::down;
        float from = view.scroll();
        press(view, on, data);
        // ↓ reads past what has no stops, focus staying (D383): on to the next stop, or the page's end.
        for (int reads = 0; reads < 2000 && view.focused() == f && view.scroll() != from; ++reads) {
          from = view.scroll();
          press(view, on, data);
        }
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
