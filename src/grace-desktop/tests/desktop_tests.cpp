// SPDX-License-Identifier: MIT
// desktop_tests.cpp: the GraceUI desktop's model (G46, proposal 0019): the area, windows' places, order and focus, what
// a point falls on, drags and resizes, closes, Escape, the pad's cycle, nudge and virtual pointer, and the events.
#include <doctest/doctest.h>

#include <cmath>
#include <string>
#include <vector>

#include "grace/desktop/desktop.h"
#include "grace/desktop/presses.h"

using grace::desktop::Chrome;
using grace::desktop::Desktop;
using grace::desktop::Event;
using grace::desktop::Layout;
using grace::desktop::Part;
using grace::desktop::Rect;
using grace::desktop::Route;
using grace::desktop::WindowSpec;
using grace::desktop::Why;

namespace {

WindowSpec spec(std::uint32_t owner, std::uint64_t id, std::string_view key, float w = 400, float h = 300) {
  WindowSpec s;
  s.owner = owner;
  s.id = id;
  s.key = key;
  s.title = "Lamps";
  s.width = w;
  s.height = h;
  return s;
}

std::vector<Event> drain(Desktop& d) {
  std::vector<Event> out;
  Event e;
  while (d.next_event(e)) {
    out.push_back(e);
  }
  return out;
}

Desktop full_hd() {
  Desktop d;
  d.set_display(1920, 1080, 1);
  return d;
}

bool same(const Rect& a, const Rect& b) { return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h; }

std::size_t front(const Desktop& d) { return d.order(d.open_count() - 1); }

}  // namespace

TEST_CASE("the frame GraceUI draws follows the menu's scale") {
  const Chrome one = Chrome::at(1);
  CHECK(one.title == 30);
  CHECK(one.border == 1);
  CHECK(one.grip == 16);
  const Chrome two = Chrome::at(2);
  CHECK(two.title == 60);
  CHECK(two.border == 2);
  CHECK(two.area_min_w == 1800);
  CHECK(two.area_min_h == 1120);
  const Chrome small = Chrome::at(0.4f);
  CHECK(small.title == 16);  // never so small as to miss
  CHECK(small.border == 1);
  CHECK(Chrome::at(-1).title == 30);  // a scale that is no scale is 1
}

TEST_CASE("GraceUI's area: the display full screen; windowed, a frame first at 80 % and kept on the display") {
  Desktop d = full_hd();
  CHECK(same(d.area(), Rect{0, 0, 1920, 1080}));
  CHECK(same(d.area_content(), Rect{0, 0, 1920, 1080}));
  d.set_layout(Layout::windowed);
  CHECK(same(d.area(), Rect{192, 108, 1536, 864}));
  CHECK(same(d.area_content(), Rect{193, 142, 1534, 829}));  // below its title bar, inside its border
  CHECK(same(d.area_title_box(), Rect{192, 108, 1536, 34}));
  CHECK(same(d.area_grip_box(), Rect{1710, 954, 18, 18}));
  d.set_area(Rect{-50, -50, 100, 100});
  CHECK(same(d.area(), Rect{0, 0, 900, 560}));  // its least size, on the display
  d.set_area(Rect{5000, 5000, 4000, 4000});
  CHECK(same(d.area(), Rect{0, 0, 1920, 1080}));  // at most the display
  d.set_layout(Layout::full);
  CHECK(same(d.area(), Rect{0, 0, 1920, 1080}));
}

TEST_CASE("windowed before there is a display, as a start is that keeps the setting: the frame in the middle all the same (D507)") {
  Desktop d;
  d.set_layout(Layout::windowed);
  d.set_display(1920, 1080, 1.0f);
  CHECK(same(d.area(), Rect{192, 108, 1536, 864}));
  d.set_area(Rect{300, 200, 1000, 700});  // the player's own from now on, whatever the display does
  d.set_display(2560, 1440, 1.0f);
  CHECK(same(d.area(), Rect{300, 200, 1000, 700}));
}

