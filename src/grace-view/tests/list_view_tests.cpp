// SPDX-License-Identifier: MIT
// list_view.h (D520): a list on a mod's own panel. What of its JSON is taken and how a refusal is worded; the keys, the
// pad and the mouse, and what they ask of the mod; the focus and the scroll across a new body; and a layout that keeps
// every word within the panel, at every size.
#include <doctest/doctest.h>

#include <cmath>
#include <string>
#include <vector>

#include "fake_face.h"
#include "grace/view/list_view.h"

namespace {

using namespace grace::view;
using Kind = ListAnswer::Kind;

constexpr const char* kWares = R"({"title": "Oswin the Lamplighter", "note": "4,820 runes",
  "tabs": [{"id": "talk", "label": "Talk"}, {"id": "buy", "label": "Buy"}, {"id": "sell", "label": "Sell"}],
  "tab": "buy",
  "rows": [
    {"id": "oil", "label": "Lamp oil, one flask", "note": "Burns for a night", "value": "120", "value_note": "6 left", "icon": "lamp"},
    {"id": "wick", "label": "Wick, a yard", "value": "40", "value_note": "12 left", "marked": true},
    {"id": "glass", "label": "Storm glass", "note": "For a lantern on the road", "value": "900", "off": true, "why": "Not enough runes"},
    {"id": "bell", "label": "The keeper's bell, which rings by itself when the fog comes in over the harbour wall", "value": "2,400"}]})";

ListBody body(std::string_view json) {
  ListBody out;
  std::string why;
  REQUIRE_MESSAGE(read_list(json, out, why), why);
  return out;
}

std::string refused(std::string_view json) {
  ListBody out;
  std::string why;
  CHECK_FALSE(read_list(json, out, why));
  return why;
}

std::string rows_of(int n, const char* extra = "") {
  std::string out = R"({"title": "Many", "rows": [)";
  for (int i = 0; i < n; ++i) {
    out += (i > 0 ? "," : "") + std::string(R"({"id": "r)") + std::to_string(i) + R"(", "label": "Row )" + std::to_string(i) + "\"" + extra + "}";
  }
  return out + "]}";
}

DisplayList laid(ListView& view, float width = 560, float most = 600, float scale = 1) {
  DisplayList list;
  view.layout(width, most, scale, test::fonts(), list);
  return list;
}

ListAnswer press(ListView& view, Key key, bool repeat = false) {
  Input in;
  in.key = key;
  in.repeat = repeat;
  return view.input(in);
}

ListAnswer click(ListView& view, const Rect& at) {
  const float x = at.x + at.w / 2;
  const float y = at.y + at.h / 2;
  CHECK(view.pointer(Pointer{Pointer::Kind::move, x, y}).kind == Kind::none);
  CHECK(view.pointer(Pointer{Pointer::Kind::press, x, y}).kind == Kind::none);
  return view.pointer(Pointer{Pointer::Kind::release, x, y});
}

}  // namespace

TEST_CASE("a list's JSON is taken whole, or refused naming the place and none of its words") {
  const ListBody b = body(kWares);
  CHECK(b.tabs.size() == 3);
  REQUIRE(b.rows.size() == 4);
  CHECK(b.rows[0].icon == grace::protocol::Icon::lamp);
  CHECK(b.rows[1].marked);
  CHECK(b.rows[2].off);
  CHECK(body(R"({"title": "A", "later": {"new": 1}})").rows.empty());  // a newer mod's member is passed over
  CHECK(body("{\"title\": \"A\\nB\"}").title == "A B");
  CHECK(refused("[]") == "not a JSON object");
  CHECK(refused("{\"title\": ") == "not a JSON object");
  CHECK(refused("{}") == "title: empty");
  CHECK(refused(R"({"title": 3})") == "title: not text");
  CHECK(refused(R"({"title": "A", "rows": {}})") == "rows: not a list of 200 at the most");
  CHECK(refused(R"({"title": "A", "rows": [1]})") == "rows[0]: not an object");
  CHECK(refused(R"({"title": "A", "rows": [{"id": "a", "label": "A"}, {"id": "a secret", "label": "B"}]})") ==
        "rows[1].id: 1 to 64 letters, digits, '.', '_', '-' and ':'");
  CHECK(refused(R"({"title": "A", "rows": [{"id": "a", "label": "A"}, {"id": "a", "label": "B"}]})") ==
        "rows[1].id: another has it already");
  CHECK(refused(R"({"title": "A", "rows": [{"id": "a"}]})") == "rows[0].label: empty");
  CHECK(refused(R"({"title": "A", "rows": [{"id": "a", "label": "A", "icon": "dragon"}]})") ==
        "rows[0].icon: not one of GraceUI's");
  CHECK(refused(R"({"title": "A", "rows": [{"id": "a", "label": "A", "off": "yes"}]})") == "rows[0].off: not true or false");
  CHECK(refused(R"({"title": "A", "tabs": [{"id": "a", "label": "A"}], "tab": "b"})") == "tab: not one of tabs");
  CHECK(refused(rows_of(201)) == "rows: not a list of 200 at the most");
  CHECK(refused("{\"title\": \"" + std::string(81, 'x') + "\"}") == "title: longer than 80 characters");
  CHECK(refused(std::string(kListBytesMax + 1, ' ')) == "longer than 65536 bytes");
}

TEST_CASE("it answers nothing until it holds the input; then the menu's keys walk it") {
  ListView view;
  view.set(body(kWares));
  laid(view);
  CHECK(press(view, Key::activate).kind == Kind::none);
  CHECK(view.focused().empty());
  view.set_held(true);
  laid(view);
  CHECK(view.focused() == "wick");  // the one talked about
  ListAnswer a = press(view, Key::activate);
  CHECK(a.kind == Kind::row);
  CHECK(a.id == "wick");
  CHECK(press(view, Key::activate, true).kind == Kind::none);  // a held Enter presses once
  press(view, Key::down);
  CHECK(view.focused() == "glass");
  CHECK(press(view, Key::activate).kind == Kind::none);  // off
  press(view, Key::down);
  press(view, Key::down);
  CHECK(view.focused() == "bell");  // the end is the end
  press(view, Key::previous_page);
  CHECK(view.focused() == "oil");
  a = press(view, Key::next_tab);
  CHECK(a.kind == Kind::tab);
  CHECK(a.id == "sell");
  CHECK(press(view, Key::next_tab).kind == Kind::none);  // no way on
  a = press(view, Key::left);
  CHECK(a.id == "buy");
  CHECK(press(view, Key::back).kind == Kind::back);
  CHECK(press(view, Key::back, true).kind == Kind::none);
  view.set_held(false);
  CHECK(press(view, Key::down).kind == Kind::none);
}

TEST_CASE("the mouse presses the row and the tab it was pressed and let go on") {
  ListView view;
  view.set(body(kWares));
  view.set_held(true);
  laid(view);
  ListAnswer a = click(view, *view.row_box("oil"));
  CHECK(a.kind == Kind::row);
  CHECK(a.id == "oil");
  CHECK(view.focused() == "oil");
  CHECK(click(view, *view.row_box("glass")).kind == Kind::none);
  a = click(view, *view.tab_box("talk"));
  CHECK(a.kind == Kind::tab);
  CHECK(a.id == "talk");
  CHECK(click(view, *view.tab_box("talk")).kind == Kind::none);  // open already
  // Pressed on one and let go on another: neither.
  const Rect from = *view.row_box("oil");
  const Rect to = *view.row_box("bell");
  view.pointer(Pointer{Pointer::Kind::press, from.x + 9, from.y + 9});
  CHECK(view.pointer(Pointer{Pointer::Kind::release, to.x + 9, to.y + 9}).kind == Kind::none);
  Pointer right{Pointer::Kind::press, from.x + 9, from.y + 9};
  right.button = kButtonRight;
  view.pointer(right);
  right.kind = Pointer::Kind::release;
  CHECK(view.pointer(right).kind == Kind::none);
}

TEST_CASE("a long one scrolls: by the focus, the wheel, the stick and its bar") {
  ListView view;
  view.set(body(rows_of(60)));
  view.set_held(true);
  laid(view);
  CHECK(view.scrolls());
  CHECK(view.height() <= 600.5f);
  CHECK(view.scroll() == 0);
  for (int i = 0; i < 30; ++i) {
    press(view, Key::down);
  }
  laid(view);
  CHECK(view.focused() == "r30");
  CHECK(view.row_box("r30").has_value());
  CHECK_FALSE(view.row_box("r0").has_value());
  Pointer wheel{Pointer::Kind::wheel, 100, 300};
  wheel.wheel = 100;
  view.pointer(wheel);
  laid(view);
  CHECK(view.scroll() == 0);
  CHECK(view.focused() == "r30");  // the wheel moves no focus
  wheel.wheel = -1000;
  view.pointer(wheel);
  laid(view);
  CHECK(view.row_box("r59").has_value());
  press(view, Key::scroll_up);
  const float before = view.scroll();
  press(view, Key::scroll_up);
  CHECK(view.scroll() < before);
  // Its bar, dragged from top to bottom.
  view.pointer(Pointer{Pointer::Kind::press, 555, 60});
  view.pointer(Pointer{Pointer::Kind::move, 555, -1000});
  CHECK(view.scroll() == 0);
  view.pointer(Pointer{Pointer::Kind::move, 555, 5000});
  laid(view);
  CHECK(view.row_box("r59").has_value());
  CHECK(view.pointer(Pointer{Pointer::Kind::release, 555, 5000}).kind == Kind::none);
}

