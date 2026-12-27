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