TEST_CASE("a window's spec is checked as it is added") {
  Desktop d = full_hd();
  CHECK_FALSE(d.add(spec(0, 1, "lamps")));
  CHECK_FALSE(d.add(spec(1, 0, "lamps")));
  CHECK_FALSE(d.add(spec(1, 1, "Lamps")));  // a key is lower case
  CHECK_FALSE(d.add(spec(1, 1, "")));
  CHECK_FALSE(d.add(spec(1, 1, std::string(65, 'a'))));
  CHECK_FALSE(d.add(spec(1, 1, "lamps", 0, 300)));
  CHECK_FALSE(d.add(spec(1, 1, "lamps", 400, 20000)));
  WindowSpec s = spec(1, 1, "lamps");
  s.title = std::string(65, 't');
  CHECK_FALSE(d.add(s));
  s = spec(1, 1, "lamps");
  s.anchor = 9;
  CHECK_FALSE(d.add(s));
  s = spec(1, 1, "lamps");
  s.min_w = 500;
  s.max_w = 300;
  CHECK_FALSE(d.add(s));
  CHECK(d.add(spec(1, 1, "lamps")));
  CHECK_FALSE(d.add(spec(1, 1, "other")));  // its id is taken
  CHECK_FALSE(d.add(spec(1, 2, "lamps")));  // and its name, for that mod
  CHECK(d.add(spec(2, 2, "lamps")));        // another mod's may share it
  for (std::uint64_t id = 3; id <= 64; ++id) {
    CHECK(d.add(spec(3, id, "w" + std::to_string(id), 100, 100)));
  }
  CHECK_FALSE(d.add(spec(4, 99, "full")));  // the session's 64
}

TEST_CASE("a window opens where its anchor puts it, in front and focused") {
  Desktop d = full_hd();
  WindowSpec s = spec(1, 7, "lamps");
  s.anchor = 4;  // centred
  REQUIRE(d.add(s));
  CHECK_FALSE(d.is_open(1, 7));
  REQUIRE(d.open(1, 7));
  CHECK(d.is_open(1, 7));
  REQUIRE(d.open_count() == 1);
  const std::size_t w = front(d);
  CHECK(same(d.frame(w), Rect{759, 374, 402, 332}));
  CHECK(same(d.client(w), Rect{760, 405, 400, 300}));
  CHECK(same(d.close_box(w), Rect{1130, 375, 30, 30}));
  CHECK(d.title(w) == "Lamps");
  CHECK(d.key(w) == "lamps");
  std::size_t focused = 99;
  CHECK(d.focused(focused));
  CHECK(focused == w);
  const std::vector<Event> events = drain(d);
  REQUIRE(events.size() == 2);
  CHECK(events[0].kind == Event::Kind::opened);
  CHECK(events[0].width == 400);
  CHECK(events[0].height == 300);
  CHECK(events[1].kind == Event::Kind::focused);
  CHECK_FALSE(d.open(1, 99));  // no such window
}

TEST_CASE("what a point falls on, front to back") {
  Desktop d = full_hd();
  WindowSpec s = spec(1, 7, "lamps");
  s.resizable = true;
  REQUIRE(d.add(s));
  REQUIRE(d.open(1, 7));
  const std::size_t w = front(d);
  CHECK(d.hit(800, 390).part == Part::title);
  CHECK(d.hit(1140, 385).part == Part::close);
  const auto c = d.hit(900, 500);
  CHECK(c.part == Part::client);
  CHECK(c.x == 140);
  CHECK(c.y == 95);
  CHECK(d.hit(1155, 700).part == Part::grip);
  CHECK(d.hit(759.5f, 600).part == Part::border);
  CHECK(d.hit(10, 10).part == Part::menu);
  CHECK(d.hit(800, 390).window == w);
  WindowSpec fixed = spec(1, 8, "fixed", 100, 100);
  fixed.anchor = 0;
  REQUIRE(d.add(fixed));
  REQUIRE(d.open(1, 8));
  const std::size_t f = front(d);
  CHECK(d.grip_box(f).w == 0);  // no grip: the player cannot resize it
  CHECK(d.hit(d.client(f).right() - 2, d.client(f).bottom() - 2).part == Part::client);
}