TEST_CASE("a new body keeps the focus on its row and the scroll where it was; another tab starts at its top") {
  ListView view;
  view.set(body(rows_of(60)));
  view.set_held(true);
  laid(view);
  for (int i = 0; i < 30; ++i) {
    press(view, Key::down);
  }
  laid(view);
  const float at = view.scroll();
  ListBody less = view.body();
  less.rows.erase(less.rows.begin());  // one sold out above
  view.set(less);
  laid(view);
  CHECK(view.focused() == "r30");
  CHECK(view.scroll() == doctest::Approx(at));
  less.rows.erase(less.rows.begin() + 29);  // the one it was on
  view.set(less);
  laid(view);
  CHECK(view.focused() == "r31");
  view.set(body(R"({"title": "Many", "tabs": [{"id": "a", "label": "A"}, {"id": "b", "label": "B"}], "tab": "b",
                    "rows": [{"id": "x", "label": "X"}, {"id": "y", "label": "Y"}]})"));
  laid(view);
  CHECK(view.focused() == "x");
  CHECK(view.scroll() == 0);
  view.set(body(R"({"title": "None", "empty": "Sold out."})"));
  laid(view);
  CHECK(view.focused().empty());
  CHECK(press(view, Key::activate).kind == Kind::none);
  press(view, Key::down);
}

TEST_CASE("a question stands whole over its answers, scrolls with them, and may have no way back") {
  const auto asked = [](const std::string& text, const char* ids, const char* more = "") {
    const std::string id(ids);
    return body(R"({"title": "Tinker", "text": ")" + text + R"(", "rows": [{"id": ")" + id + R"(a", "label": "By the mill"},
                {"id": ")" + id + R"(b", "label": "I'll wait"}])" + more + "}");
  };
  const auto of = [](const DisplayList& list, const Item& i) { return list.text.substr(i.text_first, i.text_size); };
  const auto said = [&](const DisplayList& list, std::string_view words) {
    return std::any_of(list.items.begin(), list.items.end(), [&](const Item& i) { return of(list, i).find(words) != std::string::npos; });
  };
  ListView view;
  view.set(asked("The bridge is out.", "q1."));
  view.set_held(true);
  DisplayList list = laid(view);
  const float one = view.height();
  CHECK(said(list, "The bridge is out."));
  CHECK(said(list, "Back"));
  CHECK_FALSE(said(list, "Nothing here."));
  CHECK(view.focused() == "q1.a");
  const std::optional<Rect> first = view.row_box("q1.a");
  REQUIRE(first);
  CHECK(view.pointer(Pointer{Pointer::Kind::move, first->x + 20, first->y - 10}).kind == Kind::none);  // the words are no row
  CHECK(click(view, *view.row_box("q1.b")).id == "q1.b");
  CHECK(press(view, Key::back).kind == Kind::back);

  // Longer than the screen is high: every word of it is there, and the focus leads down to the answers and up again.
  std::string longer;
  for (int i = 0; i < 60; ++i) {
    longer += (i > 0 ? " " : "") + std::string("word") + std::to_string(i);
  }
  view.set(asked(longer, "q2.", R"(, "back": false)"));
  list = laid(view, 300, 260);
  CHECK(view.height() <= 260.5f);
  CHECK(view.height() > one);
  CHECK(view.scrolls());
  CHECK(view.focused() == "q2.a");
  CHECK(view.row_box("q2.a"));  // what the keys would choose is in sight
  CHECK_FALSE(said(list, "Back"));
  CHECK(press(view, Key::back).kind == Kind::none);
  std::string read;
  for (int notch = 0; notch < 40; ++notch) {
    view.pointer(Pointer{Pointer::Kind::wheel, 100, 150, 1.0f});
  }
  CHECK(view.scroll() == 0);
  for (int notch = 0; notch < 40; ++notch) {
    list = laid(view, 300, 260);
    for (const Item& i : list.items) {
      read += of(list, i) + " ";
    }
    view.pointer(Pointer{Pointer::Kind::wheel, 100, 150, -0.5f});
  }
  for (int i = 0; i < 60; ++i) {
    CHECK_MESSAGE(read.find("word" + std::to_string(i)) != std::string::npos, i);
  }
  press(view, Key::down);
  laid(view, 300, 260);
  CHECK(view.focused() == "q2.b");
  CHECK(view.row_box("q2.b"));

  // Other words over the same rows are read from their first; and words alone need no "Nothing here.".
  view.set(asked("Well?", "q2."));
  list = laid(view, 300, 260);
  CHECK(view.scroll() == 0);
  CHECK(view.focused() == "q2.b");
  view.set(body(R"({"title": "Tinker", "text": "Good day."})"));
  list = laid(view, 300, 260);
  CHECK(said(list, "Good day."));
  CHECK_FALSE(said(list, "Nothing here."));
  CHECK(refused(R"({"title": "A", "back": "no"})") == "back: not true or false");
  CHECK(refused(R"({"title": "A", "text": 4})") == "text: not text");
}

TEST_CASE("a question longer than the screen is read to its beginning by the keys, and nothing unseen is chosen (D536)") {
  std::string text;
  while (text.size() < 950) {
    text += "The harbour master asks whether the lamp was lit. ";
  }
  for (const float ui : {1.0f, 1.25f, 1.5f}) {
    CAPTURE(ui);
    ListView view;
    view.set(body(R"({"title": "Orla", "back": false, "text": ")" + text + R"(", "rows": [{"id": "a", "label": "Yes"},
                  {"id": "b", "label": "No"}]})"));
    view.set_held(true);
    const auto lay = [&] { return laid(view, std::round(460 * ui), std::round(0.46f * 1080), ui); };
    lay();
    REQUIRE(view.scroll() > 0);  // it opens on its answers
    CHECK(view.focused() == "a");
    int presses = 0;
    while (view.scroll() > 0 && presses < 20) {
      press(view, presses % 2 == 0 ? Key::up : Key::previous_page);
      lay();
      ++presses;
    }
    CHECK(view.scroll() == 0);
    CHECK(presses <= 4);
    CHECK(view.focused() == "a");
    // Down goes on reading, to the first answer, and only then to the next.
    press(view, Key::down);
    lay();
    CHECK(view.scroll() > 0);
    CHECK(view.focused() == "a");
    for (int i = 0; i < 20 && view.focused() == "a"; ++i) {
      press(view, Key::down);
      lay();
    }
    CHECK(view.focused() == "b");
    // Read from its beginning by the wheel, no answer in sight: Enter shows the one in focus, and the next one chooses.
    for (int i = 0; i < 60; ++i) {
      press(view, Key::scroll_up);
    }
    lay();
    REQUIRE(view.scroll() == 0);
    CHECK(press(view, Key::activate).kind == Kind::none);
    lay();
    CHECK(view.scroll() > 0);
    const ListAnswer chosen = press(view, Key::activate);
    CHECK(chosen.kind == Kind::row);
    CHECK(chosen.id == "b");
  }
}

TEST_CASE("no word a list may have is cut: a row grows with them, and a grid makes room for them (D536)") {
  const auto words = [](std::size_t n) {
    std::string out;
    for (int i = 0; out.size() < n; ++i) {
      out += "w" + std::to_string(i) + " and then ";
    }
    out.resize(n);
    if (out.back() == ' ') {
      out.back() = '.';
    }
    return out;
  };
  const auto cut = [](const DisplayList& list) {
    return std::count_if(list.items.begin(), list.items.end(),
                         [](const Item& item) { return item.shape == Shape::text && item.text_width > 0; });
  };
  for (const float ui : {1.0f, 1.25f, 1.5f}) {
    CAPTURE(ui);
    const std::string row = R"({"id": "a", "label": ")" + words(200) + R"(", "note": ")" + words(400) + R"(", "value": "1,200"})";
    ListView view;
    view.set(body(R"({"title": "Orla", "rows": [)" + row + R"(, {"id": "b", "label": "A wick"}]})"));
    view.set_held(true);
    const auto lay = [&] {
      return laid(view, std::round(view.design_width() * ui), std::round(view.most_high() * 1080), ui);
    };
    CHECK(cut(lay()) == 0);
    for (int i = 0; i < 8 && view.focused() == "a"; ++i) {  // higher than the screen perhaps: read, then on
      press(view, Key::down);
      lay();
    }
    CHECK(view.focused() == "b");

    // A name as long as names are with the longest words there may be of it; and, where there is room, the longest name.
    const std::string good = R"({"id": "a", "label": ")" + words(ui > 1 ? 70 : 200) + R"(", "note": ")" + words(400) +
                             R"(", "value": "1,200"})";
    std::string goods = R"({"title": "Orla", "layout": "grid", "rows": [)" + good;
    for (int i = 0; i < 24; ++i) {
      goods += R"(, {"id": "g)" + std::to_string(i) + R"(", "label": "A wick", "note": "For a lamp.", "value": "4"})";
    }
    ListView grid;
    grid.set(body(goods + "]}"));
    grid.set_held(true);
    const auto lay_grid = [&] {
      return laid(grid, std::round(grid.design_width() * ui), std::round(grid.most_high() * 1080), ui);
    };
    const DisplayList first = lay_grid();
    const float high = grid.height();
    const auto seen = [&] {
      int out = 0;
      for (const char* id : {"a", "g4", "g9", "g14", "g19"}) {  // one in each line
        out += grid.row_box(id).has_value() ? 1 : 0;
      }
      return out;
    };
    CHECK(seen() >= 2);
    if (ui <= 1.25f) {  // as the menu is at its default, and smaller: all of them whole, but for the name in its own cell
      CHECK(cut(first) <= 1);
    }
    press(grid, Key::next);
    lay_grid();
    CHECK(grid.height() == high);  // the goods stay where they are from one to the next
  }
}

TEST_CASE("a tab the player turned to starts at its top, by the keys and by the mouse, wherever the focus was") {
  const auto tabbed = [](const char* tab, const char* rows) {
    return body(std::string(R"({"title": "Many", "tabs": [{"id": "a", "label": "A"}, {"id": "b", "label": "B"}], "tab": ")") +
                tab + R"(", "rows": [)" + rows + "]}");
  };
  const char* const three = R"({"id": "x", "label": "X"}, {"id": "y", "label": "Y"}, {"id": "z", "label": "Z"})";
  const char* const two = R"({"id": "p", "label": "P"}, {"id": "q", "label": "Q"})";
  for (const bool mouse : {false, true}) {
    ListView view;
    view.set(tabbed("a", three));
    view.set_held(true);
    laid(view);
    press(view, Key::down);
    press(view, Key::down);
    CHECK(view.focused() == "z");
    const ListAnswer a = mouse ? click(view, *view.tab_box("b")) : press(view, Key::next_tab);
    CHECK(a.id == "b");
    view.set(tabbed("b", two));
    laid(view);
    CHECK(view.focused() == "p");
    press(view, Key::down);
    view.set(tabbed("b", R"({"id": "r", "label": "R"}, {"id": "s", "label": "S"})"));  // the same tab's other rows
    laid(view);
    CHECK(view.focused() == "s");
  }
}

