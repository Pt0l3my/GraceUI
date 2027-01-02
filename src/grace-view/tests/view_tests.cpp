// grace-view (D162): the keyboard's and pad's navigation and its commands on GraceUI's own space and the demo space,
// search, and the layout's structure dumps against golden files (§9.3); and two goldens the web view's tests read, every
// page's rows in their focus order and every setting's formats and commands (D166). Set GRACE_UPDATE_GOLDEN=1 to write
// them anew.
#include <algorithm>
#include <doctest/doctest.h>

#include <cmath>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <tuple>

#include "fake_face.h"
#include "grace/view/page_view.h"
#include "grace/view/structure.h"

namespace {

using namespace grace::view;
using grace::protocol::Json;

PageView loaded(std::string_view id, std::string_view page) {
  PageView view;
  std::string why;
  const auto& s = test::space(id);
  REQUIRE(view.load(test::decoded<grace::protocol::SpacePages>(s.pages),
                    test::decoded<grace::protocol::SettingsDescription>(s.settings), why));
  REQUIRE(view.open(page));
  return view;
}

Action press(PageView& view, Key key, bool shift = false) { return view.input(Input{key, shift}); }

// Up to a header action: a page's first focus is its body's first control, the header's actions above it (D262).
bool up_to(PageView& view, std::string_view id) {
  for (int i = 0; i < 8 && view.focused() != id; ++i) {
    press(view, Key::up);
  }
  return view.focused() == id;
}

// Down to an element (a flow's buttons, D278); false if never reached.
bool down_to(PageView& view, std::string_view id) {
  for (int i = 0; i < 64 && view.focused() != id; ++i) {
    press(view, Key::down);
  }
  return view.focused() == id;
}

void golden(const std::string& name, const std::string& text) {
  const std::string path = std::string(GRACE_VIEW_GOLDEN) + "/" + name;
  if (const char* update = std::getenv("GRACE_UPDATE_GOLDEN"); update != nullptr && update[0] == '1') {
    std::ofstream(path) << text;
  }
  std::ifstream file(path);
  std::stringstream want;
  want << file.rdbuf();
  CHECK_MESSAGE(want.str() == text, "the structure dump differs from ", path,
                " (run with GRACE_UPDATE_GOLDEN=1 to accept it)");
}

}  // namespace

TEST_CASE("the Menu page: focus on its first control, and each key's command") {
  PageView view = loaded("graceui", "graceui.menu");
  CHECK(view.scope() == Scope::page);
  CHECK(view.focused() == "setting:ui.scale");
  Action a = press(view, Key::right);
  REQUIRE(a.kind == Action::Kind::command);
  CHECK(a.command.space == "graceui");
  CHECK(a.command.name == "settings.set");
  CHECK(a.command.args == Json::object({{"key", "ui.scale"}, {"value", 1.3}}));
  CHECK(view.format("ui.scale", view.value("ui.scale")) == "1.30×");
  a = press(view, Key::right, true);  // ten steps, held to the maximum
  CHECK(a.command.args["value"].get<double>() == doctest::Approx(1.5));
  a = press(view, Key::reset);
  CHECK(a.command.name == "settings.reset");
  CHECK(a.command.args == Json::object({{"scope", "key"}, {"target", "ui.scale"}}));
  CHECK(view.value("ui.scale").get<double>() == 1.25);
  press(view, Key::down);
  CHECK(view.focused() == "setting:ui.menu.theme");
  a = press(view, Key::right);
  CHECK(a.command.args["value"] == "clear");
  CHECK(view.format("ui.menu.theme", view.value("ui.menu.theme")) == "Grace Clear (high contrast)");
  press(view, Key::down);  // the next section's label
  CHECK(view.focused() == "section:comfort");
  press(view, Key::down);
  a = press(view, Key::activate);
  CHECK(a.command.args == Json::object({{"key", "ui.menu.reduce_motion"}, {"value", true}}));
}

TEST_CASE("the focus ring: drawn after a key or the pad, gone with the mouse, the focus kept (G42)") {
  PageView view = loaded("graceui", "graceui.menu");
  const auto rings = [&] {
    DisplayList list;
    view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
    const std::string dump = list.dump();
    int count = 0;
    for (std::size_t at = dump.find("stroke  gold.hi"); at != std::string::npos; at = dump.find("stroke  gold.hi", at + 1)) {
      ++count;
    }
    return count;
  };
  CHECK(rings() == 1);  // a view starts as a keyboard player sees it (grace-dev's dumps)
  const std::string focus = view.focused();
  view.pointer(Pointer{Pointer::Kind::move, 5, 5});
  CHECK(rings() == 0);
  CHECK(view.focused() == focus);  // the ring goes, the focus stays
  press(view, Key::down);
  CHECK(rings() == 1);
  CHECK(view.focused() != focus);
  view.pointer(Pointer{Pointer::Kind::press, 5, 5});
  CHECK(rings() == 0);
  view.set_focus_shown(true);
  view.pointer(Pointer{Pointer::Kind::leave, 0, 0});
  CHECK(rings() == 1);  // the pointer leaving the menu is no use of the mouse
  view.set_focus_shown(false);  // the host's word (its menu opens with no ring)
  CHECK(rings() == 0);
}

TEST_CASE("pad mode: the key hints as the pad's buttons after the pad, the keyboard's after a key or the mouse (D242)") {
  PageView view = loaded("graceui", "graceui.menu");
  const auto laid = [&] {
    DisplayList list;
    view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
    return list.dump();
  };
  const auto count = [](const std::string& dump, const std::string& what) {
    int n = 0;
    for (std::size_t at = dump.find(what); at != std::string::npos; at = dump.find(what, at + 1)) {
      ++n;
    }
    return n;
  };
  const std::string keyboard = laid();
  CHECK_FALSE(view.pad_mode());  // a view starts as a keyboard player sees it (grace-dev's dumps)
  CHECK(view.footer() == "← →  Change    Shift+← →  By ten    Enter  Type    R  Reset    Esc  Close menu    Backspace  Back");
  const std::string focus = view.focused();
  // The pad: the same hints with its buttons (the D-pad's cross, X, B), Shift's ten steps left out, focus where it was.
  view.input(Input{Key::down, false, true});
  view.input(Input{Key::up, false, true});
  CHECK(view.focused() == focus);
  const std::string pad = laid();
  CHECK(view.pad_mode());
  CHECK(view.footer() == "D-pad ← →  Change    X  Reset    B  Back");
  CHECK(pad.find("\"← →  Change") == std::string::npos);
  CHECK(pad.find("\"Change\"") != std::string::npos);
  CHECK(pad.find("\"X\"") != std::string::npos);
  CHECK(pad.find("\"B\"") != std::string::npos);
  // X's and B's diamonds: one dot filled and three rings each; the cross's two bars dim and its two arms marked.
  CHECK(count(pad, "circle  ink.hi") == count(keyboard, "circle  ink.hi") + 2);
  CHECK(count(pad, "stroke  ink.faint") == count(keyboard, "stroke  ink.faint") + 6);
  golden("menu-pad-1920x1080.txt", pad);
  // A key: the keyboard's hints again; the pad, then the mouse, likewise; the host's word sets it.
  view.input(Input{Key::down});
  view.input(Input{Key::up});
  laid();
  CHECK_FALSE(view.pad_mode());
  CHECK(view.footer() == "← →  Change    Shift+← →  By ten    Enter  Type    R  Reset    Esc  Close menu    Backspace  Back");
  view.input(Input{Key::down, false, true});
  view.input(Input{Key::up, false, true});
  view.pointer(Pointer{Pointer::Kind::move, 5, 5});
  laid();
  CHECK_FALSE(view.pad_mode());
  CHECK(view.footer() == "← →  Change    Shift+← →  By ten    Enter  Type    R  Reset    Esc  Close menu    Backspace  Back");
  view.set_pad_mode(true);
  laid();
  CHECK(view.footer() == "D-pad ← →  Change    X  Reset    B  Back");
  // The rail's hints, and a toggle's: A for Enter, the D-pad's ↑ ↓ and →, B for Esc.
  view.input(Input{Key::back, false, true});
  laid();
  CHECK(view.footer() == "D-pad ↑ ↓  Move    A  Open    D-pad →  Page    B  Close");
}

TEST_CASE("View hides and shows the key hints, and the right stick scrolls the page with focus kept (D242)") {
  PageView view = loaded("graceui", "graceui.menu");
  const auto laid = [&](float height) {
    DisplayList list;
    view.layout(Viewport{1280, height, 1.0f}, test::fonts(), list);
    return list.dump();
  };
  const std::string shown = laid(1080);
  CHECK(view.hints_shown());
  CHECK(view.footer().find("Esc  Close menu    Backspace  Back") != std::string::npos);
  CHECK(shown.find("\"Back\"") != std::string::npos);  // drawn: its label beside Esc's key cap (D246)
  view.input(Input{Key::toggle_hints, false, true});
  const std::string hidden = laid(1080);
  CHECK_FALSE(view.hints_shown());
  CHECK(view.footer().empty());
  CHECK(hidden.find("\"Back\"") == std::string::npos);  // the hint's label; the Backdrop setting is not one
  view.input(Input{Key::toggle_hints, false, true});
  laid(1080);
  CHECK(view.footer() == "D-pad ← →  Change    X  Reset    B  Back");
  // On a page taller than its display, each step of the stick moves the page by 40 px at scale 1; focus stays, and the
  // page no longer follows it until a key moves focus. At the top a step up does nothing.
  const std::string focus = view.focused();
  laid(400);
  const float before = view.bounds_of(focus).row.y;
  view.input(Input{Key::scroll_down, false, true});
  laid(400);
  CHECK(view.focused() == focus);
  CHECK(view.bounds_of(focus).row.y == doctest::Approx(before - 40));
  view.input(Input{Key::scroll_up, false, true});
  view.input(Input{Key::scroll_up, false, true});
  laid(400);
  CHECK(view.bounds_of(focus).row.y == doctest::Approx(before));
  // Search on the pad's Y, as on `/`.
  view.input(Input{Key::search, false, true});
  CHECK(view.editing());
}

// The first item in a dump whose line starts with `prefix` (e.g. "stroke  gold.hi"), and holds `text` if given: its
// rectangle, read from the dump's "x, y  wxh" columns; found false if there is none.
struct DumpRect {
  bool found = false;
  float x = 0, y = 0, w = 0, h = 0;
};
DumpRect dump_rect(const std::string& dump, const std::string& prefix, const std::string& text = {}) {
  std::istringstream lines(dump);
  for (std::string line; std::getline(lines, line);) {
    if (line.rfind(prefix, 0) != 0 || (!text.empty() && line.find(text) == std::string::npos)) {
      continue;
    }
    DumpRect r;
    std::istringstream at(line.substr(prefix.size()));
    char comma = 0, by = 0;
    if (at >> r.x >> comma >> r.y >> r.w >> by >> r.h && comma == ',' && by == 'x') {
      r.found = true;
      return r;
    }
  }
  return {};
}

TEST_CASE("the focus ring on the rail falls whole within it, and a related row's clears its words, centred (D245)") {
  PageView view = loaded("graceui", "graceui.menu");
  const float scale = 1.25f;
  const auto laid = [&] {
    DisplayList list;
    view.layout(Viewport{1920, 1080, scale}, test::fonts(), list);
    return list.dump();
  };
  // The rail: from x = 0 to its width, at the display's left edge; the ring's outer edge within it.
  press(view, Key::back);
  REQUIRE(view.scope() == Scope::rail);
  const std::string rail = laid();
  const DumpRect ring = dump_rect(rail, "stroke  gold.hi");
  const DumpRect ground = dump_rect(rail, "fill    ground.0");
  REQUIRE(ring.found);
  REQUIRE(ground.found);
  CHECK(ground.x == 0);
  CHECK(ring.x >= ground.x);
  CHECK(ring.x + ring.w <= ground.x + ground.w);
  // A related link: the ring round it, its label at least 10 px (at scale) inside the ring's inner edge (it was 1 px),
  // at its top with the page's description under it (D419).
  press(view, Key::activate);
  for (int i = 0; i < 30 && view.focused().rfind("related:", 0) != 0; ++i) {
    press(view, Key::down);
  }
  REQUIRE(view.focused() == "related:graceui.hotkeys");
  const std::string page = laid();
  const DumpRect related = dump_rect(page, "stroke  gold.hi");
  const DumpRect label = dump_rect(page, "text    ink.hi", "\"Hotkeys\"");
  REQUIRE(related.found);
  REQUIRE(label.found);
  const float ring_width = std::round(3 * scale);
  CHECK(label.x - (related.x + ring_width) >= 10 * scale);
  CHECK(label.y >= related.y + ring_width);
  CHECK(label.y + label.h < related.y + related.h - ring_width - 10 * scale);
}

TEST_CASE("the keyboard's hints as key caps: each key in a cap on ground.well, its label beside it (§3.8, D246)") {
  PageView view = loaded("graceui", "graceui.menu");
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
  const std::string dump = list.dump();
  CHECK(view.footer() == "← →  Change    Shift+← →  By ten    Enter  Type    R  Reset    Esc  Close menu    Backspace  Back");
  // Six caps, each a fill on ground.well under an edge border, with its keys in the mono face; arrows drawn (D247).
  for (const char* keys : {"\"Shift+\"", "\"Enter\"", "\"R\"", "\"Esc\""}) {
    CHECK(dump.find(keys) != std::string::npos);
  }
  for (const char* label : {"\"Change\"", "\"By ten\"", "\"Type\"", "\"Reset\"", "\"Back\""}) {
    CHECK(dump.find(label) != std::string::npos);
  }
  const DumpRect cap = dump_rect(dump, "fill    ground.well", "");
  const DumpRect esc = dump_rect(dump, "text    ink.body", "\"Esc\"");
  REQUIRE(esc.found);
  CHECK(cap.found);
  CHECK(dump.find("\"← →  Change") == std::string::npos);  // no longer one run of words
}

TEST_CASE("a key cap's arrows are drawn, each a shaft and a head centred in its cap (D247)") {
  PageView view = loaded("graceui", "graceui.menu");
  const float scale = 1.25f;
  DisplayList list;
  view.layout(Viewport{1920, 1080, scale}, test::fonts(), list);
  const std::string dump = list.dump();
  // No arrow is left to the mono face: "← →  Change" and "Shift+← →  By ten" have two each, drawn. (The Related card's
  // arrow, in gold, is a word of its own and stays one.)
  std::istringstream lines(dump);
  int left = 0, right = 0;
  std::vector<DumpRect> wells;
  for (std::string line; std::getline(lines, line);) {
    CHECK_FALSE((line.rfind("text    ink.body", 0) == 0 && (line.find("←") != std::string::npos ||
                                                             line.find("→") != std::string::npos)));
    left += line.rfind("tri     ink.body", 0) == 0 && line.find(" <") != std::string::npos;
    right += line.rfind("tri     ink.body", 0) == 0 && line.find(" >") != std::string::npos;
    if (line.rfind("fill    ground.well", 0) == 0) {
      wells.push_back(dump_rect(line, "fill    ground.well"));
    }
  }
  CHECK(left == 2);
  CHECK(right == 2);
  // "Shift+" and its arrow stand apart, as the keys' names' own space parts "← →".
  const DumpRect shift = dump_rect(dump, "text    ink.body", "\"Shift+\"");
  REQUIRE(shift.found);
  std::istringstream again(dump);
  float after_shift = -1;
  for (std::string line; std::getline(again, line);) {
    const DumpRect r = dump_rect(line, "tri     ink.body", " <");
    if (r.found && r.x > shift.x) {
      after_shift = r.x;
      break;
    }
  }
  CHECK(after_shift >= shift.x + shift.w + std::round(2 * scale));
  // The first cap's first arrow: its head within the cap, its box's middle at the cap's middle, to a pixel.
  const DumpRect head = dump_rect(dump, "tri     ink.body", " <");
  REQUIRE(head.found);
  DumpRect cap;
  for (const DumpRect& well : wells) {
    if (well.x <= head.x && head.x < well.x + well.w && well.y <= head.y && head.y < well.y + well.h) {
      cap = well;
    }
  }
  REQUIRE(cap.found);
  CHECK(head.x >= cap.x);
  CHECK(head.y >= cap.y);
  CHECK(head.y + head.h <= cap.y + cap.h);
  CHECK(std::abs((head.y + head.h / 2) - (cap.y + cap.h / 2)) <= 1.0f);
  CHECK(head.h >= std::round(10 * scale));  // larger than the mono face's arrow, which stood at about half that
  // Pad mode draws the D-pad for them instead: no drawn arrow.
  Input pad;
  pad.key = Key::down;
  pad.pad = true;
  view.input(pad);
  DisplayList padded;
  view.layout(Viewport{1920, 1080, scale}, test::fonts(), padded);
  CHECK(padded.dump().find("tri ") == std::string::npos);
}

TEST_CASE("a triangle's dump names where it points (D247)") {
  for (const Facing facing : {Facing::right, Facing::down, Facing::left, Facing::up}) {
    DisplayList list;
    list.clips.push_back(Rect{0, 0, 100, 100});
    Item item;
    item.shape = Shape::triangle;
    item.colour = grace::tokens::Colour::ink_body;
    item.rect = Rect{10, 20, 12, 10};
    item.facing = facing;
    list.items.push_back(item);
    CHECK(list.dump().find(facing == Facing::right ? " >" : facing == Facing::down ? " v" : facing == Facing::left ? " <" : " ^") !=
          std::string::npos);
  }
}

TEST_CASE("back goes to the rail, and back again closes; the rail opens pages") {
  PageView view = loaded("graceui", "graceui.menu");
  press(view, Key::back);
  CHECK(view.scope() == Scope::rail);
  CHECK(view.focused() == "rail:graceui.menu");
  press(view, Key::down);
  press(view, Key::down);
  CHECK(view.focused() == "rail:graceui.browser");
  Action a = press(view, Key::activate);
  CHECK(a.kind == Action::Kind::opened_page);
  CHECK(a.page == "graceui.browser");
  CHECK(view.scope() == Scope::page);
  press(view, Key::back);
  a = press(view, Key::back);  // Backspace goes up to the rail and no further (§5.3, D557)
  CHECK(a.kind == Action::Kind::none);
  CHECK(view.scope() == Scope::rail);
  a = view.input(Input{Key::back, false, true});  // a pad's B closes from there
  CHECK(a.kind == Action::Kind::close);
}

TEST_CASE("Tab and Shift+Tab: rail, top bar, page; ← at the page's edge back to the rail") {
  PageView view = loaded("graceui", "graceui.menu");
  press(view, Key::back);
  press(view, Key::next);
  CHECK(view.scope() == Scope::top);
  CHECK(view.focused() == "search");
  press(view, Key::next);
  CHECK(view.scope() == Scope::page);
  PageView about = loaded("graceui", "graceui.about");
  press(about, Key::left);  // not a value: back to the rail
  CHECK(about.scope() == Scope::rail);
}

TEST_CASE("a destructive action asks for its second press; any other key lets it go") {
  PageView view = loaded("graceui", "graceui.browser");
  CHECK(view.focused() != "action:disconnect");  // the body's first control, not the header's action (D262)
  REQUIRE(up_to(view, "action:disconnect"));
  CHECK(press(view, Key::activate).kind == Action::Kind::none);
  press(view, Key::down);
  press(view, Key::up);
  CHECK(press(view, Key::activate).kind == Action::Kind::none);  // asked again
  const Action a = press(view, Key::activate);
  REQUIRE(a.kind == Action::Kind::command);
  CHECK(a.command.name == "dashboard.disconnect");
  CHECK(a.command.args == Json::object({{"confirm", true}}));  // its confirmation, which the server requires (D173)
}

TEST_CASE("a flow (D278): the step its space publishes, Back, Skip, Next and Done, each pressed once until answered") {
  PageView view = loaded("demo", "demo.setup");
  CHECK(view.page() == "demo.setup");
  // Nothing published yet: the first step. Its only control is Next, focused; no tab and no Back is a focus stop.
  CHECK(view.focused() == "flow:next");
  CHECK(!up_to(view, "tab:welcome"));
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  std::string dump = list.dump();
  CHECK(dump.find("\"Welcome\"") != std::string::npos);  // the strip's names
  CHECK(dump.find("\"Ready\"") != std::string::npos);
  CHECK(dump.find("\"Next\"") != std::string::npos);
  REQUIRE(down_to(view, "flow:next"));
  Action a = press(view, Key::activate);
  REQUIRE(a.kind == Action::Kind::command);
  CHECK(a.command.name == "setup.step");
  CHECK(a.command.args == Json::object({{"step", Json("welcome")}, {"go", Json("next")}}));
  CHECK(press(view, Key::activate).kind == Action::Kind::none);  // one press until its answer
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  CHECK(list.dump().find("Working") != std::string::npos);
  view.accepted("flow:next");
  CHECK(press(view, Key::activate).kind == Action::Kind::command);  // answered: it takes presses again
  // The space moves it: the step it names, its first control focused, and Back now.
  view.set_topic("lantern.setup", Json::object({{"step", Json("flame")}, {"done", Json::array({Json("welcome")})}}));
  CHECK(view.focused() == "shortcut:lantern.colour");
  CHECK(down_to(view, "flow:next"));
  press(view, Key::up);
  CHECK(view.focused() == "flow:back");
  a = press(view, Key::activate);
  REQUIRE(a.kind == Action::Kind::command);
  CHECK(a.command.args == Json::object({{"step", Json("flame")}, {"go", Json("back")}}));
  view.refused("flow:back", "Not now: the lantern is busy.");
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  CHECK(list.dump().find("Not now: the lantern is busy.") != std::string::npos);  // above its buttons
  // An optional step offers Skip; what Next waits for, in the space's words, and Next takes no press.
  view.set_topic("lantern.setup", Json::object({{"step", Json("trim")}, {"blocked", Json("Trim the wick first.")}}));
  REQUIRE(down_to(view, "flow:next"));
  CHECK(press(view, Key::activate).kind == Action::Kind::none);
  press(view, Key::up);
  CHECK(view.focused() == "flow:skip");
  a = press(view, Key::activate);
  REQUIRE(a.kind == Action::Kind::command);
  CHECK(a.command.args == Json::object({{"step", Json("trim")}, {"go", Json("skip")}}));
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  CHECK(list.dump().find("Trim the wick first.") != std::string::npos);
  // Page Up and Down, Q and E do nothing on a flow: its step is its space's.
  press(view, Key::next_page);
  press(view, Key::next_tab);
  CHECK(view.page() == "demo.setup");
  // The last step: Done, by the flow's own label; answered, the flow's then.
  view.set_topic("lantern.setup", Json::object({{"step", Json("ready")}}));
  CHECK(view.focused() == "flow:done");
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  CHECK(list.dump().find("\"Light it\"") != std::string::npos);
  a = press(view, Key::activate);
  REQUIRE(a.kind == Action::Kind::command);
  CHECK(a.command.args == Json::object({{"step", Json("ready")}, {"go", Json("done")}}));
  view.accepted("flow:done");
  CHECK(view.page() == "demo.overview");
  // An unknown step shows the first; a narrow page names the step in words.
  REQUIRE(view.open("demo.setup"));
  view.set_topic("lantern.setup", Json::object({{"step", Json("dusk")}}));
  CHECK(view.focused() == "flow:next");
  view.layout(Viewport{440, 360, 1.0f}, test::fonts(), list);  // a page of 384 px beside the collapsed rail (D294)
  CHECK(list.dump().find("Step 1 of 4") != std::string::npos);
}

TEST_CASE("a flow asks to be shown; an action opens a page once its space answers (D278)") {
  PageView view = loaded("demo", "demo.overview");
  CHECK(view.flow_to_land().empty());
  view.set_topic("lantern.setup", Json::object({{"step", Json("welcome")}, {"start", Json(false)}}));
  CHECK(view.flow_to_land().empty());
  view.set_topic("lantern.setup", Json::object({{"step", Json("welcome")}, {"start", Json(true)}}));
  CHECK(view.flow_to_land() == "demo.setup");
  // Overview's Set up again: its command, then the flow, once answered on the page that sent it.
  REQUIRE(up_to(view, "action:setup"));
  Action a = press(view, Key::activate);
  REQUIRE(a.kind == Action::Kind::command);
  CHECK(a.command.name == "setup.restart");
  CHECK(view.page() == "demo.overview");
  view.accepted("action:setup");
  CHECK(view.page() == "demo.setup");
  // Refused: its words under the header, and nothing opens.
  REQUIRE(view.open("demo.overview"));
  REQUIRE(up_to(view, "action:setup"));
  press(view, Key::activate);
  view.refused("action:setup", "The lantern is lit already.");
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  CHECK(list.dump().find("The lantern is lit already.") != std::string::npos);
  view.accepted("action:setup");  // a stray answer after the refusal opens nothing
  CHECK(view.page() == "demo.overview");
  // Answered after the player has moved on: it stays where they are.
  REQUIRE(up_to(view, "action:setup"));
  press(view, Key::activate);
  REQUIRE(view.open("demo.behaviour"));
  view.accepted("action:setup");
  CHECK(view.page() == "demo.behaviour");
  // The flow is outside the rail: on it, the rail's focus goes to its category's row.
  REQUIRE(view.open("demo.setup"));
  press(view, Key::back);
  CHECK(view.focused() == "rail:lanterns");
}

TEST_CASE("a flow by a Related link, Done after a new step, an earlier answer, Live updates: the review's cases (D278)") {
  // A Related link opens the flow at the step its space publishes, the state watched on every page already.
  PageView view = loaded("demo", "demo.overview");
  view.set_topic("lantern.setup", Json::object({{"step", Json("flame")}, {"done", Json::array({Json("welcome")})}}));
  REQUIRE(down_to(view, "related:demo.setup"));
  press(view, Key::activate);
  CHECK(view.page() == "demo.setup");
  CHECK(view.focused() == "shortcut:lantern.colour");  // The flame's first control, not Welcome's Next
  // An answer to a press on an earlier step frees nothing on this one: the newest press still waits.
  view.set_topic("lantern.setup", Json::object({{"step", Json("welcome")}}));
  REQUIRE(down_to(view, "flow:next"));
  REQUIRE(press(view, Key::activate).kind == Action::Kind::command);  // from Welcome
  view.set_topic("lantern.setup", Json::object({{"step", Json("flame")}}));  // another view moved it meanwhile
  REQUIRE(down_to(view, "flow:next"));
  REQUIRE(press(view, Key::activate).kind == Action::Kind::command);  // from The flame
  view.accepted("flow:next");  // Welcome's answer
  CHECK(press(view, Key::activate).kind == Action::Kind::none);  // The flame's still waits
  view.accepted("flow:next");
  CHECK(press(view, Key::activate).kind == Action::Kind::command);
  view.accepted("flow:next");
  // Done, answered after the space has published another step (its flow started again): the flow's then all the same.
  view.set_topic("lantern.setup", Json::object({{"step", Json("ready")}}));
  REQUIRE(press(view, Key::activate).kind == Action::Kind::command);  // Done, focused on the last step
  view.set_topic("lantern.setup", Json::object({{"step", Json("welcome")}, {"start", Json(false)}}));
  view.accepted("flow:done");
  CHECK(view.page() == "demo.overview");
  // A header action's refusal stays with its page: Page Down leaves it there, and the latest alone is shown.
  REQUIRE(up_to(view, "action:setup"));
  press(view, Key::activate);
  view.refused("action:setup", "The lantern is lit already.");
  press(view, Key::next_page);
  CHECK(view.page() == "demo.behaviour");
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  CHECK(list.dump().find("The lantern is lit already.") == std::string::npos);
  // Live updates paused on a live page: a flow's state is applied, never held nor counted as new.
  PageView live = loaded("demo", "demo.overview");
  live.set_topic("lantern.setup", Json::object({{"step", Json("welcome")}, {"start", Json(false)}}));
  live.set_live_mode(PageView::LiveMode::paused);
  live.set_topic("lantern.setup", Json::object({{"step", Json("welcome")}, {"start", Json(true)}}));
  CHECK(live.held_new() == 0);
  CHECK(live.flow_to_land() == "demo.setup");
}

TEST_CASE("a locked setting does not change; a refusal returns focus with its reason") {
  PageView view = loaded("demo", "demo.festival");
  for (int i = 0; i < 40 && view.focused() != "setting:lantern.festival"; ++i) {
    press(view, Key::down);
  }
  REQUIRE(view.focused() == "setting:lantern.festival");
  const Json before = view.value("lantern.festival");
  CHECK(press(view, Key::right).kind == Action::Kind::none);
  CHECK(press(view, Key::activate).kind == Action::Kind::none);
  CHECK(view.value("lantern.festival") == before);
  press(view, Key::up);
  view.refused("lantern.festival", "Only in a later version.");
  CHECK(view.focused() == "setting:lantern.festival");
  DisplayList list;
  view.layout(Viewport{}, test::fonts(), list);
  CHECK(list.dump().find("rot          ") != std::string::npos);
}

TEST_CASE("Other devices: Pair a device is a section action, and each device's Forget asks first (G9)") {
  PageView view = loaded("graceui", "graceui.browser");
  for (int i = 0; i < 40 && view.focused() != "section-action:other-devices/pair"; ++i) {
    press(view, Key::down);
  }
  REQUIRE(view.focused() == "section-action:other-devices/pair");
  Action a = press(view, Key::activate);
  REQUIRE(a.kind == Action::Kind::command);
  CHECK(a.command.name == "dashboard.pair");
  CHECK(a.command.args == Json::object());
  press(view, Key::down);
  REQUIRE(view.focused() == "setting:dashboard.lan");
  a = press(view, Key::activate);
  REQUIRE(a.kind == Action::Kind::command);
  CHECK(a.command.args == Json::object({{"key", "dashboard.lan"}, {"value", true}}));
  // The device list, as the host publishes it: each row's Forget is destructive, so it asks first.
  view.set_topic("graceui.devices",
                 Json::parse(R"({"columns": [{"id": "name", "label": "Device"}, {"id": "paired", "label": "Paired"}],
                                 "rows": [{"id": "3f9a0c51d27e8b46", "name": "Hallway tablet", "paired": "2026-11-20"}]})"));
  for (int i = 0; i < 10 && view.focused().rfind("row:", 0) != 0; ++i) {
    press(view, Key::down);
  }
  REQUIRE(view.focused().rfind("row:", 0) == 0);
  CHECK(press(view, Key::activate).kind == Action::Kind::none);
  a = press(view, Key::activate);
  REQUIRE(a.kind == Action::Kind::command);
  CHECK(a.command.name == "dashboard.forget_device");
  CHECK(a.command.args["id"] == "3f9a0c51d27e8b46");
}

TEST_CASE("a sheet holds every key until Enter, Escape or its Close ends it, and answers sheet_closed (G9)") {
  PageView view = loaded("graceui", "graceui.browser");
  const std::string before = view.focused();
  view.show_sheet(PageView::Sheet{"Pair a device", "482 913", {"On the phone, open this address:", "Then the code."}});
  CHECK(view.sheet_open());
  // Nothing under it moves or sends.
  for (const Key key : {Key::down, Key::up, Key::left, Key::right, Key::next, Key::reset, Key::search}) {
    CHECK(press(view, key).kind == Action::Kind::none);
  }
  CHECK(view.typed(U'a').kind == Action::Kind::none);
  CHECK(view.focused() == before);
  CHECK(view.sheet_open());
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  const std::string dump = list.dump();
  CHECK(dump.find("\"482 913\"") != std::string::npos);
  CHECK(dump.find("\"Close\"") != std::string::npos);
  // A press away from its Close keeps it; Escape closes it.
  CHECK(view.pointer(Pointer{Pointer::Kind::press, 5, 5}).kind == Action::Kind::none);
  CHECK(view.sheet_open());
  CHECK(press(view, Key::back).kind == Action::Kind::sheet_closed);
  CHECK_FALSE(view.sheet_open());
  CHECK(view.focused() == before);
  // Enter closes it too, and so does a press on its Close (found by its words in the dump).
  view.show_sheet(PageView::Sheet{"Paired", "", {"Hallway tablet is paired."}});
  CHECK(press(view, Key::activate).kind == Action::Kind::sheet_closed);
  view.show_sheet(PageView::Sheet{"Pair a device", "123 456", {"Words."}});
  DisplayList again;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), again);
  float x = 0;
  float y = 0;
  std::istringstream lines(again.dump());
  for (std::string line; std::getline(lines, line);) {
    if (line.find("\"Close\"") != std::string::npos) {
      std::istringstream fields(line.substr(line.find_first_of("0123456789")));
      char comma = 0;
      fields >> x >> comma >> y;
    }
  }
  REQUIRE(x > 0);
  CHECK(view.pointer(Pointer{Pointer::Kind::press, x + 2, y + 2}).kind == Action::Kind::sheet_closed);
  CHECK_FALSE(view.sheet_open());
  // The host's own close answers nothing.
  view.show_sheet(PageView::Sheet{"Pair a device", "123 456", {}});
  view.close_sheet();
  CHECK_FALSE(view.sheet_open());
  CHECK(press(view, Key::down).kind != Action::Kind::sheet_closed);
}

TEST_CASE("Page Up and Page Down cross categories in rail order") {
  PageView view = loaded("demo", "demo.behaviour");
  Action a = press(view, Key::next_page);
  CHECK(a.page == "demo.keepers");
  press(view, Key::next_page);
  a = press(view, Key::next_page);
  CHECK(a.page == "demo.log");
  press(view, Key::previous_page);
  a = press(view, Key::previous_page);
  CHECK(a.page == "demo.keepers");
  press(view, Key::previous_page);
  press(view, Key::previous_page);
  CHECK(view.page() == "demo.overview");
  CHECK(press(view, Key::previous_page).kind == Action::Kind::none);
}

TEST_CASE("the demo space: tabs, the Advanced disclosure, every control") {
  PageView view = loaded("demo", "demo.behaviour");
  CHECK(view.focused() == "setting:lantern.enabled");
  press(view, Key::next_tab);
  CHECK(view.focused() == "tab:timing");
  press(view, Key::down);  // the tabs come first in the focus order, then the section's label
  CHECK(view.focused() == "tab:keeper");
  press(view, Key::down);
  CHECK(view.focused() == "section:rhythm");
  press(view, Key::down);
  CHECK(view.focused() == "setting:lantern.gap_s");
  Action a = press(view, Key::left);
  CHECK(a.command.args["value"].get<double>() == doctest::Approx(2.0));
  CHECK(view.format("lantern.gap_s", view.value("lantern.gap_s")) == "2.0 s");
  press(view, Key::down);
  a = press(view, Key::right, true);
  CHECK(a.command.args["value"] == 8);  // whole, and held to its maximum
  CHECK(a.command.args["value"].is_number_integer());
  press(view, Key::down);
  CHECK(view.focused() == "advanced:rhythm");
  press(view, Key::activate);
  press(view, Key::down);
  CHECK(view.focused() == "setting:lantern.night_only");
  press(view, Key::next_tab);
  press(view, Key::down);
  press(view, Key::down);
  press(view, Key::down);
  CHECK(view.focused() == "setting:lantern.trim_key");
  CHECK(press(view, Key::right).kind == Action::Kind::none);  // a key is edited in the browser until GraceUI's field
  PageView light = loaded("demo", "demo.behaviour");
  press(light, Key::down);
  press(light, Key::down);
  a = press(light, Key::left);  // a choice, backwards, wrapping
  CHECK(a.command.args["value"] == "blue");
  press(light, Key::down);
  a = press(light, Key::right);  // the tri-state: auto, then on
  CHECK(a.command.args["value"] == "on");
}

TEST_CASE("an inherit tri-state cycles on, off, inherit, and shows what it inherits (D163)") {
  PageView view = loaded("demo", "demo.behaviour");
  while (view.focused() != "setting:lantern.shield") {
    press(view, Key::down);
  }
  CHECK(view.format("lantern.shield", view.value("lantern.shield")) == "Inherit");
  view.set_inherited({{"lantern.shield", true, "The lighthouse", std::string("demo.overview")}});
  DisplayList list;
  view.layout(Viewport{}, test::fonts(), list);
  CHECK(list.dump().find("\"On, from The lighthouse\"") != std::string::npos);
  Action a = press(view, Key::right);
  CHECK(a.command.args["value"] == "on");
  a = press(view, Key::right);
  CHECK(a.command.args["value"] == "off");
  a = press(view, Key::right);
  CHECK(a.command.args["value"] == "inherit");
  a = press(view, Key::reset);
  CHECK(a.command.name == "settings.reset");
}

TEST_CASE("a section that starts collapsed opens with Enter") {
  PageView view = loaded("demo", "demo.log");
  while (view.focused() != "section:journal") {
    press(view, Key::down);
  }
  press(view, Key::activate);
  press(view, Key::activate);
  CHECK(view.focused() == "section:journal");
}

TEST_CASE("a shortcut opens its setting's home with the row focused") {
  PageView view = loaded("demo", "demo.overview");
  while (view.focused() != "shortcut:lantern.brightness") {
    press(view, Key::down);
  }
  const Action a = press(view, Key::activate);
  CHECK(a.page == "demo.behaviour");
  CHECK(view.focused() == "setting:lantern.brightness");
}

TEST_CASE("search finds settings by label, synonym and key") {
  PageView view = loaded("graceui", "graceui.menu");
  auto hits = view.search("contrast");
  REQUIRE(hits.size() == 1);
  CHECK(hits[0].key == "ui.menu.theme");
  CHECK(hits[0].page == "graceui.menu");
  const auto strong = [&](std::string_view query) {
    const auto found = view.search(query);
    return std::count_if(found.begin(), found.end(), [](const auto& h) { return h.rank == 2 || h.rank == 4; });
  };
  CHECK(strong("PORT") == 1);
  CHECK(strong("dashboard.") == 3);
  CHECK(view.search("").empty());
  CHECK(view.search("  ").empty());
}

TEST_CASE("search finds pages in game: by name before any setting, by description last; opening one goes to it (D388)") {
  PageView view = loaded("demo", "demo.overview");
  auto hits = view.search(" keepers ");
  REQUIRE_FALSE(hits.empty());
  CHECK(hits[0].page == "demo.keepers");
  CHECK(hits[0].key.empty());
  CHECK(hits[0].where == "Lanterns");
  view.typed(U'/');
  for (const char c : std::string_view("keepers")) {
    view.typed(static_cast<unsigned char>(c));
  }
  DisplayList list;
  view.layout(Viewport{}, test::fonts(), list);
  CHECK(list.dump().find("\"Keepers\"") != std::string::npos);
  const Action opened = view.edit(PageView::EditInput{PageView::EditKey::enter});
  CHECK(opened.kind == Action::Kind::opened_page);
  CHECK(view.page() == "demo.keepers");
  CHECK(view.scope() == Scope::page);
  // Another space's page: the host is asked to switch to it, with no row to reveal.
  PageView own = loaded("graceui", "graceui.menu");
  own.set_search_others({{"demo", "The demo space", &view}});
  own.typed(U'/');
  for (const char c : std::string_view("keepers")) {
    own.typed(static_cast<unsigned char>(c));
  }
  own.layout(Viewport{}, test::fonts(), list);
  CHECK(list.dump().find("\"The demo space › Lanterns\"") != std::string::npos);
  const Action there = own.edit(PageView::EditInput{PageView::EditKey::enter});
  REQUIRE(there.kind == Action::Kind::switch_space);
  CHECK(there.page == "demo.keepers");
  CHECK(there.key.empty());
  // A page of a later increment is not found, by its name or its settings.
  PageView early = loaded("graceui", "graceui.menu");
  early.set_increment("0.1");
  for (const auto& h : early.search("a")) {
    CHECK(early.open(h.page));
  }
}

namespace {

// The demo's published topics, as its fixtures give them.
Json demo_topics() {
  std::ifstream topics(std::string(GRACE_FIXTURES) + "/demo/topics.json");
  return Json::parse(topics);
}

}  // namespace

TEST_CASE("what search finds and in which order, the golden the browser view's search is held to (D388)") {
  std::string out;
  for (const char* space : {"graceui", "demo"}) {
    PageView view = loaded(space, std::string_view(space) == "demo" ? "demo.overview" : "graceui.menu");
    view.set_increment("9.0");
    if (const std::string* topic = view.finds_topic(); topic != nullptr) {
      view.set_finds(demo_topics().at(*topic));  // the space's own things (D508)
    }
    for (const char* query : {"light", "gap", "key", "shield", "port", "lantern.", "wick", "menu", "Size", "keepers", "log",
                              "season", " the ", "glimmer", "zzz", "K\xC3\x89Y", "gl\xC3\xAEmmer", "harbour", "ivo", "toll",
                              "mabel", "north", "crane old", "lamp the  wall", "toll wren", "croft mother", "theme menu",
                              "lantern nowhere"}) {
      out += std::string(space) + " \"" + query + "\":";
      for (const auto& h : view.search(query)) {
        out += " " + std::to_string(h.rank) + ":" +
               (!h.thing.empty() ? "thing:" + h.thing : h.key.empty() ? "page:" + h.page : h.key);
      }
      out += "\n";
    }
  }
  golden("search.txt", out);
}

TEST_CASE("every page's rows in their focus order, the golden the web view's parity test reads (§9.3)") {
  // For each page of both built-in spaces, and each of its tabs: the settings and shortcut rows in the order grace-view
  // focuses them, every section open and every Advanced disclosure open, walked with the keys a player presses. The
  // web view's tests (web/tests) compare their own order, and their DOM's, with this file.
  std::string out = "# Generated by grace_view_tests (view_tests.cpp) from grace-view's focus order: do not edit.\n";
  std::ifstream topics(std::string(GRACE_FIXTURES) + "/demo/topics.json");
  const Json published = Json::parse(topics);
  for (const char* id : {"graceui", "demo"}) {
    const auto pages = test::decoded<grace::protocol::SpacePages>(test::space(id).pages);
    for (const grace::protocol::Page& page : pages.pages) {
      if (page.browser_only.value_or(false)) {
        continue;  // in the browser alone (D258): the web view's test leaves it out too
      }
      const std::size_t tabs = page.tabs ? page.tabs->size() : 1;
      for (std::size_t t = 0; t < tabs; ++t) {
        PageView view = loaded(id, page.id);
        if (page.flow && page.tabs) {
          // A flow's step is its space's to choose (D278): published, as the space would.
          view.set_topic(page.flow->topic, Json::object({{"step", Json((*page.tabs)[t].id)}}));
        } else {
          for (std::size_t i = 0; i < t; ++i) {
            press(view, Key::next_tab);
          }
        }
        const auto& sections = page.tabs ? (*page.tabs)[t].sections : page.sections.value();
        for (const auto& section : sections) {
          if (section.shown_with && published.contains(section.shown_with->topic)) {
            view.set_topic(section.shown_with->topic, published[section.shown_with->topic]);  // it is there (D443)
          }
        }
        for (int i = 0; i < 400; ++i) {
          press(view, Key::up);  // to the first element of the page's focus order
        }
        out += std::string(id) + " " + page.id + (page.tabs ? "#" + (*page.tabs)[t].id : std::string()) + ":";
        std::string last;
        for (int guard = 0; guard < 400; ++guard) {
          const std::string f = view.focused();
          if (f == last) {
            break;  // ↓ at the end of the order stays
          }
          last = f;
          if (f.rfind("section:", 0) == 0) {
            for (const auto& section : sections) {
              if ("section:" + section.id == f && section.collapsed.value_or(false)) {
                press(view, Key::activate);  // opens a section that starts collapsed
              }
            }
          } else if (f.rfind("advanced:", 0) == 0) {
            press(view, Key::activate);  // opens the disclosure
          } else if (f.rfind("setting:", 0) == 0 || f.rfind("shortcut:", 0) == 0) {
            out += " " + f;
          }
          press(view, Key::down);
        }
        out += "\n";
      }
    }
  }
  golden("rows-order.txt", out);
}

namespace {

// Whether the last layout drew a text starting with `label` in the element's place: on its row's line or just above
// it (a prose field's label stands over its well), from a little left of it (a filter's label stands before its box)
// to its right edge.
bool drew_label(const DisplayList& list, const PageView::Bounds& at, std::string_view label) {
  const Rect& row = at.row;
  for (const Item& item : list.items) {
    if (item.shape != Shape::text) {
      continue;
    }
    const std::string_view words = std::string_view(list.text).substr(item.text_first, item.text_size);
    const bool level = item.rect.y < row.y + row.h && item.rect.y + item.rect.h > row.y - 40;
    const bool beside = item.rect.x >= row.x - 400 && item.rect.x < row.x + row.w;
    if (level && beside && words.substr(0, label.size()) == label) {
      return true;
    }
  }
  return false;
}

Json read_json(const std::string& path) {
  std::ifstream file(path);
  REQUIRE_MESSAGE(file, path);
  std::stringstream text;
  text << file.rdbuf();
  return Json::parse(text.str());
}

}  // namespace

namespace {

// The structure dump over both built-in spaces, every page present, with what each published or nothing (D333, D336):
// at each stop of the walk, each label shown is checked against the words the layout drew in its element's place.
std::string structure_of_both(bool published) {
  std::string out;
  DisplayList list;
  const auto numbers = test::decoded<grace::protocol::SettingsDescription>(test::space("demo").settings).settings;
  const auto labels_drawn = [&](PageView& view, const std::vector<PageView::Element>& elements,
                                 std::string_view where) {
    view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
    for (const PageView::Element& e : elements) {
      std::string name = e.name;
      if (name.rfind("rail:category:", 0) == 0 || name.rfind("rail:page:", 0) == 0) {
        name = "rail:" + name.substr(name.find(':', 5) + 1);  // focused()'s name for a rail entry
      }
      const bool frame_element = name.rfind("rail:", 0) == 0 || name.rfind("top:", 0) == 0 || name == "search";
      const bool arrow = name.size() > 4 && name.compare(name.size() - 4, 4, "/dir") == 0;  // a sort's, drawn
      // A map's legend and timeline are drawn over its land, which these tests have none of: the browser's check sees
      // them.
      const bool over_land = name.rfind("map-", 0) == 0;
      if (e.label.empty() || arrow || over_land || (name != view.focused() && !frame_element)) {
        continue;  // a page's stop is checked while it has focus, which keeps it in view
      }
      // A control named by its row ("Dismiss: Ada Marsh") draws its words, its row's name or its value in its place,
      // and a list's item ("Sayings, item 2") its text (D336).
      const PageView::Bounds at = view.bounds_of(name);
      const std::size_t colon = e.label.find(": ");
      const bool by_row = colon != std::string::npos && (drew_label(list, at, e.label.substr(0, colon)) ||
                                                         drew_label(list, at, e.label.substr(colon + 2)));
      const bool named = colon != std::string::npos || e.label.find(", item ") != std::string::npos;
      PageView::Bounds line = at;  // its row's whole line: a row secret's status is in its cell, its Set button apart
      line.row.w += line.row.x;
      line.row.x = 0;
      const bool by_value = named && !e.value.empty() && drew_label(list, line, e.value);
      // A number on its switch's row, or a picker on another's, draws its own words for there (D425, D444).
      const bool beside = std::any_of(numbers.begin(), numbers.end(), [&](const grace::protocol::Setting& one) {
        return one.with && (name == "setting:" + one.key || name == "shortcut:" + one.key) &&
               drew_label(list, at, one.with->label);
      });
      CHECK_MESSAGE((drew_label(list, at, e.label) || by_row || by_value || beside), where, ": ", e.name, " draws no \"",
                    e.label, "\"");
    }
  };
  const PageView demo = loaded("demo", "demo.overview");
  for (const char* id : {"graceui", "demo"}) {
    const auto& s = test::space(id);
    const PageView* beside = std::string_view(id) == "demo" ? nullptr : &demo;  // both together, as each view shows them
    StructureData data;
    if (published) {
      data.topics = read_json(std::string(GRACE_FIXTURES) + "/" + id + "/topics.json");
      if (std::string_view(id) == "demo") {
        const Json paged = read_json(std::string(GRACE_FIXTURES) + "/demo/paged.json");
        for (const auto& [topic, body] : paged["members"].items()) {
          data.topics[topic] = body;  // the members its paged lightings name (D254), as the browser's fixtures add them
        }
        data.paged = paged["commands"];
      }
    }
    std::string dump;
    std::string why;
    REQUIRE_MESSAGE(structure_dump(test::decoded<grace::protocol::SpacePages>(s.pages),
                                   test::decoded<grace::protocol::SettingsDescription>(s.settings), "", dump, why,
                                   labels_drawn, published ? &data : nullptr, beside),
                    why);
    out += dump;
  }
  return out;
}

}  // namespace

TEST_CASE("every page's structure and the frame, the golden both views match (§9.3, U6, D333)") {
  // structure_dump (structure.h) over both built-in spaces, every page present, nothing published: the browser view's
  // DOM test writes the same lines from its own elements (web/tests/dom).
  golden("structure.txt",
         "# Generated by grace_view_tests (view_tests.cpp) from grace-view's structure_dump(): do not edit.\n"
         "# A page (and tab or step) a block, nothing published: name, label, value and state, tab-separated "
         "(D333).\n" +
             structure_of_both(false));
}

TEST_CASE("every page's structure with what its space published, the golden both views match (§9.3, U6, D336)") {
  // The same over each space's fixture topics (fixtures/<id>/topics.json) and the demo's paged rows
  // (fixtures/demo/paged.json), each page command answered a page at a time as the browser's fixture transport answers
  // it: tables' rows, their switches, secrets, actions and drawers, master lists, editors, documents' links, reports'
  // parts and buttons, and maps' legends, as both views show them.
  golden("structure-published.txt",
         "# Generated by grace_view_tests (view_tests.cpp) from grace-view's structure_dump(): do not edit.\n"
         "# A page (and tab or step) a block, with the fixtures' topics and pages published: name, label, value and "
         "state, tab-separated (D336).\n" +
             structure_of_both(true));
}

TEST_CASE("every setting's value as grace-view writes it, and each press's command, for the web view's parity (§9.3)") {
  // One line a setting of both built-in spaces, tab-separated: its default as formatted, then for → ← Shift+→ Shift+←
  // from the default the command's args and the new value as formatted ("none" when the press sends nothing), and
  // for a secret how it writes set and not set. The web view's tests reproduce every field (web/tests).
  std::string out = "# Generated by grace_view_tests (view_tests.cpp) from grace-view's format and change: do not edit.\n";
  for (const char* id : {"graceui", "demo"}) {
    const auto pages = test::decoded<grace::protocol::SpacePages>(test::space(id).pages);
    const auto settings = test::decoded<grace::protocol::SettingsDescription>(test::space(id).settings);
    for (const grace::protocol::Setting& s : settings.settings) {
      const grace::protocol::Page* home = nullptr;
      for (const auto& page : pages.pages) {
        if (page.id == s.home) {
          home = &page;
        }
      }
      REQUIRE(home != nullptr);
      // The tab that holds the key, and whether it sits behind Advanced.
      std::size_t tab = 0;
      const auto holds = [&](const std::vector<grace::protocol::PageSection>& sections) {
        for (const auto& section : sections) {
          for (const auto* blocks : {&section.blocks, section.advanced ? &*section.advanced : nullptr}) {
            for (const auto& block : blocks ? *blocks : std::vector<grace::protocol::PageBlock>{}) {
              for (const std::string& key : block.keys.value_or(std::vector<std::string>{})) {
                if (key == s.key && block.kind == grace::protocol::BlockKind::settings) {
                  return true;
                }
              }
            }
          }
        }
        return false;
      };
      for (std::size_t t = 0; home->tabs && t < home->tabs->size(); ++t) {
        if (holds((*home->tabs)[t].sections)) {
          tab = t;
        }
      }
      const auto& sections = home->tabs ? (*home->tabs)[tab].sections : home->sections.value();
      const auto focus = [&](PageView& view) {
        for (std::size_t i = 0; i < tab; ++i) {
          press(view, Key::next_tab);
        }
        for (int i = 0; i < 400; ++i) {
          press(view, Key::up);
        }
        for (int guard = 0; guard < 400 && view.focused() != "setting:" + s.key; ++guard) {
          const std::string f = view.focused();
          bool open = f.rfind("advanced:", 0) == 0;
          for (const auto& section : sections) {
            open = open || (f == "section:" + section.id && section.collapsed.value_or(false));
          }
          if (open) {
            press(view, Key::activate);
          }
          press(view, Key::down);
        }
        REQUIRE(view.focused() == "setting:" + s.key);
      };
      const PageView view = loaded(id, home->id);
      out += std::string(id) + "\t" + s.key + "\tdefault=" + view.format(s.key, s.default_);
      for (const auto& [name, key, shift] : {std::tuple{"right", Key::right, false}, std::tuple{"left", Key::left, false},
                                             std::tuple{"shift_right", Key::right, true},
                                             std::tuple{"shift_left", Key::left, true}}) {
        PageView fresh = loaded(id, home->id);
        focus(fresh);
        const Action a = press(fresh, key, shift);
        if (a.kind != Action::Kind::command) {
          out += std::string("\t") + name + "=none";
          continue;
        }
        CHECK(a.command.name == "settings.set");
        out += std::string("\t") + name + "=" + a.command.args.dump() + "|" + fresh.format(s.key, fresh.value(s.key));
      }
      if (s.type == grace::protocol::SettingType::secret) {
        out += "\tset=" + view.format(s.key, Json("set")) + "\tunset=" + view.format(s.key, Json(""));
      }
      out += "\n";
    }
  }
  golden("formats.txt", out);
}

TEST_CASE("the Menu page's layout, as its structure dump says (§9.3)") {
  PageView view = loaded("graceui", "graceui.menu");
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);  // at 1080 lines, ui.scale's default
  golden("menu-1920x1080.txt", list.dump());
  DisplayList large;
  view.layout(Viewport{1280, 800, 1.5f}, test::fonts(), large);
  golden("menu-1280x800-150.txt", large.dump());
  // A value changed from its default gains the lozenge, and nothing else moves (the theme itself is the palette the
  // host draws with: the items name their colours by role, grace-draw's tests).
  view.set_values(Json::object({{"ui.menu.theme", "clear"}}));
  DisplayList again;
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), again);
  CHECK(again.items.size() == list.items.size() + 1);
  // Every item lies within the display, and the page's within its clip.
  for (const Item& item : list.items) {
    CHECK(item.rect.x >= 0);
    CHECK(item.rect.right() <= 1920.5f);
    CHECK(item.clip < list.clips.size());
  }
}

TEST_CASE("the demo's Behaviour page, every control drawn; focus scrolled into view") {
  PageView view = loaded("demo", "demo.behaviour");
  view.set_values(Json::object({{"lantern.oil_token", "set"}}));
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  golden("demo-behaviour-1920x1080.txt", list.dump());
  // A short display: the focused row stays within the page's clip.
  PageView log = loaded("demo", "demo.log");
  for (int i = 0; i < 6; ++i) {
    press(log, Key::down);
  }
  DisplayList shortened;
  log.layout(Viewport{1280, 420, 1.0f}, test::fonts(), shortened);
  const Rect& page = shortened.clips[1];
  bool ring_in_view = false;
  for (const Item& item : shortened.items) {
    if (item.shape == Shape::stroke && item.colour == grace::tokens::Colour::gold_hi) {
      ring_in_view = item.rect.y >= page.y - 3 && item.rect.bottom() <= page.bottom() + 3;
    }
  }
  CHECK(ring_in_view);
}

TEST_CASE("a content space's rail with GraceUI's at its foot: the link answers switch_space (D79, D171)") {
  PageView view = loaded("demo", "demo.overview");
  RailContext context;
  context.foot.push_back(RailLink{"GraceUI", "graceui", "graceui.menu", true});
  view.set_rail(context);
  press(view, Key::back);
  CHECK(view.scope() == Scope::rail);
  while (view.focused() != "rail:graceui/graceui.menu") {
    const std::string before = view.focused();
    press(view, Key::down);
    REQUIRE(view.focused() != before);
  }
  const Action a = press(view, Key::activate);
  CHECK(a.kind == Action::Kind::switch_space);
  CHECK(a.space == "graceui");
  CHECK(a.page == "graceui.menu");
  // Pinned to the rail's bottom, under a rule.
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  const std::string dump = list.dump();
  CHECK(dump.find("\"Demo space\"") != std::string::npos);
  bool foot_low = false;
  for (const Item& item : list.items) {
    foot_low = foot_low || (item.shape == Shape::text && item.rect.y > 900 && item.rect.x < 240);
  }
  CHECK(foot_low);
}

TEST_CASE("a space's foot: its categories pinned to the rail's bottom under a rule, last in the rail's order (D248)") {
  // The demo's Records is at its foot; Lanterns is not.
  const auto text_at = [](const DisplayList& l, std::string_view words) -> const Item* {
    for (const Item& item : l.items) {
      if (item.shape == Shape::text && item.rect.x < 300 &&
          std::string_view(l.text).substr(item.text_first, item.text_size) == words) {
        return &item;
      }
    }
    return nullptr;
  };
  PageView view = loaded("demo", "demo.overview");
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  const Item* lanterns = text_at(list, "Lanterns");
  const Item* records = text_at(list, "Records");
  REQUIRE(lanterns != nullptr);
  REQUIRE(records != nullptr);
  CHECK(lanterns->rect.y < 200);
  CHECK(records->rect.y > 1000);  // at the bottom of a 1080 rail, its padding below
  // A rule just above it.
  bool rule = false;
  for (const Item& item : list.items) {
    rule = rule || (item.shape == Shape::line && item.rect.x < 300 && item.rect.y <= records->rect.y &&
                    records->rect.y - item.rect.y < 40);
  }
  CHECK(rule);
  // In the rail's order it comes after Lanterns' pages.
  press(view, Key::back);
  std::vector<std::string> order;
  for (int i = 0; i < 12 && (order.empty() || order.back() != view.focused()); ++i) {
    order.push_back(view.focused());
    press(view, Key::down);
  }
  const auto at = [&](const std::string& id) { return std::find(order.begin(), order.end(), id) - order.begin(); };
  CHECK(at("rail:demo.keepers") < at("rail:records"));
  CHECK(at("rail:records") < static_cast<std::ptrdiff_t>(order.size()));
  // Open, its pages listed under it, the whole foot still pinned to the bottom.
  REQUIRE(view.open("demo.log"));
  DisplayList open;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), open);
  const Item* records_open = text_at(open, "Records");
  const Item* lamps = text_at(open, "Lamps");
  const Item* handbook = text_at(open, "Handbook");
  const Item* isle = text_at(open, "The isle");
  const Item* year = text_at(open, "The year");
  REQUIRE(records_open != nullptr);
  REQUIRE(lamps != nullptr);
  REQUIRE(handbook != nullptr);
  REQUIRE(isle != nullptr);
  REQUIRE(year != nullptr);
  CHECK(records_open->rect.y < records->rect.y);
  CHECK(lamps->rect.y < handbook->rect.y);
  CHECK(handbook->rect.y < isle->rect.y);
  CHECK(isle->rect.y < year->rect.y);
  CHECK(year->rect.y > 1000);  // its last page at the bottom
  // Registration refuses a foot before a category that is not of it.
  auto pages = test::decoded<grace::protocol::SpacePages>(test::space("demo").pages);
  std::reverse(pages.categories.begin(), pages.categories.end());
  PageView refused;
  std::string why;
  CHECK_FALSE(refused.load(pages, test::decoded<grace::protocol::SettingsDescription>(test::space("demo").settings), why));
  CHECK(why.find("follows records, at the rail's foot") != std::string::npos);
}

TEST_CASE("GraceUI's space open under a content space: the content space's foot at GraceUI's foot (D248)") {
  PageView view = loaded("graceui", "graceui.menu");
  RailContext context;
  context.title = "Demo space";
  context.head.push_back(RailLink{"Lanterns", "demo", "demo.overview", true});
  context.foot.push_back(RailLink{"Records", "demo", "demo.log", true, true});
  view.set_rail(context);
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  float lanterns = -1, records = -1;
  for (const Item& item : list.items) {
    const std::string_view words = std::string_view(list.text).substr(item.text_first, item.text_size);
    if (item.shape == Shape::text && item.rect.x < 300) {
      lanterns = words == "Lanterns" ? item.rect.y : lanterns;
      records = words == "Records" ? item.rect.y : records;
    }
  }
  CHECK(lanterns > 0);
  CHECK(lanterns < 300);
  CHECK(records > 1000);
}

TEST_CASE("GraceUI's space open under a content space: its categories first, the content space's wordmark") {
  PageView view = loaded("graceui", "graceui.menu");
  RailContext context;
  context.title = "Demo space";
  context.head.push_back(RailLink{"Lanterns", "demo", "demo.overview", true});
  context.head.push_back(RailLink{"Records", "demo", "demo.log", true});
  view.set_rail(context);
  press(view, Key::back);
  CHECK(view.focused() == "rail:graceui.menu");  // focus where the open page is
  press(view, Key::up);
  press(view, Key::up);
  CHECK(view.focused() == "rail:demo/demo.log");
  const Action a = press(view, Key::activate);
  CHECK(a.kind == Action::Kind::switch_space);
  CHECK(a.space == "demo");
  CHECK(a.page == "demo.log");
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  CHECK(list.dump().find("\"Demo space\"") != std::string::npos);
  CHECK(list.dump().find("\"Records\"") != std::string::npos);
}

TEST_CASE("from two content spaces, a switcher heads the rail: ← and → open the previous and the next") {
  PageView view = loaded("demo", "demo.overview");
  RailContext context;
  context.switcher = "Demo space, 1 of 2";
  context.previous = RailLink{"Other", "other", "other.home", true};
  context.next = RailLink{"Other", "other", "other.home", true};
  view.set_rail(context);
  press(view, Key::back);
  while (view.focused() != "rail:switcher") {
    press(view, Key::up);
  }
  Action a = press(view, Key::left);
  CHECK(a.kind == Action::Kind::switch_space);
  CHECK(a.space == "other");
  a = press(view, Key::right);
  CHECK(a.kind == Action::Kind::switch_space);
  CHECK(view.scope() == Scope::rail);  // → on the switcher opens the next space, rather than entering the page
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  CHECK(list.dump().find("Demo space, 1 of 2") != std::string::npos);
}

TEST_CASE("a space opened from another's rail keeps focus on the rail: the switcher, or the page's entry (D171)") {
  PageView view = loaded("demo", "demo.overview");
  RailContext context;
  context.switcher = "Demo space, 2 of 2";
  context.previous = RailLink{"Other", "other", "other.home", true};
  context.next = RailLink{"Other", "other", "other.home", true};
  view.set_rail(context);
  CHECK(view.scope() == Scope::page);
  view.focus_rail(true);
  CHECK(view.scope() == Scope::rail);
  CHECK(view.focused() == "rail:switcher");
  view.focus_rail(false);
  CHECK(view.focused() == "rail:demo.overview");
  press(view, Key::up);
  press(view, Key::up);
  CHECK(view.focused() == "rail:switcher");
}

TEST_CASE("a refused change shows the space's own value again, or the default (D171)") {
  PageView view = loaded("demo", "demo.behaviour");
  view.set_values(Json{{"lantern.brightness", 0.5}});
  view.restore("lantern.brightness", Json(0.5));
  CHECK(view.value("lantern.brightness") == Json(0.5));
  view.set_values(Json{{"lantern.brightness", 0.55}});
  view.refused("lantern.brightness", "Not now: the keeper is trimming the wick.");
  view.restore("lantern.brightness", Json());
  CHECK(view.value("lantern.brightness") == Json(0.8));
  CHECK(view.focused() == "setting:lantern.brightness");
}

TEST_CASE("a page of a later increment is absent: rail, Page Down, search, related links and open (§4.2.2, D173)") {
  // No page of GraceUI's own is a later one since D472: Compatibility stands for one here.
  const auto& own = test::space("graceui");
  grace::protocol::SpacePages pages = test::decoded<grace::protocol::SpacePages>(own.pages);
  for (grace::protocol::Page& page : pages.pages) {
    if (page.id == "graceui.compatibility") {
      page.increment = "0.6";
    }
  }
  PageView view;
  std::string why;
  REQUIRE(view.load(pages, test::decoded<grace::protocol::SettingsDescription>(own.settings), why));
  REQUIRE(view.open("graceui.menu"));
  view.set_increment("0.2");
  CHECK(view.present("graceui.hotkeys"));  // 0.2 since D206 (every hotkey listed)
  CHECK(view.present("graceui.browser"));  // 0.2
  CHECK(view.present("graceui.mods"));     // 0.2 since D181 (G32's switches)
  CHECK_FALSE(view.present("graceui.compatibility"));  // 0.6
  CHECK_FALSE(view.open("graceui.compatibility"));
  CHECK_FALSE(view.search("menu key").empty());  // hotkeys.menu lives on Hotkeys
  // Page Down from Menu: Hotkeys, Browser view, Installed mods, then Log (0.2, D328) past Compatibility, and About.
  press(view, Key::next_page);
  CHECK(view.page() == "graceui.hotkeys");
  press(view, Key::next_page);
  CHECK(view.page() == "graceui.browser");
  press(view, Key::next_page);
  CHECK(view.page() == "graceui.mods");
  press(view, Key::next_page);
  CHECK(view.page() == "graceui.log");
  press(view, Key::next_page);
  CHECK(view.page() == "graceui.about");
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  const std::string dump = list.dump();
  CHECK(dump.find("Compatibility") == std::string::npos);  // neither on the rail nor among About's related pages
  view.set_increment("0.6");
  CHECK(view.open("graceui.compatibility"));
  view.set_increment("");
  CHECK(view.present("graceui.compatibility"));
}

TEST_CASE("a table in game (D181): its rows, a switch a row by its key, turned to the column's command") {
  PageView view = loaded("graceui", "graceui.mods");
  view.set_increment("0.2");
  const Json switch_column = {{"id", "notices"},
                              {"label", "Notices"},
                              {"switch", {{"command", "mods.notices"}, {"key", "id"}, {"on", "Shown"}, {"off", "Quiet"}}}};
  const Json mods = {{"columns", Json::array({{{"id", "mod"}, {"label", "Mod"}},
                                              {{"id", "version"}, {"label", "Version"}, {"numeric", true}},
                                              {{"id", "uses"}, {"label", "Uses"}},
                                              switch_column})},
                     {"rows", Json::array({{{"id", "demo"}, {"mod", "Demo space"}, {"version", "1.0.0"},
                                            {"uses", "Pages, notices"}, {"notices", "Shown"}},
                                           {{"id", "quiet-camp"}, {"mod", "Quiet Camp"}, {"version", "2.1.0"},
                                            {"uses", "Notices"}, {"notices", "Quiet"}}})}};
  // Without its body the table holds nothing yet (invariant 2), and no row takes focus.
  DisplayList before;
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), before);
  CHECK(before.dump().find("Nothing to show.") != std::string::npos);
  CHECK(view.focused().rfind("cell:", 0) != 0);

  view.set_topic("graceui.mods", mods);
  view.set_topic("graceui.notices",
                 Json{{"columns", Json::array({{{"id", "mod"}, {"label", "Mod"}}, {{"id", "text"}, {"label", "Notice"}}})},
                      {"rows", Json::array({{{"mod", "Quiet Camp"}, {"text", "Firewood is running low."}}})}});
  view.open("graceui.mods");
  CHECK(view.focused() == "cell:graceui.mods/demo");
  Action a = press(view, Key::activate);
  REQUIRE(a.kind == Action::Kind::command);
  CHECK(a.command.name == "mods.notices");
  CHECK(a.command.args == Json::object({{"id", "demo"}, {"on", false}}));
  press(view, Key::down);
  CHECK(view.focused() == "cell:graceui.mods/quiet-camp");
  a = press(view, Key::right);
  CHECK(a.command.args == Json::object({{"id", "quiet-camp"}, {"on", true}}));
  // A newer body with the rows in another order: focus stays on the same mod's switch; a read-only table takes none.
  Json reordered = mods;
  std::swap(reordered["rows"][0], reordered["rows"][1]);
  view.set_topic("graceui.mods", reordered);
  CHECK(view.focused() == "cell:graceui.mods/quiet-camp");
  press(view, Key::down);
  CHECK(view.focused() == "cell:graceui.mods/demo");
  press(view, Key::down);
  CHECK(view.focused().rfind("cell:graceui.notices", 0) != 0);

  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
  golden("mods-1920x1080.txt", list.dump());
  const std::string dump = list.dump();
  CHECK(dump.find("Quiet Camp") != std::string::npos);
  CHECK(dump.find("\"2.1.0\"") != std::string::npos);  // its cells in their columns' slots (D260)
  CHECK(dump.find("\"Notices\"") != std::string::npos);
  CHECK(dump.find("Firewood is running low.") != std::string::npos);
  CHECK(dump.find("Shown in the browser view.") == std::string::npos);
  // An empty table says so.
  view.set_topic("graceui.notices", Json{{"columns", Json::array()}, {"rows", Json::array()}});
  DisplayList empty;
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), empty);
  CHECK(empty.dump().find("Nothing to show.") != std::string::npos);
  // A refused switch: the space's reason under its row, focus on it; a new body of the table takes the line away.
  view.refused("graceui.mods/quiet-camp", "That mod is not connected now.");
  CHECK(view.focused() == "cell:graceui.mods/quiet-camp");
  DisplayList refused;
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), refused);
  CHECK(refused.dump().find("That mod is not connected now.") != std::string::npos);
  view.set_topic("graceui.mods", mods);
  DisplayList answered;
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), answered);
  CHECK(answered.dump().find("That mod is not connected now.") == std::string::npos);
}

namespace {

// The middle of a rectangle, and a point a fraction of the way across it.
Pointer at(Pointer::Kind kind, const Rect& r, float across = 0.5f) {
  return Pointer{kind, r.x + r.w * across, r.y + r.h / 2, 0};
}

}  // namespace

TEST_CASE("the mouse (§5.5): a press focuses and acts on what it is on, a slider follows a held button") {
  PageView view = loaded("demo", "demo.behaviour");
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
  const std::string before = list.dump();

  // A switch: a press on its control turns it; a press on its label only focuses the row.
  const PageView::Bounds lit = view.bounds_of("setting:lantern.enabled");
  REQUIRE(lit.control.w > 0);
  Action a = view.pointer(at(Pointer::Kind::press, lit.row, 0.05f));
  CHECK(a.kind == Action::Kind::none);
  CHECK(view.focused() == "setting:lantern.enabled");
  a = view.pointer(at(Pointer::Kind::press, lit.control));
  REQUIRE(a.kind == Action::Kind::command);
  CHECK(a.command.args == Json::object({{"key", "lantern.enabled"}, {"value", false}}));

  // A slider: the value under the pointer, snapped to its step; moves while held follow, and the release ends that.
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
  const PageView::Bounds bright = view.bounds_of("setting:lantern.brightness");
  REQUIRE(bright.control.w > 0);
  a = view.pointer(at(Pointer::Kind::press, bright.control, 0.02f));
  REQUIRE(a.kind == Action::Kind::command);
  CHECK(view.focused() == "setting:lantern.brightness");
  CHECK(a.command.args["value"].get<double>() == doctest::Approx(0.0));
  a = view.pointer(at(Pointer::Kind::move, bright.control, 0.9f));
  REQUIRE(a.kind == Action::Kind::command);
  const double high = a.command.args["value"].get<double>();
  CHECK(high > 0.8);
  CHECK(std::fmod(std::round(high * 100), 5.0) == doctest::Approx(0.0));  // on its step of 0.05
  CHECK(view.pointer(at(Pointer::Kind::move, bright.control, 0.9f)).kind == Action::Kind::none);  // the same value
  view.pointer(at(Pointer::Kind::release, bright.control, 0.9f));
  CHECK(view.pointer(at(Pointer::Kind::move, bright.control, 0.1f)).kind == Action::Kind::none);  // let go: a hover

  // A choice: the segment under the pointer.
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
  const PageView::Bounds colour = view.bounds_of("setting:lantern.colour");
  REQUIRE(colour.control.w > 0);
  a = view.pointer(at(Pointer::Kind::press, colour.control, 0.9f));
  REQUIRE(a.kind == Action::Kind::command);
  CHECK(a.command.args == Json::object({{"key", "lantern.colour"}, {"value", "blue"}}));

  // The rail: a press opens what Enter would (a category, its first page).
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
  const PageView::Bounds records = view.bounds_of("rail:records");
  REQUIRE(records.row.w > 0);
  view.pointer(at(Pointer::Kind::press, records.row));
  CHECK(view.page() == "demo.log");

  // Outside every element: nothing.
  CHECK(view.pointer(Pointer{Pointer::Kind::press, 1, 1, 0}).kind == Action::Kind::none);
  CHECK(view.page() == "demo.log");

  // Hover: drawn only while the pointer is over the menu; a layout without a pointer is as before.
  PageView fresh = loaded("demo", "demo.behaviour");
  DisplayList plain;
  fresh.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), plain);
  CHECK(plain.dump() == before);
  CHECK(plain.dump().find("tint.hover") == std::string::npos);
  fresh.pointer(at(Pointer::Kind::move, fresh.bounds_of("setting:lantern.colour").row, 0.2f));
  DisplayList hovering;
  fresh.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), hovering);
  CHECK(hovering.dump().find("tint.hover") != std::string::npos);
  fresh.pointer(Pointer{Pointer::Kind::leave, 0, 0, 0});
  DisplayList left;
  fresh.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), left);
  // As before but for the focus ring, which the mouse's use put away (G42).
  PageView unringed = loaded("demo", "demo.behaviour");
  unringed.set_focus_shown(false);
  DisplayList quiet;
  unringed.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), quiet);
  CHECK(quiet.dump() != before);
  CHECK(left.dump() == quiet.dump());
}

TEST_CASE("the wheel scrolls the page, which stays until a key moves focus; a table's switch takes a click (§5.5)") {
  PageView view = loaded("demo", "demo.behaviour");
  DisplayList list;
  view.layout(Viewport{1280, 720, 1.0f}, test::fonts(), list);
  const float top = view.bounds_of("setting:lantern.enabled").row.y;
  view.pointer(Pointer{Pointer::Kind::wheel, 900, 400, -1});  // towards the player: the page moves up
  view.layout(Viewport{1280, 720, 1.0f}, test::fonts(), list);
  const PageView::Bounds after = view.bounds_of("setting:lantern.enabled");
  CHECK((after.row.w == 0 || after.row.y < top));  // scrolled, though focus stayed on the first row
  CHECK(view.focused() == "setting:lantern.enabled");
  view.pointer(Pointer{Pointer::Kind::wheel, 900, 400, 50});  // far past the top: held at it
  view.layout(Viewport{1280, 720, 1.0f}, test::fonts(), list);
  CHECK(view.bounds_of("setting:lantern.enabled").row.y == doctest::Approx(top));
  view.pointer(Pointer{Pointer::Kind::wheel, 900, 400, -50});  // far past the end: held at it
  view.layout(Viewport{1280, 720, 1.0f}, test::fonts(), list);
  press(view, Key::down);  // a key: focus moves, and the page follows it again
  view.layout(Viewport{1280, 720, 1.0f}, test::fonts(), list);
  CHECK(view.bounds_of(view.focused()).row.w > 0);

  PageView mods = loaded("graceui", "graceui.mods");
  mods.set_increment("0.2");
  mods.set_topic("graceui.mods",
                 Json{{"columns", Json::array({{{"id", "mod"}, {"label", "Mod"}},
                                               {{"id", "notices"},
                                                {"label", "Notices"},
                                                {"switch", {{"command", "mods.notices"}, {"key", "id"}, {"on", "Shown"},
                                                            {"off", "Quiet"}}}}})},
                      {"rows", Json::array({{{"id", "tide-charts"}, {"mod", "Tide Charts"}, {"notices", "Shown"}}})}});
  mods.open("graceui.mods");
  mods.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
  const PageView::Bounds cell = mods.bounds_of("cell:graceui.mods/tide-charts");
  REQUIRE(cell.control.w > 0);
  CHECK(mods.pointer(at(Pointer::Kind::press, cell.row, 0.05f)).kind == Action::Kind::none);
  const Action a = mods.pointer(at(Pointer::Kind::press, cell.control));
  REQUIRE(a.kind == Action::Kind::command);
  CHECK(a.command.args == Json::object({{"id", "tide-charts"}, {"on", false}}));
}

TEST_CASE("a destructive action asks for its second press even without its confirm text (§7.3, D173)") {
  const auto& s = test::space("demo");
  std::string pages(s.pages);
  const std::string confirm = ",\"confirm\":\"The log's lines are removed. The journal is kept.\"";
  REQUIRE(pages.find(confirm) != std::string::npos);
  pages.erase(pages.find(confirm), confirm.size());
  PageView view;
  std::string why;
  REQUIRE(view.load(test::decoded<grace::protocol::SpacePages>(pages),
                    test::decoded<grace::protocol::SettingsDescription>(s.settings), why));
  REQUIRE(view.open("demo.log"));
  REQUIRE(up_to(view, "action:clear"));
  CHECK(press(view, Key::activate).kind == Action::Kind::none);  // asks first
  const Action a = press(view, Key::activate);
  REQUIRE(a.kind == Action::Kind::command);
  CHECK(a.command.args == Json::object({{"confirm", true}}));
}

TEST_CASE("a space's state components in game (D184): a key-value list, a check list, tiles and a sentence") {
  PageView about = loaded("graceui", "graceui.about");
  CHECK(about.component_topics() == std::vector<std::string>{"graceui.about"});
  DisplayList list;
  about.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
  CHECK(list.dump().find("Nothing to show.") != std::string::npos);  // nothing published yet (invariant 2)
  CHECK(list.dump().find("yet") == std::string::npos);  // and no promise of more to come (D249)
  about.set_topic("graceui.about", Json{{"items", Json::array({{{"label", "Version"}, {"value", "GraceUI 9.9.9"}},
                                                               {{"label", "Licence"}, {"value", "MIT"}},
                                                               {{"label", "No value"}}})}});
  about.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
  std::string dump = list.dump();
  CHECK(dump.find("\"Version\"") != std::string::npos);
  CHECK(dump.find("\"GraceUI 9.9.9\"") != std::string::npos);
  CHECK(dump.find("\"No value\"") == std::string::npos);  // an item without its value is left out, as the browser does
  CHECK(dump.find("Nothing to show.") == std::string::npos);

  PageView compatibility = loaded("graceui", "graceui.compatibility");
  compatibility.set_topic("graceui.compatibility",
                          Json{{"checks", Json::array({{{"state", "pass"}, {"label", "One copy"}},
                                                       {{"state", "fail"}, {"label", "Old mod"}, {"detail", "Built for ABI 2."}},
                                                       {{"state", "odd"}, {"label", "Unknown"}}})}});
  compatibility.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
  dump = list.dump();
  CHECK(dump.find("moss") != std::string::npos);
  CHECK(dump.find("\"Passed\"") != std::string::npos);
  CHECK(dump.find("\"Failed\"") != std::string::npos);
  CHECK(dump.find("\"Built for ABI 2.\"") != std::string::npos);
  CHECK(dump.find("\"Waiting\"") != std::string::npos);  // a state it does not know reads as waiting, as the browser's

  // The demo's overview: tiles and a sentence from one topic; its streams' page shows them in the browser alone.
  PageView overview = loaded("demo", "demo.overview");
  CHECK(overview.component_topics() == std::vector<std::string>{"lantern.status", "lantern.setup"});  // and the flow's
  overview.set_topic("lantern.status",
                     Json{{"tiles", Json::array({{{"label", "Oil"}, {"value", 62}, {"unit", "%"}}})},
                          {"sentence", "The lantern burns steady."}});
  overview.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
  dump = list.dump();
  CHECK(dump.find("glyphs 2 \"62\"") != std::string::npos);  // the value in the display face, then its unit small
  CHECK(dump.find("ink.mute") != std::string::npos);
  CHECK(dump.find("glyphs 1 \"%\"") != std::string::npos);
  CHECK(dump.find("\"The lantern burns steady.\"") != std::string::npos);
  PageView log = loaded("demo", "demo.log");
  // A live feed and a log tail, drawn in game since D257, and the lamp report's preview (D251). (And lantern.status on
  // every page, the Quick switches' bell, D252; and lantern.setup, the setup flow's state, D278.)
  CHECK(log.component_topics() == std::vector<std::string>{"lantern.status", "lantern.setup", "lantern.log",
                                                           "lantern.journal", "lantern.report", "lantern.signals"});
  log.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
  CHECK(list.dump().find("Shown in the browser view.") == std::string::npos);
}

namespace {

// The demo space's page data, changed by `edit`, loaded and open on `page`.
PageView demo_edited(const std::function<void(Json&)>& edit, std::string_view page) {
  const auto& s = test::space("demo");
  Json pages = Json::parse(s.pages);
  edit(pages);
  PageView view;
  std::string why;
  REQUIRE(view.load(test::decoded<grace::protocol::SpacePages>(pages.dump()),
                    test::decoded<grace::protocol::SettingsDescription>(s.settings), why));
  REQUIRE(view.open(page));
  return view;
}

Json& overview_blocks(Json& pages) { return pages["pages"][0]["sections"][0]["blocks"]; }

}  // namespace

TEST_CASE("a category whose only page has its own name is one row of the rail, the page's (D387)") {
  const auto log_alone = [](Json& pages) {  // Log out of Records, in a category of its own name between the other two
    Json& records = pages["categories"][1];
    records["pages"].erase(records["pages"].begin());
    pages["categories"].insert(pages["categories"].begin() + 1,
                               Json{{"id", "logs"}, {"name", "Log"}, {"pages", {"demo.log"}}, {"icon", "book"}});
    for (Json& page : pages["pages"]) {
      if (page["id"] == "demo.log") {
        page["category"] = "logs";
      }
    }
  };
  const auto rows = [](const PageView& view) {
    std::vector<std::string> out;
    for (const PageView::Element& e : view.frame()) {
      if (e.name.rfind("rail:", 0) == 0) {
        out.push_back(e.name + (e.state.empty() ? "" : " " + e.state.front()));
      }
    }
    return out;
  };
  const auto drawn = [](PageView& view, const Viewport& viewport) {
    DisplayList list;
    view.layout(viewport, test::fonts(), list);
    std::size_t times = 0;
    for (const Item& item : list.items) {
      times += item.shape == Shape::text && item.rect.x < 200 &&
                       std::string_view(list.text).substr(item.text_first, item.text_size) == "Log"
                   ? 1 : 0;
    }
    return times;
  };
  PageView view = demo_edited(log_alone, "demo.overview");
  CHECK(rows(view) == std::vector<std::string>{"rail:category:lanterns open", "rail:page:demo.overview selected",
                                               "rail:page:demo.behaviour", "rail:page:demo.keepers",
                                               "rail:page:demo.watch", "rail:page:demo.log", "rail:category:records"});
  CHECK(drawn(view, Viewport{}) == 1);
  // From the rail: ↓ past Lanterns' pages to it; Enter opens it and goes in, as any page's row.
  press(view, Key::back);
  REQUIRE(view.scope() == Scope::rail);
  for (int i = 0; i < 8 && view.focused() != "rail:demo.log"; ++i) {
    press(view, Key::down);
  }
  REQUIRE(view.focused() == "rail:demo.log");
  press(view, Key::activate);
  CHECK(view.page() == "demo.log");
  CHECK(view.scope() == Scope::page);
  // Open, it is still one row, the open one; Lanterns has folded, and ← and Esc come back to it.
  CHECK(rows(view) == std::vector<std::string>{"rail:category:lanterns", "rail:page:demo.log selected",
                                               "rail:category:records"});
  CHECK(drawn(view, Viewport{}) == 1);
  // Collapsed, its mark alone, with its name beside it while focus is there, and no flyout of one page.
  const std::size_t on_page = drawn(view, Viewport{440, 360, 1.0f});  // the page's own title and section
  press(view, Key::back);
  CHECK(view.focused() == "rail:demo.log");
  CHECK(drawn(view, Viewport{440, 360, 1.0f}) == on_page + 1);
  const PageView::Bounds mark = view.bounds_of("rail:demo.log");
  REQUIRE(mark.row.w > 0);
  press(view, Key::down);
  press(view, Key::activate);
  CHECK(view.page() == "demo.festival");
  view.layout(Viewport{440, 360, 1.0f}, test::fonts(), *std::make_unique<DisplayList>());
  view.pointer(Pointer{Pointer::Kind::press, mark.row.x + 5, mark.row.y + 5});
  CHECK(view.page() == "demo.log");
  // Page Up and Page Down pass it in its place, and search finds it by its name.
  press(view, Key::next_page);
  CHECK(view.page() == "demo.festival");
  press(view, Key::previous_page);
  CHECK(view.page() == "demo.log");
  view.open("demo.overview");
  press(view, Key::search);
  for (const char c : std::string_view("log")) {
    view.typed(static_cast<unsigned char>(c));
  }
  press(view, Key::activate);
  CHECK(view.page() == "demo.log");
  CHECK(rows(view)[1] == "rail:page:demo.log selected");
  // Another name, or a second page: a category and its pages, as ever.
  PageView other = demo_edited([&](Json& pages) {
    log_alone(pages);
    pages["categories"][1]["name"] = "Logs";
  }, "demo.log");
  CHECK(rows(other) == std::vector<std::string>{"rail:category:lanterns", "rail:category:logs open",
                                                "rail:page:demo.log selected", "rail:category:records"});
}

TEST_CASE("props.field and props.empty (D185, D186): a topic's member, and the space's words once it has spoken") {
  PageView view = demo_edited(
      [](Json& pages) { overview_blocks(pages)[0]["props"] = Json{{"field", "now"}, {"empty", "All quiet."}}; },
      "demo.overview");
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
  CHECK(list.dump().find("Nothing to show.") != std::string::npos);  // nothing published: never "All quiet."
  CHECK(list.dump().find("All quiet.") == std::string::npos);
  view.set_topic("lantern.status", Json{{"now", {{"tiles", Json::array({{{"label", "Oil"}, {"value", "40%"}}})}}},
                                        {"sentence", "Low on oil."}});
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
  CHECK(list.dump().find("\"40%\"") != std::string::npos);         // the tiles from the member
  CHECK(list.dump().find("\"Low on oil.\"") != std::string::npos);  // the sentence block, with no field, the whole body
  view.set_topic("lantern.status", Json{{"now", {{"tiles", Json::array()}}}});
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
  CHECK(list.dump().find("\"All quiet.\"") != std::string::npos);
}

TEST_CASE("space.state greys pages (D188): their words, inert controls; a page not named stays usable") {
  const auto with_state = [](Json& pages) {
    pages["topics"].push_back(Json{{"id", "space.state"}, {"shape", "state"}});
  };
  PageView view = demo_edited(with_state, "demo.behaviour");
  // The bell's (D252) and the setup flow's (D278).
  CHECK(view.component_topics() == std::vector<std::string>{"space.state", "lantern.status", "lantern.setup"});
  view.set_topic("space.state", Json{{"greyed", {{"demo.behaviour", "Load a lantern to see this."}}}});
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
  CHECK(list.dump().find("\"Load a lantern to see this.\"") != std::string::npos);
  CHECK(view.focused() == "setting:lantern.enabled");
  CHECK(press(view, Key::activate).kind == Action::Kind::none);  // inert
  CHECK(press(view, Key::right).kind == Action::Kind::none);
  CHECK(press(view, Key::reset).kind == Action::Kind::none);
  // The overview is not named: usable, but its shortcut to Behaviour's setting is inert, its home being greyed.
  view.open("demo.overview");
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
  CHECK(list.dump().find("Load a lantern") == std::string::npos);
  // The whole space, every page not named, with the shorthand; and lifted again.
  view.set_topic("space.state", Json{{"inactive", "The lantern is out."}});
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
  CHECK(list.dump().find("\"The lantern is out.\"") != std::string::npos);
  REQUIRE(up_to(view, "action:trim"));
  CHECK(press(view, Key::activate).kind == Action::Kind::none);  // the overview's Trim action, inert
  view.set_topic("space.state", Json::object());
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
  CHECK(list.dump().find("The lantern is out.") == std::string::npos);
}

TEST_CASE("a greyed page's words are whole, however long (D389), and beside them a link to the setting behind them") {
  const auto with_state = [](Json& pages) {
    pages["topics"].push_back(Json{{"id", "space.state"}, {"shape", "state"}});
  };
  const std::string longest =
      "The journal is off, on Lanterns, Behaviour, under Keeping: turn it on there and then light a lantern, and what "
      "happens from then on is written here, a line for each thing, until you turn it off again.";
  REQUIRE(longest.size() == 200);
  const auto greyed = [&](const std::string& words, Json more = Json::object()) {
    Json body{{"greyed", {{"demo.log", words}}}};
    body.update(more);
    return body;
  };
  DisplayList list;
  // Whole at every size, with the link and without: no line of it ends in "…".
  for (const Viewport& size : {Viewport{1920, 1080, 1.25f}, Viewport{1280, 720, 1.0f}, Viewport{3840, 2160, 2.5f},
                               Viewport{1280, 720, 2.0f}, Viewport{1280, 720, 2.7f}}) {
    for (const bool linked : {false, true}) {
      CAPTURE(size.width);
      CAPTURE(linked);
      PageView view = demo_edited(with_state, "demo.log");
      view.set_topic("space.state", greyed(longest, linked ? Json{{"settings", {{"demo.log", "lantern.brightness"}}}}
                                                           : Json::object()));
      view.layout(size, test::fonts(), list);
      CHECK(std::none_of(list.items.begin(), list.items.end(), [](const Item& item) { return item.text_width > 0; }));
      CHECK(list.dump().find("again.\"") != std::string::npos);
      CHECK((list.dump().find("\"Open the setting\"") != std::string::npos) == linked);
      // The link clear of the words: under them where both do not fit on a line.
      const auto words = [&](const Item& item) {
        return std::string_view(list.text).substr(item.text_first, item.text_size);
      };
      const auto link = std::find_if(list.items.begin(), list.items.end(),
                                     [&](const Item& item) { return words(item) == "Open the setting"; });
      for (const Item& item : list.items) {
        if (linked && item.text_size > 8 && longest.find(words(item)) != std::string::npos) {
          CHECK((link->rect.x >= item.rect.right() || link->rect.y >= item.rect.bottom() - 1));
        }
      }
    }
  }
  // Into the page, focus lands on the link: Enter goes to the setting's own row, on its page; a press does too.
  const Json linked{{"settings", {{"demo.log", "lantern.brightness"}}}};
  PageView view = demo_edited(with_state, "demo.overview");
  view.set_topic("space.state", greyed("Light a lantern first.", linked));
  view.open("demo.log");
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
  CHECK(view.focused() == "greyed:lantern.brightness");
  CHECK(list.dump().find("Go to the setting") != std::string::npos);  // the key hints, not "Not available now"
  const auto elements = view.structure();
  const auto element = std::find_if(elements.begin(), elements.end(),
                                    [](const auto& e) { return e.name == "greyed:lantern.brightness"; });
  REQUIRE(element != elements.end());
  CHECK(structure_line(*element, element->state) == "greyed:lantern.brightness\tOpen the setting\t\t\n");
  const auto drawn = view.bounds_of("greyed:lantern.brightness");
  const auto said = std::find_if(list.items.begin(), list.items.end(), [&](const Item& item) {
    return std::string_view(list.text).substr(item.text_first, item.text_size) == "Light a lantern first.";
  });
  REQUIRE(said != list.items.end());
  CHECK(drawn.row.x > said->rect.x);  // right after the words, on their line
  CHECK(drawn.row.x < said->rect.x + 400);
  CHECK(drawn.row.y < said->rect.bottom());
  CHECK(drawn.row.h >= 32 * 1.25f);  // §3.12's least target
  press(view, Key::activate);
  CHECK(view.page() == "demo.behaviour");
  CHECK(view.focused() == "setting:lantern.brightness");
  view.open("demo.log");
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
  const auto at = view.bounds_of("greyed:lantern.brightness");
  view.pointer(Pointer{Pointer::Kind::press, at.row.x + at.row.w / 2, at.row.y + at.row.h / 2});
  CHECK(view.page() == "demo.behaviour");
  CHECK(view.focused() == "setting:lantern.brightness");
  // The link comes and goes with the space's words; focus stays where it was, or goes to the page's first control.
  view.open("demo.log");
  CHECK(view.focused() == "greyed:lantern.brightness");
  view.set_topic("space.state", Json::object());
  CHECK(view.focused().rfind("greyed:", 0) != 0);
  CHECK_FALSE(view.focused().empty());
  const std::string there = view.focused();
  view.set_topic("space.state", greyed("Light a lantern first.", linked));
  CHECK(view.focused() == there);
  // No link: a key the space has no setting of, a setting of that page itself, no string, or a page that is not greyed.
  for (const Json& settings : {Json{{"demo.log", "lantern.nothing"}}, Json{{"demo.log", 4}}, Json("lantern.brightness"),
                               Json{{"demo.behaviour", "lantern.enabled"}}}) {
    view.set_topic("space.state", greyed("Light a lantern first.", Json{{"settings", settings}}));
    view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
    CHECK(list.dump().find("Light a lantern first.") != std::string::npos);
    CHECK(list.dump().find("Open the setting") == std::string::npos);
  }
  view.set_topic("space.state",
                 Json{{"greyed", {{"demo.behaviour", "Not now."}}},
                      {"settings", {{"demo.behaviour", "lantern.enabled"}, {"demo.log", "lantern.enabled"}}}});
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
  CHECK(list.dump().find("Open the setting") == std::string::npos);  // demo.log is not greyed
  view.open("demo.behaviour");
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
  CHECK(list.dump().find("Not now.") != std::string::npos);
  CHECK(list.dump().find("Open the setting") == std::string::npos);  // its own row is on the page, and as inert
  // With the whole space's words, a page's own setting too.
  view.set_topic("space.state",
                 Json{{"inactive", "The lantern is out."}, {"settings", {{"demo.log", "lantern.brightness"}}}});
  view.open("demo.log");
  CHECK(view.focused() == "greyed:lantern.brightness");
}

TEST_CASE("a shortcut row's control in game (D189): ← → change its home's setting, Enter follows its link") {
  PageView view = loaded("demo", "demo.overview");
  for (int i = 0; i < 6 && view.focused() != "shortcut:lantern.brightness"; ++i) {
    press(view, Key::down);
  }
  REQUIRE(view.focused() == "shortcut:lantern.brightness");
  const Action a = press(view, Key::right);
  REQUIRE(a.kind == Action::Kind::command);
  CHECK(a.command.args["key"] == "lantern.brightness");
  CHECK(a.command.args["value"].get<double>() == doctest::Approx(0.85));
  press(view, Key::activate);
  CHECK(view.page() == "demo.behaviour");
  CHECK(view.focused() == "setting:lantern.brightness");
  // Greyed at its home: the shortcut changes nothing, and its link still goes there.
  PageView greyed = demo_edited(
      [](Json& pages) { pages["topics"].push_back(Json{{"id", "space.state"}, {"shape", "state"}}); }, "demo.overview");
  greyed.set_topic("space.state", Json{{"greyed", {{"demo.behaviour", "Not now."}}}});
  for (int i = 0; i < 6 && greyed.focused() != "shortcut:lantern.brightness"; ++i) {
    press(greyed, Key::down);
  }
  CHECK(press(greyed, Key::right).kind == Action::Kind::none);
  press(greyed, Key::activate);
  CHECK(greyed.page() == "demo.behaviour");
}

// ---- G34 (D192 to D195): a table's row actions and row secret, a form, a picker whose choices come from a topic.

namespace {

const Json kKeepers = Json::parse(R"({"columns": [{"id": "name", "label": "Keeper"}, {"id": "post", "label": "Post"},
  {"id": "ward", "label": "Ward word"}], "rows": [{"id": "k1", "name": "Orla Venn", "post": "North light", "ward": "set"},
  {"id": "k2", "name": "Tamsin Reed", "post": "Harbour wall", "ward": ""},
  {"id": "k3", "name": "Ada Marsh", "post": "Store room", "ward": "refused"},
  {"id": "k4", "name": "Bran Teel", "post": "Lamp loft", "ward": "none"}]})");
const Json kOils = Json::parse(R"({"choices": [{"value": "rapeseed", "label": "Rapeseed oil"},
  {"value": "olive", "label": "Olive oil"}, {"value": "tallow", "label": "Tallow"}]})");

}  // namespace

TEST_CASE("a table's row actions: a focus stop each, a destructive one sent after its second press (D192)") {
  PageView view = loaded("demo", "demo.keepers");
  const auto topics = view.component_topics();
  CHECK(std::find(topics.begin(), topics.end(), "lantern.keepers") != topics.end());
  CHECK(std::find(topics.begin(), topics.end(), "lantern.oils") != topics.end());  // the picker's choices (D193)
  view.set_topic("lantern.keepers", kKeepers);
  for (int i = 0; i < 12 && view.focused() != "row:lantern.keepers/k1/dismiss"; ++i) {
    press(view, Key::down);  // from the roster's own action, at the page's top (D202)
  }
  CHECK(view.focused() == "row:lantern.keepers/k1/dismiss");
  CHECK(press(view, Key::activate).kind == Action::Kind::none);  // it asks first (§7.3, D173)
  DisplayList asking;
  view.layout(Viewport{}, test::fonts(), asking);
  CHECK(asking.dump().find("Press again to confirm") != std::string::npos);
  Action sent = press(view, Key::activate);
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.name == "keepers.dismiss");
  CHECK(sent.command.args == Json::object({{"id", "k1"}, {"confirm", true}}));
  // Another key lets the confirmation go; the next row's secret, then its action, are the next focus stops (G38 (a)).
  press(view, Key::activate);
  press(view, Key::down);
  CHECK(view.focused() == "secret:lantern.keepers/k2");
  press(view, Key::down);
  CHECK(view.focused() == "row:lantern.keepers/k2/dismiss");
  CHECK(press(view, Key::activate).kind == Action::Kind::none);
  CHECK(press(view, Key::activate).kind == Action::Kind::command);
  // The space's refusal shows under its row, now that the question is answered (D410).
  view.refused("lantern.keepers/k2/dismiss", "Tamsin is on watch.");
  DisplayList refused;
  view.layout(Viewport{}, test::fonts(), refused);
  CHECK(refused.dump().find("rot          ") != std::string::npos);
  // A row secret's status in words (D194, D197), and a Set on each row that takes one; a form's fields in game, its
  // labels and its button (G38 (a)): nothing is left to the browser view but the roster file's upload, which the game has
  // no picker for (D226).
  const std::string dump = refused.dump();
  // In its column's slot, under the header's "Ward word" (D260).
  CHECK(dump.find("\"Ward word\"") != std::string::npos);
  CHECK(dump.find("ink.body") != std::string::npos);
  CHECK(dump.find("\"Missing\"") != std::string::npos);
  CHECK(dump.find("\"Refused\"") != std::string::npos);  // D197
  CHECK(dump.find("\"Not needed\"") != std::string::npos);
  const std::size_t upload = dump.find("Add a roster file: in the browser view on this PC.");
  CHECK(upload != std::string::npos);
  CHECK(dump.find("Shown in the browser view") == std::string::npos);
  CHECK(dump.find("Filled in the browser view") == std::string::npos);
  CHECK(dump.find("\"Name\"") != std::string::npos);
  CHECK(dump.find("\"Post\"") != std::string::npos);
  CHECK(dump.find("\"Hire\"") != std::string::npos);
}

TEST_CASE("a picker: its choices from a topic, ← and → through them, its value kept when the list lacks it (D193)") {
  PageView view = loaded("demo", "demo.keepers");
  for (int i = 0; i < 12 && view.focused() != "setting:lantern.oil_kind"; ++i) {
    press(view, Key::down);
  }
  CHECK(view.focused() == "setting:lantern.oil_kind");
  CHECK(press(view, Key::right).kind == Action::Kind::none);  // nothing to choose from yet
  DisplayList empty;
  view.layout(Viewport{}, test::fonts(), empty);
  CHECK(empty.dump().find("Nothing to choose from yet") != std::string::npos);
  CHECK(view.format("lantern.oil_kind", Json("rapeseed")) == "rapeseed");
  view.set_topic("lantern.oils", kOils);
  CHECK(view.format("lantern.oil_kind", Json("rapeseed")) == "Rapeseed oil");
  Action next = press(view, Key::right);
  REQUIRE(next.kind == Action::Kind::command);
  CHECK(next.command.args == Json::object({{"key", "lantern.oil_kind"}, {"value", "olive"}}));
  Action back = press(view, Key::left);
  CHECK(back.command.args["value"] == "rapeseed");
  CHECK(press(view, Key::left).command.args["value"] == "tallow");  // round from the first
  view.set_topic("lantern.oils", Json::parse(R"({"choices": [{"value": "olive", "label": "Olive oil"}]})"));
  CHECK(view.format("lantern.oil_kind", Json("tallow")) == "tallow");  // not in the list: still shown as it is
}

TEST_CASE("the lozenge follows the space's changed keys once it says them; an empty default is not printed (D198)") {
  PageView view = loaded("demo", "demo.keepers");
  const auto lozenges = [&]() {  // the page's own rule draws one; a changed row one more
    DisplayList list;
    view.layout(Viewport{}, test::fonts(), list);
    const std::string dump = list.dump();
    std::size_t n = 0;
    for (std::size_t at = dump.find("diamond gold.deep"); at != std::string::npos; at = dump.find("diamond gold.deep", at + 1)) {
      ++n;
    }
    return n;
  };
  const std::size_t base = lozenges();
  view.set_values(Json::object({{"lantern.oil_kind", "olive"}}));
  CHECK(lozenges() == base + 1);  // a value off its default: changed, until the space says
  view.set_changed({});
  CHECK(lozenges() == base);      // the space says it is not
  view.set_changed({"lantern.oil_kind"});
  CHECK(lozenges() == base + 1);
}

TEST_CASE("a picker whose default is empty offers it first, as Default (D199)") {
  PageView view;
  std::string why;
  const auto& demo = test::space("demo");
  Json pages = Json::parse(demo.pages);
  Json settings = Json::parse(demo.settings);
  for (Json& s : settings["settings"]) {
    if (s["key"] == "lantern.oil_kind") {
      s["default"] = "";
    }
  }
  REQUIRE(view.load(test::decoded<grace::protocol::SpacePages>(pages.dump()),
                    test::decoded<grace::protocol::SettingsDescription>(settings.dump()), why));
  REQUIRE(view.open("demo.keepers"));
  for (int i = 0; i < 12 && view.focused() != "setting:lantern.oil_kind"; ++i) {
    press(view, Key::down);
  }
  view.set_topic("lantern.oils", kOils);
  CHECK(view.format("lantern.oil_kind", Json("")) == "Default");
  Action next = press(view, Key::right);  // from Default to the first choice
  CHECK(next.command.args["value"] == "rapeseed");
  view.set_values(Json::object({{"lantern.oil_kind", "rapeseed"}}));
  CHECK(press(view, Key::left).command.args["value"] == "");  // and back to the space's default
}

TEST_CASE("a setting with no effect in this version says that alone, not when it would come (D379)") {
  const auto& demo = test::space("demo");
  const auto wicks = [&](bool inert) {
    Json settings = Json::parse(demo.settings);
    for (Json& s : settings["settings"]) {
      if (s["key"] == "lantern.wicks" && inert) {
        s["availability"] = "inert";
      }
    }
    PageView view;
    std::string why;
    REQUIRE(view.load(test::decoded<grace::protocol::SpacePages>(std::string(demo.pages)),
                      test::decoded<grace::protocol::SettingsDescription>(settings.dump()), why));
    REQUIRE(view.open("demo.behaviour"));
    press(view, Key::next_tab);  // Timing
    std::vector<std::string> state;
    for (const PageView::Element& e : view.structure()) {
      if (e.name == "setting:lantern.wicks") {
        state = e.state;
      }
    }
    return state;
  };
  CHECK(wicks(false).empty());  // from the next call, which is soon enough to say nothing of (D420)
  CHECK(wicks(true) == std::vector<std::string>{"badge: No effect in this version"});
}

TEST_CASE("a row secret's button only on a row that takes a key (D200, G38 (a)), and Change where it has one (D399)") {
  PageView view = loaded("demo", "demo.keepers");
  const auto sets = [&]() {
    DisplayList list;
    view.layout(Viewport{}, test::fonts(), list);
    const std::string dump = list.dump();
    std::pair<std::size_t, std::size_t> n{0, 0};
    // The buttons, in ink.hi: "Set", and "Change" where a key is set; a status of "Set" in its slot is in ink.body
    // (D260).
    std::size_t start = 0;
    while (start < dump.size()) {
      const std::size_t end = std::min(dump.find('\n', start), dump.size());
      const std::string_view line(dump.data() + start, end - start);
      if (line.find("ink.hi") != std::string_view::npos && line.find("glyphs 3 \"Set\"") != std::string_view::npos) {
        ++n.first;
      }
      if (line.find("ink.hi") != std::string_view::npos && line.find("glyphs 6 \"Change\"") != std::string_view::npos) {
        ++n.second;
      }
      start = end + 1;
    }
    return std::make_pair(n, dump);
  };
  view.set_topic("lantern.keepers", Json::parse(R"({"columns": [{"id": "name", "label": "Keeper"},
    {"id": "ward", "label": "Ward word"}], "rows": [{"id": "k3", "name": "Ada Marsh", "ward": "none"}]})"));
  const auto [none, none_dump] = sets();
  CHECK(none_dump.find("\"Not needed\"") != std::string::npos);
  CHECK(none == std::pair<std::size_t, std::size_t>{0, 0});
  view.set_topic("lantern.keepers", kKeepers);
  const auto [buttons, dump] = sets();
  CHECK(buttons.first + buttons.second == 3);  // k1, k2 and k3; k4 needs none
  CHECK(buttons.second >= 1);
  view.set_topic("lantern.keepers", Json::parse(R"({"columns": [{"id": "name", "label": "Keeper"},
    {"id": "ward", "label": "Ward word"}], "rows": [{"id": "k1", "name": "Orla Venn", "ward": "set"},
    {"id": "k2", "name": "Tamsin Reed", "ward": "refused"}, {"id": "k3", "name": "Ada Marsh", "ward": ""}]})"));
  CHECK(sets().first == std::pair<std::size_t, std::size_t>{1, 2});  // what is there, refused or not, is changed
}

TEST_CASE("the menu's marks are drawn, not written: a fold up while open, down while folded; a link's arrow (D399)") {
  PageView view = loaded("demo", "demo.overview");
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  const std::string open = list.dump();
  for (const char* glyph : {"\"-\"", "\"+\"", "\"→\"", "\"‹\"", "\"›\""}) {
    CHECK_MESSAGE(open.find(glyph) == std::string::npos, glyph);
  }
  // A fold's mark, at its title's height: the chevron's first stroke rises while it is open and falls while folded.
  PageView log = loaded("demo", "demo.log");
  while (log.focused() != "section:journal") {
    press(log, Key::down);
  }
  const auto mark = [&] {
    log.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
    const PageView::Bounds head = log.bounds_of("section:journal");
    for (const Item& item : list.items) {
      if (item.shape == Shape::segment && item.rect.x > head.row.right() - 20 && item.rect.y >= head.row.y - 1 &&
          item.rect.bottom() <= head.row.bottom() + 1) {
        return item.facing;
      }
    }
    return Facing::right;
  };
  CHECK(mark() == Facing::down);  // it starts folded
  press(log, Key::activate);
  CHECK(mark() == Facing::up);
  press(log, Key::activate);
  CHECK(mark() == Facing::down);
}

namespace {

// Focus moved down the page to `id`; false if never reached (the Hotkeys tests' helper, below, does the same).
bool move_to(PageView& view, std::string_view id) {
  for (int i = 0; i < 64 && view.focused() != id; ++i) {
    press(view, Key::down);
  }
  return view.focused() == id;
}

void type(PageView& view, std::string_view text) {
  for (const char c : text) {
    view.typed(static_cast<unsigned char>(c));
  }
}

using EditKey = PageView::EditKey;
using EditInput = PageView::EditInput;

}  // namespace

TEST_CASE("a slider's typed entry in game: Enter from the keyboard, Enter sets, the bounds in words (§3.8, D266)") {
  PageView view = loaded("graceui", "graceui.menu");
  REQUIRE(move_to(view, "setting:ui.scale"));
  DisplayList list;
  view.layout(Viewport{}, test::fonts(), list);
  CHECK(view.footer() == "← →  Change    Shift+← →  By ten    Enter  Type    R  Reset    Esc  Close menu    Backspace  Back");
  // A pad's A opens no field where Steam's keyboard cannot be shown (a pad has its arrows), and its footer says nothing
  // of it (D326; the host's word, set_pad_keyboard, is no by default).
  CHECK(view.input(Input{Key::activate, false, true}).kind == Action::Kind::none);
  CHECK_FALSE(view.editing());
  view.set_pad_mode(true);
  view.layout(Viewport{}, test::fonts(), list);
  CHECK(view.footer().find("Type") == std::string::npos);
  view.set_pad_mode(false);
  // From the keyboard: the field with its value at its step's decimals, all of it chosen, so typing replaces it.
  CHECK(press(view, Key::activate).kind == Action::Kind::none);
  REQUIRE(view.editing());
  DisplayList open;
  view.layout(Viewport{}, test::fonts(), open);
  CHECK(view.footer() == "Enter  Set    Esc  Close menu");  // nothing typed yet (D557)
  CHECK(open.dump().find("\"1.25\"") != std::string::npos);
  CHECK(open.dump().find("\"1.25×\"") == std::string::npos);  // the field holds the number, not the shown value
  CHECK(view.caret().w > 0);
  type(view, "1.4");
  Action set = view.edit(EditInput{EditKey::enter});
  REQUIRE(set.kind == Action::Kind::command);
  CHECK(set.command.name == "settings.set");
  CHECK(set.command.args == Json::object({{"key", "ui.scale"}, {"value", 1.4}}));
  CHECK_FALSE(view.editing());
  CHECK(view.focused() == "setting:ui.scale");
  // Snapped to its step, from its minimum.
  press(view, Key::activate);
  type(view, "1.33x");
  set = view.edit(EditInput{EditKey::enter});
  REQUIRE(set.kind == Action::Kind::command);
  CHECK(set.command.args["value"] == Json(1.35));
  // Outside its bounds: nothing sent, and the bounds on its row in words.
  press(view, Key::activate);
  type(view, "3");
  CHECK(view.edit(EditInput{EditKey::enter}).kind == Action::Kind::none);
  CHECK_FALSE(view.editing());
  DisplayList refused;
  view.layout(Viewport{}, test::fonts(), refused);
  CHECK(refused.dump().find("Type a number from 0.75× to 1.50×.") != std::string::npos);
  CHECK(view.value("ui.scale") == Json(1.35));
  // A new try clears the words; Escape drops what was typed, and the value as it was sends nothing.
  press(view, Key::activate);
  DisplayList again;
  view.layout(Viewport{}, test::fonts(), again);
  CHECK(again.dump().find("Type a number from") == std::string::npos);
  type(view, "1.1");
  CHECK(view.edit(EditInput{EditKey::escape}).kind == Action::Kind::none);
  CHECK_FALSE(view.editing());
  press(view, Key::activate);
  CHECK(view.edit(EditInput{EditKey::enter}).kind == Action::Kind::none);  // "1.35" as it opened
  // An integer's is a whole number.
  PageView port = loaded("graceui", "graceui.browser");
  REQUIRE(move_to(port, "setting:dashboard.port"));
  press(port, Key::activate);
  type(port, "8080.6");
  set = port.edit(EditInput{EditKey::enter});
  REQUIRE(set.kind == Action::Kind::command);
  CHECK(set.command.args["value"].is_number_integer());
  CHECK(set.command.args["value"] == Json(8081));
}

TEST_CASE("a press on a slider's value types one; a press on its track still slides (§5.5, D266)") {
  PageView view = loaded("graceui", "graceui.menu");
  DisplayList list;
  view.layout(Viewport{}, test::fonts(), list);
  const PageView::Bounds b = view.bounds_of("setting:ui.scale");
  REQUIRE(b.control.w > 0);
  const float y = b.control.y + b.control.h / 2;
  // Its track: the value under the pointer, as before.
  const Action slid = view.pointer(Pointer{Pointer::Kind::press, b.control.x + 20, y});
  view.pointer(Pointer{Pointer::Kind::release, b.control.x + 20, y});
  CHECK(slid.kind == Action::Kind::command);
  CHECK_FALSE(view.editing());
  // Its value, at the column's right: its field, focused there.
  view.layout(Viewport{}, test::fonts(), list);
  CHECK(view.pointer(Pointer{Pointer::Kind::press, b.control.right() - 20, y}).kind == Action::Kind::none);
  view.pointer(Pointer{Pointer::Kind::release, b.control.right() - 20, y});
  CHECK(view.editing());
  CHECK(view.focused() == "setting:ui.scale");
  // A press elsewhere keeps what was typed, as Enter would.
  view.layout(Viewport{}, test::fonts(), list);
  type(view, "1");
  const Action kept = view.pointer(Pointer{Pointer::Kind::press, 5, 5});
  REQUIRE(kept.kind == Action::Kind::command);
  CHECK(kept.command.args == Json::object({{"key", "ui.scale"}, {"value", 1.0}}));
  CHECK_FALSE(view.editing());
  // A press on its track while typed into ends the field and does only that: the hits were laid out around the
  // field, the track shorter for it, so sliding there would set a value the pointer is not over.
  press(view, Key::activate);
  REQUIRE(view.editing());
  view.layout(Viewport{}, test::fonts(), list);
  const PageView::Bounds typing = view.bounds_of("setting:ui.scale");
  CHECK(view.pointer(Pointer{Pointer::Kind::press, typing.control.x + 160, y}).kind == Action::Kind::none);
  view.pointer(Pointer{Pointer::Kind::release, typing.control.x + 160, y});
  CHECK_FALSE(view.editing());
  CHECK(view.value("ui.scale") == Json(1.0));
}

TEST_CASE("Esc closes the menu from wherever the focus is; what lies over the page, or was typed, goes first (D557)") {
  DisplayList list;
  // From every stop of the page, the rail and the top bar, in one press.
  std::set<std::string> seen;
  for (const Key walk : {Key::down, Key::previous}) {
    PageView view = loaded("graceui", "graceui.menu");
    for (int i = 0; i < 40; ++i) {
      const std::string from = view.focused();
      CAPTURE(from);
      seen.insert(from);
      CHECK(press(view, Key::leave).kind == Action::Kind::close);
      press(view, walk);
    }
  }
  CHECK(seen.size() > 8);
  PageView view = loaded("graceui", "graceui.menu");
  press(view, Key::back);
  REQUIRE(view.scope() == Scope::rail);
  CHECK(press(view, Key::leave).kind == Action::Kind::close);
  CHECK(view.input(Input{Key::leave, false, false, true}).kind == Action::Kind::none);  // a held key's repeat does nothing
  // In a field, the same while nothing was typed; else the field first.
  press(view, Key::search);
  REQUIRE(view.editing());
  CHECK(view.edit(EditInput{EditKey::leave}).kind == Action::Kind::close);
  press(view, Key::search);
  REQUIRE(view.editing());
  type(view, "scale");
  view.layout(Viewport{}, test::fonts(), list);
  CHECK(view.footer() == "↑ ↓  Choose    Enter  Open    Esc  Close");
  CHECK(view.edit(EditInput{EditKey::leave}).kind == Action::Kind::none);
  CHECK_FALSE(view.editing());
  CHECK(press(view, Key::leave).kind == Action::Kind::close);
  // A pad's B goes up a level as before, and so does Backspace.
  PageView pad = loaded("graceui", "graceui.menu");
  CHECK(pad.input(Input{Key::back, false, true}).kind == Action::Kind::none);
  CHECK(pad.scope() == Scope::rail);
  // Backspace pressed so soon after the key that opened a field that it still comes as the menu's: the field's own.
  press(view, Key::search);
  type(view, "a");
  CHECK(press(view, Key::back).kind == Action::Kind::none);
  REQUIRE(view.editing());
  CHECK(view.edit(EditInput{EditKey::leave}).kind == Action::Kind::close);  // emptied: nothing for Esc to put away first
  press(view, Key::search);
  CHECK(view.input(Input{Key::back, false, true}).kind == Action::Kind::none);  // and a pad's B leaves it
  CHECK_FALSE(view.editing());
  // The Quick switches' list closes first.
  PageView quick = loaded("demo", "demo.behaviour");
  press(quick, Key::quick);
  quick.layout(Viewport{}, test::fonts(), list);
  REQUIRE(quick.footer().find("Esc  Close") != std::string::npos);
  CHECK(quick.footer().find("Close menu") == std::string::npos);
  CHECK(press(quick, Key::leave).kind == Action::Kind::none);
  CHECK(press(quick, Key::leave).kind == Action::Kind::close);
}

TEST_CASE("a text setting in GraceUI's own field: Enter edits, Enter sends, Escape drops (G38 (a), D57)") {
  PageView view = loaded("demo", "demo.behaviour");
  press(view, Key::next_tab);
  press(view, Key::next_tab);
  move_to(view, "setting:lantern.keeper");
  REQUIRE(view.focused() == "setting:lantern.keeper");
  CHECK_FALSE(view.editing());
  // Typing does nothing until the field edits; R still resets.
  CHECK(view.typed(U'x').kind == Action::Kind::none);
  CHECK(press(view, Key::activate).kind == Action::Kind::none);
  CHECK(view.editing());
  DisplayList open;
  view.layout(Viewport{}, test::fonts(), open);
  CHECK(view.footer() == "Enter  Save    Esc  Close menu    Ctrl+V  Paste");  // nothing typed yet (D557)
  CHECK(view.caret().w > 0);  // the IME's place
  // Its text is the value; Ctrl+Backspace takes a word, then more is typed.
  view.edit(EditInput{EditKey::backspace, false, true});
  type(view, "lighthouse keeper");
  Action sent = view.edit(EditInput{EditKey::enter});
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.name == "settings.set");
  CHECK(sent.command.args == Json::object({{"key", "lantern.keeper"}, {"value", "The north lighthouse keeper"}}));
  CHECK_FALSE(view.editing());
  CHECK(view.caret().w == 0);
  // Escape drops an edit; Enter with nothing changed sends nothing.
  press(view, Key::activate);
  type(view, " and more");
  CHECK(view.edit(EditInput{EditKey::escape}).kind == Action::Kind::none);
  CHECK(view.value("lantern.keeper") == "The north lighthouse keeper");
  press(view, Key::activate);
  CHECK(view.edit(EditInput{EditKey::enter}).kind == Action::Kind::none);
  // A pad's A and B do as Enter and Escape while it edits.
  press(view, Key::activate);
  type(view, "!");
  CHECK(press(view, Key::activate).command.args["value"] == "The north lighthouse keeper!");
  // While it edits, every key is the field's: R types, Q does not change the tab.
  press(view, Key::activate);
  CHECK(press(view, Key::reset).kind == Action::Kind::none);
  CHECK(press(view, Key::next_tab).kind == Action::Kind::none);
  CHECK(view.focused() == "setting:lantern.keeper");
  view.edit(EditInput{EditKey::escape});
}

TEST_CASE("a secret in GraceUI's own field: masked, empty at the start, sent once and never kept or copied (G38 (a))") {
  PageView view = loaded("demo", "demo.behaviour");
  press(view, Key::next_tab);
  press(view, Key::next_tab);
  move_to(view, "setting:lantern.oil_token");
  REQUIRE(view.focused() == "setting:lantern.oil_token");
  view.set_values(Json::object({{"lantern.oil_token", "set"}}));
  press(view, Key::activate);
  REQUIRE(view.editing());
  type(view, "tok-1234");
  DisplayList list;
  view.layout(Viewport{}, test::fonts(), list);
  const std::string dump = list.dump();
  CHECK(dump.find("tok-1234") == std::string::npos);  // no glyph of it is laid out
  std::size_t discs = 0;
  for (std::size_t at = dump.find("circle  ink.body"); at != std::string::npos; at = dump.find("circle  ink.body", at + 1)) {
    ++discs;
  }
  CHECK(discs == 8);
  CHECK(view.footer().find("Enter  Set    Esc  Cancel") != std::string::npos);
  view.edit(EditInput{EditKey::select_all});
  view.edit(EditInput{EditKey::copy});
  std::string clipboard;
  CHECK_FALSE(view.take_clipboard(clipboard));  // never a secret's
  view.edit(EditInput{EditKey::end});
  Action sent = view.edit(EditInput{EditKey::enter});
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.args == Json::object({{"key", "lantern.oil_token"}, {"value", "tok-1234"}}));
  CHECK(view.value("lantern.oil_token") == "set");  // the view keeps whether it is set, never the secret
  CHECK(view.format("lantern.oil_token", view.value("lantern.oil_token")) == "Set");
  // An empty secret sends nothing: R is how it is cleared.
  press(view, Key::activate);
  CHECK(view.edit(EditInput{EditKey::enter}).kind == Action::Kind::none);
}

TEST_CASE("a form in game: its fields typed in turn, sent together, kept until the space takes them (D195, G38)") {
  PageView view = loaded("demo", "demo.keepers");
  move_to(view, "field:hire/0/name");
  REQUIRE(view.focused() == "field:hire/0/name");
  press(view, Key::activate);
  type(view, "Orla Venn");
  CHECK(view.edit(EditInput{EditKey::enter}).kind == Action::Kind::none);  // Enter: on to the next field
  CHECK(view.focused() == "field:hire/0/post");
  CHECK_FALSE(view.editing());
  press(view, Key::activate);
  type(view, "North light");
  view.edit(EditInput{EditKey::tab});  // Tab finishes the entry and moves no focus (G41)
  CHECK(view.focused() == "field:hire/0/post");
  CHECK_FALSE(view.editing());
  move_to(view, "submit:hire/0");
  CHECK(view.focused() == "submit:hire/0");
  // The menu closes, and opens again: the fields keep their text (G38 (2)).
  view.cancel_confirmation();
  CHECK(view.form_value("hire/0/name") == "Orla Venn");
  CHECK(view.form_value("hire/0/post") == "North light");
  DisplayList kept;
  view.layout(Viewport{}, test::fonts(), kept);
  CHECK(kept.dump().find("\"Orla Venn\"") != std::string::npos);
  Action sent = press(view, Key::activate);
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.name == "keepers.hire");
  // Every field is sent, an empty one as "" (the browser's form does the same).
  CHECK(sent.command.args == Json::object({{"name", "Orla Venn"}, {"post", "North light"}, {"notes", ""}}));
  // Refused: the space's words under the form, the text kept; accepted: the fields empty.
  view.refused("hire/0", "A keeper of that name is on the roster.");
  DisplayList refused;
  view.layout(Viewport{}, test::fonts(), refused);
  CHECK(refused.dump().find("A keeper of that name is on the roster.") != std::string::npos);
  CHECK(view.focused() == "submit:hire/0");
  CHECK(view.form_value("hire/0/name") == "Orla Venn");
  view.accepted("hire/0");
  CHECK(view.form_value("hire/0/name").empty());
  CHECK(view.form_value("hire/0/post").empty());
  // A field holds no more than its max (32 bytes for Name), and Escape keeps a form field's text.
  move_to(view, "field:hire/0/name");
  press(view, Key::up);
  press(view, Key::up);
  for (int i = 0; i < 10 && view.focused() != "field:hire/0/name"; ++i) {
    press(view, Key::up);
  }
  press(view, Key::activate);
  type(view, "abcdefghijklmnopqrstuvwxyz0123456789");
  view.edit(EditInput{EditKey::escape});
  CHECK(view.form_value("hire/0/name") == "abcdefghijklmnopqrstuvwxyz012345");
}

TEST_CASE("a row secret in game: masked, sent with its row's key, then forgotten (D194, G38 (a))") {
  PageView view = loaded("demo", "demo.keepers");
  view.set_topic("lantern.keepers", kKeepers);
  move_to(view, "secret:lantern.keepers/k2");
  REQUIRE(view.focused() == "secret:lantern.keepers/k2");
  press(view, Key::activate);
  REQUIRE(view.editing());
  type(view, "ember");
  DisplayList list;
  view.layout(Viewport{}, test::fonts(), list);
  CHECK(list.dump().find("ember") == std::string::npos);
  Action sent = view.edit(EditInput{EditKey::enter});
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.name == "keepers.ward");
  CHECK(sent.command.args == Json::object({{"id", "k2"}, {"value", "ember"}}));
  CHECK_FALSE(view.editing());
  press(view, Key::activate);
  type(view, "ash");
  CHECK(view.edit(EditInput{EditKey::escape}).kind == Action::Kind::none);  // dropped
  view.refused("lantern.keepers/k2", "That word is already in use.");
  DisplayList refused;
  view.layout(Viewport{}, test::fonts(), refused);
  CHECK(refused.dump().find("That word is already in use.") != std::string::npos);
}

TEST_CASE("search in game: `/` or Ctrl+F opens it, its results as it is typed, Enter opens the row (§4.3, G38 (a))") {
  PageView view = loaded("demo", "demo.overview");
  CHECK(view.typed(U'/').kind == Action::Kind::none);
  REQUIRE(view.editing());
  CHECK(view.scope() == Scope::top);
  type(view, "token");
  DisplayList list;
  view.layout(Viewport{}, test::fonts(), list);
  CHECK(list.dump().find("\"Oil merchant's token\"") != std::string::npos);
  CHECK(view.footer() == "↑ ↓  Choose    Enter  Open    Esc  Close");
  Action opened = view.edit(EditInput{EditKey::enter});
  CHECK(opened.kind == Action::Kind::opened_page);
  CHECK(opened.page == "demo.behaviour");
  CHECK(view.focused() == "setting:lantern.oil_token");  // on its tab, Keeper, the third
  CHECK_FALSE(view.editing());
  // A setting under a section's Advanced disclosure: the disclosure opens.
  press(view, Key::search);
  type(view, "night");
  view.edit(EditInput{EditKey::enter});
  CHECK(view.focused() == "setting:lantern.night_only");
  // Escape empties it; nothing matching says so.
  CHECK(press(view, Key::search).kind == Action::Kind::none);
  REQUIRE(view.editing());
  type(view, "zzz");
  DisplayList none;
  view.layout(Viewport{}, test::fonts(), none);
  CHECK(none.dump().find("No results") != std::string::npos);
  view.edit(EditInput{EditKey::escape});
  CHECK_FALSE(view.editing());
  DisplayList closed;
  view.layout(Viewport{}, test::fonts(), closed);
  CHECK(closed.dump().find("\"Search\"") != std::string::npos);
  // ↓ picks the next result.
  press(view, Key::search);
  type(view, "lantern");
  view.edit(EditInput{EditKey::down});
  CHECK(view.edit(EditInput{EditKey::enter}).kind == Action::Kind::opened_page);
}

TEST_CASE("the close routine ends an edit as Escape does; a click moves the caret or leaves the field (G38)") {
  PageView view = loaded("demo", "demo.behaviour");
  press(view, Key::next_tab);
  press(view, Key::next_tab);
  move_to(view, "setting:lantern.keeper");
  press(view, Key::activate);
  type(view, "!");
  view.cancel_confirmation();
  CHECK_FALSE(view.editing());
  CHECK(view.value("lantern.keeper") == "The north keeper");  // dropped
  // A click inside the field places the caret; one elsewhere sends a text's edit.
  press(view, Key::activate);
  DisplayList list;
  view.layout(Viewport{}, test::fonts(), list);
  const PageView::Bounds field = view.bounds_of("setting:lantern.keeper");
  REQUIRE(field.control.w > 0);
  view.pointer(Pointer{Pointer::Kind::press, field.control.x + 12, field.control.y + field.control.h / 2});
  type(view, "A ");
  view.layout(Viewport{}, test::fonts(), list);
  Action left = view.pointer(Pointer{Pointer::Kind::press, 5, 5});
  REQUIRE(left.kind == Action::Kind::command);
  CHECK(left.command.args["value"] == "A The north keeper");
}

TEST_CASE("fields drawn in game: a form field edited with a selection, and search's results (G38 (a), goldens)") {
  PageView view = loaded("demo", "demo.keepers");
  view.set_topic("lantern.keepers", kKeepers);
  REQUIRE(move_to(view, "field:hire/0/name"));
  press(view, Key::activate);
  type(view, "Orla Venn");
  view.edit(EditInput{EditKey::left, true, true});  // "Venn" selected
  DisplayList form;
  view.layout(Viewport{}, test::fonts(), form);
  golden("keepers-editing-1920x1080.txt", form.dump());
  view.edit(EditInput{EditKey::escape});
  press(view, Key::search);
  type(view, "keep");
  DisplayList search;
  view.layout(Viewport{}, test::fonts(), search);
  golden("search-1920x1080.txt", search.dump());
}

namespace {

const Json kLamps = Json::parse(R"({"columns": [{"id": "name", "label": "Lamp"}, {"id": "place", "label": "Where"}],
  "rows": [{"id": "harbour-mouth", "name": "Harbour mouth", "place": "The north end of the wall"},
           {"id": "fish-steps", "name": "Fish steps", "place": "Halfway along, above the steps"},
           {"id": "a/b", "name": "Not a member's key", "place": "Never listed"},
           {"id": "old-crane", "name": "Old crane", "place": "The inner end, by the crane"}]})");
const Json kHarbour = Json::parse(R"({"tiles": [{"label": "Flame", "value": "Tall"}, {"label": "Oil", "value": "80%"}],
  "facts": {"items": [{"label": "Glass", "value": "Green"}]}, "sentence": "The harbour-mouth lamp burns tall."})");

bool watches(const PageView& view, std::string_view topic) {
  const auto topics = view.component_topics();
  return std::find(topics.begin(), topics.end(), topic) != topics.end();
}

}  // namespace

TEST_CASE("master and detail in game: the list's rows, the first chosen, its member watched and drawn (D215)") {
  PageView view = loaded("demo", "demo.lamps");
  CHECK(watches(view, "lantern.lamps"));
  CHECK(view.chosen().empty());
  CHECK_FALSE(watches(view, "lantern.lamp"));  // a family is never watched itself
  DisplayList before;
  view.layout(Viewport{}, test::fonts(), before);
  // Nothing is said of it while it may be on its way (D431), and its own words once it has had its moment.
  CHECK(before.dump().find("Nothing to show.") == std::string::npos);
  CHECK(before.dump().find("Choose a lamp to see how it burns.") == std::string::npos);
  CHECK(view.timed());
  view.tick(1000);
  CHECK(view.tick(1250));
  CHECK_FALSE(view.timed());
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), before);
  CHECK(before.dump().find("Nothing to show.") != std::string::npos);
  CHECK(before.dump().find("Choose a lamp to see how it burns.") != std::string::npos);
  // An empty list: the space's own words.
  view.set_topic("lantern.lamps", Json::parse(R"({"columns": [], "rows": []})"));
  DisplayList empty;
  view.layout(Viewport{}, test::fonts(), empty);
  CHECK(empty.dump().find("No lamp is lit on the wall yet.") != std::string::npos);
  // Rows: the first is chosen at once, and its member is what the page's blocks watch.
  view.set_topic("lantern.lamps", kLamps);
  CHECK(view.chosen() == "harbour-mouth");
  CHECK(watches(view, "lantern.lamp/harbour-mouth"));
  view.set_topic("lantern.lamp/harbour-mouth", kHarbour);
  DisplayList shown;
  view.layout(Viewport{}, test::fonts(), shown);
  const std::string dump = shown.dump();
  CHECK(dump.find("\"Harbour mouth\"") != std::string::npos);
  CHECK(dump.find("\"The north end of the wall\"") != std::string::npos);
  CHECK(dump.find("Not a member's key") == std::string::npos);  // a key with '/' names no member: not listed
  CHECK(dump.find("\"Tall\"") != std::string::npos);            // the member's tiles, in the detail
  CHECK(dump.find("\"Green\"") != std::string::npos);
  golden("lamps-1920x1080.txt", dump);
}

TEST_CASE("master and detail in game: ↑ ↓ along the list choose, → into the detail, ← and Esc back (D215)") {
  PageView view = loaded("demo", "demo.lamps");
  view.set_topic("lantern.lamps", kLamps);
  view.set_topic("lantern.lamp/harbour-mouth", kHarbour);
  // The page opens on the list's first row; ↓ moves along it, each row chosen as focus comes onto it.
  REQUIRE(view.focused() == "item:lantern.lamps/harbour-mouth");
  press(view, Key::up);  // the first row: ↑ goes up to the list's filter bar (D250), and ↓ comes back
  CHECK(view.focused() == "filter:master:lantern.lamps/search");
  CHECK(view.chosen() == "harbour-mouth");
  press(view, Key::down);
  CHECK(view.focused() == "item:lantern.lamps/harbour-mouth");
  press(view, Key::down);
  press(view, Key::down);
  CHECK(view.focused() == "item:lantern.lamps/old-crane");
  CHECK(view.chosen() == "old-crane");
  CHECK_FALSE(watches(view, "lantern.lamp/harbour-mouth"));  // the last row's member is let go
  CHECK(watches(view, "lantern.lamp/old-crane"));
  press(view, Key::down);  // the list's last row: ↓ stays on it
  CHECK(view.focused() == "item:lantern.lamps/old-crane");
  press(view, Key::up);
  CHECK(view.chosen() == "fish-steps");
  // → into the detail; ↑ from its first stop, Esc and ← come back to the chosen row, not to the rail.
  press(view, Key::right);
  CHECK(view.focused() == "tab:lamp");
  CHECK(view.chosen() == "fish-steps");
  press(view, Key::up);
  CHECK(view.focused() == "item:lantern.lamps/fish-steps");
  press(view, Key::right);
  press(view, Key::back);
  CHECK(view.focused() == "item:lantern.lamps/fish-steps");
  press(view, Key::activate);
  CHECK(view.focused() == "tab:lamp");
  press(view, Key::left);
  CHECK(view.focused() == "item:lantern.lamps/fish-steps");
  CHECK(view.scope() == Scope::page);
  press(view, Key::left);  // from the list, ← goes to the rail
  CHECK(view.scope() == Scope::rail);
  // The page keeps its chosen row: another page, then back, focus on it.
  view.open("demo.log");
  view.open("demo.lamps");
  CHECK(view.chosen() == "fish-steps");
  // A list that loses the chosen row lets it go and chooses its first.
  view.set_topic("lantern.lamps", Json::parse(R"({"columns": [{"id": "name"}], "rows": [{"id": "old-crane", "name": "Old crane"}]})"));
  CHECK(view.chosen() == "old-crane");
}

TEST_CASE("a held direction's repeats: along the list it is in, and a number's next step, nothing more (D270)") {
  const auto held = [](PageView& view, Key key) { return view.input(Input{key, false, true, true}); };
  PageView view = loaded("graceui", "graceui.menu");
  REQUIRE(view.focused() == "setting:ui.scale");
  CHECK(held(view, Key::left).kind == Action::Kind::none);  // no repeat without its press
  // A slider: its press, then each repeat, a step.
  CHECK(press(view, Key::left).kind == Action::Kind::command);
  CHECK(held(view, Key::left).kind == Action::Kind::command);
  CHECK(held(view, Key::left).kind == Action::Kind::command);
  CHECK(view.value("ui.scale").get<double>() == doctest::Approx(1.1));
  // A choice: its press goes to the next, its repeats do not go round.
  press(view, Key::down);
  REQUIRE(view.focused() == "setting:ui.menu.theme");
  CHECK(press(view, Key::right).kind == Action::Kind::command);
  CHECK(held(view, Key::right).kind == Action::Kind::none);
  CHECK(held(view, Key::right).kind == Action::Kind::none);
  CHECK(view.value("ui.menu.theme") == "clear");
  // ↓ held: along the page's stops. A switch turns with a press of ← → or Enter, never with a repeat.
  press(view, Key::down);
  CHECK(view.focused() == "section:comfort");
  held(view, Key::down);
  CHECK(view.focused() == "setting:ui.menu.reduce_motion");
  CHECK(press(view, Key::right).kind == Action::Kind::command);
  CHECK(held(view, Key::right).kind == Action::Kind::none);
  CHECK(held(view, Key::activate).kind == Action::Kind::none);
  CHECK(view.value("ui.menu.reduce_motion") == true);
  held(view, Key::up);
  CHECK(view.focused() == "section:comfort");
  // ← at the page's edge: its press goes to the rail, and its repeats do nothing there. On the rail, ↓ held moves
  // along it, and ← → held do nothing.
  press(view, Key::left);
  REQUIRE(view.scope() == Scope::rail);
  held(view, Key::left);
  held(view, Key::down);
  CHECK(view.focused() == "rail:graceui.menu");
  press(view, Key::down);
  held(view, Key::down);
  CHECK(view.focused() == "rail:graceui.browser");
  held(view, Key::right);
  CHECK(view.scope() == Scope::rail);

  // → from the rail: its press goes into the page, and its repeats do not step the slider there; a new press does.
  PageView menu = loaded("graceui", "graceui.menu");
  press(menu, Key::back);
  press(menu, Key::right);
  REQUIRE(menu.focused() == "setting:ui.scale");
  CHECK(held(menu, Key::right).kind == Action::Kind::none);
  CHECK(menu.value("ui.scale").get<double>() == doctest::Approx(1.25));
  press(menu, Key::right);
  held(menu, Key::right);
  CHECK(menu.value("ui.scale").get<double>() == doctest::Approx(1.35));
  // Enter, Esc, a tab or a page: once a press.
  for (const Key key : {Key::activate, Key::back, Key::next_tab, Key::next_page, Key::reset, Key::search}) {
    CHECK(held(menu, key).kind == Action::Kind::none);
  }
  CHECK(menu.scope() == Scope::page);
  CHECK(menu.value("ui.scale").get<double>() == doctest::Approx(1.35));
  // At its bound a repeat's step changes nothing, and sends nothing.
  press(menu, Key::right);
  CHECK(held(menu, Key::right).kind == Action::Kind::command);
  CHECK(held(menu, Key::right).kind == Action::Kind::command);
  CHECK(menu.value("ui.scale").get<double>() == doctest::Approx(1.5));
  CHECK(held(menu, Key::right).kind == Action::Kind::none);
  CHECK(menu.value("ui.scale").get<double>() == doctest::Approx(1.5));

  // A master's list: ↑ ↓ held along it, not from its first row up to its filter bar, nor down into it from the
  // bar, nor → into the detail; in the detail, ↑ held stops at its first stop, short of the chosen row.
  PageView lamps = loaded("demo", "demo.lamps");
  lamps.set_topic("lantern.lamps", kLamps);
  lamps.set_topic("lantern.lamp/harbour-mouth", kHarbour);
  REQUIRE(lamps.focused() == "item:lantern.lamps/harbour-mouth");
  press(lamps, Key::down);
  held(lamps, Key::down);
  CHECK(lamps.focused() == "item:lantern.lamps/old-crane");
  held(lamps, Key::right);
  CHECK(lamps.focused() == "item:lantern.lamps/old-crane");
  for (int i = 0; i < 4; ++i) {
    held(lamps, Key::up);
  }
  CHECK(lamps.focused() == "item:lantern.lamps/harbour-mouth");
  press(lamps, Key::up);
  REQUIRE(lamps.focused() == "filter:master:lantern.lamps/search");
  press(lamps, Key::up);
  press(lamps, Key::down);  // back onto the bar's last stop by a press that stays in the bar
  REQUIRE(lamps.focused() == "filter:master:lantern.lamps/search");
  held(lamps, Key::down);
  CHECK(lamps.focused() == "filter:master:lantern.lamps/search");
  press(lamps, Key::down);
  REQUIRE(lamps.focused() == "item:lantern.lamps/harbour-mouth");
  press(lamps, Key::right);
  REQUIRE(lamps.focused() == "tab:lamp");
  press(lamps, Key::down);
  CHECK(lamps.focused() != "tab:lamp");
  press(lamps, Key::up);
  held(lamps, Key::up);
  CHECK(lamps.focused() == "tab:lamp");
  CHECK(lamps.chosen() == "harbour-mouth");
}

TEST_CASE("master and detail in game: a click on a row chooses it (D215)") {
  PageView view = loaded("demo", "demo.lamps");
  view.set_topic("lantern.lamps", kLamps);
  DisplayList list;
  view.layout(Viewport{}, test::fonts(), list);
  const PageView::Bounds row = view.bounds_of("item:lantern.lamps/fish-steps");
  REQUIRE(row.row.w > 0);
  view.pointer(Pointer{Pointer::Kind::press, row.row.x + 10, row.row.y + 10});
  CHECK(view.chosen() == "fish-steps");
  CHECK(view.focused() == "item:lantern.lamps/fish-steps");
}

namespace {

Json many_lamps(int count) {
  Json rows = Json::array();
  for (int i = 0; i < count; ++i) {
    rows.push_back({{"id", "lamp-" + std::to_string(i)}, {"name", "Lamp " + std::to_string(i)}, {"place", "The wall"}});
  }
  return Json{{"columns", kLamps["columns"]}, {"rows", std::move(rows)}};
}

const Item* text_item(const DisplayList& list, std::string_view words) {
  for (const Item& item : list.items) {
    if (item.shape == Shape::text && std::string_view(list.text).substr(item.text_first, item.text_size) == words) {
      return &item;
    }
  }
  return nullptr;
}

}  // namespace

// The demo's pages with a form and an upload about the chosen lamp on its first tab (1.40, D499).
Json lamp_forms() {
  Json pages = Json::parse(test::space("demo").pages);
  for (Json& p : pages["pages"]) {
    if (p["id"] == "demo.lamps") {
      Json& blocks = p["tabs"][0]["sections"][0]["blocks"];
      blocks.push_back(Json::parse(R"({"kind": "form", "command": "keepers.hire", "submit": "Keep it", "key": "id",
          "fields": [{"id": "says", "label": "What it says", "max": 600, "prose": true}]})"));
      blocks.push_back(Json::parse(R"({"kind": "upload", "command": "keepers.import", "submit": "Add files", "key": "id",
          "several": true})"));
    }
  }
  return pages;
}

TEST_CASE("a form about the chosen row sends its id, and each row keeps its own words and its own refusal (D499)") {
  const auto& s = test::space("demo");
  PageView view;
  std::string why;
  REQUIRE_MESSAGE(view.load(test::decoded<grace::protocol::SpacePages>(lamp_forms().dump()),
                            test::decoded<grace::protocol::SettingsDescription>(s.settings), why), why);
  view.set_topic("lantern.lamps", kLamps);
  REQUIRE(view.open("demo.lamps"));
  const auto click = [&](const std::string& stop) {
    DisplayList list;
    view.layout(Viewport{1920, 2160, 1.0f}, test::fonts(), list);
    const PageView::Bounds at = view.bounds_of(stop);
    const Rect& on = at.control.w > 0 ? at.control : at.row;
    REQUIRE_MESSAGE(on.w > 0, stop);
    view.pointer(Pointer{Pointer::Kind::press, on.x + 10, on.y + 10});
    view.pointer(Pointer{Pointer::Kind::release, on.x + 10, on.y + 10});
    return view.focused() == stop;
  };
  const auto choose = [&](const std::string& row) {
    click("item:lantern.lamps/" + row);
    return view.chosen() == row;
  };
  const auto to_form = [&](const std::string& row) {
    REQUIRE(choose(row));
    return click("field:burning/2@" + row + "/says") && view.editing();
  };
  const std::string first = kLamps["rows"][0]["id"].get<std::string>();
  const std::string second = kLamps["rows"][1]["id"].get<std::string>();
  REQUIRE(to_form(first));
  type(view, "Lit by hand");
  view.edit(EditInput{EditKey::tab});
  REQUIRE(to_form(second));
  CHECK(view.form_value("burning/2@" + second + "/says").empty());
  type(view, "Burns low");
  view.edit(EditInput{EditKey::tab});
  while (view.focused() != "submit:burning/2@" + second && view.focused().rfind("related:", 0) != 0) {
    press(view, Key::down);
  }
  REQUIRE(view.focused() == "submit:burning/2@" + second);
  const Action sent = press(view, Key::activate);
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.args == Json::object({{"says", "Burns low"}, {"id", second}}));
  // The other row chosen before the answer comes: its words stay, and the refusal is not said of it.
  REQUIRE(choose(first));
  view.refused("burning/2@" + second, "No room for more.");
  DisplayList list;
  view.layout(Viewport{}, test::fonts(), list);
  CHECK(list.dump().find("No room for more.") == std::string::npos);
  CHECK(list.dump().find("Lit by hand") != std::string::npos);
  CHECK(list.dump().find("Add files: in the browser view on this PC.") != std::string::npos);
  view.accepted("burning/2@" + second);
  CHECK(view.form_value("burning/2@" + first + "/says") == "Lit by hand");
  CHECK(view.form_value("burning/2@" + second + "/says").empty());
}

TEST_CASE("a block's key and several are refused where they mean nothing (D499)") {
  const auto& s = test::space("demo");
  const auto loads = [&](const Json& pages) {
    PageView view;
    std::string why;
    return view.load(test::decoded<grace::protocol::SpacePages>(pages.dump()),
                     test::decoded<grace::protocol::SettingsDescription>(s.settings), why);
  };
  const auto lamps = [](Json& pages) -> Json& {
    for (Json& p : pages["pages"]) {
      if (p["id"] == "demo.lamps") {
        return p["tabs"][0]["sections"][0]["blocks"];
      }
    }
    return pages;
  };
  Json pages = lamp_forms();
  CHECK(loads(pages));
  lamps(pages)[2]["key"] = "says";  // a field of its own
  CHECK_FALSE(loads(pages));
  pages = lamp_forms();
  lamps(pages)[2]["several"] = true;  // a form is not files
  CHECK_FALSE(loads(pages));
  pages = lamp_forms();
  lamps(pages)[0]["key"] = "id";  // nor are tiles
  CHECK_FALSE(loads(pages));
  pages = lamp_forms();
  for (Json& p : pages["pages"]) {
    if (!p.contains("sections")) {
      continue;
    }
    for (Json& section : p["sections"]) {
      for (Json& block : section["blocks"]) {
        if (block["kind"] == "form") {
          block["key"] = "id";  // a page with no list to choose from
        }
      }
    }
  }
  CHECK_FALSE(loads(pages));
}

TEST_CASE("a long list scrolls in a frame of its own beside its detail, which stays in sight (D382)") {
  PageView view = loaded("demo", "demo.lamps");
  view.set_topic("lantern.lamps", many_lamps(500));
  DisplayList list;
  view.layout(Viewport{}, test::fonts(), list);
  const Item* title = text_item(list, "Lamps");
  REQUIRE(title != nullptr);
  const float title_y = title->rect.y;
  const float tab_y = view.bounds_of("tab:lamp").row.y;
  const std::size_t drawn = list.items.size();
  CHECK(text_item(list, "Lamp 0") != nullptr);
  CHECK(text_item(list, "Lamp 499") == nullptr);  // out of the frame: not drawn at all
  CHECK(drawn < 200);
  // ↓ far along the list: the row focused is in sight, and the page itself hasn't moved.
  for (int i = 0; i < 300; ++i) {
    press(view, Key::down);
  }
  CHECK(view.chosen() == "lamp-300");
  view.layout(Viewport{}, test::fonts(), list);
  const PageView::Bounds row = view.bounds_of("item:lantern.lamps/lamp-300");
  REQUIRE(row.row.w > 0);
  CHECK(row.row.bottom() < 1080 - 36);
  CHECK(text_item(list, "Lamps")->rect.y == title_y);
  CHECK(view.bounds_of("tab:lamp").row.y == tab_y);
  CHECK(list.items.size() < 200);
  // The rows beside it are whole or cut at the frame's edges, never drawn over the list's filters.
  const PageView::Bounds search = view.bounds_of("filter:master:lantern.lamps/search");
  for (int i = 290; i < 310; ++i) {
    const PageView::Bounds other = view.bounds_of("item:lantern.lamps/lamp-" + std::to_string(i));
    CHECK((other.row.w == 0 || other.row.y >= search.row.bottom()));
  }
  // The wheel over the list moves the list alone, to its ends, and it stays there; a key brings the row back.
  view.pointer(Pointer{Pointer::Kind::wheel, row.row.x + 20, row.row.y + 5, -500});
  view.layout(Viewport{}, test::fonts(), list);
  CHECK(text_item(list, "Lamp 499") != nullptr);
  CHECK(view.bounds_of("item:lantern.lamps/lamp-300").row.w == 0);
  CHECK(view.bounds_of("tab:lamp").row.y == tab_y);
  CHECK(view.chosen() == "lamp-300");
  view.layout(Viewport{}, test::fonts(), list);
  CHECK(text_item(list, "Lamp 499") != nullptr);
  press(view, Key::down);
  view.layout(Viewport{}, test::fonts(), list);
  CHECK(view.chosen() == "lamp-301");
  CHECK(view.bounds_of("item:lantern.lamps/lamp-301").row.w > 0);
  // A click on a row in the frame chooses that row.
  view.pointer(Pointer{Pointer::Kind::wheel, row.row.x + 20, row.row.y + 5, 500});
  view.layout(Viewport{}, test::fonts(), list);
  const PageView::Bounds second = view.bounds_of("item:lantern.lamps/lamp-1");
  REQUIRE(second.row.w > 0);
  view.pointer(Pointer{Pointer::Kind::press, second.row.x + 10, second.row.y + 10});
  CHECK(view.chosen() == "lamp-1");
  // The page opened again: its row, chosen last, in sight.
  for (int i = 0; i < 200; ++i) {
    press(view, Key::down);
  }
  view.open("demo.overview");
  view.layout(Viewport{}, test::fonts(), list);
  view.open("demo.lamps");
  view.layout(Viewport{}, test::fonts(), list);
  CHECK(view.chosen() == "lamp-201");
  CHECK(view.bounds_of("item:lantern.lamps/lamp-201").row.w > 0);
}

TEST_CASE("another row's detail is read from its top, and the list stays in sight as the page scrolls (D382)") {
  PageView view = loaded("demo", "demo.lamps");
  view.set_topic("lantern.lamps", many_lamps(500));
  Json lamp = kHarbour;
  for (int i = 0; i < 12; ++i) {
    lamp["facts"]["items"].push_back(Json{{"label", "Note " + std::to_string(i)}, {"value", "What the keeper wrote of it, on that night's page."}});
  }
  view.set_topic("lantern.lamp/lamp-0", lamp);
  const Viewport small{1280, 640, 1.25f};  // the detail longer than the page's room
  DisplayList list;
  view.layout(small, test::fonts(), list);
  const float tab_y = view.bounds_of("tab:lamp").row.y;
  view.pointer(Pointer{Pointer::Kind::wheel, 1200, 400, -50});  // over the detail: the page
  view.layout(small, test::fonts(), list);
  CHECK((view.bounds_of("tab:lamp").row.w == 0 || view.bounds_of("tab:lamp").row.y < tab_y));
  const PageView::Bounds row = view.bounds_of("item:lantern.lamps/lamp-1");
  REQUIRE(row.row.w > 0);  // the list is beside it still
  view.pointer(Pointer{Pointer::Kind::press, row.row.x + 10, row.row.y + 10});
  view.set_topic("lantern.lamp/lamp-1", lamp);
  view.layout(small, test::fonts(), list);
  CHECK(view.chosen() == "lamp-1");
  CHECK(view.bounds_of("tab:lamp").row.w > 0);
  CHECK(view.bounds_of("item:lantern.lamps/lamp-1").row.y == doctest::Approx(row.row.y));  // under the pointer still
}

// The bar at the page's right edge (D495): the last fill whose right edge is within 8 of the display's.
const Item* page_bar(const DisplayList& list, float right) {
  const Item* found = nullptr;
  for (const Item& item : list.items) {
    if (item.shape == Shape::fill && item.rect.w < 12 && item.rect.right() > right - 8 && item.rect.right() < right) {
      found = &item;
    }
  }
  return found;
}

TEST_CASE("a choice's chosen segment stays within the control's border, at any width") {
  PageView view = loaded("graceui", "graceui.menu");  // Table rows starts on its last choice, Compact
  DisplayList list;
  int looked = 0;
  for (const float scale : {1.0f, 1.25f, 1.5f}) {
    for (int width = 1180; width < 1240; ++width) {
      view.layout(Viewport{static_cast<float>(width), 2160, scale}, test::fonts(), list);
      const Rect control = view.bounds_of("setting:ui.menu.table_rows").control;
      REQUIRE(control.w > 0);
      const float edge = std::max(1.0f, std::round(scale));
      for (const Item& item : list.items) {
        if (item.shape == Shape::fill && item.colour == grace::tokens::Colour::ground_3 && item.rect.y > control.y &&
            item.rect.y < control.bottom() && item.rect.x > control.x + control.w / 4) {
          ++looked;
          CHECK(item.rect.right() <= control.right() - edge);
          CHECK(item.rect.right() >= control.right() - edge - 1);
        }
      }
    }
  }
  CHECK(looked == 180);
}

TEST_CASE("the page's scroll bar is dragged, and a press beside its thumb goes there (D495)") {
  PageView view = loaded("graceui", "graceui.menu");
  const Viewport small{1280, 800, 1.5f};
  DisplayList list;
  const auto at = [&](Pointer::Kind kind, float x, float y) {
    const Action done = view.pointer(Pointer{kind, x, y});
    view.layout(small, test::fonts(), list);
    CHECK(done.kind == Action::Kind::none);
  };
  view.layout(small, test::fonts(), list);
  const Item* bar = page_bar(list, 1280);
  REQUIRE(bar != nullptr);
  const Rect rest = bar->rect;
  CHECK(bar->colour == grace::tokens::Colour::edge);
  const std::string focused = view.focused();
  // Under the pointer it is wider and brighter, and nothing has moved.
  at(Pointer::Kind::move, 1276, rest.y + 20);
  bar = page_bar(list, 1280);
  REQUIRE(bar != nullptr);
  CHECK(bar->colour == grace::tokens::Colour::gold);
  CHECK(bar->rect.w > rest.w);
  CHECK(view.scroll() == 0);
  // Held by its thumb: it stays under the pointer wherever that goes, off the bar too, and held at the ends.
  at(Pointer::Kind::press, 1276, rest.y + 20);
  CHECK(view.scroll() == 0);
  at(Pointer::Kind::move, 700, rest.y + 60);
  const float part = view.scroll();
  CHECK(part > 0);
  bar = page_bar(list, 1280);
  REQUIRE(bar != nullptr);
  CHECK(std::abs(bar->rect.y - (rest.y + 40)) <= 1);
  CHECK(bar->colour == grace::tokens::Colour::gold);
  at(Pointer::Kind::move, 700, 5000);
  const float end = view.scroll();
  CHECK(end > part);
  view.layout(small, test::fonts(), list);
  CHECK(view.scroll() == end);  // no further than the wheel's own end
  at(Pointer::Kind::move, 700, rest.y + 60);
  CHECK(view.scroll() == part);
  at(Pointer::Kind::move, 700, -5000);
  CHECK(view.scroll() == 0);
  at(Pointer::Kind::move, 700, rest.y + 60);
  // Let go: the pointer is the page's again.
  at(Pointer::Kind::release, 700, rest.y + 60);
  at(Pointer::Kind::move, 700, rest.y + 300);
  CHECK(view.scroll() == part);
  bar = page_bar(list, 1280);
  REQUIRE(bar != nullptr);
  CHECK(bar->colour == grace::tokens::Colour::edge);
  // Beside the thumb: its middle comes under the pointer, and a drag goes on from there.
  const float middle = rest.y + 40 + rest.h + 30;
  at(Pointer::Kind::press, 1270, middle);
  bar = page_bar(list, 1280);
  REQUIRE(bar != nullptr);
  CHECK(std::abs(bar->rect.y + bar->rect.h / 2 - middle) <= 1);
  const float there = view.scroll();
  at(Pointer::Kind::move, 1270, middle - 30);
  CHECK(view.scroll() < there);
  // The pointer gone (another window in front, the menu closed): let go.
  at(Pointer::Kind::leave, 0, 0);
  const float left = view.scroll();
  at(Pointer::Kind::move, 1270, middle);
  CHECK(view.scroll() == left);
  // The right button is no hold, the focus has not moved, and the end by the wheel is the bar's.
  view.pointer(Pointer{Pointer::Kind::press, 1276, rest.y + 20, 0, 1});
  view.layout(small, test::fonts(), list);
  CHECK(view.scroll() == left);
  CHECK(view.focused() == focused);
  view.pointer(Pointer{Pointer::Kind::wheel, 700, 400, -500});
  view.layout(small, test::fonts(), list);
  view.layout(small, test::fonts(), list);
  CHECK(view.scroll() == end);
  // A key brings the focus back into sight, as after the wheel.
  press(view, Key::down);
  view.layout(small, test::fonts(), list);
  CHECK(view.bounds_of(view.focused()).row.w > 0);
}

TEST_CASE("a page that fits has no scroll bar, and a press at its right edge is the page's (D495)") {
  PageView view = loaded("demo", "demo.behaviour");
  DisplayList list;
  view.layout(Viewport{2560, 4000, 1.0f}, test::fonts(), list);
  CHECK(page_bar(list, 2560) == nullptr);
  view.pointer(Pointer{Pointer::Kind::press, 2554, 2000});
  view.pointer(Pointer{Pointer::Kind::move, 2554, 3000});
  view.layout(Viewport{2560, 4000, 1.0f}, test::fonts(), list);
  CHECK(view.scroll() == 0);
}

TEST_CASE("a long list's own scroll bar is dragged from its first row to its last, and the page stays (D495)") {
  PageView view = loaded("demo", "demo.lamps");
  view.set_topic("lantern.lamps", many_lamps(500));
  DisplayList list;
  view.layout(Viewport{}, test::fonts(), list);
  const PageView::Bounds row = view.bounds_of("item:lantern.lamps/lamp-1");
  REQUIRE(row.row.w > 0);
  const float tab_y = view.bounds_of("tab:lamp").row.y;
  const float x = row.row.right() - 4;  // the bar's lane is at the list's right edge, over its rows
  const Item* bar = nullptr;
  for (const Item& item : list.items) {
    if (item.shape == Shape::fill && item.rect.w < 6 && item.rect.h >= 20 && std::abs(item.rect.right() - x) < 24 &&
        item.colour == grace::tokens::Colour::edge) {
      bar = &item;
    }
  }
  REQUIRE(bar != nullptr);
  const float thumb_x = bar->rect.x + 1;
  const std::string chosen = view.chosen();
  view.pointer(Pointer{Pointer::Kind::press, thumb_x, bar->rect.y + 4});
  view.pointer(Pointer{Pointer::Kind::move, thumb_x - 40, 5000});
  view.layout(Viewport{}, test::fonts(), list);
  CHECK(text_item(list, "Lamp 499") != nullptr);
  CHECK(view.bounds_of("tab:lamp").row.y == tab_y);
  CHECK(view.scroll() == 0);
  CHECK(view.chosen() == chosen);
  view.pointer(Pointer{Pointer::Kind::move, thumb_x, -5000});
  view.layout(Viewport{}, test::fonts(), list);
  CHECK(text_item(list, "Lamp 0") != nullptr);
  CHECK(text_item(list, "Lamp 499") == nullptr);
  view.pointer(Pointer{Pointer::Kind::release, thumb_x, 400});
  view.pointer(Pointer{Pointer::Kind::press, row.row.x + 10, row.row.y + 10});  // a row takes a click as before
  CHECK(view.chosen() == "lamp-1");
}

TEST_CASE("↑ and ↓ read past a long table whose rows are no stops, and nothing out of sight is pressed (D383)") {
  PageView view = loaded("demo", "demo.keepers");
  Json keepers = kKeepers;
  // No row takes an action, so that the table has no stops, and it is far longer than the page's room.
  Json rows = Json::array();
  for (int i = 0; i < 120; ++i) {
    rows.push_back({{"name", "Keeper " + std::to_string(i)}, {"watch", "Night"}});
  }
  keepers["rows"] = std::move(rows);
  view.set_topic("lantern.keepers", keepers);
  DisplayList list;
  const auto lay = [&] { view.layout(Viewport{}, test::fonts(), list); };
  const auto sight = [&](std::string_view words) {
    const Item* item = text_item(list, words);
    return item != nullptr && item->rect.y >= 60 && item->rect.bottom() <= 1080 - 36;
  };
  lay();
  press(view, Key::up);  // the page opens on its first control: its label above it, the first stop
  lay();
  // ↓ from stop to stop down the page: every row has been in sight by the time focus is past them.
  std::vector<bool> read(120, false);
  std::string was;
  std::vector<std::string> stops;
  for (int i = 0; i < 200; ++i) {
    for (int k = 0; k < 120; ++k) {
      read[static_cast<std::size_t>(k)] = read[static_cast<std::size_t>(k)] || sight("Keeper " + std::to_string(k));
    }
    if (view.focused() != was) {
      was = view.focused();
      stops.push_back(was);
    }
    press(view, Key::down);
    lay();
  }
  CHECK(std::count(read.begin(), read.end(), true) == 120);
  const float end = view.scroll();
  press(view, Key::down);  // the page's end: ↓ stays there
  lay();
  CHECK(view.scroll() == end);
  // ↑ all the way back meets the same stops, and the page's top again.
  std::vector<std::string> back{view.focused()};
  for (int i = 0; i < 200; ++i) {
    press(view, Key::up);
    lay();
    if (view.focused() != back.back()) {
      back.push_back(view.focused());
    }
  }
  std::reverse(back.begin(), back.end());
  const auto joined = [](const std::vector<std::string>& names) {
    std::string out;
    for (const std::string& name : names) {
      out += name + "\n";
    }
    return out;
  };
  CHECK(joined(back) == joined(stops));
  CHECK(view.scroll() == 0);
  // Read on from a control: Enter brings it back in sight and presses nothing; the next press is its own.
  bool read_from = false;
  for (int i = 0; i < 200 && !read_from; ++i) {
    const std::string from = view.focused();
    const float at = view.scroll();
    press(view, Key::down);
    lay();
    read_from = view.focused() == from && view.scroll() > at && view.bounds_of(from).row.w == 0;
  }
  REQUIRE(read_from);
  const std::string left = view.focused();
  CHECK(press(view, Key::activate).kind == Action::Kind::none);
  lay();
  CHECK(view.focused() == left);
  CHECK(view.bounds_of(left).row.w > 0);
}

TEST_CASE("the page's end past its last stop, and its top before its first: ↓ and ↑ stay there (D383)") {
  PageView view = demo_edited([](Json& pages) {  // the table last: nothing takes focus after its rows
    for (Json& page : pages["pages"]) {
      if (page["id"] == "demo.keepers") {
        page["related"] = Json::array();
        std::rotate(page["sections"].begin(), page["sections"].begin() + 1, page["sections"].end());
      }
    }
  }, "demo.keepers");
  Json keepers = kKeepers;
  keepers["rows"] = Json::array();
  for (int i = 0; i < 200; ++i) {
    keepers["rows"].push_back({{"name", "Keeper " + std::to_string(i)}});
  }
  view.set_topic("lantern.keepers", keepers);
  view.set_topic("lantern.oils", kOils);  // no order on its way: that section is not there (D443)
  DisplayList list;
  const auto lay = [&] { view.layout(Viewport{}, test::fonts(), list); };
  lay();
  for (const Key key : {Key::down, Key::up}) {
    for (int i = 0; i < 300; ++i) {
      press(view, key);
      lay();
    }
    const float there = view.scroll();
    const std::string on = view.focused();
    CHECK((key == Key::down ? there > 1000 : there == 0));
    for (int i = 0; i < 3; ++i) {
      press(view, key);
      lay();
      CHECK(view.scroll() == there);
      CHECK(view.focused() == on);
    }
  }
}

TEST_CASE("a table's column labels stay at the page's top while its rows go by, covering nothing in use (D384)") {
  PageView view = loaded("demo", "demo.keepers");
  Json keepers = kKeepers;
  Json rows = Json::array();
  for (int i = 0; i < 80; ++i) {
    Json row = kKeepers["rows"][0];
    row["id"] = "k" + std::to_string(i);
    row["name"] = "Keeper " + std::to_string(i);
    rows.push_back(std::move(row));
  }
  keepers["rows"] = std::move(rows);
  view.set_topic("lantern.keepers", keepers);
  const std::string label = keepers["columns"][0]["label"].get<std::string>();
  DisplayList list;
  const auto lay = [&] { view.layout(Viewport{}, test::fonts(), list); };
  lay();
  const Item* head = text_item(list, label);
  REQUIRE(head != nullptr);
  const float in_place = head->rect.y;
  for (int i = 0; i < 400 && view.focused().find("/k60/") == std::string::npos; ++i) {
    press(view, Key::down);
    lay();
  }
  REQUIRE(view.focused().find("/k60/") != std::string::npos);
  head = text_item(list, label);
  REQUIRE(head != nullptr);
  CHECK(head->rect.y < in_place);  // at the page's top, whatever the scroll
  const float stuck = head->rect.y;
  const float under = head->rect.bottom();
  // ↑ along the rows: the focused one is always below the labels, and they do not move.
  for (int i = 0; i < 30; ++i) {
    press(view, Key::up);
    lay();
    const PageView::Bounds at = view.bounds_of(view.focused());
    REQUIRE(at.row.w > 0);
    CHECK(at.row.y >= under);
    CHECK(text_item(list, label)->rect.y == stuck);
  }
  // A press on the labels is on nothing: what they cover takes none.
  for (float x = 300; x < 1900; x += 10) {
    CHECK(view.pointer(Pointer{Pointer::Kind::press, x, stuck + 4}).kind == Action::Kind::none);
  }
}

TEST_CASE("a random walk over long lists and tables: from anywhere, ↓ and ↑ reach the page's ends (D382 to D384)") {
  std::minstd_rand random(20261222);
  const auto below = [&](std::uint32_t n) { return static_cast<std::uint32_t>(random() % n); };
  for (const char* page : {"demo.keepers", "demo.lamps", "demo.handbook", "demo.log"}) {
    PageView view = loaded("demo", page);
    DisplayList list;
    Viewport viewport{};
    const auto lay = [&] { view.layout(viewport, test::fonts(), list); };
    const auto rows_of = [&] {
      const int count = std::array<int, 6>{0, 1, 3, 12, 60, 300}[below(6)];
      Json rows = Json::array();
      for (int i = 0; i < count; ++i) {
        Json row = kKeepers["rows"][below(4)];
        row["id"] = "k" + std::to_string(i);
        row["place"] = below(5) == 0 ? "A long way along the wall, past the steps and the crane and the net loft" : "Near";
        rows.push_back(std::move(row));
      }
      return rows;
    };
    for (int step = 0; step < 700; ++step) {
      switch (below(12)) {
        case 0: {
          Json body = below(2) == 0 ? kKeepers : kLamps;
          body["rows"] = rows_of();
          view.set_topic(std::string_view(page) == "demo.keepers" ? "lantern.keepers" : "lantern.lamps", body);
          break;
        }
        case 1:
          viewport = Viewport{std::array<float, 3>{1920, 1280, 2560}[below(3)], std::array<float, 4>{1080, 640, 400, 1440}[below(4)],
                              std::array<float, 3>{1.25f, 1.0f, 1.9f}[below(3)]};
          break;
        case 2:
        case 3:
          view.pointer(Pointer{Pointer::Kind::wheel, static_cast<float>(below(1920)), static_cast<float>(below(1080)),
                               static_cast<float>(below(41)) - 20.0f});
          break;
        case 4:
          view.pointer(Pointer{Pointer::Kind::press, static_cast<float>(below(1920)), static_cast<float>(below(1080))});
          break;
        default:
          press(view, std::array<Key, 9>{Key::down, Key::down, Key::down, Key::up, Key::up, Key::right, Key::left,
                                         Key::scroll_down, Key::back}[below(9)]);
      }
      if (std::string_view(view.page()) != page) {
        view.open(page);
      }
      if (below(3) != 0) {
        lay();  // presses may come before one
      }
    }
    // From wherever that left it, on the page: ↓ to its end and ↑ to its top, each press moving something until then.
    view.open(page);
    press(view, Key::right);
    lay();
    for (const Key key : {Key::down, Key::up}) {
      int presses = 0;
      for (std::string was; presses < 3000; ++presses) {
        const std::string now = view.focused() + "@" + std::to_string(view.scroll());
        if (now == was) {
          break;
        }
        was = now;
        press(view, key);
        lay();
      }
      CHECK(presses < 3000);
    }
  }
}

TEST_CASE("a slow command's control reads Working… and takes no press until its answer comes (D216)") {
  PageView view = loaded("demo", "demo.keepers");
  REQUIRE(move_to(view, "section-action:oil/order"));
  const Action sent = press(view, Key::activate);
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.name == "oil.order");
  CHECK(view.running("section-action:oil/order"));
  DisplayList waiting;
  view.layout(Viewport{}, test::fonts(), waiting);
  CHECK(waiting.dump().find("\"Working…\"") != std::string::npos);
  CHECK(press(view, Key::activate).kind == Action::Kind::none);  // no second press while it waits
  view.finished("oil.order");
  CHECK_FALSE(view.running("section-action:oil/order"));
  DisplayList done;
  view.layout(Viewport{}, test::fonts(), done);
  CHECK(done.dump().find("\"Order oil\"") != std::string::npos);
  // A command the space does not name slow leaves nothing waiting.
  PageView other = loaded("demo", "demo.keepers");
  REQUIRE(move_to(other, "submit:hire/0"));
  REQUIRE(press(other, Key::activate).kind == Action::Kind::command);
  CHECK_FALSE(other.running("submit:hire/0"));
}

TEST_CASE("Ctrl+C and Ctrl+X put a field's selection aside for the clipboard; a paste is one paragraph (G38 (a))") {
  PageView view = loaded("demo", "demo.keepers");
  move_to(view, "field:hire/0/post");
  press(view, Key::activate);
  view.pasted("Harbour\r\nwall");
  CHECK(view.form_value("hire/0/post") == "Harbour wall");
  view.edit(EditInput{EditKey::left, true, true});  // Ctrl+Shift+←: the word
  view.edit(EditInput{EditKey::cut});
  std::string clipboard;
  REQUIRE(view.take_clipboard(clipboard));
  CHECK(clipboard == "wall");
  CHECK(view.form_value("hire/0/post") == "Harbour ");
  CHECK_FALSE(view.take_clipboard(clipboard));  // taken once
}

TEST_CASE("a section's chip, live status and own actions: drawn in its head, a destructive one after its second press (D202)") {
  PageView view = loaded("demo", "demo.keepers");
  const auto topics = view.component_topics();
  CHECK(std::find(topics.begin(), topics.end(), "lantern.oils") != topics.end());
  DisplayList before;
  view.layout(Viewport{}, test::fonts(), before);
  CHECK(before.dump().find("\"store\"") != std::string::npos);  // the chip
  CHECK(before.dump().find("\"Low\"") == std::string::npos);    // no status before its topic speaks (invariant 2)
  view.set_topic("lantern.oils", Json::parse(R"({"choices": [], "stock": {"word": "Low", "tone": "ember"}})"));
  DisplayList after;
  view.layout(Viewport{}, test::fonts(), after);
  CHECK(after.dump().find("\"Low\"") != std::string::npos);
  CHECK(after.dump().find("circle  ember") != std::string::npos);
  for (int i = 0; i < 12 && view.focused() != "section-action:roster/dismiss_all"; ++i) {
    press(view, Key::up);
  }
  REQUIRE(view.focused() == "section-action:roster/dismiss_all");
  for (const std::int64_t now : {4000, 4300, 5000}) {  // what the page draws and nobody published is waited for (D437)
    view.tick(now);
    view.layout(Viewport{}, test::fonts(), after);
  }
  CHECK_FALSE(view.timed());
  CHECK(press(view, Key::activate).kind == Action::Kind::none);  // it asks first
  // Its confirmation waits 1 s (D274): its words at once, greyed, and a press before then does nothing.
  CHECK(view.timed());
  CHECK(view.next_due() == 6000);  // when the host wakes to draw it counting
  DisplayList waiting;
  view.layout(Viewport{}, test::fonts(), waiting);
  const auto line_of = [](const std::string& dump, std::string_view words) {
    const std::size_t at = dump.find(words);
    if (at == std::string::npos) {
      return std::string();
    }
    const std::size_t from = dump.rfind('\n', at);
    return dump.substr(from == std::string::npos ? 0 : from + 1, dump.find('\n', at) - (from == std::string::npos ? 0 : from + 1));
  };
  CHECK(line_of(waiting.dump(), "Press again to confirm").find(" a128") != std::string::npos);
  CHECK_FALSE(view.tick(5999));
  CHECK(press(view, Key::activate).kind == Action::Kind::none);
  CHECK(view.focused() == "section-action:roster/dismiss_all");
  CHECK(view.tick(6000));  // it counts now: drawn live, and no longer greyed
  CHECK_FALSE(view.timed());
  CHECK(view.next_due() == 0);
  DisplayList armed;
  view.layout(Viewport{}, test::fonts(), armed);
  REQUIRE_FALSE(line_of(armed.dump(), "Press again to confirm").empty());
  CHECK(line_of(armed.dump(), "Press again to confirm").find(" a128") == std::string::npos);
  const Action sent = press(view, Key::activate);
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.name == "keepers.dismiss_all");
  CHECK(sent.command.args == Json::object({{"confirm", true}}));
  for (int i = 0; i < 20 && view.focused() != "section-action:oil/order"; ++i) {
    press(view, Key::down);
  }
  REQUIRE(view.focused() == "section-action:oil/order");
  const Action order = press(view, Key::activate);  // not destructive: at once
  CHECK(order.command.name == "oil.order");
  CHECK(order.command.args == Json::object());
}

namespace {

Json hotkeys_body() {
  return {{"columns", Json::array({{{"id", "mod"}, {"label", "Mod"}},
                                   {{"id", "action"}, {"label", "Action"}},
                                   {{"id", "key"}, {"label", "Key"}},
                                   {{"id", "chord"}, {"label", "Pad chord"}},
                                   {{"id", "state"}, {"label", "State"}}})},
          {"rows", Json::array({{{"id", ""}, {"mod", "GraceUI"}, {"action", "Open the menu"}, {"key", "F5"},
                                 {"chord", "No pad chord"}, {"state", "Bound"}},
                                {{"id", "tide-charts/tide-table"}, {"mod", "Tide Charts"},
                                 {"action", "Show the tide table"}, {"key", "Ctrl+T"},
                                 {"chord", "D-pad Down, then A"}, {"state", "Bound"}},
                                {{"id", "quiet-camp/pitch-tent"}, {"mod", "Quiet Camp"}, {"action", "Pitch the tent"},
                                 {"key", "No key"}, {"chord", "No pad chord"},
                                 {"state", "Unbound: no key or pad chord"}}})}};
}

// Focus moved down the page to `id` (a focus name, "row:…" or "setting:…"); false if never reached.
bool focus_on(PageView& view, std::string_view id) {
  for (int i = 0; i < 64 && view.focused() != id; ++i) {
    press(view, Key::down);
  }
  return view.focused() == id;
}

}  // namespace

TEST_CASE("the Hotkeys page in game (D206): the menu's key, and every hotkey with its chord, the menu's row without "
          "actions") {
  PageView view = loaded("graceui", "graceui.hotkeys");
  view.set_increment("0.2");
  REQUIRE(view.present("graceui.hotkeys"));
  view.set_topic("graceui.hotkeys", hotkeys_body());
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
  const std::string dump = list.dump();
  // A row's cells, each in its column's slot (D260), in order along the row.
  const std::size_t key_at = dump.find("\"Ctrl+T\"");
  const std::size_t chord_at = dump.find("\"D-pad Down, then A\"");
  const std::size_t bound_at = dump.find("\"Bound\"", chord_at);
  CHECK(key_at != std::string::npos);
  CHECK(chord_at > key_at);
  CHECK(bound_at > chord_at);
  CHECK(dump.find("\"No pad chord\"") != std::string::npos);
  CHECK(dump.find("Later version") == std::string::npos);  // the menu's key is live since D208
  CHECK(dump.find("Change key") != std::string::npos);
  view.open("graceui.hotkeys");
  CHECK(view.focused() == "setting:hotkeys.menu");  // the body's first control; the page's action above it (D262)
  REQUIRE(focus_on(view, "setting:hotkeys.menu"));
  // The menu's own row (no id) takes no row actions: the first row stop after it is Tide Charts'.
  for (int i = 0; i < 8 && view.focused().rfind("row:", 0) != 0; ++i) {
    press(view, Key::down);
  }
  CHECK(view.focused() == "row:graceui.hotkeys/tide-charts/tide-table/key");
  golden("hotkeys-1920x1080.txt", dump);
}

namespace {

// A built-in space's fixture topics (fixtures/<id>/topics.json), each set as its space would publish it, so that its
// tables, filters, documents and editors are drawn.
void with_fixture_topics(PageView& view, std::string_view id) {
  std::ifstream file(std::string(GRACE_FIXTURES) + "/" + std::string(id) + "/topics.json");
  REQUIRE(file);
  std::stringstream text;
  text << file.rdbuf();
  const Json topics = Json::parse(text.str());  // kept: items() refers into it
  for (const auto& [topic, body] : topics.items()) {
    view.set_topic(topic, body);
  }
}

}  // namespace

TEST_CASE("a row's key captured in game: the next key, sent with the row's key; a taken one asked, then moved (D209)") {
  PageView view = loaded("graceui", "graceui.hotkeys");
  view.set_increment("0.2");
  view.set_topic("graceui.hotkeys", hotkeys_body());
  view.open("graceui.hotkeys");
  REQUIRE(focus_on(view, "row:graceui.hotkeys/tide-charts/tide-table/key"));
  CHECK(press(view, Key::activate).kind == Action::Kind::none);
  REQUIRE(view.capture_open());
  CHECK(view.awaiting_key());
  CHECK(press(view, Key::down).kind == Action::Kind::none);  // the menu's own keys do nothing meanwhile
  Action sent = view.captured("F9");
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.space == "graceui");
  CHECK(sent.command.name == "hotkeys.key");
  CHECK(sent.command.args == Json::object({{"id", "tide-charts/tide-table"}, {"value", "F9"}}));
  CHECK_FALSE(view.awaiting_key());
  view.capture_answered(false, true, "F9 is Quiet Camp's Pitch the tent. Use it here, and leave that one with no key?");
  DisplayList asking;
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), asking);
  CHECK(asking.dump().find("Quiet Camp's Pitch the tent") != std::string::npos);
  CHECK(view.footer().find("Enter  Use it here") != std::string::npos);
  CHECK(asking.dump().find("\"Use it here\"") != std::string::npos);  // in the modal's card too, by its key cap
  golden("hotkeys-asking-1920x1080.txt", asking.dump());
  const Action moved = press(view, Key::activate);
  REQUIRE(moved.kind == Action::Kind::command);
  CHECK(moved.command.args == Json::object({{"id", "tide-charts/tide-table"}, {"value", "F9"}, {"confirm", true}}));
  view.capture_answered(true, false, "");
  CHECK_FALSE(view.capture_open());

  // Backspace leaves a row's hotkey with no key; a refusal's words show and the capture waits again; Escape cancels.
  REQUIRE(focus_on(view, "row:graceui.hotkeys/tide-charts/tide-table/key"));
  press(view, Key::activate);
  const Action cleared = view.captured("Backspace");
  CHECK(cleared.command.args["value"] == "");
  view.capture_answered(false, false, "That hotkey has gone.");
  CHECK(view.awaiting_key());
  DisplayList refused;
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), refused);
  CHECK(refused.dump().find("That hotkey has gone.") != std::string::npos);
  press(view, Key::back);
  CHECK_FALSE(view.capture_open());
  CHECK(view.captured("F9").kind == Action::Kind::none);  // nothing waits now
}

TEST_CASE("a pad chord chosen in game with two pickers; R leaves none (D209)") {
  PageView view = loaded("graceui", "graceui.hotkeys");
  view.set_increment("0.2");
  view.set_topic("graceui.hotkeys", hotkeys_body());
  view.open("graceui.hotkeys");
  REQUIRE(focus_on(view, "row:graceui.hotkeys/quiet-camp/pitch-tent/chord"));
  press(view, Key::activate);
  REQUIRE(view.capture_open());
  CHECK_FALSE(view.awaiting_key());  // the pickers take the menu's own keys
  DisplayList open;
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), open);
  CHECK(open.dump().find("←  D-pad Up  →") != std::string::npos);
  CHECK(open.dump().find("←  View  →") != std::string::npos);
  golden("hotkeys-chord-1920x1080.txt", open.dump());
  press(view, Key::right);  // the button held first: D-pad Down
  press(view, Key::down);
  press(view, Key::left);  // then pressed: RS, before View
  const Action used = press(view, Key::activate);
  REQUIRE(used.kind == Action::Kind::command);
  CHECK(used.command.name == "hotkeys.chord");
  CHECK(used.command.args == Json::object({{"id", "quiet-camp/pitch-tent"}, {"value", (0x0002u << 16) | 0x0080u}}));
  view.capture_answered(true, false, "");
  REQUIRE(focus_on(view, "row:graceui.hotkeys/quiet-camp/pitch-tent/chord"));
  press(view, Key::activate);
  for (int i = 0; i < 12; ++i) {
    press(view, Key::right);  // the button held first round to View, the same as the second: refused in words
  }
  CHECK(press(view, Key::activate).kind == Action::Kind::none);
  DisplayList same;
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), same);
  CHECK(same.dump().find("Choose two different buttons.") != std::string::npos);
  const Action none = press(view, Key::reset);
  REQUIRE(none.kind == Action::Kind::command);
  CHECK(none.command.args["value"] == 0);
}

TEST_CASE("the menu's key captured in game: one key, sent as its setting (D209)") {
  PageView view = loaded("graceui", "graceui.hotkeys");
  view.set_increment("0.2");
  view.open("graceui.hotkeys");
  REQUIRE(focus_on(view, "setting:hotkeys.menu"));
  press(view, Key::activate);
  REQUIRE(view.awaiting_key());
  const Action sent = view.captured("F6");
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.name == "settings.set");
  CHECK(sent.command.args == Json::object({{"key", "hotkeys.menu"}, {"value", "F6"}}));
  view.capture_answered(false, false, "The menu's key takes no Ctrl, Shift or Alt.");
  CHECK(view.awaiting_key());
  CHECK(view.captured("Backspace").command.args["value"] == "Backspace");  // a setting's capture keeps Backspace
}

namespace {

// The demo's note on the harbour mouth lamp, and its oils, from the space's fixtures (D217).
Json demo_topic(std::string_view id) {
  std::ifstream file(std::string(GRACE_VIEW_GOLDEN) + "/../../../../fixtures/demo/topics.json");
  const Json all = Json::parse(file);
  return all.at(std::string(id));
}

// The Lamps page on its Your notes tab, the harbour mouth chosen and its note published.
PageView notes_view() {
  PageView view = loaded("demo", "demo.lamps");
  view.set_topic("lantern.lamps", kLamps);
  view.set_topic("lantern.lamp/harbour-mouth", kHarbour);
  view.set_topic("lantern.oils", demo_topic("lantern.oils"));
  view.set_topic("lantern.note/harbour-mouth", demo_topic("lantern.note/harbour-mouth"));
  press(view, Key::right);  // into the detail
  press(view, Key::next_tab);
  press(view, Key::next_tab);
  REQUIRE(view.focused() == "tab:yours");
  return view;
}

grace::protocol::Result answer(const char* body) {
  grace::protocol::Result r;
  r.ok = true;
  r.body = Json::parse(body);
  return r;
}

const grace::view::EditorState& note_state(const PageView& view) {
  const grace::view::EditorState* st = view.editor_state("lantern.note/harbour-mouth");
  REQUIRE(st != nullptr);
  return *st;
}

}  // namespace

TEST_CASE("an editor's document with no fields is its words alone: no buttons, no draft, nothing to focus (D385)") {
  PageView view = notes_view();
  const auto drawn = [&] {
    DisplayList list;
    view.layout(Viewport{}, test::fonts(), list);
    return list.dump();
  };
  CHECK(drawn().find("\"Save\"") != std::string::npos);
  view.set_topic("lantern.note/harbour-mouth", Json::parse(R"({"target": "harbour-mouth", "rev": 9, "fields": [],
    "state": {"word": "No notes here", "tone": "mute", "line": "This lamp is the harbour's own."}})"));
  std::string dump = drawn();
  CHECK(dump.find("\"No notes here\"") != std::string::npos);
  CHECK(dump.find("\"This lamp is the harbour's own.\"") != std::string::npos);
  for (const char* words : {"\"Save\"", "\"Check\"", "\"Restore the previous version\"", "\"Reset all\"", "\"Draft\""}) {
    CHECK(dump.find(words) == std::string::npos);
  }
  for (int i = 0; i < 12; ++i) {
    press(view, Key::down);
    CHECK(view.focused().rfind("editor:", 0) != 0);
  }
  // Its fields published again: its buttons with them.
  view.set_topic("lantern.note/harbour-mouth", demo_topic("lantern.note/harbour-mouth"));
  CHECK(drawn().find("\"Save\"") != std::string::npos);
}

TEST_CASE("the editor in game: its document drawn, its stops in order, and Save sends it with its revision (D217)") {
  PageView view = notes_view();
  CHECK(watches(view, "lantern.note/harbour-mouth"));  // the editor's family, for the chosen row
  CHECK(watches(view, "lantern.oils"));                // a pick's choices, once the document names them
  DisplayList list;
  view.layout(Viewport{}, test::fonts(), list);
  const std::string dump = list.dump();
  for (const char* words : {"\"Saved\"", "\"Save\"", "\"Check\"", "\"Restore the previous version\"", "\"Reset all\"",
                            "\"Your rough notes\"", "\"0 / 400\"", "\"Draft\"", "\"Short name\"", "\"10 / 24\"",
                            "\"Mouth lamp\"", "\"19 / 35 words\"", "\"Never let it gutter\"",
                            "\"Locked: Written by hand: change it in the file.\"", "\"In a storm\"", "\"Plain\"",
                            "\"Rapeseed oil\"", "\"12\"", "\"Off\"", "\"Harbour mouth, on the first evening\"",
                            "\"The demo's own: A green lamp at the end of the wall.\"", "\"+ Add\""}) {
    CHECK_MESSAGE(dump.find(words) != std::string::npos, words);
  }
  CHECK(dump.find("Unsaved") == std::string::npos);
  golden("editor-1920x1080.txt", dump);
  // The stops, top to bottom: its buttons, the draft's notes and button, then each field (a list's items and Add).
  std::vector<std::string> stops;
  for (int i = 0; i < 40; ++i) {
    press(view, Key::down);
    if (view.focused().rfind("editor:", 0) == 0 &&
        (stops.empty() || stops.back() != view.focused())) {
      stops.push_back(view.focused());
    }
  }
  const std::vector<std::string> want = {
      "editor:your_notes/0/save",          "editor:your_notes/0/check",          "editor:your_notes/0/restore",
      "editor:your_notes/0/reset",         "editor:your_notes/0/notes",          "editor:your_notes/0/draft",
      "editor:your_notes/0/f/brief",       "editor:your_notes/0/f/public.summary", "editor:your_notes/0/i/sayings/0",
      "editor:your_notes/0/i/sayings/1",   "editor:your_notes/0/i/sayings/2",    "editor:your_notes/0/add/sayings",
      "editor:your_notes/0/i/watch/0",     "editor:your_notes/0/add/watch",      "editor:your_notes/0/f/register",
      "editor:your_notes/0/f/oil",         "editor:your_notes/0/f/words_max",    "editor:your_notes/0/f/lit_at_dawn"};
  CHECK(stops == want);
  // Save: the document as published, every field but the shown one, its locked item and its keys sent back.
  PageView fresh = notes_view();
  REQUIRE(move_to(fresh, "editor:your_notes/0/save"));
  const Action save = press(fresh, Key::activate);
  REQUIRE(save.kind == Action::Kind::command);
  CHECK(save.command.name == "note.save");
  CHECK(save.command.args["target"] == "harbour-mouth");
  CHECK(save.command.args["rev"] == 1);
  const Json& doc = save.command.args["doc"];
  CHECK_FALSE(doc.contains("met"));
  CHECK(doc["brief"] == "Mouth lamp");
  CHECK(doc["sayings"][1] == Json::parse(R"({"text": "Green for going home", "key": "s2"})"));
  CHECK(doc["sayings"][2]["locked"] == "Written by hand: change it in the file.");
  CHECK(doc["watch"][0]["text"] == "Trimmed short");
  CHECK(doc["watch"][0]["choice"] == "storm");
  CHECK(doc["watch"][0]["key"] == "w1");
  CHECK(doc["words_max"] == 12);
  CHECK(doc["lit_at_dawn"] == false);
}

TEST_CASE("the editor in game: a line typed is an unsaved edit, kept when the menu closes; R undoes it (D217, G38 (2))") {
  PageView view = notes_view();
  REQUIRE(move_to(view, "editor:your_notes/0/f/brief"));
  press(view, Key::activate);
  REQUIRE(view.editing());
  type(view, "s of the wall, and more");  // the room is 24 characters: the rest is not typed
  view.cancel_confirmation();  // the menu's close routine
  CHECK_FALSE(view.editing());
  REQUIRE(note_state(view).edits.count("brief") == 1);
  CHECK(note_state(view).edits.at("brief") == "Mouth lamps of the wall,");
  DisplayList list;
  view.layout(Viewport{}, test::fonts(), list);
  CHECK(list.dump().find("\"Unsaved changes\"") != std::string::npos);
  CHECK(list.dump().find("\"Unsaved\"") != std::string::npos);
  CHECK(list.dump().find("\"24 / 24\"") != std::string::npos);
  // Save sends the edit, over the revision it was made on.
  for (int i = 0; i < 12 && view.focused() != "editor:your_notes/0/save"; ++i) {
    press(view, Key::up);
  }
  const Action save = press(view, Key::activate);
  REQUIRE(save.kind == Action::Kind::command);
  CHECK(save.command.args["doc"]["brief"] == "Mouth lamps of the wall,");
  CHECK(save.command.args["rev"] == 1);
  REQUIRE(move_to(view, "editor:your_notes/0/f/brief"));
  press(view, Key::reset);
  CHECK(note_state(view).edits.empty());
  // A field that may be unset: R leaves it to the space, "not set here", sent as null.
  REQUIRE(move_to(view, "editor:your_notes/0/f/public.summary"));
  press(view, Key::reset);
  CHECK(note_state(view).edits.at("public.summary").is_null());
  DisplayList unset;
  view.layout(Viewport{}, test::fonts(), unset);
  CHECK(unset.dump().find("\"Not set here\"") != std::string::npos);
  press(view, Key::reset);  // and again: the edit undone, as published
  CHECK(note_state(view).edits.empty());
}

TEST_CASE("the editor in game: a list's items added, edited, moved and removed; a locked one stays (D217)") {
  PageView view = notes_view();
  REQUIRE(move_to(view, "editor:your_notes/0/add/sayings"));
  press(view, Key::activate);
  REQUIRE(view.editing());
  CHECK(view.focused() == "editor:your_notes/0/i/sayings/3");
  type(view, "Trim it at dusk");
  view.edit(EditInput{EditKey::enter});
  CHECK_FALSE(view.editing());
  const auto sayings = [&] { return note_state(view).edits.at("sayings"); };
  REQUIRE(sayings().size() == 4);
  CHECK(sayings()[3] == "Trim it at dusk");
  // Four is its most: no Add now.
  press(view, Key::down);
  CHECK(view.focused() == "editor:your_notes/0/i/watch/0");
  press(view, Key::up);
  // Shift+↑: the item moves up, past the locked one, focus with it.
  press(view, Key::up, true);
  CHECK(view.focused() == "editor:your_notes/0/i/sayings/2");
  CHECK(sayings()[2] == "Trim it at dusk");
  CHECK(sayings()[3]["key"] == "s3");
  // R on the locked item does nothing; on another it removes it.
  press(view, Key::down);
  press(view, Key::reset);
  CHECK(sayings().size() == 4);
  REQUIRE(move_to(view, "editor:your_notes/0/add/sayings") == false);  // none while there are four
  // An item added and left empty goes again.
  PageView other = notes_view();
  REQUIRE(move_to(other, "editor:your_notes/0/i/sayings/0"));
  press(other, Key::reset);
  CHECK(note_state(other).edits.at("sayings").size() == 2);
  REQUIRE(move_to(other, "editor:your_notes/0/add/sayings"));
  press(other, Key::activate);
  other.edit(EditInput{EditKey::escape});
  CHECK(note_state(other).edits.at("sayings").size() == 2);
  // An item's choice: ← → through the field's choices.
  REQUIRE(move_to(other, "editor:your_notes/0/i/watch/0"));
  press(other, Key::right);
  CHECK(note_state(other).edits.at("watch")[0]["choice"] == "dusk");  // past the last, back to the first
}

TEST_CASE("the editor in game: a choice, a pick, a number and a switch by ← → and Enter (D217)") {
  PageView view = notes_view();
  REQUIRE(move_to(view, "editor:your_notes/0/f/register"));
  press(view, Key::right);
  CHECK(note_state(view).edits.at("register") == "warm");
  press(view, Key::left);
  press(view, Key::left);  // before Plain: "not set here", for a field that may be unset
  CHECK(note_state(view).edits.at("register").is_null());
  press(view, Key::down);
  press(view, Key::right);
  CHECK(note_state(view).edits.at("oil") == "olive");  // from the topic's choices
  press(view, Key::down);
  press(view, Key::right, true);
  CHECK(note_state(view).edits.at("words_max") == 20);  // 12 and ten, within its most
  press(view, Key::down);
  press(view, Key::activate);
  CHECK(note_state(view).edits.at("lit_at_dawn") == true);
}

TEST_CASE("the editor in game: a check's messages, a save's conflict and Reload, a draft's proposals (D217)") {
  PageView view = notes_view();
  REQUIRE(move_to(view, "editor:your_notes/0/check"));
  REQUIRE(press(view, Key::activate).kind == Action::Kind::command);
  view.editor_answer("editor:your_notes/0/check",
                     answer(R"({"messages": [{"field": "brief", "level": "error", "words": "At most 24 characters."},
                                {"field": "sayings", "item": 1, "level": "warning", "words": "A word of the game's."},
                                {"level": "warning", "words": "The file is long."}]})"));
  DisplayList checked;
  view.layout(Viewport{}, test::fonts(), checked);
  CHECK(checked.dump().find("\"Error: At most 24 characters.\"") != std::string::npos);
  CHECK(checked.dump().find("\"Warning: A word of the game's.\"") != std::string::npos);
  CHECK(checked.dump().find("\"Warning: The file is long.\"") != std::string::npos);
  // A save over a revision the space has moved on from: the conflict, its band and Reload, which asks first.
  REQUIRE(move_to(view, "editor:your_notes/0/f/brief"));
  press(view, Key::activate);
  type(view, "!");
  view.edit(EditInput{EditKey::enter});
  for (int i = 0; i < 12 && view.focused() != "editor:your_notes/0/save"; ++i) {
    press(view, Key::up);
  }
  REQUIRE(view.focused() == "editor:your_notes/0/save");
  REQUIRE(press(view, Key::activate).kind == Action::Kind::command);
  grace::protocol::Result conflict;
  conflict.error = grace::protocol::ErrorCode::conflict;
  view.editor_answer("editor:your_notes/0/save", conflict);
  CHECK(note_state(view).conflict);
  DisplayList band;
  view.layout(Viewport{}, test::fonts(), band);
  CHECK(band.dump().find("\"Changed elsewhere since you opened it.\"") != std::string::npos);
  press(view, Key::up);
  REQUIRE(view.focused() == "editor:your_notes/0/reload");
  press(view, Key::activate);
  CHECK(note_state(view).dirty());  // asked first: the edit is still there
  press(view, Key::activate);
  CHECK_FALSE(note_state(view).dirty());
  CHECK_FALSE(note_state(view).conflict);
  // A draft: the notes typed, sent, Working… while it runs; its proposals beside their fields.
  REQUIRE(move_to(view, "editor:your_notes/0/notes"));
  press(view, Key::activate);
  type(view, "tall and green");
  view.edit(EditInput{EditKey::escape});
  CHECK(note_state(view).notes == "tall and green");
  press(view, Key::down);
  const Action draft = press(view, Key::activate);
  REQUIRE(draft.kind == Action::Kind::command);
  CHECK(draft.command.name == "note.draft");
  CHECK(draft.command.args == Json::parse(R"({"target": "harbour-mouth", "notes": "tall and green"})"));
  CHECK(view.running("editor:your_notes/0/draft"));
  view.finished("note.draft");
  view.editor_answer("editor:your_notes/0/draft",
                     answer(R"({"draft": {"brief": "Sea lamp", "public.summary": "A tall green lamp.", "met": "no"},
                                "notice": ""})"));
  CHECK(note_state(view).draft.size() == 2);
  DisplayList drafted;
  view.layout(Viewport{}, test::fonts(), drafted);
  CHECK(drafted.dump().find("\"Use all\"") != std::string::npos);
  CHECK(drafted.dump().find("\"Sea lamp\"") != std::string::npos);
  REQUIRE(move_to(view, "editor:your_notes/0/use/brief"));
  press(view, Key::activate);
  CHECK(note_state(view).edits.at("brief") == "Sea lamp");
  REQUIRE(move_to(view, "editor:your_notes/0/keep/public.summary"));
  press(view, Key::activate);
  CHECK(note_state(view).draft.empty());
  CHECK(note_state(view).edits.count("public.summary") == 0);
  // Leaving the page lets a draft go; the edits stay for the session.
  view.editor_answer("editor:your_notes/0/draft", answer(R"({"draft": {"brief": "Wall lamp"}})"));
  view.open("demo.log");
  view.open("demo.lamps");
  CHECK(note_state(view).draft.empty());
  CHECK(note_state(view).edits.at("brief") == "Sea lamp");
}

TEST_CASE("the editor in game: Draft greyed with the space's words while it says why not (D217)") {
  PageView view = notes_view();
  view.set_topic("lantern.note/harbour-mouth",
                 Json::parse(R"({"target": "harbour-mouth", "rev": 2, "draft_blocked": "The drafter is resting.",
                                 "fields": [{"id": "brief", "label": "Short name", "kind": "line", "value": ""}]})"));
  REQUIRE(move_to(view, "editor:your_notes/0/draft"));
  CHECK(press(view, Key::activate).kind == Action::Kind::none);
  DisplayList list;
  view.layout(Viewport{}, test::fonts(), list);
  CHECK(list.dump().find("\"The drafter is resting.\"") != std::string::npos);
}

TEST_CASE("the editor in game: a prose field wraps, and ↑ ↓ move the caret by line (D217, one paragraph)") {
  PageView view = notes_view();
  REQUIRE(move_to(view, "editor:your_notes/0/f/public.summary"));
  press(view, Key::activate);
  REQUIRE(view.editing());
  view.pasted(" Its glass was poured in the old way, thick at the foot and thin at the top, and it hums in a gale.");
  DisplayList list;
  view.layout(Viewport{}, test::fonts(), list);
  const Rect first = view.caret();
  view.edit(EditInput{EditKey::home});
  view.layout(Viewport{}, test::fonts(), list);
  const Rect home = view.caret();
  REQUIRE(home.y < first.y);  // more than one line
  view.edit(EditInput{EditKey::end});
  view.layout(Viewport{}, test::fonts(), list);
  CHECK(view.caret().y == first.y);  // the caret was at the end
  view.edit(EditInput{EditKey::up});
  view.layout(Viewport{}, test::fonts(), list);
  const Rect up = view.caret();
  CHECK(up.y < first.y);  // a line up
  view.edit(EditInput{EditKey::up});
  view.edit(EditInput{EditKey::up});
  view.edit(EditInput{EditKey::up});
  view.layout(Viewport{}, test::fonts(), list);
  CHECK(view.caret().y == home.y);
  CHECK(view.caret().x == home.x);  // from the first line, ↑ goes to the start
  // Enter ends the edit: a prose field is one paragraph.
  view.edit(EditInput{EditKey::enter});
  CHECK_FALSE(view.editing());
}

TEST_CASE("the editor in game: Reset all asks first, by key and by the pointer alike (D217)") {
  PageView view = notes_view();
  REQUIRE(move_to(view, "editor:your_notes/0/reset"));
  CHECK(press(view, Key::activate).kind == Action::Kind::none);
  const Action reset = press(view, Key::activate);
  REQUIRE(reset.kind == Action::Kind::command);
  CHECK(reset.command.name == "note.reset");
  CHECK(reset.command.args == Json::parse(R"({"target": "harbour-mouth", "all": true, "confirm": true})"));
  DisplayList list;
  view.layout(Viewport{}, test::fonts(), list);
  const PageView::Bounds button = view.bounds_of("editor:your_notes/0/reset");
  REQUIRE(button.row.w > 0);
  const Pointer click{Pointer::Kind::press, button.row.x + 5, button.row.y + 5};
  CHECK(view.pointer(click).kind == Action::Kind::none);
  view.layout(Viewport{}, test::fonts(), list);
  CHECK(list.dump().find("\"Press again to confirm\"") != std::string::npos);
  CHECK(view.pointer(click).kind == Action::Kind::command);
}

TEST_CASE("a save's answer names the row to choose; taken once the list has it, unless chosen by hand first (D218)") {
  PageView view = notes_view();
  REQUIRE(move_to(view, "editor:your_notes/0/save"));
  REQUIRE(press(view, Key::activate).kind == Action::Kind::command);
  // The answer first, its row not listed yet: kept; then the list with it, chosen, and its member watched.
  view.editor_answer("editor:your_notes/0/save", answer(R"({"chosen": "lower-steps"})"));
  CHECK(view.chosen() == "harbour-mouth");
  Json lamps = kLamps;
  lamps["rows"].push_back(Json::parse(R"({"id": "lower-steps", "name": "Lower steps", "place": "By the water"})"));
  view.set_topic("lantern.lamps", lamps);
  CHECK(view.chosen() == "lower-steps");
  CHECK(watches(view, "lantern.note/lower-steps"));
  // Its document comes: focus is back where the player left it.
  Json note = demo_topic("lantern.note/harbour-mouth");
  note["target"] = "lower-steps";
  view.set_topic("lantern.note/lower-steps", note);
  CHECK(view.focused() == "editor:your_notes/0/save");
  // A row already listed: chosen at once. A key that names no member, or a refused save: nothing.
  REQUIRE(press(view, Key::activate).kind == Action::Kind::command);
  view.editor_answer("editor:your_notes/0/save", answer(R"({"chosen": "fish-steps"})"));
  CHECK(view.chosen() == "fish-steps");
  view.set_topic("lantern.note/fish-steps", demo_topic("lantern.note/fish-steps"));
  REQUIRE(view.focused() == "editor:your_notes/0/save");
  REQUIRE(press(view, Key::activate).kind == Action::Kind::command);
  view.editor_answer("editor:your_notes/0/save", answer(R"({"chosen": "Not/a key"})"));
  CHECK(view.chosen() == "fish-steps");
  // Chosen by hand before the row comes: the save's choice goes.
  REQUIRE(press(view, Key::activate).kind == Action::Kind::command);
  view.editor_answer("editor:your_notes/0/save", answer(R"({"chosen": "far-end"})"));
  for (int i = 0; i < 16 && view.focused().rfind("item:", 0) != 0; ++i) {
    press(view, Key::up);
  }
  REQUIRE(view.focused().rfind("item:", 0) == 0);
  press(view, Key::down);
  const std::string by_hand = view.chosen();
  lamps["rows"].push_back(Json::parse(R"({"id": "far-end", "name": "Far end", "place": "Past the crane"})"));
  view.set_topic("lantern.lamps", lamps);
  CHECK(view.chosen() == by_hand);
}

TEST_CASE("search across spaces in game: another space's settings found, named by it; opening one switches (D219)") {
  PageView demo = loaded("demo", "demo.overview");
  PageView own = loaded("graceui", "graceui.menu");
  demo.set_search_others({{"graceui", "GraceUI", &own}});
  own.set_search_others({{"demo", "The demo space", &demo}});
  // GraceUI's Menu size, found from the demo space, with its space's name before its page's.
  const auto hits = demo.search_all("menu size", 8);
  REQUIRE(hits.size() > 1);  // and after it what has the two words apart (D537)
  CHECK(demo.search_all("size  menu", 8).size() == hits.size());
  CHECK(hits[0].key == "ui.scale");
  CHECK(hits[0].space == "graceui");
  CHECK(hits[0].where == "Menu");
  press(demo, Key::search);
  type(demo, "menu size");
  DisplayList list;
  demo.layout(Viewport{}, test::fonts(), list);
  CHECK(list.dump().find("\"GraceUI › Menu\"") != std::string::npos);
  // Enter: the host is asked to switch, with the page and the row; the view's search closes.
  const Action open = demo.edit(EditInput{EditKey::enter});
  REQUIRE(open.kind == Action::Kind::switch_space);
  CHECK(open.space == "graceui");
  CHECK(open.page == "graceui.menu");
  CHECK(open.key == "ui.scale");
  CHECK_FALSE(demo.editing());
  own.reveal("ui.scale");
  CHECK(own.focused() == "setting:ui.scale");
  // A label in both: the view's own first; the cap holds across spaces.
  CHECK(demo.search_all("a", 3).size() == 3);
  const auto both = own.search_all("e", 64);
  for (std::size_t i = 1; i < both.size(); ++i) {
    CHECK((both[i - 1].rank < both[i].rank || both[i - 1].label <= both[i].label));
  }
}

TEST_CASE("a Related link to another space's page has that page's name, and following it switches (D497)") {
  const auto& s = test::space("demo");
  Json pages = Json::parse(s.pages);
  for (Json& p : pages["pages"]) {
    if (p["id"] == "demo.overview") {
      p["related"] = Json::array({"graceui/graceui.menu", "demo/demo.setup", "graceui/graceui.nowhere", "gone/gone.page"});
    }
  }
  PageView demo;
  std::string why;
  REQUIRE(demo.load(test::decoded<grace::protocol::SpacePages>(pages.dump()),
                    test::decoded<grace::protocol::SettingsDescription>(s.settings), why));
  REQUIRE(demo.open("demo.overview"));
  PageView own = loaded("graceui", "graceui.menu");
  DisplayList list;
  // GraceUI not known yet: its page is not offered, and its id shows nowhere (invariant 2).
  demo.layout(Viewport{1920, 2160, 1.0f}, test::fonts(), list);
  CHECK(list.dump().find("graceui.") == std::string::npos);
  CHECK_FALSE(move_to(demo, "related:graceui/graceui.menu"));
  demo.set_search_others({{"graceui", "GraceUI", &own}});
  demo.layout(Viewport{1920, 2160, 1.0f}, test::fonts(), list);
  CHECK(list.dump().find("graceui.") == std::string::npos);
  CHECK(list.dump().find("gone") == std::string::npos);
  for (const char* stop : {"related:graceui/graceui.nowhere", "related:gone/gone.page"}) {
    REQUIRE(demo.open("demo.overview"));
    CHECK_FALSE(move_to(demo, stop));
  }
  REQUIRE(demo.open("demo.overview"));
  REQUIRE(move_to(demo, "related:graceui/graceui.menu"));
  REQUIRE(demo.bounds_of("related:graceui/graceui.menu").row.w > 0);
  const auto named = [&](std::string_view id) {
    for (const auto& page : own.space_pages().pages) {
      if (page.id == id) {
        return page.name;
      }
    }
    return std::string();
  };
  REQUIRE(text_item(list, named("graceui.menu")) != nullptr);
  const Action open = press(demo, Key::activate);
  CHECK(open.kind == Action::Kind::switch_space);
  CHECK(open.space == "graceui");
  CHECK(open.page == "graceui.menu");
  CHECK(demo.page() == "demo.overview");
  // Its own space spelled out leads to its own page, as a plain id does.
  REQUIRE(move_to(demo, "related:demo/demo.setup"));
  CHECK(press(demo, Key::activate).kind == Action::Kind::opened_page);
  CHECK(demo.page() == "demo.setup");
}

TEST_CASE("a table's filter bar in game: its selects, its sort and direction, its search, Clear filters (G43, D250)") {
  PageView view = loaded("demo", "demo.keepers");
  view.set_topic("lantern.keepers", kKeepers);
  const auto walk_to = [&](const std::string& name) {
    for (int i = 0; i < 40 && view.focused() != name; ++i) {
      press(view, Key::down);
    }
    return view.focused() == name;
  };
  // The rows' focus stops, in the order they show.
  const auto rows = [&] {
    std::vector<std::string> out;
    const std::string before = view.focused();
    for (int i = 0; i < 60; ++i) {
      const std::string at = view.focused();
      if (at.rfind("row:lantern.keepers/", 0) == 0) {
        out.push_back(at.substr(20, at.find('/', 20) - 20));
      }
      press(view, Key::down);
      if (view.focused() == at) {
        break;
      }
    }
    while (view.focused() != before) {
      press(view, Key::up);
    }
    return out;
  };
  const auto dump = [&] {
    DisplayList list;
    view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
    return list.dump();
  };
  REQUIRE(walk_to("filter:lantern.keepers/f0"));
  CHECK(dump().find("\"Post\"") != std::string::npos);
  CHECK(dump().find("\"All\"") != std::string::npos);
  CHECK(rows() == std::vector<std::string>{"k1", "k2", "k3", "k4"});  // no Time kept here: the space's order
  // → takes the first post the rows hold: one row left, and the count line says so.
  press(view, Key::right);
  CHECK(view.focused() == "filter:lantern.keepers/f0");
  CHECK(rows() == std::vector<std::string>{"k1"});
  CHECK(dump().find("\"1 of 4 shown\"") != std::string::npos);
  for (int i = 0; i < 6; ++i) {
    press(view, Key::right);  // past the last post it stays there
  }
  CHECK(rows() == std::vector<std::string>{"k4"});
  for (int i = 0; i < 6; ++i) {
    press(view, Key::left);  // back to All
  }
  CHECK(rows().size() == 4);
  CHECK(dump().find("of 4 shown") == std::string::npos);
  // Sort by Name, then reversed.
  REQUIRE(walk_to("filter:lantern.keepers/sort"));
  press(view, Key::right);
  CHECK(rows() == std::vector<std::string>{"k3", "k4", "k1", "k2"});  // Ada, Bran, Orla, Tamsin
  REQUIRE(walk_to("filter:lantern.keepers/dir"));
  press(view, Key::activate);
  CHECK(rows() == std::vector<std::string>{"k2", "k1", "k4", "k3"});
  CHECK(dump().find("tri     ink.hi") != std::string::npos);  // its arrow, drawn
  // The search, as it is typed; nothing matching offers Clear filters, which brings every row back.
  REQUIRE(walk_to("filter:lantern.keepers/search"));
  press(view, Key::activate);
  type(view, "ra");
  CHECK(dump().find("\"Bran Teel\"") != std::string::npos);  // as it is typed
  CHECK(dump().find("\"Orla Venn\"") == std::string::npos);
  press(view, Key::activate);  // done typing
  CHECK(rows() == std::vector<std::string>{"k4"});  // Bran
  press(view, Key::activate);
  type(view, "zz");
  press(view, Key::activate);
  CHECK(rows().empty());
  CHECK(dump().find("\"Nothing matches these filters.\"") != std::string::npos);
  REQUIRE(walk_to("filter:lantern.keepers/clear"));
  press(view, Key::activate);
  CHECK(rows().size() == 4);
  CHECK(view.focused() == "filter:lantern.keepers/f0");
  // The rows' commands still name their own rows, whatever order they show in.
  REQUIRE(walk_to("row:lantern.keepers/k3/dismiss"));
  CHECK(press(view, Key::activate).kind == Action::Kind::none);  // it asks first
  const Action sent = press(view, Key::activate);
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.args["id"] == "k3");
}

// A view's focus stops and its open field name blocks of its pages. grace-dev's --reach walks on copies and lets the
// views they were made from go; the memory checker of the Linux build reads along.
TEST_CASE("a copied view stands alone: its keys work once the view it was made from is gone (D469)") {
  std::optional<PageView> first(loaded("demo", "demo.keepers"));
  first->set_topic("lantern.keepers", kKeepers);
  for (int i = 0; i < 40 && first->focused() != "filter:lantern.keepers/f0"; ++i) {
    press(*first, Key::down);
  }
  REQUIRE(first->focused() == "filter:lantern.keepers/f0");
  PageView copy = *first;
  CHECK(&copy.space_pages() == &first->space_pages());  // one set of pages, held by both
  first.reset();
  press(copy, Key::right);  // the filter's first value: one row left
  CHECK(copy.focused() == "filter:lantern.keepers/f0");
  DisplayList drawn;
  copy.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), drawn);
  CHECK(drawn.dump().find("\"1 of 4 shown\"") != std::string::npos);
  // And a copy made while a form's field is open.
  std::optional<PageView> typing(loaded("demo", "demo.keepers"));
  move_to(*typing, "field:hire/0/name");
  REQUIRE(typing->focused() == "field:hire/0/name");
  press(*typing, Key::activate);
  type(*typing, "Orla");
  PageView taken = *typing;
  typing.reset();
  type(taken, " Venn");
  taken.edit(EditInput{EditKey::enter});  // on to the next field, whose form is found by the block
  CHECK(taken.focused() == "field:hire/0/post");
  CHECK(taken.form_value("hire/0/name") == "Orla Venn");
}

TEST_CASE("a master list's filter bar in game: above its rows, and ↑ from the first row reaches it (D250)") {
  PageView view = loaded("demo", "demo.lamps");
  view.set_topic("lantern.lamps", Json::parse(R"({"columns": [{"id": "name", "label": "Lamp"},
    {"id": "place", "label": "Where"}], "rows": [
    {"id": "harbour-mouth", "name": "Harbour mouth", "place": "The north end", "along_m": 0},
    {"id": "fish-steps", "name": "Fish steps", "place": "Halfway along", "along_m": 120},
    {"id": "old-crane", "name": "Old crane", "place": "The inner end", "along_m": 260}]})"));
  // The rows along the wall (its first sort), and ↑ from the first row reaches the bar above them.
  for (int i = 0; i < 6 && view.focused() != "item:lantern.lamps/harbour-mouth"; ++i) {
    press(view, Key::up);
  }
  REQUIRE(view.focused() == "item:lantern.lamps/harbour-mouth");
  press(view, Key::down);
  CHECK(view.focused() == "item:lantern.lamps/fish-steps");
  press(view, Key::up);
  press(view, Key::up);
  CHECK(view.focused() == "filter:master:lantern.lamps/search");
  // Find a lamp: "crane" leaves one row; ↑ from it goes back to the bar.
  press(view, Key::activate);
  type(view, "crane");
  press(view, Key::activate);
  press(view, Key::down);
  CHECK(view.focused() == "item:lantern.lamps/old-crane");
  press(view, Key::up);
  CHECK(view.focused() == "filter:master:lantern.lamps/search");
}

namespace {

const Json kGuides = Json::parse(R"({"columns": [{"id": "title", "label": "Guide"}, {"id": "headings", "label": "Covers"}],
  "rows": [{"id": "lighting", "title": "Lighting the lamp", "headings": "Before dusk"},
           {"id": "oil", "title": "Oil", "headings": "Which oil"}]})");
const Json kLighting = Json::parse(R"({"title": "Lighting the lamp", "blocks": [
  {"paragraph": [{"text": "Read "}, {"text": "Oil", "doc": "oil", "heading": "Which oil"}, {"text": " first; "},
                 {"text": "Signals", "doc": "signals"}, {"text": " is not written yet."}]},
  {"heading": "Before dusk"},
  {"list": ["Clean the glass.", "Fill the oil."], "ordered": true},
  {"note": "Never leave a lit lamp alone."},
  {"code": "dusk  trimmed\nnight lit"},
  {"table": {"columns": [{"id": "oil", "label": "Oil"}], "rows": [{"oil": "Rapeseed"}]}}]})");
const Json kReport = Json::parse(R"({"parts": [
  {"id": "summary", "label": "Summary", "optional": false, "fields": [{"label": "Lamp", "value": "North light"}]},
  {"id": "log", "label": "Recent log", "optional": true, "included": true,
   "fields": [{"label": "Lines", "value": "19:44  A moth.\n19:48  The wind rose.", "code": true}]},
  {"id": "notes", "label": "Your notes", "optional": true, "included": false,
   "fields": [{"label": "Notes", "value": "The glass wants a new seal."}]}]})");

}  // namespace

TEST_CASE("a document in game: its blocks drawn, a link to a listed guide a stop that chooses it, none to the rest (D251)") {
  PageView view = loaded("demo", "demo.handbook");
  view.set_topic("lantern.guides", kGuides);
  // The chosen guide's member is one of the page's topics, so that the host watches it (EldenNet's 0.2.44 pin found it
  // left out: the reader said "Nothing to show." for every document).
  const auto watched = view.component_topics();
  CHECK(std::find(watched.begin(), watched.end(), "lantern.guide/lighting") != watched.end());
  view.set_topic("lantern.guide/lighting", kLighting);
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  const std::string dump = list.dump();
  for (const char* words : {"\"Lighting the lamp\"", "\"Before dusk\"", "\"1.\"", "\"Clean the glass.\"",
                            "\"Never leave a lit lamp alone.\"", "\"dusk  trimmed\"", "\"night lit\"", "\"Rapeseed\""}) {
    CHECK(dump.find(words) != std::string::npos);
  }
  CHECK(dump.find("text    gold.hi") != std::string::npos);  // the link to Oil, in gold
  // One stop: the link to Oil; Signals is not in the list, so its words are plain. → goes into the detail.
  press(view, Key::right);
  std::vector<std::string> links;
  for (int i = 0; i < 30; ++i) {
    const std::string at = view.focused();
    if (at.rfind("link:", 0) == 0 && std::find(links.begin(), links.end(), at) == links.end()) {
      links.push_back(at);
    }
    press(view, Key::down);
    if (view.focused() == at) {
      break;
    }
  }
  REQUIRE(links == std::vector<std::string>{"link:lantern.guide/lighting/0"});
  while (view.focused() != links[0]) {
    press(view, Key::up);
  }
  CHECK(press(view, Key::activate).kind == Action::Kind::none);
  CHECK(view.chosen() == "oil");
}

namespace {

// The text items of `list` whose words lie in `whole`, in drawing order, with their left edge.
std::vector<std::pair<std::string, float>> pieces_of(const DisplayList& list, std::string_view whole) {
  std::vector<std::pair<std::string, float>> out;
  for (const Item& item : list.items) {
    if (item.shape == Shape::text) {
      std::string words(std::string_view(list.text).substr(item.text_first, item.text_size));
      if (words.size() > 3 && whole.find(words) != std::string_view::npos) {
        out.emplace_back(std::move(words), item.rect.x);
      }
    }
  }
  return out;
}

}  // namespace

TEST_CASE("a document's code in game: each line wrapped to the block, what follows a break drawn in, nothing cut, a tab "
          "four spaces; only the lines in view drawn (D332)") {
  PageView view = loaded("demo", "demo.handbook");
  view.set_topic("lantern.guides", kGuides);
  std::string prompt = "You are the keeper of the north light.";
  for (int i = 0; i < 12; ++i) {
    prompt += " Trim the wick at every bell and log each trim in the book kept by the door.";
  }
  const std::string word(140, 'w');  // a word wider than the block: broken between its characters
  const std::string code = "system:\n" + prompt + "\n\tindented " + word;
  view.set_topic("lantern.guide/lighting", Json::object({{"title", "Payload"},
                                                          {"blocks", Json::array({Json::object({{"code", code}})})}}));
  DisplayList list;
  view.layout(Viewport{1280, 720, 1.0f}, test::fonts(), list);
  const auto lines = pieces_of(list, prompt);
  REQUIRE(lines.size() >= 4);  // a 900-character line, wrapped
  std::string joined;
  for (const auto& [words, x] : lines) {
    joined += words;
    CHECK(words.find("\u2026") == std::string::npos);  // nothing cut with an ellipsis
  }
  CHECK(joined == prompt);  // every character, in order: the spaces at a break stay on the line before it
  for (std::size_t i = 1; i < lines.size(); ++i) {
    CHECK(lines[i].second > lines[0].second);  // drawn in: no wrapped line passes for a line of its own
  }
  const auto tabbed = pieces_of(list, "    indented " + word);
  REQUIRE(tabbed.size() >= 2);
  CHECK(tabbed[0].first.rfind("    indented", 0) == 0);  // the tab as four spaces
  CHECK(tabbed[0].second < tabbed[1].second);

  // A block longer than the page: the lines below it are not drawn until it is scrolled to.
  std::string many;
  for (int i = 0; i < 400; ++i) {
    many += "line " + std::to_string(i) + " of the keeper's log\n";
  }
  view.set_topic("lantern.guide/lighting", Json::object({{"title", "Log"},
                                                          {"blocks", Json::array({Json::object({{"code", many}})})}}));
  view.layout(Viewport{1280, 720, 1.0f}, test::fonts(), list);
  const std::string dump = list.dump();
  CHECK(dump.find("\"line 0 of the keeper's log\"") != std::string::npos);
  CHECK(dump.find("\"line 399 of the keeper's log\"") == std::string::npos);
}

TEST_CASE("a report preview's code field in game: its lines wrapped as a document's code is, nothing cut (D332)") {
  PageView view = loaded("demo", "demo.log");
  std::string trace = "at lantern::wick::trim";
  for (int i = 0; i < 10; ++i) {
    trace += " (called from the bell's handler, once for each of the night's bells, in order)";
  }
  view.set_topic("lantern.report", Json::parse(R"({"parts": [{"id": "trace", "label": "Trace", "optional": false,
    "fields": [{"label": "Where", "value": )" + Json(trace).dump() + R"(, "code": true}]}]})"));
  DisplayList list;
  view.layout(Viewport{1280, 720, 1.0f}, test::fonts(), list);
  const auto lines = pieces_of(list, trace);
  REQUIRE(lines.size() >= 3);
  std::string joined;
  for (const auto& [words, x] : lines) {
    joined += words;
  }
  CHECK(joined == trace);
  CHECK(lines[1].second > lines[0].second);
}

TEST_CASE("a link to a heading in game: brought to the top; one the document lacks leaves it at its top, and is not kept (D251)") {
  // A long guide: its heading far down the page.
  const auto guide = [](bool with_heading) {
    Json blocks = Json::array();
    for (int i = 0; i < 40; ++i) {
      blocks.push_back(Json::object({{"paragraph", "Pour slowly, and wipe the rim after every fill."}}));
    }
    if (with_heading) {
      blocks.push_back(Json::object({{"heading", "Which oil"}}));
    }
    for (int i = 0; i < 40; ++i) {
      blocks.push_back(Json::object({{"paragraph", "Rapeseed burns clean; tallow smokes."}}));
    }
    return Json::object({{"title", "Oil and its keeping"}, {"blocks", blocks}});
  };
  const auto follow = [](PageView& view) {
    view.set_topic("lantern.guides", kGuides);
    view.set_topic("lantern.guide/lighting", kLighting);
    DisplayList list;
    view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
    press(view, Key::right);
    for (int i = 0; i < 30 && view.focused() != "link:lantern.guide/lighting/0"; ++i) {
      press(view, Key::down);
    }
    REQUIRE(view.focused() == "link:lantern.guide/lighting/0");
    press(view, Key::activate);
    REQUIRE(view.chosen() == "oil");
    CHECK(view.focused() == "item:lantern.guides/oil");  // on its row, where the player now is
  };
  const auto y_of = [](PageView& view, const char* words) {
    DisplayList list;
    view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
    view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);  // a scroll asked for shows at the next layout
    for (const Item& item : list.items) {
      if (item.shape == Shape::text && std::string_view(list.text).substr(item.text_first, item.text_size) == words &&
          item.rect.x > 300) {
        return item.rect.y;  // in the detail, right of the rail and the list's rows
      }
    }
    return -1e9f;
  };
  PageView found = loaded("demo", "demo.handbook");
  follow(found);
  found.set_topic("lantern.guide/oil", guide(true));
  CHECK(y_of(found, "Which oil") < 200);  // at the page's top, the guide's title above it, scrolled away
  PageView lacking = loaded("demo", "demo.handbook");
  follow(lacking);
  lacking.set_topic("lantern.guide/oil", guide(false));
  const float top = y_of(lacking, "Oil and its keeping");
  CHECK(top > 0);
  CHECK(top < 400);
  // The guide gains that heading later: the link is long followed, so nothing moves.
  lacking.set_topic("lantern.guide/oil", guide(true));
  CHECK(y_of(lacking, "Oil and its keeping") == top);
  CHECK(y_of(lacking, "Which oil") > 1080);
}

TEST_CASE("a report preview in game: its parts, a left-out part's fields hidden, an optional part's switch sends (D251)") {
  PageView view = loaded("demo", "demo.log");
  view.set_topic("lantern.report", kReport);
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  const std::string dump = list.dump();
  CHECK(dump.find("\"Summary\"") != std::string::npos);
  CHECK(dump.find("\"19:48  The wind rose.\"") != std::string::npos);  // a code field's second line
  CHECK(dump.find("\"Left out\"") != std::string::npos);
  CHECK(dump.find("The glass wants a new seal.") == std::string::npos);  // the left-out part's field
  // The switches: Recent log's and Your notes', not Summary's.
  std::vector<std::string> parts;
  for (int i = 0; i < 40; ++i) {
    const std::string at = view.focused();
    if (at.rfind("part:", 0) == 0 && std::find(parts.begin(), parts.end(), at) == parts.end()) {
      parts.push_back(at);
    }
    press(view, Key::down);
    if (view.focused() == at) {
      break;
    }
  }
  CHECK(parts == std::vector<std::string>{"part:lantern.report/log", "part:lantern.report/notes"});
  while (view.focused() != "part:lantern.report/log") {
    press(view, Key::up);
  }
  Action sent = press(view, Key::activate);
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.name == "report.part");
  CHECK(sent.command.args == Json::object({{"id", "log"}, {"on", false}}));
  press(view, Key::down);
  sent = press(view, Key::right);
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.args == Json::object({{"id", "notes"}, {"on", true}}));
}

TEST_CASE("a form's prose field in game: the editor's prose well, several lines, sent with the rest (D251)") {
  PageView view = loaded("demo", "demo.keepers");
  view.set_topic("lantern.keepers", kKeepers);
  std::string notes;
  for (int i = 0; i < 60 && notes.empty(); ++i) {
    const std::string at = view.focused();
    if (at.rfind("field:", 0) == 0 && at.ends_with("/notes")) {
      notes = at;
      break;
    }
    press(view, Key::down);
  }
  REQUIRE(!notes.empty());
  press(view, Key::activate);
  type(view, "Knows the tide and the wind both");
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  CHECK(list.dump().find("\"Knows the tide and the wind both\"") != std::string::npos);
  CHECK(view.footer().find("Line") != std::string::npos);  // ↑ ↓ move by line in it
}

TEST_CASE("quick switches at registration: a switch's or a choice's shortcut by its key alone, or a session switch (D252)") {
  const auto settings = test::decoded<grace::protocol::SettingsDescription>(test::space("demo").settings);
  const auto demo = [] { return test::decoded<grace::protocol::SpacePages>(test::space("demo").pages); };
  PageView view;
  std::string why;
  auto pages = demo();
  REQUIRE(pages.quick);
  CHECK(pages.quick->size() == 3);
  CHECK(view.load(pages, settings, why));
  pages = demo();
  pages.quick->push_back(grace::protocol::QuickSwitch{.key = "lantern.keeper"});  // a text setting
  CHECK_FALSE(view.load(pages, settings, why));
  CHECK(why == "quick switch lantern.keeper is a shortcut to a switch or a choice of the space's, by its key alone");
  pages = demo();
  (*pages.quick)[2].command = "oil.order";  // a slow command
  CHECK_FALSE(view.load(pages, settings, why));
  CHECK(why.rfind("quick switch hush is a session switch", 0) == 0);
  pages = demo();
  (*pages.quick)[2].state->topic = "lantern.log";  // a stream
  CHECK_FALSE(view.load(pages, settings, why));
  pages = demo();
  (*pages.quick)[2].home = "demo.nowhere";
  CHECK_FALSE(view.load(pages, settings, why));
}

namespace {

std::string laid_out(PageView& view) {
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  return list.dump();
}

bool shows(const std::string& dump, const std::string& words) { return dump.find("\"" + words + "\"") != std::string::npos; }

}  // namespace

TEST_CASE("quick switches in game: Start opens them; a setting's switch and choice; a session switch once its state came (D252)") {
  PageView view = loaded("demo", "demo.keepers");  // not a live page
  std::string dump = laid_out(view);
  CHECK(shows(dump, "Quick switches"));
  CHECK(dump.find("Updates:") == std::string::npos);
  const auto watched = view.component_topics();
  CHECK(std::find(watched.begin(), watched.end(), "lantern.status") != watched.end());  // the session switch's state
  press(view, Key::quick);
  REQUIRE(view.quick_open());
  dump = laid_out(view);
  for (const char* words : {"Lantern lit", "Flame colour", "Amber", "Hush the bell for this session", "Not known yet",
                            "Lives in Behaviour", "Lives in Overview"}) {
    CHECK(shows(dump, words));
  }
  CHECK(view.footer() == "↑ ↓  Choose    Enter  Flip    Esc  Close");
  Action a = press(view, Key::activate);  // the lantern's switch, as its row turns it
  REQUIRE(a.kind == Action::Kind::command);
  CHECK(a.command.name == "settings.set");
  CHECK(a.command.args["key"] == "lantern.enabled");
  press(view, Key::down);
  laid_out(view);
  CHECK(view.footer() == "↑ ↓  Choose    ← →  Change    Esc  Close");
  a = press(view, Key::right);  // the colour, a step on
  CHECK(a.command.args == Json::object({{"key", "lantern.colour"}, {"value", "white"}}));
  press(view, Key::down);
  CHECK(press(view, Key::activate).kind == Action::Kind::none);  // its state has not come: nothing sent
  view.set_topic("lantern.status", Json::object({{"sentence", "Steady."}, {"hushed", false}}));
  a = press(view, Key::activate);
  REQUIRE(a.kind == Action::Kind::command);
  CHECK(a.command.name == "bell.hush");
  CHECK(a.command.args == Json::object({{"on", true}}));
  CHECK(view.quick_open());  // it stays open: the space's next state shows the change (invariant 1)
  view.set_topic("lantern.status", Json::object({{"sentence", "Steady."}, {"hushed", true}}));
  CHECK_FALSE(shows(laid_out(view), "Not known yet"));
  press(view, Key::back);
  CHECK_FALSE(view.quick_open());
  // From the top bar: → from search reaches Quick switches, and Enter opens them.
  press(view, Key::search);
  view.edit(EditInput{EditKey::escape});
  REQUIRE(view.focused() == "search");
  press(view, Key::right);
  CHECK(view.focused() == "top:quick");
  press(view, Key::activate);
  CHECK(view.quick_open());
  press(view, Key::quick);
  CHECK_FALSE(view.quick_open());
  // A space with none: no pill, and Start does nothing.
  PageView own = loaded("graceui", "graceui.menu");
  CHECK_FALSE(shows(laid_out(own), "Quick switches"));
  press(own, Key::quick);
  CHECK_FALSE(own.quick_open());
}

TEST_CASE("live updates in game: Every 5 s and Paused hold a live page's topics; Live, a command or leaving apply them (D252)") {
  const auto status = [](const char* sentence, bool hushed) {
    return Json::object({{"sentence", sentence}, {"hushed", hushed}});
  };
  PageView view = loaded("demo", "demo.overview");
  view.tick(0);
  view.set_live_mode(PageView::LiveMode::paused);
  view.set_topic("lantern.status", status("The lantern burns steady.", false));  // a first body is always drawn
  std::string dump = laid_out(view);
  CHECK(shows(dump, "The lantern burns steady."));
  CHECK(shows(dump, "Updates: Paused"));
  view.set_topic("lantern.status", status("The wind rose.", true));
  view.set_topic("lantern.status", status("The wind fell.", true));
  dump = laid_out(view);
  CHECK(shows(dump, "The lantern burns steady."));
  CHECK(shows(dump, "Updates: Paused · 2 new"));
  CHECK(view.holding());
  press(view, Key::quick);  // the menu shows the newest state, held or not
  CHECK_FALSE(shows(laid_out(view), "Not known yet"));
  press(view, Key::quick);
  // The top bar's Live updates: Enter steps Live, Every 5 s, Paused; from Paused to Live, what was held is drawn.
  press(view, Key::search);
  view.edit(EditInput{EditKey::escape});
  press(view, Key::right);
  REQUIRE(view.focused() == "top:live");
  press(view, Key::activate);
  CHECK(view.live_mode() == PageView::LiveMode::live);
  dump = laid_out(view);
  CHECK(shows(dump, "The wind fell."));
  CHECK(shows(dump, "Updates: Live"));
  CHECK_FALSE(view.holding());
  // Every 5 s: at most one body every five seconds.
  press(view, Key::activate);
  CHECK(view.live_mode() == PageView::LiveMode::every_5s);
  view.tick(1000);
  view.set_topic("lantern.status", status("A moth.", true));
  CHECK(view.holding());
  CHECK_FALSE(view.tick(4000));
  CHECK(view.tick(5000));
  CHECK(shows(laid_out(view), "A moth."));
  view.tick(6000);
  view.set_topic("lantern.status", status("Gulls.", true));
  CHECK(shows(laid_out(view), "A moth."));
  // The player's own command applies what is held, and what comes in the next 3 s is not held.
  press(view, Key::quick);
  CHECK(press(view, Key::activate).kind == Action::Kind::command);
  press(view, Key::quick);
  CHECK(shows(laid_out(view), "Gulls."));
  view.set_topic("lantern.status", status("Rain.", true));
  CHECK(shows(laid_out(view), "Rain."));
  view.tick(9500);
  view.set_topic("lantern.status", status("Fog.", true));
  CHECK(shows(laid_out(view), "Rain."));
  // Leaving the page applies what it held; a page that is not live holds nothing.
  REQUIRE(view.open("demo.keepers"));
  CHECK_FALSE(view.holding());
  view.set_live_mode(PageView::LiveMode::paused);
  view.set_topic("lantern.status", status("Clear.", false));
  CHECK_FALSE(view.holding());
  CHECK(laid_out(view).find("Updates:") == std::string::npos);
}

TEST_CASE("a report preview's field in game: its words wrapped to its column, its line breaks kept (D251)") {
  PageView view = loaded("demo", "demo.log");
  const std::string happened =
      "The lamp went out at dusk.\nThe keeper could not light it again until the wind dropped, long after the bell "
      "had rung twice for the harbour and the boats were in, and the glass had to be cleaned of soot before morning.";
  view.set_topic("lantern.report", Json::parse(R"({"parts": [{"id": "summary", "label": "Summary", "optional": false,
    "fields": [{"label": "What happened", "value": )" + Json(happened).dump() + "}]}]}"));
  DisplayList list;
  view.layout(Viewport{1280, 720, 1.0f}, test::fonts(), list);
  std::vector<std::string> lines;
  for (const Item& item : list.items) {
    if (item.shape == Shape::text) {
      const std::string words(std::string_view(list.text).substr(item.text_first, item.text_size));
      if (happened.find(words) != std::string::npos && words.size() > 8) {
        lines.push_back(words);
      }
    }
  }
  REQUIRE(lines.size() >= 3);  // its first line, then the second wrapped onto two or more
  CHECK(lines.front() == "The lamp went out at dusk.");
  CHECK(lines.back().ends_with("before morning."));
  std::string joined;
  for (std::size_t i = 1; i < lines.size(); ++i) {
    joined += (i > 1 ? " " : "") + lines[i];
  }
  CHECK(joined == happened.substr(happened.find('\n') + 1));  // every word, in order
}

namespace {

const Json kSeasons = Json::parse(R"({"choices": [{"id": "winter", "label": "This winter"},
  {"id": "autumn", "label": "Last autumn", "read_only": true}], "current": "winter"})");

grace::protocol::Result page_of(std::initializer_list<int> nights, const char* next, int total) {
  grace::protocol::Result r;
  r.ok = true;
  Json rows = Json::array();
  for (const int n : nights) {
    rows.push_back(Json::object({{"id", "l" + std::to_string(n)}, {"lit", "Night " + std::to_string(n)},
                                 {"lamp", "North light"}, {"keeper", "Orla Venn"}, {"at_ms", n}}));
  }
  Json body = Json::object({{"columns", Json::array({Json::object({{"id", "lit"}, {"label", "Lit"}}),
                                                     Json::object({{"id", "lamp"}, {"label", "Lamp"}})})},
                            {"rows", rows}, {"total", total}});
  if (next != nullptr) {
    body["next"] = next;
  }
  r.body = body;
  return r;
}

bool has(const std::vector<std::string>& topics, const char* topic) {
  return std::find(topics.begin(), topics.end(), topic) != topics.end();
}

}  // namespace

TEST_CASE("a scoped page in game: the scope's chooser, its members, a list read a page at a time, a read-only scope (D254)") {
  PageView view = loaded("demo", "demo.lightings");
  CHECK(view.take_page_requests().empty());  // its scope has not come: nothing is asked
  CHECK(has(view.component_topics(), "lantern.seasons"));
  view.set_topic("lantern.seasons", kSeasons);
  CHECK(view.scope_id() == "winter");
  CHECK(shows(laid_out(view), "Season: This winter"));
  CHECK(shows(laid_out(view), "Loading\u2026"));
  auto asked = view.take_page_requests();
  REQUIRE(asked.size() == 1);
  CHECK(asked[0].where == "page:demo.lightings.list#1");
  CHECK(asked[0].command.name == "lightings.page");
  CHECK(asked[0].command.args == Json::object({{"view", "list"},
                                               {"sort", Json::object({{"key", "at_ms"}, {"direction", "descending"}})},
                                               {"scope", "winter"}}));
  CHECK(view.take_page_requests().empty());  // asked once
  view.page_answer(asked[0].where, page_of({60, 59, 58}, "c2", 40));
  std::string dump = laid_out(view);
  CHECK(shows(dump, "Night 60"));
  CHECK(shows(dump, "Show more"));
  CHECK(shows(dump, "40 in all"));
  CHECK(view.chosen() == "l60");  // the first row chosen, as a topic's list does (D215)
  const auto topics = view.component_topics();
  CHECK(has(topics, "lantern.lighting/l60"));  // the detail family: the chosen row's member
  CHECK(has(topics, "lantern.season/winter"));  // any other family: the scope's member
  CHECK(has(topics, "lantern.status"));         // its changes topic
  // Show more: the next page asked for with the space's cursor, its rows added below.
  CHECK(move_to(view, "paging:demo.lightings.list/more"));
  press(view, Key::activate);
  asked = view.take_page_requests();
  REQUIRE(asked.size() == 1);
  CHECK(asked[0].command.args["cursor"] == "c2");
  view.page_answer(asked[0].where, page_of({57, 56}, nullptr, 40));
  dump = laid_out(view);
  CHECK(shows(dump, "Night 56"));
  CHECK_FALSE(shows(dump, "Show more"));
  // New rows: past the first page, said at the top and nothing moved until asked; then the first page again.
  view.set_topic("lantern.status", Json::object({{"sentence", "Steady."}, {"hushed", false}}));
  view.set_topic("lantern.status", Json::object({{"sentence", "A lamp was lit."}, {"hushed", false}}));
  CHECK(view.take_page_requests().empty());
  CHECK(shows(laid_out(view), "New rows \u00B7 Show"));
  // The scope: Enter steps to the next choice; the page's members and its rows follow; a read-only one greys it.
  press(view, Key::search);
  view.edit(EditInput{EditKey::escape});
  press(view, Key::right);
  press(view, Key::right);
  REQUIRE(view.focused() == "top:scope");
  press(view, Key::activate);
  CHECK(view.scope_id() == "autumn");
  dump = laid_out(view);
  CHECK(shows(dump, "Season: Last autumn"));
  CHECK(shows(dump, "Last autumn is read only."));
  CHECK(has(view.component_topics(), "lantern.season/autumn"));
  asked = view.take_page_requests();
  REQUIRE(asked.size() == 1);
  CHECK(asked[0].command.args["scope"] == "autumn");
  CHECK_FALSE(asked[0].command.args.contains("cursor"));
  // A late answer to a page asked before is dropped; a refusal's words stand in for the rows.
  CHECK(asked[0].where == "page:demo.lightings.list#3");
  dump = laid_out(view);
  CHECK_FALSE(shows(dump, "Night 60"));  // another season's rows are not kept while its own are asked for
  CHECK(shows(dump, "Loading\u2026"));
  view.page_answer("page:demo.lightings.list#2", page_of({1}, nullptr, 1));
  CHECK_FALSE(shows(laid_out(view), "Night 1"));
  grace::protocol::Result refused;
  refused.error = grace::protocol::ErrorCode::not_now;
  refused.detail = "Load a lantern to see this.";
  view.page_answer(asked[0].where, refused);
  CHECK(shows(laid_out(view), "Load a lantern to see this."));
  // The menu opens again: the current season, and the pages asked for afresh.
  view.cancel_confirmation();
  CHECK(view.scope_id() == "winter");
  CHECK(view.take_page_requests().size() == 1);
}

TEST_CASE("a table read a page at a time in game: its filter's choices from a topic, sent to the space; changes ask again (D254)") {
  PageView view = loaded("demo", "demo.log");
  view.set_topic("lantern.status", Json::object({{"sentence", "Steady."}, {"hushed", false},
                                                 {"lamps", Json::array({"North light", "Harbour wall"})}}));
  auto asked = view.take_page_requests();
  REQUIRE(asked.size() == 1);
  CHECK(asked[0].where == "page:page.lightings.page.table#1");
  CHECK(asked[0].command.args == Json::object({{"view", "table"},
                                               {"sort", Json::object({{"key", "at_ms"}, {"direction", "descending"}})}}));
  view.page_answer(asked[0].where, page_of({60, 59}, "c2", 1234));
  CHECK(shows(laid_out(view), "Night 60"));
  CHECK(shows(laid_out(view), "1,234 in all"));
  // Its filter: All, then the topic's lamps; a choice asks for the first page again, filtered by the space.
  REQUIRE(move_to(view, "filter:page.lightings.page.table/f0"));
  press(view, Key::right);
  CHECK(shows(laid_out(view), "North light"));
  asked = view.take_page_requests();
  REQUIRE(asked.size() == 1);
  CHECK(asked[0].command.args["filters"] == Json::object({{"lamp", "North light"}}));
  view.page_answer(asked[0].where, page_of({60}, nullptr, 20));
  // Its changes topic: showing its first page, it asks for it again.
  view.set_topic("lantern.status", Json::object({{"sentence", "A lamp was lit."}, {"hushed", false},
                                                 {"lamps", Json::array({"North light", "Harbour wall"})}}));
  asked = view.take_page_requests();
  REQUIRE(asked.size() == 1);
  view.page_answer(asked[0].where, page_of({60}, nullptr, 20));
  // Its search goes to the space when the field closes, not at each key.
  REQUIRE(move_to(view, "filter:page.lightings.page.table/search"));
  press(view, Key::activate);
  type(view, " Orla ");
  CHECK(view.take_page_requests().empty());
  press(view, Key::activate);  // done typing
  asked = view.take_page_requests();
  REQUIRE(asked.size() == 1);
  CHECK(asked[0].command.args["search"] == "Orla");  // trimmed, as the browser sends it
}

TEST_CASE("rows read a page at a time: an answer from before the menu closed never matches; a refused Show more says why; a count is whole (D254)") {
  PageView view = loaded("demo", "demo.lightings");
  view.set_topic("lantern.seasons", kSeasons);
  auto asked = view.take_page_requests();
  REQUIRE(asked.size() == 1);
  const std::string before = asked[0].where;
  view.cancel_confirmation();  // the menu closed before the space answered, and opened again
  view.set_topic("lantern.seasons", kSeasons);
  asked = view.take_page_requests();
  REQUIRE(asked.size() == 1);
  CHECK(asked[0].where != before);  // serials are never reused
  view.page_answer(before, page_of({1}, nullptr, 1));
  CHECK_FALSE(shows(laid_out(view), "Night 1"));
  auto fractional = page_of({60, 59}, "c2", 40);
  fractional.body->operator[]("total") = 12.5;
  view.page_answer(asked[0].where, fractional);
  std::string dump = laid_out(view);
  CHECK(shows(dump, "Night 60"));
  CHECK_FALSE(shows(dump, "in all"));  // no count rather than a cut one
  // Show more refused: the space's words at the foot, the rows kept.
  REQUIRE(move_to(view, "paging:demo.lightings.list/more"));
  press(view, Key::activate);
  asked = view.take_page_requests();
  REQUIRE(asked.size() == 1);
  grace::protocol::Result refused;
  refused.error = grace::protocol::ErrorCode::not_now;
  refused.detail = "The keeper's book is shut.";
  view.page_answer(asked[0].where, refused);
  dump = laid_out(view);
  CHECK(shows(dump, "Night 60"));
  CHECK(shows(dump, "The keeper's book is shut."));
}

TEST_CASE("a page with no control above its Related card opens at its top, not on Related (D256)") {
  const auto& s = test::space("demo");
  Json pages = Json::parse(s.pages);
  for (Json& p : pages["pages"]) {
    if (p["id"] == "demo.overview") {
      p.erase("actions");  // Overview with its cards alone: nothing to press above Related
      for (Json& section : p["sections"]) {
        Json kept = Json::array();
        for (const Json& b : section["blocks"]) {
          if (b["kind"] == "component") {
            kept.push_back(b);
          }
        }
        section["blocks"] = kept;
      }
    }
  }
  PageView view;
  std::string why;
  REQUIRE(view.load(test::decoded<grace::protocol::SpacePages>(pages.dump()),
                    test::decoded<grace::protocol::SettingsDescription>(s.settings), why));
  REQUIRE(view.open("demo.overview"));
  CHECK(view.focused().rfind("section:", 0) == 0);  // its first card's label, the header in view
  CHECK(view.focused().find("related") == std::string::npos);
}

TEST_CASE("a header switch: Not known yet until its state comes, then Enter sends its command with on flipped (D256)") {
  PageView view = loaded("demo", "demo.overview");
  CHECK(has(view.component_topics(), "lantern.status"));  // its state is watched with the page
  CHECK(shows(laid_out(view), "Hush the bell  \u00B7  Not known yet"));
  REQUIRE(up_to(view, "action:hush"));
  CHECK(press(view, Key::activate).kind == Action::Kind::none);  // no state: nothing is sent, nothing is claimed
  view.set_topic("lantern.status", Json::object({{"sentence", "Steady."}, {"hushed", false}}));
  CHECK_FALSE(shows(laid_out(view), "Hush the bell  \u00B7  Not known yet"));
  const Action sent = press(view, Key::activate);
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.name == "bell.hush");
  CHECK(sent.command.args == Json::object({{"on", true}}));
  CHECK(shows(laid_out(view), "Hush the bell"));  // and it shows what the space publishes next, not what was sent
}

TEST_CASE("a table's row drawer: its columns off the row, opened with Enter under its row, closed with Esc (D256)") {
  PageView view = loaded("demo", "demo.keepers");
  view.set_topic("lantern.keepers", Json::parse(R"({"columns": [{"id": "name", "label": "Keeper"},
    {"id": "post", "label": "Post"}, {"id": "notes", "label": "Notes", "drawer": true}],
    "rows": [{"id": "k1", "name": "Orla Venn", "post": "North light", "notes": "Keeps the north light.\nTrims at every bell."},
             {"id": "k2", "name": "Tamsin Reed", "post": "Harbour wall", "notes": "New to the wall."}]})"));
  std::string dump = laid_out(view);
  CHECK(shows(dump, "Orla Venn"));
  CHECK_FALSE(shows(dump, "Keeps the north light."));  // a drawer column is not on the row
  REQUIRE(move_to(view, "drawer:lantern.keepers/k1"));
  laid_out(view);
  CHECK(view.footer().find("Enter  Open") != std::string::npos);
  press(view, Key::activate);
  dump = laid_out(view);
  CHECK(shows(dump, "Notes"));
  CHECK(shows(dump, "Keeps the north light."));
  CHECK(shows(dump, "Trims at every bell."));  // its line breaks kept
  CHECK_FALSE(shows(dump, "New to the wall."));  // one drawer open a table
  press(view, Key::down);
  REQUIRE(move_to(view, "drawer:lantern.keepers/k2"));
  press(view, Key::activate);
  dump = laid_out(view);
  CHECK(shows(dump, "New to the wall."));
  CHECK_FALSE(shows(dump, "Keeps the north light."));
  press(view, Key::back);  // Esc closes the drawer first, and stays on the row
  CHECK(view.focused() == "drawer:lantern.keepers/k2");
  CHECK_FALSE(shows(laid_out(view), "New to the wall."));
}

TEST_CASE("a stream in game: its rows newest first, its time and line; its bar filters and searches what it holds (D257)") {
  PageView view = loaded("demo", "demo.log");
  CHECK(has(view.component_topics(), "lantern.log"));  // watched with the page now
  std::string dump = laid_out(view);
  CHECK_FALSE(shows(dump, "Shown in the browser view."));
  view.set_topic("lantern.log", Json::parse(R"({"rows": [
    {"seq": 1, "time": "19:02", "line": "The lantern was lit.", "level": "info"},
    {"seq": 2, "time": "19:16", "line": "The wick was trimmed.", "level": "info"},
    {"seq": 3, "time": "19:40", "line": "The flame guttered in a draught.", "level": "warning"}]})"));
  dump = laid_out(view);
  CHECK(shows(dump, "19:40"));
  CHECK(shows(dump, "The flame guttered in a draught."));
  CHECK(dump.find("The flame guttered") < dump.find("The lantern was lit."));  // a live feed: newest first
  // Its Level filter: All, then the levels its rows hold; "info" leaves the warning out.
  REQUIRE(move_to(view, "filter:lantern.log/f0"));
  press(view, Key::right);
  dump = laid_out(view);
  CHECK(shows(dump, "The lantern was lit."));
  CHECK_FALSE(shows(dump, "The flame guttered in a draught."));
  press(view, Key::left);  // All again
  // Its search over the line, as it is typed.
  REQUIRE(move_to(view, "filter:lantern.log/search"));
  press(view, Key::activate);
  type(view, "wick");
  press(view, Key::activate);
  dump = laid_out(view);
  CHECK(shows(dump, "The wick was trimmed."));
  CHECK_FALSE(shows(dump, "The lantern was lit."));
  press(view, Key::activate);
  type(view, "zz");
  press(view, Key::activate);
  CHECK(shows(laid_out(view), "Nothing matches these filters."));
}

TEST_CASE("a feed's times with their dates are whole beside their lines, whatever the menu's size (D465)") {
  PageView view = loaded("demo", "demo.log");
  view.set_topic("lantern.log", Json::parse(R"({"rows": [
    {"seq": 1, "time": "19:02", "line": "The lantern was lit.", "level": "info"},
    {"seq": 2, "time": "2026-12-25 19:40:07.685", "line": "The flame guttered in a draught.", "level": "warning"}]})"));
  for (const Viewport& size : {Viewport{1920, 1080, 1.0f}, Viewport{1280, 800, 1.0f}}) {
    CAPTURE(size.width);
    DisplayList drawn;
    view.layout(size, test::fonts(), drawn);
    const Item* time = nullptr;
    const Item* line = nullptr;
    const Item* early = nullptr;
    for (const Item& item : drawn.items) {
      const std::string_view words = std::string_view(drawn.text).substr(item.text_first, item.text_size);
      time = words == "2026-12-25 19:40:07.685" ? &item : time;
      line = words == "The flame guttered in a draught." ? &item : line;
      early = words == "The lantern was lit." ? &item : early;
    }
    REQUIRE(time != nullptr);  // whole, not cut
    REQUIRE(line != nullptr);
    REQUIRE(early != nullptr);
    CHECK(time->text_width == 0);  // nor its end lost to the column's
    CHECK(line->rect.x >= time->rect.x + time->rect.w);
    CHECK(early->rect.x == line->rect.x);  // one column, whatever each time says
  }
}

TEST_CASE("a browser-only page is absent in game; a page shown with a setting comes and goes with it, its ribbon drawn (D258)") {
  PageView view = loaded("demo", "demo.overview");
  view.set_values(Json::object({{"lantern.enabled", true}}));
  CHECK_FALSE(view.open("demo.workbench"));  // in the browser alone
  CHECK(laid_out(view).find("Workbench") == std::string::npos);  // nor in the rail
  // The same page, shown in game too: present only while the lantern is enabled.
  const auto& s = test::space("demo");
  Json pages = Json::parse(s.pages);
  for (Json& p : pages["pages"]) {
    if (p["id"] == "demo.workbench") {
      p.erase("browser_only");
      p.erase("gate");  // a gate is a browser-only page's
    }
  }
  PageView shown;
  std::string why;
  REQUIRE(shown.load(test::decoded<grace::protocol::SpacePages>(pages.dump()),
                     test::decoded<grace::protocol::SettingsDescription>(s.settings), why));
  shown.set_values(Json::object({{"lantern.enabled", false}}));
  CHECK_FALSE(shown.open("demo.workbench"));
  shown.set_values(Json::object({{"lantern.enabled", true}}));
  REQUIRE(shown.open("demo.workbench"));
  CHECK(shows(laid_out(shown), "Raw readings"));  // its ribbon
  shown.set_values(Json::object({{"lantern.enabled", false}}));  // turned off while open: the first present page
  CHECK(shown.page() != "demo.workbench");
}

TEST_CASE("one rule says a page is present, as the rail and Related have it; the test build reports it (D269)") {
  const auto& s = test::space("demo");
  Json pages = Json::parse(s.pages);
  for (Json& p : pages["pages"]) {
    if (p["id"] == "demo.workbench") {
      p.erase("browser_only");
      p.erase("gate");
    }
    if (p["id"] == "demo.overview") {
      p["related"].push_back("demo.workbench");
    }
  }
  PageView view;
  std::string why;
  REQUIRE(view.load(test::decoded<grace::protocol::SpacePages>(pages.dump()),
                    test::decoded<grace::protocol::SettingsDescription>(s.settings), why));
  CHECK(view.has_page("demo.workbench"));
  CHECK_FALSE(view.has_page("demo.nowhere"));
  CHECK(view.page_ids().size() == pages["pages"].size());
  for (const bool on : {false, true}) {
    CAPTURE(on);
    view.set_values(Json::object({{"lantern.enabled", on}}));
    CHECK(view.present("demo.workbench") == on);
    // Related: the Overview's link to it is there only while it is present.
    REQUIRE(view.open("demo.overview"));
    CHECK(move_to(view, "related:demo.workbench") == on);
    // The rail: with Records open, its entry is there only while it is present.
    REQUIRE(view.open("demo.log"));
    DisplayList list;
    view.layout(Viewport{1920, 2160, 1.0f}, test::fonts(), list);
    bool in_rail = false;
    for (const auto& [name, bounds] : view.all_bounds()) {
      in_rail = in_rail || name == "rail:demo.workbench";
    }
    CHECK(in_rail == on);
  }
}

namespace {

// A text item's words, and the first item with these words.
std::string_view words_of(const DisplayList& l, const Item& item) {
  return std::string_view(l.text).substr(item.text_first, item.text_size);
}

const Item* item_with(const DisplayList& l, std::string_view words) {
  for (const Item& item : l.items) {
    if (item.shape == Shape::text && words_of(l, item) == words) {
      return &item;
    }
  }
  return nullptr;
}

}  // namespace

TEST_CASE("an in-game table: its columns' labels over a slot each, a numeric one right-aligned, a missing cell leaving "
          "its slot empty (D260)") {
  PageView view = loaded("demo", "demo.keepers");
  view.set_topic("lantern.keepers", Json::parse(R"({"columns": [{"id": "name", "label": "Keeper"},
    {"id": "station", "label": "Station"}, {"id": "days", "label": "Days kept", "numeric": true}, {"id": "note", "label": "Note"}],
    "rows": [{"name": "Ada Marsh", "station": "Harbour wall", "days": "12", "note": "Steady"},
             {"name": "Tamsin Vey", "days": "3", "note": "New"}]})"));
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
  const Item* keeper = item_with(list, "Keeper");
  const Item* post = item_with(list, "Station");
  const Item* days = item_with(list, "Days kept");
  const Item* note = item_with(list, "Note");
  const Item* wall = item_with(list, "Harbour wall");
  const Item* twelve = item_with(list, "12");
  const Item* three = item_with(list, "3");
  const Item* steady = item_with(list, "Steady");
  const Item* fresh = item_with(list, "New");
  REQUIRE(keeper != nullptr);
  REQUIRE(post != nullptr);
  REQUIRE(days != nullptr);
  REQUIRE(note != nullptr);
  REQUIRE(wall != nullptr);
  REQUIRE(twelve != nullptr);
  REQUIRE(three != nullptr);
  REQUIRE(steady != nullptr);
  REQUIRE(fresh != nullptr);
  // Room between a number's column and the words after it: 24 px at least at a scale of 1 (D399).
  CHECK(steady->rect.x - twelve->rect.right() >= 24 * 1.25f - 1);
  // The header above the rows, its labels where their columns are.
  CHECK(keeper->rect.y < wall->rect.y);
  CHECK(post->rect.y == keeper->rect.y);
  CHECK(post->rect.x == wall->rect.x);
  CHECK(note->rect.x == steady->rect.x);
  CHECK(keeper->colour == grace::tokens::Colour::ink_mute);
  CHECK(wall->colour == grace::tokens::Colour::ink_body);
  // A numeric column: its label and its cells end at its slot's right.
  const auto right = [](const Item* item) { return item->rect.x + item->rect.w; };
  CHECK(std::abs(right(days) - right(twelve)) <= 1.0f);
  CHECK(std::abs(right(days) - right(three)) <= 1.0f);
  CHECK(twelve->rect.x > post->rect.x);
  // The second row has no station: its slot stays empty, and its note is where the first row's is.
  CHECK(fresh->rect.x == steady->rect.x);
  CHECK(fresh->rect.y > steady->rect.y);
  CHECK(list.dump().find("  ·  ") == std::string::npos);  // nothing joined
}

TEST_CASE("a narrow in-game table moves its last columns into each row's drawer, opened with Enter (§4.2.5, D327)") {
  PageView view = loaded("demo", "demo.keepers");
  Json columns = Json::array({{{"id", "name"}, {"label", "Keeper"}}});
  Json row = Json::object({{"name", "Ada Marsh"}});
  for (int k = 1; k <= 14; ++k) {
    const std::string id = "c" + std::to_string(k);
    columns.push_back({{"id", id}, {"label", "Col " + std::to_string(k)}});
    if (k != 2) {
      row[id] = std::to_string(k * 10);
    }
  }
  view.set_topic("lantern.keepers", Json{{"columns", columns}, {"rows", Json::array({row})}});
  DisplayList list;
  view.layout(Viewport{1280, 720, 1.0f}, test::fonts(), list);
  std::string dump = list.dump();
  // The first columns in slots of a readable width under their header line; the last in the drawer, closed.
  CHECK(item_with(list, "Keeper") != nullptr);
  CHECK(item_with(list, "Col 1") != nullptr);
  CHECK(item_with(list, "Col 14") == nullptr);
  CHECK(item_with(list, "140") == nullptr);
  CHECK(dump.find("Col 1 10  \u00b7") == std::string::npos);  // no longer joined after their labels (D260)
  std::size_t narrow_slots = 0;
  for (int k = 1; k <= 14; ++k) {
    narrow_slots += item_with(list, "Col " + std::to_string(k)) != nullptr ? 1 : 0;
  }
  CHECK(narrow_slots >= 1);
  CHECK(narrow_slots < 14);
  // The row gains its drawer's mark and focus stop: Enter opens it, each moved column's label and value, the empty
  // Col 2's left out as a drawer leaves an empty column out (D262).
  REQUIRE(move_to(view, "drawer:lantern.keepers/#0"));
  press(view, Key::activate);
  view.layout(Viewport{1280, 720, 1.0f}, test::fonts(), list);
  CHECK(item_with(list, "Col 14") != nullptr);
  CHECK(item_with(list, "140") != nullptr);
  // Wider, at the same scale: more columns keep their slots, fewer go to the drawer.
  PageView wide = loaded("demo", "demo.keepers");
  wide.set_topic("lantern.keepers", Json{{"columns", columns}, {"rows", Json::array({row})}});
  DisplayList wide_list;
  wide.layout(Viewport{2560, 1440, 1.0f}, test::fonts(), wide_list);
  std::size_t wide_slots = 0;
  for (int k = 1; k <= 14; ++k) {
    wide_slots += item_with(wide_list, "Col " + std::to_string(k)) != nullptr ? 1 : 0;
  }
  CHECK(wide_slots >= narrow_slots);
  // Three columns at 1920 by 1080 keep all three, with no drawer (as before).
  PageView three = loaded("demo", "demo.keepers");
  three.set_topic("lantern.keepers", Json::parse(R"({"columns": [{"id": "name", "label": "Keeper"},
    {"id": "post", "label": "Post"}, {"id": "shift", "label": "Shift"}],
    "rows": [{"id": "k1", "name": "Orla Venn", "post": "North light", "shift": "Night"}]})"));
  three.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  CHECK(item_with(list, "Night") != nullptr);
  CHECK_FALSE(move_to(three, "drawer:lantern.keepers/k1"));
}

namespace {

// The demo's signals (protocol 1.33, D400): a table whose rows open a document.
constexpr const char* kSignals = R"({"columns": [
    {"id": "signal", "label": "Signal", "tag": "kind", "tag_tone": "kind_tone", "dot": "answer_tone"},
    {"id": "ship", "label": "Ship"}, {"id": "first", "label": "First flash", "numeric": true, "tone": "first_tone"},
    {"id": "answer", "label": "Answer", "tone": "answer_tone"}, {"id": "night", "label": "Night"}],
  "rows": [
    {"id": "s2", "signal": "Name yourself", "kind": "Question", "kind_tone": "kind6", "answer_tone": "ember",
     "ship": "The Low Tide", "first": "2.9 s", "first_tone": "rot", "answer": "By the second lamp", "night": "59"},
    {"id": "s1", "signal": "Storm by morning", "kind": "Warning", "kind_tone": "purple", "answer_tone": 7,
     "ship": "Old Merriment", "first": "0.6 s", "answer": "Answered", "night": "58"},
    {"id": "not a key", "signal": "Smudged", "ship": "Unread", "night": "57"}]})";

constexpr const char* kSignal = R"({"title": "Name yourself", "blocks": [{"heading": "Sent"},
    {"code": "NAME YOURSELF."}, {"column": true}, {"heading": "Answered"}, {"code": "THE LOW TIDE."}]})";

}  // namespace

TEST_CASE("a table's row opens its document under it, watched only while it is open (protocol 1.33, D400)") {
  PageView view = loaded("demo", "demo.log");
  view.set_topic("lantern.signals", Json::parse(kSignals));
  const auto waiting = [](const std::string& dump) {  // the page's parts that say they are on their way
    const std::string words = "Loading\u2026";
    std::size_t n = 0;
    for (std::size_t at = dump.find(words); at != std::string::npos; at = dump.find(words, at + 1)) {
      ++n;
    }
    return n;
  };
  const std::size_t others = waiting(laid_out(view));
  CHECK_FALSE(has(view.component_topics(), "lantern.signal/s2"));
  REQUIRE(move_to(view, "drawer:lantern.signals/s2"));
  press(view, Key::activate);
  CHECK(has(view.component_topics(), "lantern.signal/s2"));
  CHECK(waiting(laid_out(view)) == others + 1);  // on its way
  view.set_topic("lantern.signal/s2", Json::parse(kSignal));
  std::string dump = laid_out(view);
  CHECK(shows(dump, "NAME YOURSELF."));
  CHECK(shows(dump, "THE LOW TIDE."));
  CHECK(waiting(dump) == others);

  // Another row: one open a table, the first let go of, and nothing kept of it for the next opening.
  REQUIRE(move_to(view, "drawer:lantern.signals/s1"));
  press(view, Key::activate);
  CHECK(has(view.component_topics(), "lantern.signal/s1"));
  CHECK_FALSE(has(view.component_topics(), "lantern.signal/s2"));
  CHECK_FALSE(shows(laid_out(view), "NAME YOURSELF."));
  press(view, Key::back);  // Esc closes it, and stays on its row
  CHECK(view.focused() == "drawer:lantern.signals/s1");
  CHECK_FALSE(has(view.component_topics(), "lantern.signal/s1"));
  REQUIRE(up_to(view, "drawer:lantern.signals/s2"));
  press(view, Key::activate);
  dump = laid_out(view);
  CHECK(waiting(dump) == others + 1);
  CHECK_FALSE(shows(dump, "NAME YOURSELF."));

  // A row whose key can't be a topic's opens nothing: no mark, no focus stop.
  CHECK_FALSE(move_to(view, "drawer:lantern.signals/not a key"));
  // Its row gone, so is its document.
  Json fewer = Json::parse(kSignals);
  fewer["rows"].erase(0);
  view.set_topic("lantern.signals", fewer);
  laid_out(view);
  CHECK_FALSE(has(view.component_topics(), "lantern.signal/s2"));
}

TEST_CASE("an opened row's document stands in two columns where each has room, one after the other elsewhere (D400)") {
  PageView view = loaded("demo", "demo.log");
  view.set_topic("lantern.signals", Json::parse(kSignals));
  laid_out(view);
  REQUIRE(move_to(view, "drawer:lantern.signals/s2"));
  press(view, Key::activate);
  view.set_topic("lantern.signal/s2", Json::parse(kSignal));
  DisplayList list;
  const auto lay = [&](float w, float h, float s) {
    view.layout(Viewport{w, h, s}, test::fonts(), list);
    view.layout(Viewport{w, h, s}, test::fonts(), list);
    REQUIRE(item_with(list, "Sent") != nullptr);
    REQUIRE(item_with(list, "Answered") != nullptr);
    REQUIRE(item_with(list, "NAME YOURSELF.") != nullptr);
    REQUIRE(item_with(list, "THE LOW TIDE.") != nullptr);
  };
  lay(1920, 2160, 1.25f);  // tall, for only the lines in view are drawn
  // The second half beside the first, their headings on one line, neither past the other.
  CHECK(item_with(list, "Sent")->rect.y == item_with(list, "Answered")->rect.y);
  CHECK(item_with(list, "THE LOW TIDE.")->rect.x > item_with(list, "NAME YOURSELF.")->rect.x + 320 * 1.25f);
  // What the row had no room for is above it, and the next row below both.
  const Item* next = item_with(list, "Storm by morning");
  REQUIRE(next != nullptr);
  CHECK(next->rect.y > item_with(list, "THE LOW TIDE.")->rect.bottom());
  lay(1024, 2160, 1.25f);
  CHECK(item_with(list, "Answered")->rect.y > item_with(list, "NAME YOURSELF.")->rect.bottom());
  CHECK(item_with(list, "Answered")->rect.x == item_with(list, "Sent")->rect.x);
}

TEST_CASE("an open row's line stays at the page's top while its document is read past it, and closes it (D407)") {
  PageView view = loaded("demo", "demo.log");
  view.set_topic("lantern.signals", Json::parse(kSignals));
  DisplayList list;
  const Viewport port{1920, 1080, 1.0f};
  const auto lay = [&] { view.layout(port, test::fonts(), list); };
  const std::string id = "drawer:lantern.signals/s2";
  const auto open = [&] {
    lay();
    REQUIRE((view.focused() == id || move_to(view, id)));
    press(view, Key::activate);
    Json doc = Json::parse(kSignal);
    std::string lines;
    for (int i = 0; i < 300; ++i) {
      lines += "LINE " + std::to_string(i) + "\n";
    }
    doc["blocks"][1]["code"] = lines;
    view.set_topic("lantern.signal/s2", doc);
    lay();
  };
  // Words in sight: a row above the page's top is still in the list, cut by its clip.
  const auto seen = [&](std::string_view words) {
    std::vector<Item> found;
    for (const Item& item : list.items) {
      if (item.shape == Shape::text && words_of(list, item) == words &&
          item.rect.y >= list.clips[item.clip].y && item.rect.y < list.clips[item.clip].bottom()) {
        found.push_back(item);
      }
    }
    return found;
  };
  open();
  CHECK(seen("Name yourself").size() == 1);
  // Read down past it: the focus stays on the row, and its line is under the labels, all its cells on it.
  for (int i = 0; i < 6; ++i) {
    press(view, Key::down);
    lay();
  }
  REQUIRE(view.focused() == id);
  REQUIRE(view.scroll() > 1500);
  REQUIRE(seen("First flash").size() == 1);
  REQUIRE(seen("Name yourself").size() == 1);
  const Rect label = seen("First flash")[0].rect;
  const Rect line = seen("Name yourself")[0].rect;
  CHECK(line.y > label.bottom());
  CHECK(line.y < label.bottom() + 40);
  REQUIRE(seen("2.9 s").size() == 1);
  CHECK(seen("2.9 s")[0].rect.y == line.y);
  CHECK(seen("The Low Tide").size() == 1);
  const PageView::Bounds bar = view.bounds_of(id);
  CHECK(bar.row.y < line.y);
  CHECK(bar.row.bottom() > line.bottom());
  // It is in sight, so Enter closes it at once, and its row comes back under the labels.
  press(view, Key::activate);
  lay();
  CHECK_FALSE(has(view.component_topics(), "lantern.signal/s2"));
  CHECK(view.focused() == id);
  REQUIRE(seen("Name yourself").size() == 1);
  CHECK(seen("Name yourself")[0].rect.y > seen("First flash")[0].rect.bottom());
  // So does a press on it, with the page turned by the wheel; what it covers takes none.
  open();
  view.pointer(Pointer{Pointer::Kind::wheel, 900, 600, -30});
  lay();
  REQUIRE(seen("Name yourself").size() == 1);
  const PageView::Bounds again = view.bounds_of(id);
  REQUIRE(again.row.h > 0);
  view.pointer(Pointer{Pointer::Kind::press, again.row.x + 200, again.row.y + again.row.h / 2});
  view.pointer(Pointer{Pointer::Kind::release, again.row.x + 200, again.row.y + again.row.h / 2});
  lay();
  CHECK_FALSE(has(view.component_topics(), "lantern.signal/s2"));
  CHECK(view.bounds_of(id).row.h > 0);
  // The document's end takes it away: nothing of it over the rows after.
  Json longer = Json::parse(kSignals);
  for (int i = 0; i < 40; ++i) {
    Json row = longer["rows"][1];
    row["id"] = "more" + std::to_string(i);
    row["signal"] = "Another " + std::to_string(i);
    longer["rows"].push_back(row);
  }
  view.set_topic("lantern.signals", longer);
  open();
  bool pushed = false;  // up out of its place by the document's end
  for (int i = 0; i < 400 && !pushed; ++i) {
    // Quickly to the document's end, then a little at a time.
    view.pointer(Pointer{Pointer::Kind::wheel, 900, 600, seen("Storm by morning").empty() ? -1.0f : -0.1f});
    lay();
    const std::vector<Item> next = seen("Storm by morning");
    const std::vector<Item> own = seen("Name yourself");
    if (!next.empty() && !own.empty()) {
      CHECK(next[0].rect.y > own[0].rect.y + 20);
      pushed = pushed || own[0].rect.y < line.y;
    }
  }
  CHECK(pushed);
}

TEST_CASE("a cell's words, its dot and its tag take the tones its row names, and no other word is a colour (D400)") {
  PageView view = loaded("demo", "demo.log");
  view.set_topic("lantern.signals", Json::parse(kSignals));
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  const auto ink = [&](const char* words) {
    const Item* item = item_with(list, words);
    REQUIRE_MESSAGE(item != nullptr, words);
    return item->colour;
  };
  CHECK(ink("2.9 s") == grace::tokens::Colour::rot);
  CHECK(ink("By the second lamp") == grace::tokens::Colour::ember);
  CHECK(ink("Question") == grace::tokens::Colour::graph_tone_6);
  CHECK(ink("0.6 s") == grace::tokens::Colour::ink_body);     // none named
  CHECK(ink("Warning") == grace::tokens::Colour::ink_mute);   // a word that is no tone
  CHECK(ink("Answered") == grace::tokens::Colour::ink_body);  // not a word at all
  // The dot before the first row's words alone, on their line; its room kept in every row, so that the words line up.
  const Item* words = item_with(list, "Name yourself");
  const Item* plain = item_with(list, "Storm by morning");
  REQUIRE(words != nullptr);
  REQUIRE(plain != nullptr);
  CHECK(words->rect.x == plain->rect.x);
  std::size_t dots = 0;
  for (const Item& item : list.items) {
    if (item.shape == Shape::circle && item.colour == grace::tokens::Colour::ember) {
      ++dots;
      CHECK(item.rect.x + 16 == words->rect.x);
      CHECK(item.rect.y > words->rect.y);
      CHECK(item.rect.bottom() < words->rect.bottom());
    }
  }
  CHECK(dots == 1);
}

TEST_CASE("a description's row_detail names a family the space declares, on a table (D400)") {
  const auto& s = test::space("demo");
  const auto refused = [&](auto change) {
    Json pages = Json::parse(s.pages);
    for (Json& page : pages["pages"]) {
      for (Json& section : page["sections"]) {
        for (Json& block : section["blocks"]) {
          if (block.contains("row_detail")) {
            change(block);
          }
        }
      }
    }
    PageView view;
    std::string why;
    const bool taken = view.load(test::decoded<grace::protocol::SpacePages>(pages.dump()),
                                 test::decoded<grace::protocol::SettingsDescription>(s.settings), why);
    return taken ? std::string() : why;
  };
  CHECK(refused([](Json&) {}).empty());
  CHECK(refused([](Json& block) { block["row_detail"]["family"] = "lantern.nowhere"; }).find("a row's detail") !=
        std::string::npos);
  CHECK_FALSE(refused([](Json& block) { block["component"] = "document"; }).empty());
}

TEST_CASE("a computed sentence wraps to its card in game, and a tile's unit is small after its value (D260)") {
  PageView view = loaded("demo", "demo.overview");
  const std::string sentence =
      "The lantern burns steady through the night, its wick trimmed at dusk, its oil topped up from the north store, "
      "and its glass wiped clean of the harbour's salt by the keeper on watch before the second bell.";
  view.set_topic("lantern.status", Json{{"tiles", Json::array({{{"label", "Oil"}, {"value", "21 of 24"},
                                                                {"unit", "shown"}}})},
                                       {"sentence", sentence}});
  DisplayList list;
  view.layout(Viewport{1280, 720, 1.0f}, test::fonts(), list);
  std::vector<const Item*> lines;
  for (const Item& item : list.items) {
    const std::string_view w = words_of(list, item);
    if (item.shape == Shape::text && !w.empty() && sentence.find(w) != std::string::npos && w.size() > 8) {
      lines.push_back(&item);
    }
  }
  REQUIRE(lines.size() >= 2);
  CHECK(item_with(list, sentence) == nullptr);  // never one cut line
  std::string joined;
  for (const Item* line : lines) {
    std::string_view w = words_of(list, *line);
    while (!w.empty() && w.back() == ' ') {
      w.remove_suffix(1);  // a wrapped line keeps the space it broke at
    }
    joined += (joined.empty() ? "" : " ") + std::string(w);
    CHECK(line->rect.x == lines.front()->rect.x);
  }
  CHECK(joined == sentence);
  CHECK(lines[1]->rect.y > lines[0]->rect.y);
  // The tile: its value in the display face, its unit after it, smaller and muted, on the value's foot.
  const Item* value = item_with(list, "21 of 24");
  const Item* unit = item_with(list, "shown");
  REQUIRE(value != nullptr);
  REQUIRE(unit != nullptr);
  CHECK(unit->rect.x > value->rect.x + value->rect.w);
  CHECK(unit->rect.h < value->rect.h);
  CHECK(unit->colour == grace::tokens::Colour::ink_mute);
  CHECK(unit->rect.y + unit->rect.h <= value->rect.y + value->rect.h + 1.0f);
  CHECK(unit->rect.y > value->rect.y);
}

TEST_CASE("a statement and a key-value list's value wrap in game (D261; a setting's help in the 1280x800 menu golden)") {
  // Each line's words, trailing spaces dropped, joined again: the whole text, never one cut line.
  const auto lines_of = [](const DisplayList& l, const std::string& whole) {
    std::vector<const Item*> found;
    for (const Item& item : l.items) {
      std::string_view w = words_of(l, item);
      while (!w.empty() && w.back() == ' ') {
        w.remove_suffix(1);
      }
      if (item.shape == Shape::text && w.size() > 6 && whole.find(w) != std::string::npos && w != whole) {
        found.push_back(&item);
      }
    }
    return found;
  };
  const auto joined = [](const DisplayList& l, const std::vector<const Item*>& lines) {
    std::string out;
    for (const Item* line : lines) {
      std::string_view w = words_of(l, *line);
      while (!w.empty() && w.back() == ' ') {
        w.remove_suffix(1);
      }
      out += (out.empty() ? "" : " ") + std::string(w);
    }
    return out;
  };
  // A statement of the page data's, on a narrow menu at a large scale.
  PageView festival = loaded("demo", "demo.festival");
  DisplayList list;
  festival.layout(Viewport{1280, 800, 1.5f}, test::fonts(), list);
  const std::string statement =
      "A later version strings small lights about the lantern for the festival. This version keeps the lantern alone.";
  std::vector<const Item*> lines = lines_of(list, statement);
  REQUIRE(lines.size() >= 2);
  CHECK(joined(list, lines) == statement);
  CHECK(lines[1]->rect.y > lines[0]->rect.y);
  CHECK(item_with(list, statement) == nullptr);
  // A key-value list's long value, in its two thirds; the next row below it.
  PageView about = loaded("graceui", "graceui.about");
  const std::string built =
      "Dear ImGui and MinHook in game, a small server of its own for the browser view, and a pure core of page data, "
      "settings and focus that both views share, with its tests run on two toolchains.";
  about.set_topic("graceui.about", Json{{"items", Json::array({{{"label", "Built on"}, {"value", built}},
                                                               {{"label", "Licence"}, {"value", "MIT"}}})}});
  about.layout(Viewport{1280, 800, 1.5f}, test::fonts(), list);
  lines = lines_of(list, built);
  REQUIRE(lines.size() >= 2);
  CHECK(joined(list, lines) == built);
  const Item* licence = item_with(list, "Licence");
  REQUIRE(licence != nullptr);
  CHECK(licence->rect.y > lines.back()->rect.y);
}

namespace {

// A built-in space's page, its pages changed first by `change` (a test's own variant of the space's data).
PageView loaded_changed(std::string_view id, std::string_view page, const std::function<void(Json&)>& change) {
  const auto& s = test::space(id);
  Json pages = Json::parse(s.pages);
  change(pages);
  PageView view;
  std::string why;
  REQUIRE_MESSAGE(view.load(test::decoded<grace::protocol::SpacePages>(pages.dump()),
                            test::decoded<grace::protocol::SettingsDescription>(s.settings), why),
                  why);
  REQUIRE(view.open(page));
  return view;
}

Json& page_of(Json& pages, std::string_view id) {
  for (Json& p : pages["pages"]) {
    if (p["id"] == id) {
      return p;
    }
  }
  FAIL("no page " << id);
  return pages;
}

TEST_CASE("what a form holds, and what a page's own buttons were refused, are that page's alone (D438)") {
  // Two pages whose sections, forms and buttons have the same names, as EldenNet's First light and Providers have.
  PageView view = loaded_changed("demo", "demo.keepers", [](Json& pages) {
    Json hire = Json::object();
    for (const Json& section : page_of(pages, "demo.keepers")["sections"]) {
      if (section["id"] == "hire") {
        hire = section;
      }
    }
    REQUIRE(hire.contains("blocks"));
    hire["actions"] = Json::parse(
        R"([{"id": "ask", "label": "Ask around", "command": "keepers.hire", "tone": "secondary"}])");
    for (Json& section : page_of(pages, "demo.keepers")["sections"]) {
      if (section["id"] == "hire") {
        section = hire;
      }
    }
    page_of(pages, "demo.behaviour")["tabs"][0]["sections"].push_back(hire);
    pages["slow_commands"].push_back("keepers.hire");
  });
  const auto drawn = [&](std::string_view words) {
    DisplayList list;
    view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
    return list.dump().find(words) != std::string::npos;
  };
  const auto fill = [&](std::string_view words) {
    REQUIRE(down_to(view, "field:hire/0/name"));
    press(view, Key::activate);
    type(view, words);
    view.edit(EditInput{EditKey::enter});
  };
  const auto asked = [&](std::string_view id) { return PageView::of_page(id, view.page()); };
  fill("Orla Venn");
  REQUIRE(view.open("demo.behaviour"));
  CHECK(view.form_value("hire/0/name").empty());
  CHECK_FALSE(drawn("Orla Venn"));
  fill("Wren Halloway");
  REQUIRE(view.open("demo.keepers"));
  CHECK(view.form_value("hire/0/name") == "Orla Venn");  // as it was left
  CHECK(drawn("Orla Venn"));
  // Sent, and the page left: the other page's button works, and its words are its own when the answer comes.
  REQUIRE(down_to(view, "submit:hire/0"));
  REQUIRE(press(view, Key::activate).kind == Action::Kind::command);
  const std::string first = asked("hire/0");
  CHECK(view.running("submit:hire/0"));
  REQUIRE(view.open("demo.behaviour"));
  CHECK_FALSE(view.running("submit:hire/0"));
  CHECK_FALSE(drawn("Working…"));
  view.finished("keepers.hire");
  view.accepted(first);
  CHECK(view.form_value("hire/0/name") == "Wren Halloway");
  REQUIRE(view.open("demo.keepers"));
  CHECK(view.form_value("hire/0/name").empty());  // taken
  // Refused while its page is open: its words under it, gone with the visit, and never on the other page.
  fill("Orla Venn");
  REQUIRE(down_to(view, "submit:hire/0"));
  press(view, Key::activate);
  view.finished("keepers.hire");
  view.refused(first, "A keeper of that name is on the roster.");
  CHECK(drawn("A keeper of that name is on the roster."));
  REQUIRE(view.open("demo.behaviour"));
  CHECK_FALSE(drawn("A keeper of that name is on the roster."));
  REQUIRE(view.open("demo.keepers"));
  CHECK_FALSE(drawn("A keeper of that name is on the roster."));
  CHECK(view.form_value("hire/0/name") == "Orla Venn");  // what was typed is kept (D195)
  // Refused once the page has been left, a form, a section's button and the header's alike: nothing is said here, and
  // focus stays where it is.
  const std::string button = asked("hire/ask");
  const std::string header = asked("action:ask");
  REQUIRE(view.open("demo.behaviour"));
  const std::string stood = view.focused();
  for (const std::string& where : {first, button, header}) {
    view.refused(where, "Not while the lamp is lit.");
  }
  CHECK(view.focused() == stood);
  CHECK_FALSE(drawn("Not while the lamp is lit."));
  view.refused(asked("hire/ask"), "Not while the lamp is lit.");  // and on its own page it is said
  CHECK(drawn("Not while the lamp is lit."));
  // A row's refusal names no page, whatever its key holds.
  REQUIRE(view.open("demo.keepers"));
  view.set_topic("lantern.keepers", Json::parse(R"({"columns": [{"id": "name", "label": "Keeper"}],
    "rows": [{"id": "k\n1", "name": "Orla Venn"}]})"));
  view.refused("lantern.keepers/k\n1/dismiss", "Orla is on watch.");
  CHECK(drawn("Orla is on watch."));
}

TEST_CASE("a header switch with words to confirm asks them before it is turned on, never before it is off (1.34, D410)") {
  const char* const kWords = "The bell warns of fog. Hush it all the same?";
  const auto with = [&](const std::function<void(Json&)>& change) {
    return loaded_changed("demo", "demo.overview", [&](Json& pages) { change(page_of(pages, "demo.overview")); });
  };
  PageView view = with([&](Json& page) { page["actions"][1]["confirm"] = kWords; });
  const auto hushed = [&](bool on) {
    view.set_topic("lantern.status", Json::object({{"sentence", "Steady."}, {"hushed", on}}));
  };
  hushed(false);
  laid_out(view);
  REQUIRE(up_to(view, "action:hush"));
  CHECK_FALSE(shows(laid_out(view), kWords));
  CHECK(press(view, Key::activate).kind == Action::Kind::none);  // the first press asks, its words under the page's
  CHECK(shows(laid_out(view), "Press again to confirm"));
  CHECK(shows(laid_out(view), kWords));
  // Beside the page's description where both fit on its line, and nothing moves; under it in a narrow window (D412).
  DisplayList list;
  const auto top_of = [&](float width, std::string_view words) {
    view.layout(Viewport{width, 1080, 1.0f}, test::fonts(), list);
    const Item* item = item_with(list, words);
    REQUIRE(item != nullptr);
    return item->rect.y;
  };
  const std::string about = "The lantern at a glance: its flame, its oil and its last trim.";
  CHECK(top_of(1920, kWords) == top_of(1920, about));
  CHECK(top_of(800, kWords) > top_of(800, about));
  press(view, Key::down);  // another key lets the question go
  CHECK_FALSE(shows(laid_out(view), kWords));
  REQUIRE(up_to(view, "action:hush"));
  press(view, Key::activate);
  const Action sent = press(view, Key::activate);
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.args == Json::object({{"on", true}}));
  CHECK_FALSE(shows(laid_out(view), kWords));
  // Asked, and turned on meanwhile in the other view: the second press turns nothing off.
  press(view, Key::activate);
  hushed(true);
  CHECK_FALSE(shows(laid_out(view), kWords));
  CHECK(press(view, Key::activate).kind == Action::Kind::none);
  const Action off = press(view, Key::activate);  // off at once, unasked
  REQUIRE(off.kind == Action::Kind::command);
  CHECK(off.command.args == Json::object({{"on", false}}));
}

TEST_CASE("a button that asks is never narrower than at rest: a second press at one place is the same button's (D413)") {
  for (const char* label : {"Hush the bell", "Show everything, with what is still to come"}) {
    CAPTURE(label);
    PageView view = loaded_changed("demo", "demo.overview", [&](Json& pages) {
      Json& hush = page_of(pages, "demo.overview")["actions"][1];
      hush["label"] = label;
      hush["confirm"] = "The bell warns of fog. Hush it all the same?";
    });
    view.set_topic("lantern.status", Json::object({{"sentence", "Steady."}, {"hushed", false}}));
    laid_out(view);
    const Rect at_rest = view.bounds_of("action:hush").row;
    const float x = at_rest.x + 2;  // its far end, where the button beside it would come
    const float y = at_rest.y + at_rest.h / 2;
    CHECK(view.pointer(Pointer{Pointer::Kind::press, x, y}).kind == Action::Kind::none);
    view.pointer(Pointer{Pointer::Kind::release, x, y});
    CHECK(shows(laid_out(view), "Press again to confirm"));
    CHECK(view.bounds_of("action:hush").row.x <= at_rest.x);
    const Action sent = view.pointer(Pointer{Pointer::Kind::press, x, y});
    REQUIRE(sent.kind == Action::Kind::command);
    CHECK(sent.command.name == "bell.hush");
  }
}

TEST_CASE("a header switch's question, let go of, does not come back (D410, D413)") {
  const char* const kWords = "The bell warns of fog. Hush it all the same?";
  PageView view = loaded_changed("demo", "demo.overview", [&](Json& pages) {
    page_of(pages, "demo.overview")["actions"][1]["confirm"] = kWords;
  });
  const auto status = [&](Json hushed) {
    view.set_topic("lantern.status", Json::object({{"sentence", "Steady."}, {"hushed", std::move(hushed)}}));
    return laid_out(view);
  };
  status(false);
  // Turned on elsewhere while it asks, or its state lost, and then off again.
  for (const Json& between : {Json(true), Json("neither")}) {
    REQUIRE(up_to(view, "action:hush"));
    press(view, Key::activate);
    CHECK(shows(laid_out(view), kWords));
    CHECK_FALSE(shows(status(between), kWords));
    CHECK_FALSE(shows(status(false), kWords));
    CHECK(press(view, Key::activate).kind == Action::Kind::none);  // it asks anew
    press(view, Key::down);
  }
  // A press in the top bar lets it go too.
  REQUIRE(up_to(view, "action:hush"));
  press(view, Key::activate);
  CHECK(shows(laid_out(view), kWords));
  const Rect quick = view.bounds_of("top:quick").row;
  REQUIRE(quick.w > 0);
  view.pointer(Pointer{Pointer::Kind::press, quick.x + 4, quick.y + 4});
  CHECK_FALSE(shows(laid_out(view), kWords));
}

TEST_CASE("what a confirmation asks is read in game: under a section's head and under a row, till it is let go (D410)") {
  PageView view = loaded("demo", "demo.keepers");
  view.set_topic("lantern.keepers", kKeepers);
  laid_out(view);
  const auto reach = [&](std::string_view id, Key key) {
    for (int i = 0; i < 20 && view.focused() != id; ++i) {
      press(view, key);
    }
    REQUIRE(view.focused() == id);
  };
  const char* const kAll = "Every keeper leaves the roster, with their ward words.";
  const char* const kOne = "The keeper leaves the roster, with their ward word.";
  reach("section-action:roster/dismiss_all", Key::up);
  CHECK_FALSE(shows(laid_out(view), kAll));
  press(view, Key::activate);
  CHECK(shows(laid_out(view), kAll));
  reach("row:lantern.keepers/k1/dismiss", Key::down);
  CHECK_FALSE(shows(laid_out(view), kAll));
  press(view, Key::activate);
  CHECK(shows(laid_out(view), kOne));
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  const Item* asked = item_with(list, kOne);
  const Item* button = item_with(list, "Press again to confirm");
  REQUIRE(asked != nullptr);
  REQUIRE(button != nullptr);
  CHECK(asked->rect.right() > button->rect.x);  // on the button's side, under it (D412)
  CHECK(asked->rect.y > button->rect.y);
  press(view, Key::back);  // the question alone is let go, and the page is as it was
  CHECK(view.focused() == "row:lantern.keepers/k1/dismiss");
  CHECK_FALSE(shows(laid_out(view), kOne));
}

std::size_t count_shape(const DisplayList& l, Shape shape) {
  return static_cast<std::size_t>(
      std::count_if(l.items.begin(), l.items.end(), [&](const Item& item) { return item.shape == shape; }));
}

}  // namespace

TEST_CASE("an open row is known by its document's key, so rows before it never open another (D405)") {
  PageView view = loaded_changed("demo", "demo.log", [](Json& pages) {
    for (Json& page : pages["pages"]) {
      for (Json& section : page.contains("sections") ? page["sections"] : page["none"]) {
        for (Json& block : section["blocks"]) {
          if (block.contains("row_detail")) {
            block["row_detail"]["key"] = "call";
          }
        }
      }
      page.erase("none");
    }
  });
  Json signals = Json::parse(kSignals);
  for (Json& row : signals["rows"]) {
    row["call"] = row["id"];
    row.erase("id");
  }
  view.set_topic("lantern.signals", signals);
  laid_out(view);
  REQUIRE(move_to(view, "drawer:lantern.signals/s2"));
  press(view, Key::activate);
  CHECK(has(view.component_topics(), "lantern.signal/s2"));
  Json newer = signals["rows"][0];
  newer["call"] = "s9";
  newer["signal"] = "A new one";
  signals["rows"].insert(signals["rows"].begin(), newer);
  view.set_topic("lantern.signals", signals);
  laid_out(view);
  CHECK(has(view.component_topics(), "lantern.signal/s2"));
  CHECK_FALSE(has(view.component_topics(), "lantern.signal/s9"));
  CHECK(view.focused() == "drawer:lantern.signals/s2");
}

TEST_CASE("a press is on what the player saw there, whatever came before it was drawn again (D405)") {
  PageView view = loaded("demo", "demo.keepers");
  view.set_topic("lantern.keepers", kKeepers);
  laid_out(view);
  const PageView::Bounds second = view.bounds_of("row:lantern.keepers/k2/dismiss");
  REQUIRE(second.row.w > 0);
  // A row comes before the others, and the press before the next layout.
  Json more = kKeepers;
  Json fresh = kKeepers["rows"][0];
  fresh["id"] = "k0";
  fresh["name"] = "Wren Holt";
  more["rows"].insert(more["rows"].begin(), fresh);
  view.set_topic("lantern.keepers", more);
  const auto press_at = [&](const PageView::Bounds& at) {
    return view.pointer(Pointer{Pointer::Kind::press, at.control.x + at.control.w / 2, at.control.y + at.control.h / 2});
  };
  CHECK(press_at(second).kind == Action::Kind::none);  // it asks first
  CHECK(view.focused() == "row:lantern.keepers/k2/dismiss");
  const Action sent = press(view, Key::activate);
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.args["id"] == "k2");
  // Its row gone meanwhile: a press there is on nothing, not on the row that took its place.
  laid_out(view);
  const PageView::Bounds third = view.bounds_of("row:lantern.keepers/k3/dismiss");
  REQUIRE(third.row.w > 0);
  more["rows"].erase(3);
  view.set_topic("lantern.keepers", more);
  view.set_topic("lantern.keepers", more);  // and again: still what was seen
  const std::string before = view.focused();
  CHECK(press_at(third).kind == Action::Kind::none);
  CHECK(view.focused() == before);
  // A category's press closes another's pages: a press on one of those in the same wake reads no further than the rail.
  PageView wide = loaded("demo", "demo.log");
  laid_out(wide);
  const PageView::Bounds last = wide.bounds_of("rail:demo.year");
  const PageView::Bounds other = wide.bounds_of("rail:lanterns");
  REQUIRE(last.row.w > 0);
  REQUIRE(other.row.w > 0);
  for (const PageView::Bounds& at : {other, last, other, last}) {
    wide.pointer(Pointer{Pointer::Kind::press, at.row.x + at.row.w / 2, at.row.y + at.row.h / 2});
  }
  CHECK(wide.page().rfind("demo.", 0) == 0);
}

TEST_CASE("nothing out of sight is pressed, an update before the press or not (D383, D405)") {
  PageView view = loaded("demo", "demo.keepers");
  Json many = kKeepers;
  for (int i = 0; i < 60; ++i) {
    Json row = kKeepers["rows"][0];
    row["id"] = "more" + std::to_string(i);
    many["rows"].push_back(row);
  }
  view.set_topic("lantern.keepers", many);
  laid_out(view);
  REQUIRE(move_to(view, "row:lantern.keepers/k1/dismiss"));
  laid_out(view);
  view.pointer(Pointer{Pointer::Kind::wheel, 900, 600, -12});
  laid_out(view);
  many["rows"][0]["post"] = "Elsewhere";
  view.set_topic("lantern.keepers", many);
  press(view, Key::activate);  // it only brings the row back in sight
  CHECK(press(view, Key::activate).kind == Action::Kind::none);  // asked for now
  CHECK(press(view, Key::activate).kind == Action::Kind::command);
}

TEST_CASE("a row's document is let go of when it is no longer shown, and never while it is (D405)") {
  const auto keyed = [](Json& pages) {
    for (Json& page : pages["pages"]) {
      if (page.contains("sections")) {
        for (Json& section : page["sections"]) {
          for (Json& block : section["blocks"]) {
            if (block.contains("row_detail")) {
              block["row_detail"]["key"] = "call";
            }
          }
        }
      }
    }
  };
  PageView view = loaded_changed("demo", "demo.log", keyed);
  Json signals = Json::parse(kSignals);
  signals["rows"][0]["call"] = "c1";
  signals["rows"][1]["call"] = "c2";
  signals["rows"][2]["call"] = "c3";
  view.set_topic("lantern.signals", signals);
  laid_out(view);
  // Closed and opened again before the host looks: the watch never changed, so nothing is sent again.
  REQUIRE(move_to(view, "drawer:lantern.signals/c1"));
  press(view, Key::activate);
  view.set_topic("lantern.signal/c1", Json::parse(kSignal));
  CHECK(shows(laid_out(view), "NAME YOURSELF."));
  press(view, Key::activate);
  press(view, Key::activate);
  CHECK(shows(laid_out(view), "NAME YOURSELF."));
  // Closed by Esc, or by leaving the page: its next opening waits for the newest.
  press(view, Key::back);
  laid_out(view);
  press(view, Key::activate);
  CHECK_FALSE(shows(laid_out(view), "NAME YOURSELF."));
  view.set_topic("lantern.signal/c1", Json::parse(kSignal));
  CHECK(shows(laid_out(view), "NAME YOURSELF."));
  REQUIRE(view.open("demo.keepers"));
  laid_out(view);
  REQUIRE(view.open("demo.log"));
  laid_out(view);
  REQUIRE(move_to(view, "drawer:lantern.signals/c1"));
  press(view, Key::activate);
  CHECK(has(view.component_topics(), "lantern.signal/c1"));
  CHECK_FALSE(shows(laid_out(view), "NAME YOURSELF."));
}

TEST_CASE("a document's word wider than its line breaks, and a link in a row's document is its words (D405)") {
  PageView view = loaded("demo", "demo.log");
  view.set_topic("lantern.signals", Json::parse(kSignals));
  laid_out(view);
  REQUIRE(move_to(view, "drawer:lantern.signals/s2"));
  press(view, Key::activate);
  const std::string address = "https://lamps.invalid/" + std::string(200, 'a') + "\u00e9" + std::string(200, 'b');
  view.set_topic("lantern.signal/s2", Json{{"title", "Long"}, {"blocks", Json::array({
      Json{{"paragraph", "Sent from " + address + " at dusk"}}, Json{{"column", true}},
      Json{{"paragraph", "THE SECOND COLUMN"}}})}});
  DisplayList list;
  view.layout(Viewport{}, test::fonts(), list);
  const Item* second = item_with(list, "THE SECOND COLUMN");
  REQUIRE(second != nullptr);
  std::string joined;
  bool dusk = false;
  for (const Item& item : list.items) {
    if (item.shape != Shape::text) {
      continue;
    }
    const std::string words(words_of(list, item));
    if (words.find("aaaa") != std::string::npos || words.find("bbbb") != std::string::npos) {
      joined += words;
      CHECK(item.rect.right() <= second->rect.x);
    }
    dusk = dusk || words.find("at dusk") != std::string::npos;
  }
  CHECK(joined.find(address) != std::string::npos);  // all of it, no character cut in two
  CHECK(dusk);
}

TEST_CASE("a page's actions above a master list: ↑ from the first row reaches them, ↓ comes back (D461)") {
  const auto held = [](PageView& view, Key key) { return view.input(Input{key, false, true, true}); };
  const auto with_actions = [](bool bar) {
    return [bar](Json& pages) {
      Json& page = page_of(pages, "demo.lamps");
      page["actions"] = Json::parse(R"([{"id": "trim", "label": "Trim the wick", "command": "lantern.trim", "tone": "secondary"},
        {"id": "clear", "label": "Clear the log", "command": "lantern.clear_log", "tone": "destructive",
         "confirm": "The log's lines are removed. The journal is kept."}])");
      if (!bar) {
        page["master"].erase("filter_bar");
      }
    };
  };
  // With no filter bar between: the last action, then the first; a page opens on its chosen row all the same.
  PageView view = loaded_changed("demo", "demo.lamps", with_actions(false));
  view.set_topic("lantern.lamps", kLamps);
  view.set_topic("lantern.lamp/harbour-mouth", kHarbour);
  REQUIRE(view.focused() == "item:lantern.lamps/harbour-mouth");
  press(view, Key::down);
  press(view, Key::up);
  CHECK(view.focused() == "item:lantern.lamps/harbour-mouth");
  held(view, Key::up);  // a held key stops at the list's first row
  CHECK(view.focused() == "item:lantern.lamps/harbour-mouth");
  press(view, Key::up);
  CHECK(view.focused() == "action:clear");
  CHECK(view.chosen() == "harbour-mouth");
  press(view, Key::up);
  CHECK(view.focused() == "action:trim");
  press(view, Key::up);  // nothing above it on the page
  CHECK(view.focused() == "action:trim");
  CHECK(press(view, Key::activate).command.name == "lantern.trim");
  press(view, Key::down);
  held(view, Key::down);  // nor does a held key run on into the list
  CHECK(view.focused() == "action:clear");
  press(view, Key::down);
  CHECK(view.focused() == "item:lantern.lamps/harbour-mouth");
  // ← and Esc go back to the chosen row, as from the detail.
  press(view, Key::down);
  press(view, Key::up);
  press(view, Key::up);
  REQUIRE(view.focused() == "action:clear");
  press(view, Key::left);
  CHECK(view.focused() == "item:lantern.lamps/harbour-mouth");
  // With the list's filter bar between, through it.
  PageView barred = loaded_changed("demo", "demo.lamps", with_actions(true));
  barred.set_topic("lantern.lamps", kLamps);
  for (int i = 0; i < 12 && barred.focused() != "action:clear"; ++i) {
    press(barred, Key::up);
  }
  CHECK(barred.focused() == "action:clear");
}

TEST_CASE("a master list under headings: its rows together, the choice moving over them as over any list (1.34, D409)") {
  PageView view = loaded("demo", "demo.handbook");
  Json guides = Json::object({{"columns", kGuides["columns"]}, {"rows", Json::array()}});
  for (int i = 0; i < 40; ++i) {  // the parts taken in turn, so that the headings bring them together
    guides["rows"].push_back({{"id", "g" + std::to_string(i)}, {"title", "Guide " + std::to_string(i)},
                              {"headings", "Something"}, {"part", i % 2 == 0 ? "Every evening" : "Bad weather"},
                              {"about", Json::array({i % 4 == 0 ? "Flame" : "Glass", "Stores"})}});
  }
  guides["rows"][39]["part"] = "";  // in no part: first, and no heading over it
  view.set_topic("lantern.guides", guides);
  DisplayList list;
  const auto lay = [&] { view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list); };
  lay();
  const auto shown = [&](std::string_view words) {
    const Item* item = item_with(list, words);
    return item != nullptr ? item->rect.y : -1.0f;
  };
  CHECK(shown("Guide 39") > 0);
  CHECK(shown("Guide 39") < shown("Every evening"));
  CHECK(shown("Every evening") < shown("Guide 0"));
  CHECK(shown("Guide 0") < shown("Guide 2"));
  CHECK(item_with(list, "Guide 1") == nullptr);  // its part begins after twenty rows, out of the list's sight
  // Down the whole list: every row once, in the order they stand, each in sight as it is chosen, its heading with the
  // first of a part.
  REQUIRE(move_to(view, "item:lantern.guides/g39"));
  std::vector<std::string> order;
  for (int i = 0; i < 60; ++i) {
    lay();
    const std::string at = view.focused();
    REQUIRE(at.rfind("item:lantern.guides/g", 0) == 0);
    if (!order.empty() && order.back() == at) {
      break;
    }
    order.push_back(at);
    const PageView::Bounds row = view.bounds_of(at);
    REQUIRE(row.row.h > 40);  // whole in the list's frame
    if (at == "item:lantern.guides/g1") {
      CHECK(shown("Bad weather") > 0);
      CHECK(shown("Bad weather") < row.row.y);
      CHECK(shown("Bad weather") > row.row.y - 40);
    }
    press(view, Key::down);
  }
  REQUIRE(order.size() == 40);
  CHECK(order[1] == "item:lantern.guides/g0");
  CHECK(order[2] == "item:lantern.guides/g2");
  CHECK(order[21] == "item:lantern.guides/g1");
  CHECK(order[39] == "item:lantern.guides/g37");
  CHECK(view.chosen() == "g37");
  // Its filter offers each value of the lists once, and keeps the rows that hold the one chosen.
  for (int i = 0; i < 60 && view.focused() != "filter:master:lantern.guides/f0"; ++i) {
    press(view, Key::up);
  }
  REQUIRE(view.focused() == "filter:master:lantern.guides/f0");
  press(view, Key::right);  // All, then Flame
  lay();
  CHECK(item_with(list, "Flame") != nullptr);
  CHECK(item_with(list, "Bad weather") == nullptr);  // no row of it holds a flame, so its heading goes with them
  CHECK(item_with(list, "Guide 0") != nullptr);
  CHECK(item_with(list, "Guide 2") == nullptr);
  CHECK(item_with(list, "Guide 4") != nullptr);
}

TEST_CASE("a filter's long value stands under its label, wrapped within the bar, what follows below it (D414)") {
  const std::string words = "Everything that burns behind glass, from the harbour wall to the far lights and home again";
  PageView view = loaded("demo", "demo.handbook");
  Json guides = kGuides;
  guides["rows"][0]["about"] = Json::array({words});
  view.set_topic("lantern.guides", guides);
  DisplayList list;
  const auto lay = [&] { view.layout(Viewport{1280, 800, 1.0f}, test::fonts(), list); };
  lay();
  const std::string filter = "filter:master:lantern.guides/f0";
  const Rect all = view.bounds_of(filter).row;
  const float card = view.bounds_of("item:lantern.guides/" + guides["rows"][0]["id"].get<std::string>()).row.right();
  REQUIRE(up_to(view, filter));
  press(view, Key::right);
  lay();
  const Rect chosen = view.bounds_of(filter).row;
  CHECK(chosen.right() <= card);
  CHECK(chosen.y > all.y);       // under its label
  CHECK(chosen.h > all.h + 10);  // in more lines than one
  CHECK(view.bounds_of("filter:master:lantern.guides/search").row.y >= chosen.bottom());
  CHECK(item_with(list, words) == nullptr);  // no line of it runs past the bar
}

TEST_CASE("a list's groups: no order from a row that opens nothing, and none on a list its own key or paged (D409, D413)") {
  PageView view = loaded("demo", "demo.handbook");
  view.set_topic("lantern.guides", Json{{"columns", kGuides["columns"]},
      {"rows", Json::array({Json{{"title", "No key"}, {"part", "Bad weather"}},
                            Json{{"id", "a"}, {"title", "Guide A"}, {"part", "Every evening"}},
                            Json{{"id", "b"}, {"title", "Guide B"}, {"part", "Bad weather"}}})}});
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  REQUIRE(item_with(list, "Every evening") != nullptr);
  REQUIRE(item_with(list, "Bad weather") != nullptr);
  CHECK(item_with(list, "Every evening")->rect.y < item_with(list, "Bad weather")->rect.y);
  CHECK(item_with(list, "No key") == nullptr);
  const auto& s = test::space("demo");
  const std::pair<const char*, const char*> refused[] = {
      {"demo.handbook", "id"},        // its rows' key: a heading over every row
      {"demo.lightings", "place"}};  // read a page at a time (D254): its rows would move as more came
  for (const auto& [id, group] : refused) {
    CAPTURE(std::string(id));
    Json pages = Json::parse(s.pages);
    page_of(pages, id)["master"]["group"] = group;
    PageView bad;
    std::string why;
    CHECK_FALSE(bad.load(test::decoded<grace::protocol::SpacePages>(pages.dump()),
                         test::decoded<grace::protocol::SettingsDescription>(s.settings), why));
    CHECK_MESSAGE(why.find("its master list's group") != std::string::npos, why);
  }
}

TEST_CASE("a document's link to a row of another page's list opens it there; to no such page, its words (1.34, D409)") {
  const auto guide = [](const char* page) {
    return Json{{"title", "Lighting the lamp"}, {"blocks", Json::array({Json{{"paragraph", Json::array({
        Json{{"text", "Ask at "}}, Json{{"text", "the old crane"}, {"doc", "old-crane"}, {"page", page}}})}}})}};
  };
  const Json lamps = Json::parse(R"({"columns": [{"id": "name", "label": "Lamp"}, {"id": "place", "label": "Where"}],
    "rows": [{"id": "harbour-mouth", "name": "Harbour mouth", "place": "West", "along_m": 1},
             {"id": "old-crane", "name": "Old crane", "place": "East", "along_m": 2}]})");
  PageView view = loaded("demo", "demo.handbook");
  view.set_topic("lantern.guides", kGuides);
  view.set_topic("lantern.guide/lighting", guide("demo.lamps"));
  laid_out(view);
  press(view, Key::right);
  REQUIRE(move_to(view, "link:lantern.guide/lighting/0"));
  const Action went = press(view, Key::activate);
  CHECK(went.kind == Action::Kind::opened_page);
  CHECK(view.page() == "demo.lamps");
  CHECK(view.chosen().empty());  // its list has not come
  view.set_topic("lantern.lamps", lamps);
  CHECK(view.chosen() == "old-crane");
  // The list there already, and a search left on that would hide the row: every row shows again.
  REQUIRE(view.open("demo.lamps"));
  REQUIRE((view.focused() == "item:lantern.lamps/harbour-mouth" || up_to(view, "item:lantern.lamps/harbour-mouth")));
  CHECK(view.chosen() == "harbour-mouth");
  REQUIRE(view.open("demo.handbook"));
  laid_out(view);
  press(view, Key::right);
  REQUIRE(move_to(view, "link:lantern.guide/lighting/0"));
  press(view, Key::activate);
  CHECK(view.chosen() == "old-crane");
  // A filter left on there, whose list has come or has not: let go of either way, and each row takes focus again (D413).
  for (const bool come : {true, false}) {
    CAPTURE(come);
    PageView left = loaded_changed("demo", "demo.lamps", [](Json& pages) {
      page_of(pages, "demo.lamps")["master"]["filter_bar"]["filters"] =
          Json::array({Json{{"column", "place"}, {"label", "Where"}}});
    });
    left.set_topic("lantern.lamps", lamps);
    laid_out(left);
    REQUIRE(up_to(left, "filter:master:lantern.lamps/f0"));
    press(left, Key::right);  // West alone: the old crane is out of the list
    CHECK_FALSE(move_to(left, "item:lantern.lamps/old-crane"));
    if (!come) {
      left.set_topic("lantern.lamps", Json::object({{"columns", lamps["columns"]}, {"rows", Json::array()}}));
    }
    REQUIRE(left.open("demo.handbook"));
    left.set_topic("lantern.guides", kGuides);
    left.set_topic("lantern.guide/lighting", guide("demo.lamps"));
    laid_out(left);
    press(left, Key::right);
    REQUIRE(move_to(left, "link:lantern.guide/lighting/0"));
    press(left, Key::activate);
    if (!come) {
      left.set_topic("lantern.lamps", lamps);
    }
    CHECK(left.chosen() == "old-crane");
    laid_out(left);
    CHECK(left.bounds_of("item:lantern.lamps/old-crane").row.w > 0);
    CHECK(left.bounds_of("item:lantern.lamps/harbour-mouth").row.w > 0);
  }
  // A page the space has not, or one with no list: plain words, and nothing to focus.
  for (const char* page : {"demo.nowhere", "demo.keepers"}) {
    CAPTURE(page);
    PageView plain = loaded("demo", "demo.handbook");
    plain.set_topic("lantern.guides", kGuides);
    plain.set_topic("lantern.guide/lighting", guide(page));
    CHECK(laid_out(plain).find("the old crane") != std::string::npos);
    press(plain, Key::right);
    CHECK_FALSE(move_to(plain, "link:lantern.guide/lighting/0"));
  }
}

TEST_CASE("the top's end names the menu's own key as the player set it, and none to a pad (D406)") {
  PageView view = loaded("demo", "demo.log");
  CHECK(shows(laid_out(view), "F5  Close"));
  view.set_close_key("Insert");
  std::string dump = laid_out(view);
  CHECK(shows(dump, "Insert  Close"));
  CHECK_FALSE(shows(dump, "F5  Close"));
  view.set_pad_mode(true);
  CHECK_FALSE(shows(laid_out(view), "Insert  Close"));
}

TEST_CASE("a rail with a long category open fits a small display, its last entry whole (D406)") {
  for (const auto& [w, h, s] : {std::tuple{1280.0f, 800.0f, 1.35f}, {1280.0f, 720.0f, 1.35f}, {1920.0f, 1080.0f, 1.0f}}) {
    for (const bool pad : {false, true}) {
      PageView view = loaded_changed("demo", "demo.log", [](Json& pages) {
        const Json* log = nullptr;
        for (const Json& page : pages["pages"]) {
          log = page["id"] == "demo.log" ? &page : log;
        }
        Json copy = *log;
        for (int i = 0; i < 6; ++i) {
          copy["id"] = "demo.more" + std::to_string(i);
          copy["title"] = "More " + std::to_string(i);
          pages["pages"].push_back(copy);
          pages["categories"].back()["pages"].push_back(copy["id"]);
        }
      });
      view.set_pad_mode(pad);
      DisplayList list;
      view.layout(Viewport{w, h, s}, test::fonts(), list);
      for (const PageView::Element& e : view.structure()) {
        if (e.name.rfind("rail:", 0) == 0) {
          const PageView::Bounds at = view.bounds_of(e.name);
          CAPTURE(e.name);
          CAPTURE(h);
          CAPTURE(pad);
          CHECK(at.row.h >= std::floor(28 * s));
          CHECK(at.row.bottom() <= h);
        }
      }
    }
  }
}

TEST_CASE("each edit has its own number, and its field's box once laid out (D275: Steam's keyboard follows it)") {
  PageView view = loaded("graceui", "graceui.menu");
  CHECK_FALSE(view.editing());
  const std::uint64_t first = view.edit_serial();
  press(view, Key::search);
  REQUIRE(view.editing());
  CHECK(view.edit_serial() == first + 1);
  CHECK(view.edit_box().w == 0);  // not laid out yet
  DisplayList list;
  view.layout(Viewport{}, test::fonts(), list);
  CHECK(view.edit_box().w > 0);
  CHECK(view.edit_box().h > 0);
  view.edit(PageView::EditInput{PageView::EditKey::escape});
  CHECK_FALSE(view.editing());
  view.layout(Viewport{}, test::fonts(), list);
  CHECK(view.edit_box().w == 0);
  press(view, Key::search);  // the same field again: another edit
  CHECK(view.edit_serial() == first + 2);
}

TEST_CASE("a category's line icon on the rail in game, its name after it; without icons, the rail as it was (D277)") {
  const auto rail_of = [](PageView& view, float& lanterns_x, std::size_t& segments, std::size_t& gold) {
    DisplayList list;
    view.layout(Viewport{}, test::fonts(), list);
    segments = 0;
    gold = 0;
    lanterns_x = -1;
    for (const Item& item : list.items) {
      if (item.shape == Shape::segment && item.rect.x < 240) {  // the rail's: a page's marks are strokes too (D399)
        ++segments;
        gold += item.colour == grace::tokens::Colour::gold_hi ? 1 : 0;
      }
      if (item.shape == Shape::text &&
          std::string_view(list.text).substr(item.text_first, item.text_size) == "Lanterns") {
        lanterns_x = item.rect.x;
      }
    }
  };
  PageView with = loaded("demo", "demo.overview");
  float x_with = 0;
  std::size_t segments = 0, gold = 0;
  rail_of(with, x_with, segments, gold);
  CHECK(segments > 10);  // the lamp's and the book's strokes, the book's open: the lamp's in gold, the open page's
  CHECK(gold > 0);
  PageView without = loaded_changed("demo", "demo.overview", [](Json& pages) {
    for (Json& category : pages["categories"]) {
      category.erase("icon");
    }
  });
  float x_without = 0;
  rail_of(without, x_without, segments, gold);
  CHECK(segments == 0);
  REQUIRE(x_with > 0);
  REQUIRE(x_without > 0);
  CHECK(x_with - x_without == doctest::Approx(30).epsilon(0.01));  // the icon's place, at scale 1
  // GraceUI's own link at the foot of a space without icons: its rail stays as it was, no icon drawn (the browser's
  // tree of that space has none either).
  RailContext context;
  RailLink grace{"GraceUI", "graceui", "graceui.menu", true, true};
  grace.icon = grace::protocol::Icon::grace;
  context.foot.push_back(grace);
  without.set_rail(context);
  float x_linked = 0;
  rail_of(without, x_linked, segments, gold);
  CHECK(segments == 0);
  CHECK(x_linked == doctest::Approx(x_without));
  // With icons of its own, the link shows its icon too.
  with.set_rail(context);
  std::size_t with_segments = 0;
  rail_of(with, x_with, with_segments, gold);
  CHECK(with_segments > segments);
}

TEST_CASE("a header or row action's confirmation that waits (D274): inert until then, at most 3 s, any other key lets it go") {
  // The log's Clear asks 60 s, past the limit: it waits 3 s (the lint refuses it in the author's build).
  PageView log = loaded_changed("demo", "demo.log", [](Json& pages) {
    page_of(pages, "demo.log")["actions"][0]["confirm_after_ms"] = 60000;
  });
  log.tick(10000);
  REQUIRE(up_to(log, "action:clear"));
  CHECK(press(log, Key::activate).kind == Action::Kind::none);  // asks
  CHECK(log.timed());
  CHECK_FALSE(log.tick(12999));
  CHECK(press(log, Key::activate).kind == Action::Kind::none);  // too soon: nothing, and still asking
  CHECK(log.tick(13000));
  const Action cleared = press(log, Key::activate);
  REQUIRE(cleared.kind == Action::Kind::command);
  CHECK(cleared.command.name == "lantern.clear_log");
  // A row's Dismiss asks 2 s; a move away lets it go, and the next ask waits again from its own press.
  PageView keepers = loaded_changed("demo", "demo.keepers", [](Json& pages) {
    for (Json& section : page_of(pages, "demo.keepers")["sections"]) {
      for (Json& block : section["blocks"]) {
        if (block.contains("row_actions")) {
          block["row_actions"][0]["confirm_after_ms"] = 2000;
        }
      }
    }
  });
  keepers.set_topic("lantern.keepers", kKeepers);
  keepers.tick(1000);
  for (int i = 0; i < 12 && keepers.focused() != "row:lantern.keepers/k1/dismiss"; ++i) {
    press(keepers, Key::down);
  }
  REQUIRE(keepers.focused() == "row:lantern.keepers/k1/dismiss");
  CHECK(press(keepers, Key::activate).kind == Action::Kind::none);
  keepers.tick(2500);
  CHECK(press(keepers, Key::activate).kind == Action::Kind::none);  // 1.5 s: too soon
  press(keepers, Key::down);  // away: the confirmation goes
  press(keepers, Key::up);
  REQUIRE(keepers.focused() == "row:lantern.keepers/k1/dismiss");
  keepers.tick(3500);  // 2.5 s after the first ask, but this is a new one
  CHECK(press(keepers, Key::activate).kind == Action::Kind::none);  // asks again
  keepers.tick(4500);
  CHECK(press(keepers, Key::activate).kind == Action::Kind::none);  // 1 s into the new ask
  keepers.tick(5500);
  const Action dismissed = press(keepers, Key::activate);
  REQUIRE(dismissed.kind == Action::Kind::command);
  CHECK(dismissed.command.args == Json::object({{"id", "k1"}, {"confirm", true}}));
  // Moving on lets a waiting confirmation go, and an unconfirmed action is pressed at once.
  for (int i = 0; i < 20 && keepers.focused() != "row:lantern.keepers/k2/dismiss"; ++i) {
    press(keepers, Key::down);
  }
  REQUIRE(keepers.focused() == "row:lantern.keepers/k2/dismiss");
  CHECK(press(keepers, Key::activate).kind == Action::Kind::none);  // k2 asks: waiting
  for (int i = 0; i < 20 && keepers.focused() != "section-action:oil/order"; ++i) {
    press(keepers, Key::down);
  }
  REQUIRE(keepers.focused() == "section-action:oil/order");
  CHECK(press(keepers, Key::activate).command.name == "oil.order");
}

TEST_CASE("a filter's own choices on a bar its view filters: in their order and words, by value; an unlisted value "
          "under All alone (D262)") {
  PageView view = loaded_changed("demo", "demo.log", [](Json& pages) {
    Json& bar = page_of(pages, "demo.log")["sections"][0]["blocks"][0]["filter_bar"];
    bar["filters"][0]["choices"] = Json::parse(R"([{"value": "warning", "label": "Warnings"},
                                                   {"value": "info", "label": "Notes"}])");
  });
  view.set_topic("lantern.log", Json::parse(R"({"rows": [
    {"seq": 1, "time": "19:02", "line": "The lantern was lit.", "level": "info"},
    {"seq": 2, "time": "19:16", "line": "The glass cracked.", "level": "error"},
    {"seq": 3, "time": "19:40", "line": "The flame guttered in a draught.", "level": "warning"}]})"));
  REQUIRE(move_to(view, "filter:lantern.log/f0"));
  std::string dump = laid_out(view);
  CHECK(shows(dump, "The glass cracked."));  // All: every row, the unlisted level's too
  press(view, Key::right);                   // the first of its own choices, in its words
  dump = laid_out(view);
  CHECK(shows(dump, "Warnings"));
  CHECK(shows(dump, "The flame guttered in a draught."));
  CHECK_FALSE(shows(dump, "The lantern was lit."));
  CHECK_FALSE(shows(dump, "The glass cracked."));
  press(view, Key::right);
  dump = laid_out(view);
  CHECK(shows(dump, "Notes"));
  CHECK(shows(dump, "The lantern was lit."));
  CHECK_FALSE(shows(dump, "The glass cracked."));
  press(view, Key::right);  // no third choice: "error" is not offered, though a row holds it
  dump = laid_out(view);
  CHECK(shows(dump, "Notes"));
  CHECK_FALSE(shows(dump, "error"));
  // A state topic's choices stay for rows read a page at a time: refused at load anywhere else.
  const auto& s = test::space("demo");
  Json pages = Json::parse(s.pages);
  page_of(pages, "demo.log")["sections"][0]["blocks"][0]["filter_bar"]["filters"][0]["choices_from"] =
      Json{{"topic", "lantern.status"}, {"field", "levels"}};
  PageView refused;
  std::string why;
  CHECK_FALSE(refused.load(test::decoded<grace::protocol::SpacePages>(pages.dump()),
                           test::decoded<grace::protocol::SettingsDescription>(s.settings), why));
  CHECK(why.find("a state topic's nowhere else") != std::string::npos);
}

TEST_CASE("a cell's tag (protocol 1.27, D360): a chip after its words, cut to 24 characters, silent without it") {
  const auto keepers = [](const char* third) {
    return Json::parse(std::string(R"({"columns": [{"id": "name", "label": "Keeper", "tag": "standing"},
      {"id": "post", "label": "Post", "tag": "since"},
      {"id": "notes", "label": "Notes", "drawer": true, "tag": "mood"}],
      "rows": [{"id": "k1", "name": "Orla Venn", "standing": "Head keeper", "post": "North light", "since": 1990,
                "notes": "Keeps the north light.", "mood": "Steady"},
               {"id": "k2", "name": "Tamsin Reed", "standing": "An apprentice of the harbour wall, still",
                "post": "Harbour wall"},
               {"id": "k3", "name": "Ada Marsh", "post": "Store room")") + third + "}]}");
  };
  PageView view = loaded("demo", "demo.keepers");
  view.set_topic("lantern.keepers", keepers(R"(, "standing": "")"));
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  // The first column's tag after its words, on its line, in the eyebrow's face.
  const Item* name = item_with(list, "Orla Venn");
  const Item* chip = item_with(list, "Head keeper");
  REQUIRE(name != nullptr);
  REQUIRE(chip != nullptr);
  CHECK(chip->rect.x > name->rect.x + 40);
  CHECK(std::abs((chip->rect.y + chip->rect.h / 2) - (name->rect.y + name->rect.h / 2)) < 8);
  CHECK(chip->colour == grace::tokens::Colour::ink_mute);
  // A slotted cell's tag after its words, a number's as its words; a long one cut to 24 characters, the last an
  // ellipsis.
  const Item* post = item_with(list, "North light");
  const Item* since = item_with(list, "1990");
  REQUIRE(post != nullptr);
  REQUIRE(since != nullptr);
  CHECK(since->rect.x > post->rect.x);
  CHECK(item_with(list, "An apprentice of the ha…") != nullptr);
  CHECK(item_with(list, "An apprentice of the harbour wall, still") == nullptr);
  // An empty member draws what no member draws: nothing (invariant 2).
  DisplayList without;
  PageView bare = loaded("demo", "demo.keepers");
  bare.set_topic("lantern.keepers", keepers(""));
  bare.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), without);
  CHECK(without.items.size() == list.items.size());
  // In the drawer, the tag after the value's last line.
  REQUIRE(move_to(view, "drawer:lantern.keepers/k1"));
  press(view, Key::activate);
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  const Item* value = item_with(list, "Keeps the north light.");
  const Item* mood = item_with(list, "Steady");
  REQUIRE(value != nullptr);
  REQUIRE(mood != nullptr);
  CHECK(mood->rect.x > value->rect.x + 40);
  CHECK(std::abs((mood->rect.y + mood->rect.h / 2) - (value->rect.y + value->rect.h / 2)) < 8);
  // A first column too narrow for its words and the chip keeps both, the chip on a line of its own below the words
  // (D380; on a narrow window, its other columns moved into the drawer, D327).
  PageView narrow = loaded("demo", "demo.keepers");
  narrow.set_topic("lantern.keepers", keepers(""));
  narrow.layout(Viewport{480, 720, 1.0f}, test::fonts(), list);
  const Item* own = item_with(list, "Orla Venn");
  const Item* below = item_with(list, "Head keeper");
  REQUIRE(own != nullptr);
  REQUIRE(below != nullptr);
  CHECK(own->text_width == 0);
  CHECK(below->rect.y > own->rect.y + own->rect.h / 2);
  CHECK(item_with(list, "1990") == nullptr);
}

TEST_CASE("a row whose drawer columns are all empty has no mark and no focus stop; its columns still line up (D262)") {
  PageView view = loaded("demo", "demo.keepers");
  view.set_topic("lantern.keepers", Json::parse(R"({"columns": [{"id": "name", "label": "Keeper"},
    {"id": "post", "label": "Post"}, {"id": "notes", "label": "Notes", "drawer": true}],
    "rows": [{"id": "k1", "name": "Orla Venn", "post": "North light", "notes": "Keeps the north light."},
             {"id": "k2", "name": "Tamsin Reed", "post": "Harbour wall", "notes": ""},
             {"id": "k3", "name": "Ada Marsh", "post": "Quay"}]})"));
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  const std::size_t marks = count_shape(list, Shape::segment);
  view.set_topic("lantern.keepers", Json::parse(R"({"columns": [{"id": "name", "label": "Keeper"},
    {"id": "post", "label": "Post"}, {"id": "notes", "label": "Notes", "drawer": true}],
    "rows": [{"id": "k1", "name": "Orla Venn", "post": "North light", "notes": ""},
             {"id": "k2", "name": "Tamsin Reed", "post": "Harbour wall", "notes": ""},
             {"id": "k3", "name": "Ada Marsh", "post": "Quay"}]})"));
  DisplayList none;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), none);
  CHECK(count_shape(none, Shape::segment) + 2 == marks);  // k1's mark alone, a chevron, where it had notes
  view.set_topic("lantern.keepers", Json::parse(R"({"columns": [{"id": "name", "label": "Keeper"},
    {"id": "post", "label": "Post"}, {"id": "notes", "label": "Notes", "drawer": true}],
    "rows": [{"id": "k1", "name": "Orla Venn", "post": "North light", "notes": "Keeps the north light."},
             {"id": "k2", "name": "Tamsin Reed", "post": "Harbour wall", "notes": ""},
             {"id": "k3", "name": "Ada Marsh", "post": "Quay"}]})"));
  REQUIRE(move_to(view, "drawer:lantern.keepers/k1"));
  CHECK_FALSE(move_to(view, "drawer:lantern.keepers/k2"));  // nor below it
  CHECK_FALSE(move_to(view, "drawer:lantern.keepers/k3"));
  const Item* orla = item_with(list, "Orla Venn");
  const Item* tamsin = item_with(list, "Tamsin Reed");
  REQUIRE(orla != nullptr);
  REQUIRE(tamsin != nullptr);
  CHECK(orla->rect.x == tamsin->rect.x);  // the mark's room kept on every row
}

TEST_CASE("a stream's filter bar is drawn before its rows come, and a page's first focus is its body's first control, "
          "not a header action (D262)") {
  PageView log = loaded("demo", "demo.log");
  CHECK(log.focused() == "filter:lantern.log/f0");  // no rows yet: its bar is there all the same
  CHECK(shows(laid_out(log), "Level"));
  REQUIRE(up_to(log, "action:clear"));  // the header's action, above the body
  PageView overview = loaded("demo", "demo.overview");
  CHECK(overview.focused().rfind("action:", 0) != 0);
  // A page with no control in its body yet starts on its first section's label, not its header's action, and stays
  // there when the controls come (D256): a stray Enter folds the section at most.
  PageView waiting = loaded_changed("demo", "demo.log", [](Json& pages) {
    for (Json& section : page_of(pages, "demo.log")["sections"]) {
      for (Json& block : section["blocks"]) {
        block.erase("filter_bar");  // the log's, and the history's, which shows before its first page (D333)
      }
    }
  });
  CHECK(waiting.focused().rfind("section:", 0) == 0);
  const std::string label = waiting.focused();
  waiting.set_topic("lantern.log", Json::parse(R"({"rows": [{"seq": 1, "time": "19:02", "line": "Lit.", "level": "info"}]})"));
  CHECK(waiting.focused() == label);
  // A page with no stop above Related but its header's actions (no section, no tab) focuses the first.
  PageView bare = loaded_changed("demo", "demo.log", [](Json& pages) { page_of(pages, "demo.log").erase("sections"); });
  CHECK(bare.focused() == "action:clear");
}

TEST_CASE("an in-game table's slots sized by need: a narrow column what it needs, a wide one the rest, uncut where "
          "the room allows (D262); too long, wrapped in its row, and past six lines cut with an ellipsis (D380)") {
  PageView view = loaded("demo", "demo.keepers");
  const std::string address = "The north light, at the end of the long harbour wall, past the old customs house";
  view.set_topic("lantern.keepers", Json{{"columns", Json::parse(R"([{"id": "name", "label": "Keeper"},
    {"id": "days", "label": "Days", "numeric": true}, {"id": "level", "label": "Rank"}, {"id": "where", "label": "Post"}])")},
                                        {"rows", Json::array({{{"name", "Ada Marsh"}, {"days", "3"}, {"level", "B"},
                                                               {"where", address}}})}});
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  const Item* days = item_with(list, "Days");
  const Item* rank = item_with(list, "Rank");
  const Item* post = item_with(list, "Post");
  REQUIRE(days != nullptr);
  REQUIRE(rank != nullptr);
  REQUIRE(post != nullptr);
  // The structure dump keeps a text item's whole words; its glyphs say whether it was cut (spaces have none).
  const auto glyphs_of = [](std::string_view w) {
    return static_cast<std::uint32_t>(std::count_if(w.begin(), w.end(), [](char ch) { return ch != ' '; }));
  };
  const Item* whole = item_with(list, address);
  REQUIRE(whole != nullptr);
  CHECK(whole->glyph_count == glyphs_of(address));  // whole: the narrow columns left it their room
  CHECK(rank->rect.x > days->rect.x);
  CHECK(post->rect.x - rank->rect.x < 120.0f);  // Rank's slot is its label's width and a gap, no more
  // At a narrow menu the same address no longer fits: its lines, one below the other in its slot, hold all of it, and
  // the row under them starts below the last.
  const auto lines_in = [&](float x) {
    std::vector<const Item*> out;
    for (const Item& item : list.items) {
      if (item.shape == Shape::text && item.colour == grace::tokens::Colour::ink_body && std::abs(item.rect.x - x) < 1) {
        out.push_back(&item);
      }
    }
    return out;
  };
  const auto two_rows = [&](const std::string& where) {
    view.set_topic("lantern.keepers",
                   Json{{"columns", Json::parse(R"([{"id": "name", "label": "Keeper"}, {"id": "days", "label": "Days",
                       "numeric": true}, {"id": "level", "label": "Rank"}, {"id": "where", "label": "Post"}])")},
                        {"rows", Json::array({{{"name", "Ada Marsh"}, {"days", "3"}, {"level", "B"}, {"where", where}},
                                              {{"name", "Orla Venn"}, {"days", "4"}, {"level", "C"}, {"where", "Quay"}}})}});
    view.layout(Viewport{1280, 720, 1.5f}, test::fonts(), list);
  };
  two_rows(address);
  const Item* quay = item_with(list, "Quay");
  REQUIRE(quay != nullptr);
  std::vector<const Item*> lines = lines_in(quay->rect.x);
  REQUIRE(lines.size() > 2);
  REQUIRE(lines.back() == quay);
  std::string joined;
  for (std::size_t i = 0; i + 1 < lines.size(); ++i) {
    joined += (i == 0 ? "" : " ") + list.text.substr(lines[i]->text_first, lines[i]->text_size);
    CHECK(lines[i]->text_width == 0);
    CHECK(lines[i + 1]->rect.y >= lines[i]->rect.y + lines[i]->rect.h - 1);
  }
  CHECK(joined == address);
  // Far too long for any row: six lines, the last cut, an ellipsis its last glyph.
  std::string far;
  for (int i = 0; i < 20; ++i) {
    far += (i == 0 ? "" : ", ") + address;
  }
  two_rows(far);
  quay = item_with(list, "Quay");
  REQUIRE(quay != nullptr);
  lines = lines_in(quay->rect.x);
  REQUIRE(lines.size() == 7);
  CHECK(lines[4]->text_width == 0);
  CHECK(lines[5]->text_width > lines[5]->rect.w);
}

TEST_CASE("a run of words that fits is drawn whole: the blank a wrapped line ends with takes no room, nor half a pixel "
          "of its caller's rounding (D380)") {
  const Fonts fonts = test::fonts();
  const auto role = grace::tokens::TypeRole::ui_sm;
  const auto drawn = [&](std::string_view words, float room) {
    DisplayList list;
    place_text(list, fonts, role, 1.0f, words, 0, 0, room, grace::tokens::Colour::ink_body, 255, 0);
    REQUIRE(list.items.size() == 1);
    return list.items[0];
  };
  const float w = measure(fonts, role, 1.0f, "the lamp at the");
  CHECK(drawn("the lamp at the ", w).text_width == 0);
  CHECK(drawn("the lamp at the ", w).glyph_count == 12);
  CHECK(drawn("the lamp at the", w - 0.4f).text_width == 0);
  const Item cut = drawn("the lamp at the", w - 1);
  CHECK(cut.text_width == doctest::Approx(w));
  CHECK(cut.glyph_count < 12);
}

TEST_CASE("two characters that would run into each other stand apart, and fi and fl are the font's joined letters "
          "(D493)") {
  using grace::tokens::TypeRole;
  Fonts fonts = test::fonts();
  std::vector<Glyph> glyphs = test::glyphs();
  Glyph joined;  // fl, as wide as one and a half of the others
  joined.code_point = 0xFB02;
  joined.advance = 12;
  joined.x1 = 11;
  joined.y1 = 15;
  glyphs.insert(glyphs.end() - 1, joined);
  const std::vector<Pair> pairs = {{'f', '!', 3, 0}, {'f', 'l', 4, 0xFB02}, {'f', 0x2026, 2, 0}, {0xFB02, '!', 1, 0}};
  const std::vector<std::uint32_t> at = index_pairs(glyphs, pairs);
  REQUIRE(at.size() == glyphs.size() + 1);
  Face face = *fonts.face(TypeRole::ui_sm);
  face.glyphs = glyphs;
  face.pairs = pairs;
  face.pairs_at = at;
  for (auto& slot : fonts.by_role) {
    slot = &face;
  }
  const auto type = [](TypeRole role) { return grace::tokens::kTypes[static_cast<std::size_t>(role)]; };
  const TypeRole plain = TypeRole::prose;
  REQUIRE(type(plain).tracking == 0);
  const float scale = 16 / type(plain).size;  // a factor of 1 from the bake
  const auto wide = [&](std::string_view words) { return measure(fonts, plain, scale, words); };
  CHECK(wide("of") == doctest::Approx(16));
  CHECK(wide("of!") == doctest::Approx(27));
  CHECK(wide("of !") == doctest::Approx(32));
  CHECK(wide("!f") == doctest::Approx(16));
  CHECK(wide("fla") == doctest::Approx(20));   // one glyph and an a
  CHECK(wide("fl!") == doctest::Approx(21));   // the joined one's own room
  CHECK(wide("ffl") == doctest::Approx(20));
  CHECK(wide("f\xE2\x98\x83!") == doctest::Approx(24));  // a character the face lacks stands between
  const auto drawn = [&](std::string_view words, float room, TypeRole role, float s) {
    DisplayList list;
    place_text(list, fonts, role, s, words, 0, 0, room, grace::tokens::Colour::ink_body, 255, 0);
    std::vector<float> left;
    for (const auto& glyph : list.glyphs) {
      left.push_back(glyph.x0);
    }
    return left;
  };
  const std::vector<float> whole = drawn("of!", 100, plain, scale);
  REQUIRE(whole.size() == 3);
  CHECK(whole[2] == doctest::Approx(16 + 3 + 1));  // the pen, the room and the glyph's own bearing
  CHECK(drawn("ofla", 100, plain, scale).size() == 3);
  // Cut short after the f, the ellipsis stands off it too.
  const std::vector<float> cut = drawn("offered", 34, plain, scale);
  REQUIRE(cut.size() == 4);
  CHECK(cut[3] == doctest::Approx(24 + 2 + 1));
  // Text with tracking joins none, and counts what the tracking gives already.
  const TypeRole tracked = TypeRole::display_lg;
  const float t = type(tracked).tracking * 16;
  REQUIRE(t > 0);
  REQUIRE(t < 3);
  const float own = 16 / type(tracked).size;
  const std::vector<float> spread = drawn("fl!f!", 1000, tracked, own);
  REQUIRE(spread.size() == 5);
  CHECK(measure(fonts, tracked, own, "of!") ==
        doctest::Approx(24 + 2 * t + (type(tracked).upper ? 0 : 3 - t)));
}

TEST_CASE("a choice whose labels need more than an equal part each: a wider part, then a second row, each pressed where "
          "it is drawn (D380)") {
  const auto& demo = test::space("demo");
  const auto laid = [&](const std::vector<std::string>& labels, PageView& view, DisplayList& list, int width = 1920) {
    Json settings = Json::parse(demo.settings);
    std::vector<std::string> values;
    for (Json& s : settings["settings"]) {
      if (s["key"] == "lantern.colour") {
        REQUIRE(s["choices"].size() >= labels.size());
        for (std::size_t i = 0; i < labels.size(); ++i) {
          s["choices"][i]["label"] = labels[i];
          values.push_back(s["choices"][i]["value"].get<std::string>());
        }
        while (s["choices"].size() > labels.size()) {
          s["choices"].erase(s["choices"].size() - 1);
        }
        s["default"] = values[0];
      }
    }
    std::string why;
    REQUIRE_MESSAGE(view.load(test::decoded<grace::protocol::SpacePages>(std::string(demo.pages)),
                              test::decoded<grace::protocol::SettingsDescription>(settings.dump()), why),
                    why);
    REQUIRE(view.open("demo.behaviour"));
    view.layout(Viewport{static_cast<float>(width), 1080, 1.0f}, test::fonts(), list);
    return values;
  };
  const auto at = [&](const DisplayList& list, const char* words) {
    const Item* item = item_with(list, words);
    REQUIRE(item != nullptr);
    CHECK(item->text_width == 0);
    return item->rect;
  };
  PageView even;
  DisplayList list;
  laid({"Gold", "Red", "Blue"}, even, list);
  const float one_row = at(list, "Gold").y;
  CHECK(at(list, "Blue").y == one_row);
  PageView wide;
  laid({"A warm gold flame", "Red", "Blue"}, wide, list);
  CHECK(at(list, "Blue").y == at(list, "A warm gold flame").y);
  // More than the settings' own column holds: the control takes the room its words need, all on one row (D421).
  PageView wider;
  laid({"A warm gold flame", "A deep red flame, unsteady", "Blue"}, wider, list);
  CHECK(at(list, "Blue").y == at(list, "A warm gold flame").y);
  PageView rows;
  const char* gold = "A warm gold flame, as tall as the keeper's own hand is long";
  const std::vector<std::string> values =
      laid({gold, "A deep red flame, unsteady, as before a storm out of the west", "Blue"}, rows, list, 1000);
  const Rect first = at(list, gold);
  const Rect last = at(list, "Blue");
  CHECK(last.y > first.y + first.h);
  Pointer press_at;
  press_at.kind = Pointer::Kind::press;
  press_at.x = last.x + last.w / 2;
  press_at.y = last.y + last.h / 2;
  const Action chosen = rows.pointer(press_at);
  REQUIRE(chosen.kind == Action::Kind::command);
  CHECK(chosen.command.args["value"] == values[2]);
}

TEST_CASE("a report preview's Copy and Save in game: greyed until the space shares a text; Copy puts it on the "
          "clipboard, Save sends its command, the answer under it (D263)") {
  PageView view = loaded("demo", "demo.log");
  Json report = kReport;
  view.set_topic("lantern.report", report);
  CHECK(shows(laid_out(view), "Copy"));  // drawn, greyed: nothing to share yet
  CHECK(shows(laid_out(view), "Save"));
  CHECK_FALSE(move_to(view, "share:lantern.report/copy"));
  // Blocked: the space's words under the greyed buttons.
  report["share"] = Json{{"blocked", "Remove the path in What happened before sharing."}};
  view.set_topic("lantern.report", report);
  CHECK(shows(laid_out(view), "Remove the path in What happened before sharing."));
  CHECK_FALSE(move_to(view, "share:lantern.report/copy"));
  // A file name GraceUI does not take: the share is dropped.
  report["share"] = Json{{"text", "Lamp report\n"}, {"file", "../lamp.txt"}};
  view.set_topic("lantern.report", report);
  CHECK_FALSE(move_to(view, "share:lantern.report/copy"));
  // Shared: Copy puts the text on the clipboard on this press alone, and says Copied for two seconds.
  const std::string text = "Lamp report\n\nSummary\nLamp: North light\n";
  report["share"] = Json{{"text", text}, {"file", "lamp-report-2026-11-25.txt"}};
  view.set_topic("lantern.report", report);
  REQUIRE(view.open("demo.log"));  // focus at the page's top again, after the walks above
  for (const std::int64_t now : {9'000, 9'300, 10'000}) {  // what nobody published is waited for before (D437)
    view.tick(now);
    laid_out(view);
  }
  std::string copied;
  CHECK_FALSE(view.take_clipboard(copied));
  REQUIRE(move_to(view, "share:lantern.report/copy"));
  laid_out(view);
  CHECK(view.footer().find("Enter  Copy") != std::string::npos);
  CHECK(press(view, Key::activate).kind == Action::Kind::none);  // nothing sent to the space
  REQUIRE(view.take_clipboard(copied));
  CHECK(copied == text);
  CHECK(view.timed());
  CHECK(shows(laid_out(view), "Copied"));
  CHECK_FALSE(view.tick(11'000));
  CHECK(view.tick(12'000));  // its two seconds over
  CHECK_FALSE(view.timed());
  CHECK_FALSE(shows(laid_out(view), "Copied"));
  // Save: its command, with {}; Saving… until the answer; then the space's words.
  press(view, Key::down);
  REQUIRE(view.focused() == "share:lantern.report/save");
  const Action save = press(view, Key::activate);
  REQUIRE(save.kind == Action::Kind::command);
  CHECK(save.command.name == "report.save");
  CHECK(save.command.args == Json::object());
  CHECK(shows(laid_out(view), "Saving…"));
  CHECK(press(view, Key::activate).kind == Action::Kind::none);  // not again while it is awaited
  view.accepted("lantern.report/save", "Saved as EldenNet\\Reports\\lamp-report-2026-11-25.txt.");
  std::string dump = laid_out(view);
  CHECK(shows(dump, "Saved as EldenNet\\Reports\\lamp-report-2026-11-25.txt."));
  CHECK_FALSE(shows(dump, "Saving…"));
  // Refused: its words under it, focus back on it.
  press(view, Key::up);
  REQUIRE(press(view, Key::down).kind == Action::Kind::none);
  REQUIRE(press(view, Key::activate).kind == Action::Kind::command);
  press(view, Key::up);
  view.refused("lantern.report/save", "The reports folder is full.");
  CHECK(view.focused() == "share:lantern.report/save");
  dump = laid_out(view);
  CHECK(shows(dump, "The reports folder is full."));
  CHECK_FALSE(shows(dump, "Saved as EldenNet\\Reports\\lamp-report-2026-11-25.txt."));
  view.set_topic("lantern.report", report);  // the space publishes the report again: the refusal stays
  CHECK(shows(laid_out(view), "The reports folder is full."));
  REQUIRE(press(view, Key::activate).kind == Action::Kind::command);  // until Save is pressed again
  CHECK_FALSE(shows(laid_out(view), "The reports folder is full."));
}

TEST_CASE("pages take the room they need in game (D419, D420, D423): short facts in two columns, no column without a word, "
          "links side by side, no strip of one tab, and a sentence there is not takes its section with it") {
  const auto& demo = test::space("demo");
  Json pages = Json::parse(demo.pages);
  Json& tabs = page_of(pages, "demo.lamps")["tabs"];
  tabs.erase(tabs.begin() + 1, tabs.end());
  tabs[0]["sections"].push_back(Json{{"id", "now"}, {"title", "Now"}, {"blocks", Json::array({Json{
      {"kind", "component"}, {"component", "computed_sentence"}, {"topic", "lantern.lamp"}, {"props", {{"field", "now"}}}}})}});
  PageView view;
  std::string why;
  REQUIRE_MESSAGE(view.load(test::decoded<grace::protocol::SpacePages>(pages.dump()),
                            test::decoded<grace::protocol::SettingsDescription>(demo.settings), why), why);
  REQUIRE(view.open("demo.lamps"));
  view.set_topic("lantern.lamps", many_lamps(3));
  Json lamp = kHarbour;
  lamp["facts"]["items"] = Json::array();
  for (int i = 0; i < 6; ++i) {
    lamp["facts"]["items"].push_back(Json{{"label", "Fact " + std::to_string(i)}, {"value", "Value " + std::to_string(i)}});
  }
  view.set_topic("lantern.lamp/lamp-0", lamp);
  DisplayList list;
  const auto lay = [&](float width) { view.layout(Viewport{width, 1080, 1.0f}, test::fonts(), list); };
  const auto at = [&](const char* words) {
    const Item* item = item_with(list, words);
    REQUIRE_MESSAGE(item != nullptr, words);
    return item->rect;
  };
  lay(2560);
  CHECK(at("Fact 1").y == at("Fact 0").y);  // read across
  CHECK(at("Fact 1").x > at("Value 0").x);
  CHECK(at("Fact 2").y > at("Fact 0").y);
  CHECK(at("Fact 2").x == at("Fact 0").x);
  lay(1280);
  CHECK(at("Fact 1").y > at("Fact 0").y);  // no room for two
  lamp["facts"]["items"][3]["value"] = "Longer words than two columns have the room for, whole";
  view.set_topic("lantern.lamp/lamp-0", lamp);
  lay(2560);
  CHECK(at("Fact 1").y > at("Fact 0").y);
  // One tab alone is no choice: no strip, no stop.
  const auto has_stop = [&](std::string_view prefix) {
    const auto all = view.structure();
    return std::any_of(all.begin(), all.end(), [&](const PageView::Element& e) { return e.name.rfind(prefix, 0) == 0; });
  };
  CHECK_FALSE(has_stop("tab:"));
  // The sentence it has none of: its section is not there, until there is one.
  CHECK_FALSE(has_stop("section:now"));
  CHECK(item_with(list, "Now") == nullptr);
  lamp["now"] = Json{{"sentence", "It is being trimmed."}};
  view.set_topic("lantern.lamp/lamp-0", lamp);
  lay(2560);
  CHECK(has_stop("section:now"));
  CHECK(item_with(list, "It is being trimmed.") != nullptr);
  lamp["now"] = Json{{"sentence", ""}};
  view.set_topic("lantern.lamp/lamp-0", lamp);
  lay(2560);
  CHECK_FALSE(has_stop("section:now"));
  // A table's column no row has a word for; one word brings it back.
  REQUIRE(view.open("demo.keepers"));
  Json keepers = kKeepers;
  const auto labels = [&] {  // the form's field and the filter are called so too
    return std::count_if(list.items.begin(), list.items.end(),
                         [&](const Item& item) { return item.shape == Shape::text && words_of(list, item) == "Post"; });
  };
  for (Json& row : keepers["rows"]) {
    row["post"] = "";
  }
  view.set_topic("lantern.keepers", keepers);
  lay(1920);
  const auto without = labels();
  keepers["rows"][0]["post"] = "Harbour wall";
  view.set_topic("lantern.keepers", keepers);
  lay(1920);
  CHECK(labels() == without + 1);
  CHECK(item_with(list, "Harbour wall") != nullptr);
}

TEST_CASE("a flow's step in game is read from its top down (D422): no section folds, a section's button after its words, "
          "no link out of it but on the last step") {
  PageView view = loaded("demo", "demo.setup");
  Json setup = Json{{"step", "trim"}, {"done", Json::array()}, {"start", false}};
  view.set_topic("lantern.setup", setup);
  view.set_topic("lantern.status", Json{{"tiles", Json::array({Json{{"label", "Flame"}, {"value", "Tall"}}})}});
  const auto names = [&] {
    std::vector<std::string> out;
    for (const PageView::Element& e : view.structure()) {
      if (e.name.rfind("rail:", 0) != 0 && e.name.rfind("top:", 0) != 0 && e.name != "search") {
        out.push_back(e.name);
      }
    }
    return out;
  };
  CHECK(names() == std::vector<std::string>{"section-action:trim/trim", "flow:back", "flow:skip", "flow:next"});
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  const Rect button = view.bounds_of("section-action:trim/trim").row;
  const Item* tile = item_with(list, "Tall");
  REQUIRE(tile != nullptr);
  CHECK(button.y > tile->rect.bottom());
  CHECK(button.bottom() < view.bounds_of("flow:next").row.y);
  setup["step"] = "flame";
  view.set_topic("lantern.setup", setup);
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  for (const Item& item : list.items) {
    CHECK((item.shape != Shape::text || words_of(list, item).rfind("Lives in", 0) != 0));
  }
  REQUIRE(move_to(view, "shortcut:lantern.colour"));
  CHECK(press(view, Key::activate).kind == Action::Kind::none);  // its home would lead out of the flow
  CHECK(view.page() == "demo.setup");
  setup["step"] = "ready";
  view.set_topic("lantern.setup", setup);
  const std::vector<std::string> last = names();
  CHECK(std::find(last.begin(), last.end(), "related:demo.overview") != last.end());
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  REQUIRE(move_to(view, "related:demo.overview"));
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  const Rect one = view.bounds_of("related:demo.overview").row;
  const Rect two = view.bounds_of("related:demo.behaviour").row;
  CHECK(one.y == two.y);
  CHECK(two.x > one.right());
}

TEST_CASE("an editor's buttons stay at the page's top while its fields are read past, and take a press there (D424)") {
  PageView view = notes_view();
  Json note{{"target", "harbour-mouth"}, {"rev", 2}, {"fields", Json::array()}};
  note["state"] = Json{{"word", "Saved"}, {"tone", "moss"}};
  Json field = Json::parse(R"({"kind": "choice", "nullable": true, "value": null, "reference": "On",
      "reference_label": "As shipped", "choices": [{"value": "on", "label": "On"}, {"value": "off", "label": "Off"}]})");
  for (int i = 0; i < 40; ++i) {
    field["id"] = "f" + std::to_string(i);
    field["label"] = "Field " + std::to_string(i);
    note["fields"].push_back(field);
  }
  view.set_topic("lantern.note/harbour-mouth", note);
  DisplayList list;
  const auto lay = [&] { view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list); };
  lay();
  const auto stop = [&](const std::string& rest) { return "editor:your_notes/0/" + rest; };
  REQUIRE(move_to(view, stop("f/f0")));
  lay();
  // Its choice on its label's line, the shipped one in the choice itself.
  const PageView::Bounds first = view.bounds_of(stop("f/f0"));
  CHECK(first.control.x > first.row.x + first.row.w / 2);
  CHECK(item_with(list, "As shipped: On") != nullptr);
  CHECK(item_with(list, "Not set here") == nullptr);
  const float at_rest = view.bounds_of(stop("save")).row.y;
  for (int i = 0; i < 30; ++i) {
    press(view, Key::down);
    lay();
    const PageView::Bounds field = view.bounds_of(view.focused());
    const PageView::Bounds save = view.bounds_of(stop("save"));
    REQUIRE(save.row.h > 0);
    CHECK(field.row.h > 0);
    CHECK((save.row.y >= at_rest || field.row.y >= save.row.bottom()));  // never under it
  }
  REQUIRE(view.scroll() > 600);
  const Rect save = view.bounds_of(stop("save")).row;
  CHECK(save.y < at_rest);
  const float read = view.scroll();
  view.pointer(Pointer{Pointer::Kind::press, save.x + 5, save.y + 5});
  view.pointer(Pointer{Pointer::Kind::release, save.x + 5, save.y + 5});
  CHECK(view.focused() == stop("save"));
  lay();
  CHECK(view.scroll() == read);  // in sight where it is: the page does not go back to it
}

TEST_CASE("a locked choice says why under its name, beside its control, and clear of the next row (D452)") {
  PageView view = notes_view();
  Json note{{"target", "harbour-mouth"}, {"rev", 2}, {"fields", Json::array()}};
  Json field = Json::parse(R"({"kind": "choice", "nullable": true, "value": null, "reference": "Off",
      "reference_label": "As shipped", "choices": [{"value": "on", "label": "On"}, {"value": "off", "label": "Off"}]})");
  for (const char* id : {"bell", "horn", "lamp"}) {
    field["id"] = id;
    field["label"] = std::string("Rings the ") + id;
    if (id == std::string_view("lamp")) {
      field["value"] = "on";  // set, so that its reference is said beside it
    }
    field["locked"] = std::string("the ") + id + " waits for spring.";
    note["fields"].push_back(field);
  }
  view.set_topic("lantern.note/harbour-mouth", note);
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  const auto control = [&](const char* id) { return view.bounds_of(std::string("editor:your_notes/0/f/") + id).control; };
  for (const char* id : {"bell", "horn", "lamp"}) {
    const Item* name = item_with(list, std::string("Rings the ") + id);
    const Item* why = item_with(list, std::string("Locked: the ") + id + " waits for spring.");
    REQUIRE(name != nullptr);
    REQUIRE(why != nullptr);
    CHECK(why->rect.y - name->rect.y < 32);  // the next line, with no hole between them
    CHECK(control(id).y < why->rect.bottom());
    CHECK(control(id).bottom() > why->rect.y);  // the control beside the two, not above
    CHECK(control(id).x > why->rect.right());
  }
  const Item* horn = item_with(list, "Rings the horn");
  const Item* bell = item_with(list, "Locked: the bell waits for spring.");
  for (const Item& item : list.items) {  // the rule between the two rows stands clear of both
    if (item.rect.h <= 2 && item.rect.w > 600 && item.rect.y > bell->rect.y && item.rect.y < horn->rect.y) {
      CHECK(item.rect.y - bell->rect.bottom() >= 6);
    }
  }
  const Item* said = item_with(list, "As shipped: Off");
  REQUIRE(said != nullptr);
}

TEST_CASE("an editor's bar under a press (D424): a choice's words change nothing, a question moves no button, Save over a "
          "field being typed in, and what comes back is read in the bar") {
  PageView view = notes_view();
  Json note{{"target", "harbour-mouth"}, {"rev", 2}, {"fields", Json::array()}};
  note["state"] = Json{{"word", "Saved"}, {"tone", "moss"}, {"line", "Everybody who passes the lamp reads it"}};
  const Json choice = Json::parse(R"({"kind": "choice", "nullable": true, "value": null, "reference": "On",
      "reference_label": "As shipped", "choices": [{"value": "on", "label": "On"}, {"value": "off", "label": "Off"}]})");
  for (int i = 0; i < 30; ++i) {
    Json field = i % 5 == 4 ? Json{{"kind", "prose"}, {"value", std::string(900, 'w') + " and more"}} : choice;
    field["id"] = "f" + std::to_string(i);
    field["label"] = "Field " + std::to_string(i);
    note["fields"].push_back(field);
  }
  view.set_topic("lantern.note/harbour-mouth", note);
  DisplayList list;
  float width = 1920;
  const auto lay = [&] { view.layout(Viewport{width, 1080, 1.25f}, test::fonts(), list); };
  const auto stop = [&](const std::string& rest) { return "editor:your_notes/0/" + rest; };
  const auto click = [&](const Rect& r) {
    view.pointer(Pointer{Pointer::Kind::press, r.x + 6, r.y + r.h / 2});
    const Action a = view.pointer(Pointer{Pointer::Kind::release, r.x + 6, r.y + r.h / 2});
    lay();
    return a;
  };
  lay();
  // A press on its words takes the focus there and changes nothing; one on its well does.
  click(view.bounds_of(stop("f/f0")).row);
  CHECK(view.focused() == stop("f/f0"));
  CHECK_FALSE(note_state(view).dirty());
  click(view.bounds_of(stop("f/f0")).control);
  CHECK(note_state(view).dirty());
  // Reset all asks: whatever the room, nothing under it moves, and the second press finds it where it was.
  for (const float w : {1100.0f, 1280.0f, 1366.0f, 1600.0f, 1920.0f, 2560.0f}) {
    CAPTURE(w);
    width = w;
    lay();
    const Rect reset = view.bounds_of(stop("reset")).row;
    const Rect field = view.bounds_of(stop("f/f1")).row;
    const Rect at{reset.right() - 20, reset.y, 12, reset.h};
    click(at);
    lay();
    CHECK(item_with(list, "Press again to confirm") != nullptr);
    const Rect asks = view.bounds_of(stop("reset")).row;
    CHECK(asks.y == reset.y);
    CHECK((asks.x <= at.x && at.x < asks.right()));
    CHECK(view.bounds_of(stop("f/f1")).row.y == field.y);
    click(view.bounds_of(stop("f/f1")).row);  // let go of
    CHECK(item_with(list, "Press again to confirm") == nullptr);
  }
  width = 1920;
  lay();
  // A long field typed in under the bar: a press on Save is Save's.
  REQUIRE(move_to(view, stop("f/f14")));
  lay();
  press(view, Key::activate);
  lay();
  REQUIRE(view.editing());
  for (int i = 0; i < 40 && view.edit_box().y > view.bounds_of(stop("save")).row.y; ++i) {
    view.pointer(Pointer{Pointer::Kind::wheel, 1200, 700, -1});
    lay();
  }
  const Rect save = view.bounds_of(stop("save")).row;
  CHECK(view.edit_box().y >= save.bottom());
  CHECK(view.pointer(Pointer{Pointer::Kind::press, save.x + 6, save.y + 6}).kind == Action::Kind::command);
  CHECK(view.focused() == stop("save"));
  lay();
  // What the space answers is read where Save was pressed, a conflict's Reload with it.
  const float read = view.scroll();
  REQUIRE(read > 400);
  grace::protocol::Result no;
  no.error = grace::protocol::ErrorCode::not_now;
  no.detail = "The lamp's file is in use.";
  view.editor_answer(stop("save"), no);
  lay();
  const Item* words = item_with(list, "The lamp's file is in use.");
  REQUIRE(words != nullptr);
  CHECK((words->rect.y > save.y && words->rect.bottom() < 400));
  REQUIRE(press(view, Key::activate).kind == Action::Kind::command);
  no.error = grace::protocol::ErrorCode::conflict;
  no.detail = "Changed in the other view.";
  view.editor_answer(stop("save"), no);
  lay();
  const Item* changed = item_with(list, "Changed in the other view.");
  REQUIRE(changed != nullptr);
  CHECK((changed->rect.y >= 0 && changed->rect.bottom() < 400));
  const Rect reload = view.bounds_of(stop("reload")).row;
  CHECK((reload.h > 0 && reload.bottom() <= view.bounds_of(stop("save")).row.y));
}

TEST_CASE("what stands beside what (protocol 1.35): a number on its switch's row, sections in two columns, a conversation "
          "with each speaker named once (D425 to D427)") {
  PageView view = loaded("demo", "demo.watch");
  view.set_topic("lantern.watch", demo_topic("lantern.watch"));
  view.set_topic("lantern.talk", demo_topic("lantern.talk"));
  DisplayList list;
  const auto lay = [&](float w, float s = 1) { view.layout(Viewport{w, 1080, s}, test::fonts(), list); };
  const auto row = [&](const std::string& name) { return view.bounds_of(name).row; };
  const auto said = [&](std::string_view words) {
    return std::count_if(list.items.begin(), list.items.end(), [&](const Item& item) {
      return item.shape == Shape::text && words_of(list, item) == words;
    });
  };
  lay(1920);
  const Rect bell = row("setting:lantern.hour_bell");
  const Rect gap = row("setting:lantern.hour_gap_s");
  CHECK((gap.y == bell.y && gap.x >= bell.right()));
  CHECK(row("setting:lantern.fog_gap_s").x == gap.x);  // each half where every other's is
  CHECK(row("setting:lantern.wakes_watch").w > bell.w + gap.w);  // one alone has the whole row
  CHECK(said("Every") == 2);
  CHECK(item_with(list, "Between two hour bells") == nullptr);
  const auto quiet = [&] {  // the fog's words and value, quiet while its switch is off
    const Item* value = item_with(list, "30 s");
    return value != nullptr && value->colour == grace::tokens::Colour::ink_mute;
  };
  CHECK(quiet());
  view.set_values(Json{{"lantern.fog_bell", true}});
  lay(1920);
  CHECK_FALSE(quiet());
  // The keys go from a switch to its number, and to the next switch; a press on the number's track sets it.
  REQUIRE(move_to(view, "setting:lantern.hour_bell"));
  press(view, Key::down);
  CHECK(view.focused() == "setting:lantern.hour_gap_s");
  const Action more = press(view, Key::right);
  CHECK(more.command.args == Json::parse(R"({"key": "lantern.hour_gap_s", "value": 4200.0})"));
  lay(1920);
  const auto help = std::find_if(list.items.begin(), list.items.end(), [&](const Item& item) {
    return item.shape == Shape::text && words_of(list, item).rfind("How long the bell is quiet before", 0) == 0;
  });
  REQUIRE(help != list.items.end());  // under its own half
  CHECK((help->rect.x == gap.x && help->rect.right() <= gap.right() + 1));
  CHECK(row("setting:lantern.hour_bell").y == bell.y);
  CHECK(row("setting:lantern.fog_bell").y >= row("setting:lantern.hour_gap_s").bottom());
  press(view, Key::down);
  CHECK(view.focused() == "setting:lantern.fog_bell");
  // Two rows where there is no room, the number under its whole name.
  lay(780);
  CHECK(row("setting:lantern.hour_gap_s").y > row("setting:lantern.hour_bell").y);
  CHECK(item_with(list, "Between two fog bells") != nullptr);
  CHECK(said("Every") == 0);

  // The two sides: the wall over the tide at the left, what was said at the right, and the sizes under both.
  lay(1920);
  const Rect wall = row("section:roster");
  const Rect tide = row("section:tide");
  const Rect talk = row("section:talk");
  CHECK((talk.y == wall.y && talk.x > wall.right()));
  CHECK((tide.x == wall.x && tide.y > wall.y));
  CHECK(row("section:sizes").y > std::max(item_with(list, "Second bell.")->rect.bottom(), tide.bottom()));
  CHECK(row("section:sizes").w > wall.w);
  // A name once a turn, a time once while it stands; the player's own on a ground; a note between.
  CHECK(said("Orla Venn") == 3);  // in the watch's table, and two turns
  CHECK(said("You") == 1);
  CHECK(said("21:04") == 1);
  CHECK(item_with(list, "The fog came in.")->colour == grace::tokens::Colour::ink_mute);
  CHECK(item_with(list, "You")->colour == grace::tokens::Colour::gold_hi);
  CHECK(item_with(list, "Keep the shutter open to the west.")->rect.y > item_with(list, "21:04")->rect.y);
  lay(900);
  CHECK(row("section:talk").y > row("section:tide").y);
  CHECK(row("section:talk").x == row("section:tide").x);
  // A side with nothing to draw gives the other the whole width.
  auto pages = test::decoded<grace::protocol::SpacePages>(test::space("demo").pages);
  for (grace::protocol::Page& page : pages.pages) {
    if (page.id == "demo.watch") {
      const auto talk = std::find_if(page.sections->begin(), page.sections->end(),
                                     [](const grace::protocol::PageSection& one) { return one.id == "talk"; });
      grace::protocol::PageBlock& block = talk->blocks.front();
      block.component = grace::protocol::Component::computed_sentence;
      block.props.reset();
    }
  }
  std::string why;
  REQUIRE_MESSAGE(view.load(pages, test::decoded<grace::protocol::SettingsDescription>(test::space("demo").settings), why),
                  why);
  REQUIRE(view.open("demo.watch"));
  lay(1920);
  CHECK(row("section:roster").w == row("section:bells").w);
  view.set_topic("lantern.talk", Json{{"sentence", "All quiet."}});
  lay(1920);
  CHECK(row("section:roster").w < row("section:bells").w);
}

// The first words a list cuts short for want of room, or none.
std::string cut_words(const DisplayList& list) {
  for (const Item& item : list.items) {
    if (item.text_width > 0) {
      return std::string(words_of(list, item));
    }
  }
  return {};
}

TEST_CASE("a switch's row is halved only where its name has the room and nothing else is to be said of its number; a long "
          "time leaves a line its words (D425, D427)") {
  auto pages = test::decoded<grace::protocol::SpacePages>(test::space("demo").pages);
  const auto whole = test::decoded<grace::protocol::SettingsDescription>(test::space("demo").settings);
  DisplayList list;
  std::string why;
  const auto drawn = [&](const auto& change, float w, float s) {
    auto settings = whole;
    for (grace::protocol::Setting& one : settings.settings) {
      change(one);
    }
    PageView view;
    REQUIRE_MESSAGE(view.load(pages, settings, why), why);
    REQUIRE(view.open("demo.watch"));
    view.layout(Viewport{w, 1080, s}, test::fonts(), list);
    return view.bounds_of("setting:lantern.hour_gap_s").row.y == view.bounds_of("setting:lantern.hour_bell").row.y;
  };
  const std::string name = "Rings the hour, and the half, and the quarter";
  bool halved = false;
  bool stacked = false;
  for (const float w : {760.0f, 860.0f, 1000.0f, 1100.0f, 1280.0f, 1440.0f, 1920.0f}) {
    for (const float s : {1.0f, 1.25f, 1.35f}) {
      CAPTURE(w);
      CAPTURE(s);
      (drawn([&](grace::protocol::Setting& one) { one.label = one.key == "lantern.hour_bell" ? name : one.label; }, w, s)
           ? halved : stacked) = true;
      REQUIRE(item_with(list, name) != nullptr);
      CHECK(item_with(list, name)->text_width == 0);  // whole
    }
  }
  CHECK((halved && stacked));
  const auto with_words = [&](const std::string& availability) {
    return drawn([&](grace::protocol::Setting& one) {
      one.availability = one.key == "lantern.hour_gap_s" ? availability : one.availability;
    }, 1920, 1);
  };
  CHECK(with_words("live"));
  CHECK(with_words("requires:lantern.hour_bell"));
  CHECK_FALSE(with_words("check:u1"));
  CHECK(item_with(list, "Waits on a game check") != nullptr);
  CHECK_FALSE(with_words("requires:lantern.fog_bell"));
  CHECK_FALSE(with_words("version:0.4"));
  CHECK_FALSE(drawn([](grace::protocol::Setting& one) {
    if (one.key == "lantern.hour_gap_s") {
      one.effect = grace::protocol::SettingEffect::next_launch;
    }
  }, 1920, 1));
  CHECK(item_with(list, "At the next launch") != nullptr);

  PageView view = loaded("demo", "demo.watch");
  Json talk = demo_topic("lantern.talk");
  talk["lines"][0]["when"] = "On the second evening of the great fog, a little after the harbour bell had rung";
  talk["lines"][0]["text"] = "Fog by the second bell, or I never kept a lamp in all my years on this wall.";
  view.set_topic("lantern.talk", talk);
  for (const float w : {900.0f, 1366.0f, 1920.0f}) {
    CAPTURE(w);
    view.layout(Viewport{w, 1080, 1.25f}, test::fonts(), list);
    const auto first = std::find_if(list.items.begin(), list.items.end(), [&](const Item& item) {
      return item.shape == Shape::text && words_of(list, item).rfind("Fog by the second", 0) == 0;
    });
    REQUIRE(first != list.items.end());  // its first words on one line, not one to a line
    const auto when = std::find_if(list.items.begin(), list.items.end(), [&](const Item& item) {
      return item.shape == Shape::text && words_of(list, item).rfind("On the second", 0) == 0;
    });
    REQUIRE(when != list.items.end());
    CHECK(when->rect.x > first->rect.right());
  }
}

TEST_CASE("no words cut for the compact pages' sake: facts in halves, a long time beside its slider, wide segments with a "
          "link, a column of tags (D419, D421)") {
  DisplayList list;
  const auto lay = [&](PageView& view, float w, float h, float s) { view.layout(Viewport{w, h, s}, test::fonts(), list); };
  PageView lamps = loaded("demo", "demo.lamps");
  lamps.set_topic("lantern.lamps", many_lamps(3));
  Json lamp{{"facts", Json{{"items", Json::array()}}}};
  for (int i = 0; i < 5; ++i) {
    lamp["facts"]["items"].push_back(Json{{"label", "WWWW conversations " + std::to_string(i) + "kept"}, {"value", "A few"}});
  }
  lamps.set_topic("lantern.lamp/lamp-0", lamp);
  for (const float w : {1366.0f, 1600.0f, 1920.0f, 2560.0f}) {
    for (const float s : {1.0f, 1.25f, 1.5f}) {
      CAPTURE(w);
      CAPTURE(s);
      lay(lamps, w, 1080, s);
      CHECK(cut_words(list) == "");  // on one line in the half's own room, or on two in one column
    }
  }
  // A setting in seconds to three hours, and one of four long choices.
  auto pages = test::decoded<grace::protocol::SpacePages>(test::space("demo").pages);
  auto settings = test::decoded<grace::protocol::SettingsDescription>(test::space("demo").settings);
  for (grace::protocol::Setting& one : settings.settings) {
    if (one.key == "lantern.gap_s") {
      one.min_ = 10;
      one.max_ = 10790;
      one.step = 10;
      one.unit = "s";
    } else if (one.key == "lantern.colour") {
      one.choices = std::vector<grace::protocol::Choice>{};
      for (const char* label : {"Amber as at dusk", "White as at noon", "Blue as at dawn", "Green as the sea"}) {
        grace::protocol::Choice choice;
        choice.value = label;
        choice.label = label;
        one.choices->push_back(choice);
      }
      one.default_ = "Amber as at dusk";
      one.effect = grace::protocol::SettingEffect::next_launch;
    }
  }
  PageView view;
  std::string why;
  REQUIRE_MESSAGE(view.load(pages, settings, why), why);
  REQUIRE(view.open("demo.behaviour"));
  for (const float w : {1280.0f, 1366.0f, 1920.0f}) {
    CAPTURE(w);
    lay(view, w, 1080, 1.25f);
    CHECK(item_with(list, "At the next launch") != nullptr);
    CHECK(item_with(list, "Flame colour") != nullptr);
    CHECK(cut_words(list) == "");
  }
  press(view, Key::next_tab);
  view.set_values(Json{{"lantern.gap_s", 7190}});
  for (const float w : {1280.0f, 1366.0f, 1920.0f}) {
    CAPTURE(w);
    lay(view, w, 1080, 1.25f);
    const Item* time = item_with(list, "1 h 59 min 50 s");
    REQUIRE(time != nullptr);
    for (const Item& item : list.items) {
      if (item.shape == Shape::circle && item.colour == grace::tokens::Colour::gold_hi && item.rect.y < time->rect.bottom() &&
          item.rect.bottom() > time->rect.y) {
        CHECK(item.rect.right() <= time->rect.x);
      }
    }
  }
  view.set_values(Json{{"lantern.gap_s", 10790}});
  lay(view, 1920, 1080, 1.25f);
  CHECK(item_with(list, "2 h 59 min 50 s") != nullptr);
  REQUIRE(view.open("demo.overview"));
  // A column whose cells are tags alone is a column with words.
  Json keepers = kKeepers;
  for (Json& column : keepers["columns"]) {
    if (column["id"] == "post") {
      column["tag"] = "rank";
    }
  }
  for (Json& row : keepers["rows"]) {
    row["post"] = "";
    row["rank"] = "Warden";
  }
  REQUIRE(view.open("demo.keepers"));
  view.set_topic("lantern.keepers", keepers);
  lay(view, 1920, 1080, 1.25f);
  CHECK(item_with(list, "Warden") != nullptr);
}

TEST_CASE("a long report's Copy and Save stay at the page's foot while it is read, and rest at its end (D417)") {
  PageView view = loaded("demo", "demo.log");
  Json report = kReport;
  std::string lines;
  for (int i = 0; i < 300; ++i) {
    lines += "LINE " + std::to_string(i) + "\n";
  }
  for (Json& part : report["parts"]) {
    if (part.value("optional", false)) {
      part["included"] = true;
      part["fields"] = Json::array({Json{{"label", "Lines"}, {"value", lines}, {"code", true}}});
    }
  }
  report["share"] = Json{{"text", "Lamp report\n"}, {"file", "lamp-report-2026-11-25.txt"}};
  view.set_topic("lantern.report", report);
  DisplayList list;
  const Viewport port{1920, 1080, 1.0f};
  const auto lay = [&] { view.layout(port, test::fonts(), list); };
  const std::string copy = "share:lantern.report/copy";
  const std::string save = "share:lantern.report/save";
  lay();
  // The last of its parts' switches, then Down: Copy, in sight, with nothing of the page turned to reach it.
  REQUIRE(move_to(view, copy));
  press(view, Key::up);
  lay();
  REQUIRE(view.focused().rfind("part:lantern.report/", 0) == 0);
  press(view, Key::down);
  const float from = view.scroll();
  lay();
  REQUIRE(view.focused() == copy);
  CHECK(view.scroll() == from);
  const PageView::Bounds held = view.bounds_of(copy);
  REQUIRE(held.row.h > 0);
  // Read on from Save: the page turns under the bar, which stays where it is, the focus on it.
  press(view, Key::down);
  lay();
  REQUIRE(view.focused() == save);
  CHECK(view.scroll() == from);
  for (int i = 0; i < 4; ++i) {
    press(view, Key::down);
    lay();
    REQUIRE(view.focused() == save);
    CHECK(view.bounds_of(copy).row.y == held.row.y);
  }
  CHECK(view.scroll() > from + 1200);
  // A press there takes at once, and turns nothing.
  const float read = view.scroll();
  press(view, Key::up);
  lay();
  REQUIRE(view.focused() == copy);
  press(view, Key::activate);
  lay();
  std::string copied;
  CHECK(view.take_clipboard(copied));
  CHECK(copied == "Lamp report\n");
  CHECK(view.scroll() == read);
  // So does the pointer's; and no press reaches a part under the bar.
  view.pointer(Pointer{Pointer::Kind::press, held.row.x + 8, held.row.y + 8});
  view.pointer(Pointer{Pointer::Kind::release, held.row.x + 8, held.row.y + 8});
  CHECK(view.take_clipboard(copied));
  // Up from it reads back, to the switch it came from.
  for (int i = 0; i < 12 && view.focused() == copy; ++i) {
    press(view, Key::up);
    lay();
  }
  CHECK(view.focused().rfind("part:lantern.report/", 0) == 0);
  const PageView::Bounds part = view.bounds_of(view.focused());
  CHECK(part.row.h > 0);
  CHECK(part.row.bottom() <= held.row.y);
  // The report's end: the bar under its last line, and gone with it as the page goes on.
  REQUIRE(move_to(view, save));
  bool rested = false;
  bool on = true;
  for (int i = 0; i < 40 && on; ++i) {
    on = view.focused() == save;  // as it leaves it for what comes after the report, its end is in sight
    lay();
    float last = -1;
    for (const Item& item : list.items) {
      if (item.shape == Shape::text && words_of(list, item) == "LINE 299") {
        last = std::max(last, item.rect.bottom());
      }
    }
    const PageView::Bounds at = view.bounds_of(save);
    if (last > 0 && at.row.h > 0 && at.row.y >= last && at.row.y < last + 60) {
      rested = true;
    }
    press(view, Key::down);
  }
  CHECK(rested);
  CHECK(view.focused() != save);
}

TEST_CASE("a report preview's share at registration: Copy, Save or both; Save a sensitive command of the space's; "
          "on a report preview alone (D263)") {
  const auto refused = [](const std::function<void(Json&)>& change) {
    const auto& s = test::space("demo");
    Json pages = Json::parse(s.pages);
    change(pages);
    PageView view;
    std::string why;
    const bool ok = view.load(test::decoded<grace::protocol::SpacePages>(pages.dump()),
                              test::decoded<grace::protocol::SettingsDescription>(s.settings), why);
    return ok ? std::string() : why;
  };
  const auto report = [](Json& pages) -> Json& {
    for (Json& section : page_of(pages, "demo.log")["sections"]) {
      for (Json& block : section["blocks"]) {
        if (block.value("component", "") == "report_preview") {
          return block;
        }
      }
    }
    FAIL("no report preview");
    return pages;
  };
  CHECK(refused([](Json&) {}).empty());
  CHECK(refused([&](Json& p) { report(p)["share"] = Json{{"copy", true}}; }).empty());
  CHECK(refused([&](Json& p) { report(p)["share"] = Json{{"copy", false}}; }).find("(D263)") != std::string::npos);
  CHECK(refused([](Json& p) {
          auto& sensitive = p["sensitive_commands"];
          sensitive.erase(std::remove(sensitive.begin(), sensitive.end(), Json("report.save")), sensitive.end());
        }).find("(D263)") != std::string::npos);
  CHECK(refused([](Json& p) {
          page_of(p, "demo.overview")["sections"][0]["blocks"][0]["share"] = Json{{"copy", true}};
        }).find("(D263)") != std::string::npos);
  // On a family's member, its Save would name no member: refused.
  CHECK(refused([&](Json& p) { report(p)["topic"] = "lantern.lamp"; }).find("(D263)") != std::string::npos);
}

TEST_CASE("a click on a report's Copy copies, as Enter does (D263)") {
  PageView view = loaded("demo", "demo.log");
  Json report = kReport;
  report["share"] = Json{{"text", "Lamp report\n"}, {"file", "lamp-report-2026-11-25.txt"}};
  view.set_topic("lantern.report", report);
  REQUIRE(move_to(view, "share:lantern.report/copy"));
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
  const PageView::Bounds at = view.bounds_of("share:lantern.report/copy");
  REQUIRE(at.row.w > 0);
  const float x = at.row.x + at.row.w / 2;
  const float y = at.row.y + at.row.h / 2;
  view.pointer(Pointer{Pointer::Kind::move, x, y});
  view.pointer(Pointer{Pointer::Kind::press, x, y});
  view.pointer(Pointer{Pointer::Kind::release, x, y});
  std::string copied;
  REQUIRE(view.take_clipboard(copied));
  CHECK(copied == "Lamp report\n");
}

TEST_CASE("this PC alone at registration: a pc_only topic on pc_only pages alone; a setting homed there sensitive "
          "(D264)") {
  const auto refused = [](const std::function<void(Json&, Json&)>& change) {
    const auto& s = test::space("demo");
    Json pages = Json::parse(s.pages);
    Json settings = Json::parse(s.settings);
    change(pages, settings);
    PageView view;
    std::string why;
    const bool ok = view.load(test::decoded<grace::protocol::SpacePages>(pages.dump()),
                              test::decoded<grace::protocol::SettingsDescription>(settings.dump()), why);
    return ok ? std::string() : why;
  };
  CHECK(refused([](Json&, Json&) {}).empty());  // the demo's Workbench and its readings
  CHECK(refused([](Json& p, Json&) { page_of(p, "demo.workbench").erase("pc_only"); }).find("(D264)") !=
        std::string::npos);
  CHECK(refused([](Json& p, Json&) {
          page_of(p, "demo.overview")["sections"][0]["blocks"].push_back(
              Json{{"kind", "component"}, {"component", "key_value_list"}, {"topic", "lantern.readings"}});
        }).find("demo.overview draws a topic on this PC alone") != std::string::npos);
  const auto homed = [](Json& settings, bool sensitive) {
    for (Json& st : settings["settings"]) {
      if (st["key"] == "lantern.brightness") {
        st["home"] = "demo.workbench";
        if (sensitive) {
          st["sensitive"] = true;
        }
      }
    }
  };
  CHECK(refused([&](Json&, Json& s) { homed(s, false); }).find("(D264)") != std::string::npos);
  // Sensitive, but still shown on Behaviour, which a paired device sees: refused too.
  CHECK(refused([&](Json&, Json& s) { homed(s, true); }).find("shows a setting that lives on a pc_only page") !=
        std::string::npos);
}

TEST_CASE("every target the menu draws reaches 32 by 32 px, a link in running text alone excepted (§3.12, D288)") {
  for (const char* id : {"graceui", "demo"}) {
    const auto pages = test::decoded<grace::protocol::SpacePages>(test::space(id).pages);
    for (const grace::protocol::Page& page : pages.pages) {
      if (page.browser_only.value_or(false)) {
        continue;  // in the browser alone (D258), whose own audit checks it (D287)
      }
      const std::size_t tabs = page.tabs ? page.tabs->size() : 1;
      for (std::size_t t = 0; t < tabs; ++t) {
        PageView view = loaded(id, page.id);
        with_fixture_topics(view, id);
        if (page.flow && page.tabs) {
          view.set_topic(page.flow->topic, Json::object({{"step", Json((*page.tabs)[t].id)}}));
        } else {
          for (std::size_t i = 0; i < t; ++i) {
            press(view, Key::next_tab);
          }
        }
        for (const float scale : {1.0f, 1.25f}) {
          DisplayList list;
          view.layout(Viewport{1920, 4320, scale}, test::fonts(), list);  // tall: nothing cut by the page's scroll
          const float least = std::round(32 * scale);
          for (const auto& [name, bounds] : view.all_bounds()) {
            if (name.rfind("link:", 0) == 0) {
              CHECK(bounds.reach.h == bounds.row.h);  // in running text: its own, as the browser's audit allows
              continue;
            }
            CAPTURE(page.id);
            CAPTURE(t);
            CAPTURE(scale);
            CAPTURE(name);
            CHECK(bounds.reach.w >= least);
            CHECK(bounds.reach.h >= least);
          }
        }
      }
    }
  }
}

namespace {

// Tab until an element has the focus: past a list, whose rows ↑ ↓ would choose.
bool tab_to(PageView& view, std::string_view id) {
  for (int i = 0; i < 64 && view.focused() != id; ++i) {
    press(view, Key::next);
  }
  return view.focused() == id;
}

}  // namespace

TEST_CASE("an action that asks for a choice first: a window over the page, a search, OK, the row's id with it (D502, D503)") {
  PageView view = loaded("demo", "demo.lamps");
  view.set_answers(true);
  with_fixture_topics(view, "demo");
  view.tick(10'000);
  // Its choices and the member that says which is in use are asked for with the page, before the window opens.
  const std::vector<std::string> topics = view.component_topics();
  CHECK(std::find(topics.begin(), topics.end(), "lantern.glasses") != topics.end());
  const std::string button = "section-action:burning/glass";
  REQUIRE(tab_to(view, button));
  CHECK(press(view, Key::activate).kind == Action::Kind::none);  // nothing sent: the window asks first
  REQUIRE(view.capture_open());
  CHECK_FALSE(view.awaiting_key());
  std::string drawn = laid_out(view);
  CHECK(shows(drawn, "Change the glass"));
  CHECK(shows(drawn, "In use · for the inner end"));  // red, by the chosen lamp's own member
  CHECK(shows(drawn, "Bull's-eye"));
  CHECK(view.editing());  // fourteen choices: its search takes what is typed at once
  golden("lamps-choosing-1920x1080.txt", drawn);
  // All it has to press, and nothing of the page under it: each 32 px at least, but a row cut by the frame's end, and lit
  // under the pointer.
  view.pointer(Pointer{Pointer::Kind::move, 1, 1, 0});
  const std::string unlit = laid_out(view);
  const auto all = view.all_bounds();
  CHECK(all.size() >= 13);  // ten rows, the search, OK and Cancel
  for (const auto& [name, bounds] : all) {
    CAPTURE(name);
    CHECK(name.rfind("pick", 0) == 0);
    CHECK((bounds.row.h >= 32 || name.rfind("pick:", 0) == 0));
    PageView v = view;
    v.pointer(at(Pointer::Kind::move, bounds.row));
    if (name != "pick-search") {  // it has the keys already, and its caret
      CHECK(laid_out(v) != unlit);
    }
  }

  // The one in use is chosen: OK closes and sends nothing.
  CHECK(view.edit(EditInput{EditKey::enter}).kind == Action::Kind::none);
  CHECK_FALSE(view.capture_open());
  CHECK_FALSE(view.editing());

  laid_out(view);
  // By the mouse: the page under it does nothing; a press on one chooses it, and OK sends it with the lamp's id.
  view.pointer(at(Pointer::Kind::press, view.bounds_of(button).control));
  REQUIRE(view.capture_open());
  laid_out(view);
  CHECK(view.pointer(Pointer{Pointer::Kind::press, 5, 400, 0}).kind == Action::Kind::none);
  CHECK(view.capture_open());
  const std::string rest = laid_out(view);
  view.pointer(at(Pointer::Kind::move, view.bounds_of("pick:clear").row));
  CHECK(laid_out(view) != rest);
  view.pointer(at(Pointer::Kind::press, view.bounds_of("pick:clear").row));
  view.pointer(at(Pointer::Kind::release, view.bounds_of("pick:clear").row));
  laid_out(view);
  Action sent = view.pointer(at(Pointer::Kind::press, view.bounds_of("pick-ok").row));
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.name == "lantern.glass");
  CHECK(sent.command.args == Json::object({{"id", "old-crane"}, {"value", "clear"}}));
  const std::string sender = view.take_sender();
  CHECK_FALSE(sender.empty());
  laid_out(view);
  CHECK(view.pointer(at(Pointer::Kind::press, view.bounds_of("pick-ok").row)).kind == Action::Kind::none);  // once
  view.pointer(at(Pointer::Kind::release, view.bounds_of("pick-ok").row));
  // At work, its OK shows it; refused, the space's words stand in the window, and it waits again.
  view.tick(10'150);
  CHECK_FALSE(shows(laid_out(view), "OK"));
  CHECK(view.capture_answered(false, false, "The clear glass is lent out."));
  view.answered(sender, PageView::Answer::refused);
  drawn = laid_out(view);
  CHECK(shows(drawn, "The clear glass is lent out."));
  const std::size_t words_at = drawn.find("\"The clear glass is lent out.\"");
  CHECK(drawn.substr(drawn.rfind('\n', words_at) + 1, 20).find(" rot ") != std::string::npos);  // as a refusal looks (D528)
  CHECK_FALSE(view.capture_answered(false, false, "Again."));  // nothing waits for an answer now
  CHECK(shows(drawn, "OK"));
  view.tick(12'000);
  // Typed: what it finds, the first of it chosen, so that Enter takes it. The notes are searched too.
  for (const char32_t ch : std::u32string(U"LOW")) {
    view.typed(ch);
  }
  drawn = laid_out(view);
  CHECK(shows(drawn, "Ribbed"));  // "throws the light low"
  CHECK_FALSE(shows(drawn, "Green"));
  sent = view.edit(EditInput{EditKey::enter});
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.args == Json::object({{"id", "old-crane"}, {"value", "ribbed"}}));
  CHECK_FALSE(view.take_sender().empty());
  view.capture_answered(false, true, "Ribbed glass dims the lamp. Use it all the same?");
  CHECK(shows(laid_out(view), "Yes"));
  sent = view.edit(EditInput{EditKey::enter});
  CHECK(sent.command.args == Json::object({{"id", "old-crane"}, {"value", "ribbed"}, {"confirm", true}}));
  view.capture_answered(true, false, "");
  view.answered(view.take_sender(), PageView::Answer::taken);
  CHECK_FALSE(view.capture_open());
  CHECK_FALSE(view.editing());

  // Nothing found: said so, and nothing to take. Escape, and Cancel, close it and send nothing.
  REQUIRE(tab_to(view, button));
  press(view, Key::activate);
  for (const char32_t ch : std::u32string(U"zz")) {
    view.typed(ch);
  }
  CHECK(shows(laid_out(view), "Nothing found"));
  CHECK(view.edit(EditInput{EditKey::enter}).kind == Action::Kind::none);
  CHECK(view.capture_open());
  view.edit(EditInput{EditKey::escape});
  CHECK_FALSE(view.capture_open());
  CHECK_FALSE(view.capture_answered(false, false, "Too late."));  // left by Escape: told where the action is (D528)
  press(view, Key::activate);
  laid_out(view);
  view.pointer(at(Pointer::Kind::press, view.bounds_of("pick-cancel").row));
  CHECK_FALSE(view.capture_open());
}

TEST_CASE("the search finds a space's own things, and opens the page with the thing's row chosen (D508)") {
  PageView view = loaded("demo", "demo.overview");
  view.set_increment("9.0");
  CHECK(shows(laid_out(view), "Search pages, settings and people"));  // the space's own words for the empty search
  const auto type = [&](PageView& v, std::string_view words) {
    press(v, Key::search);
    REQUIRE(v.searching());
    v.edit(EditInput{EditKey::select_all});
    v.edit(EditInput{EditKey::backspace});
    for (const char c : words) {
      v.typed(static_cast<unsigned char>(c));
    }
  };
  // Nothing of it before its topic has come; then found again by itself, as it comes.
  type(view, "ivo");
  CHECK(shows(laid_out(view), "No results"));
  const Json body = demo_topics().at("lantern.finds");
  view.set_finds(body);
  view.search_again();
  std::string drawn = laid_out(view);
  CHECK(shows(drawn, "Ivo Farrow"));
  CHECK_FALSE(shows(drawn, "No results"));
  const Action opened = view.edit(EditInput{EditKey::enter});
  CHECK(opened.kind == Action::Kind::opened_page);
  CHECK(opened.page == "demo.folk");
  CHECK(view.page() == "demo.folk");
  with_fixture_topics(view, "demo");
  laid_out(view);
  const auto chosen = [](PageView& v) { return shows(laid_out(v), "The ferry steps"); };
  CHECK(chosen(view));

  // By its other words, which are never drawn; its note beside it, or its page's name.
  type(view, "toll keeper");
  drawn = laid_out(view);
  CHECK(shows(drawn, "Wren Tolley"));
  CHECK_FALSE(shows(drawn, "The toll keeper"));
  type(view, "harbour mouth");
  drawn = laid_out(view);
  CHECK(shows(drawn, "Harbour mouth"));
  CHECK(shows(drawn, "Lamps"));
  view.edit(EditInput{EditKey::enter});
  CHECK(view.page() == "demo.lamps");

  // The search closed, what it held is forgotten: found again only as the topic comes again.
  view.forget_finds();
  CHECK(view.search("ivo").empty());
  // A thing on a page that is not there is not found, nor one whose page the space has not.
  Json changed = body;
  changed["rows"].push_back(Json{{"id", "x"}, {"label", "Ivo elsewhere"}, {"page", "demo.nowhere"}});
  view.set_finds(changed);
  CHECK(view.search("ivo").size() == 1);
  view.set_increment("0.1");
  CHECK(view.search("ivo").empty());

  // Two of one label stand together, as the space gave them; and a body that is no such list holds nothing.
  view.set_increment("9.0");
  view.set_finds(Json{{"rows", Json::array({Json{{"id", "a"}, {"label", "Ivo"}, {"page", "demo.folk"}},
                                            Json{{"id", "b"}, {"label", "Other Ivo"}, {"page", "demo.folk"}},
                                            Json{{"id", "c"}, {"label", "Ivo"}, {"page", "demo.lamps"}}, Json(3)})}});
  const auto hits = view.search("ivo");
  REQUIRE(hits.size() == 3);
  CHECK(hits[0].thing == "a");
  CHECK(hits[1].thing == "c");
  CHECK(hits[2].thing == "b");
  view.set_finds(Json::array());
  CHECK(view.search("ivo").empty());

  // From GraceUI's own pages: the other space's things, and its words for the empty search; the host opens them there.
  PageView own = loaded("graceui", "graceui.menu");
  view.set_finds(body);
  own.set_search_others({{"demo", "The demo space", &view}});
  CHECK(shows(laid_out(own), "Search pages, settings and people"));
  type(own, "wren");
  const Action there = own.edit(EditInput{EditKey::enter});
  REQUIRE(there.kind == Action::Kind::switch_space);
  CHECK(there.space == "demo");
  CHECK(there.page == "demo.folk");
  CHECK(there.row == "wren");
  CHECK(view.open_row(there.page, there.row));
  CHECK(shows(laid_out(view), "The toll house"));
  CHECK_FALSE(view.open_row("demo.nowhere", "wren"));
}

TEST_CASE("what the search finds is on a topic of its own, refused at registration otherwise (D508)") {
  const auto loads = [](const std::function<void(grace::protocol::SpacePages&)>& change) {
    auto pages = test::decoded<grace::protocol::SpacePages>(test::space("demo").pages);
    change(pages);
    PageView v;
    std::string why;
    const bool ok = v.load(pages, test::decoded<grace::protocol::SettingsDescription>(test::space("demo").settings), why);
    CHECK((ok || why.find("D508") != std::string::npos));
    return ok;
  };
  using grace::protocol::SpacePages;
  CHECK(loads([](SpacePages&) {}));
  CHECK(loads([](SpacePages& p) { p.finds.reset(); }));
  for (const char* topic : {"settings", "lantern.nothing", "lantern.lamp", "lantern.log", "lantern.keepers", "lantern.readings"}) {
    CAPTURE(topic);  // GraceUI's own, none, a family, a stream, one a page draws, one on this PC alone
    CHECK_FALSE(loads([&](SpacePages& p) { p.finds->topic = topic; }));
  }
  CHECK_FALSE(loads([](SpacePages& p) { p.finds->hint.clear(); }));
  // A page that draws it, or a filter that offers its values; and any other word may be the same as its id (D512).
  const auto first_block = [](SpacePages& p) -> grace::protocol::PageBlock& { return (*p.pages[0].sections)[0].blocks[0]; };
  CHECK_FALSE(loads([&](SpacePages& p) { first_block(p).topic = p.finds->topic; }));
  CHECK(loads([&](SpacePages& p) { first_block(p).props = Json{{"field", p.finds->topic}}; }));
  CHECK(loads([&](SpacePages& p) { p.pages[0].description = p.finds->topic; }));
}

namespace {

// The changes a view has to send now, as the host takes them: each key with its value, and told as sent if `answers_later`
// (a mod's, answered by accepted()).
struct Change {
  std::string key;
  double to = 0;
  bool last = false;  // the one its space is to store: it does not say `moving`
  bool operator==(const Change&) const = default;
};
using Placed = std::vector<Change>;

Placed placed(PageView& view, bool answers_later = false) {
  Placed out;
  for (grace::protocol::Cmd cmd; view.take_place(cmd);) {
    CHECK(cmd.name == "settings.set");
    out.push_back(Change{cmd.args["key"].get<std::string>(), cmd.args["value"].get<double>(), !cmd.args.contains("moving")});
    CHECK((out.back().last || cmd.args["moving"] == true));
    if (answers_later) {
      view.change_sent(out.back().key);
    }
  }
  return out;
}

}  // namespace

TEST_CASE("two numbers moved on the screen: the menu out of the way, a tap by 1, held faster and faster, Enter keeps (D506)") {
  PageView view = loaded("demo", "demo.watch");
  view.set_answers(true);
  view.tick(10'000);
  const std::string button = "section-action:dial/move_dial";
  REQUIRE(tab_to(view, button));
  const std::string page = laid_out(view);
  CHECK(shows(page, "Move it on the screen"));
  CHECK_FALSE(view.placing());
  CHECK(press(view, Key::activate).kind == Action::Kind::none);
  REQUIRE(view.placing());
  const std::string drawn = laid_out(view);
  // Nothing of the menu, and no scrim over the game: the card alone, with what it moves and how.
  CHECK_FALSE(shows(drawn, "The watch"));
  CHECK_FALSE(shows(drawn, "Bells"));
  CHECK(shows(drawn, "X"));
  CHECK(shows(drawn, "Y"));
  CHECK(shows(drawn, "Done"));
  CHECK(shows(drawn, "Put back"));
  CHECK(shows(drawn, "Usual place"));
  golden("watch-placing-1920x1080.txt", drawn);
  CHECK(placed(view).empty());

  // A tap: one step, one change.
  press(view, Key::right);
  CHECK(placed(view) == Placed{{"dial.x", 1}});
  CHECK(shows(laid_out(view), "1"));
  view.tick(10'040);
  press(view, Key::up);
  CHECK(placed(view) == Placed{{"dial.y", -1}});
  // Two taps in a wake, sooner than 33 ms: the newest value alone, once its time has come.
  view.tick(10'050);
  press(view, Key::right);
  press(view, Key::right);
  CHECK(placed(view).empty());
  CHECK(view.next_due() == 10'083);
  view.tick(10'083);
  CHECK(placed(view) == Placed{{"dial.x", 3}});

  // Held: its repeats go by the time it has been held, not by their count.
  view.tick(20'000);
  press(view, Key::right);
  CHECK(placed(view) == Placed{{"dial.x", 4}});
  double last = 4;
  double step_before = 0;
  for (std::int64_t at = 20'250; at <= 23'000; at += 250) {
    view.tick(at);
    view.input(Input{Key::right, false, false, true});
    for (const auto& [key, to, stored] : placed(view)) {
      CHECK_FALSE(stored);
      CHECK(key == "dial.x");
      CHECK(to - last >= step_before - 1);  // never slower than before
      step_before = to - last;
      last = to;
    }
  }
  CHECK(last == 4 + 447 - 1);  // fixtures/place-cases.json: 3 s at 480 a second at its fastest, the tap's own step counted
  view.tick(30'000);
  view.input(Input{Key::right, false, false, true});
  CHECK(placed(view) == Placed{{"dial.x", 960}});  // and never past its bound
  // A repeat of a press that was not this card's does nothing.
  view.tick(30'100);
  view.input(Input{Key::left, false, false, true});
  CHECK(placed(view).empty());

  // Enter: it stays, and the page is back as it was, on the same button.
  press(view, Key::activate);
  CHECK_FALSE(view.placing());
  CHECK(placed(view) == Placed{{"dial.x", 960, true}, {"dial.y", -1, true}});  // each number's last, for its space to store
  CHECK(placed(view).empty());
  CHECK(view.focused() == button);
  const std::string back = laid_out(view);
  CHECK(shows(back, "Bells"));
  CHECK(shows(back, "960"));
}

TEST_CASE("what is moved on the screen is put back by Escape, taken to its usual place, and kept as the menu closes (D506)") {
  PageView view = loaded("demo", "demo.watch");
  view.set_values(Json::object({{"dial.x", 40}, {"dial.y", 12}}));
  view.tick(1'000);
  const std::string button = "section-action:dial/move_dial";
  REQUIRE(tab_to(view, button));
  press(view, Key::activate);
  REQUIRE(view.placing());
  press(view, Key::down);
  CHECK(placed(view) == Placed{{"dial.y", 13}});
  view.tick(2'000);
  press(view, Key::reset);  // its usual place: the two defaults, one after the other
  CHECK(placed(view) == Placed{{"dial.x", 0}});
  view.tick(2'033);
  CHECK(placed(view) == Placed{{"dial.y", 0}});
  press(view, Key::back);
  CHECK_FALSE(view.placing());
  CHECK(placed(view) == Placed{{"dial.x", 40, true}, {"dial.y", 12, true}});  // at once, both
  CHECK(view.focused() == button);

  // Nothing moved: nothing sent, whichever way it ends.
  for (const Key end : {Key::back, Key::activate}) {
    press(view, Key::activate);
    REQUIRE(view.placing());
    press(view, end);
    CHECK_FALSE(view.placing());
    CHECK(placed(view).empty());
  }

  // The host ends it as the menu closes, whoever closed it: what was not sent yet is sent, so that it is kept.
  press(view, Key::activate);
  view.tick(3'000);
  press(view, Key::left);
  CHECK(placed(view) == Placed{{"dial.x", 39}});
  press(view, Key::left);
  view.end_placing(true);
  CHECK_FALSE(view.placing());
  CHECK(placed(view) == Placed{{"dial.x", 38, true}});
  view.end_placing(true);
  CHECK(placed(view).empty());

  // A page opened by its mod meanwhile (open_page): kept too, and the page is drawn.
  press(view, Key::activate);
  view.tick(4'000);
  press(view, Key::left);
  REQUIRE(view.open("demo.overview"));
  CHECK_FALSE(view.placing());
  CHECK(placed(view) == Placed{{"dial.x", 37, true}});
  CHECK(shows(laid_out(view), "Overview"));
}

TEST_CASE("a mod that answers later gets one change at a time, the newest, and its refusal is said on the card (D506)") {
  PageView view = loaded("demo", "demo.watch");
  view.tick(1'000);
  REQUIRE(tab_to(view, "section-action:dial/move_dial"));
  press(view, Key::activate);
  press(view, Key::right);
  CHECK(placed(view, true) == Placed{{"dial.x", 1}});
  for (std::int64_t at = 1'100; at < 2'000; at += 100) {
    view.tick(at);
    press(view, Key::right);
    CHECK(placed(view, true).empty());  // the first is unanswered
  }
  view.accepted("dial.x");
  CHECK(placed(view, true) == Placed{{"dial.x", 10}});  // the nine since, as one
  view.tick(3'000);
  view.refused("dial.x", "Not while a watch is changing.");
  view.restore("dial.x", Json(1));
  CHECK(placed(view, true).empty());
  const std::string drawn = laid_out(view);
  CHECK(shows(drawn, "Not while a watch is changing."));
  view.tick(4'000);
  press(view, Key::right);  // from what the mod has, and its words go with the next change
  CHECK(placed(view, true) == Placed{{"dial.x", 2}});
  CHECK_FALSE(shows(laid_out(view), "Not while a watch is changing."));
  // Changed elsewhere, such as in the browser beside the game: the card follows.
  view.accepted("dial.x");
  view.tick(20'000);
  view.set_values(Json::object({{"dial.x", 200}}));
  CHECK(placed(view, true).empty());
  CHECK(shows(laid_out(view), "200"));
}

TEST_CASE("the card's arrows and buttons by the mouse: held, they go on by the clock until let go (D506)") {
  PageView view = loaded("demo", "demo.watch");
  view.tick(1'000);
  laid_out(view);
  REQUIRE(tab_to(view, "section-action:dial/move_dial"));
  laid_out(view);
  view.pointer(at(Pointer::Kind::press, view.bounds_of("section-action:dial/move_dial").control));
  view.pointer(at(Pointer::Kind::release, view.bounds_of("section-action:dial/move_dial").control));
  REQUIRE(view.placing());
  view.pointer(Pointer{Pointer::Kind::move, 1, 1, 0});
  const std::string unlit = laid_out(view);
  const auto all = view.all_bounds();
  CHECK(all.size() == 7);  // four arrows, Done, Put back and Usual place: nothing of the page
  for (const auto& [name, bounds] : all) {
    CAPTURE(name);
    CHECK(name.rfind("place:", 0) == 0);
    CHECK(bounds.row.h >= 32);
    CHECK(bounds.row.w >= 32);
    PageView v = view;
    v.pointer(at(Pointer::Kind::move, bounds.row));
    CHECK(laid_out(v) != unlit);  // lit under the pointer (D501)
  }
  const grace::view::Rect down = view.bounds_of("place:down").row;
  view.pointer(at(Pointer::Kind::press, down));
  CHECK(placed(view) == Placed{{"dial.y", 1}});
  CHECK(view.next_due() == 1'033);  // the clock wakes the host for its next step
  double last = 1;
  for (std::int64_t now = 1'033; now <= 4'000; now += 33) {
    view.tick(now);
    for (const auto& [key, to, stored] : placed(view)) {
      CHECK_FALSE(stored);
      CHECK(key == "dial.y");
      CHECK(to > last);
      last = to;
    }
  }
  CHECK(last > 200);
  view.pointer(at(Pointer::Kind::release, down));
  view.tick(5'000);
  CHECK(placed(view).empty());
  // Off the card nothing happens; the pointer gone from the window lets go.
  view.pointer(Pointer{Pointer::Kind::press, 5, 5, 0});
  view.pointer(Pointer{Pointer::Kind::release, 5, 5, 0});
  CHECK(view.placing());
  view.tick(6'000);
  view.pointer(at(Pointer::Kind::press, down));
  CHECK(placed(view).size() == 1);
  view.pointer(Pointer{Pointer::Kind::leave, 0, 0, 0});
  view.tick(9'000);
  CHECK(placed(view).empty());
  laid_out(view);
  view.pointer(at(Pointer::Kind::press, view.bounds_of("place:usual").row));
  view.tick(9'100);
  CHECK(placed(view) == Placed{{"dial.y", 0}});
  laid_out(view);
  view.pointer(at(Pointer::Kind::press, view.bounds_of("place:done").row));
  CHECK_FALSE(view.placing());
  CHECK(shows(laid_out(view), "Bells"));
}

TEST_CASE("the card on a pad and a small display, whole and with the pad's own keys (D506)") {
  for (const auto& [w, h, s] : {std::array<float, 3>{1280, 800, 0.74f}, {640, 480, 0.67f}, {3440, 1440, 1.33f}, {1280, 720, 1.5f}}) {
    CAPTURE(w);
    PageView view = loaded("demo", "demo.watch");
    view.tick(1'000);
    laid_out(view);
    REQUIRE(tab_to(view, "section-action:dial/move_dial"));
    view.input(Input{Key::activate, false, true});
    REQUIRE(view.placing());
    DisplayList list;
    view.layout(Viewport{w, h, s}, test::fonts(), list);
    for (const auto& [name, bounds] : view.all_bounds()) {
      CAPTURE(name);
      CHECK(bounds.row.x >= 0);
      CHECK(bounds.row.y >= 0);
      CHECK(bounds.row.right() <= w);
      CHECK(bounds.row.bottom() <= h);
      for (const auto& [other, there] : view.all_bounds()) {
        CHECK((other == name || bounds.row.right() <= there.row.x || there.row.right() <= bounds.row.x ||
               bounds.row.bottom() <= there.row.y || there.row.bottom() <= bounds.row.y));  // none over another
      }
    }
  }
}

TEST_CASE("an action that moves what is not shown takes no press and says why, and a bad one is refused at registration (D506)") {
  PageView view = loaded("demo", "demo.watch");
  view.set_values(Json::object({{"dial.shown", false}}));
  REQUIRE(tab_to(view, "section-action:dial/move_dial"));
  CHECK(shows(laid_out(view), "Turn on \u201CShow the hour dial\u201D first."));
  CHECK(press(view, Key::activate).kind == Action::Kind::none);
  CHECK_FALSE(view.placing());

  const auto changed = [](const auto& change) {
    auto pages = test::decoded<grace::protocol::SpacePages>(test::space("demo").pages);
    for (grace::protocol::Page& p : pages.pages) {
      if (p.id == "demo.watch") {
        for (grace::protocol::PageSection& section : *p.sections) {
          if (section.id == "dial") {
            change((*section.actions)[0]);
          }
        }
      }
    }
    PageView v;
    std::string why;
    const bool ok = v.load(pages, test::decoded<grace::protocol::SettingsDescription>(test::space("demo").settings), why);
    CHECK((ok || why.find("D506") != std::string::npos));
    return ok;
  };
  using grace::protocol::PageAction;
  CHECK(changed([](PageAction&) {}));
  CHECK_FALSE(changed([](PageAction& a) { a.place->x = "dial.y"; }));
  CHECK_FALSE(changed([](PageAction& a) { a.place->x = "dial.shown"; }));
  CHECK_FALSE(changed([](PageAction& a) { a.place->y = "dial.nothing"; }));
  CHECK_FALSE(changed([](PageAction& a) { a.place->shown_with = "dial.x"; }));
  CHECK_FALSE(changed([](PageAction& a) { a.command = "lantern.trim"; }));
  CHECK_FALSE(changed([](PageAction& a) { a.confirm = "Really?"; }));
}

// The owner, 2026-12-27: "all the separate memories for the NPC should be listed and each should be able to view, edit,
// delete."
TEST_CASE("a list page's table: a row read whole under itself, its words changed in a window, a row deleted (D400, D511)") {
  PageView view = loaded("demo", "demo.folk");
  view.set_answers(true);
  with_fixture_topics(view, "demo");
  view.tick(10'000);
  const auto on_tab = [&] {
    for (int i = 0; i < 6 && view.bounds_of("row:lantern.recalled/ivo-3/change").row.w == 0; ++i) {
      press(view, Key::next_tab);
      laid_out(view);
    }
    return view.bounds_of("row:lantern.recalled/ivo-3/change").row.w > 0;
  };
  laid_out(view);
  REQUIRE(on_tab());
  const auto watched = [&](std::string_view topic) {
    const std::vector<std::string> topics = view.component_topics();
    return std::find(topics.begin(), topics.end(), topic) != topics.end();
  };
  CHECK(watched("lantern.recalled/ivo"));
  CHECK_FALSE(watched("lantern.recall/ivo-3"));

  // View: a press on a row's line opens its document under it, beside the list, and is watched while it is open.
  const std::string words = "The lamp was dark for an hour in the autumn gale, and Orla rowed out to say she was sorry.";
  REQUIRE(tab_to(view, "drawer:lantern.recalled/ivo-3"));
  press(view, Key::activate);
  std::string drawn = laid_out(view);
  CHECK(watched("lantern.recall/ivo-3"));
  CHECK(shows(drawn, "Loading\u2026"));
  view.set_topic("lantern.recall/ivo-3", demo_topics().at("lantern.recall/ivo-3"));  // its mod's answer, as it is watched
  drawn = laid_out(view);
  CHECK(drawn.find("Stays: for good") != std::string::npos);
  CHECK(drawn.find("rowed out to say she was sorry.") != std::string::npos);  // whole: its line has room for its start
  golden("folk-recalled-1920x1080.txt", drawn);
  press(view, Key::activate);
  laid_out(view);
  CHECK_FALSE(watched("lantern.recall/ivo-3"));

  // Edit: the window has the words as they are; the title says no more, for they name the row.
  const std::string edit_button = "row:lantern.recalled/ivo-3/change";
  const auto answered = [&](bool ok, bool asks, std::string_view said) {  // as the host tells the window and the button
    view.capture_answered(ok, asks, said);
    view.answered(edit_button, ok ? PageView::Answer::taken : PageView::Answer::refused);
  };
  const auto open = [&] {
    REQUIRE(tab_to(view, edit_button));
    CHECK(press(view, Key::activate).kind == Action::Kind::none);
    REQUIRE(view.capture_open());
    REQUIRE(view.editing());
    return laid_out(view);
  };
  drawn = open();
  CHECK_FALSE(view.awaiting_key());
  CHECK(shows(drawn, "Edit"));
  CHECK(shows(drawn, "What they remember"));
  golden("folk-rewording-1920x1080.txt", drawn);
  for (const auto& [name, bounds] : view.all_bounds()) {
    CAPTURE(name);
    CHECK((name == "words-field" || name == "pick-ok" || name == "pick-cancel"));  // nothing of the page under it
    CHECK(bounds.row.h >= 32);
  }
  // As it was: OK closes and sends nothing.
  CHECK(view.edit(EditInput{EditKey::enter}).kind == Action::Kind::none);
  CHECK_FALSE(view.capture_open());
  CHECK_FALSE(view.editing());
  // Typed on: sent with the row's key; the window waits, and closes as it is taken.
  open();
  type(view, " Twice.");
  Action sent = view.edit(EditInput{EditKey::enter});
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.name == "recall.edit");
  CHECK(sent.command.args == Json{{"id", "ivo-3"}, {"value", words + " Twice."}});
  CHECK(view.capture_open());
  CHECK_FALSE(view.editing());  // nothing is typed into what is on its way
  CHECK(view.typed(U'x').kind == Action::Kind::none);
  CHECK(view.edit(EditInput{EditKey::enter}).kind == Action::Kind::none);
  CHECK(press(view, Key::activate).kind == Action::Kind::none);
  // Refused: the window stays with what was typed, the space's words under it, until the next key.
  answered(false, false, "That memory is being written just now.");
  REQUIRE(view.capture_open());
  CHECK(view.editing());
  drawn = laid_out(view);
  CHECK(shows(drawn, "That memory is being written just now."));
  CHECK(drawn.find("Twice.") != std::string::npos);
  type(view, "!");
  CHECK_FALSE(shows(laid_out(view), "That memory is being written just now."));
  view.edit(EditInput{EditKey::backspace});
  sent = view.pointer(at(Pointer::Kind::press, view.bounds_of("pick-ok").row));
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.args["value"] == words + " Twice.");
  answered(true, false, "");
  CHECK_FALSE(view.capture_open());

  // Empty, or blanks alone: OK waits. Escape and Cancel change nothing. Line breaks are spaces.
  open();
  view.edit(EditInput{EditKey::select_all});
  view.pasted("  \n ");
  laid_out(view);
  CHECK(view.edit(EditInput{EditKey::enter}).kind == Action::Kind::none);
  CHECK(view.pointer(at(Pointer::Kind::press, view.bounds_of("pick-ok").row)).kind == Action::Kind::none);
  CHECK(view.capture_open());
  view.pasted("One line\nand\r\nanother ");
  sent = view.edit(EditInput{EditKey::enter});
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.args["value"] == "One line and another");
  // The space asks first: its question, then the same again with its yes.
  answered(false, true, "Orla told them that herself. Change it?");
  CHECK(shows(laid_out(view), "Yes"));
  sent = press(view, Key::activate);
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.args == Json{{"id", "ivo-3"}, {"value", "One line and another"}, {"confirm", true}});
  answered(true, false, "");
  open();
  type(view, "never sent");
  CHECK(view.edit(EditInput{EditKey::escape}).kind == Action::Kind::none);
  CHECK_FALSE(view.capture_open());
  open();
  view.pointer(at(Pointer::Kind::press, view.bounds_of("pick-cancel").row));
  CHECK_FALSE(view.capture_open());
  // No more than the space takes, by its bytes.
  open();
  view.edit(EditInput{EditKey::select_all});
  view.pasted(std::string(900, 'n'));
  sent = view.edit(EditInput{EditKey::enter});
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.args["value"].get<std::string>().size() == 400);
  answered(true, false, "");

  // On a pad: A opens it and its field, which Steam's keyboard types into; A is OK there, B closes.
  REQUIRE(tab_to(view, edit_button));
  view.input(Input{Key::activate, false, true});
  REQUIRE(view.editing());
  laid_out(view);
  type(view, " So.");
  view.input(Input{Key::left, false, true});
  sent = view.input(Input{Key::activate, false, true});
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.args["value"] == words + " So.");
  answered(true, false, "");
  view.input(Input{Key::activate, false, true});
  REQUIRE(view.capture_open());
  view.input(Input{Key::back, false, true});
  CHECK_FALSE(view.capture_open());
  // The menu closed, or the page left: it is not there at the next open.
  open();
  view.cancel_confirmation();
  CHECK_FALSE(view.capture_open());
  CHECK_FALSE(view.editing());
  laid_out(view);
  open();
  REQUIRE(view.open("demo.log"));
  CHECK_FALSE(view.capture_open());
  CHECK_FALSE(view.editing());

  // Delete asks first, as ever, and only that row's id goes.
  REQUIRE(view.open("demo.folk"));
  laid_out(view);
  REQUIRE(on_tab());
  REQUIRE(tab_to(view, "row:lantern.recalled/ivo-2/forget"));
  CHECK(press(view, Key::activate).kind == Action::Kind::none);
  sent = press(view, Key::activate);
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.args == Json{{"id", "ivo-2"}, {"confirm", true}});
}

TEST_CASE("a row's words at the load: a member, a label, 1 to 1000 bytes, and nothing asked beside them (D511)") {
  const auto loads = [](const auto& change) {
    auto pages = test::decoded<grace::protocol::SpacePages>(test::space("demo").pages);
    for (grace::protocol::Page& p : pages.pages) {
      if (p.id == "demo.folk") {
        for (grace::protocol::PageTab& tab : *p.tabs) {
          if (tab.id == "recalled") {
            change((*tab.sections[0].blocks[0].row_actions)[0]);
          }
        }
      }
    }
    PageView v;
    std::string why;
    const bool ok = v.load(pages, test::decoded<grace::protocol::SettingsDescription>(test::space("demo").settings), why);
    CHECK((ok || why.find("D511") != std::string::npos || why.find("D502") != std::string::npos));
    return ok;
  };
  using grace::protocol::RowAction;
  CHECK(loads([](RowAction&) {}));
  CHECK(loads([](RowAction& a) { a.words->max_ = 1000; }));
  CHECK_FALSE(loads([](RowAction& a) { a.words->max_ = 1001; }));
  CHECK_FALSE(loads([](RowAction& a) { a.words->max_ = 0; }));
  CHECK_FALSE(loads([](RowAction& a) { a.words->label.clear(); }));
  CHECK_FALSE(loads([](RowAction& a) { a.confirm = "Really?"; }));
  CHECK_FALSE(loads([](RowAction& a) { a.key = "value"; }));
  CHECK_FALSE(loads([](RowAction& a) { a.capture = grace::protocol::RowCapture::key; }));
  CHECK_FALSE(loads([](RowAction& a) { a.choices_from = "lantern.glasses"; }));
}

TEST_CASE("the window to choose from with the keys and a pad, long and short, empty, and as its topic changes (D502)") {
  PageView view = loaded("demo", "demo.lamps");
  with_fixture_topics(view, "demo");
  const std::string button = "section-action:burning/glass";
  const auto choices = [](std::size_t n) {
    Json list = Json::array();
    for (std::size_t i = 0; i < n; ++i) {
      list.push_back(Json{{"value", "g" + std::to_string(i)}, {"label", "Glass " + std::to_string(i)}});
    }
    return Json{{"choices", list}};
  };
  // Three: no search, nothing in use among them, so that nothing is chosen and OK waits.
  view.set_topic("lantern.glasses", choices(3));
  REQUIRE(tab_to(view, button));
  press(view, Key::activate);
  REQUIRE(view.capture_open());
  CHECK_FALSE(view.editing());
  laid_out(view);
  CHECK(view.bounds_of("pick-search").row.w == 0);
  CHECK(press(view, Key::activate).kind == Action::Kind::none);
  CHECK(view.capture_open());
  CHECK(view.pointer(at(Pointer::Kind::press, view.bounds_of("pick-ok").row)).kind == Action::Kind::none);
  press(view, Key::down);
  press(view, Key::down);
  press(view, Key::up);
  press(view, Key::up);  // no further than the first
  Action sent = press(view, Key::activate);
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.args["value"] == "g0");
  view.capture_answered(true, false, "");

  // On a pad: no typing, ↑ ↓ and A, B closes. Two hundred: the chosen one stays in sight, and the wheel and the bar scroll.
  view.set_topic("lantern.glasses", choices(200));
  REQUIRE(tab_to(view, button));
  view.input(Input{Key::activate, false, true});
  REQUIRE(view.capture_open());
  CHECK_FALSE(view.editing());
  for (int i = 0; i < 40; ++i) {
    view.input(Input{Key::down, false, true});
  }
  laid_out(view);
  const PageView::Bounds chosen = view.bounds_of("pick:g39");
  CHECK(chosen.row.h > 0);
  CHECK(view.bounds_of("pick:g0").row.h == 0);  // out of sight: nothing drawn, nothing to press
  CHECK(view.footer().find("A") != std::string::npos);
  view.pointer(Pointer{Pointer::Kind::wheel, 900, 500, 100});
  laid_out(view);
  CHECK(view.bounds_of("pick:g0").row.h > 0);
  CHECK(view.bounds_of("pick:g39").row.h == 0);
  const Rect first = view.bounds_of("pick:g0").row;
  view.pointer(Pointer{Pointer::Kind::press, first.right() - 4, first.y + 200, 0});  // the bar's lane, at its edge
  view.pointer(Pointer{Pointer::Kind::move, first.right() - 4, first.y + 4000, 0});
  view.pointer(Pointer{Pointer::Kind::release, first.right() - 4, first.y + 4000, 0});
  laid_out(view);
  CHECK(view.bounds_of("pick:g199").row.h > 0);
  sent = view.input(Input{Key::activate, false, true});
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.args["value"] == "g39");  // scrolling chose nothing
  view.capture_answered(true, false, "");
  REQUIRE(tab_to(view, button));
  view.input(Input{Key::activate, false, true});
  view.input(Input{Key::down, false, true});
  view.input(Input{Key::back, false, true});
  CHECK_FALSE(view.capture_open());

  // The chosen one gone from the list meanwhile: OK waits again. None at all: its topic's own words.
  press(view, Key::activate);
  laid_out(view);
  view.pointer(at(Pointer::Kind::press, view.bounds_of("pick:g2").row));
  view.set_topic("lantern.glasses", choices(2));
  laid_out(view);
  CHECK(view.pointer(at(Pointer::Kind::press, view.bounds_of("pick-ok").row)).kind == Action::Kind::none);
  view.set_topic("lantern.glasses", Json{{"choices", Json::array()}, {"empty", "No glass on the shelf."}});
  CHECK(shows(laid_out(view), "No glass on the shelf."));
  view.set_topic("lantern.glasses", Json{{"choices", Json::array()}});
  CHECK(shows(laid_out(view), "Nothing to choose from yet"));
  view.cancel_confirmation();  // the menu closed under it: it is not there at the next open
  CHECK_FALSE(view.capture_open());

  // The page left for another, as a mod's open_page does: the window goes with it.
  view.set_topic("lantern.glasses", choices(12));
  REQUIRE(tab_to(view, button));
  press(view, Key::activate);
  REQUIRE(view.editing());
  REQUIRE(view.open("demo.log"));
  CHECK_FALSE(view.capture_open());
  CHECK_FALSE(view.editing());
}

namespace {

void type_words(PageView& view, std::string_view words) {
  for (const char c : words) {
    view.typed(static_cast<unsigned char>(c));
  }
}

// The demo space's Lamps page with one more action about the chosen lamp, which asks for a second press, in the header or
// in its first section.
PageView lamps_with_remove(bool header) {
  Json pages = Json::parse(test::space("demo").pages);
  Json& lamps = page_of(pages, "demo.lamps");
  const Json remove{{"id", "remove"}, {"label", "Remove this lamp"}, {"command", "lantern.trim"}, {"tone", "destructive"},
                    {"confirm", "The lamp goes."}, {"key", "id"}};
  if (header) {
    lamps["actions"] = Json::array({remove});
  } else {
    lamps["tabs"][0]["sections"][0]["actions"].push_back(remove);
  }
  PageView view;
  std::string why;
  REQUIRE_MESSAGE(view.load(test::decoded<grace::protocol::SpacePages>(pages.dump()),
                            test::decoded<grace::protocol::SettingsDescription>(test::space("demo").settings), why), why);
  REQUIRE(view.open("demo.lamps"));
  view.set_answers(true);
  with_fixture_topics(view, "demo");
  view.tick(10'000);
  laid_out(view);
  return view;
}

// The Folk page with the window open that changes the words of Ivo's third memory, `text` in place of them if given.
PageView folk_changing(const Viewport& seen, const std::string& text = {}, int more = 0) {
  PageView view = loaded("demo", "demo.folk");
  view.set_answers(true);
  with_fixture_topics(view, "demo");
  view.tick(10'000);
  const Json topics = demo_topics();
  if (more > 0) {
    for (const auto& [topic, was] : topics.items()) {
      if (topic.rfind("lantern.folk", 0) == 0 && was.contains("rows")) {
        Json longer = was;
        for (int i = 0; i < more; ++i) {
          Json row = was["rows"][0];
          row["id"] = "x" + std::to_string(i);
          row["name"] = "Folk " + std::to_string(i);
          longer["rows"].push_back(row);
        }
        view.set_topic(topic, longer);
      }
    }
  }
  if (!text.empty()) {
    Json recalled = topics.at("lantern.recalled/ivo");
    for (Json& row : recalled["rows"]) {
      if (row["id"] == "ivo-3") {
        row["text"] = text;
      }
    }
    view.set_topic("lantern.recalled/ivo", recalled);
  }
  const auto lay = [&] {
    DisplayList list;
    view.layout(seen, test::fonts(), list);
  };
  lay();
  const std::string change = "row:lantern.recalled/ivo-3/change";
  for (int i = 0; i < 6 && view.bounds_of(change).row.w == 0; ++i) {
    press(view, Key::next_tab);
    lay();
  }
  REQUIRE(tab_to(view, change));
  lay();
  press(view, Key::activate);
  REQUIRE(view.capture_open());
  lay();
  return view;
}

}  // namespace

TEST_CASE("what is asked about the chosen row goes with it, and its second press never takes the next one (D503, D535)") {
  for (const bool header : {true, false}) {
    CAPTURE(header);
    PageView view = lamps_with_remove(header);
    const std::string button = header ? "action:remove" : "section-action:burning/remove";
    const auto click = [&] {
      const Action out = view.pointer(at(Pointer::Kind::press, view.bounds_of(button).control));
      view.pointer(at(Pointer::Kind::release, view.bounds_of(button).control));
      return out;
    };
    const auto choose = [&](const std::string& row) {
      for (const auto& [name, bounds] : view.all_bounds()) {
        if (name.rfind("item:", 0) == 0 && name.ends_with("/" + row)) {
          view.pointer(at(Pointer::Kind::press, bounds.row));
          view.pointer(at(Pointer::Kind::release, bounds.row));
          break;
        }
      }
      REQUIRE(view.chosen() == row);
    };
    const std::string was = view.chosen();
    CHECK(click().kind == Action::Kind::none);
    CHECK(shows(laid_out(view), "Press again to confirm"));
    Json body = demo_topics().at("lantern.lamps");
    view.set_topic("lantern.lamps", body);  // said again as it was: the question stands
    CHECK(shows(laid_out(view), "Press again to confirm"));
    auto& rows = body["rows"];
    rows.erase(std::find_if(rows.begin(), rows.end(), [&](const Json& row) { return row["id"] == was; }));
    view.set_topic("lantern.lamps", body);
    CHECK_FALSE(shows(laid_out(view), "Press again to confirm"));
    const std::string now = view.chosen();
    REQUIRE(now != was);
    CHECK(click().kind == Action::Kind::none);  // asked anew, about the one chosen now
    laid_out(view);
    const Action sent = click();
    REQUIRE(sent.kind == Action::Kind::command);
    CHECK(sent.command.args == Json::object({{"confirm", true}, {"id", now}}));
    // Refused: said with that lamp, and with no other.
    view.take_sender();
    view.refused(header ? PageView::of_page("action:remove", "demo.lamps") : PageView::of_page("burning/remove", "demo.lamps"),
                 "It is bolted down.");
    CHECK(shows(laid_out(view), "It is bolted down."));
    const std::string other = rows[0]["id"] == now ? rows[1]["id"].get<std::string>() : rows[0]["id"].get<std::string>();
    choose(other);
    CHECK_FALSE(shows(laid_out(view), "It is bolted down."));
    choose(now);
    CHECK(shows(laid_out(view), "It is bolted down."));
  }
}

TEST_CASE("with a window open, what lies under it takes no press, and its answer is its own button's (D495, D535)") {
  // The list's scroll bar runs under the field, and the page's at the display's edge.
  const Viewport seen{1920, 1080, 1.25f};
  PageView view = folk_changing(seen, {}, 40);
  const auto lay = [&] {
    DisplayList list;
    view.layout(seen, test::fonts(), list);
    return list.dump();
  };
  const Rect field = view.bounds_of("words-field").control;
  float caret = -1;
  int still = 0;
  for (float x = field.x + 12; x < field.x + 400; x += 24) {  // within its words: each press moves the caret
    view.pointer(Pointer{Pointer::Kind::press, x, field.y + 24, 0});
    view.pointer(Pointer{Pointer::Kind::release, x, field.y + 24, 0});
    lay();
    still += view.caret().x == caret ? 1 : 0;
    caret = view.caret().x;
  }
  CHECK(still == 0);
  PageView low = folk_changing(Viewport{1280, 500, 1});
  DisplayList before;
  DisplayList after;
  low.pointer(Pointer{Pointer::Kind::press, 600, 490, 0});  // on nothing: the mouse has the word from now
  low.pointer(Pointer{Pointer::Kind::release, 600, 490, 0});
  low.layout(Viewport{1280, 500, 1}, test::fonts(), before);
  low.pointer(Pointer{Pointer::Kind::press, 1272, 440, 0});
  low.pointer(Pointer{Pointer::Kind::release, 1272, 440, 0});
  low.layout(Viewport{1280, 500, 1}, test::fonts(), after);
  CHECK(before.dump() == after.dump());

  // The row goes while its words are being changed: the command is about it, and no other row's button answers for it.
  Json body = demo_topics().at("lantern.recalled/ivo");
  auto& rows = body["rows"];
  rows.erase(std::find_if(rows.begin(), rows.end(), [](const Json& row) { return row["id"] == "ivo-3"; }));
  view.set_topic("lantern.recalled/ivo", body);
  lay();
  CHECK(view.focused() != "row:lantern.recalled/ivo-3/change");
  CHECK(view.acting() == "row:lantern.recalled/ivo-3/change");
  type_words(view, " So.");
  const Action sent = view.edit(EditInput{EditKey::enter});
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.args["id"] == "ivo-3");
  CHECK(view.take_sender() == "row:lantern.recalled/ivo-3/change");
}

TEST_CASE("a text far longer than its space takes: OK and Cancel stay in sight, and the lines about the caret (D536)") {
  std::string words;
  while (words.size() < 2'500) {
    words += "The lamp was dark for an hour. ";
  }
  words += "The end.";
  for (const Viewport& seen : {Viewport{1920, 1080, 1.5f}, Viewport{1280, 720, 1}, Viewport{1280, 800, 1.1f}}) {
    CAPTURE(seen.height);
    PageView view = folk_changing(seen, words);
    const auto lay = [&] {
      DisplayList list;
      view.layout(seen, test::fonts(), list);
      return list.dump();
    };
    std::string drawn = lay();
    const Rect field = view.bounds_of("words-field").control;
    CHECK(view.bounds_of("pick-ok").control.bottom() < seen.height);
    CHECK(field.bottom() < view.bounds_of("pick-ok").control.y);
    CHECK(view.caret().y > field.y);
    CHECK(view.caret().bottom() < field.bottom());
    CHECK(drawn.find("The end.") != std::string::npos);
    const float low = view.caret().y;
    view.edit(EditInput{EditKey::up});
    lay();
    CHECK(view.caret().y < low);  // the caret goes, and the lines stay while it is among them
    for (int i = 0; i < 80; ++i) {
      view.edit(EditInput{EditKey::up});
    }
    lay();
    CHECK(view.caret().y > field.y);
    CHECK(view.caret().y < field.y + 40 * seen.scale);  // the first line, at the top
    const Action sent = view.pointer(at(Pointer::Kind::press, view.bounds_of("pick-cancel").control));
    CHECK(sent.kind == Action::Kind::none);
    CHECK_FALSE(view.capture_open());
  }
}

TEST_CASE("typing while the window asks looks for another, and what was asked goes (D502, D535)") {
  PageView view = loaded("demo", "demo.lamps");
  view.set_answers(true);
  with_fixture_topics(view, "demo");
  view.tick(10'000);
  REQUIRE(tab_to(view, "section-action:burning/glass"));
  press(view, Key::activate);
  laid_out(view);
  type_words(view, "ribbed");
  REQUIRE(view.edit(EditInput{EditKey::enter}).command.args["value"] == "ribbed");
  view.capture_answered(false, true, "Ribbed glass is for the fog. Use it all the same?");
  CHECK(laid_out(view).find("Use it all the same?") != std::string::npos);
  for (int i = 0; i < 6; ++i) {
    view.edit(EditInput{EditKey::backspace});
  }
  type_words(view, "clear");
  CHECK(laid_out(view).find("Use it all the same?") == std::string::npos);
  const Action sent = view.edit(EditInput{EditKey::enter});
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.args["value"] == "clear");
  CHECK_FALSE(sent.command.args.contains("confirm"));

  // A choice whose value is a number is none, as in the browser; and an accent alone finds nothing.
  view.answered(view.take_sender(), PageView::Answer::taken);
  view.capture_answered(true, false, "");
  view.tick(20'000);
  view.set_topic("lantern.glasses", Json{{"choices", Json::array({Json{{"value", 7}, {"label", "Seven"}},
                                                                  Json{{"value", "eight"}, {"label", "Eight"}}})}});
  laid_out(view);
  press(view, Key::activate);
  const std::string drawn = laid_out(view);
  CHECK(shows(drawn, "Eight"));
  CHECK_FALSE(shows(drawn, "Seven"));
  CHECK(view.search("\u0301").empty());
}

TEST_CASE("a page's action about the chosen row carries its id, and waits while none is chosen (D503)") {
  Json pages = Json::parse(test::space("demo").pages);
  Json& lamps = page_of(pages, "demo.lamps");
  lamps["actions"] = Json::array({Json{{"id", "tell"}, {"label", "Tell the keeper"}, {"command", "lantern.trim"},
                                       {"tone", "primary"}, {"key", "id"}}});
  PageView view;
  std::string why;
  REQUIRE_MESSAGE(view.load(test::decoded<grace::protocol::SpacePages>(pages.dump()),
                            test::decoded<grace::protocol::SettingsDescription>(test::space("demo").settings), why), why);
  REQUIRE(view.open("demo.lamps"));
  view.set_topic("lantern.lamps", Json{{"columns", Json::array({Json{{"id", "name"}, {"label", "Lamp"}}})},
                                       {"rows", Json::array()}});
  view.tick(10'000);
  view.tick(11'000);
  laid_out(view);
  view.pointer(at(Pointer::Kind::move, view.bounds_of("action:tell").control));
  CHECK(shows(laid_out(view), "Choose one in the list first."));
  CHECK(view.pointer(at(Pointer::Kind::press, view.bounds_of("action:tell").control)).kind == Action::Kind::none);
  with_fixture_topics(view, "demo");
  laid_out(view);
  const Action sent = view.pointer(at(Pointer::Kind::press, view.bounds_of("action:tell").control));
  REQUIRE(sent.kind == Action::Kind::command);
  CHECK(sent.command.args == Json::object({{"id", "harbour-mouth"}}));
}

TEST_CASE("everything the menu can press changes under the pointer, and changes again as it is pressed (§3.9, D501)") {
  // Over every page of both built-in spaces, over each element the layout names: nothing new can be drawn without its
  // answer. A picture to move about in (the map, the graph) is not a thing to press; the quick menu's rows are elsewhere.
  std::size_t checked = 0;
  std::string silent;
  for (const char* id : {"graceui", "demo"}) {
    const auto pages = test::decoded<grace::protocol::SpacePages>(test::space(id).pages);
    for (const grace::protocol::Page& page : pages.pages) {
      if (page.browser_only.value_or(false)) {
        continue;
      }
      const std::size_t tabs = page.tabs ? page.tabs->size() : 1;
      for (std::size_t t = 0; t < tabs; ++t) {
        PageView view = loaded(id, page.id);
        view.set_answers(true);
        with_fixture_topics(view, id);
        if (page.flow && page.tabs) {
          view.set_topic(page.flow->topic, Json::object({{"step", Json((*page.tabs)[t].id)}}));
        } else {
          for (std::size_t i = 0; i < t; ++i) {
            press(view, Key::next_tab);
          }
        }
        view.tick(100'000);
        const Viewport tall{1920, 4320, 1.0f};
        const auto drawn = [&](PageView& v) {
          DisplayList list;
          v.layout(tall, test::fonts(), list);
          return list.dump();
        };
        // The pointer in the menu's corner, over nothing: the drawing it is compared with has no focus ring either.
        view.pointer(Pointer{Pointer::Kind::move, 1, 1, 0});
        const std::string still = drawn(view);
        for (const auto& [name, bounds] : view.all_bounds()) {
          if (name.rfind("map:", 0) == 0 || name.rfind("graph:", 0) == 0) {
            continue;
          }
          ++checked;
          PageView v = view;
          v.pointer(at(Pointer::Kind::move, bounds.control));
          if (drawn(v) == still) {
            silent += "\n  hover  " + page.id + "  " + name;
          }
          // The press alone, not what it did: the same moment with the button held and with it let go.
          v.pointer(at(Pointer::Kind::press, bounds.control));
          drawn(v);
          PageView let_go = v;
          let_go.pointer(at(Pointer::Kind::release, bounds.control));
          v.tick(100'200);
          let_go.tick(100'200);
          const bool answers = drawn(v) != drawn(let_go);
          if (!answers && v.bounds_of(name).row.w > 0) {  // else it went away with the press: another page, a closed list
            silent += "\n  press  " + page.id + "  " + name;
          }
        }
      }
    }
  }
  CHECK_MESSAGE(silent.empty(), silent);
  CHECK(checked > 400);
}

TEST_CASE("over a button in a section's head the head is not lit too; beside it it is (§3.9, D202, D501)") {
  PageView view = loaded("demo", "demo.lamps");
  with_fixture_topics(view, "demo");
  view.pointer(Pointer{Pointer::Kind::move, 1, 1, 0});
  laid_out(view);
  const Rect button = view.bounds_of("section-action:burning/glass").control;
  const Rect head = view.bounds_of("section:burning").row;
  REQUIRE(button.w > 0);
  REQUIRE(head.w > button.w);
  view.pointer(Pointer{Pointer::Kind::move, button.x + button.w / 2, button.y + button.h / 2, 0});
  CHECK(laid_out(view).find("tint.over") == std::string::npos);
  view.pointer(Pointer{Pointer::Kind::move, head.x + 40, button.y + button.h / 2, 0});
  CHECK(laid_out(view).find("tint.over") != std::string::npos);
}

TEST_CASE("a sort's words stand whole in its box at any size of the menu (D250, D414)") {
  for (float scale = 0.75f; scale <= 2.0f; scale += 0.05f) {
    PageView view = loaded("demo", "demo.lamps");
    with_fixture_topics(view, "demo");
    DisplayList list;
    view.layout(Viewport{3840, 2160, scale}, test::fonts(), list);
    CAPTURE(scale);
    CHECK(shows(list.dump(), "Along the wall"));  // on one line: wrapped, its last word would lie under the box
  }
}

TEST_CASE("a button says that it is at work, then how it was answered; a second press meanwhile sends nothing (§3.9, D501)") {
  PageView view = loaded("demo", "demo.overview");
  view.set_answers(true);
  with_fixture_topics(view, "demo");
  view.tick(10'000);
  laid_out(view);
  const std::string name = "action:trim";
  const PageView::Bounds button = view.bounds_of(name);
  REQUIRE(button.row.w > 0);
  view.set_answers(false);  // pressed once with nobody to answer, so that the resting picture has the focus there already
  view.pointer(at(Pointer::Kind::press, button.control));
  view.pointer(at(Pointer::Kind::release, button.control));
  view.tick(11'000);
  view.tick(10'000);
  view.set_answers(true);
  view.pointer(Pointer{Pointer::Kind::move, 1, 1, 0});
  const std::string rest = laid_out(view);
  REQUIRE(shows(rest, "Trim the wick"));

  // Pressed: seen at once, and its command goes out with the button's name kept for the answer.
  const Action sent = view.pointer(at(Pointer::Kind::press, button.control));
  REQUIRE(sent.kind == Action::Kind::command);
  const std::string sender = view.take_sender();
  CHECK_FALSE(sender.empty());
  CHECK(view.take_sender().empty());  // once
  CHECK(laid_out(view).find("gold.press") != std::string::npos);
  view.pointer(at(Pointer::Kind::release, button.control));
  view.pointer(Pointer{Pointer::Kind::move, 1, 1, 0});
  CHECK(laid_out(view).find("gold.press") != std::string::npos);  // a short press is seen all the same
  CHECK(view.timed());
  CHECK(view.tick(10'140));
  CHECK(laid_out(view) == rest);  // an answer that comes at once shows no work

  // 150 ms on it is at work: three dots where its words were; the button no wider or narrower.
  CHECK(view.tick(10'150));
  const std::string busy = laid_out(view);
  CHECK_FALSE(shows(busy, "Trim the wick"));
  CHECK(view.bounds_of(name).row.w == button.row.w);
  // A second press, by the mouse or by a key, does nothing.
  CHECK(view.pointer(at(Pointer::Kind::press, button.control)).kind == Action::Kind::none);
  view.pointer(at(Pointer::Kind::release, button.control));
  CHECK(view.focused() == name);
  CHECK(press(view, Key::activate).kind == Action::Kind::none);
  view.pointer(Pointer{Pointer::Kind::move, 1, 1, 0});
  CHECK(laid_out(view) == busy);

  // Taken: a check mark for a second, though nothing else on the page changed; then as before.
  view.tick(11'000);
  view.answered(sender, PageView::Answer::taken);
  const std::string taken = laid_out(view);
  CHECK(taken != busy);
  CHECK(taken != rest);
  CHECK_FALSE(shows(taken, "Trim the wick"));
  CHECK_FALSE(view.tick(11'999));
  CHECK(view.tick(12'000));
  CHECK(laid_out(view) == rest);
  CHECK_FALSE(view.timed());

  // Refused: its words again, in a red edge; and an answer nobody waits for changes nothing.
  view.answered(sender, PageView::Answer::taken);
  CHECK(laid_out(view) == rest);
  REQUIRE(view.pointer(at(Pointer::Kind::press, button.control)).kind == Action::Kind::command);
  view.pointer(at(Pointer::Kind::release, button.control));
  view.pointer(Pointer{Pointer::Kind::move, 1, 1, 0});
  view.tick(12'140);
  view.answered(view.take_sender(), PageView::Answer::refused);
  const std::string refused = laid_out(view);
  CHECK(shows(refused, "Trim the wick"));
  CHECK(refused != rest);
  CHECK(view.tick(13'140));
  CHECK(laid_out(view) == rest);

  // An answer that never comes (its space went away): not at work for ever.
  REQUIRE(view.pointer(at(Pointer::Kind::press, button.control)).kind == Action::Kind::command);
  view.pointer(at(Pointer::Kind::release, button.control));
  view.pointer(Pointer{Pointer::Kind::move, 1, 1, 0});
  view.tick(14'000);
  CHECK(laid_out(view) != rest);
  view.tick(14'000 + 100'000);
  CHECK(laid_out(view) == rest);
}

TEST_CASE("a button that takes no press now is drawn at half, answers no pointer, and says why beside it (§3.8, D501)") {
  PageView view = loaded("demo", "demo.overview");
  view.set_answers(true);
  with_fixture_topics(view, "demo");
  const std::string why = "The lantern is out at sea.";
  view.set_topic("space.state", Json{{"greyed", {{"demo.overview", why}}}});
  view.tick(10'000);
  view.pointer(Pointer{Pointer::Kind::move, 1, 1, 0});
  const auto times = [&](const std::string& dump) {
    std::size_t n = 0;
    for (std::size_t from = 0; (from = dump.find("\"" + why + "\"", from)) != std::string::npos; ++from) {
      ++n;
    }
    return n;
  };
  const std::string rest = laid_out(view);
  const PageView::Bounds button = view.bounds_of("action:trim");
  REQUIRE(button.row.w > 0);
  view.pointer(at(Pointer::Kind::move, button.control));
  const std::string over = laid_out(view);
  CHECK(times(over) == times(rest) + 1);
  CHECK(over.find("gold.hi") == rest.find("gold.hi"));
  CHECK(view.pointer(at(Pointer::Kind::press, button.control)).kind == Action::Kind::none);
}

TEST_CASE("a press beside a control drawn under 32 px reaches it; a press on what is drawn takes that (§3.12, D288)") {
  PageView view = loaded("demo", "demo.behaviour");
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  // A switch, 22 px tall in its 48 px row: 4 px under it turns it, 7 px under it only focuses the row.
  const PageView::Bounds lit = view.bounds_of("setting:lantern.enabled");
  REQUIRE(lit.control.h == doctest::Approx(22));
  const float x = lit.control.x + lit.control.w / 2;
  Action a = view.pointer(Pointer{Pointer::Kind::press, x, lit.control.bottom() + 4, 0});
  REQUIRE(a.kind == Action::Kind::command);
  CHECK(a.command.args == Json::object({{"key", "lantern.enabled"}, {"value", false}}));
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  CHECK(view.pointer(Pointer{Pointer::Kind::press, x, lit.control.bottom() + 7, 0}).kind == Action::Kind::none);
  CHECK(view.focused() == "setting:lantern.enabled");

  // Every page element drawn under 32 px tall: a press 1 px above it, where nothing else is drawn, focuses it; a press
  // 1 px inside a neighbour drawn there takes the neighbour.
  std::size_t reached = 0;
  for (const char* page : {"demo.behaviour", "demo.lamps", "demo.log", "demo.overview"}) {
    PageView v = loaded("demo", page);
    with_fixture_topics(v, "demo");
    DisplayList l;
    v.layout(Viewport{1920, 2160, 1.0f}, test::fonts(), l);
    const auto all = v.all_bounds();
    for (const auto& [name, b] : all) {
      if (b.row.h >= 30 || name.rfind("link:", 0) == 0 || name.find(':') == std::string::npos ||
          name.rfind("rail:", 0) == 0 || name.rfind("top:", 0) == 0) {
        continue;
      }
      const float px = b.row.x + b.row.w / 2;
      const float py = b.row.y - 1;
      bool covered = false;
      for (const auto& [other, ob] : all) {
        covered = covered || (px >= ob.row.x && px < ob.row.right() && py >= ob.row.y && py < ob.row.bottom());
      }
      CAPTURE(page);
      CAPTURE(name);
      PageView pressed = loaded("demo", page);
      with_fixture_topics(pressed, "demo");
      DisplayList again;
      pressed.layout(Viewport{1920, 2160, 1.0f}, test::fonts(), again);
      pressed.pointer(Pointer{Pointer::Kind::press, px, py, 0});
      if (covered) {
        CHECK(pressed.focused() != name);  // its neighbour's, drawn there
      } else {
        CHECK(pressed.focused() == name);
        ++reached;
      }
    }
  }
  CHECK(reached > 5);
}

TEST_CASE("pad mode forces 44 px rows on the rail and in search's results (§5.4, D288)") {
  PageView view = loaded("demo", "demo.behaviour");
  const auto rows = [&](bool pad) {
    view.set_pad_mode(pad);
    DisplayList list;
    view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
    std::vector<float> heights;
    for (const auto& [name, b] : view.all_bounds()) {
      if (name.rfind("rail:", 0) == 0 || (name == "search" && b.row.h > 30)) {
        heights.push_back(b.row.h);
      }
    }
    return heights;
  };
  press(view, Key::search);
  type(view, "lamp");
  const std::vector<float> keys = rows(false);
  REQUIRE(keys.size() > 4);
  CHECK(std::find(keys.begin(), keys.end(), 32.0f) != keys.end());  // a page's row
  CHECK(std::find(keys.begin(), keys.end(), 40.0f) != keys.end());  // a category's, and a result's
  for (const float h : rows(true)) {
    CHECK(h == doctest::Approx(44));
  }
}

TEST_CASE("compact table rows are 36 px tall, but in pad mode; the rest of the page as before (§3.6, D290)") {
  PageView mods = loaded("graceui", "graceui.mods");
  with_fixture_topics(mods, "graceui");
  const auto layout = [&](bool compact, bool pad) {
    mods.set_compact_rows(compact);
    mods.set_pad_mode(pad);
    DisplayList list;
    mods.layout(Viewport{1920, 2160, 1.0f}, test::fonts(), list);
    return mods.bounds_of("cell:graceui.mods/tide-charts");
  };
  const PageView::Bounds comfortable = layout(false, false);
  REQUIRE(comfortable.row.w > 0);
  CHECK(comfortable.row.h == doctest::Approx(48));
  const PageView::Bounds compact = layout(true, false);
  CHECK(compact.row.h == doctest::Approx(36));
  CHECK(compact.row.y <= comfortable.row.y);  // no lower: a table above it is compact too
  CHECK(compact.control.h == doctest::Approx(22));             // its switch as before, centred in the row
  CHECK(compact.control.y == doctest::Approx(compact.row.y + 7));
  CHECK(layout(true, true).row.h == doctest::Approx(48));      // pad mode keeps them comfortable
  // A settings row is no table row: its height stays.
  PageView menu = loaded("graceui", "graceui.menu");
  menu.set_compact_rows(true);
  DisplayList list;
  menu.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  CHECK(menu.bounds_of("setting:ui.menu.theme").row.h >= 48);
}

TEST_CASE("the backdrop over the game: the dimming scrim, or ground.0 when opaque (D26, D321)") {
  PageView menu = loaded("graceui", "graceui.menu");
  const auto first_fill = [&](bool opaque) {
    menu.set_opaque_backdrop(opaque);
    DisplayList list;
    menu.layout(Viewport{3440, 1440, 1.0f}, test::fonts(), list);
    const std::string dump = list.dump();
    return dump.substr(0, dump.find('\n'));
  };
  CHECK(first_fill(false).find("scrim") != std::string::npos);
  const std::string opaque = first_fill(true);
  CHECK(opaque.find("ground.0") != std::string::npos);
  CHECK(opaque.find("3440x1440") != std::string::npos);
  // The menu's own Screen section holds the three settings that choose it.
  DisplayList list;
  menu.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  for (const char* key : {"setting:ui.hdr", "setting:ui.paper_white_nits", "setting:ui.menu.backdrop"}) {
    CAPTURE(key);
    CHECK(menu.bounds_of(key).row.h > 0);
  }
}

TEST_CASE("under 1100 px of menu width the rail collapses to its marks; the open category's pages in a flyout (§3.13, D294)") {
  PageView view = loaded("demo", "demo.lamps");
  DisplayList list;
  const Viewport narrow{1024, 768, 1.5f};  // 683 px of menu width at its scale
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
  CHECK_FALSE(view.rail_collapsed());
  view.layout(narrow, test::fonts(), list);
  REQUIRE(view.rail_collapsed());
  const float rail_w = std::round(56 * 1.5f);
  const PageView::Bounds records = view.bounds_of("rail:records");
  CHECK(records.row.w == doctest::Approx(rail_w));
  CHECK(records.row.x == doctest::Approx(0));
  // The space's name by its first letter; no page row while focus is on the page.
  CHECK(list.dump().find("glyphs 1 \"D\"") != std::string::npos);
  CHECK(view.bounds_of("rail:demo.lamps").row.w == 0);
  // Back to the rail: focus on the open page, its category's pages in the flyout beside the rail, under its name.
  press(view, Key::back);
  REQUIRE(view.scope() == Scope::rail);
  CHECK(view.focused() == "rail:demo.lamps");
  view.layout(narrow, test::fonts(), list);
  const PageView::Bounds lamps = view.bounds_of("rail:demo.lamps");
  CHECK(lamps.row.x == doctest::Approx(rail_w));
  CHECK(lamps.row.w == doctest::Approx(std::round(240 * 1.5f)));
  CHECK(view.bounds_of("rail:demo.log").row.w > 0);
  CHECK(list.dump().find("\"Records\"") != std::string::npos);  // the flyout's title
  // ↑ walks the flyout as the rail's own order: Log, then the category's mark, where the flyout stays and no tag shows.
  while (view.focused() != "rail:records") {
    press(view, Key::up);
  }
  view.layout(narrow, test::fonts(), list);
  CHECK(view.bounds_of("rail:demo.log").row.w > 0);
  // Up to Lanterns, a closed category: the flyout goes, and the mark's name shows in a tag beside it.
  press(view, Key::up);
  REQUIRE(view.focused() == "rail:lanterns");
  view.layout(narrow, test::fonts(), list);
  CHECK(view.bounds_of("rail:demo.log").row.w == 0);
  CHECK(list.dump().find("\"Lanterns\"") != std::string::npos);
  // A press on a flyout's page opens it.
  press(view, Key::down);
  view.layout(narrow, test::fonts(), list);
  const PageView::Bounds log = view.bounds_of("rail:demo.log");
  REQUIRE(log.row.w > 0);
  view.pointer(Pointer{Pointer::Kind::press, log.row.x + log.row.w / 2, log.row.y + log.row.h / 2, 0});
  CHECK(view.page() == "demo.log");
}

TEST_CASE("the map in game: nothing until published, then the relief under its texture, moved, turned, tilted and "
          "zoomed (D303, D305)") {
  PageView view = loaded("demo", "demo.map");
  DisplayList list;
  const auto lay = [&] { view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list); };
  const auto has = [&](std::string_view words) { return list.text.find(words) != std::string::npos; };
  const auto mesh = [&]() -> const Item* {
    for (const Item& item : list.items) {
      if (item.shape == Shape::mesh) {
        return &item;
      }
    }
    return nullptr;
  };
  constexpr float kDegree = 3.14159265358979f / 180;
  // Not published: nothing of it, nothing to compose, no stop (invariant 2).
  lay();
  CHECK(view.map_wants().empty());
  CHECK_FALSE(has("Drawing the map."));
  CHECK_FALSE(down_to(view, "map:isle"));
  // Published: the host is asked for it, and the block says it is drawing until the texture comes.
  view.set_topic("isle.revision", Json::object({{"rev", 1}, {"name", "The isle"}}));
  REQUIRE(view.map_wants().size() == 1);
  CHECK(view.map_wants()[0] == PageView::MapWant{"isle", 1});
  lay();
  CHECK(has("Drawing the map."));
  CHECK(mesh() == nullptr);
  // The texture and its land, a hill 8 km across: the whole of it from straight above, north up, a line saying so.
  auto land = std::make_shared<ReliefField>();
  land->columns = 33;
  land->rows = 33;
  land->metres_w = 8000;
  land->metres_h = 8000;
  for (std::uint32_t j = 0; j < 33; ++j) {
    for (std::uint32_t i = 0; i < 33; ++i) {
      const float d = std::hypot(static_cast<float>(i) - 16, static_cast<float>(j) - 16) / 16;
      land->samples.push_back(std::max(0.0f, 300 * (1 - d)));
    }
  }
  land->top = 300;
  view.set_map_texture("isle", PageView::MapTexture{PageView::MapPicture::ready, 77, 2048, 2048, 1, land});
  lay();
  const Item* drawn = mesh();
  REQUIRE(drawn != nullptr);
  CHECK(drawn->texture == 77);
  CHECK(drawn->index_count > 0);
  CHECK(drawn->clip > 1);  // its own clip, the frame within the page
  CHECK(list.clips[drawn->clip].w <= drawn->rect.w);
  CHECK(has("Facing north, from straight above. The whole map."));
  const Rect frame = drawn->rect;
  const Orbit home = view.map_view("isle");
  CHECK(home.x == doctest::Approx(4000));
  // One stop: Enter begins moving it; then the keys pan, turn, tilt and zoom it, R brings it home, Esc ends it.
  for (int i = 0; i < 64 && view.focused() != "map:isle"; ++i) {
    press(view, Key::up);  // the test's look for it above left focus at the page's foot
  }
  REQUIRE(view.focused() == "map:isle");
  lay();
  CHECK(has("Move the map"));
  press(view, Key::activate);
  CHECK(view.moving_map() == "isle");
  lay();
  CHECK(has("Turn"));
  CHECK(has("Tilt"));
  CHECK(has("Whole map"));
  view.set_pad_mode(true);  // a pad's whole map is X, the reset key's button, never the keyboard's R (GraceUI 0.2.107)
  lay();
  CHECK(view.footer().find("X  Whole map") != std::string::npos);
  CHECK(view.footer().find("R  Whole map") == std::string::npos);
  view.set_pad_mode(false);
  lay();
  press(view, Key::next_page);
  CHECK(view.map_zoom("isle") == doctest::Approx(1.25));
  for (int i = 0; i < 6; ++i) {
    press(view, Key::next_tab);  // E: 15° a press
  }
  CHECK(view.map_view("isle").yaw == doctest::Approx(90 * kDegree));
  for (int i = 0; i < 4; ++i) {
    view.input(Input{Key::down, true});  // Shift+↓: 10° nearer the horizon a press
  }
  CHECK(view.map_view("isle").pitch == doctest::Approx(40 * kDegree));
  press(view, Key::scroll_down);  // the right stick tilts too, to 60° at most
  press(view, Key::scroll_down);
  press(view, Key::scroll_down);
  CHECK(view.map_view("isle").pitch == doctest::Approx(kReliefPitchMax));
  view.input(Input{Key::up, true});
  CHECK(view.map_view("isle").pitch == doctest::Approx(50 * kDegree));
  lay();
  CHECK(has("Facing east, tilted 50°. Zoomed in 1.3 times."));
  const float south = view.map_view("isle").z;
  press(view, Key::right);  // facing east, the right is south
  CHECK(view.map_view("isle").z > south);
  CHECK(view.focused() == "map:isle");  // the keys moved the map, not focus
  press(view, Key::reset);
  CHECK(view.map_view("isle") == home);
  press(view, Key::back);
  CHECK(view.moving_map().empty());
  CHECK(view.focused() == "map:isle");  // done: focus stays on the map
  // The wheel zooms about the pointer, with no need to begin: the land under it stays under it.
  lay();
  view.pointer(Pointer{Pointer::Kind::wheel, frame.x + frame.w * 0.75f, frame.y + frame.h * 0.5f, 1});
  CHECK(view.map_zoom("isle") == doctest::Approx(1.25));
  CHECK(view.map_view("isle").x > home.x);
  // The left button drags the land: up, and the land further south comes into the frame.
  lay();
  const float before = view.map_view("isle").z;
  view.pointer(Pointer{Pointer::Kind::press, frame.x + frame.w / 2, frame.y + frame.h / 2, 0});
  view.pointer(Pointer{Pointer::Kind::move, frame.x + frame.w / 2, frame.y + frame.h / 2 - 100, 0});
  view.pointer(Pointer{Pointer::Kind::release, frame.x + frame.w / 2, frame.y + frame.h / 2 - 100, 0});
  CHECK(view.map_view("isle").z > before + 100);
  // The right button turns it across and tilts it down, half a degree a pixel.
  view.pointer(Pointer{Pointer::Kind::press, frame.x + 200, frame.y + 200, 0, 1});
  view.pointer(Pointer{Pointer::Kind::move, frame.x + 300, frame.y + 240, 0});
  view.pointer(Pointer{Pointer::Kind::release, frame.x + 300, frame.y + 240, 0, 1});
  CHECK(view.map_view("isle").yaw == doctest::Approx(50 * kDegree));
  CHECK(view.map_view("isle").pitch == doctest::Approx(20 * kDegree));
  // The wheel held moves the land as the left button does (D509), and is no click.
  const auto turned = view.map_view("isle");
  view.pointer(Pointer{Pointer::Kind::press, frame.x + frame.w / 2, frame.y + frame.h / 2, 0, kButtonWheel});
  view.pointer(Pointer{Pointer::Kind::move, frame.x + frame.w / 2 + 60, frame.y + frame.h / 2, 0});
  view.pointer(Pointer{Pointer::Kind::release, frame.x + frame.w / 2 + 60, frame.y + frame.h / 2, 0, kButtonWheel});
  CHECK(view.map_view("isle").yaw == turned.yaw);
  CHECK(view.map_view("isle").pitch == turned.pitch);
  CHECK((view.map_view("isle").x != turned.x || view.map_view("isle").z != turned.z));
  // The right button anywhere else does nothing.
  press(view, Key::up);
  const std::string elsewhere = view.focused();
  view.pointer(Pointer{Pointer::Kind::press, 5, 5, 0, 1});
  view.pointer(Pointer{Pointer::Kind::release, 5, 5, 0, 1});
  CHECK(view.focused() == elsewhere);
  // The close routine ends moving; a texture that cannot be had says where the map is shown.
  while (view.focused() != "map:isle") {
    press(view, Key::down);
  }
  press(view, Key::activate);
  CHECK(view.moving_map() == "isle");
  view.cancel_confirmation();
  CHECK(view.moving_map().empty());
  view.set_map_texture("isle", PageView::MapTexture{PageView::MapPicture::unavailable, 0, 0, 0, 1, nullptr});
  lay();
  CHECK(mesh() == nullptr);
  CHECK(has("Shown in the browser view."));
}

TEST_CASE("the map's layers in game: drawn over the relief, the legend, the timeline, the walk and a lamp's detail "
          "(D312)") {
  PageView view = loaded("demo", "demo.map");
  DisplayList list;
  const auto lay = [&] { view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list); };
  const auto has = [&](std::string_view words) { return list.text.find(words) != std::string::npos; };
  const auto watched = [&](std::string_view topic) {
    const std::vector<std::string> topics = view.component_topics();
    return std::find(topics.begin(), topics.end(), topic) != topics.end();
  };
  // The isle published, and its land: a low hill under the whole map.
  view.set_topic("isle.revision", Json::object({{"rev", 1}, {"name", "The isle"}}));
  auto land = std::make_shared<ReliefField>();
  land->columns = 33;
  land->rows = 33;
  land->metres_w = 8000;
  land->metres_h = 8000;
  land->samples.assign(33 * 33, 20.0f);
  land->top = 20;
  view.set_map_texture("isle", PageView::MapTexture{PageView::MapPicture::ready, 77, 2048, 2048, 1, land});
  lay();
  // Its layers' topics and its time now are watched; none published, nothing of them drawn and no legend (invariant 2).
  CHECK(watched("isle.lanterns"));
  CHECK(watched("isle.walk"));
  CHECK(watched("isle.now"));
  CHECK_FALSE(watched("isle.walk_part/first-evening"));  // its parts come with the walk's own topic
  CHECK(view.map_items_drawn("isle").empty());
  CHECK_FALSE(has("The keepers' walk"));  // the legend's words (the setting says "Show the keepers' walk")
  CHECK_FALSE(has("The lamp chosen"));  // a chosen item's detail waits for a choice (D215, D312)
  // Published: every layer but the walk, which its setting opens hidden; its parts are watched now.
  with_fixture_topics(view, "demo");
  view.set_map_texture("isle", PageView::MapTexture{PageView::MapPicture::ready, 77, 2048, 2048, 1, land});
  lay();
  CHECK(watched("isle.walk_part/first-evening"));
  const std::vector<std::string> drawn = view.map_items_drawn("isle");
  const auto drew = [&](std::string_view item) { return std::find(drawn.begin(), drawn.end(), item) != drawn.end(); };
  CHECK(drew("harbour/harbour"));
  CHECK(drew("lanterns/harbour-mouth"));
  CHECK(drew("lanterns/old-crane"));
  CHECK(drew("names/high-moor"));
  CHECK_FALSE(drew("walk/to-the-north"));
  CHECK(std::any_of(list.items.begin(), list.items.end(), [](const Item& i) { return i.shape == Shape::polygon; }));
  CHECK(has("Lanterns"));
  CHECK(has("The keepers' walk"));
  CHECK(has("Up to"));
  CHECK(has("Now"));
  CHECK_FALSE(has("The lamp chosen"));
  // The legend: Enter on the walk's entry shows it for the moment; the space is not told.
  const auto to = [&](std::string_view id) {
    for (int i = 0; i < 64 && view.focused() != id; ++i) {
      press(view, Key::up);
    }
    for (int i = 0; i < 64 && view.focused() != id; ++i) {
      press(view, Key::down);
    }
    return view.focused() == id;
  };
  REQUIRE(to("map-layer:isle/walk"));
  const Action shown = press(view, Key::activate);
  CHECK(shown.kind == Action::Kind::none);
  CHECK(view.focused() == "map-layer:isle/walk");
  lay();
  const std::vector<std::string> with_walk = view.map_items_drawn("isle");
  CHECK(std::find(with_walk.begin(), with_walk.end(), "walk/round-the-harbour") != with_walk.end());
  CHECK(std::find(with_walk.begin(), with_walk.end(), "walk/to-the-north") != with_walk.end());
  // The timeline: ← steps it back from now, a twentieth of its span; the later items go.
  REQUIRE(to("map-time:isle"));
  for (int i = 0; i < 12; ++i) {
    press(view, Key::left);
  }
  lay();
  CHECK(has("of play"));
  const std::vector<std::string> earlier = view.map_items_drawn("isle");
  CHECK(std::find(earlier.begin(), earlier.end(), "lanterns/north-light") == earlier.end());
  CHECK(std::find(earlier.begin(), earlier.end(), "lanterns/harbour-mouth") != earlier.end());
  for (int i = 0; i < 30; ++i) {
    press(view, Key::right);
  }
  lay();
  CHECK(has("Now"));
  // The walk: Enter on the map, F to the item nearest the middle, the arrows on to the harbour-mouth lamp.
  REQUIRE(to("map:isle"));
  press(view, Key::activate);
  REQUIRE(view.moving_map() == "isle");
  lay();
  press(view, Key::find);
  lay();
  CHECK(view.map_walk_item("isle") == "names/high-moor");
  CHECK(has("Names: The high moor"));
  for (int i = 0; i < 8 && view.map_walk_item("isle") != "lanterns/harbour-mouth"; ++i) {
    press(view, Key::down);
    lay();
  }
  REQUIRE(view.map_walk_item("isle") == "lanterns/harbour-mouth");
  CHECK(has("Lanterns: The harbour-mouth lamp, behind its green glass"));
  // Enter: its detail, the lamp family's member, drawn by the page's block bound to it.
  press(view, Key::activate);
  CHECK(view.map_chosen_item() == "lanterns/harbour-mouth");
  CHECK(watched("lantern.lamp/harbour-mouth"));
  lay();
  CHECK(has("The lamp chosen"));
  CHECK(has("Green, for the harbour mouth"));
  // Esc: back to moving the map; again, done.
  press(view, Key::back);
  CHECK(view.map_walk_item("isle").empty());
  CHECK(view.moving_map() == "isle");
  press(view, Key::back);
  CHECK(view.moving_map().empty());
  CHECK(view.focused() == "map:isle");
}

TEST_CASE("a map's layer published again before the next layout: input in between reaches none of the old items "
          "(the map review, GraceUI 0.2.106)") {
  PageView view = loaded("demo", "demo.map");
  DisplayList list;
  const auto lay = [&] { view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list); };
  auto land = std::make_shared<ReliefField>();
  land->columns = 33;
  land->rows = 33;
  land->metres_w = 8000;
  land->metres_h = 8000;
  land->samples.assign(33 * 33, 20.0f);
  land->top = 20;
  with_fixture_topics(view, "demo");
  view.set_topic("isle.revision", Json::object({{"rev", 1}, {"name", "The isle"}}));
  view.set_map_texture("isle", PageView::MapTexture{PageView::MapPicture::ready, 77, 2048, 2048, 1, land});
  lay();
  for (int i = 0; i < 64 && view.focused() != "map:isle"; ++i) {
    press(view, Key::up);
  }
  for (int i = 0; i < 64 && view.focused() != "map:isle"; ++i) {
    press(view, Key::down);
  }
  REQUIRE(view.focused() == "map:isle");
  press(view, Key::activate);
  REQUIRE(view.moving_map() == "isle");
  lay();
  // The walk on a lamp, then the lanterns' layer emptied, and the walk stepped and its item chosen before a layout:
  // the placement of the old items is not read against the new (ASan's build would see it read past the end).
  press(view, Key::find);
  lay();
  for (int i = 0; i < 8 && !view.map_walk_item("isle").starts_with("lanterns/"); ++i) {
    press(view, Key::down);
    lay();
  }
  REQUIRE(view.map_walk_item("isle").starts_with("lanterns/"));
  view.set_topic("isle.lanterns", Json::object({{"items", Json::array()}}));
  press(view, Key::down);
  press(view, Key::right);
  press(view, Key::activate);
  view.pointer(Pointer{Pointer::Kind::press, 960, 540});
  view.pointer(Pointer{Pointer::Kind::release, 960, 540});
  lay();
  CHECK(list.text.find("Lanterns:") == std::string::npos);  // the walk's lamp gone: nothing said of it
  for (const std::string& item : view.map_items_drawn("isle")) {
    CHECK_FALSE(item.starts_with("lanterns/"));
  }
}

TEST_CASE("the map's marks in game from the atlas: every mark its icon and still glow, a quad each, the glow at "
          "its level (D313, D314)") {
  PageView view = loaded("demo", "demo.map");
  view.set_topic("isle.revision", Json::object({{"rev", 1}, {"name", "The isle"}}));
  auto land = std::make_shared<ReliefField>();
  land->columns = 33;
  land->rows = 33;
  land->metres_w = 8000;
  land->metres_h = 8000;
  land->samples.assign(33 * 33, 20.0f);
  land->top = 20;
  with_fixture_topics(view, "demo");
  view.set_map_texture("isle", PageView::MapTexture{PageView::MapPicture::ready, 77, 2048, 2048, 1, land});
  // A table as the host's bake fills it: each sprite its own part of the atlas.
  MapSprites sprites;
  sprites.texture = test::kAtlas;
  for (std::size_t size = 0; size < kMapSizes; ++size) {
    for (std::size_t d = 0; d < kMapDiscs; ++d) {
      const float u = 0.1f * static_cast<float>(size) + 0.01f * static_cast<float>(d);
      sprites.discs[size][d] = MapSpriteUv{Rect{u, 0.5f, 0.01f, 0.01f}, 12, 11};
    }
    for (std::size_t i = 0; i < kMapIcons; ++i) {
      const float u = 0.1f * static_cast<float>(size) + 0.005f * static_cast<float>(i);
      sprites.icons[size][i] = MapSpriteUv{Rect{u, 0.6f, 0.005f, 0.01f}, 8, 7};
    }
  }
  Fonts fonts = test::fonts();
  fonts.map_sprites = &sprites;
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.0f}, fonts, list);
  const std::vector<std::string> drawn = view.map_items_drawn("isle");
  const auto lanterns = std::count_if(drawn.begin(), drawn.end(), [](const std::string& id) {
    return id.starts_with("lanterns/");
  });
  REQUIRE(lanterns >= 2);
  const auto uses = [&](const Rect& uv) {
    return std::count_if(list.items.begin(), list.items.end(),
                         [&](const Item& i) { return i.shape == Shape::sprite && i.uv == uv; });
  };
  const std::size_t normal = static_cast<std::size_t>(MapItemSize::normal);
  // A sprite's uses at every size (the fixture's lanterns are of more than one).
  const auto icon_uses = [&](grace::protocol::Icon icon) {
    std::ptrdiff_t n = 0;
    for (std::size_t size = 0; size < kMapSizes; ++size) {
      n += uses(sprites.icons[size][static_cast<std::size_t>(icon)].uv);
    }
    return n;
  };
  const auto disc_uses = [&](MapDisc d) {
    std::ptrdiff_t n = 0;
    for (std::size_t size = 0; size < kMapSizes; ++size) {
      n += uses(sprites.discs[size][static_cast<std::size_t>(d)].uv);
    }
    return n;
  };
  CHECK(icon_uses(grace::protocol::Icon::lamp) == lanterns);  // every lantern its lamp, not the walk's item's alone
  CHECK(disc_uses(MapDisc::glow) == lanterns);
  CHECK(disc_uses(MapDisc::glow_lit) == 0);
  // A sprite is drawn for its own radius at any scale: a normal mark's disc, 11 px at scale 1, 2 x 12 px square.
  const auto tone = std::find_if(list.items.begin(), list.items.end(), [&](const Item& i) {
    return i.shape == Shape::sprite && i.uv == sprites.discs[normal][static_cast<std::size_t>(MapDisc::tone)].uv;
  });
  REQUIRE(tone != list.items.end());
  CHECK(tone->rect.w == doctest::Approx(24));
  CHECK(tone->texture == test::kAtlas);
  CHECK(list.dump().find("sprite ") != std::string::npos);
  // The walk's item: its glow lit, its focus ring.
  const auto to_map = [&] {
    for (int i = 0; i < 64 && view.focused() != "map:isle"; ++i) {
      press(view, Key::up);
    }
    return view.focused() == "map:isle";
  };
  REQUIRE(to_map());
  press(view, Key::activate);
  REQUIRE(view.moving_map() == "isle");
  view.layout(Viewport{1920, 1080, 1.0f}, fonts, list);
  press(view, Key::find);
  view.layout(Viewport{1920, 1080, 1.0f}, fonts, list);
  for (int i = 0; i < 8 && view.map_walk_item("isle") != "lanterns/harbour-mouth"; ++i) {
    press(view, Key::down);
    view.layout(Viewport{1920, 1080, 1.0f}, fonts, list);
  }
  REQUIRE(view.map_walk_item("isle") == "lanterns/harbour-mouth");
  CHECK(disc_uses(MapDisc::glow_lit) == 1);
  CHECK(disc_uses(MapDisc::glow) == lanterns - 1);
  CHECK(icon_uses(grace::protocol::Icon::lamp) == lanterns);
  // The glow's level (D314), from the setting the map's `glow` names: soft draws it at half its alpha, off not at all,
  // at the walk too; the walk's focus ring stays.
  const auto glows = [&] {
    std::vector<std::uint8_t> out;
    for (const Item& i : list.items) {
      for (std::size_t size = 0; size < kMapSizes; ++size) {
        for (const MapDisc d : {MapDisc::glow, MapDisc::glow_lit}) {
          if (i.shape == Shape::sprite && i.uv == sprites.discs[size][static_cast<std::size_t>(d)].uv) {
            out.push_back(i.alpha);
          }
        }
      }
    }
    return out;
  };
  const auto ringed = [&] {
    return std::any_of(list.items.begin(), list.items.end(), [](const Item& i) {
      return i.shape == Shape::stroke && i.colour == grace::tokens::Colour::gold_hi;
    });
  };
  CHECK(glows() == std::vector<std::uint8_t>(static_cast<std::size_t>(lanterns), 255));
  view.set_values(Json::object({{"isle.glow", "soft"}}));
  view.layout(Viewport{1920, 1080, 1.0f}, fonts, list);
  CHECK(glows() == std::vector<std::uint8_t>(static_cast<std::size_t>(lanterns), 128));
  view.set_values(Json::object({{"isle.glow", "off"}}));
  view.layout(Viewport{1920, 1080, 1.0f}, fonts, list);
  CHECK(glows().empty());
  CHECK(ringed());
  CHECK(icon_uses(grace::protocol::Icon::lamp) == lanterns);
  view.set_values(Json::object({{"isle.glow", "full"}}));
  // At twice the scale the same sprites are drawn twice as large.
  view.layout(Viewport{1920, 1080, 2.0f}, fonts, list);
  const auto large = std::find_if(list.items.begin(), list.items.end(), [&](const Item& i) {
    return i.shape == Shape::sprite && i.uv == sprites.discs[normal][static_cast<std::size_t>(MapDisc::tone)].uv;
  });
  REQUIRE(large != list.items.end());
  CHECK(large->rect.w == doctest::Approx(48));
}

TEST_CASE("opened by a page key, focus lands on the page's map once it is published, unless a key moved it (D306)") {
  PageView view = loaded("demo", "demo.map");
  view.focus_map_on_open();
  CHECK(view.focused() != "map:isle");  // not published: no stop yet
  view.set_topic("isle.revision", Json::object({{"rev", 1}}));
  CHECK(view.focused() == "map:isle");
  // Opened again, and a key moves focus before the map is there: the key's choice stands.
  PageView moved = loaded("demo", "demo.map");
  moved.focus_map_on_open();
  const std::string before = moved.focused();
  press(moved, Key::down);
  const std::string chosen = moved.focused();
  moved.set_topic("isle.revision", Json::object({{"rev", 1}}));
  CHECK(moved.focused() == chosen);
  CHECK(before != "map:isle");
}

TEST_CASE("a page that starts with a graph waits for it at its top, not scrolled down to a setting below it, and focus "
          "lands on the graph as it comes, unless the player moved first (D381)") {
  // The demo's year with a setting far below its graph, as EldenNet's Journey has.
  const auto year = [](bool setting_first) {
    return loaded_changed("demo", "demo.year", [&](Json& pages) {
      Json& sections = page_of(pages, "demo.year")["sections"];
      Json& home = page_of(pages, "demo.behaviour")["tabs"];
      Json setting = home[1]["sections"][0];  // Rhythm, with its settings, moved to the year
      home[1]["sections"][0]["blocks"][0]["keys"] = Json::array();
      setting["id"] = "below";
      sections.insert(setting_first ? sections.begin() : sections.end(), setting);
    });
  };
  const auto top_of = [](PageView& view) {
    DisplayList list;
    view.layout(Viewport{1280, 720, 1.25f}, test::fonts(), list);
    const Item* title = item_with(list, view.space_pages().pages.empty() ? "" : "The year");
    return title != nullptr ? title->rect.y : -1.0f;
  };
  const Json body = Json::parse(R"({"nodes": [{"id": "a", "kind": "event", "label": "One", "t": 1},
    {"id": "b", "kind": "event", "label": "Two", "t": 2}], "links": []})");
  // The year is its season's (D365): the season first, then that season's graph.
  const auto publish = [&](PageView& to) {
    to.set_topic("lantern.seasons", Json::parse(R"({"choices": [{"id": "winter", "label": "Winter"}], "current": "winter"})"));
    to.set_topic("lantern.year/winter", body);
  };
  PageView view = year(false);
  CHECK(view.focused().rfind("section:", 0) == 0);
  const float opened = top_of(view);
  CHECK(opened > 0);  // the page's title is on the display: not scrolled
  publish(view);
  CHECK(view.focused() == "graph:year");
  CHECK(top_of(view) > -40);  // still at its top, or as little down as shows the whole graph
  const PageView::Bounds graph = view.bounds_of("graph:year");
  CHECK(graph.row.h > 0);
  CHECK(graph.row.y > 0);
  CHECK(graph.row.bottom() <= 720);
  // Turned to, by Page Down, as opened: the same.
  PageView turned = year(false);
  REQUIRE(turned.open("demo.map"));
  press(turned, Key::next_page);
  REQUIRE(turned.page() == "demo.year");
  CHECK(turned.focused().rfind("section:", 0) == 0);
  publish(turned);
  CHECK(turned.focused() == "graph:year");
  // A key pressed first: the player's own place stands.
  PageView moved = year(false);
  press(moved, Key::down);
  const std::string chosen = moved.focused();
  publish(moved);
  CHECK(moved.focused() == chosen);
  // So does a page read on with the wheel.
  PageView read = year(false);
  (void)top_of(read);
  read.pointer(Pointer{Pointer::Kind::wheel, 600, 400, -1});
  const std::string label = read.focused();
  publish(read);
  CHECK(read.focused() == label);
  // A setting above the graph is the first control, as on any page.
  PageView below = year(true);
  const std::string first = below.focused();
  CHECK(first.rfind("setting:", 0) == 0);
  publish(below);
  CHECK(below.focused() == first);
}

namespace {

// The first text item drawing `words`, or the list's size.
std::size_t index_of(const DisplayList& list, std::string_view words) {
  for (std::size_t i = 0; i < list.items.size(); ++i) {
    const Item& item = list.items[i];
    if (item.shape == Shape::text && std::string_view(list.text).substr(item.text_first, item.text_size) == words) {
      return i;
    }
  }
  return list.items.size();
}

bool in_run(const DisplayList& list, std::size_t item, std::uint32_t first, std::uint32_t end) {
  return item < list.items.size() && item >= first && item < end;
}

}  // namespace

TEST_CASE("what opens in game is marked to fade in: a row's drawer, a section's body, the Quick switches (D325)") {
  PageView view = loaded("demo", "demo.keepers");
  view.set_topic("lantern.keepers", Json::parse(R"({"columns": [{"id": "name", "label": "Keeper"},
    {"id": "notes", "label": "Notes", "drawer": true}],
    "rows": [{"id": "k1", "name": "Orla Venn", "notes": "Keeps the north light."}]})"));
  DisplayList list;
  const auto lay = [&] { view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list); };
  lay();
  const std::uint64_t serial = list.reveal_serial;
  CHECK(list.reveal_end == list.reveal_first);  // nothing opened yet
  REQUIRE(move_to(view, "drawer:lantern.keepers/k1"));
  press(view, Key::activate);
  lay();
  CHECK(list.reveal_serial == serial + 1);
  CHECK(in_run(list, index_of(list, "Keeps the north light."), list.reveal_first, list.reveal_end));
  CHECK_FALSE(in_run(list, index_of(list, "Orla Venn"), list.reveal_first, list.reveal_end));  // its row stays
  lay();  // laid out again, the same opening: the same serial, so no second fade
  CHECK(list.reveal_serial == serial + 1);
  press(view, Key::activate);  // closed: nothing to mark
  lay();
  CHECK(list.reveal_end == list.reveal_first);
  CHECK(list.reveal_serial == serial + 1);  // a close is no opening

  // A section's body, opened with Enter: its words in the run, its head and its card's ground outside it.
  PageView log = loaded("demo", "demo.log");
  while (log.focused() != "section:journal") {
    press(log, Key::down);
  }
  press(log, Key::activate);
  log.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  REQUIRE(list.reveal_end > list.reveal_first);
  for (std::uint32_t i = list.reveal_first; i < list.reveal_end; ++i) {
    CHECK_FALSE((list.items[i].shape == Shape::fill && list.items[i].colour == grace::tokens::Colour::ground_2));
  }
  const std::uint64_t opened = list.reveal_serial;
  press(log, Key::activate);  // collapsed again: nothing marked, and opening it again is a new opening
  log.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  CHECK(list.reveal_end == list.reveal_first);
  press(log, Key::activate);
  log.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  CHECK(list.reveal_serial == opened + 1);
  CHECK(list.reveal_end > list.reveal_first);

  // The Quick switches menu, over the page.
  PageView quick = loaded("demo", "demo.overview");
  press(quick, Key::quick);
  REQUIRE(quick.quick_open());
  quick.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  CHECK(list.reveal_end > list.reveal_first);
  CHECK(list.reveal_end <= list.items.size());
}

TEST_CASE("a live feed's new rows in game: each arrival tinted under its rows until its second and fade end (D325)") {
  PageView view = loaded("demo", "demo.log");
  DisplayList list;
  const auto lay = [&] { view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list); };
  const auto rows = [&](int n) {
    Json all = Json::array();
    for (int i = 1; i <= n; ++i) {
      all.push_back({{"seq", i}, {"time", "19:0" + std::to_string(i % 10)}, {"line", "Line " + std::to_string(i)},
                     {"level", "info"}});
    }
    view.set_topic("lantern.log", Json::object({{"rows", all}}));
  };
  view.tick(500);
  lay();
  view.tick(750);  // what the page draws and nobody published: its moment over (D437)
  view.tick(1000);
  rows(2);
  lay();
  CHECK(list.tint_count == 0);  // what it held when first drawn is not new
  CHECK_FALSE(view.timed());
  rows(4);
  lay();
  REQUIRE(list.tint_count == 1);
  const Item& tint = list.items[list.tints[0].item];
  CHECK(tint.shape == Shape::fill);
  CHECK(tint.colour == grace::tokens::Colour::tint_select);
  CHECK(list.tints[0].born_ms == 1000);
  // Under the new rows' words, drawn before them; not under the old rows'.
  const std::size_t three = index_of(list, "Line 3");
  const std::size_t four = index_of(list, "Line 4");
  const std::size_t one = index_of(list, "Line 1");
  REQUIRE(three < list.items.size());
  REQUIRE(four < list.items.size());
  REQUIRE(one < list.items.size());
  CHECK(list.tints[0].item < four);
  const auto under = [&](std::size_t words) {
    const Rect& r = list.items[words].rect;
    return r.y >= tint.rect.y && r.bottom() <= tint.rect.bottom() + 1;
  };
  CHECK(under(three));
  CHECK(under(four));
  CHECK_FALSE(under(one));
  // The host wakes when it ends, and the list drops it then.
  CHECK(view.timed());
  CHECK(view.next_due() == 1000 + 1300);
  CHECK_FALSE(view.tick(2299));
  lay();
  CHECK(list.tint_count == 1);
  CHECK(view.tick(2300));
  lay();
  CHECK(list.tint_count == 0);
  CHECK_FALSE(view.timed());
  // Two arrivals a little apart: two tints, each its own birth.
  rows(5);
  lay();
  view.tick(2500);
  rows(6);
  lay();
  REQUIRE(list.tint_count == 2);
  CHECK(list.tints[0].born_ms != list.tints[1].born_ms);
  // Reduce motion: none drawn. The menu opened again, or another page: nothing it holds is new.
  view.set_reduce_motion(true);
  lay();
  CHECK(list.tint_count == 0);
  view.set_reduce_motion(false);
  view.forget_feeds();
  lay();
  CHECK(list.tint_count == 0);
  rows(7);
  lay();
  CHECK(list.tint_count == 1);
  // A feed a layout does not draw forgets its rows, as the browser's does unmounted: what came while Reduce motion was
  // on is not new once it is off; only what comes after.
  view.set_reduce_motion(true);
  lay();
  rows(9);
  lay();
  view.set_reduce_motion(false);
  lay();
  CHECK(list.tint_count == 0);
  rows(10);
  lay();
  CHECK(list.tint_count == 1);
}

TEST_CASE("a slider's typed entry from a pad, where Steam's keyboard can show: A opens it, its footer says so (D326)") {
  PageView view = loaded("graceui", "graceui.menu");
  REQUIRE(move_to(view, "setting:ui.scale"));
  view.set_pad_keyboard(true);
  view.set_pad_mode(true);
  DisplayList list;
  view.layout(Viewport{}, test::fonts(), list);
  CHECK(view.footer().find("Type") != std::string::npos);
  CHECK(view.input(Input{Key::activate, false, true}).kind == Action::Kind::none);
  REQUIRE(view.editing());
  CHECK(view.edit_number());  // the host opens Steam's keyboard in its numeric mode for it
  view.layout(Viewport{}, test::fonts(), list);
  CHECK(view.edit_box().w > 0);
  // The host's Escape, when Steam declined after all: the entry dropped, the value as it was.
  view.edit(PageView::EditInput{PageView::EditKey::escape});
  CHECK_FALSE(view.editing());
  CHECK(view.focused() == "setting:ui.scale");
  // A text setting's field is no number: Steam's keyboard opens for it in one line, as before (D275).
  PageView text = loaded("demo", "demo.behaviour");
  text.set_pad_keyboard(true);
  press(text, Key::next_tab);  // its Keeper tab
  press(text, Key::next_tab);
  REQUIRE(move_to(text, "setting:lantern.keeper"));
  text.input(Input{Key::activate, false, true});
  REQUIRE(text.editing());
  CHECK_FALSE(text.edit_number());
}

TEST_CASE("the graph in game: nothing until published, then its stops, its walk in time and along links, a node's "
          "card and a place's detail (D362)") {
  PageView view = loaded("demo", "demo.year");
  DisplayList list;
  const auto lay = [&] { view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list); };
  const auto has = [&](std::string_view words) { return list.text.find(words) != std::string::npos; };
  const auto to = [&](std::string_view name) {  // up, then down, as the page's focus may be past it
    for (int i = 0; i < 64 && view.focused() != name; ++i) {
      press(view, Key::up);
    }
    return view.focused() == name || down_to(view, name);
  };
  // Not published: nothing of it, no stop (invariant 2).
  lay();
  CHECK_FALSE(to("graph:year"));
  with_fixture_topics(view, "demo");
  lay();
  // Its stops: the graph, its legend's five kinds (the talks off at first), and its range's two ends, as the browser's.
  REQUIRE(to("graph:year"));
  const std::vector<PageView::Element> stops = view.structure();
  std::vector<std::string> names;
  for (const PageView::Element& e : stops) {
    if (e.name.starts_with("graph")) {
      names.push_back(e.name + "\t" + e.label + "\t" + e.value);
    }
  }
  // Its chains' rows (1.30, proposal 0021): one a keeper, in the order of their first steps, none framed.
  REQUIRE(names.size() == 20);
  for (std::size_t i = 1; i <= 12; ++i) {
    CHECK(names[i].starts_with("graph-chain:year/keeper.person-"));
    CHECK(names[i].ends_with("\tOff"));
  }
  CHECK(names[1] == "graph-chain:year/keeper.person-00\tOrla Venn\tOff");
  names.erase(names.begin() + 1, names.begin() + 13);
  CHECK(names == std::vector<std::string>{"graph:year\t\t", "graph-kind:year/event\tEvents\tOn",
                                          "graph-kind:year/person\tPeople\tOn", "graph-kind:year/story\tStories\tOn",
                                          "graph-kind:year/place\tPlaces\tOn", "graph-kind:year/talk\tTalks\tOff",
                                          "graph-from:year\tFrom\t0 s of play",
                                          "graph-to:year\tTo\t3 h 41 min of play"});
  CHECK_FALSE(has("The lamp chosen"));  // no place chosen yet: its detail's section waits (D312)
  // Enter explores it: → through the shown things in time, the talks skipped.
  lay();
  CHECK(has("Explore the graph"));
  press(view, Key::activate);
  CHECK(view.exploring_graph() == "year");
  press(view, Key::right);
  CHECK(view.graph_status("year").starts_with("North light, Places, 0 s of play, "));
  press(view, Key::right);
  CHECK(view.graph_status("year").starts_with("Orla Venn, People, 2 min of play, "));
  CHECK(view.focused() == "graph:year");  // the keys walked the graph, not focus
  // Enter on a node with no detail: its card, with its tip and what it is linked to; Esc closes it.
  press(view, Key::activate);
  lay();
  CHECK(has("Met at North light"));
  CHECK(has("Linked to "));
  press(view, Key::back);
  lay();
  CHECK_FALSE(has("Met at North light"));
  // ↓ walks the focused node's links.
  press(view, Key::down);
  CHECK_FALSE(view.graph_status("year").starts_with("Orla Venn,"));
  // Esc lets the focus go; → begins again; the third shown is a place with a lamp, whose detail Enter opens.
  press(view, Key::back);
  CHECK(view.graph_status("year").empty());
  for (int i = 0; i < 3; ++i) {
    press(view, Key::right);
  }
  CHECK(view.graph_status("year").starts_with("Harbour wall, Places, 5 min of play, "));
  press(view, Key::activate);
  lay();
  CHECK(has("The lamp chosen"));
  CHECK(has("Green, for the harbour mouth"));
  // The camera's keys turn, tilt and zoom it; Esc twice lets the focus go and ends the exploring, focus kept.
  press(view, Key::next_tab);
  press(view, Key::next_page);
  press(view, Key::back);
  press(view, Key::back);
  CHECK(view.exploring_graph().empty());
  CHECK(view.focused() == "graph:year");
  // The legend: Enter adds the talks for the moment; the space is told nothing.
  REQUIRE(to("graph-kind:year/talk"));
  CHECK(view.input(Input{Key::activate}).kind == Action::Kind::none);
  bool talks_on = false;
  for (const PageView::Element& e : view.structure()) {
    talks_on = talks_on || (e.name == "graph-kind:year/talk" && e.value == "On");
  }
  CHECK(talks_on);
  // The range's start, a twentieth of the span a press.
  REQUIRE(to("graph-from:year"));
  press(view, Key::right);
  std::string from;
  for (const PageView::Element& e : view.structure()) {
    from = e.name == "graph-from:year" ? e.value : from;
  }
  CHECK(from == "11 min of play");
}

// The owner, 2026-12-27: "can you also add drag in any direction function when the mouse wheel is held down?"
TEST_CASE("a graph moves any way with the wheel held, or the right button; the left one turns it (D509)") {
  PageView view = loaded("demo", "demo.year");
  DisplayList list;
  const auto lay = [&] { view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list); };
  with_fixture_topics(view, "demo");
  lay();
  const Rect frame = view.graph_frame("year");
  REQUIRE(frame.w > 0);
  const float x = frame.x + frame.w / 2;
  const float y = frame.y + frame.h / 2;
  const auto drag = [&](std::uint8_t button, float dx, float dy) {
    view.pointer(Pointer{Pointer::Kind::press, x, y, 0, button});
    view.pointer(Pointer{Pointer::Kind::move, x + dx / 2, y + dy / 2, 0});
    view.pointer(Pointer{Pointer::Kind::move, x + dx, y + dy, 0});
    view.pointer(Pointer{Pointer::Kind::release, x + dx, y + dy, 0, button});
  };
  const GraphOrbit home = view.graph_view("year");
  // What lay in the middle follows the pointer, whichever way it goes, and the graph is neither turned nor zoomed.
  for (const std::uint8_t button : {kButtonWheel, kButtonRight}) {
    for (const auto& [dx, dy] : std::vector<std::pair<float, float>>{
             {90, 0}, {-90, 0}, {0, 60}, {0, -60}, {70, 50}, {-70, 50}, {70, -50}, {-70, -50}}) {
      const GraphOrbit from = view.graph_view("year");
      drag(button, dx, dy);
      const GraphOrbit to = view.graph_view("year");
      INFO("button ", int{button}, ", ", dx, " by ", dy);
      CHECK(to.yaw == doctest::Approx(from.yaw));
      CHECK(to.pitch == doctest::Approx(from.pitch));
      CHECK(to.distance == doctest::Approx(from.distance));
      const GraphProjection p = graph_projection(to, GraphExtent{10, 8}, frame);
      const GraphProjection::Point was = p.project(from.target[0], from.target[1], from.target[2]);
      CHECK(was.x == doctest::Approx(x + dx).epsilon(0.01));
      CHECK(was.y == doctest::Approx(y + dy).epsilon(0.01));
    }
  }
  // A press and release in one place moves nothing and opens nothing, whatever lies under it.
  const std::string said = view.graph_status("year");
  drag(kButtonWheel, 0, 0);
  CHECK(view.graph_status("year") == said);
  // The left button turns it, about the same place.
  const GraphOrbit before = view.graph_view("year");
  drag(kButtonLeft, 80, 0);
  CHECK(view.graph_view("year").yaw != before.yaw);
  CHECK(view.graph_view("year").target == before.target);
  // Another button during a drag is no drag of its own, and only the one that began it ends it.
  view.pointer(Pointer{Pointer::Kind::press, x, y, 0, kButtonWheel});
  view.pointer(Pointer{Pointer::Kind::press, x, y, 0, kButtonLeft});
  view.pointer(Pointer{Pointer::Kind::release, x, y, 0, kButtonLeft});
  const GraphOrbit held = view.graph_view("year");
  view.pointer(Pointer{Pointer::Kind::move, x + 40, y, 0});
  CHECK(view.graph_view("year").yaw == doctest::Approx(held.yaw));
  CHECK_FALSE(view.graph_view("year").target == held.target);
  view.pointer(Pointer{Pointer::Kind::release, x + 40, y, 0, kButtonWheel});
  const GraphOrbit done = view.graph_view("year");
  view.pointer(Pointer{Pointer::Kind::move, x + 80, y, 0});
  CHECK(view.graph_view("year") == done);
  // Over it the footer says what the mouse does; off it, and once a key is used, the keys' own hints.
  lay();
  CHECK(view.footer() == "Drag  Turn    Wheel held  Move    Wheel  Zoom    Click  Open");
  view.pointer(Pointer{Pointer::Kind::move, frame.x + 4, frame.y - 6, 0});
  lay();
  CHECK_FALSE(view.footer().starts_with("Drag"));
  view.pointer(Pointer{Pointer::Kind::move, x, y, 0});
  press(view, Key::down);
  lay();
  CHECK_FALSE(view.footer().starts_with("Drag"));
  // Whole again: the first view, which holds every thing shown.
  while (view.focused() != "graph:year") {
    press(view, Key::up);
  }
  press(view, Key::activate);
  press(view, Key::reset);
  CHECK(view.graph_view("year") == home);
}

TEST_CASE("the wheel held does nothing on the menu's controls, and a graph left behind takes no press (D509)") {
  PageView view = loaded("demo", "demo.year");
  DisplayList list;
  const auto lay = [&] { view.layout(Viewport{1280, 720, 1.0f}, test::fonts(), list); };
  with_fixture_topics(view, "demo");
  lay();
  const Rect frame = view.graph_frame("year");
  REQUIRE(frame.w > 0);
  // Another page: where the graph was, a press and the wheel are that page's.
  REQUIRE(view.open("demo.behaviour"));
  lay();
  const GraphOrbit left = view.graph_view("year");
  CHECK(view.graph_frame("year").w == 0);
  const float before = view.scroll();
  view.pointer(Pointer{Pointer::Kind::wheel, frame.x + frame.w / 2, frame.y + frame.h / 2, -1});
  lay();
  CHECK(view.scroll() > before);
  CHECK(view.graph_view("year") == left);
  // The wheel's press, and the right button's, on every control of a page of settings: nothing is sent, nothing moves.
  const std::string on = view.focused();
  for (float y = 8; y < 720; y += 24) {
    for (float x = 8; x < 1280; x += 48) {
      for (const std::uint8_t button : {kButtonWheel, kButtonRight}) {
        REQUIRE(view.pointer(Pointer{Pointer::Kind::press, x, y, 0, button}).kind == Action::Kind::none);
        REQUIRE(view.pointer(Pointer{Pointer::Kind::release, x, y, 0, button}).kind == Action::Kind::none);
      }
    }
  }
  CHECK(view.focused() == on);
}

TEST_CASE("a graph's chains in game: a row each, its steps lit in turn, the chain framed, then a step opened "
          "(1.30, proposal 0021)") {
  PageView view = loaded("demo", "demo.year");
  DisplayList list;
  const auto lay = [&] { view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list); };
  const auto has = [&](std::string_view words) { return list.text.find(words) != std::string::npos; };
  const auto value = [&](std::string_view name) {
    std::string out;
    for (const PageView::Element& e : view.structure()) {
      out = e.name == name ? e.value : out;
    }
    return out;
  };
  with_fixture_topics(view, "demo");
  lay();
  {
    // The time range's knobs, at the two ends of their tracks, clear of the words there (D399).
    const Item* from = item_with(list, "From");
    REQUIRE(from != nullptr);
    std::vector<Rect> knobs;
    for (const Item& item : list.items) {
      if (item.shape == Shape::circle && item.rect.w == 14 && item.rect.y > from->rect.y - 10 &&
          item.rect.y < from->rect.y + 60) {
        knobs.push_back(item.rect);
      }
    }
    REQUIRE(knobs.size() == 2);
    CHECK(knobs[0].x >= from->rect.right() + 6);
    bool said = false;
    for (const Item& item : list.items) {
      if (item.shape == Shape::text && item.rect.x > knobs[1].x && std::fabs(item.rect.y - knobs[1].y) < 12) {
        said = true;
        CHECK(item.rect.x >= knobs[1].right() + 6);
      }
    }
    CHECK(said);
  }
  // Drawn below the graph: the keeper's row, its title and its count of shown steps (the talks hidden at first).
  CHECK(has("Orla Venn"));
  CHECK(has(" steps"));
  const std::string row = "graph-chain:year/keeper.person-00";
  REQUIRE(down_to(view, row));
  lay();
  CHECK(has("Show the chain, then open the step"));
  // → lights its first shown step, and the next; the graph's status says each.
  press(view, Key::right);
  const std::string first = view.graph_status("year");
  CHECK_FALSE(first.empty());
  press(view, Key::right);
  CHECK(view.graph_status("year") != first);
  press(view, Key::left);
  CHECK(view.graph_status("year") == first);
  // Enter frames the chain: its row's value On; again, with a step of it lit, opens that step's card.
  press(view, Key::activate);
  CHECK(value(row) == "On");
  CHECK(view.graph_status("year") == first);  // a step of it was lit: kept
  press(view, Key::activate);
  lay();
  CHECK(has("Linked to "));
  // Esc closes the card first, then lets the framing go, then is Escape as ever.
  press(view, Key::back);
  lay();
  CHECK_FALSE(has("Linked to "));
  CHECK(value(row) == "On");
  press(view, Key::back);
  CHECK(value(row) == "Off");
  CHECK(view.focused() == row);
  // Hiding a kind hides its steps from the rows too: a chain of people alone keeps its row.
  REQUIRE(down_to(view, "graph-kind:year/event"));
  press(view, Key::activate);
  lay();
  CHECK(value(row) == "Off");
}

TEST_CASE("a graph in parts in game: its parts watched once named, drawn once whole, the last whole kept while a "
          "new part comes (D364)") {
  PageView view = loaded("demo", "demo.year");
  std::ifstream file(std::string(GRACE_FIXTURES) + "/demo/topics.json");
  REQUIRE(file);
  std::stringstream text;
  text << file.rdbuf();
  const Json fixtures = Json::parse(text.str());
  DisplayList list;
  const auto lay = [&] { view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list); };
  const auto value = [&](std::string_view name) {
    std::string out;
    for (const PageView::Element& e : view.structure()) {
      out = e.name == name ? e.value : out;
    }
    return out;
  };
  const auto watches = [&](std::string_view topic) {
    const std::vector<std::string> topics = view.component_topics();
    return std::find(topics.begin(), topics.end(), topic) != topics.end();
  };
  // The season in view, winter (D365); then winter's year alone, naming spring: spring watched, nothing drawn until it
  // comes (invariant 2), no stop.
  view.set_topic("lantern.seasons", fixtures["lantern.seasons"]);
  CHECK(watches("lantern.year/winter"));
  CHECK_FALSE(watches("lantern.year_part/spring"));
  view.set_topic("lantern.year/winter", fixtures["lantern.year/winter"]);
  lay();
  CHECK(watches("lantern.year_part/spring"));
  CHECK(value("graph:year").empty());
  bool any = false;
  for (const PageView::Element& e : view.structure()) {
    any = any || e.name.starts_with("graph");
  }
  CHECK_FALSE(any);
  // Spring comes: drawn whole, spring's things first in time, the topic's own after, links across the two.
  view.set_topic("lantern.year_part/spring", fixtures["lantern.year_part/spring"]);
  lay();
  CHECK(value("graph-from:year") == "0 s of play");
  CHECK(value("graph-to:year") == "3 h 41 min of play");
  // A part republished under its key, changed (EldenNet's oldest stretch as its earliest moments fall out): read again,
  // as any member is (K43).
  Json spring = fixtures["lantern.year_part/spring"];
  for (Json& node : spring["nodes"]) {
    if (node["id"] == "place-00") {
      node["t"] = 60;
    }
  }
  view.set_topic("lantern.year_part/spring", spring);
  lay();
  CHECK(value("graph-from:year") == "1 min of play");
  view.set_topic("lantern.year_part/spring", fixtures["lantern.year_part/spring"]);
  lay();
  CHECK(value("graph-from:year") == "0 s of play");
  // The focus follows its thing by id across a new body (D366): Orla Venn, the second in time, stays focused when the
  // first falls out of the part, the layout's order moving under it.
  REQUIRE(move_to(view, "graph:year"));
  press(view, Key::activate);
  press(view, Key::right);
  press(view, Key::right);
  REQUIRE(view.graph_status("year").starts_with("Orla Venn, People, "));
  Json fallen = fixtures["lantern.year_part/spring"];
  Json kept = Json::array();
  for (const Json& node : fallen["nodes"]) {
    if (node["id"] != "place-00") {
      kept.push_back(node);
    }
  }
  fallen["nodes"] = kept;
  view.set_topic("lantern.year_part/spring", fallen);
  lay();
  CHECK(view.graph_status("year").starts_with("Orla Venn, People, "));
  press(view, Key::right);  // and the walk goes on from it
  CHECK_FALSE(view.graph_status("year").starts_with("Orla Venn, "));
  CHECK_FALSE(view.graph_status("year").starts_with("North light, "));
  press(view, Key::back);
  press(view, Key::back);
  view.set_topic("lantern.year_part/spring", fixtures["lantern.year_part/spring"]);
  lay();
  // A new part named: the graph last drawn whole stays until it comes, then the year reaches further.
  Json topic = fixtures["lantern.year/winter"];
  topic["parts"] = Json::array({"spring", "summer"});
  view.set_topic("lantern.year/winter", topic);
  lay();
  CHECK(watches("lantern.year_part/summer"));
  CHECK(value("graph-to:year") == "3 h 41 min of play");
  view.set_topic("lantern.year_part/summer", Json::parse(R"({"nodes": [
    {"id": "event-late", "kind": "event", "label": "The last lamp of summer", "t": 18000, "group": "tower"}],
    "links": [{"from": "place-08", "to": "event-late", "kind": "at"}]})"));
  lay();
  CHECK(value("graph-to:year") == "5 h 00 min of play");
  // Summer no longer named: read again without it, and no longer watched.
  view.set_topic("lantern.year/winter", fixtures["lantern.year/winter"]);
  lay();
  CHECK(value("graph-to:year") == "3 h 41 min of play");
  CHECK_FALSE(watches("lantern.year_part/summer"));
}

TEST_CASE("a scoped graph in game: the scope's member drawn, begun afresh at another scope, its chosen thing let go "
          "(D365)") {
  PageView view = loaded("demo", "demo.year");
  with_fixture_topics(view, "demo");
  DisplayList list;
  const auto lay = [&] { view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list); };
  const auto has_words = [&](std::string_view words) { return list.text.find(words) != std::string::npos; };
  const auto value = [&](std::string_view name) {
    std::string out;
    for (const PageView::Element& e : view.structure()) {
      out = e.name == name ? e.value : out;
    }
    return out;
  };
  lay();
  CHECK(view.scope_id() == "winter");
  CHECK(has(view.component_topics(), "lantern.year/winter"));
  CHECK(value("graph-to:year") == "3 h 41 min of play");
  // Winter's Harbour wall chosen: its lamp below the graph; and the legend's talks added for the moment.
  REQUIRE(move_to(view, "graph:year"));
  press(view, Key::activate);
  for (int i = 0; i < 3; ++i) {
    press(view, Key::right);
  }
  REQUIRE(view.graph_status("year").starts_with("Harbour wall, Places, 5 min of play, "));
  press(view, Key::activate);
  lay();
  CHECK(has_words("Green, for the harbour mouth"));
  press(view, Key::back);
  press(view, Key::back);
  // Autumn, from the top bar: autumn's year, its own range, nothing chosen, the exploring and focus begun afresh.
  press(view, Key::search);
  view.edit(EditInput{EditKey::escape});
  for (int i = 0; i < 8 && view.focused() != "top:scope"; ++i) {
    press(view, Key::right);
  }
  REQUIRE(view.focused() == "top:scope");
  press(view, Key::activate);
  CHECK(view.scope_id() == "autumn");
  lay();
  CHECK(has(view.component_topics(), "lantern.year/autumn"));
  CHECK_FALSE(has(view.component_topics(), "lantern.year/winter"));
  CHECK(value("graph-to:year") == "25 min of play");
  CHECK_FALSE(has_words("Green, for the harbour mouth"));  // winter's choice is not autumn's
  CHECK(view.graph_status("year").empty());
  // Back to winter: its year again, as it opens.
  press(view, Key::activate);
  CHECK(view.scope_id() == "winter");
  lay();
  CHECK(value("graph-to:year") == "3 h 41 min of play");
  CHECK_FALSE(has_words("Green, for the harbour mouth"));
}

TEST_CASE("a graph's pictures in game: the newest named asked for once its body is whole, worn as faces and in the "
          "rows from the host's batch; none while plain (G47, D371)") {
  PageView view = loaded("demo", "demo.year");
  MapSprites sprites;
  sprites.texture = test::kAtlas;
  for (std::size_t size = 0; size < kGraphOrbSizes; ++size) {
    for (std::size_t o = 0; o < kGraphOrbs; ++o) {
      sprites.orbs[size][o] = MapSpriteUv{Rect{0.2f * static_cast<float>(size) + 0.02f * static_cast<float>(o), 0.7f,
                                               0.02f, 0.02f},
                                          30, 28};
    }
  }
  for (std::size_t size = 0; size < kMapSizes; ++size) {
    for (std::size_t i = 0; i < kMapIcons; ++i) {
      sprites.icons[size][i] = MapSpriteUv{Rect{0.005f * static_cast<float>(i), 0.6f, 0.005f, 0.01f}, 8, 7};
    }
  }
  Fonts fonts = test::fonts();
  fonts.map_sprites = &sprites;
  DisplayList list;
  const auto lay = [&] { view.layout(Viewport{1920, 1080, 1.0f}, fonts, list); };
  lay();
  CHECK(view.graph_picture_wants().empty());  // nothing published: nothing asked for (invariant 2)
  with_fixture_topics(view, "demo");
  lay();
  // The spring's twelve, newest first by time; each once.
  const std::vector<PageView::GraphPictureWant> wants = view.graph_picture_wants();
  REQUIRE(wants.size() == 1);
  CHECK(wants[0].graph == "year");
  REQUIRE(wants[0].keys.size() == 12);
  CHECK(wants[0].keys.front() == "spring.event-11");
  CHECK(wants[0].keys.back() == "spring.event-00");
  CHECK(view.graph_faces_drawn() == 0);  // no batch yet: every node its body
  constexpr std::uint64_t kBatch = 0x4D41500000000003ull;
  const auto images = [&] {
    return std::count_if(list.items.begin(), list.items.end(), [&](const Item& item) {
      return item.shape == Shape::image && item.texture == kBatch && item.radius > 0;
    });
  };
  PageView::GraphPictures batch;
  batch.texture = kBatch;
  for (std::size_t i = 0; i < wants[0].keys.size(); ++i) {
    batch.cells[wants[0].keys[i]] = Rect{static_cast<float>(i) / 21, 0, 1.0f / 21, 0.1f};
  }
  view.set_graph_pictures("year", batch);
  lay();
  // The spring's events shown (its talks hidden at first) wear their pictures, in the graph and in their rows.
  CHECK(view.graph_faces_drawn() > 8);
  CHECK(static_cast<std::size_t>(images()) == view.graph_faces_drawn());
  for (const Item& item : list.items) {
    if (item.shape == Shape::image && item.texture == kBatch) {
      CHECK(item.uv.w == doctest::Approx(1.0f / 21));  // each from its own cell
    }
  }
  // Drawn plain, the graph wears no faces and asks for none; a batch taken away, every node its body again.
  view.set_plain_graphs(true);
  lay();
  CHECK(view.graph_picture_wants().empty());
  CHECK(view.graph_faces_drawn() == 0);
  view.set_plain_graphs(false);
  view.set_graph_pictures("year", {});
  lay();
  CHECK(view.graph_faces_drawn() == 0);
  CHECK(images() == 0);
  CHECK(view.graph_picture_wants().size() == 1);
}

TEST_CASE("the graph in game is drawn from the atlas's lit bodies within its share of vertices; plain, discs and "
          "lines (D362)") {
  PageView view = loaded("demo", "demo.year");
  with_fixture_topics(view, "demo");
  MapSprites sprites;
  sprites.texture = test::kAtlas;
  for (std::size_t size = 0; size < kGraphOrbSizes; ++size) {
    for (std::size_t o = 0; o < kGraphOrbs; ++o) {
      sprites.orbs[size][o] = MapSpriteUv{Rect{0.2f * static_cast<float>(size) + 0.02f * static_cast<float>(o), 0.7f,
                                               0.02f, 0.02f},
                                          30, 28};
    }
    for (std::size_t d = 0; d < kMapDiscs; ++d) {
      sprites.discs[size][d] = MapSpriteUv{Rect{0.01f * static_cast<float>(d), 0.5f, 0.01f, 0.01f}, 12, 11};
    }
  }
  for (std::size_t size = 0; size < kMapSizes; ++size) {
    for (std::size_t i = 0; i < kMapIcons; ++i) {
      sprites.icons[size][i] = MapSpriteUv{Rect{0.005f * static_cast<float>(i), 0.6f, 0.005f, 0.01f}, 8, 7};
    }
  }
  Fonts fonts = test::fonts();
  fonts.map_sprites = &sprites;
  const auto count = [](const DisplayList& list, Shape shape) {
    return std::count_if(list.items.begin(), list.items.end(), [&](const Item& item) { return item.shape == shape; });
  };
  DisplayList full;
  view.layout(Viewport{1920, 1080, 1.0f}, fonts, full);
  // Each shown node's body, light, rim and highlight at least, its glow and its shadow; links and floor as lines.
  CHECK(count(full, Shape::sprite) > 4 * 60);
  CHECK(count(full, Shape::polyline) > 100);
  CHECK(full.text.find("Start") != std::string::npos);  // the axis's first tick, on its plate
  view.set_plain_graphs(true);
  DisplayList plain;
  view.layout(Viewport{1920, 1080, 1.0f}, fonts, plain);
  // Flat discs and icons, from the same sprites at the plan's cost (D376): no light, no glow, no rim, no motes.
  const auto drawn_as = [&](const DisplayList& list, GraphOrb which) {
    return std::count_if(list.items.begin(), list.items.end(), [&](const Item& item) {
      return item.shape == Shape::sprite && std::any_of(sprites.orbs.begin(), sprites.orbs.end(), [&](const auto& size) {
        return size[static_cast<std::size_t>(which)].uv == item.uv;
      });
    });
  };
  for (const GraphOrb lit : {GraphOrb::lit, GraphOrb::spec, GraphOrb::rim, GraphOrb::glow}) {
    CHECK(drawn_as(full, lit) > 0);
    CHECK(drawn_as(plain, lit) == 0);
  }
  CHECK(drawn_as(plain, GraphOrb::body) >= 2 * 60);  // a node's ring and its plate, each a disc
  // With no room for the sprites in the bake: squares, circles and rings, none of them a sprite.
  DisplayList shapes;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), shapes);
  CHECK(count(shapes, Shape::sprite) == 0);
  CHECK(count(shapes, Shape::circle) >= 5);
  // A graph far larger than its share: coarser before anything is left out, and the share kept.
  Json big = Json::object({{"nodes", Json::array()}, {"links", Json::array()}});
  for (int i = 0; i < 1500; ++i) {
    big["nodes"].push_back(Json::object({{"id", "n" + std::to_string(i)}, {"kind", "event"},
                                         {"label", "Thing " + std::to_string(i)}, {"t", i * 10}}));
    if (i > 0) {
      big["links"].push_back(Json::object({{"from", "n" + std::to_string(i - 1)}, {"to", "n" + std::to_string(i)},
                                           {"kind", "then"}}));
    }
  }
  view.set_plain_graphs(false);
  view.set_topic("lantern.year", big);
  DisplayList many;
  view.layout(Viewport{1920, 1080, 1.0f}, fonts, many);
  CHECK(count(many, Shape::sprite) < static_cast<std::ptrdiff_t>(kGraphVertices / 4 + 200));
}

// ---- What a page follows (1.36, D429 to D432): a list page with a scope.

namespace {

// The host's part (menu.cpp): every topic the open page wants is given as the space holds it, until nothing new is; then
// the moment a page waits for what may not come is over.
void serve(PageView& view, const std::map<std::string, Json>& held, bool wait = true) {
  std::set<std::string> given;
  for (bool more = true; more;) {
    more = false;
    for (const std::string& topic : view.component_topics()) {
      if (const auto at = held.find(topic); at != held.end() && given.insert(topic).second) {
        view.set_topic(topic, at->second);
        more = true;
      }
    }
  }
  static std::int64_t now = 1000;
  for (int i = 0; wait && i < 2; ++i) {
    view.tick(now += 300);
  }
}

std::map<std::string, Json> folk_topics() {
  std::ifstream file(std::string(GRACE_FIXTURES) + "/demo/topics.json");
  REQUIRE(file);
  const Json all = Json::parse(file);
  std::map<std::string, Json> out;
  for (const auto& [topic, body] : all.items()) {
    out.emplace(topic, body);
  }
  for (const char* id : {"ivo", "mabel", "sib", "wren"}) {
    out[std::string("lantern.recalled/") + id] = Json::object();  // nobody remembers a thing: no tab for it (D511)
  }
  return out;
}

// The tabs the player can go to now, as the focus order has them: "met said*" for What was said shown.
std::string tabs_of(PageView& view) {
  std::string out;
  for (const char* id : {"met", "said", "notes"}) {
    if (view.tab_there(id)) {
      out += (out.empty() ? "" : " ") + std::string(id) + (view.tab() == id ? "*" : "");
    }
  }
  return out;
}

// The scope's chooser pressed, as many times as given, and back to the page.
void next_scope(PageView& view, const std::map<std::string, Json>& held) {
  press(view, Key::search);
  view.edit(EditInput{EditKey::escape});
  for (int i = 0; i < 4 && view.focused() != "top:scope"; ++i) {
    press(view, Key::right);
  }
  REQUIRE(view.focused() == "top:scope");
  press(view, Key::activate);
  serve(view, held);
}

}  // namespace

TEST_CASE("a list page with a scope in game: its members of the row, of the scope and of both (D429), its tabs while "
          "they have something (D432)") {
  const auto held = folk_topics();
  PageView view = loaded("demo", "demo.folk");
  serve(view, held);
  // The season's list; the first of them chosen, how he was in it, and the notes on him, which are no season's.
  CHECK(view.chosen() == "ivo");
  CHECK(has(view.component_topics(), "lantern.folk/winter"));
  CHECK(has(view.component_topics(), "lantern.met/winter.ivo"));
  CHECK(has(view.component_topics(), "lantern.note/ivo"));
  CHECK(tabs_of(view) == "met* said notes");
  std::string dump = laid_out(view);
  CHECK(shows(dump, "Glad of the light"));
  CHECK(shows(dump, "How they were"));
  CHECK_FALSE(shows(dump, "Sib Harrow"));  // another season's
  // One tab alone: it is shown with no strip (D423), and nothing says that others might be there.
  press(view, Key::down);
  serve(view, held);
  CHECK(view.focused() == "item:lantern.folk/mabel");
  CHECK(tabs_of(view) == "met*");
  dump = laid_out(view);
  CHECK(shows(dump, "Short of sleep"));
  CHECK_FALSE(shows(dump, "How they were"));
  CHECK_FALSE(shows(dump, "Your notes"));
  // Someone only heard of: the page's first tab that is there, the notes'.
  press(view, Key::down);
  serve(view, held);
  CHECK(view.chosen() == "wren");
  CHECK(tabs_of(view) == "notes*");
  CHECK(shows(laid_out(view), "In short"));
  // A tab the player chose stays chosen, past a row that has it not.
  press(view, Key::up);
  press(view, Key::up);
  serve(view, held);
  CHECK(tabs_of(view) == "met* said notes");  // none chosen yet: the first
  press(view, Key::next_tab);
  CHECK(view.focused() == "tab:said");
  CHECK(shows(laid_out(view), "Then keep them open for the rocks."));
  press(view, Key::left);
  REQUIRE(view.focused() == "item:lantern.folk/ivo");
  press(view, Key::down);
  serve(view, held);
  CHECK(tabs_of(view) == "met*");
  press(view, Key::up);
  serve(view, held);
  CHECK(tabs_of(view) == "met said* notes");
}

TEST_CASE("a list page with a scope in game: another scope keeps the row and leaves the row's own blocks open; none, the "
          "plain list (D430, D431)") {
  auto held = folk_topics();
  PageView view = loaded("demo", "demo.folk");
  serve(view, held);
  REQUIRE(view.chosen() == "ivo");
  press(view, Key::next_tab);
  press(view, Key::next_tab);
  REQUIRE(view.focused() == "tab:notes");
  next_scope(view, held);
  // Last autumn is read only: its words are on the page; the notes are no season's, and open still.
  CHECK(view.scope_id() == "autumn");
  CHECK(view.chosen() == "ivo");
  CHECK(has(view.component_topics(), "lantern.met/autumn.ivo"));
  CHECK_FALSE(has(view.component_topics(), "lantern.met/winter.ivo"));
  CHECK(tabs_of(view) == "met notes*");
  std::string dump = laid_out(view);
  CHECK(shows(dump, "Last autumn is read only."));
  press(view, Key::down);
  CHECK(view.focused() == "tab:notes");  // where it was left, through the change of season
  REQUIRE(down_to(view, "editor:folk_notes/0/f/brief"));
  CHECK_FALSE(shows(laid_out(view), "Not available now"));
  press(view, Key::activate);
  type(view, "!");
  press(view, Key::activate);
  REQUIRE(up_to(view, "editor:folk_notes/0/save"));
  const Action save = press(view, Key::activate);
  CHECK(save.command.name == "note.save");
  CHECK(save.command.args["target"] == "ivo");
  // Its space's own words grey it as any page's, that block too.
  view.set_topic("space.state", Json{{"greyed", {{"demo.folk", "Not while the harbour sleeps."}}}});
  CHECK(shows(laid_out(view), "Not available now"));
  CHECK(press(view, Key::activate).kind == Action::Kind::none);
  view.set_topic("space.state", Json::object());
  // The space takes back what it said of him that season: his tab goes, silently.
  view.set_topic("lantern.met/autumn.ivo", Json::object());
  CHECK(tabs_of(view) == "notes*");
  // No season in view any more: everyone, their notes alone, and the same one chosen.
  held["lantern.seasons"] = Json{{"choices", Json::array()}};
  view.set_topic("lantern.seasons", held["lantern.seasons"]);
  serve(view, held);
  CHECK(view.scope_id().empty());
  CHECK(view.chosen() == "ivo");
  CHECK(tabs_of(view) == "notes*");
  dump = laid_out(view);
  CHECK(shows(dump, "Sib Harrow"));
  CHECK(shows(dump, "Mabel Croft"));
  CHECK_FALSE(shows(dump, "Last autumn is read only."));
  CHECK_FALSE(has(view.component_topics(), "lantern.met/autumn.ivo"));
  // Before the seasons come at all, the same list, once they have had their moment.
  PageView early = loaded("demo", "demo.folk");
  held.erase("lantern.seasons");
  serve(early, held, false);
  CHECK(early.chosen().empty());
  CHECK_FALSE(has(early.component_topics(), "lantern.folk_all"));
  CHECK(early.timed());
  serve(early, held);
  serve(early, held);
  CHECK_FALSE(early.timed());
  CHECK(early.chosen() == "ivo");
  CHECK(shows(laid_out(early), "Sib Harrow"));
  held = folk_topics();
  serve(early, held);
  CHECK(early.scope_id() == "winter");
  CHECK(early.chosen() == "ivo");
  CHECK(tabs_of(early) == "met* said notes");
  CHECK_FALSE(shows(laid_out(early), "Sib Harrow"));
}

TEST_CASE("a tab that goes under the player's focus leaves it on the tab shown, or on the list's row (D432)") {
  const auto held = folk_topics();
  PageView view = loaded("demo", "demo.folk");
  serve(view, held);
  press(view, Key::next_tab);
  REQUIRE(down_to(view, "section:said"));
  Json quiet = held.at("lantern.met/winter.ivo");
  quiet["talk"] = Json::object();
  view.set_topic("lantern.met/winter.ivo", quiet);
  CHECK(tabs_of(view) == "met* notes");
  CHECK(view.focused() == "tab:met");
  view.set_topic("lantern.met/winter.ivo", held.at("lantern.met/winter.ivo"));
  CHECK(tabs_of(view) == "met said* notes");  // there again, and the player where they were
  CHECK(view.focused() == "section:said");
  // Once a key has moved on, it stays where the player went.
  view.set_topic("lantern.met/winter.ivo", quiet);
  press(view, Key::down);
  CHECK(view.focused() == "tab:notes");
  press(view, Key::up);
  view.set_topic("lantern.met/winter.ivo", held.at("lantern.met/winter.ivo"));
  CHECK(tabs_of(view) == "met* said notes");
  CHECK(view.focused() == "tab:met");
  press(view, Key::next_tab);
  REQUIRE(down_to(view, "section:said"));
  view.set_topic("lantern.note/ivo", Json::object());
  CHECK(view.focused() == "section:said");
  view.set_topic("lantern.met/winter.ivo", Json::object());
  CHECK(tabs_of(view).empty());
  CHECK(view.focused() == "item:lantern.folk/ivo");  // nothing of him at all: the row
  (void)laid_out(view);
  press(view, Key::next_tab);
  press(view, Key::previous_tab);
  CHECK(tabs_of(view).empty());
}

TEST_CASE("focus on a list's row stays on it as the scope's list gives way to the plain one (D431)") {
  auto held = folk_topics();
  PageView view = loaded("demo", "demo.folk");
  serve(view, held);
  REQUIRE(view.focused() == "item:lantern.folk/ivo");
  view.set_topic("lantern.seasons", Json{{"choices", Json::array()}});
  (void)laid_out(view);
  view.set_topic("lantern.note/ivo", held.at("lantern.note/ivo"));  // something else first
  view.set_topic("lantern.folk_all", held.at("lantern.folk_all"));
  CHECK(view.focused() == "item:lantern.folk/ivo");
  CHECK(view.chosen() == "ivo");
}

TEST_CASE("the tabs of a newly chosen row stay as they were while its members are on their way, a moment at most (D432)") {
  const auto held = folk_topics();
  PageView view = loaded("demo", "demo.folk");
  std::int64_t now = 500000;
  view.tick(now);
  const auto give = [&](const char* topic) { view.set_topic(topic, held.at(topic)); };
  for (const char* topic : {"lantern.recalled/ivo", "lantern.recalled/mabel", "lantern.recalled/wren"}) {
    give(topic);  // known by now, and empty
  }
  give("lantern.seasons");
  give("lantern.folk/winter");
  CHECK(view.chosen() == "ivo");
  CHECK(tabs_of(view).empty());  // a page just opened: none, rather than the wrong one
  CHECK(view.timed());
  CHECK(view.next_due() == now + 250);
  give("lantern.note/ivo");
  CHECK(tabs_of(view).empty());
  give("lantern.met/winter.ivo");
  CHECK(tabs_of(view) == "met* said notes");
  CHECK_FALSE(view.timed());
  press(view, Key::down);  // Mabel's own on their way: the strip stays, and what she has comes under it
  CHECK(view.chosen() == "mabel");
  CHECK(tabs_of(view) == "met* said notes");
  CHECK(shows(laid_out(view), "How they were"));
  CHECK_FALSE(shows(laid_out(view), "Glad of the light"));  // never the last one's words
  view.tick(now += 100);
  give("lantern.met/winter.mabel");
  CHECK(tabs_of(view) == "met* notes");  // the talk she has not is known of; her notes may come yet
  CHECK(view.next_due() == now + 150);
  CHECK_FALSE(view.tick(now + 149));
  CHECK(view.tick(now + 150));
  CHECK(tabs_of(view) == "met*");
  CHECK_FALSE(view.timed());
  CHECK(view.focused() == "item:lantern.folk/mabel");
  give("lantern.note/ivo");  // late, and another's
  CHECK(tabs_of(view) == "met*");
}

TEST_CASE("a table's switch in a family's member, turned in game (D181, D215)") {
  PageView view = loaded_changed("demo", "demo.lamps", [](Json& pages) {
    page_of(pages, "demo.lamps")["tabs"][0]["sections"][0]["blocks"][0] =
        Json{{"kind", "component"}, {"component", "table"}, {"topic", "lantern.lamp"}, {"props", {{"field", "glass"}}}};
  });
  view.set_topic("lantern.lamps", kLamps);
  view.set_topic("lantern.lamp/harbour-mouth",
                 Json::parse(R"({"glass": {"columns": [{"id": "pane", "label": "Pane"}, {"id": "state", "label": "Clean",
                   "switch": {"on": "On", "off": "Off", "command": "lantern.trim", "key": "id"}}],
                   "rows": [{"id": "north", "pane": "North pane", "state": "Off"}]}})"));
  press(view, Key::right);  // into the detail
  REQUIRE(move_to(view, "cell:lantern.lamp#glass/north"));
  const Action turned = press(view, Key::activate);
  CHECK(turned.command.name == "lantern.trim");
  CHECK(turned.command.args == Json{{"id", "north"}, {"on", true}});
  view.refused("lantern.lamp#glass/north", "The pane is stuck.");
  CHECK(shows(laid_out(view), "The pane is stuck."));
  view.set_topic("lantern.lamp/harbour-mouth",
                 Json::parse(R"({"glass": {"columns": [{"id": "pane", "label": "Pane"}], "rows": []}})"));
  CHECK_FALSE(shows(laid_out(view), "The pane is stuck."));  // the member's next body answers it
}

TEST_CASE("what a page follows at registration: of on a family where it is chosen, a plain list, a tab's topic (D429 to "
          "D432)") {
  const auto settings = test::decoded<grace::protocol::SettingsDescription>(test::space("demo").settings);
  const auto why_not = [&](const std::function<void(Json&)>& change) {
    Json pages = Json::parse(test::space("demo").pages);
    change(pages);
    PageView view;
    std::string why;
    return view.load(test::decoded<grace::protocol::SpacePages>(pages.dump()), settings, why) ? std::string("ok") : why;
  };
  const auto of = [&](std::string_view topic, const char* by) {
    return why_not([&](Json& pages) {
      for (Json& t : pages["topics"]) {
        if (t["id"] == topic) {
          t["of"] = by;
        }
      }
    });
  };
  const auto says = [](const std::string& why, std::string_view words) {
    CAPTURE(why);
    CAPTURE(words);
    CHECK(why.find(words) != std::string::npos);
  };
  CHECK(why_not([](Json&) {}) == "ok");
  CHECK(of("lantern.season", "scope") == "ok");
  CHECK(of("lantern.folk", "scope") == "ok");
  CHECK(of("lantern.lighting", "row") == "ok");
  CHECK(of("lantern.lighting", "both") == "ok");
  says(of("lantern.lamps", "row"), "is no family");
  says(of("lantern.lamp", "row"), "named by a row, a map or a graph");
  says(of("lantern.signal", "row"), "named by a row, a map or a graph");
  says(of("lantern.year", "row"), "on a page with no master list");
  says(of("lantern.year", "both"), "on a page with no master list");
  says(of("lantern.note", "both"), "on a page that is not scoped");
  says(of("lantern.folk", "both"), "its master list is the scope's member");
  says(of("lantern.met", "scope"), "its detail follows the chosen row");
  const auto folk = [&](const std::function<void(Json&)>& change) {
    return why_not([&](Json& pages) { change(page_of(pages, "demo.folk")); });
  };
  says(folk([](Json& p) { p["master"]["unscoped"] = "lantern.folk"; }), "unscoped is a plain state topic");
  says(folk([](Json& p) { p["master"]["unscoped"] = "lantern.nowhere"; }), "unscoped is a plain state topic");
  says(folk([](Json& p) { p["master"]["topic"] = "lantern.folk_all"; }), "unscoped is a plain state topic");
  for (const char* topic : {"lantern.nowhere", "lantern.journal", "space.state", "settings"}) {
    says(folk([&](Json& p) { p["tabs"][0]["shown_with"]["topic"] = topic; }), "is shown with a state topic");
  }
  says(folk([](Json& p) { p["tabs"][0]["shown_with"]["field"] = "a field"; }), "is shown with a state topic");
  says(folk([](Json& p) {
         p["tabs"][0]["sections"][0]["blocks"][0] = Json{{"kind", "settings"}, {"keys", {"lantern.enabled"}}};
       }),
       "a setting's home on a tab that may not be shown");
  says(why_not([](Json& pages) {
         for (Json& t : pages["topics"]) {
           if (t["id"] == "lantern.folk_all") {
             t["pc_only"] = true;
           }
         }
       }),
       "draws a topic on this PC alone");
  says(why_not([](Json& pages) {
         Json& year = page_of(pages, "demo.year");
         Json sections = year["sections"];
         year.erase("sections");
         year["tabs"] = Json::array({{{"id", "one"}, {"name", "One"}, {"sections", sections},
                                      {"shown_with", {{"topic", "lantern.lamp"}}}}});
       }),
       "a map or a graph on the page chooses");
  says(why_not([](Json& pages) {
         page_of(pages, "demo.setup")["tabs"][0]["shown_with"] = Json{{"topic", "lantern.status"}};
       }),
       "is no flow's step");
}

TEST_CASE("a list page entered from the rail is entered at its list, whatever came while focus was on the rail (D215, "
          "D430)") {
  const auto held = folk_topics();
  for (const auto& [page, first] : std::vector<std::pair<const char*, const char*>>{
           {"demo.lamps", "filter:master:lantern.lamps/"}, {"demo.handbook", "filter:master:lantern.guides/"},
           {"demo.folk", "item:lantern.folk/ivo"}}) {
    CAPTURE(page);
    PageView view = loaded("demo", "demo.overview");
    view.focus_rail(false);
    for (int i = 0; i < 16 && view.page() != page; ++i) {
      press(view, Key::next_page);
    }
    REQUIRE(view.page() == page);
    REQUIRE(view.scope() == Scope::rail);
    serve(view, held);
    press(view, Key::right);
    CHECK(view.focused().rfind(first, 0) == 0);
  }
}

TEST_CASE("another scope's list later than its moment, or without the row focus was on (D431)") {
  auto held = folk_topics();
  held["lantern.folk/autumn"] = held["lantern.folk_all"];  // ivo, mabel, sib, wren
  Json& rows = held["lantern.folk/autumn"]["rows"];
  std::reverse(rows.begin(), rows.end());                   // wren, sib, mabel, ivo
  for (const bool slow : {false, true}) {
    CAPTURE(slow);
    PageView view = loaded("demo", "demo.folk");
    serve(view, held);
    press(view, Key::down);
    serve(view, held);
    REQUIRE(view.focused() == "item:lantern.folk/mabel");
    Json autumn = held.at("lantern.seasons");
    autumn["current"] = "autumn";
    view.set_topic("lantern.seasons", autumn);
    std::map<std::string, Json> later = held;
    later["lantern.seasons"] = autumn;
    if (slow) {
      serve(view, {});  // the moment over, nothing come
    }
    serve(view, later);
    CHECK(view.chosen() == "mabel");
    CHECK(view.focused() == "item:lantern.folk/mabel");
  }
  // A list without the row: its first, chosen and focused, and that stays so as the list moves under it.
  PageView view = loaded("demo", "demo.folk");
  serve(view, held);
  press(view, Key::down);
  press(view, Key::down);
  serve(view, held);
  REQUIRE(view.focused() == "item:lantern.folk/wren");
  held["lantern.seasons"]["current"] = "autumn";
  held["lantern.folk/autumn"]["rows"] = Json::array({rows[1], rows[3], rows[2]});  // sib, ivo, mabel
  view.set_topic("lantern.seasons", held["lantern.seasons"]);
  serve(view, held);
  CHECK(view.chosen() == "sib");
  CHECK(view.focused() == "item:lantern.folk/sib");
  Json one_more = held["lantern.folk/autumn"];
  one_more["rows"].insert(one_more["rows"].begin(), Json{{"id", "ada"}, {"name", "Ada Marsh"}});
  view.set_topic("lantern.folk/autumn", one_more);
  CHECK(view.chosen() == "sib");
  CHECK(view.focused() == "item:lantern.folk/sib");
}

TEST_CASE("a tab not known of yet keeps nothing from the player on a page without a list (D432)") {
  const auto with_tab = [](bool first) {
    return loaded_changed("demo", "demo.behaviour", [&](Json& pages) {
      Json& tabs = page_of(pages, "demo.behaviour")["tabs"];
      Json tab = {{"id", "late"}, {"name", "Late"}, {"shown_with", {{"topic", "lantern.watch"}, {"field", "tide"}}},
                  {"sections", Json::array({{{"id", "late"}, {"title", "Late"}, {"blocks", Json::array({{
                      {"kind", "component"}, {"component", "key_value_list"}, {"topic", "lantern.watch"},
                      {"props", {{"field", "tide"}}}}})}}})}};
      tabs.insert(first ? tabs.begin() : tabs.end(), tab);
    });
  };
  const Json watch = demo_topic("lantern.watch");
  // Behind the tab shown: the page as it is, and one tab more once it is known.
  PageView view = with_tab(false);
  CHECK(view.focused() == "setting:lantern.enabled");
  view.set_topic("lantern.watch", watch);
  CHECK(view.focused() == "setting:lantern.enabled");
  CHECK(view.tab_there("late"));
  // In front of them, where it may yet be the one shown: nothing for a moment, then the first control of the one that is.
  PageView front = with_tab(true);
  CHECK(front.tab().empty());
  front.set_topic("lantern.watch", watch);
  CHECK(front.tab() == "late");
  CHECK(front.focused() == "tab:late");  // with no control of its own, at its top (D256)
  PageView without = with_tab(true);
  without.tick(1000);
  without.tick(1300);
  CHECK(without.tab() == "light");
  CHECK(without.focused() == "setting:lantern.enabled");
  // A setting searched for is found on its own tab at once.
  PageView sought = with_tab(true);
  sought.reveal("lantern.night_only");
  CHECK(sought.focused() == "setting:lantern.night_only");
  sought.set_topic("lantern.watch", watch);
  CHECK(sought.focused() == "setting:lantern.night_only");
}

TEST_CASE("a tab that comes takes nothing from a player in another (D432)") {
  auto held = folk_topics();
  PageView view = loaded("demo", "demo.folk");
  serve(view, held);
  press(view, Key::down);
  press(view, Key::down);
  serve(view, held);
  REQUIRE(tabs_of(view) == "notes*");
  press(view, Key::right);
  REQUIRE(down_to(view, "editor:folk_notes/0/f/brief"));
  press(view, Key::activate);
  type(view, "Counts");
  REQUIRE(view.editing());
  view.set_topic("lantern.met/winter.wren", held.at("lantern.met/winter.mabel"));
  CHECK(tabs_of(view) == "met notes*");
  CHECK(view.editing());
  CHECK(view.focused() == "editor:folk_notes/0/f/brief");
  // The tab itself taken away under the words being typed: they are kept, and the keys are the page's again.
  view.set_topic("lantern.note/wren", Json::object());
  CHECK_FALSE(view.editing());
  CHECK(tabs_of(view) == "met*");
  CHECK(view.focused() == "section:met");  // no strip: the first stop of the tab shown
  view.set_topic("lantern.note/wren", held.at("lantern.note/wren"));
  const grace::view::EditorState* st = view.editor_state("lantern.note/wren");
  REQUIRE(st != nullptr);
  CHECK(st->dirty());
}

TEST_CASE("the season comes while the player is in the notes of the plain list: they stay there (D431, D432)") {
  auto held = folk_topics();
  auto early = held;
  early.erase("lantern.seasons");
  PageView view = loaded("demo", "demo.folk");
  serve(view, early);
  serve(view, early);
  REQUIRE(tabs_of(view) == "notes*");
  press(view, Key::right);
  REQUIRE(down_to(view, "editor:folk_notes/0/f/brief"));
  press(view, Key::activate);
  REQUIRE(view.editing());
  view.set_topic("lantern.seasons", held.at("lantern.seasons"));
  CHECK(tabs_of(view) == "notes*");
  serve(view, held);
  CHECK(tabs_of(view) == "met said notes*");
  CHECK(view.focused() == "editor:folk_notes/0/f/brief");
  CHECK(view.editing());
}

TEST_CASE("the name of a tab that goes, with the strip or without it, leaves focus on the tab shown (D432)") {
  auto held = folk_topics();
  PageView view = loaded("demo", "demo.folk");
  serve(view, held);
  press(view, Key::right);
  REQUIRE(view.focused() == "tab:met");
  press(view, Key::down);
  REQUIRE(view.focused() == "tab:said");  // its name alone: How they were is shown still
  Json quiet = held.at("lantern.met/winter.ivo");
  quiet.erase("talk");
  view.set_topic("lantern.met/winter.ivo", quiet);
  CHECK(view.focused() == "tab:met");
  view.set_topic("lantern.note/ivo", Json::object());
  CHECK(tabs_of(view) == "met*");
  CHECK(view.focused() == "section:met");
}

TEST_CASE("a change of scope the space makes brings focus back to the same element (D430)") {
  PageView view = loaded_changed("demo", "demo.folk", [](Json& pages) {
    page_of(pages, "demo.folk")["tabs"][0]["sections"][0]["blocks"][0] =
        Json{{"kind", "component"}, {"component", "table"}, {"topic", "lantern.met"}, {"props", {{"field", "facts"}}}};
  });
  auto held = folk_topics();
  const Json table = Json::parse(R"({"facts": {"columns": [{"id": "what", "label": "What"}, {"id": "state", "label": "Kept",
      "switch": {"on": "On", "off": "Off", "command": "lantern.trim", "key": "id"}}],
      "rows": [{"id": "word", "what": "Their word", "state": "Off"}]}})");
  held["lantern.met/winter.ivo"] = table;
  held["lantern.met/autumn.ivo"] = table;
  serve(view, held);
  press(view, Key::right);
  REQUIRE(down_to(view, "cell:lantern.met#facts/word"));
  held["lantern.seasons"]["current"] = "autumn";
  view.set_topic("lantern.seasons", held["lantern.seasons"]);
  serve(view, held);
  CHECK(view.scope_id() == "autumn");
  CHECK(view.focused() == "cell:lantern.met#facts/word");
  // The chooser pressed twice before anything of the seasons comes: the same element still.
  press(view, Key::search);
  view.edit(EditInput{EditKey::escape});
  for (int i = 0; i < 4 && view.focused() != "top:scope"; ++i) {
    press(view, Key::right);
  }
  press(view, Key::activate);
  press(view, Key::activate);
  serve(view, held);
  press(view, Key::down);
  CHECK(view.focused() == "cell:lantern.met#facts/word");
  // And with the mouse.
  DisplayList list;
  for (int i = 0; i < 2; ++i) {
    view.layout(Viewport{}, test::fonts(), list);
    const Rect at = view.bounds_of("top:scope").row;
    REQUIRE(at.w > 0);
    view.pointer(Pointer{Pointer::Kind::press, at.x + at.w / 2, at.y + at.h / 2});
    view.pointer(Pointer{Pointer::Kind::release, at.x + at.w / 2, at.y + at.h / 2});
  }
  serve(view, held);
  press(view, Key::down);
  CHECK(view.focused() == "cell:lantern.met#facts/word");
}

TEST_CASE("while another scope's members are on their way focus stands by name, and chooses no other row (D430)") {
  // A list page with a scope and nothing of protocol 1.36: its list the season's, its table too.
  const auto plain = [](Json& pages) {
    Json& p = page_of(pages, "demo.folk");
    p["master"].erase("unscoped");
    p["master"]["detail"] = "lantern.lighting";
    p["tabs"] = Json::array({{{"id", "one"}, {"name", "One"}, {"sections", Json::array({{{"id", "season"}, {"title", "Season"},
        {"blocks", Json::array({{{"kind", "component"}, {"component", "table"}, {"topic", "lantern.season"}}})}}})}}});
    p["related"] = Json::array({"demo.keepers"});
  };
  auto held = folk_topics();
  const Json table = Json::parse(R"({"columns": [{"id": "what", "label": "What"}, {"id": "state", "label": "Kept",
      "switch": {"on": "On", "off": "Off", "command": "lantern.trim", "key": "id"}}],
      "rows": [{"id": "word", "what": "Their word", "state": "Off"}]})");
  held["lantern.season/winter"] = table;
  held["lantern.season/autumn"] = table;
  Json rows = Json::array({Json{{"id", "ivo"}, {"name", "Ivo Farrow"}}});
  for (int i = 0; i < 12; ++i) {
    rows.push_back(Json{{"id", "a" + std::to_string(i)}, {"name", "Someone"}});
  }
  held["lantern.folk/autumn"]["rows"] = rows;
  PageView view = loaded_changed("demo", "demo.folk", plain);
  serve(view, held);
  press(view, Key::right);
  REQUIRE(down_to(view, "cell:lantern.season/word"));
  Json autumn = held.at("lantern.seasons");
  autumn["current"] = "autumn";
  view.set_topic("lantern.seasons", autumn);
  CHECK(view.chosen() == "ivo");
  view.set_topic("lantern.folk/autumn", held["lantern.folk/autumn"]);
  CHECK(view.chosen() == "ivo");
  CHECK(view.focused().rfind("item:", 0) != 0);
  // Rows come and go at the head of the list meanwhile: nothing is chosen by it.
  rows.insert(rows.begin(), Json{{"id", "b"}, {"name", "Someone"}});
  view.set_topic("lantern.folk/autumn", Json{{"columns", Json::array()}, {"rows", rows}});
  CHECK(view.chosen() == "ivo");
  view.set_topic("lantern.season/autumn", table);
  CHECK(view.focused() == "cell:lantern.season/word");
  CHECK(view.chosen() == "ivo");
}

TEST_CASE("what a page's focus waited for stays with it: another page is opened as ever (D306, D430)") {
  const auto held = folk_topics();
  PageView view = loaded("demo", "demo.folk");
  serve(view, held);
  press(view, Key::right);
  REQUIRE(view.focused() == "tab:met");
  next_scope(view, held);
  view.set_topic("lantern.seasons", Json{{"choices", Json::array()}});
  REQUIRE(view.open("demo.keepers"));
  const std::string first(view.focused());
  serve(view, held);
  CHECK(view.focused().rfind("tab:", 0) != 0);
  CHECK(view.focused().rfind("section:", 0) != 0);
  CAPTURE(first);
  // And the plain list gone back to is at the row it chose, not at its first.
  auto none = held;
  none["lantern.seasons"] = Json{{"choices", Json::array()}};
  REQUIRE(view.open("demo.folk"));
  serve(view, none);
  serve(view, none);
  for (int i = 0; i < 8 && view.focused() != "item:lantern.folk/sib"; ++i) {
    press(view, Key::down);
  }
  REQUIRE(view.chosen() == "sib");
  REQUIRE(view.open("demo.keepers"));
  REQUIRE(view.open("demo.folk"));
  serve(view, none);
  serve(view, none);
  CHECK(view.chosen() == "sib");
  CHECK(view.focused() == "item:lantern.folk/sib");
  view.focus_rail(false);
  press(view, Key::previous_page);
  press(view, Key::next_page);
  REQUIRE(view.page() == "demo.folk");
  serve(view, none);
  serve(view, none);
  CHECK(view.chosen() == "sib");
  press(view, Key::right);
  CHECK(view.focused() == "item:lantern.folk/sib");
}

TEST_CASE("a field whose tab goes ends its edit as it stands: no change made of a field not typed in (D432)") {
  const auto held = folk_topics();
  const auto in_notes = [&](PageView& view) {
    serve(view, held);
    press(view, Key::next_tab);
    press(view, Key::next_tab);
    REQUIRE(down_to(view, "editor:folk_notes/0/f/brief"));
    press(view, Key::activate);
    REQUIRE(view.editing());
  };
  // Opened, nothing typed, and the document published again with new words: they stand.
  PageView view = loaded("demo", "demo.folk");
  in_notes(view);
  Json newer = held.at("lantern.note/ivo");
  newer["rev"] = 2;
  newer["fields"][0]["value"] = "Ferries at dawn";
  view.set_topic("lantern.note/ivo", newer);
  REQUIRE(view.open("demo.keepers"));
  CHECK_FALSE(view.editing());
  const grace::view::EditorState* st = view.editor_state("lantern.note/ivo");
  CHECK((st == nullptr || !st->dirty()));
  // A form's field, its tab gone under it: the keys are the page's, and its words are there when it is back.
  PageView form = loaded_changed("demo", "demo.folk", [](Json& pages) {
    page_of(pages, "demo.folk")["tabs"][1]["sections"][0]["blocks"][0] =
        Json{{"kind", "form"}, {"command", "keepers.hire"}, {"submit", "Hire"},
             {"fields", Json::array({{{"id", "name"}, {"label", "Name"}, {"max", 32}}})}};
  });
  serve(form, held);
  press(form, Key::next_tab);
  REQUIRE(down_to(form, "field:said/0/name"));
  press(form, Key::activate);
  type(form, "Ada");
  Json quiet = held.at("lantern.met/winter.ivo");
  quiet.erase("talk");
  form.set_topic("lantern.met/winter.ivo", quiet);
  CHECK_FALSE(form.editing());
  CHECK(form.focused() == "tab:met");
  press(form, Key::down);
  CHECK(form.focused() == "tab:notes");
  form.set_topic("lantern.met/winter.ivo", held.at("lantern.met/winter.ivo"));
  press(form, Key::up);
  CHECK(shows(laid_out(form), "Ada") == (form.tab() == "said"));
}

TEST_CASE("what focus stands on meanwhile is chosen anew as more of the page comes (D430, D432)") {
  auto held = folk_topics();
  held["lantern.seasons"]["current"] = "autumn";
  PageView view = loaded("demo", "demo.folk");
  serve(view, held);
  press(view, Key::down);
  serve(view, held);
  REQUIRE(view.chosen() == "sib");
  press(view, Key::right);
  REQUIRE(tabs_of(view) == "met* said");
  held["lantern.seasons"] = Json{{"choices", Json::array()}};
  view.set_topic("lantern.seasons", held["lantern.seasons"]);
  serve(view, held);
  CHECK(tabs_of(view).empty());  // nothing of him without a season
  CHECK(view.focused() == "item:lantern.folk/sib");
}

TEST_CASE("a list's row with nothing under its name is one line high, and the list still follows its focus (D435)") {
  auto held = folk_topics();
  Json rows = Json::array();
  for (int i = 0; i < 60; ++i) {
    Json row{{"id", "p" + std::to_string(i)}, {"name", "Someone " + std::to_string(i)}};
    if (i % 3 != 0) {
      row["place"] = i % 3 == 1 ? "The net loft" : "";
    }
    rows.push_back(row);
  }
  held["lantern.folk/winter"]["rows"] = rows;
  PageView view = loaded("demo", "demo.folk");
  serve(view, held);
  DisplayList list;
  const auto lay = [&] { view.layout(Viewport{1280, 720}, test::fonts(), list); };
  lay();
  const auto row_of = [&](int i) { return view.bounds_of("item:lantern.folk/p" + std::to_string(i)).row; };
  CHECK(row_of(0).h < row_of(1).h - 10);
  CHECK(row_of(2).h == row_of(0).h);  // an empty word is none
  CHECK(row_of(1).y == doctest::Approx(row_of(0).bottom()));
  CHECK(row_of(3).y == doctest::Approx(row_of(2).bottom()));
  // Down the whole list and back: the row in focus is in sight whole, whatever its height.
  const auto in_sight = [&](int i) {
    const Rect r = row_of(i);
    return view.focused() == "item:lantern.folk/p" + std::to_string(i) && r.h > 0 && r.y >= 0 && r.bottom() <= 720;
  };
  for (int i = 1; i < 60; ++i) {
    press(view, Key::down);
    serve(view, held);
    lay();
    REQUIRE_MESSAGE(in_sight(i), i);
  }
  for (int i = 58; i >= 0; --i) {
    press(view, Key::up);
    serve(view, held);
    lay();
    REQUIRE_MESSAGE(in_sight(i), i);
  }
}

TEST_CASE("nothing is said of a topic on its way for a moment, then it is, and at once where it was empty (D437)") {
  PageView view = loaded("demo", "demo.overview");
  DisplayList list;
  const auto says = [&] {
    view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
    return list.dump().find("Nothing to show.") != std::string::npos;
  };
  view.tick(5000);
  REQUIRE(view.open("demo.overview"));
  CHECK_FALSE(says());
  CHECK(view.timed());  // the host wakes for it
  CHECK(view.next_due() == 5250);
  CHECK_FALSE(view.tick(5200));
  CHECK_FALSE(says());
  CHECK(view.tick(5250));
  CHECK(says());
  CHECK_FALSE(view.timed());
  // Here in time: never said. Gone to another page and back: a new wait.
  REQUIRE(view.open("demo.keepers"));
  view.tick(6000);
  REQUIRE(view.open("demo.overview"));
  CHECK_FALSE(says());
  for (const std::string& topic : view.component_topics()) {
    view.set_topic(topic, Json::object({{"tiles", Json::array()}, {"sentence", "The lamp is lit."}}));
  }
  CHECK_FALSE(view.tick(6300));
  view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
  CHECK(list.dump().find("The lamp is lit.") != std::string::npos);
}

TEST_CASE("a section opened before its topic is there fades in when it is, or as its words are said (D325, D437)") {
  DisplayList list;
  for (const bool answered : {true, false}) {
    PageView view = loaded("demo", "demo.log");
    view.tick(5000);
    REQUIRE(view.open("demo.log"));
    view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
    const std::uint64_t serial = list.reveal_serial;
    REQUIRE(down_to(view, "section:journal"));
    press(view, Key::activate);
    view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
    CHECK(list.reveal_end == list.reveal_first);
    CHECK(list.reveal_serial == serial);  // nothing to fade yet: the present thread's fade does not begin
    if (answered) {
      view.set_topic("lantern.journal", Json::parse(R"({"rows": [{"line": "The wick was trimmed."}]})"));
    } else {
      REQUIRE(view.tick(5250));
    }
    view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
    CHECK(list.reveal_serial == serial + 1);
    bool within = false;  // its own words, not another section's
    for (std::uint32_t i = list.reveal_first; i < list.reveal_end; ++i) {
      const Item& item = list.items[i];
      within = within || (item.shape == Shape::text &&
                          std::string_view(list.text).substr(item.text_first, item.text_size) ==
                              (answered ? "The wick was trimmed." : "Nothing to show."));
    }
    CHECK(within);
    view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
    CHECK(list.reveal_serial == serial + 1);
  }
}

TEST_CASE("the editor in game: neither Restore nor Reset where nothing is saved, Reset for what is typed (D436)") {
  PageView view = notes_view();
  Json note = demo_topic("lantern.note/harbour-mouth");
  const auto has = [&](const char* name) {
    DisplayList list;
    view.layout(Viewport{1920, 1080, 1.25f}, test::fonts(), list);
    const std::string stop = std::string("editor:your_notes/0/") + name;
    return view.bounds_of(stop).control.w > 0;
  };
  view.set_topic("lantern.note/harbour-mouth", note);
  CHECK(has("restore"));
  CHECK(has("reset"));
  note["saved"] = true;
  view.set_topic("lantern.note/harbour-mouth", note);
  CHECK(has("restore"));
  note["saved"] = false;
  view.set_topic("lantern.note/harbour-mouth", note);
  CHECK(has("save"));
  CHECK_FALSE(has("restore"));
  CHECK_FALSE(has("reset"));
  REQUIRE(move_to(view, "editor:your_notes/0/f/brief"));
  press(view, Key::activate);
  type(view, "x");
  CHECK(has("reset"));  // what is typed can be let go of
  CHECK_FALSE(has("restore"));
}

TEST_CASE("a change stays as the player chose it until its mod has answered, whatever state comes first (D440)") {
  PageView view = loaded("demo", "demo.behaviour");
  const std::string key = "lantern.brightness";
  const auto is = [&](double want) { return view.value(key) == Json(want); };
  const auto state = [&](double at) { view.set_values(Json{{key, at}, {"lantern.gap_s", 2.5}}); };
  const auto step = [&] {
    const Action sent = view.input(Input{Key::right, false});
    REQUIRE(sent.kind == Action::Kind::command);
    view.change_sent(key);
    return sent.command.args["value"].get<double>();
  };
  view.tick(1000);
  state(0.5);
  move_to(view, "setting:" + key);
  REQUIRE(view.focused() == "setting:" + key);
  // A slider held against a mod two steps behind: each step is from the last, and the older states change nothing.
  CHECK(step() == doctest::Approx(0.55));
  CHECK(step() == doctest::Approx(0.6));
  state(0.55);
  view.accepted(key);
  CHECK(is(0.6));
  CHECK(step() == doctest::Approx(0.65));
  state(0.6);
  view.accepted(key);
  CHECK(is(0.65));
  // The last one answered before its state: still shown, then the state's own, and nothing waits any more.
  view.accepted(key);
  CHECK(is(0.65));
  CHECK(view.timed());
  state(0.65);
  CHECK(is(0.65));
  CHECK_FALSE(view.timed());
  state(0.3);
  CHECK(is(0.3));
  // The mod makes something else of it, and says so before its answer: shown in a moment, there being no newer state.
  CHECK(step() == doctest::Approx(0.35));
  state(0.4);
  view.accepted(key);
  CHECK(is(0.35));
  CHECK(view.next_due() == 2000);
  CHECK_FALSE(view.tick(1900));
  CHECK(view.tick(2000));
  CHECK(is(0.4));
  // Refused, with a newer choice on its way: that one stands; refused as well: the mod's own again.
  CHECK(step() == doctest::Approx(0.45));
  CHECK(step() == doctest::Approx(0.5));
  view.refused(key, "Not now: the keeper is trimming the wick.");
  view.restore(key, Json(0.4));
  CHECK(is(0.5));
  view.refused(key, "Not now: the keeper is trimming the wick.");
  view.restore(key, Json(0.4));
  CHECK(is(0.4));
  state(0.45);
  CHECK(is(0.45));  // nothing holds the mod's own values back
}

TEST_CASE("the page changed under a setting's typed words ends its edit (D375)") {
  PageView view = loaded("demo", "demo.behaviour");
  press(view, Key::next_tab);
  press(view, Key::next_tab);
  move_to(view, "setting:lantern.keeper");
  REQUIRE(view.focused() == "setting:lantern.keeper");
  press(view, Key::activate);
  REQUIRE(view.editing());
  type(view, "x");
  REQUIRE(view.open("demo.keepers"));
  CHECK_FALSE(view.editing());
}

TEST_CASE("a scoped page without a list opened before its scope is here shows no wrong tab first (D432)") {
  const auto held = folk_topics();
  const auto seasons_first = [](Json& pages) {
    Json& year = page_of(pages, "demo.year");
    Json season = {{"id", "season"}, {"name", "Season"}, {"shown_with", {{"topic", "lantern.season"}}},
                   {"sections", Json::array({{{"id", "totals"}, {"title", "Totals"}, {"blocks", Json::array({{
                       {"kind", "component"}, {"component", "key_value_list"}, {"topic", "lantern.season"}}})}}})}};
    Json plain = {{"id", "plain"}, {"name", "Plain"}, {"sections", Json::array({{{"id", "words"}, {"title", "Words"},
                   {"blocks", Json::array({{{"kind", "component"}, {"component", "statement"},
                                            {"props", {{"text", "The year in short."}}}}})}}})}};
    year.erase("sections");
    year["tabs"] = Json::array({season, plain});
    pages.erase("graphs");
  };
  PageView view = loaded_changed("demo", "demo.year", seasons_first);
  CHECK(view.tab().empty());
  CHECK(view.timed());
  view.set_topic("lantern.seasons", held.at("lantern.seasons"));
  CHECK(view.tab().empty());
  view.set_topic("lantern.season/winter", held.at("lantern.season/winter"));
  CHECK(view.tab() == "season");
  // None comes: the plain one, after the moment.
  PageView without = loaded_changed("demo", "demo.year", seasons_first);
  serve(without, {});
  CHECK(without.tab() == "plain");
  CHECK_FALSE(without.timed());
}

// ---- A section that comes and goes, a picker beside a picker, a picker's own words, a field's example (1.37, D443 to D445).

namespace {

bool draws(PageView& view, std::string_view words, Viewport at = Viewport{1920, 1080, 1.0f}) {
  DisplayList list;
  view.layout(at, test::fonts(), list);
  return list.dump().find(words) != std::string::npos;
}

}  // namespace

TEST_CASE("a section is there while its topic has something, and says nothing of it otherwise (D443)") {
  const Json oils = demo_topic("lantern.oils");
  Json none = oils;
  none.erase("order");
  PageView view = loaded("demo", "demo.keepers");
  view.set_topic("lantern.oils", none);
  const auto stop = [&] {
    const auto all = view.structure();
    return std::any_of(all.begin(), all.end(), [](const PageView::Element& e) { return e.name == "section:order"; });
  };
  CHECK_FALSE(draws(view, "On its way"));
  CHECK_FALSE(stop());
  view.set_topic("lantern.oils", oils);
  CHECK(draws(view, "On its way"));
  CHECK(draws(view, "Two casks of olive oil"));
  CHECK(stop());
  for (const Json& nothing : {Json(), Json(false), Json(0), Json(""), Json::array(), Json::object()}) {
    Json body = oils;
    body["order"] = nothing;
    view.set_topic("lantern.oils", body);
    CHECK_FALSE(draws(view, "On its way"));
    view.set_topic("lantern.oils", oils);
    CHECK(draws(view, "On its way"));
  }
}

TEST_CASE("while a section is not known of, the page ends above it for a moment, so that nothing comes in over it (D443)") {
  const auto order_second = [](Json& pages) {
    Json& sections = page_of(pages, "demo.keepers")["sections"];
    Json order = sections.back();
    REQUIRE(order["id"] == "order");
    sections.erase(sections.size() - 1);
    sections.insert(sections.begin() + 1, order);
  };
  PageView view = loaded_changed("demo", "demo.keepers", order_second);
  CHECK(draws(view, "\"Roster\""));
  CHECK_FALSE(draws(view, "Hire a keeper"));
  CHECK(view.timed());
  view.set_topic("lantern.oils", demo_topic("lantern.oils"));
  CHECK(draws(view, "On its way"));
  CHECK(draws(view, "Hire a keeper"));
  // Never published: the page without it, once its moment is over.
  PageView without = loaded_changed("demo", "demo.keepers", order_second);
  without.tick(1000);
  CHECK_FALSE(draws(without, "Hire a keeper"));
  without.tick(1300);
  CHECK(draws(without, "Hire a keeper"));
  CHECK_FALSE(draws(without, "On its way"));
  // Focus waits for the first control where nothing above has one.
  PageView first = loaded_changed("demo", "demo.keepers", [&](Json& pages) {
    order_second(pages);
    Json& sections = page_of(pages, "demo.keepers")["sections"];
    sections.erase(sections.begin());
  });
  first.set_topic("lantern.oils", demo_topic("lantern.oils"));
  CHECK(first.focused() == "field:hire/0/name");
  // A setting searched for, under where the page ends: found as soon as it is drawn, whether the section came or not.
  for (const bool comes : {true, false}) {
    PageView sought = loaded_changed("demo", "demo.keepers", order_second);
    sought.tick(1000);
    REQUIRE(sought.open("demo.overview"));
    sought.reveal("lantern.oil_kind");
    if (comes) {
      sought.set_topic("lantern.oils", demo_topic("lantern.oils"));
    } else {
      sought.tick(1300);
    }
    CHECK(sought.focused() == "setting:lantern.oil_kind");
  }
}

TEST_CASE("a section that goes with focus in it: the next stop of the page's own, and back in it if it comes back (D443)") {
  auto held = folk_topics();
  PageView view = loaded("demo", "demo.setup");
  Json step = held["lantern.setup"];
  step["step"] = "flame";
  view.set_topic("lantern.setup", step);
  CHECK(view.focused() == "shortcut:lantern.colour");  // its first section is there already
  view.set_topic("lantern.oils", held["lantern.oils"]);
  view.set_topic("lantern.grades", held["lantern.grades"]);
  CHECK(view.focused() == "shortcut:lantern.colour");
  REQUIRE(down_to(view, "shortcut:lantern.oil_grade"));
  Json none = held["lantern.oils"];
  none["stock"] = nullptr;
  view.set_topic("lantern.oils", none);
  CHECK(view.focused() == "shortcut:lantern.brightness");  // the last before it, never one of the flow's buttons
  view.set_topic("lantern.oils", held["lantern.oils"]);
  CHECK(view.focused() == "shortcut:lantern.oil_grade");
  view.set_topic("lantern.oils", none);
  press(view, Key::up);  // the player goes on
  const std::string on = view.focused();
  CHECK(on == "shortcut:lantern.colour");
  view.set_topic("lantern.oils", held["lantern.oils"]);
  CHECK(view.focused() == on);
}

TEST_CASE("a section on a list's detail stays as it was for the row before until the new row's comes (D443)") {
  PageView view = loaded_changed("demo", "demo.lamps", [](Json& pages) {
    page_of(pages, "demo.lamps")["tabs"][0]["sections"].push_back(
        Json{{"id", "tale"}, {"title", "Its tale"}, {"shown_with", {{"topic", "lantern.lamp"}, {"field", "sentence"}}},
             {"blocks", Json::array({{{"kind", "component"}, {"component", "stat_tiles"}, {"topic", "lantern.lamp"}}})}});
  });
  auto held = folk_topics();
  serve(view, held);
  REQUIRE(draws(view, "Its tale"));
  press(view, Key::down);
  CHECK(draws(view, "Its tale"));  // the next lamp's on its way
  Json untold = held["lantern.lamp/fish-steps"];
  untold.erase("sentence");
  view.set_topic("lantern.lamp/fish-steps", untold);
  CHECK_FALSE(draws(view, "Its tale"));
}

TEST_CASE("what a section is shown with, at registration (D443)") {
  const auto settings = test::decoded<grace::protocol::SettingsDescription>(test::space("demo").settings);
  const auto why_not = [&](std::string_view page, std::size_t at, const Json& with) {
    Json pages = Json::parse(test::space("demo").pages);
    Json& one = page_of(pages, page);
    (one.contains("tabs") ? one["tabs"][1]["sections"][at] : one["sections"][at])["shown_with"] = with;
    PageView view;
    std::string why;
    return view.load(test::decoded<grace::protocol::SpacePages>(pages.dump()), settings, why) ? std::string("ok") : why;
  };
  CHECK(why_not("demo.keepers", 0, {{"topic", "lantern.status"}}) == "ok");
  CHECK(why_not("demo.setup", 0, {{"topic", "lantern.status"}, {"field", "hushed"}}) == "ok");  // in a flow's step
  const auto says = [&](const std::string& why, std::string_view words) {
    CAPTURE(why);
    CHECK(why.find(words) != std::string::npos);
  };
  for (const char* topic : {"lantern.nowhere", "lantern.journal", "space.state", "settings", "lantern.season"}) {
    says(why_not("demo.keepers", 0, {{"topic", topic}}), "section roster is shown with a state topic of the space's");
  }
  says(why_not("demo.keepers", 0, {{"topic", "lantern.status"}, {"field", "a field"}}), "is shown with a state topic");
  says(why_not("demo.keepers", 2, {{"topic", "lantern.status"}}), "section oil is a setting's home, and may not be shown (D443)");
}

TEST_CASE("a picker stands on the row of the one it goes with, on its page and among shortcuts (D444)") {
  const auto held = folk_topics();
  for (const bool shortcut : {false, true}) {
    CAPTURE(shortcut);
    PageView view = loaded("demo", shortcut ? "demo.setup" : "demo.keepers");
    if (shortcut) {
      Json step = held.at("lantern.setup");
      step["step"] = "flame";
      view.set_topic("lantern.setup", step);
    }
    view.set_topic("lantern.oils", held.at("lantern.oils"));
    view.set_topic("lantern.grades", held.at("lantern.grades"));
    const std::string kind = shortcut ? "shortcut:" : "setting:";
    REQUIRE(down_to(view, kind + "lantern.oil_kind"));
    CHECK(draws(view, "\"Grade\""));
    CHECK_FALSE(draws(view, "The oil's grade"));
    const PageView::Bounds oil = view.bounds_of(kind + "lantern.oil_kind");
    const PageView::Bounds grade = view.bounds_of(kind + "lantern.oil_grade");
    CHECK(oil.row.y == grade.row.y);
    CHECK(grade.row.x >= oil.row.right());
    CHECK(oil.control.w == grade.control.w);
    CHECK(oil.control.right() <= oil.row.right() + 0.5f);
    press(view, Key::down);
    CHECK(view.focused() == kind + "lantern.oil_grade");  // two stops, the first one's first
    const Action next = press(view, Key::right);
    CHECK(next.command.args == Json::object({{"key", "lantern.oil_grade"}, {"value", "first"}}));
    // Its help opens under its own half, and the first stays where it is.
    CHECK(draws(view, "How the oil was pressed"));
    CHECK(view.bounds_of(kind + "lantern.oil_kind").control.y == oil.control.y);
    // The smallest window has the room, each list narrower; at a larger Menu size there is none: a row each, the second
    // by its whole name.
    CHECK(draws(view, "\"Grade\"", Viewport{640, 480, 1.0f}));
    CHECK(view.bounds_of(kind + "lantern.oil_grade").control.w >= 160);
    const Viewport small{640, 480, 1.5f};
    draws(view, "", small);
    press(view, Key::up);
    draws(view, "", small);
    press(view, Key::down);
    CHECK(draws(view, "The oil's grade", small));
    const PageView::Bounds under = view.bounds_of(kind + "lantern.oil_grade");
    const PageView::Bounds over = view.bounds_of(kind + "lantern.oil_kind");
    CHECK((over.row.h == 0 || under.row.y > over.row.y));
  }
}

TEST_CASE("a picker with nothing to choose from says its topic's own words, whole, and none while they are on their way "
          "(D437, D445)") {
  const auto held = folk_topics();
  PageView view = loaded("demo", "demo.keepers");
  view.tick(1000);
  view.set_topic("lantern.oils", held.at("lantern.oils"));
  REQUIRE(down_to(view, "setting:lantern.oil_grade"));
  CHECK_FALSE(draws(view, "Nothing to choose from yet"));
  CHECK(view.timed());
  view.tick(1300);
  CHECK(draws(view, "Nothing to choose from yet"));
  const std::string words = "The store has no grades of this oil. Order some on the harbour's own page, and it lists them here.";
  view.set_topic("lantern.grades", Json{{"choices", Json::array()}, {"empty", words}});
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  const std::string dump = list.dump();
  CHECK(dump.find("The store has no grades") != std::string::npos);
  CHECK(dump.find("lists them here.") != std::string::npos);  // wrapped, never cut
  CHECK(dump.find("Nothing to choose from yet") == std::string::npos);
  for (const Json& bad : {Json(std::string(121, 'x')), Json(""), Json(7), Json()}) {
    view.set_topic("lantern.grades", Json{{"choices", Json::array()}, {"empty", bad}});
    CHECK(draws(view, "Nothing to choose from yet"));
  }
  view.set_topic("lantern.grades", held.at("lantern.grades"));
  CHECK_FALSE(draws(view, "The store has no grades"));  // it has some
}

TEST_CASE("a picker with nothing chosen and nothing to choose from says why in its box, and its row is no taller (D447)") {
  const auto held = folk_topics();
  PageView view = loaded("demo", "demo.keepers");
  view.set_topic("lantern.oils", held.at("lantern.oils"));
  DisplayList list;
  const auto row_of = [&](const char* words) {  // the item with those words, and where the next section's title is
    view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
    const Item* item = item_with(list, words);
    const Item* next = item_with(list, "From a roster file");
    REQUIRE(next != nullptr);
    return std::pair<const Item*, float>{item, next->rect.y};
  };
  view.set_topic("lantern.grades", held.at("lantern.grades"));
  const float plain = row_of("Grade").second;
  view.set_topic("lantern.grades", Json{{"choices", Json::array()}, {"empty", "Order some oil first"}});
  const auto [words, inside] = row_of("Order some oil first");
  REQUIRE(words != nullptr);
  CHECK(words->colour == grace::tokens::Colour::ink_mute);
  CHECK(inside == plain);
  const Item* label = item_with(list, "Grade");
  REQUIRE(label != nullptr);
  CHECK(words->rect.x > label->rect.right());  // in the box, not under the label
  // Too long for the box: under the row, as beside a value.
  view.set_topic("lantern.grades", Json{{"choices", Json::array()},
                                        {"empty", "Order some oil first, on the harbour's page, and wait for it"}});
  CHECK(row_of("Grade").second > plain);
}

TEST_CASE("a table's first column gives way to its own words before another wraps or goes (D446)") {
  // A service's row: a key, how it stands and its models beside four buttons' room, on a Steam Deck.
  const Json services = Json::parse(R"({"columns": [{"id": "name", "label": "Keeper"}, {"id": "post", "label": "Post"},
    {"id": "state", "label": "How it stands"}, {"id": "lamps", "label": "Lamps"}],
    "rows": [{"id": "k1", "name": "Orla Venn", "post": "North", "state": "Cooling down, 42 s left", "lamps": "214 lamps"}]})");
  PageView view = loaded("demo", "demo.keepers");
  view.set_topic("lantern.keepers", services);
  DisplayList list;
  float first_room = 0;
  for (const auto& [w, h] : {std::pair<int, int>{1920, 1080}, {1280, 800}, {1000, 700}}) {
    view.layout(Viewport{static_cast<float>(w), static_cast<float>(h), 1.0f}, test::fonts(), list);
    const Item* name = item_with(list, "Orla Venn");
    const Item* post = item_with(list, "North");
    const Item* state = item_with(list, "Cooling down, 42 s left");  // whole, on one line
    REQUIRE_MESSAGE((name != nullptr && post != nullptr && state != nullptr), w);
    CHECK(item_with(list, "214 lamps") != nullptr);
    CHECK(post->rect.x >= name->rect.right());
    CHECK((first_room == 0 || post->rect.x - name->rect.x <= first_room));
    first_room = post->rect.x - name->rect.x;
  }
}

TEST_CASE("a press on a switch while a field is typed in sends the field's words, and is given again (D481)") {
  PageView view = loaded("demo", "demo.behaviour");
  press(view, Key::next_tab);
  press(view, Key::next_tab);
  move_to(view, "setting:lantern.keeper");
  REQUIRE(view.focused() == "setting:lantern.keeper");
  press(view, Key::activate);
  REQUIRE(view.editing());
  type(view, " of the stair");
  DisplayList list;
  const Viewport port{1920, 1080, 1.0f};
  view.layout(port, test::fonts(), list);
  // Another control of the page, pressed while the field is open.
  Rect other{};
  std::string name;
  for (const auto& [id, bounds] : view.all_bounds()) {
    if (id.starts_with("setting:") && id != "setting:lantern.keeper" && bounds.control.w > 0) {
      other = bounds.control;
      name = id;
    }
  }
  REQUIRE(other.w > 0);
  const Pointer on{Pointer::Kind::press, other.x + other.w / 2, other.y + other.h / 2};
  const Action first = view.pointer(on);
  CHECK(first.kind == Action::Kind::command);
  CHECK(first.command.args["key"] == "lantern.keeper");
  CHECK_FALSE(view.editing());
  Pointer again;
  REQUIRE(view.press_left());
  view.layout(port, test::fonts(), list);
  REQUIRE(view.take_press(again));
  CHECK_FALSE(view.press_left());
  CHECK_FALSE(view.take_press(again));  // once
  view.pointer(again);
  CHECK(view.focused() == name);
  CHECK_FALSE(view.take_press(again));
  // Words left as they were send nothing: that press acts by itself, as ever.
  move_to(view, "setting:lantern.keeper");
  press(view, Key::activate);
  view.layout(port, test::fonts(), list);
  view.pointer(on);
  CHECK_FALSE(view.take_press(again));
  CHECK(view.focused() == name);
}

TEST_CASE("a press given again reaches the element it was made on, though a refusal moved the page, and no other (D490)") {
  const Viewport port{1920, 1080, 1.0f};
  DisplayList list;
  // The rows under a slider, each pressed at its very top while a number out of the slider's bounds stands typed in it:
  // the words that refuse it come under the slider, and every row below goes down by a line.
  const auto typed_in = [&] {
    PageView view = loaded("graceui", "graceui.menu");
    REQUIRE(move_to(view, "setting:ui.scale"));
    press(view, Key::activate);
    type(view, "3");
    view.layout(port, test::fonts(), list);
    REQUIRE(view.editing());
    return view;
  };
  std::vector<std::string> below;
  {
    const PageView view = typed_in();
    float slider = 0;
    for (const auto& [id, bounds] : view.all_bounds()) {
      slider = id == "setting:ui.scale" ? bounds.row.y : slider;
    }
    for (const auto& [id, bounds] : view.all_bounds()) {
      if (id.starts_with("setting:") && bounds.row.y > slider && bounds.row.h > 0) {
        below.push_back(id);
      }
    }
  }
  REQUIRE(below.size() >= 3);
  int moved = 0;
  for (const std::string& name : below) {
    CAPTURE(name);
    PageView view = typed_in();
    Rect was{};
    for (const auto& [id, bounds] : view.all_bounds()) {
      was = id == name ? bounds.row : was;
    }
    const Pointer on{Pointer::Kind::press, was.x + 4, was.y + 1};
    CHECK(view.pointer(on).kind == Action::Kind::none);  // refused: no command
    REQUIRE(view.press_left());
    view.layout(port, test::fonts(), list);
    Pointer again;
    REQUIRE(view.take_press(again));
    moved += again.y > on.y ? 1 : 0;
    view.pointer(again);
    CHECK(view.focused() == name);
  }
  CHECK(moved == static_cast<int>(below.size()));
  // What was pressed has gone by then: nothing else is pressed in its place.
  PageView view = typed_in();
  Rect was{};
  for (const auto& [id, bounds] : view.all_bounds()) {
    was = id == below.front() ? bounds.row : was;
  }
  view.pointer(Pointer{Pointer::Kind::press, was.x + 4, was.y + 1});
  REQUIRE(view.press_left());
  view.open("graceui.hotkeys");
  view.layout(port, test::fonts(), list);
  Pointer again;
  CHECK_FALSE(view.take_press(again));
  CHECK_FALSE(view.press_left());
}

TEST_CASE("a page of a later version says so after its name, on the rail and in its header (G7, D482)") {
  // The demo's Festival arrives later; its neighbours on the rail are there now.
  const auto tags = [](const DisplayList& list, std::string_view words) {
    std::vector<Rect> found;
    for (const Item& item : list.items) {
      if (item.shape == Shape::text && words_of(list, item) == words) {
        found.push_back(item.rect);
      }
    }
    return found;
  };
  DisplayList list;
  const Viewport port{1920, 1080, 1.0f};
  PageView view = loaded("demo", "demo.log");
  view.layout(port, test::fonts(), list);
  const std::vector<Rect> row = tags(list, "LATER").empty() ? tags(list, "Later") : tags(list, "LATER");
  const std::vector<Rect> name = tags(list, "Festival");
  REQUIRE(row.size() == 1);
  REQUIRE(name.size() == 1);
  CHECK(row[0].x > name[0].right());
  CHECK(row[0].right() < 240);  // within the rail
  PageView open = loaded("demo", "demo.festival");
  open.layout(port, test::fonts(), list);
  CHECK((tags(list, "LATER").size() + tags(list, "Later").size()) == 2);  // the rail's, and the header's
}

TEST_CASE("a switch says On or Off before it wherever one is drawn, and its knob is a plain grey while it is off (D480)") {
  using grace::tokens::Colour;
  // A setting's row, a header's switch and the Quick switches, each on and off.
  const auto told = [](const DisplayList& list, bool on) {
    int words = 0;
    for (const Item& item : list.items) {
      words += item.shape == Shape::text && words_of(list, item) == (on ? "On" : "Off") ? 1 : 0;
    }
    return words;
  };
  const auto knobs = [](const DisplayList& list, Colour ink) {
    int count = 0;
    for (const Item& item : list.items) {
      count += item.shape == Shape::circle && item.colour == ink && item.rect.w == 16 ? 1 : 0;
    }
    return count;
  };
  DisplayList list;
  const Viewport port{1920, 1080, 1.0f};
  // demo.watch's four switches; other rows may say On or Off too.
  PageView view = loaded("demo", "demo.watch");
  for (const bool on : {true, false}) {
    view.set_values(Json{{"lantern.hour_bell", on}, {"lantern.fog_bell", on}, {"lantern.wakes_watch", on}, {"dial.shown", on}});
    view.layout(port, test::fonts(), list);
    CHECK(knobs(list, on ? Colour::on_gold : Colour::switch_off) == 4);
    CHECK(knobs(list, on ? Colour::switch_off : Colour::on_gold) == 0);
    CHECK(told(list, on) >= 4);
    CHECK(knobs(list, Colour::ink_mute) == 0);
  }
  // A header's switch, whose room does not change as it turns.
  float width = 0;
  for (const bool hushed : {false, true}) {
    PageView overview = loaded("demo", "demo.overview");
    overview.set_topic("lantern.status", Json{{"hushed", hushed}});
    overview.layout(port, test::fonts(), list);
    CHECK(told(list, hushed) >= 1);
    CHECK(knobs(list, hushed ? Colour::on_gold : Colour::switch_off) >= 1);
    const float w = overview.bounds_of("action:hush").row.w;
    CHECK((width == 0 || w == width));
    width = w;
  }
}

TEST_CASE("a table's first column takes more than its third where its words need it and the others leave it (D479)") {
  const std::string said = "I had a sister once who could name every light along this shore, and she never once got them in "
                           "the wrong order, whatever the weather.";
  const auto table = [](const std::string& words, bool more) {
    Json body = {{"columns", {{{"id", "words"}, {"label", "What is said"}}, {{"id", "length"}, {"label", "Length"}, {"numeric", true}}}},
                 {"rows", {{{"id", "k1"}, {"words", words}, {"length", "8.5 s"}}}}};
    if (more) {  // one that needs its own share
      body["columns"].push_back({{"id", "where"}, {"label", "Where"}});
      body["rows"][0]["where"] = "In the lamp room over the north stair, by the window that never shuts";
    }
    return body;
  };
  DisplayList list;
  // Where the length's column begins, and how many lines the words take, on a full screen.
  const auto laid = [&](const std::string& words, bool more) {
    PageView view = loaded("demo", "demo.keepers");
    view.set_topic("lantern.keepers", table(words, more));
    view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
    const Item* first = nullptr;
    int lines = 0;
    float right = 0;
    for (const Item& item : list.items) {
      const std::string text(words_of(list, item));
      if (item.shape == Shape::text && !text.empty() && words.find(text) != std::string::npos && text.size() > 3) {
        first = first == nullptr ? &item : first;
        right = std::max(right, item.rect.right());
        ++lines;
      }
    }
    const Item* length = item_with(list, "8.5 s");
    REQUIRE((first != nullptr && length != nullptr));
    CHECK(right <= length->rect.x);
    return std::pair<float, int>{right - first->rect.x, lines};
  };
  const auto [whole, one] = laid(said, false);
  const auto [shared, several] = laid(said, true);
  CHECK(one == 1);
  CHECK(several > 1);  // the other column needs its room: the words wrap, as before
  CHECK(whole > shared);
  // Words short enough for the third keep the line that the other tables' columns stand on.
  PageView view = loaded("demo", "demo.keepers");
  view.set_topic("lantern.keepers", table("Hm.", false));
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  const float short_x = item_with(list, "Length")->rect.x;
  view.set_topic("lantern.keepers", table("Leave the lamp where it stands.", false));
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  CHECK(item_with(list, "Length")->rect.x == short_x);
}

TEST_CASE("a text setting shows its example while it is empty, typed in or not, and never as its value (1.38, D448)") {
  PageView view = loaded("demo", "demo.behaviour");
  press(view, Key::next_tab);
  press(view, Key::next_tab);
  move_to(view, "setting:lantern.keeper");
  REQUIRE(view.focused() == "setting:lantern.keeper");
  CHECK_FALSE(draws(view, "Ada Wickward"));  // it has a value
  press(view, Key::activate);
  view.edit(EditInput{EditKey::select_all});
  view.edit(EditInput{EditKey::backspace});
  CHECK(draws(view, "Ada Wickward"));  // emptied while it is typed in
  type(view, "I");
  CHECK_FALSE(draws(view, "Ada Wickward"));
  view.edit(EditInput{EditKey::backspace});
  const Action sent = view.edit(EditInput{EditKey::enter});
  CHECK(sent.command.args == Json{{"key", "lantern.keeper"}, {"value", ""}});
  DisplayList list;
  view.layout(Viewport{1920, 1080, 1.0f}, test::fonts(), list);
  const Item* words = item_with(list, "Ada Wickward");
  REQUIRE(words != nullptr);
  CHECK(words->colour == grace::tokens::Colour::ink_faint);
}

TEST_CASE("a form's field shows its example while it is empty, and never sends it (D445)") {
  PageView view = loaded("demo", "demo.keepers");
  REQUIRE(move_to(view, "field:hire/0/name"));
  CHECK(draws(view, "Ada Wickward"));
  REQUIRE(move_to(view, "submit:hire/0"));
  const Action sent = press(view, Key::activate);
  CHECK(sent.command.args == Json{{"name", ""}, {"post", ""}, {"notes", ""}});
  view.refused("submit:hire/0", "A keeper has a name.");
  for (int i = 0; i < 3; ++i) {
    press(view, Key::up);
  }
  REQUIRE(view.focused() == "field:hire/0/name");
  press(view, Key::activate);
  type(view, "Orla");
  CHECK_FALSE(draws(view, "Ada Wickward"));
}

TEST_CASE("the top bar opens the browser view, its address blurred until it is asked for, and for a minute (D492)") {
  constexpr const char* kAddress = "127.0.0.1:8642";
  PageView view = loaded("demo", "demo.overview");
  view.tick(1000);
  CHECK_FALSE(shows(laid_out(view), "Open in browser"));  // not served: neither
  view.set_browser(kAddress);
  std::string dump = laid_out(view);
  CHECK(shows(dump, "Open in browser"));
  CHECK(dump.find("8642") == std::string::npos);  // blurred, nothing of it is drawn: the blur is of other words
  CHECK(dump.find("127.") == std::string::npos);
  CHECK_FALSE(view.address_shown());
  const auto value_of = [&](std::string_view name) {
    for (const PageView::Element& e : view.frame()) {
      if (e.name == name) {
        return e.label + ": " + e.value;
      }
    }
    return std::string("none");
  };
  CHECK(value_of("top:address") == "Browser address: Hidden");
  // By the keys: after the search, the button, then the address.
  press(view, Key::search);
  view.edit(EditInput{EditKey::escape});
  REQUIRE(view.focused() == "search");
  press(view, Key::right);
  REQUIRE(view.focused() == "top:browser");
  laid_out(view);
  CHECK(view.footer() == "Enter  Open    ← →  Move    ↓  Page    Esc  Close menu    Backspace  Back");
  CHECK(press(view, Key::activate).kind == Action::Kind::open_browser);
  press(view, Key::right);
  REQUIRE(view.focused() == "top:address");
  laid_out(view);
  CHECK(view.footer() == "Enter  Show    ← →  Move    ↓  Page    Esc  Close menu    Backspace  Back");
  CHECK(press(view, Key::activate).kind == Action::Kind::none);
  CHECK(view.address_shown());
  CHECK(shows(laid_out(view), kAddress));
  CHECK(view.footer() == "Enter  Hide    ← →  Move    ↓  Page    Esc  Close menu    Backspace  Back");
  CHECK(value_of("top:address") == std::string("Browser address: ") + kAddress);
  // A minute, and it blurs again; the host is told when, once nothing else is waited for.
  CHECK(view.timed());
  view.tick(5000);
  CHECK(view.next_due() == 1000 + PageView::kAddressMs);
  view.tick(1000 + PageView::kAddressMs - 1);
  CHECK(view.address_shown());
  CHECK(view.tick(1000 + PageView::kAddressMs));
  CHECK_FALSE(view.address_shown());
  CHECK(laid_out(view).find("8642") == std::string::npos);
  // By the pointer: a press shows it, a second one hides it; the menu's closing hides it.
  const Rect at = view.bounds_of("top:address").row;
  REQUIRE(at.w > 0);
  const auto click = [&](const Rect& r) { return view.pointer(Pointer{Pointer::Kind::press, r.x + 5, r.y + 5}); };
  click(at);
  CHECK(shows(laid_out(view), kAddress));
  click(at);
  CHECK(laid_out(view).find("8642") == std::string::npos);
  click(at);
  CHECK(view.address_shown());
  view.hide_address();
  CHECK(laid_out(view).find("8642") == std::string::npos);
  // Another port: hidden again. No longer served: neither, and the focus goes back to the search.
  click(at);
  view.set_browser("127.0.0.1:9000");
  CHECK_FALSE(view.address_shown());
  const Rect button = view.bounds_of("top:browser").row;
  CHECK(click(button).kind == Action::Kind::open_browser);
  view.set_browser("");
  CHECK_FALSE(shows(laid_out(view), "Open in browser"));
  press(view, Key::right);
  CHECK(view.focused() != "top:browser");
}

TEST_CASE("the top bar's browser button gives way where the bar is short, the address first (D492)") {
  PageView view = loaded("demo", "demo.overview");
  view.set_browser("127.0.0.1:8642");
  int most = 0;
  bool alone = false;
  bool wide = false;
  for (float w = 640; w <= 1920; w += 40) {
    DisplayList list;
    view.layout(Viewport{w, w * 9 / 16, 1.0f}, test::fonts(), list);
    const Rect button = view.bounds_of("top:browser").row;
    const Rect address = view.bounds_of("top:address").row;
    const int here = (button.w > 0 ? 1 : 0) + (address.w > 0 ? 1 : 0);
    CAPTURE(w);
    if (w > 1100 && !wide) {
      wide = true;  // the rail opens out from here, and the bar is shorter for it (§3.13)
      most = 0;
    }
    CHECK(here >= most);  // never fewer in a wider bar
    CHECK((address.w <= 0 || button.w > 0));
    const Rect updates = view.bounds_of("top:live").row;
    REQUIRE(updates.w > 0);
    CHECK((button.w <= 0 || button.x + button.w <= updates.x));
    CHECK((address.w <= 0 || address.x + address.w <= updates.x));
    alone = alone || here == 1;
    most = here;
  }
  CHECK(alone);
  CHECK(most == 2);
}

TEST_CASE("a press on the browser button while Quick switches is open closes the switches alone (D252, D492)") {
  PageView view = loaded("demo", "demo.overview");
  view.set_browser("127.0.0.1:8642");
  laid_out(view);
  press(view, Key::quick);
  REQUIRE(view.quick_open());
  laid_out(view);
  const Rect button = view.bounds_of("top:browser").row;
  REQUIRE(button.w > 0);
  CHECK(view.pointer(Pointer{Pointer::Kind::press, button.x + 5, button.y + 5}).kind == Action::Kind::none);
  CHECK_FALSE(view.quick_open());
}

TEST_CASE("a picture under a number's slider of the size it gives: larger and smaller with it, the default's own edge behind "
          "it, and the row's words beside it (protocol 1.45, D543)") {
  using grace::tokens::Colour;
  PageView view = loaded("demo", "demo.watch");
  DisplayList list;
  // The screens and boxes drawn: a gold edge within the row of `key`, and the default's faint one.
  const auto edge = [&](const std::string& key, Colour colour) -> const Item* {
    const Rect row = view.bounds_of("setting:" + key).row;
    const auto it = std::find_if(list.items.begin(), list.items.end(), [&](const Item& item) {
      return item.shape == Shape::stroke && item.colour == colour && item.rect.y >= row.y && item.rect.bottom() <= row.bottom() &&
             item.rect.x > row.x + row.w / 2;
    });
    return it == list.items.end() ? nullptr : &*it;
  };
  for (const auto& [width, scale] : {std::pair{1920.0f, 1.0f}, std::pair{1280.0f, 1.25f}, std::pair{900.0f, 1.0f}}) {
    CAPTURE(width);
    for (const char* key : {"board.size", "slate.size"}) {
      CAPTURE(key);
      const auto at = [&](double value) {
        view.set_values(Json{{key, value}});
        for (int i = 0; i < 64 && view.focused() != "setting:" + std::string(key); ++i) {
          press(view, std::string_view(key) == "board.size" && view.focused() == "setting:slate.size" ? Key::up : Key::down);
        }
        REQUIRE(view.focused() == "setting:" + std::string(key));
        view.layout(Viewport{width, 1080, scale}, test::fonts(), list);
        const Item* const now = edge(key, Colour::gold);
        REQUIRE(now != nullptr);
        CHECK((edge(key, Colour::ink_faint) != nullptr) == (value != 100));
        return now->rect;
      };
      const Rect own = at(100);
      const Rect large = at(200);
      const Rect small = at(50);
      CHECK(large.h == doctest::Approx(2 * own.h).epsilon(0.06));
      CHECK(large.w == doctest::Approx(2 * own.w).epsilon(0.06));
      CHECK(small.h == doctest::Approx(own.h / 2).epsilon(0.08));
      // The help, open on the row in focus, keeps clear of the picture.
      const Rect row = view.bounds_of("setting:" + std::string(key)).row;
      for (const Item& item : list.items) {
        if (item.shape == Shape::text && item.colour == Colour::ink_mute && item.rect.y > row.y + 30 * scale &&
            item.rect.bottom() < row.bottom() && item.rect.x < row.x + 10) {
          CHECK(item.rect.right() <= row.right() - std::round(184 * scale));
        }
      }
    }
  }
}