TEST_CASE("dragging a title bar moves a window, kept wholly inside the area") {
  Desktop d = full_hd();
  REQUIRE(d.add(spec(1, 7, "lamps")));
  REQUIRE(d.open(1, 7));
  drain(d);
  const std::size_t w = front(d);
  CHECK(d.press(800, 390, 0).to == Route::To::nothing);
  CHECK(d.dragging());
  CHECK(d.move(900, 490).to == Route::To::nothing);
  CHECK(same(d.client(w), Rect{860, 505, 400, 300}));
  d.move(0, 0);
  CHECK(same(d.frame(w), Rect{0, 0, 402, 332}));
  d.move(5000, 5000);
  CHECK(same(d.frame(w), Rect{1518, 748, 402, 332}));
  d.release(5000, 5000, 0);
  CHECK_FALSE(d.dragging());
  const std::vector<Event> events = drain(d);
  REQUIRE(events.size() == 1);
  CHECK(events[0].kind == Event::Kind::moved);  // its place, to keep
  CHECK(d.press(1600, 760, 1).to == Route::To::nothing);  // another button on the title bar drags nothing
  CHECK_FALSE(d.dragging());
}

TEST_CASE("a resizable window's grip resizes it between its least and greatest sizes") {
  Desktop d = full_hd();
  WindowSpec s = spec(1, 7, "lamps");
  s.resizable = true;
  s.min_w = 200;
  s.min_h = 100;
  s.max_w = 600;
  s.max_h = 400;
  REQUIRE(d.add(s));
  REQUIRE(d.open(1, 7));
  drain(d);
  const std::size_t w = front(d);
  const Rect r = d.client(w);
  d.press(r.right() - 8, r.bottom() - 8, 0);  // the corner follows the pointer, 8 pixels from it as it was pressed
  d.move(r.right() + 42, r.bottom() + 12);
  CHECK(d.client(w).w == 450);
  CHECK(d.client(w).h == 320);
  d.move(r.right() + 1000, r.bottom() + 1000);
  CHECK(d.client(w).w == 600);
  CHECK(d.client(w).h == 400);
  d.move(r.x - 1000, r.y - 1000);
  CHECK(d.client(w).w == 200);
  CHECK(d.client(w).h == 100);
  d.release(0, 0, 0);
  const std::vector<Event> events = drain(d);
  REQUIRE(events.size() == 4);
  CHECK(events[0].kind == Event::Kind::resized);
  CHECK(events[0].width == 450);
  CHECK(events[1].width == 600);
  CHECK(events[2].width == 200);
  CHECK(events[2].height == 100);
  CHECK(events[3].kind == Event::Kind::moved);
}

TEST_CASE("the close button closes on a release over it, and not elsewhere") {
  Desktop d = full_hd();
  REQUIRE(d.add(spec(1, 7, "lamps")));
  REQUIRE(d.open(1, 7));
  drain(d);
  d.press(1140, 385, 0);
  d.release(600, 600, 0);
  CHECK(d.is_open(1, 7));
  d.press(1140, 385, 0);
  d.release(1141, 386, 0);
  CHECK_FALSE(d.is_open(1, 7));
  CHECK(d.menu_focused());
  const std::vector<Event> events = drain(d);
  REQUIRE(events.size() == 1);
  CHECK(events[0].kind == Event::Kind::closed);
  CHECK(events[0].why == Why::close_button);
}