TEST_CASE("every word is within the panel at every size, wrapped rather than cut") {
  for (const float scale : {0.75f, 1.0f, 1.25f, 1.7f, 3.0f}) {
    for (const float width : {320.0f, 480.0f, 640.0f}) {
      for (const bool held : {false, true}) {
        ListView view;
        view.set(body(kWares));
        view.set_held(held);
        const DisplayList list = laid(view, width * scale, 700 * scale, scale);
        CAPTURE(scale);
        CAPTURE(width);
        CHECK(view.height() <= 700 * scale + 1);
        for (const Item& item : list.items) {
          if (item.shape == Shape::text) {
            const std::string text = list.text.substr(item.text_first, item.text_size);
            CAPTURE(text);
            CHECK(item.rect.x >= 0);
            CHECK(item.rect.right() <= width * scale + 1);
            if (width >= 480) {
              CHECK(item.text_width == 0);  // none cut short
            }
          }
        }
        for (const char* id : {"oil", "wick", "glass", "bell"}) {
          CHECK(view.row_box(id).has_value());
        }
      }
    }
  }
}

TEST_CASE("a list given between a press and its release: the press goes on over its own row, and never on another") {
  const auto priced = [](const char* rows) { return body(std::string(R"({"title": "T", "rows": [)") + rows + "]}"); };
  ListView view;
  view.set(priced(R"({"id": "a", "label": "A", "value": "1"}, {"id": "b", "label": "B", "value": "2"})"));
  view.set_held(true);
  laid(view);
  const Rect at = *view.row_box("b");
  const float x = at.x + at.w / 2;
  const float y = at.y + at.h / 2;
  // A new price: the row is chosen, laid out again or not.
  for (const bool again : {false, true}) {
    view.pointer(Pointer{Pointer::Kind::press, x, y});
    view.set(priced(R"({"id": "a", "label": "A", "value": "1"}, {"id": "b", "label": "B", "value": "9"})"));
    if (again) {
      laid(view);
    }
    const ListAnswer a = view.pointer(Pointer{Pointer::Kind::release, x, y});
    CHECK(a.kind == Kind::row);
    CHECK(a.id == "b");
    laid(view);
  }
  // Another row in its place, or none: nothing is chosen.
  for (const bool again : {false, true}) {
    view.set(priced(R"({"id": "a", "label": "A"}, {"id": "b", "label": "B"}, {"id": "c", "label": "C"})"));
    laid(view);
    view.pointer(Pointer{Pointer::Kind::press, x, y});
    view.set(priced(R"({"id": "a", "label": "A"}, {"id": "c", "label": "C"})"));
    if (again) {
      laid(view);
    }
    CHECK(view.pointer(Pointer{Pointer::Kind::release, x, y}).kind == Kind::none);
    CHECK(click(view, at).kind == (again ? Kind::row : Kind::none));  // c, once it has been drawn there
    laid(view);
  }
}

TEST_CASE("fewer tabs, or none, given just before a press on an old one: nothing is read past them") {
  ListView view;
  view.set(body(kWares));
  view.set_held(true);
  laid(view);
  const Rect last = *view.tab_box("sell");
  view.set(body(R"({"title": "T", "rows": [{"id": "a", "label": "A"}]})"));
  CHECK(click(view, last).kind == Kind::none);
  laid(view);
  CHECK(click(view, last).kind != Kind::tab);
  // The same between the press and the release.
  view.set(body(kWares));
  laid(view);
  view.pointer(Pointer{Pointer::Kind::press, last.x + 2, last.y + 2});
  view.set(body(R"({"title": "T", "rows": []})"));
  CHECK(view.pointer(Pointer{Pointer::Kind::release, last.x + 2, last.y + 2}).kind == Kind::none);
}

TEST_CASE("a list only looked at waits on the row talked about, in sight; the player's own focus stays theirs") {
  ListBody many = body(rows_of(60));
  ListView view;
  view.set(many);
  laid(view);
  many.rows[40].marked = true;
  view.set(many);
  laid(view);
  CHECK(view.row_box("r40").has_value());
  view.set_held(true);
  laid(view);
  CHECK(view.focused() == "r40");
  press(view, Key::down);
  many.rows[40].marked = false;
  many.rows[3].marked = true;
  view.set(many);
  laid(view);
  CHECK(view.focused() == "r41");
}

TEST_CASE("the scroll bar's drag goes on over a new list") {
  ListBody many = body(rows_of(60));
  ListView view;
  view.set(many);
  view.set_held(true);
  laid(view);
  const float x = 556;
  view.pointer(Pointer{Pointer::Kind::press, x, 200});
  view.pointer(Pointer{Pointer::Kind::move, x, 300});
  const float at = view.scroll();
  REQUIRE(at > 0);
  many.rows[2].value = "7";
  view.set(many);
  laid(view);
  view.pointer(Pointer{Pointer::Kind::move, x, 360});
  CHECK(view.scroll() > at);
}

// ---- A grid of pictures (D524; G55).