TEST_CASE("a press in a window's content holds the pointer until the release") {
  Desktop d = full_hd();
  REQUIRE(d.add(spec(1, 7, "lamps")));
  REQUIRE(d.open(1, 7));
  const Route in = d.press(900, 500, 0);
  CHECK(in.to == Route::To::window);
  CHECK(in.owner == 1);
  CHECK(in.id == 7);
  CHECK(in.x == 140);
  const Route out = d.move(10, 10);
  CHECK(out.to == Route::To::window);  // outside it, still its
  CHECK(out.x == -750);
  CHECK(d.release(10, 10, 0).to == Route::To::window);
  CHECK(d.move(10, 10).to == Route::To::menu);  // released: what lies under it
  CHECK(d.move(800, 390).to == Route::To::nothing);  // a title bar is GraceUI's
}

TEST_CASE("what holds the pointer holds every button until the last is let go; a release goes where its press went "
          "(D378)") {
  Desktop d = full_hd();
  REQUIRE(d.add(spec(1, 7, "lamps")));
  REQUIRE(d.open(1, 7));
  // The left button down in the window, the right pressed over the menu: the window's too, and no focus moves.
  REQUIRE(d.press(900, 500, 0).to == Route::To::window);
  CHECK(d.press(10, 10, 1).to == Route::To::window);
  CHECK_FALSE(d.menu_focused());
  CHECK(d.release(10, 10, 0).to == Route::To::window);
  CHECK(d.move(10, 10).to == Route::To::window);  // the right is still down
  CHECK(d.release(10, 10, 2).to == Route::To::nothing);  // a release whose press was nobody's
  CHECK(d.release(10, 10, 1).to == Route::To::window);
  CHECK(d.move(10, 10).to == Route::To::menu);
  // The menu's ground the same: a button pressed over the window meanwhile is the menu's, press and release.
  REQUIRE(d.press(10, 10, 0).to == Route::To::menu);
  CHECK(d.press(900, 500, 1).to == Route::To::menu);
  CHECK(d.menu_focused());
  CHECK(d.move(900, 500).to == Route::To::menu);
  CHECK(d.release(900, 500, 1).to == Route::To::menu);
  CHECK(d.release(900, 500, 0).to == Route::To::menu);
  CHECK(d.move(900, 500).to == Route::To::window);
  // A release that never came (another application took it): the same button's next press starts afresh.
  REQUIRE(d.press(900, 500, 0).to == Route::To::window);
  CHECK(d.press(10, 10, 0).to == Route::To::menu);
  CHECK(d.release(10, 10, 0).to == Route::To::menu);
  // A title bar's drag is the left button's alone.
  REQUIRE(d.press(800, 390, 0).to == Route::To::nothing);
  REQUIRE(d.dragging());
  CHECK(d.press(10, 10, 1).to == Route::To::nothing);
  CHECK(d.dragging());
  d.release(800, 390, 0);
}

TEST_CASE("the releases no message will bring: each once, then every hold and drag let go (D378)") {
  Desktop d = full_hd();
  REQUIRE(d.add(spec(1, 7, "lamps")));
  REQUIRE(d.open(1, 7));
  Route owed;
  std::uint32_t button = 9;
  CHECK_FALSE(d.next_owed(owed, button));
  d.press(900, 500, 0);
  d.press(900, 500, 2);
  REQUIRE(d.next_owed(owed, button));
  CHECK(button == 0);
  CHECK(owed.id == 7);
  REQUIRE(d.next_owed(owed, button));
  CHECK(button == 2);
  CHECK_FALSE(d.next_owed(owed, button));
  d.let_go();
  CHECK_FALSE(d.dragging());
  // A window let go of in the middle of its drag keeps the place it has.
  drain(d);
  d.press(800, 390, 0);
  d.move(700, 300);
  d.let_go();
  CHECK(drain(d).back().kind == Event::Kind::moved);
  CHECK_FALSE(d.dragging());
}

TEST_CASE("a key's release goes to the window that saw its press, and nothing else does (D378)") {
  using grace::desktop::Presses;
  Presses p;
  const Presses::Window lamps{1, 7};
  const Presses::Window doors{2, 9};
  p.down(0x41, lamps);
  CHECK(p.held_by(0x41, lamps));
  CHECK_FALSE(p.held_by(0x41, doors));  // the focus moved: its repeats are not the new window's
  CHECK(p.up(0x41) == lamps);
  CHECK(p.up(0x41).id == 0);  // once
  CHECK(p.up(0x42).id == 0);  // pressed on the menu, let go with a window focused
  // The pad's buttons, each pad's its own.
  p.down(Presses::pad_code(1, 12), doors);
  CHECK(p.up(Presses::pad_code(0, 12)).id == 0);
  CHECK(p.next(0) == Presses::pad_code(1, 12));
  CHECK(p.up(Presses::pad_code(1, 12)) == doors);
  CHECK(p.next(0) == Presses::kCodes);
  p.down(Presses::kCodes, lamps);  // no such code
  CHECK(p.up(Presses::kCodes).id == 0);
  CHECK(p.next(0) == Presses::kCodes);
}

TEST_CASE("the wheel and the pointer go to what lies under them, focused or not") {
  Desktop d = full_hd();
  WindowSpec a = spec(1, 1, "a", 200, 200);
  a.anchor = 0;
  WindowSpec b = spec(2, 2, "b", 200, 200);
  b.anchor = 8;
  REQUIRE(d.add(a));
  REQUIRE(d.add(b));
  REQUIRE(d.open(2, 2));
  REQUIRE(d.open(1, 1));  // in front, focused
  const Rect rb = d.client(d.order(0));
  const Route wheel = d.wheel(rb.x + 10, rb.y + 10);
  CHECK(wheel.to == Route::To::window);
  CHECK(wheel.owner == 2);
  CHECK(d.move(rb.x + 10, rb.y + 10).owner == 2);
  std::size_t focused = 0;
  REQUIRE(d.focused(focused));
  CHECK(d.owner(focused) == 1);  // the focus stays where the player put it
  CHECK(d.keys().owner == 1);
}

TEST_CASE("a press brings a window to the front; one on the menu's ground focuses the menu, the windows stay") {
  Desktop d = full_hd();
  WindowSpec a = spec(1, 1, "a", 300, 300);
  a.anchor = 4;
  WindowSpec b = spec(2, 2, "b", 300, 300);
  b.anchor = 4;
  b.x = 100;  // overlapping a, to its right
  REQUIRE(d.add(a));
  REQUIRE(d.add(b));
  REQUIRE(d.open(1, 1));
  REQUIRE(d.open(2, 2));
  drain(d);
  const Rect ra = d.client(d.order(0));
  CHECK(d.owner(front(d)) == 2);
  d.press(ra.x + 5, ra.y + 5, 0);  // a's content, clear of b
  d.release(ra.x + 5, ra.y + 5, 0);
  CHECK(d.owner(front(d)) == 1);
  std::vector<Event> events = drain(d);
  REQUIRE(events.size() == 2);
  CHECK(events[0].kind == Event::Kind::unfocused);
  CHECK(events[0].owner == 2);
  CHECK(events[1].kind == Event::Kind::focused);
  CHECK(events[1].owner == 1);
  CHECK(d.press(10, 10, 0).to == Route::To::menu);
  CHECK(d.menu_focused());
  CHECK(d.open_count() == 2);
  CHECK(d.keys().to == Route::To::menu);
  events = drain(d);
  REQUIRE(events.size() == 1);
  CHECK(events[0].kind == Event::Kind::unfocused);
}