namespace {

ListBody goods(int n, const char* more = "") {
  std::string json = R"({"title": "Wares", "layout": "grid", "note": "1,240", "note_picture": 0, "tab": "all",
    "tabs": [{"id": "all", "label": "All goods", "picture": 1}, {"id": "arms", "label": "Arms", "picture": 2}], "rows": [)";
  for (int i = 0; i < n; ++i) {
    const std::string k = std::to_string(i);
    json += (i > 0 ? "," : "") + std::string(R"({"id": "g)") + k + R"(", "label": "Thing )" + k + R"(", "picture": )" +
            std::to_string(3 + i) + R"(, "value": "40", "value_note": "3", "kind": "Tool", "note": "What it is for."})";
  }
  return body(json + "]" + more + "}");
}

// A sheet of 8 by 8 pictures of 64 pixels.
constexpr ListPictures kSheet{77, 512, 512, 64, 64};

int pictures_in(const DisplayList& list) {
  return static_cast<int>(std::count_if(list.items.begin(), list.items.end(), [](const Item& i) { return i.shape == Shape::image; }));
}

bool says(const DisplayList& list, std::string_view words) {
  return std::any_of(list.items.begin(), list.items.end(), [&](const Item& i) {
    return i.shape == Shape::text && std::string_view(list.text).substr(i.text_first, i.text_size) == words;
  });
}

DisplayList laid_grid(ListView& view, float most = 900) { return laid(view, view.design_width(), most); }

}  // namespace

TEST_CASE("goods as a grid: five across, each picture its own part of the sheet, its price under it, what is left on it") {
  ListView view;
  view.set(goods(12));
  view.set_pictures(kSheet);
  CHECK(view.design_width() == doctest::Approx(2 * 20 + 5 * 84));
  DisplayList list = laid_grid(view);
  // Twelve goods, two tabs, the sign of what is paid with before the sum and before each price; nobody looks at one yet.
  CHECK(pictures_in(list) == 12 + 2 + 1 + 12);
  CHECK(says(list, "All goods"));
  CHECK(says(list, "1,240"));
  CHECK_FALSE(says(list, "Thing 0"));
  CHECK_FALSE(says(list, "What it is for."));
  const Rect a = *view.row_box("g0");
  const Rect e = *view.row_box("g4");
  const Rect f = *view.row_box("g5");
  CHECK(e.y == a.y);
  CHECK(f.x == a.x);
  CHECK(f.y >= a.bottom() - 0.5f);
  CHECK(e.right() <= view.design_width() - 20 + 0.5f);
  for (const Item& i : list.items) {
    if (i.shape == Shape::image) {
      CHECK(i.texture == 77);
      CHECK(i.rect.w == doctest::Approx(i.rect.h));  // in its own proportions
      CHECK(i.uv.w < 1.0f / 8);
    }
  }
  const auto uv = kSheet.uv(9);
  REQUIRE(uv);
  CHECK(uv->x == doctest::Approx((64 + 0.5f) / 512));
  CHECK(uv->y == doctest::Approx((64 + 0.5f) / 512));
  CHECK_FALSE(kSheet.uv(64));
  CHECK_FALSE(ListPictures{}.uv(0));

  // Held: the first is looked at, its name over the goods and its words under them, its picture there once more.
  view.set_held(true);
  const float high = view.height();
  list = laid_grid(view);
  CHECK(view.focused() == "g0");
  CHECK(pictures_in(list) == 12 + 2 + 1 + 12 + 1);
  CHECK(says(list, "Thing 0"));
  CHECK(says(list, "Tool"));
  CHECK(says(list, "What it is for."));
  CHECK(says(list, "Choose"));
  CHECK(view.height() == high);  // the keys' words, in the room there was for them (D554)
  const float before = view.height();
  press(view, Key::down);
  list = laid_grid(view);
  CHECK(says(list, "Thing 5"));
  CHECK(view.height() == before);  // the goods stay where they are
}

TEST_CASE("a sheet has smaller copies beside it, and a picture drawn small is drawn from one (D545)") {
  // Two cells by one of 8 pixels, and a strip that is no cell's: red, and a green whose left half is clear blue.
  const std::uint32_t wide = 18;
  const std::uint32_t high = 9;
  std::vector<std::uint8_t> pixels(std::size_t{wide} * high * 4, 200);
  const auto at = [&](std::uint32_t x, std::uint32_t y, std::uint32_t across) { return &pixels[(std::size_t{y} * across + x) * 4]; };
  for (std::uint32_t y = 0; y < 8; ++y) {
    for (std::uint32_t x = 0; x < 16; ++x) {
      const bool clear = x >= 8 && (x & 1) == 0;
      const std::uint8_t is[4] = {static_cast<std::uint8_t>(x < 8 ? 240 : 0), static_cast<std::uint8_t>(x < 8 || clear ? 0 : 180),
                                  static_cast<std::uint8_t>(clear ? 255 : 0), static_cast<std::uint8_t>(clear ? 0 : 255)};
      std::copy_n(is, 4, at(x, y, wide));
    }
  }
  const std::vector<std::uint8_t> before = pixels;
  ListPictures sheet{77, wide, high, 8, 8};
  CHECK(sheet.texture_width() == wide);
  grace::view::add_copies(pixels, sheet);
  CHECK(sheet.copies == 2);
  const std::uint32_t across = sheet.texture_width();
  CHECK(across == 27);
  REQUIRE(pixels.size() == std::size_t{across} * high * 4);
  for (std::uint32_t y = 0; y < high; ++y) {
    CHECK(std::equal(at(0, y, across), at(0, y, across) + wide * 4, before.begin() + static_cast<std::ptrdiff_t>(y * wide * 4)));
  }
  // The half at the top of what is beside it, the quarter under that; no colour of a clear pixel's, and no neighbour's.
  for (const std::uint32_t copy : {1u, 2u}) {
    const std::uint32_t side = 8u >> copy;
    const std::uint32_t top = copy == 2 ? 5 : 0;
    for (std::uint32_t y = 0; y < side; ++y) {
      for (std::uint32_t x = 0; x < 2 * side; ++x) {
        const std::uint8_t* const p = at(wide + x, top + y, across);
        CHECK(p[0] == (x < side ? 240 : 0));
        CHECK(p[1] == (x < side ? 0 : 180));
        CHECK(p[2] == 0);
        CHECK(p[3] == (x < side ? 255 : 128));
      }
    }
  }
  // Each picture's place in each of them lies within its own cell there.
  for (const std::uint32_t copy : {0u, 1u, 2u}) {
    const auto uv = sheet.uv(1, copy);
    REQUIRE(uv);
    const auto side = static_cast<float>(8u >> copy);
    const float left = (copy > 0 ? 18.0f : 0.0f) + side;
    const float top = copy == 2 ? 5.0f : 0.0f;
    CHECK(uv->x * static_cast<float>(across) == doctest::Approx(left + 0.5f));
    CHECK(uv->right() * static_cast<float>(across) == doctest::Approx(left + side - 0.5f));
    CHECK(uv->y * static_cast<float>(high) == doctest::Approx(top + 0.5f));
    CHECK(uv->bottom() * static_cast<float>(high) == doctest::Approx(top + side - 0.5f));
    CHECK_FALSE(sheet.uv(2, copy));
  }
  CHECK_FALSE(sheet.uv(0, 3));
  CHECK(sheet.copy_for(8) == 0);
  CHECK(sheet.copy_for(4) == 0);
  CHECK(sheet.copy_for(3.2f) == 1);
  CHECK(sheet.copy_for(1.6f) == 2);
  CHECK(sheet.copy_for(0.1f) == 2);
  // Cells that can be halved once, or not at all, and pixels that are not the sheet's.
  const auto copies = [](std::uint32_t w, std::uint32_t h, std::size_t size) {
    std::vector<std::uint8_t> some(size, 7);
    ListPictures one{77, 60, 60, w, h, 9};
    grace::view::add_copies(some, one);
    CHECK(some.size() == std::size_t{one.texture_width()} * 60 * 4 - (size == 60 * 60 * 4 ? 0 : 4));
    return one.copies;
  };
  CHECK(copies(20, 20, 60 * 60 * 4) == 2);
  CHECK(copies(20, 30, 60 * 60 * 4) == 1);
  CHECK(copies(15, 20, 60 * 60 * 4) == 0);
  CHECK(copies(20, 20, 60 * 60 * 4 - 4) == 0);

  // In a grid: large from the sheet, and seen smaller from a copy of it, which the small ones in the tabs are at once.
  ListView view;
  view.set(goods(12));
  ListPictures goods_sheet{77, 1280, 1280, 160, 160, 2};
  view.set_pictures(goods_sheet);
  const auto widest = [&](float seen) {
    view.set_seen_at(seen);
    float least = 1;
    float most = 0;
    for (const Item& i : laid_grid(view).items) {
      if (i.shape == Shape::image) {
        const float texels = i.uv.w * static_cast<float>(goods_sheet.texture_width());
        CHECK(texels + 1 >= i.rect.w * seen);  // never fewer than the pixels it covers
        least = std::min(least, i.uv.w);
        most = std::max(most, i.uv.w);
      }
    }
    return std::pair(std::lround(least * 1920), std::lround(most * 1920));
  };
  CHECK(widest(1) == std::pair(39L, 159L));
  CHECK(widest(0.71f) == std::pair(39L, 79L));
  CHECK(widest(0.35f) == std::pair(39L, 39L));
}

TEST_CASE("in a grid the arrows go through the goods, and the tabs have their own keys") {
  ListView view;
  view.set(goods(12));
  view.set_pictures(kSheet);
  view.set_held(true);
  laid_grid(view);
  const auto at = [&](std::string_view id) { return view.focused() == id; };
  press(view, Key::right);
  CHECK(at("g1"));
  press(view, Key::down);
  CHECK(at("g6"));
  press(view, Key::down);
  CHECK(at("g11"));
  press(view, Key::down);
  CHECK(at("g11"));
  press(view, Key::up);
  CHECK(at("g6"));
  press(view, Key::left);
  press(view, Key::left);
  CHECK(at("g4"));  // from a line's start to the end of the one over it
  press(view, Key::down);
  press(view, Key::down);
  CHECK(at("g11"));  // the last line is short: its last
  press(view, Key::up);
  CHECK(at("g9"));  // and back in the column it came from (D547)
  press(view, Key::up);
  press(view, Key::up);
  CHECK(at("g4"));
  press(view, Key::previous_page);
  CHECK(at("g4"));
  CHECK(press(view, Key::activate).id == "g4");
  const ListAnswer turned = press(view, Key::next_tab);
  CHECK(turned.kind == Kind::tab);
  CHECK(turned.id == "arms");
  CHECK(press(view, Key::right).kind == Kind::none);
}

TEST_CASE("a grid by the mouse: the one under it is looked at, a click chooses it, and the empty places are nothing") {
  ListView view;
  view.set(goods(7));
  view.set_pictures(kSheet);
  view.set_held(true);
  laid_grid(view);
  const Rect six = *view.row_box("g6");
  view.pointer(Pointer{Pointer::Kind::move, six.x + six.w / 2, six.y + 30});
  CHECK(says(laid_grid(view), "Thing 6"));
  CHECK(view.focused() == "g0");
  press(view, Key::left);  // a key moves on from the one looked at, and what it moves to is looked at
  CHECK(says(laid_grid(view), "Thing 5"));
  CHECK(click(view, six).id == "g6");
  CHECK(view.focused() == "g6");
  CHECK(click(view, Rect{six.right() + 4, six.y, six.w, six.h}).kind == Kind::none);
  CHECK(click(view, *view.tab_box("arms")).id == "arms");
}

TEST_CASE("more goods than the screen is high for scroll by whole lines, and the focus is kept in sight") {
  ListView view;
  view.set(goods(60));
  view.set_pictures(kSheet);
  view.set_held(true);
  laid_grid(view, 700);
  CHECK(view.scrolls());
  CHECK(view.height() <= 700.5f);
  for (int i = 0; i < 11; ++i) {
    press(view, Key::down);
    laid_grid(view, 700);
    const auto box = view.row_box(view.focused());
    REQUIRE(box);
    CHECK(box->h == doctest::Approx(78 + 26));  // whole
  }
  CHECK(view.focused() == "g55");
  // The wheel and the bar's thumb go by whole lines, and a wheel of small steps adds them up.
  const float at = view.scroll();
  CHECK(std::fmod(at, 104.0f) == doctest::Approx(0));
  view.pointer(Pointer{Pointer::Kind::wheel, 100, 300, 1.0f});
  CHECK(view.scroll() == doctest::Approx(at - 104));
  for (int i = 0; i < 4; ++i) {
    view.pointer(Pointer{Pointer::Kind::wheel, 100, 300, 0.25f});
  }
  CHECK(view.scroll() == doctest::Approx(at - 208));
}

namespace {

// Goods in sorts of so many each, as a player's own things stand (D547): "s0" to the last, each sort on a line of its own.
ListBody sorted(const std::vector<int>& sorts) {
  ListBody all = goods(0);
  for (std::size_t s = 0; s < sorts.size(); ++s) {
    for (int i = 0; i < sorts[s]; ++i) {
      ListRow r;
      r.id = "s" + std::to_string(all.rows.size());
      r.label = "Thing " + std::to_string(all.rows.size());
      r.value = "40";
      r.picture = 3;
      r.apart = i == 0;
      all.rows.push_back(r);
    }
  }
  return all;
}

std::vector<Rect> rules_in(const DisplayList& list, const Rect& first) {  // the lines drawn from its top on
  std::vector<Rect> out;
  for (const Item& i : list.items) {
    if (i.shape == Shape::line && i.rect.y > first.y - 8) {
      out.push_back(i.rect);
    }
  }
  return out;
}

}  // namespace

TEST_CASE("goods in sorts: each begins a line of its own, with a thin line over it (D547)") {
  ListBody read;
  std::string why;
  REQUIRE(grace::view::read_list(R"({"title": "Yours", "layout": "grid", "rows": [{"id": "a", "label": "A", "apart": true},
    {"id": "b", "label": "B"}, {"id": "c", "label": "C", "apart": true}]})", read, why));
  CHECK((read.rows[0].apart && !read.rows[1].apart && read.rows[2].apart));
  CHECK_FALSE(grace::view::read_list(R"({"title": "Yours", "layout": "grid", "rows": [{"id": "a", "label": "A", "apart": 1}]})", read, why));
  CHECK(why.find("rows[0].apart") != std::string::npos);