TEST_CASE("Escape closes the focused window unless it takes Escape; on the menu it is the menu's") {
  Desktop d = full_hd();
  WindowSpec field = spec(1, 2, "field");
  field.takes_escape = true;
  REQUIRE(d.add(spec(1, 1, "plain")));
  REQUIRE(d.add(field));
  REQUIRE(d.open(1, 1));
  REQUIRE(d.open(1, 2));
  drain(d);
  const Route to_field = d.escape();
  CHECK(to_field.to == Route::To::window);
  CHECK(to_field.id == 2);
  CHECK(d.is_open(1, 2));
  d.cycle(-1);  // to the plain one
  CHECK(d.escape().to == Route::To::nothing);
  CHECK_FALSE(d.is_open(1, 1));
  const std::vector<Event> events = drain(d);
  REQUIRE(events.size() >= 1);
  bool closed_by_escape = false;
  for (const Event& e : events) {
    closed_by_escape = closed_by_escape || (e.kind == Event::Kind::closed && e.why == Why::escape && e.id == 1);
  }
  CHECK(closed_by_escape);
  std::size_t focused = 0;
  REQUIRE(d.focused(focused));
  CHECK(d.id(focused) == 2);  // the window behind has it
  d.press(10, 10, 0);
  CHECK(d.escape().to == Route::To::menu);
}

TEST_CASE("the pad cycles the menu and the windows in the order they opened") {
  Desktop d = full_hd();
  REQUIRE(d.add(spec(1, 1, "a")));
  REQUIRE(d.add(spec(2, 2, "b")));
  REQUIRE(d.open(1, 1));
  REQUIRE(d.open(2, 2));
  std::size_t f = 0;
  d.cycle(1);
  CHECK(d.menu_focused());
  d.cycle(1);
  REQUIRE(d.focused(f));
  CHECK(d.owner(f) == 1);
  CHECK(d.owner(front(d)) == 1);  // brought to the front
  d.cycle(1);
  REQUIRE(d.focused(f));
  CHECK(d.owner(f) == 2);
  d.cycle(-1);
  REQUIRE(d.focused(f));
  CHECK(d.owner(f) == 1);
  d.cycle(-1);
  CHECK(d.menu_focused());
  Desktop empty = full_hd();
  empty.cycle(1);
  CHECK(empty.menu_focused());
}

TEST_CASE("closing focuses the front window; closing all leaves the menu") {
  Desktop d = full_hd();
  REQUIRE(d.add(spec(1, 1, "a")));
  REQUIRE(d.add(spec(2, 2, "b")));
  REQUIRE(d.open(1, 1));
  REQUIRE(d.open(2, 2));
  drain(d);
  d.close(2, 2, Why::mod);
  std::vector<Event> events = drain(d);
  REQUIRE(events.size() == 2);
  CHECK(events[0].kind == Event::Kind::closed);
  CHECK(events[0].why == Why::mod);
  CHECK(events[1].kind == Event::Kind::focused);
  CHECK(events[1].owner == 1);
  REQUIRE(d.open(2, 2));
  drain(d);
  d.close_all(Why::desktop_closed);
  CHECK(d.open_count() == 0);
  CHECK(d.menu_focused());
  events = drain(d);
  REQUIRE(events.size() == 3);  // b closed, a focused, a closed
  CHECK(events[2].kind == Event::Kind::closed);
  CHECK(events[2].why == Why::desktop_closed);
  d.close(1, 1, Why::mod);  // closed already: nothing
  CHECK(drain(d).empty());
}

TEST_CASE("a mod's windows go with it") {
  Desktop d = full_hd();
  REQUIRE(d.add(spec(1, 1, "a")));
  REQUIRE(d.add(spec(1, 2, "b")));
  REQUIRE(d.add(spec(2, 3, "c")));
  REQUIRE(d.open(1, 1));
  REQUIRE(d.open(2, 3));
  d.remove_owner(1);
  CHECK_FALSE(d.is_open(1, 1));
  CHECK_FALSE(d.open(1, 2));
  CHECK(d.open_count() == 1);
  CHECK(d.add(spec(1, 1, "a")));  // the room is free again
}