  // Seven, one, and three: lines of five and two, of one, and of three.
  ListView view;
  view.set_pictures(kSheet);
  view.set(sorted({7, 1, 3}));
  const DisplayList list = laid_grid(view);
  const auto box = [&](int i) { return *view.row_box("s" + std::to_string(i)); };
  const float line = box(5).y - box(0).y;
  CHECK(box(4).y == box(0).y);
  CHECK(box(6).y == box(5).y);
  CHECK(box(7).x == box(0).x);
  CHECK(box(7).y == doctest::Approx(box(5).y + line));
  CHECK(box(8).x == box(0).x);
  CHECK(box(8).y == doctest::Approx(box(7).y + line));
  CHECK(box(10).y == box(8).y);
  // A thin line over each sort but the first, between the prices above it and its pictures.
  const std::vector<Rect> rules = rules_in(list, box(0));
  REQUIRE(rules.size() == 2);
  for (const auto& [rule, first] : {std::pair{rules[0], 7}, std::pair{rules[1], 8}}) {
    CHECK(rule.y >= box(first).y);
    CHECK(rule.w == doctest::Approx(view.design_width() - 2 * 20));
    for (const Item& i : list.items) {
      if (i.shape == Shape::image || i.shape == Shape::text) {
        CHECK_FALSE((i.rect.y < rule.y && i.rect.bottom() > rule.bottom() && i.rect.y > box(0).y));
      }
    }
  }
  // All of one sort: no line, and as close together as goods in none.
  view.set(sorted({11}));
  CHECK(rules_in(laid_grid(view), box(0)).empty());
  const float close = box(5).y - box(0).y;
  CHECK(close < line);
  ListBody plain = sorted({11});
  plain.rows[0].apart = false;
  view.set(plain);
  laid_grid(view);
  CHECK(box(5).y - box(0).y == close);
}

TEST_CASE("the arrows go over the lines between sorts, in their own column past a short one (D547)") {
  ListView view;
  view.set_pictures(kSheet);
  view.set(sorted({7, 1, 3, 5}));  // lines: 0-4, 5-6, 7, 8-10, 11-15
  view.set_held(true);
  laid_grid(view);
  const auto goes = [&](Key key, std::string_view to) {
    press(view, key);
    laid_grid(view);
    CHECK(view.focused() == to);
  };
  for (int i = 0; i < 4; ++i) {
    press(view, Key::right);
  }
  CHECK(view.focused() == "s4");
  goes(Key::down, "s6");   // the last of a short line
  goes(Key::down, "s7");
  goes(Key::down, "s10");
  goes(Key::down, "s15");  // and in the fifth column again, where one is
  goes(Key::down, "s15");
  goes(Key::up, "s10");
  goes(Key::up, "s7");
  view.set(sorted({7, 1, 3, 5}));  // the same goods again, as at a new sum: still in its column
  goes(Key::up, "s6");
  goes(Key::up, "s4");
  goes(Key::up, "s4");
  goes(Key::right, "s5");  // from one line's end to the next one's start, over a thin line too
  goes(Key::right, "s6");
  goes(Key::right, "s7");
  goes(Key::right, "s8");
  goes(Key::up, "s7");     // its own column is the first now
  goes(Key::up, "s5");
  goes(Key::left, "s4");

  // A sort that comes before the one in focus moves it a line on: it stays in sight.
  ListBody few = sorted({5, 5, 5});
  view.set(few);
  press(view, Key::previous_page);
  press(view, Key::previous_page);
  press(view, Key::down);
  press(view, Key::down);
  laid_grid(view, 560);
  const std::string on(view.focused());
  few.rows[1].apart = few.rows[2].apart = few.rows[3].apart = few.rows[4].apart = true;
  view.set(few);
  laid_grid(view, 560);
  CHECK(view.scrolls());
  CHECK(view.focused() == on);
  CHECK(view.row_box(on).has_value());

  // The first sort of all makes every line higher, so that one line fewer may be in sight: the last one's goods, in focus
  // or only talked about, stay in it. At every height a display leaves for them.
  for (float most = 430; most < 700; most += 6) {
    for (const bool talked_about : {false, true}) {
      ListBody plain = sorted({30});
      plain.rows[14].marked = talked_about;
      ListView one;
      one.set_pictures(kSheet);
      one.set_held(!talked_about);
      one.set(plain);
      laid_grid(one, most);
      for (int i = 0; !talked_about && i < 2; ++i) {
        press(one, Key::down);
      }
      laid_grid(one, most);
      const std::string looked(talked_about ? "s14" : one.focused());
      CAPTURE(most);
      CAPTURE(looked);
      REQUIRE(one.row_box(looked).has_value());
      plain.rows[25].apart = true;  // after it: neither its number nor its line changes
      one.set(plain);
      laid_grid(one, most);
      CHECK(one.row_box(looked).has_value());
      plain.rows[2].apart = true;  // and before it
      one.set(plain);
      laid_grid(one, most);
      CHECK(one.row_box(looked).has_value());
    }
  }

  // A click on one of the goods begins anew from its own column, also where the keys had just come to it from another.
  view.set(sorted({7, 1, 3, 5}));
  laid_grid(view);
  click(view, *view.row_box("s4"));
  press(view, Key::down);
  press(view, Key::down);
  laid_grid(view);
  CHECK(view.focused() == "s7");
  click(view, *view.row_box("s10"));
  click(view, *view.row_box("s7"));
  press(view, Key::down);
  CHECK(view.focused() == "s8");

  // More sorts than the panel is high for: by whole lines, each in sight as the focus comes to it.
  view.set(sorted({1, 2, 1, 6, 1, 1, 3, 1, 9, 1}));
  for (int i = 0; i < 20; ++i) {
    laid_grid(view, 600);
    REQUIRE(view.scrolls());
    const auto at = view.row_box(view.focused());
    REQUIRE(at);
    CHECK(at->bottom() <= view.height());
    press(view, Key::down);
  }
  CHECK(view.focused() == "s25");
  press(view, Key::previous_page);
  laid_grid(view, 600);
  CHECK(view.focused() != "s25");
  CHECK(view.row_box(view.focused()).has_value());
}

TEST_CASE("a grid scrolled at one size stands on whole lines at another, and when it takes a list of rows' place") {
  ListView view;
  view.set(goods(60));
  view.set_pictures(kSheet);
  view.set_held(true);
  laid(view, view.design_width() * 1.25f, 900, 1.25f);
  view.pointer(Pointer{Pointer::Kind::wheel, 100, 400, -2.0f});
  const auto whole = [&](float scale) {
    laid(view, view.design_width() * scale, 900, scale);
    float top = 1e9f;
    int seen = 0;
    float high = 0;
    for (int i = 0; i < 60; ++i) {
      if (const auto box = view.row_box("g" + std::to_string(i))) {
        top = std::min(top, box->y);
        high = std::max(high, box->h);
        ++seen;
      }
    }
    for (int i = 0; i < 60; ++i) {  // every line in sight is there whole
      if (const auto box = view.row_box("g" + std::to_string(i))) {
        CHECK(box->h == doctest::Approx(high));
      }
    }
    return seen;
  };
  whole(1.25f);
  const Rect at = *view.row_box("g10");  // two lines down
  CHECK_FALSE(view.row_box("g9"));
  for (const float scale : {1.0f, 0.75f, 0.9f, 1.5f, 2.0f, 1.25f}) {
    CAPTURE(scale);
    CHECK(whole(scale) % 5 == 0);
  }
  CHECK(view.row_box("g10")->y == at.y);

  // A list of rows, scrolled any way, and a grid of the same tab in its place.
  ListView other;
  other.set(body(rows_of(60)));
  other.set_held(true);
  laid(other);
  other.pointer(Pointer{Pointer::Kind::wheel, 100, 300, -3.3f});
  laid(other);
  ListBody grid = goods(60);
  grid.tab.clear();
  grid.tabs.clear();
  other.set(std::move(grid));
  laid_grid(other);
  float high = 0;
  for (int i = 0; i < 60; ++i) {
    const auto box = other.row_box("g" + std::to_string(i));
    high = box && high == 0 ? box->h : high;
    CHECK((!box || box->h == doctest::Approx(high)));
  }
}

TEST_CASE("the one under the mouse is the one Enter chooses and the arrows go on from") {
  ListView view;
  view.set(goods(12));
  view.set_pictures(kSheet);
  view.set_held(true);
  laid_grid(view);
  const Rect seventh = *view.row_box("g6");
  view.pointer(Pointer{Pointer::Kind::move, seventh.x + 5, seventh.y + 5});
  CHECK(says(laid_grid(view), "Thing 6"));
  const ListAnswer chosen = press(view, Key::activate);
  CHECK(chosen.kind == ListAnswer::Kind::row);
  CHECK(chosen.id == "g6");
  CHECK(view.focused() == "g6");
  const Rect third = *view.row_box("g2");
  view.pointer(Pointer{Pointer::Kind::move, third.x + 5, third.y + 5});
  press(view, Key::right);
  CHECK(view.focused() == "g3");
  view.pointer(Pointer{Pointer::Kind::move, third.x + 5, third.y + 5});
  CHECK(press(view, Key::back).kind == ListAnswer::Kind::back);
  CHECK(view.focused() == "g3");
}

TEST_CASE("a list only to look at: the focus goes along it, and nothing presses a row (D529)") {
  for (const bool grid : {true, false}) {
    CAPTURE(grid);
    ListBody only = goods(12);
    only.grid = grid;
    only.choose = false;
    ListView view;
    view.set(std::move(only));
    view.set_pictures(kSheet);
    view.set_held(true);
    const float w = view.design_width();
    DisplayList list = laid(view, w, 900);
    CHECK_FALSE(says(list, "Choose"));
    CHECK(says(list, "Back"));
    press(view, Key::down);
    CHECK(view.focused() == (grid ? "g5" : "g1"));
    CHECK(press(view, Key::activate).kind == ListAnswer::Kind::none);
    laid(view, w, 900);
    CHECK(click(view, *view.row_box("g2")).kind == ListAnswer::Kind::none);
    CHECK(view.focused() == "g2");
    CHECK(press(view, Key::next_tab).id == "arms");
    CHECK(press(view, Key::back).kind == ListAnswer::Kind::back);
  }
  CHECK(body(R"({"title": "A"})").choose);
  CHECK_FALSE(body(R"({"title": "A", "choose": false})").choose);
  CHECK(refused(R"({"title": "A", "choose": "no"})") == "choose: not true or false");
}

TEST_CASE("another tab with the same good in it opens at that good, in sight") {
  ListView view;
  view.set(goods(60));
  view.set_pictures(kSheet);
  view.set_held(true);
  laid_grid(view);
  for (int i = 0; i < 10; ++i) {
    press(view, Key::down);
    laid_grid(view);
  }
  REQUIRE(view.focused() == "g50");
  CHECK(press(view, Key::next_tab).id == "arms");
  ListBody arms = goods(60);
  arms.tab = "arms";
  std::rotate(arms.rows.begin(), arms.rows.begin() + 47, arms.rows.end());  // g50 the fourth of them
  view.set(std::move(arms));
  laid_grid(view);
  CHECK(view.focused() == "g50");
  CHECK(view.row_box("g50"));
  CHECK(view.row_box("g47"));  // from the first line
}

TEST_CASE("twenty-four kinds of goods: the strip shows five, and moves with the open one") {
  const auto kinds = [](int n, int open, const char* layout) {
    std::string json = std::string(R"({"title": "Wares", "layout": ")") + layout + R"(", "tab": "k)" + std::to_string(open) + R"(", "tabs": [)";
    for (int i = 0; i < n; ++i) {
      const std::string k = std::to_string(i);
      json += (i > 0 ? "," : "") + std::string(R"({"id": "k)") + k + R"(", "label": "Kind )" + k + R"(", "picture": )" + k + "}";
    }
    return json + R"(], "rows": [{"id": "g0", "label": "Thing"}]})";
  };
  ListView view;
  view.set_pictures(kSheet);
  view.set_held(true);
  const auto shown = [&](int n) {
    std::string out;
    for (int i = 0; i < n; ++i) {
      if (const auto box = view.tab_box("k" + std::to_string(i))) {
        CHECK(box->x >= 20);
        CHECK(box->right() <= view.design_width() - 20 + 0.5f);
        out += std::to_string(i) + " ";
      }
    }
    return out;
  };
  view.set(body(kinds(24, 0, "grid")));
  laid_grid(view);
  CHECK(shown(24) == "0 1 2 3 4 ");
  view.set(body(kinds(24, 2, "grid")));
  laid_grid(view);
  CHECK(shown(24) == "0 1 2 3 4 ");
  std::string turned;
  for (int i = 3; i < 24; ++i) {  // to the end by the key: the open one is always there, and one tab at a time goes by
    const ListAnswer to = press(view, Key::next_tab);
    CHECK(to.id == "k" + std::to_string(i));
    laid_grid(view);
    CHECK(view.tab_box(to.id));
    turned = shown(24);
    CHECK(std::count(turned.begin(), turned.end(), ' ') == 5);
  }
  CHECK(turned == "19 20 21 22 23 ");
  CHECK(press(view, Key::next_tab).kind == ListAnswer::Kind::none);
  CHECK(click(view, *view.tab_box("k19")).id == "k19");
  laid_grid(view);
  CHECK(shown(24) == "17 18 19 20 21 ");
  view.set(body(kinds(8, 7, "grid")));
  laid_grid(view);
  CHECK(shown(8) == "0 1 2 3 4 5 6 7 ");  // eight fit
  CHECK(refused(kinds(25, 0, "grid")) == "tabs: not a list of 24 at the most");
  CHECK(refused(kinds(9, 0, "rows")) == "tabs: not a list of 8 at the most");
}

TEST_CASE("long words in a narrow grid: the sum stays in the panel, and a name without its picture clear of the count") {
  ListBody body_of = goods(6);
  body_of.columns = 3;
  body_of.note = "1,240 and forty of the smaller coins";
  body_of.rows[0].label = "Worn leather travelling boots with iron nails";
  ListView view;
  view.set(std::move(body_of));
  view.set_held(true);
  const DisplayList list = laid_grid(view);
  const Rect face = *view.row_box("g0");
  float lowest = 0;
  for (const Item& i : list.items) {
    CHECK(i.rect.x >= -0.5f);
    CHECK(i.rect.right() <= view.design_width() + 1.0f);
    const std::string_view run = i.shape == Shape::text ? std::string_view(list.text).substr(i.text_first, i.text_size) : "";
    if (i.shape == Shape::text && i.rect.x >= face.x && i.rect.right() <= face.right() + 1 && i.rect.y >= face.y &&
        i.rect.bottom() <= face.bottom() && run != "3" && run != "40") {
      lowest = std::max(lowest, i.rect.bottom());
    }
  }
  CHECK(lowest > face.y);
  CHECK(lowest <= face.y + 78 - 14);  // over the line that says how many are left
  CHECK(refused(R"({"title": "A", "layout": "grid", "text": "Well?"})") == "text: a grid has none");
}

TEST_CASE("a grid's pictures are drawn together: few changes of texture, however many goods there are") {
  ListView view;
  view.set(goods(60));
  view.set_pictures(kSheet);
  view.set_held(true);
  const DisplayList list = laid_grid(view, 2000);
  int changes = 0;
  bool image = false;
  for (const Item& i : list.items) {
    changes += (i.shape == Shape::image) != image ? 1 : 0;
    image = i.shape == Shape::image;
  }
  CHECK(changes == 2);  // what lies under them, the pictures, what lies over them
  CHECK(list.clips.size() == 1);
}

TEST_CASE("a name of many lines on a low display leaves the goods in the panel, and the panel within its room") {
  ListBody b = goods(7);
  b.columns = 3;
  b.rows[0].label = std::string(200, 'W');
  b.rows[1].label = "The keeper's second best lantern glass, and what is left of its frame, and the box it came in, and a "
                    "note that says whose it was before the keeper had it and why nobody has asked for it since then";
  for (const float scale : {0.5f, 1.0f, 2.0f, 4.0f}) {
    for (float most = 330; most < 700; most += 10) {
      for (const bool held : {false, true}) {
        ListView view;
        view.set(b);
        view.set_pictures(kSheet);
        view.set_held(held);
        laid(view, std::round(view.design_width() * scale), std::round(most * scale), scale);
        CAPTURE(scale);
        CAPTURE(most);
        CAPTURE(held);
        CHECK(std::ceil(view.height()) <= std::round(most * scale) + 1);
        CHECK(view.row_box("g0").has_value());
      }
    }
  }
}

TEST_CASE("without its pictures a grid says the names, and says what is wrong with one") {
  ListView view;
  view.set(goods(3));
  DisplayList list = laid_grid(view);
  CHECK(pictures_in(list) == 0);
  CHECK(says(list, "Thing 2"));
  CHECK(says(list, "Arms"));
  view.set(body(R"({"title": "Wares", "layout": "grid", "rows": [], "empty": "Nothing to trade today."})"));
  CHECK(says(laid_grid(view), "Nothing to trade today."));
  CHECK(refused(R"({"title": "A", "layout": "wheel"})") == "layout: not rows or grid");
  CHECK(refused(R"({"title": "A", "layout": "grid", "columns": 2})") == "columns: not 3 to 8");
  CHECK(refused(R"({"title": "A", "rows": [{"id": "a", "label": "A", "picture": -1}]})") == "rows[0].picture: not a picture's number");
  CHECK(refused(R"({"title": "A", "rows": [{"id": "a", "label": "A", "facts": [1]}]})") == "rows[0].facts: not objects");
  CHECK(refused(R"({"title": "A", "rows": [{"id": "a", "label": "A", "facts": [{"label": 1}]}]})") == "rows[0].facts.label: not text");
}

TEST_CASE("a grid at every size a display has keeps within it") {
  for (const float scale : {0.67f, 1.0f, 1.5f, 2.0f, 3.0f}) {
    ListView view;
    view.set(goods(40));
    view.set_pictures(kSheet);
    view.set_held(true);
    const float most = std::round(view.most_high() * 1080 * scale);
    DisplayList list;
    view.layout(std::round(view.design_width() * scale), most, scale, test::fonts(), list);
    CAPTURE(scale);
    CHECK(view.height() <= most + 1);
    CHECK(view.row_box("g0"));
    for (const Item& i : list.items) {
      CHECK(i.rect.x >= -0.5f);
      CHECK(i.rect.right() <= view.design_width() * scale + 1);
    }
  }
}

TEST_CASE("a list with a button: a click looks, the button, Enter and a second click press (D541)") {
  for (const bool grid : {false, true}) {
    CAPTURE(grid);
    const std::string head = std::string(R"({"title": "Wares", "press": "Buy in the shop",)") + (grid ? R"("layout": "grid",)" : "");
    const std::string json = head + R"("rows": [{"id": "oil", "label": "Lamp oil", "value": "120"},
        {"id": "wick", "label": "Wick", "value": "40"},
        {"id": "bell", "label": "The keeper's bell", "value": "2,400", "dear": true, "press": false, "why": "Too few coins"},
        {"id": "glass", "label": "Storm glass", "off": true, "why": "Sold out"}]})";
    ListView view;
    view.set(body(json));
    CHECK_FALSE(view.button_box().has_value());
    laid(view);
    CHECK_FALSE(view.button_box().has_value());  // nobody uses it: no button, as no key's words
    view.set_held(true);
    laid(view);
    REQUIRE(view.button_box().has_value());
    const auto by = [&](const char* id) { return click(view, *view.row_box(id)); };
    const auto button = [&] { return click(view, *view.button_box()); };

    CHECK(by("oil").kind == Kind::none);  // the first was in focus already: a click on it is a look all the same
    CHECK(view.focused() == "oil");
    CHECK(by("wick").kind == Kind::none);
    CHECK(view.focused() == "wick");
    ListAnswer said = button();
    CHECK(said.kind == Kind::row);
    CHECK(said.id == "wick");
    CHECK(by("wick").kind == Kind::none);  // after a press the next click is a look again
    said = by("wick");
    CHECK(said.kind == Kind::row);
    CHECK(said.id == "wick");
    said = press(view, Key::activate);
    CHECK(said.kind == Kind::row);
    CHECK(said.id == "wick");
    CHECK(by("oil").kind == Kind::none);
    press(view, Key::down);
    CHECK(by("oil").kind == Kind::none);  // the keys came between: it is looked at anew

    for (const char* id : {"bell", "glass"}) {
      CHECK(by(id).kind == Kind::none);
      CHECK(view.focused() == id);
      CHECK(by(id).kind == Kind::none);
      CHECK(button().kind == Kind::none);
      CHECK(press(view, Key::activate).kind == Kind::none);
    }
    // Pressed on the button and let go elsewhere, or the other way round: nothing.
    by("wick");
    const Rect b = *view.button_box();
    CHECK(view.pointer(Pointer{Pointer::Kind::press, b.x + 4, b.y + 4}).kind == Kind::none);
    CHECK(view.pointer(Pointer{Pointer::Kind::release, b.x - 200, b.y + 4}).kind == Kind::none);
    CHECK(view.pointer(Pointer{Pointer::Kind::press, b.x + 4, b.y - 60}).kind == Kind::none);
    CHECK(view.pointer(Pointer{Pointer::Kind::release, b.x + 4, b.y + 4}).kind == Kind::none);
    view.set_held(false);
    CHECK_FALSE(view.button_box().has_value());
  }
}