TEST_CASE("a mod moves or resizes its window as set_panel_bounds asks, within the area") {
  Desktop d = full_hd();
  REQUIRE(d.add(spec(1, 7, "lamps")));
  REQUIRE(d.open(1, 7));
  drain(d);
  const std::size_t w = front(d);
  CHECK(d.set_bounds(1, 7, 0, 10, 20, 500, 200));
  CHECK(same(d.client(w), Rect{11, 51, 500, 200}));
  std::vector<Event> events = drain(d);
  REQUIRE(events.size() == 1);
  CHECK(events[0].kind == Event::Kind::resized);
  CHECK(events[0].width == 500);
  CHECK(d.set_bounds(1, 7, 8, 0, 0, 5000, 5000));  // as large as the area allows
  CHECK(same(d.client(w), Rect{1, 31, 1918, 1048}));
  CHECK_FALSE(d.set_bounds(1, 7, 9, 0, 0, 100, 100));
  CHECK_FALSE(d.set_bounds(1, 99, 0, 0, 0, 100, 100));
  d.close(1, 7, Why::mod);
  CHECK(d.set_bounds(1, 7, 0, 30, 40, 250, 150));  // closed: where it opens next
  REQUIRE(d.open(1, 7));
  CHECK(same(d.client(front(d)), Rect{31, 71, 250, 150}));
}

TEST_CASE("a smaller display keeps open windows inside it") {
  Desktop d = full_hd();
  WindowSpec s = spec(1, 7, "lamps");
  s.anchor = 8;
  REQUIRE(d.add(s));
  REQUIRE(d.open(1, 7));
  drain(d);
  d.set_display(800, 600, 1);
  const Rect f = d.frame(front(d));
  CHECK(f.x >= 0);
  CHECK(f.right() <= 800);
  CHECK(f.bottom() <= 600);
  CHECK(drain(d).empty());  // still its size
  d.set_display(300, 200, 1);
  CHECK(d.client(front(d)).w == 298);
  CHECK(d.client(front(d)).h == 168);
  const std::vector<Event> events = drain(d);
  REQUIRE(events.size() == 1);
  CHECK(events[0].kind == Event::Kind::resized);
}

TEST_CASE("windowed: the area's title bar moves it, with its windows; its grip resizes it; outside it is the game's") {
  Desktop d = full_hd();
  d.set_layout(Layout::windowed);
  REQUIRE(d.add(spec(1, 7, "lamps")));
  REQUIRE(d.open(1, 7));
  drain(d);
  const Rect before = d.client(front(d));
  CHECK(d.hit(5, 5).part == Part::none);
  CHECK(d.press(5, 5, 0).to == Route::To::nothing);
  CHECK(d.is_open(1, 7));
  CHECK(d.hit(300, 120).part == Part::area_title);
  d.press(300, 120, 0);
  CHECK(d.menu_focused());
  d.move(350, 150);
  CHECK(same(d.area(), Rect{242, 138, 1536, 864}));
  const Rect after = d.client(front(d));
  CHECK(after.x == before.x + 50);
  CHECK(after.y == before.y + 30);
  d.release(350, 150, 0);
  std::vector<Event> events = drain(d);
  REQUIRE(events.size() >= 1);
  CHECK(events.back().kind == Event::Kind::moved);
  CHECK(events.back().owner == 0);  // the area's
  const Rect g = d.area_grip_box();
  d.press(g.x + 2, g.y + 2, 0);
  d.move(0, 0);
  CHECK(d.area().w == 900);
  CHECK(d.area().h == 560);
  d.release(0, 0, 0);
  const Rect f = d.frame(front(d));
  const Rect c = d.area_content();
  CHECK(f.x >= c.x);
  CHECK(f.right() <= c.right());
  CHECK(f.bottom() <= c.bottom());
}