TEST_CASE("the button says what pressing the row looked at does, in a row's own words where it has some (D555)") {
  for (const bool grid : {false, true}) {
    CAPTURE(grid);
    const std::string json = std::string(R"({"title": "Wares", "press": "Buy",)") + (grid ? R"("layout": "grid",)" : "") +
                             R"("rows": [{"id": "jar", "label": "Jar"},
                                {"id": "bell", "label": "Bell", "press_word": "Buy in the shop"},
                                {"id": "horn", "label": "Horn", "press": false, "press_word": "Sell one", "why": "Worn"}]})";
    ListView view;
    view.set(body(json));
    view.set_held(true);
    CHECK(says(laid(view), "Buy"));
    const Rect first = *view.button_box();
    press(view, grid ? Key::right : Key::down);
    DisplayList list = laid(view);
    CHECK(says(list, "Buy in the shop"));
    CHECK_FALSE(says(list, "Buy"));
    CHECK(view.button_box()->w == first.w);  // it stays where it is, as wide as the longest of them
    press(view, grid ? Key::right : Key::down);
    list = laid(view);
    CHECK(says(list, "Sell one"));
    CHECK(says(list, "Worn"));
    CHECK(view.button_box()->x == first.x);
    CHECK(view.button_box()->w == first.w);
    CHECK(press(view, Key::activate).kind == Kind::none);
  }
  // Another word under the finger: the press that comes up was none of what the button says now, and neither is one in the
  // same moment.
  ListView view;
  view.set_now(1000);
  const auto one = [](const char* word) {
    return body(std::string(R"({"title": "Wares", "press": "Buy", "rows": [{"id": "jar", "label": "Jar", "press_word": ")") +
                word + R"("}, {"id": "bell", "label": "Bell"}]})");
  };
  view.set(one("Buy in the shop"));
  view.set_held(true);
  laid(view);
  const Rect at = *view.button_box();
  view.pointer(Pointer{Pointer::Kind::press, at.x + 5, at.y + 5});
  view.set(one("Buy"));
  laid(view);
  CHECK(view.pointer(Pointer{Pointer::Kind::release, at.x + 5, at.y + 5}).kind == Kind::none);
  CHECK(press(view, Key::activate).kind == Kind::none);
  view.set_now(1600);
  CHECK(press(view, Key::activate).kind == Kind::row);
  const Rect jar = *view.row_box("jar");
  click(view, jar);  // a look, and the second click begun before the word changed
  view.pointer(Pointer{Pointer::Kind::press, jar.x + 20, jar.y + 5});
  view.set(one("Sell one"));
  laid(view);
  CHECK(view.pointer(Pointer{Pointer::Kind::release, jar.x + 20, jar.y + 5}).kind == Kind::none);
  // The same word again, and a new price, let a press go on.
  view.set_now(3000);
  view.pointer(Pointer{Pointer::Kind::press, at.x + 5, at.y + 5});
  view.set(one("Sell one"));
  laid(view);
  CHECK(view.pointer(Pointer{Pointer::Kind::release, at.x + 5, at.y + 5}).kind == Kind::row);
  CHECK(refused(R"({"title": "A", "press": "Buy", "rows": [{"id": "a", "label": "A", "press_word": 3}]})") != "");
  CHECK(refused(R"({"title": "A", "press": "Buy", "rows": [{"id": "a", "label": "A",
    "press_word": "Twenty-five characters or so"}]})") == "rows[0].press_word: longer than 24 characters");
}

TEST_CASE("the button's words: the key's cap, and why not beside it, within the panel at every size (D541)") {
  for (const bool grid : {false, true}) {
    for (const float scale : {0.75f, 1.0f, 1.5f, 3.0f}) {
      const std::string json = std::string(R"({"title": "Wares", "press": "Buy in the shop",)") +
                               (grid ? R"("layout": "grid",)" : "") +
                               R"("tabs": [{"id": "a", "label": "All"}, {"id": "b", "label": "Tools"}], "tab": "a",
        "rows": [{"id": "bell", "label": "Bell", "press": false, "why": "Too few coins for that, and more than a few"}]})";
      ListView view;
      view.set(body(json));
      view.set_held(true);
      const float width = std::round(kListWidth * scale);
      const DisplayList list = laid(view, width, 900 * scale, scale);
      const Rect b = *view.button_box();
      CHECK(b.x >= 0);
      CHECK(b.right() <= width);
      CHECK(b.bottom() <= view.height());
      CHECK(b.h >= 26 * scale);
    }
  }
  CHECK(refused(R"({"title": "A", "press": "Twenty-five characters or so"})") == "press: longer than 24 characters");
  CHECK(refused(R"({"title": "A", "rows": [{"id": "a", "label": "A", "press": "no"}]})") == "rows[0].press: not true or false");
}

TEST_CASE("the button presses the row it was pressed for, and none that came in its place (D546)") {
  for (const bool grid : {false, true}) {
    CAPTURE(grid);
    const std::string head = std::string(R"({"title": "Wares", "press": "Buy in the shop",)") + (grid ? R"("layout": "grid",)" : "");
    const std::string both = head + R"("rows": [{"id": "last", "label": "The last lamp"}, {"id": "next", "label": "Storm glass"}]})";
    const std::string dearer = head + R"("rows": [{"id": "new", "label": "New"}, {"id": "last", "label": "The last lamp", "value": "9"},
        {"id": "next", "label": "Storm glass"}]})";
    const std::string sold = head + R"("rows": [{"id": "next", "label": "Storm glass"}]})";
    ListView view;
    view.set_now(10000);
    view.set(body(both));
    view.set_held(true);
    laid(view);
    const auto at_button = [&](Pointer::Kind kind) {
      const Rect b = *view.button_box();
      return view.pointer(Pointer{kind, b.x + 4, b.y + 4});
    };
    // A new price, or another good before it, between the press and the release: still that row's.
    CHECK(at_button(Pointer::Kind::press).kind == Kind::none);
    view.set(body(dearer));
    ListAnswer said = at_button(Pointer::Kind::release);
    CHECK(said.kind == Kind::row);
    CHECK(said.id == "last");
    laid(view);
    // The row gone between them: nothing, though another is in focus now.
    CHECK(at_button(Pointer::Kind::press).kind == Kind::none);
    view.set(body(sold));
    CHECK(view.focused() == "next");
    CHECK(at_button(Pointer::Kind::release).kind == Kind::none);
    laid(view);
    // Nor by a second press that was meant for the one that is gone, by the button or by Enter...
    view.set_now(10300);
    CHECK(click(view, *view.button_box()).kind == Kind::none);
    CHECK(press(view, Key::activate).kind == Kind::none);
    // ... but by one after that.
    view.set_now(10500);
    said = click(view, *view.button_box());
    CHECK(said.kind == Kind::row);
    CHECK(said.id == "next");
    // A key that looks about ends the wait.
    view.set(body(both));
    CHECK(press(view, Key::previous).kind == Kind::none);
    CHECK(view.focused() == "last");
    view.set(body(sold));
    CHECK(press(view, Key::activate).kind == Kind::none);
    press(view, Key::next);
    CHECK(press(view, Key::activate).id == "next");
  }
  // A list without a button is as it always was.
  ListView plain;
  plain.set_now(10000);
  plain.set(body(R"({"title": "A", "rows": [{"id": "last", "label": "One"}, {"id": "next", "label": "Two"}]})"));
  plain.set_held(true);
  laid(plain);
  plain.set(body(R"({"title": "A", "rows": [{"id": "next", "label": "Two"}]})"));
  CHECK(press(plain, Key::activate).id == "next");
}

TEST_CASE("in a grid the button and its reason are about the good that is told of above them (D546)") {
  ListView view;
  view.set(body(R"({"title": "Wares", "press": "Buy in the shop", "layout": "grid", "rows": [
      {"id": "jar", "label": "Jar"}, {"id": "shield", "label": "Shield", "press": false, "why": "Too few coins"}]})"));
  view.set_held(true);
  laid(view);
  const auto few = [&] { return says(laid(view), "Too few coins"); };
  const auto over = [&](const char* id) {
    const Rect r = *view.row_box(id);
    view.pointer(Pointer{Pointer::Kind::move, r.x + 4, r.y + 4});
  };
  click(view, *view.row_box("jar"));
  CHECK_FALSE(few());
  over("shield");
  CHECK(few());
  CHECK(press(view, Key::activate).kind == Kind::none);  // the shield's
  click(view, *view.row_box("shield"));
  CHECK(few());
  over("jar");
  CHECK_FALSE(few());
  CHECK(press(view, Key::activate).id == "jar");
}