TEST_CASE("the pad moves the focused window, or the windowed area from the menu") {
  Desktop d = full_hd();
  REQUIRE(d.add(spec(1, 7, "lamps")));
  REQUIRE(d.open(1, 7));
  drain(d);
  const Rect before = d.client(front(d));
  d.nudge(0.2f, 0, 100);  // inside the dead zone
  CHECK(same(d.client(front(d)), before));
  d.nudge(1, 0, 100);
  CHECK(d.client(front(d)).x == before.x + 90);
  CHECK(drain(d).empty());  // its place is kept once the stick rests, not at each step (D378)
  d.nudge(1, 0, 100);
  CHECK(d.client(front(d)).x == before.x + 180);
  d.nudge(0, 0, 0);
  std::vector<Event> kept = drain(d);
  REQUIRE(kept.size() == 1);
  CHECK(kept[0].kind == Event::Kind::moved);
  d.nudge(0, 0, 0);
  CHECK(drain(d).empty());  // once
  d.nudge(-1, 0, 100);
  d.close(1, 7, grace::desktop::Why::mod);  // closed on the way: its place first
  kept = drain(d);
  REQUIRE(kept.size() == 2);
  CHECK(kept[0].kind == Event::Kind::moved);
  CHECK(kept[1].kind == Event::Kind::closed);
  d.press(10, 10, 0);  // the menu
  d.release(10, 10, 0);
  d.nudge(1, 1, 100);  // full screen: nothing to move
  d.set_layout(Layout::windowed);
  const Rect area = d.area();
  d.nudge(-1, 0, 100);
  CHECK(d.area().x == area.x - 90);
}

TEST_CASE("the pad's virtual pointer starts at the area's centre and stays inside it") {
  Desktop d = full_hd();
  d.steer(0, 0, 16);
  CHECK(d.pointer_x() == 960);
  CHECK(d.pointer_y() == 540);
  d.steer(1, 0, 100);
  CHECK(d.pointer_x() == 1100);
  for (int i = 0; i < 100; ++i) {
    d.steer(1, 1, 100);
  }
  CHECK(d.pointer_x() == 1919);
  CHECK(d.pointer_y() == 1079);
}

TEST_CASE("the events keep their newest when the host has not taken them") {
  Desktop d = full_hd();
  REQUIRE(d.add(spec(1, 1, "a")));
  for (int i = 0; i < 300; ++i) {
    d.open(1, 1);
    d.close(1, 1, Why::mod);
  }
  const std::vector<Event> events = drain(d);
  CHECK(events.size() == 256);
  CHECK(events.back().kind == Event::Kind::closed);
}

TEST_CASE("Reset window positions puts open windows and the area back where they first opened") {
  Desktop d = full_hd();
  d.set_layout(Layout::windowed);
  WindowSpec s = spec(1, 7, "lamps");
  s.resizable = true;
  REQUIRE(d.add(s));
  REQUIRE(d.open(1, 7, grace::desktop::Placed{true, 20, 30, 500, 350}));
  const std::size_t w = front(d);
  const Rect first_area = d.area();
  d.set_area(Rect{10, 10, 1000, 700});
  drain(d);
  CHECK_FALSE(same(d.client(w), Rect{0, 0, 0, 0}));
  CHECK(d.client(w).w == 500);
  d.reset_places();
  CHECK(same(d.area(), first_area));
  CHECK(d.client(w).w == 400);
  CHECK(d.client(w).h == 300);
  const Rect c = d.area_content();
  CHECK(d.client(w).x == doctest::Approx(c.x + std::round((c.w - 402) / 2) + 1));
  const std::vector<Event> events = drain(d);
  REQUIRE(events.size() == 3);
  CHECK(events[0].kind == Event::Kind::moved);
  CHECK(events[0].owner == 0);  // the area's
  CHECK(events[1].kind == Event::Kind::resized);
  CHECK(events[1].width == 400);
  CHECK(events[2].kind == Event::Kind::moved);
  CHECK(events[2].owner == 1);
  CHECK(d.takes_escape(w) == false);
}