TEST_CASE("a sheet's copies keep the colour of clear pixels, which shows at a solid one's edge (D546)") {
  // One cell of 8 by 8: its left half solid and light, its right half clear and of the same colour.
  std::vector<std::uint8_t> pixels(8 * 8 * 4);
  for (std::size_t i = 0; i < 64; ++i) {
    pixels[4 * i] = 240;
    pixels[4 * i + 1] = 230;
    pixels[4 * i + 2] = 210;
    pixels[4 * i + 3] = i % 8 < 4 ? 255 : 0;
  }
  ListPictures sheet{77, 8, 8, 8, 8, 0};
  grace::view::add_copies(pixels, sheet);
  REQUIRE(sheet.copies == 2);
  const std::size_t across = sheet.texture_width();
  for (std::size_t x = 0; x < 4; ++x) {
    const std::uint8_t* const p = pixels.data() + 4 * (8 + x);
    CHECK(p[0] == 240);
    CHECK(p[1] == 230);
    CHECK(p[2] == 210);
    CHECK(p[3] == (x < 2 ? 255 : 0));
  }
  CHECK(pixels[4 * (4 * across + 8 + 1)] == 240);  // and in the quarter
  CHECK(pixels[4 * (4 * across + 8 + 1) + 3] == 0);
}

TEST_CASE("the pointer alone: what lies under it is lit and can be clicked, and no key is its (D549)") {
  ListView view;
  view.set(body(kWares));
  const float unheld = (laid(view), view.height());
  CHECK(click(view, *view.row_box("oil")).kind == Kind::none);  // nobody's yet
  view.set_pointed(true);
  CHECK(view.pointed());
  const DisplayList quiet = laid(view);
  CHECK(view.height() == doctest::Approx(unheld));  // no foot: no key of the player's is for it
  CHECK(view.focused().empty());
  CHECK(press(view, Key::activate).kind == Kind::none);
  CHECK(press(view, Key::down).kind == Kind::none);

  const Rect oil = *view.row_box("oil");
  view.pointer(Pointer{Pointer::Kind::move, oil.x + 20, oil.y + 5});
  CHECK(view.focused() == "oil");
  const DisplayList lit = laid(view);
  CHECK(lit.items.size() > quiet.items.size());  // the light and the gold edge
  ListAnswer a = click(view, oil);
  CHECK(a.kind == Kind::row);
  CHECK(a.id == "oil");
  CHECK(click(view, *view.row_box("glass")).kind == Kind::none);  // off
  a = click(view, *view.tab_box("sell"));
  CHECK(a.kind == Kind::tab);
  CHECK(a.id == "sell");
  view.pointer(Pointer{Pointer::Kind::leave});
  CHECK(view.focused().empty());

  // A press begun here and let go by another is none of the next one's.
  const Rect bell = *view.row_box("bell");
  view.pointer(Pointer{Pointer::Kind::press, bell.x + 20, bell.y + 5});
  view.set_pointed(false);
  view.set_pointed(true);
  CHECK(view.pointer(Pointer{Pointer::Kind::release, bell.x + 20, bell.y + 5}).kind == Kind::none);

  // Held, the focus is the keys' again.
  view.set_held(true);
  CHECK_FALSE(view.pointed());
  laid(view);
  CHECK_FALSE(view.focused().empty());
  CHECK(view.height() > unheld);
}

TEST_CASE("nothing moves as the keys go to another panel and come back (D554)") {
  // Goods have room for the keys' words from the first, whoever holds them: the same height, and the sorts in their places.
  ListView grid;
  grid.set(goods(12));
  grid.set_pictures(kSheet);
  const auto look = [&] {
    laid_grid(grid);
    const Rect tab = *grid.tab_box("arms");
    return std::array<float, 4>{grid.height(), tab.x, tab.w, grid.row_box("g7")->y};
  };
  const auto before = look();
  grid.set_held(true);
  const auto held = look();
  CHECK(says(laid_grid(grid), "Q"));
  grid.set_held(false);
  grid.set_pointed(true);
  const auto pointed = look();
  CHECK_FALSE(says(laid_grid(grid), "Q"));  // room for it, and no word of a key that isn't its
  CHECK_FALSE(says(laid_grid(grid), "Esc"));
  CHECK(says(laid_grid(grid), "Thing 0"));  // what was looked at is told of still, and no longer lit
  CHECK(grid.focused().empty());
  CHECK(held == before);
  CHECK(pointed == before);
  grid.set_held(true);
  const Rect g7 = (laid_grid(grid), *grid.row_box("g7"));
  grid.pointer(Pointer{Pointer::Kind::move, g7.x + 10, g7.y + 10});
  CHECK(says(laid_grid(grid), "Thing 7"));
  grid.set_held(false);
  CHECK(says(laid_grid(grid), "Thing 7"));  // also what the mouse was on
  grid.set_held(true);
  CHECK((laid_grid(grid), grid.focused()) == "g7");  // from which the keys go on

  // A list of rows makes the room once, and keeps it until another list comes.
  ListView rows;
  rows.set(body(kWares));
  rows.set_pointed(true);
  const float without = (laid(rows), rows.height());
  rows.set_held(true);
  const float with = (laid(rows), rows.height());
  rows.set_held(false);
  laid(rows);
  CHECK(with > without);
  CHECK(rows.height() == doctest::Approx(with));
  rows.set(body(kWares));
  laid(rows);
  CHECK(rows.height() == doctest::Approx(with));
  ListBody other = body(kWares);
  other.title = "Somebody else";
  rows.set(other);
  laid(rows);
  CHECK(rows.height() == doctest::Approx(without));
}

TEST_CASE("a list that comes anew leaves the light under a pointer that rests (D554)") {
  for (const bool held : {true, false}) {
    CAPTURE(held);
    ListView view;
    view.set_pictures(kSheet);
    view.set_held(held);
    view.set_pointed(!held);
    view.set(goods(12));
    laid_grid(view);
    const Rect g7 = *view.row_box("g7");
    const float x = g7.x + 10;
    const float y = g7.y + 10;
    view.pointer(Pointer{Pointer::Kind::move, x, y});
    CHECK(view.under().row == 7);
    CHECK(says(laid_grid(view), "Thing 7"));
    ListBody dearer = goods(12);
    dearer.rows[7].value = "41";
    view.set(dearer);
    CHECK(view.under().row == 7);
    CHECK(says(laid_grid(view), "Thing 7"));  // what is told of under the goods

    // Goods that came before it: for a moment the light is where it went to, then where the pointer is.
    ListBody more = dearer;
    more.rows.insert(more.rows.begin(), more.rows.front());
    more.rows.front().id = "new";
    view.set(more);
    laid_grid(view);
    CHECK(view.under().row == 8);
    view.pointer_rests(true, x, y);
    CHECK(view.under().row == 7);
    CHECK(more.rows[7].id == "g6");
    view.pointer_rests(false, 0, 0);  // the list went from under it
    CHECK(view.under().row >= more.rows.size());
    view.pointer_rests(true, x, y);
    CHECK(view.under().row == 7);

    // A key leads on from it, and the pointer that lies there still says nothing until it moves.
    press(view, Key::right);
    view.pointer_rests(true, x, y);
    if (!held) {
      CHECK(view.under().row == 7);  // its keys are another panel's
    } else {
      CHECK(view.under().row >= more.rows.size());
      CHECK(view.focused() == "g7");
      view.set(goods(12));
      laid_grid(view);
      view.pointer_rests(true, x, y);
      CHECK(view.under().row >= 12);
      view.pointer(Pointer{Pointer::Kind::move, x, y});
      CHECK(view.under().row == 7);
    }
  }
}

TEST_CASE("the pointer alone in a list with a button: a click looks, the button or a second click presses (D549, D541)") {
  for (const bool grid : {false, true}) {
    CAPTURE(grid);
    const std::string json = std::string(R"({"title": "Wares", "press": "Buy in the shop",)") + (grid ? R"("layout": "grid",)" : "") +
                             R"("rows": [{"id": "jar", "label": "Jar", "marked": true}, {"id": "shield", "label": "Shield"},
                                {"id": "bell", "label": "Bell", "press": false, "why": "Too few coins"}]})";
    ListView view;
    view.set(body(json));
    view.set_pointed(true);
    const DisplayList list = laid(view);
    REQUIRE(view.button_box());
    CHECK(list.text.find("Enter") == std::string::npos);  // the chat box has the keys
    CHECK(list.text.find("Esc") == std::string::npos);
    CHECK(click(view, *view.button_box()).kind == Kind::none);  // nothing looked at yet
    CHECK(click(view, *view.row_box("shield")).kind == Kind::none);
    view.pointer(Pointer{Pointer::Kind::leave});
    CHECK(view.focused() == "shield");  // it stays lit: the button is about it
    view.set(body(json));               // the same goods said again
    laid(view);
    CHECK(view.focused() == "shield");
    ListAnswer a = click(view, *view.button_box());
    CHECK(a.kind == Kind::row);
    CHECK(a.id == "shield");
    laid(view);
    CHECK(click(view, *view.row_box("jar")).kind == Kind::none);
    a = click(view, *view.row_box("jar"));
    CHECK(a.id == "jar");
    laid(view);
    CHECK(click(view, *view.row_box("bell")).kind == Kind::none);
    CHECK(click(view, *view.button_box()).kind == Kind::none);  // too few coins
  }
}

TEST_CASE("the pointer alone over a list only to look at lights no row, and over goods names them (D549, D529)") {
  ListView view;
  view.set(body(R"({"title": "A", "choose": false, "rows": [{"id": "a", "label": "A"}, {"id": "b", "label": "B"}]})"));
  view.set_pointed(true);
  laid(view);
  const Rect b = *view.row_box("b");
  view.pointer(Pointer{Pointer::Kind::move, b.x + 20, b.y + 5});
  CHECK(view.focused().empty());
  CHECK(click(view, b).kind == Kind::none);
  view.set(body(R"({"title": "A", "choose": false, "layout": "grid", "rows": [{"id": "a", "label": "A"}, {"id": "b", "label": "B"}]})"));
  laid(view);
  const Rect good = *view.row_box("b");
  view.pointer(Pointer{Pointer::Kind::move, good.x + 5, good.y + 5});
  CHECK(view.focused() == "b");
  CHECK(click(view, good).kind == Kind::none);
}
