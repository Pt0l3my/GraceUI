// grace-draw (D162): the Menu page's display list tessellated passes the same checker as a mod's panel; a theme changes
// colours and nothing else; shapes have the vertices and fringes they should; hairlines are whole pixels; a second
// frame allocates nothing (invariant 10).
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <memory>
#include <sstream>
#include <utility>

#include "alloc_counter.h"
#include "fake_face.h"
#include "grace/draw/pointer.h"
#include "grace/draw/tessellate.h"
#include "grace/view/list_view.h"
#include "grace/view/page_view.h"

namespace {

using namespace grace;
using view::Item;
using view::Rect;
using view::Shape;

constexpr draw::Atlas kAtlas{view::test::kAtlas, 0.5f / 64, 0.5f / 64};

view::DisplayList menu(float width = 1920, float height = 1080, float scale = 1) {
  view::PageView page;
  std::string why;
  const auto& s = view::test::space("graceui");
  REQUIRE(page.load(view::test::decoded<protocol::SpacePages>(s.pages),
                    view::test::decoded<protocol::SettingsDescription>(s.settings), why));
  REQUIRE(page.open("graceui.menu"));
  view::DisplayList list;
  page.layout(view::Viewport{width, height, scale}, view::test::fonts(), list);
  return list;
}

view::DisplayList one(Item item) {
  view::DisplayList list;
  list.clips.push_back(Rect{0, 0, 400, 400});
  list.items.push_back(item);
  return list;
}

}  // namespace

TEST_CASE("the Menu page passes the checker a mod's panel passes") {
  const view::DisplayList list = menu();
  abi::DrawListData out;
  const draw::Stats stats = draw::tessellate(list, tokens::kGrace.colour, kAtlas, out);
  CHECK(stats.commands >= 1);
  CHECK(stats.vertices > 100);
  abi::DrawContext context;
  context.width = 1920;
  context.height = 1080;
  context.atlas = kAtlas.texture;
  context.atlas_generation = 1;
  CHECK(abi::check_draw_list(out, context) == abi::Refusal::none);
  MESSAGE("the Menu page at 1920x1080: ", stats.items, " items, ", stats.vertices, " vertices, ", stats.indices,
          " indices, ", stats.commands, " commands");
  // Within one submission's bounds (D76), as a mod's would be.
  CHECK(stats.vertices * sizeof(GraceUiDrawVert) <= GRACEUI_DRAW_VERTEX_BYTES_MAX);
  CHECK(stats.commands <= GRACEUI_DRAW_COMMANDS_MAX);
}

TEST_CASE("what just opened and each new row's tint: the vertex runs their items made, to the list's end (D325)") {
  view::DisplayList list = one(Item{});
  list.items[0].rect = Rect{0, 0, 10, 10};
  for (int i = 1; i < 4; ++i) {
    list.items.push_back(list.items[0]);  // four plain quads, four vertices each
  }
  list.reveal_first = 1;
  list.reveal_end = 3;
  list.reveal_serial = 7;
  list.tints[0] = {3, 1234};
  list.tint_count = 1;
  abi::DrawListData out;
  CHECK(draw::tessellate(list, tokens::kGrace.colour, kAtlas, out).vertices == 16);
  CHECK(out.reveal_first == 4);
  CHECK(out.reveal_end == 12);
  CHECK(out.reveal_serial == 7);
  REQUIRE(out.tint_count == 1);
  CHECK(out.tints[0].first == 12);
  CHECK(out.tints[0].end == 16);  // the last item's: to the list's end
  CHECK(out.tints[0].born_ms == 1234);
  // An insertion under what follows moves the runs with their items.
  list.insert(1, {list.items[0]});
  CHECK(list.reveal_first == 2);
  CHECK(list.reveal_end == 4);
  CHECK(list.tints[0].item == 4);
  list.insert(4, {list.items[0]});  // at the reveal's end: after it, not in it; before the tint
  CHECK(list.reveal_end == 4);
  CHECK(list.tints[0].item == 5);
  list.clear();
  CHECK(list.tint_count == 0);
  CHECK(list.reveal_end == list.reveal_first);
}

TEST_CASE("a new row's tint: whole for its second, then down to nothing over 300 ms (D325)") {
  CHECK(view::tint_alpha(-5) == 1.0f);
  CHECK(view::tint_alpha(0) == 1.0f);
  CHECK(view::tint_alpha(999) == 1.0f);
  CHECK(view::tint_alpha(1150) == doctest::Approx(0.5f));
  CHECK(view::tint_alpha(1300) == 0.0f);
  CHECK(view::tint_alpha(60000) == 0.0f);
}

TEST_CASE("the page's body: its items' vertices, between the rail and top bar's and the key hints' (D272)") {
  const view::DisplayList list = menu();
  REQUIRE(list.body_first > 0);
  REQUIRE(list.body_end > list.body_first);
  REQUIRE(list.body_end <= list.items.size());
  const auto text_of = [&](const Item& item) { return list.text.substr(item.text_first, item.text_size); };
  // A setting's label lies within the body; the rail's page names and the key hints' words outside it.
  std::size_t label = list.items.size();
  std::size_t rail = list.items.size();
  std::size_t hint = list.items.size();
  for (std::size_t i = 0; i < list.items.size(); ++i) {
    if (list.items[i].shape != Shape::text) {
      continue;
    }
    const std::string words = text_of(list.items[i]);
    if (words == "Menu size" && label == list.items.size()) {
      label = i;
    } else if (words == "Hotkeys" && rail == list.items.size()) {
      rail = i;
    } else if (words == "Back") {
      hint = i;
    }
  }
  REQUIRE(label < list.items.size());
  REQUIRE(rail < list.items.size());
  REQUIRE(hint < list.items.size());
  CHECK(label >= list.body_first);
  CHECK(label < list.body_end);
  CHECK(rail < list.body_first);
  CHECK(hint >= list.body_end);
  // Tessellated, the body's vertices are the run its items made, within the list.
  abi::DrawListData out;
  const draw::Stats stats = draw::tessellate(list, tokens::kGrace.colour, kAtlas, out);
  CHECK(out.body_first > 0);
  CHECK(out.body_end > out.body_first);
  CHECK(out.body_end < stats.vertices);
  view::DisplayList none = one(Item{});
  none.items[0].rect = Rect{0, 0, 10, 10};
  CHECK(draw::tessellate(none, tokens::kGrace.colour, kAtlas, out).vertices > 0);
  CHECK(out.body_first == 0);  // a list with no page, as a panel's: no body
  CHECK(out.body_end == 0);
  // The focus ring on the page, drawn after the key hints, is its own run, which fades with the body.
  REQUIRE(list.ring_end > list.ring_first);
  CHECK(list.ring_first >= list.body_end);
  CHECK(list.items[list.ring_first].shape == Shape::stroke);
  CHECK(list.items[list.ring_first].colour == tokens::Colour::gold_hi);
  abi::DrawListData again;
  draw::tessellate(list, tokens::kGrace.colour, kAtlas, again);
  CHECK(again.ring_first >= again.body_end);
  CHECK(again.ring_end > again.ring_first);
}

TEST_CASE("Grace Clear changes colours and nothing else") {
  const view::DisplayList list = menu();
  abi::DrawListData grace_out;
  abi::DrawListData clear_out;
  draw::tessellate(list, tokens::kGrace.colour, kAtlas, grace_out);
  draw::tessellate(list, tokens::kClear.colour, kAtlas, clear_out);
  REQUIRE(grace_out.vertices.size() == clear_out.vertices.size());
  bool some_colour_differs = false;
  for (std::size_t i = 0; i < grace_out.vertices.size(); ++i) {
    CHECK(grace_out.vertices[i].x == clear_out.vertices[i].x);
    CHECK(grace_out.vertices[i].y == clear_out.vertices[i].y);
    some_colour_differs = some_colour_differs || grace_out.vertices[i].colour != clear_out.vertices[i].colour;
  }
  CHECK(some_colour_differs);
  CHECK(grace_out.indices == clear_out.indices);
}

TEST_CASE("a square fill is one quad; a rounded one its outline with a fringe") {
  Item square;
  square.shape = Shape::fill;
  square.colour = tokens::Colour::ground_2;
  square.rect = Rect{10, 10, 100, 40};
  abi::DrawListData out;
  draw::tessellate(one(square), tokens::kGrace.colour, kAtlas, out);
  CHECK(out.vertices.size() == 4);
  CHECK(out.indices.size() == 6);
  CHECK(out.vertices[0].colour == draw::pack(tokens::kGrace.colour.ground_2, 255));
  Item rounded = square;
  rounded.radius = 4;
  draw::tessellate(one(rounded), tokens::kGrace.colour, kAtlas, out);
  CHECK(out.vertices.size() == 2 * 4 * 3);  // 4 corners of 2 segments (3 points), body and fringe
  const std::size_t clear = static_cast<std::size_t>(std::count_if(
      out.vertices.begin(), out.vertices.end(), [](const GraceUiDrawVert& v) { return (v.colour >> 24) == 0; }));
  CHECK(clear == out.vertices.size() / 2);  // the fringe fades to nothing
}

TEST_CASE("for a panel that stands askew a hairline has soft edges, so that it never breaks up (D519)") {
  for (const Shape shape : {Shape::fill, Shape::line}) {
    Item line;
    line.shape = shape;
    line.rect = Rect{10, 20, 200, 1};
    line.colour = tokens::Colour::rule;
    abi::DrawListData out;
    draw::tessellate(one(line), tokens::kGrace.colour, kAtlas, out, 0, 0, 1);
    REQUIRE(out.vertices.size() == 8);  // its body, here no wider than a line, and a fringe to nothing round it
    float solid_top = 1000;
    float clear_top = 1000;
    float clear_bottom = 0;
    for (const GraceUiDrawVert& v : out.vertices) {
      if ((v.colour >> 24) != 0) {
        solid_top = std::min(solid_top, v.y);
      } else {
        clear_top = std::min(clear_top, v.y);
        clear_bottom = std::max(clear_bottom, v.y);
      }
    }
    CHECK(solid_top == doctest::Approx(20.5f));
    CHECK(clear_top == doctest::Approx(19.5f));
    CHECK(clear_bottom == doctest::Approx(21.5f));
  }
}

TEST_CASE("seen small, a line keeps its pixel of the display and every shape stays the right way out (D544)") {
  const auto extent = [](const abi::DrawListData& out, bool solid) {
    float top = 1000;
    float bottom = 0;
    for (const GraceUiDrawVert& v : out.vertices) {
      if (((v.colour >> 24) != 0) == solid) {
        top = std::min(top, v.y);
        bottom = std::max(bottom, v.y);
      }
    }
    return bottom - top;
  };
  for (const float askew : {1.0f, 1.41f, 2.0f, 2.86f}) {
    // A hairline and a border's stroke: one of the display's pixels wide, with a soft edge of half one on either side.
    Item line;
    line.shape = Shape::line;
    line.rect = Rect{10, 20, 200, 1};
    line.colour = tokens::Colour::rule;
    abi::DrawListData out;
    draw::tessellate(one(line), tokens::kGrace.colour, kAtlas, out, 0, 0, askew);
    CHECK(extent(out, true) == doctest::Approx(0).epsilon(0.01));
    CHECK(extent(out, false) == doctest::Approx(2 * askew));
    Item border;
    border.shape = Shape::stroke;
    border.rect = Rect{10, 20, 200, 60};
    border.width = 1;
    border.colour = tokens::Colour::rule;
    draw::tessellate(one(border), tokens::kGrace.colour, kAtlas, out, 0, 0, askew);
    REQUIRE(out.vertices.size() == 16);
    CHECK(out.vertices[0].y == doctest::Approx(20 - askew / 2));       // clear, outside
    CHECK(out.vertices[4].y == doctest::Approx(20 + askew / 2));       // solid
    CHECK(out.vertices[12].y == doctest::Approx(20 + askew * 1.5f));   // clear again, inside
    // A shape smaller than that edge: its solid middle never turns over, whatever it is.
    for (const Shape shape : {Shape::fill, Shape::circle, Shape::triangle}) {
      for (const float side : {2.0f, 3.0f, 5.0f, 12.0f}) {
        Item small;
        small.shape = shape;
        small.rect = Rect{50, 50, side, side};
        small.radius = shape == Shape::fill ? side / 2 : 0;
        small.colour = tokens::Colour::rule;
        draw::tessellate(one(small), tokens::kGrace.colour, kAtlas, out, 0, 0, askew);
        for (std::size_t t = 0; t + 2 < out.indices.size(); t += 3) {
          const auto& a = out.vertices[out.indices[t]];
          const auto& b = out.vertices[out.indices[t + 1]];
          const auto& c = out.vertices[out.indices[t + 2]];
          CHECK((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x) >= -0.02f);
        }
      }
    }
  }
}

TEST_CASE("a picture cut to a disc: its outline in its texture's part, its fringe fading, its own command (D371)") {
  Item face;
  face.shape = Shape::image;
  face.rect = Rect{100, 100, 40, 40};
  face.texture = 0x4D41500000000003ull;
  face.uv = Rect{0.25f, 0.5f, 0.05f, 0.1f};
  abi::DrawListData out;
  draw::tessellate(one(face), tokens::kGrace.colour, kAtlas, out);
  CHECK(out.vertices.size() == 4);  // no radius: the one quad
  face.radius = 20;
  draw::tessellate(one(face), tokens::kGrace.colour, kAtlas, out);
  REQUIRE(out.commands.size() == 1);
  CHECK(out.commands[0].texture == face.texture);
  REQUIRE(out.vertices.size() > 8);
  CHECK(out.vertices.size() % 2 == 0);
  const std::size_t half = out.vertices.size() / 2;
  for (std::size_t i = 0; i < out.vertices.size(); ++i) {
    const GraceUiDrawVert& v = out.vertices[i];
    CAPTURE(i);
    CHECK(v.u >= 0.25f - 1e-6f);  // every texel read within the cell's part
    CHECK(v.u <= 0.30f + 1e-6f);
    CHECK(v.v >= 0.5f - 1e-6f);
    CHECK(v.v <= 0.6f + 1e-6f);
    CHECK((v.colour >> 24) == (i < half ? 255u : 0u));  // the body whole, the fringe to nothing
    const float dx = v.x - 120;
    const float dy = v.y - 120;
    CHECK(std::sqrt(dx * dx + dy * dy) == doctest::Approx(20).epsilon(0.05));  // on the disc's edge
  }
  // A rounded square: its corners cut, its sides straight.
  face.radius = 4;
  draw::tessellate(one(face), tokens::kGrace.colour, kAtlas, out);
  CHECK(out.vertices.size() == 2 * 4 * 3);
}

TEST_CASE("a hairline is whole pixels at any position") {
  Item line;
  line.shape = Shape::line;
  line.colour = tokens::Colour::rule;
  line.rect = Rect{10.4f, 20.6f, 99.7f, 1};
  abi::DrawListData out;
  draw::tessellate(one(line), tokens::kGrace.colour, kAtlas, out);
  REQUIRE(out.vertices.size() == 4);
  for (const GraceUiDrawVert& v : out.vertices) {
    CHECK(v.x == std::round(v.x));
    CHECK(v.y == std::round(v.y));
  }
  CHECK(out.vertices[2].y - out.vertices[0].y == 1.0f);
  // rule is gold at 14%: its alpha is drawn, not composited in advance.
  CHECK((out.vertices[0].colour >> 24) == tokens::kGrace.colour.rule.a);
}

TEST_CASE("a triangle: three points and a fringe outside them, its point where it faces (D247)") {
  const Rect r{10, 20, 12, 10};
  const struct {
    view::Facing facing;
    float x, y;  // the point
  } cases[] = {{view::Facing::right, 22, 25}, {view::Facing::down, 16, 30}, {view::Facing::left, 10, 25},
               {view::Facing::up, 16, 20}};
  for (const auto& at : cases) {
    Item triangle;
    triangle.shape = Shape::triangle;
    triangle.colour = tokens::Colour::ink_body;
    triangle.rect = r;
    triangle.facing = at.facing;
    abi::DrawListData out;
    draw::tessellate(one(triangle), tokens::kGrace.colour, kAtlas, out);
    REQUIRE(out.vertices.size() == 6);  // three solid, three clear
    CHECK(out.indices.size() == 3 * (1 + 6));
    // The solid points sit inside the rectangle, half a fringe in; the clear ones half a fringe out, never inward.
    float cx = 0, cy = 0;
    for (int i = 0; i < 3; ++i) {
      cx += out.vertices[i].x / 3;
      cy += out.vertices[i].y / 3;
    }
    bool at_point = false;
    for (int i = 0; i < 3; ++i) {
      const GraceUiDrawVert& solid = out.vertices[i];
      const GraceUiDrawVert& clear = out.vertices[i + 3];
      CHECK((solid.colour >> 24) == 255);
      CHECK((clear.colour >> 24) == 0);
      CHECK(solid.x >= r.x - 0.01f);
      CHECK(solid.x <= r.right() + 0.01f);
      CHECK(solid.y >= r.y - 0.01f);
      CHECK(solid.y <= r.bottom() + 0.01f);
      const float in = std::hypot(solid.x - cx, solid.y - cy);
      const float out_ = std::hypot(clear.x - cx, clear.y - cy);
      CHECK(out_ > in);  // clockwise: the normals point outward
      at_point = at_point || (std::abs(solid.x - at.x) < 1.5f && std::abs(solid.y - at.y) < 1.5f);
    }
    CHECK(at_point);
  }
}

TEST_CASE("a segment: a quad along it and a disc at each end, level, upright or slanted, either way (D277)") {
  const struct {
    Rect rect;
    view::Facing facing;
    float x0, y0, x1, y1;  // its ends
  } cases[] = {{{10, 20, 30, 0}, view::Facing::down, 10, 20, 40, 20},   // level: no height, still drawn
               {{10, 20, 0, 30}, view::Facing::down, 10, 20, 10, 50},   // upright: no width
               {{10, 20, 30, 40}, view::Facing::down, 10, 20, 40, 60},  // top-left to bottom-right
               {{10, 20, 30, 40}, view::Facing::up, 10, 60, 40, 20}};   // bottom-left to top-right
  for (const auto& c : cases) {
    Item segment;
    segment.shape = Shape::segment;
    segment.colour = tokens::Colour::gold_hi;
    segment.rect = c.rect;
    segment.facing = c.facing;
    segment.width = 2;
    abi::DrawListData out;
    draw::tessellate(one(segment), tokens::kGrace.colour, kAtlas, out);
    REQUIRE(out.vertices.size() == 2 * 4 + 2 * 2 * 8);  // the quad and two discs of 8 (a small end), with fringes
    // Every solid vertex lies within half the width of the line between its ends: nothing reaches past it.
    const float dx = c.x1 - c.x0;
    const float dy = c.y1 - c.y0;
    const float length = std::hypot(dx, dy);
    bool near_start = false;
    bool near_end = false;
    for (const GraceUiDrawVert& v : out.vertices) {
      if ((v.colour >> 24) == 0) {
        continue;
      }
      const float t = std::clamp(((v.x - c.x0) * dx + (v.y - c.y0) * dy) / (length * length), 0.0f, 1.0f);
      CHECK(std::hypot(v.x - (c.x0 + t * dx), v.y - (c.y0 + t * dy)) <= 1.0f + 0.01f);
      near_start = near_start || std::hypot(v.x - c.x0, v.y - c.y0) <= 1.01f;
      near_end = near_end || std::hypot(v.x - c.x1, v.y - c.y1) <= 1.01f;
    }
    CHECK(near_start);
    CHECK(near_end);
    // Joined to the segment before it, it leaves its start's disc to that one.
    segment.radius = 1;
    abi::DrawListData joined;
    draw::tessellate(one(segment), tokens::kGrace.colour, kAtlas, joined);
    CHECK(joined.vertices.size() == 2 * 4 + 2 * 8);
  }
}

TEST_CASE("a ring's outline has no point twice, so no vertex is offset twice over (D277's review)") {
  Item ring;
  ring.shape = Shape::stroke;
  ring.colour = tokens::Colour::ink_faint;
  ring.rect = Rect{10, 10, 8, 8};
  ring.radius = 4;  // half its side: a circle
  ring.width = 2;
  abi::DrawListData out;
  draw::tessellate(one(ring), tokens::kGrace.colour, kAtlas, out);
  REQUIRE(!out.vertices.empty());
  // Every vertex stays near the ring: the outer clear edge within a pixel outside it, the inner never past the centre.
  for (const GraceUiDrawVert& v : out.vertices) {
    const float d = std::hypot(v.x - 14, v.y - 14);
    CHECK(d <= 4 + 1.01f);
    CHECK(d >= 4 - 2 - 1.01f);
  }
}

TEST_CASE("an item's own alpha multiplies its colour's") {
  Item dimmed;
  dimmed.shape = Shape::fill;
  dimmed.colour = tokens::Colour::gold;
  dimmed.alpha = 128;
  dimmed.rect = Rect{0, 0, 10, 10};
  abi::DrawListData out;
  draw::tessellate(one(dimmed), tokens::kGrace.colour, kAtlas, out);
  CHECK((out.vertices[0].colour >> 24) == 128);
  CHECK((out.vertices[0].colour & 0xFFFFFFu) == (draw::pack(tokens::kGrace.colour.gold, 255) & 0xFFFFFFu));
}

TEST_CASE("text: one quad a glyph, from the atlas, in its clip") {
  const view::DisplayList list = menu();
  abi::DrawListData out;
  draw::tessellate(list, tokens::kGrace.colour, kAtlas, out);
  std::size_t glyphs = 0;
  for (const Item& item : list.items) {
    glyphs += item.shape == Shape::text ? item.glyph_count : 0;
  }
  CHECK(glyphs > 100);
  for (const GraceUiDrawCommand& command : out.commands) {
    CHECK(command.texture == kAtlas.texture);  // solid shapes use the atlas's white pixel: one texture for the page
  }
}

TEST_CASE("a second frame allocates nothing (invariant 10)") {
  const view::DisplayList list = menu();
  abi::DrawListData out;
  draw::tessellate(list, tokens::kGrace.colour, kAtlas, out);
  abi::test::Counts counts;
  {
    abi::test::Counting counting;
    draw::tessellate(list, tokens::kClear.colour, kAtlas, out);
    counts = counting.counts();
  }
  CHECK(counts.allocations == 0);
  CHECK(counts.frees == 0);
}

TEST_CASE("at 150%, on a smaller display, the page still passes the checker") {
  const view::DisplayList list = menu(1280, 800, 1.5f);
  abi::DrawListData out;
  draw::tessellate(list, tokens::kGrace.colour, kAtlas, out);
  abi::DrawContext context;
  context.width = 1280;
  context.height = 800;
  context.atlas = kAtlas.texture;
  context.atlas_generation = 1;
  CHECK(abi::check_draw_list(out, context) == abi::Refusal::none);
}

// ---- The Grace pointer (G31, D178).

namespace {

float cross(draw::PointerPoint o, draw::PointerPoint a, draw::PointerPoint b) {
  return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}

bool segments_cross(draw::PointerPoint a, draw::PointerPoint b, draw::PointerPoint c, draw::PointerPoint d) {
  const float d1 = cross(c, d, a);
  const float d2 = cross(c, d, b);
  const float d3 = cross(a, b, c);
  const float d4 = cross(a, b, d);
  return ((d1 > 0) != (d2 > 0)) && ((d3 > 0) != (d4 > 0)) && d1 != 0 && d2 != 0 && d3 != 0 && d4 != 0;
}

}  // namespace

TEST_CASE("the pointer: its tip at the hotspot, its size, and an outline that never crosses itself") {
  const auto& outline = draw::kPointerOutline;
  REQUIRE(outline.size() == draw::kPointerPoints);
  float nearest = 1e9f;
  float min_x = 1e9f, max_x = -1e9f, min_y = 1e9f, max_y = -1e9f;
  for (const draw::PointerPoint& p : outline) {
    nearest = std::min(nearest, std::hypot(p.x, p.y));
    min_x = std::min(min_x, p.x);
    max_x = std::max(max_x, p.x);
    min_y = std::min(min_y, p.y);
    max_y = std::max(max_y, p.y);
  }
  CHECK(nearest < 0.6f);  // the rounded tip stays within about half a pixel of the hotspot
  CHECK(min_x >= 0.0f);
  CHECK(min_y >= 0.0f);
  CHECK(max_x < 14.2f);
  CHECK(max_y < 19.0f);
  CHECK(max_y > 17.5f);  // about 24 px tall at the default 1.25 at 1080 lines
  // A simple polygon: no edge crosses another that it does not share a point with, so Dear ImGui's concave fill takes it.
  const std::size_t n = outline.size();
  int crossings = 0;
  for (std::size_t i = 0; i < n; ++i) {
    for (std::size_t j = i + 2; j < n; ++j) {
      if (i == 0 && j == n - 1) {
        continue;  // the closing edge meets the first
      }
      crossings += segments_cross(outline[i], outline[(i + 1) % n], outline[j], outline[(j + 1) % n]) ? 1 : 0;
    }
  }
  CHECK(crossings == 0);
  // One winding all round but at the notch, which turns the other way: the arrowhead's back.
  int left_turns = 0;
  int right_turns = 0;
  for (std::size_t i = 0; i < n; ++i) {
    const float turn = cross(outline[i], outline[(i + 1) % n], outline[(i + 2) % n]);
    left_turns += turn > 1e-6f ? 1 : 0;
    right_turns += turn < -1e-6f ? 1 : 0;
  }
  CHECK(std::min(left_turns, right_turns) > 0);
  CHECK(std::min(left_turns, right_turns) <= static_cast<int>(draw::kPointerArcPoints) + 1);
}


namespace {

template <std::size_t N>
int self_crossings(const std::array<draw::PointerPoint, N>& outline) {
  int crossings = 0;
  for (std::size_t i = 0; i < N; ++i) {
    for (std::size_t j = i + 2; j < N; ++j) {
      if (i == 0 && j == N - 1) {
        continue;
      }
      crossings += segments_cross(outline[i], outline[(i + 1) % N], outline[j], outline[(j + 1) % N]) ? 1 : 0;
    }
  }
  return crossings;
}

template <std::size_t N>
float signed_area(const std::array<draw::PointerPoint, N>& outline) {
  float twice = 0.0f;
  for (std::size_t i = 0; i < N; ++i) {
    twice += outline[i].x * outline[(i + 1) % N].y - outline[(i + 1) % N].x * outline[i].y;
  }
  return twice * 0.5f;
}

template <std::size_t N>
bool contains(const std::array<draw::PointerPoint, N>& outline, draw::PointerPoint p) {
  bool inside = false;
  for (std::size_t i = 0, j = N - 1; i < N; j = i++) {
    const draw::PointerPoint a = outline[i];
    const draw::PointerPoint b = outline[j];
    if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) {
      inside = !inside;
    }
  }
  return inside;
}

}  // namespace

TEST_CASE("the pointer's other shapes (D374): round the hotspot, simple, wound as the arrowhead, within their size") {
  const float arrow = signed_area(draw::kPointerOutline);
  REQUIRE(arrow != 0.0f);
  const auto check = [&](const auto& outline, float reach, const char* name) {
    CAPTURE(name);
    CHECK(self_crossings(outline) == 0);
    CHECK((signed_area(outline) > 0.0f) == (arrow > 0.0f));  // the same winding: the same fill and fringe
    CHECK(contains(outline, draw::PointerPoint{0.0f, 0.0f}));  // the hotspot within the shape, at its middle
    float sum_x = 0.0f;
    float sum_y = 0.0f;
    float far = 0.0f;
    for (const draw::PointerPoint& p : outline) {
      sum_x += p.x;
      sum_y += p.y;
      far = std::max(far, std::hypot(p.x, p.y));
    }
    const float count = static_cast<float>(outline.size());
    CHECK(std::fabs(sum_x / count) < 1e-3f);  // symmetric about the hotspot
    CHECK(std::fabs(sum_y / count) < 1e-3f);
    CHECK(far <= reach);
    CHECK(far > reach - 1.0f);  // the rounded tips reach nearly as far as their corners
  };
  check(draw::kResizeNwseOutline, draw::kResizeHalf, "resize, top left to bottom right");
  check(draw::kResizeNeswOutline, draw::kResizeHalf, "resize, top right to bottom left");
  check(draw::kMoveOutline, draw::kMoveHalf, "move");
  // The diagonals: the top left and bottom right tips for one, the top right and bottom left for the other.
  const auto tip_towards = [](const auto& outline, float dx, float dy) {
    float best = -1e9f;
    for (const draw::PointerPoint& p : outline) {
      best = std::max(best, p.x * dx + p.y * dy);
    }
    return best;
  };
  CHECK(tip_towards(draw::kResizeNwseOutline, 1.0f, 1.0f) > tip_towards(draw::kResizeNwseOutline, 1.0f, -1.0f) + 5.0f);
  CHECK(tip_towards(draw::kResizeNeswOutline, 1.0f, -1.0f) > tip_towards(draw::kResizeNeswOutline, 1.0f, 1.0f) + 5.0f);
  // The move shape's four tips, on both axes.
  for (const auto& [dx, dy] : {std::pair{1.0f, 0.0f}, {-1.0f, 0.0f}, {0.0f, 1.0f}, {0.0f, -1.0f}}) {
    CHECK(tip_towards(draw::kMoveOutline, dx, dy) > draw::kMoveHalf - 0.5f);
  }
  // Generalised rounding gives the arrowhead it always had.
  CHECK(draw::kPointerOutline.size() == draw::kPointerCorners.size() * draw::kPointerArcPoints);
}

TEST_CASE("an item wholly outside its clip costs no vertex; one that crosses its edge is drawn (D256)") {
  Item below;
  below.shape = Shape::fill;
  below.colour = tokens::Colour::ground_2;
  below.rect = Rect{10, 900, 100, 40};  // a long page's row past the view's 400 px
  abi::DrawListData out;
  draw::tessellate(one(below), tokens::kGrace.colour, kAtlas, out);
  CHECK(out.vertices.empty());
  CHECK(out.commands.empty());
  Item above = below;
  above.rect = Rect{10, -60, 100, 40};
  draw::tessellate(one(above), tokens::kGrace.colour, kAtlas, out);
  CHECK(out.vertices.empty());
  Item crossing = below;
  crossing.rect = Rect{10, 380, 100, 40};  // half in view
  draw::tessellate(one(crossing), tokens::kGrace.colour, kAtlas, out);
  CHECK(out.vertices.size() == 4);
}

TEST_CASE("a page far longer than the view tessellates only its rows in view, within a mod's limits (D256)") {
  view::DisplayList list;
  list.clips.push_back(Rect{0, 0, 1920, 1080});
  for (int row = 0; row < 4000; ++row) {
    Item item;
    item.shape = Shape::fill;
    item.colour = tokens::Colour::ground_2;
    item.radius = 4;
    item.rect = Rect{10, static_cast<float>(row * 30), 600, 24};
    list.items.push_back(item);
  }
  abi::DrawListData out;
  draw::tessellate(list, tokens::kGrace.colour, kAtlas, out);
  CHECK(out.vertices.size() <= 37 * 24);  // the 36 or 37 rows that reach the view
  abi::DrawContext context;
  context.width = 1920;
  context.height = 1080;
  context.atlas = kAtlas.texture;
  context.atlas_generation = 1;
  out.atlas_generation = 1;
  CHECK(abi::check_draw_list(out, context) == abi::Refusal::none);
}

TEST_CASE("the map's relief on its page: one command for its texture, painted in the list's order, within a mod's "
          "limits (D305, D256)") {
  view::PageView page;
  std::string why;
  const auto& s = view::test::space("demo");
  REQUIRE(page.load(view::test::decoded<protocol::SpacePages>(s.pages),
                    view::test::decoded<protocol::SettingsDescription>(s.settings), why));
  REQUIRE(page.open("demo.map"));
  page.set_topic("isle.revision", protocol::Json::object({{"rev", 1}}));
  auto land = std::make_shared<view::ReliefField>();
  land->columns = 257;
  land->rows = 257;
  land->metres_w = 8000;
  land->metres_h = 8000;
  for (std::uint32_t j = 0; j < 257; ++j) {
    for (std::uint32_t i = 0; i < 257; ++i) {
      land->samples.push_back(200 * std::sin(static_cast<float>(i) / 20) * std::cos(static_cast<float>(j) / 30) + 200);
    }
  }
  land->top = 400;
  constexpr std::uint64_t kMap = 0x4D41500000000000ull;
  page.set_map_texture("isle",
                       view::PageView::MapTexture{view::PageView::MapPicture::ready, kMap, 2048, 2048, 1, land});
  view::DisplayList list;
  page.layout(view::Viewport{1920, 1080, 1}, view::test::fonts(), list);
  const auto mesh =
      std::find_if(list.items.begin(), list.items.end(), [](const Item& i) { return i.shape == Shape::mesh; });
  REQUIRE(mesh != list.items.end());
  CHECK(mesh->mesh_count == (view::kReliefCells + 1) * (view::kReliefCells + 1));
  abi::DrawListData out;
  const draw::Stats stats = draw::tessellate(list, tokens::kGrace.colour, kAtlas, out);
  std::size_t map_commands = 0;
  for (const GraceUiDrawCommand& command : out.commands) {
    if (command.texture == kMap) {
      ++map_commands;
      CHECK(command.vertex_count == mesh->mesh_count);
      CHECK(command.index_count == mesh->index_count);
      // Its triangles in the list's order, farthest first.
      for (std::uint32_t i = 0; i < command.index_count; ++i) {
        REQUIRE(out.indices[command.index_offset + i] == list.mesh_indices[mesh->index_first + i]);
      }
      const GraceUiDrawVert& v = out.vertices[command.vertex_offset];
      CHECK((v.colour >> 24) == 255);
      CHECK((v.colour & 0xFFFFFFu) == 0xFFFFFFu);  // white: the texture's own colours
    }
  }
  CHECK(map_commands == 1);
  abi::DrawContext context;
  context.width = 1920;
  context.height = 1080;
  context.atlas = kAtlas.texture;
  context.atlas_generation = 1;
  context.textures = &kMap;
  context.texture_count = 1;
  out.atlas_generation = 1;
  CHECK(abi::check_draw_list(out, context) == abi::Refusal::none);
  CHECK(stats.vertices * sizeof(GraceUiDrawVert) <= GRACEUI_DRAW_VERTEX_BYTES_MAX);
  CHECK(stats.indices * sizeof(std::uint16_t) <= GRACEUI_DRAW_INDEX_BYTES_MAX);
  MESSAGE("the map page at 1920x1080: ", stats.vertices, " vertices, ", stats.indices, " indices, ", stats.commands,
          " commands");
  // A mesh that names vertices the list does not hold is not drawn.
  view::DisplayList broken = list;
  for (Item& item : broken.items) {
    if (item.shape == Shape::mesh) {
      item.mesh_count = static_cast<std::uint32_t>(broken.mesh_vertices.size()) + 1;
    }
  }
  draw::tessellate(broken, tokens::kGrace.colour, kAtlas, out);
  CHECK(std::none_of(out.commands.begin(), out.commands.end(),
                     [&](const GraceUiDrawCommand& c) { return c.texture == kMap; }));
}

TEST_CASE("the map's layers at their most, over the relief: within a mod's limits, nearest the middle first (D312, "
          "D256, D318)") {
  view::PageView page;
  std::string why;
  const auto& s = view::test::space("demo");
  REQUIRE(page.load(view::test::decoded<protocol::SpacePages>(s.pages),
                    view::test::decoded<protocol::SettingsDescription>(s.settings), why));
  REQUIRE(page.open("demo.map"));
  page.set_topic("isle.revision", protocol::Json::object({{"rev", 1}}));
  auto land = std::make_shared<view::ReliefField>();
  land->columns = 65;
  land->rows = 65;
  land->metres_w = 8000;
  land->metres_h = 8000;
  land->samples.assign(65 * 65, 50.0f);
  land->top = 50;
  constexpr std::uint64_t kMap = 0x4D41500000000000ull;
  page.set_map_texture("isle",
                       view::PageView::MapTexture{view::PageView::MapPicture::ready, kMap, 2048, 2048, 1, land});
  // 4096 lamps over the whole map, sixteen trails of 256 points, an area of 256 corners and 64 names.
  protocol::Json lamps = protocol::Json::array();
  for (int i = 0; i < 4096; ++i) {
    lamps.push_back({{"id", "m" + std::to_string(i)}, {"at", {(i % 64) * 64 + 20, (i / 64) * 64 + 20}},
                     {"label", "Lamp " + std::to_string(i)}, {"new", true}});
  }
  protocol::Json trails = protocol::Json::array();
  for (int t = 0; t < 16; ++t) {
    protocol::Json points = protocol::Json::array();
    for (int k = 0; k < 256; ++k) {
      points.push_back({k * 16, (t * 256 + k * 7) % 4096});
    }
    trails.push_back({{"id", "w" + std::to_string(t)}, {"points", points}});
  }
  protocol::Json ring = protocol::Json::array();
  for (int k = 0; k < 256; ++k) {
    const double a = 6.283185307 * k / 256;
    ring.push_back({2048 + 1500 * std::cos(a), 2048 + 1500 * std::sin(a)});
  }
  protocol::Json names = protocol::Json::array();
  for (int i = 0; i < 64; ++i) {
    names.push_back({{"id", "n" + std::to_string(i)}, {"at", {(i % 8) * 512 + 100, (i / 8) * 512 + 100}},
                     {"text", "A name of the isle"}});
  }
  page.set_topic("isle.lanterns", protocol::Json{{"items", lamps}});
  page.set_topic("isle.walk", protocol::Json{{"items", trails}});
  page.set_topic("isle.harbour", protocol::Json{{"items", protocol::Json::array({{{"id", "a"}, {"points", ring}}})}});
  page.set_topic("isle.names", protocol::Json{{"items", names}});
  view::DisplayList list;
  page.layout(view::Viewport{1920, 1080, 1}, view::test::fonts(), list);
  const std::vector<std::string> drawn = page.map_items_drawn("isle");
  CHECK(!drawn.empty());
  CHECK(drawn.size() < 4096);  // past the budget, the farthest are left out
  CHECK(std::any_of(list.items.begin(), list.items.end(), [](const Item& i) { return i.shape == Shape::polygon; }));
  // The area of 256 corners has its outline, one stroke round every corner and back to the first (D318).
  CHECK(std::any_of(list.items.begin(), list.items.end(),
                    [](const Item& i) { return i.shape == Shape::polyline && i.mesh_count == 257; }));
  abi::DrawListData out;
  const draw::Stats stats = draw::tessellate(list, tokens::kGrace.colour, kAtlas, out);
  abi::DrawContext context;
  context.width = 1920;
  context.height = 1080;
  context.atlas = kAtlas.texture;
  context.atlas_generation = 1;
  context.textures = &kMap;
  context.texture_count = 1;
  out.atlas_generation = 1;
  CHECK(abi::check_draw_list(out, context) == abi::Refusal::none);
  CHECK(stats.vertices * sizeof(GraceUiDrawVert) <= GRACEUI_DRAW_VERTEX_BYTES_MAX);
  CHECK(stats.indices * sizeof(std::uint16_t) <= GRACEUI_DRAW_INDEX_BYTES_MAX);
  MESSAGE("the map page with its layers at their most: ", drawn.size(), " items drawn, ", stats.vertices,
          " vertices, ", stats.indices, " indices");

  // With the marks baked into the atlas (D313): a quad for each of a mark's discs and its icon, every lamp with its
  // icon and glow, far more of them within the same bound.
  view::MapSprites sprites;
  sprites.texture = kAtlas.texture;
  for (std::size_t size = 0; size < view::kMapSizes; ++size) {
    for (std::size_t d = 0; d < view::kMapDiscs; ++d) {
      sprites.discs[size][d] = view::MapSpriteUv{view::Rect{0.01f * static_cast<float>(d), 0.5f, 0.01f, 0.01f}, 12, 11};
    }
    for (std::size_t i = 0; i < view::kMapIcons; ++i) {
      sprites.icons[size][i] = view::MapSpriteUv{view::Rect{0.01f * static_cast<float>(i), 0.6f, 0.01f, 0.01f}, 8, 7};
    }
  }
  view::Fonts baked = view::test::fonts();
  baked.map_sprites = &sprites;
  view::DisplayList with;
  page.layout(view::Viewport{1920, 1080, 1}, baked, with);
  const std::vector<std::string> more = page.map_items_drawn("isle");
  CHECK(more.size() > drawn.size());
  const auto lamp_icon = sprites.icons[1][static_cast<std::size_t>(protocol::Icon::lamp)].uv;
  const auto icons = std::count_if(with.items.begin(), with.items.end(), [&](const Item& i) {
    return i.shape == Shape::sprite && i.uv == lamp_icon;
  });
  const auto lamps_drawn = std::count_if(more.begin(), more.end(), [](const std::string& id) {
    return id.starts_with("lanterns/");
  });
  CHECK(lamps_drawn > 0);
  CHECK(icons == lamps_drawn);  // every lamp drawn with its icon, not the walk's item's alone
  const draw::Stats baked_stats = draw::tessellate(with, tokens::kGrace.colour, kAtlas, out);
  CHECK(abi::check_draw_list(out, context) == abi::Refusal::none);
  CHECK(baked_stats.vertices * sizeof(GraceUiDrawVert) <= GRACEUI_DRAW_VERTEX_BYTES_MAX);
  CHECK(baked_stats.indices * sizeof(std::uint16_t) <= GRACEUI_DRAW_INDEX_BYTES_MAX);
  MESSAGE("with the marks baked: ", more.size(), " items drawn, ", baked_stats.vertices, " vertices");
}

TEST_CASE("a graph's page in its three looks, full, plain and as shapes, keeps within a mod's bounds (D362, D376)") {
  view::MapSprites sprites;
  sprites.texture = kAtlas.texture;
  for (std::size_t size = 0; size < view::kGraphOrbSizes; ++size) {
    for (std::size_t o = 0; o < view::kGraphOrbs; ++o) {
      sprites.orbs[size][o] = view::MapSpriteUv{view::Rect{0.01f * static_cast<float>(o), 0.5f, 0.01f, 0.01f}, 30, 28};
    }
  }
  for (std::size_t size = 0; size < view::kMapSizes; ++size) {
    for (std::size_t i = 0; i < view::kMapIcons; ++i) {
      sprites.icons[size][i] = view::MapSpriteUv{view::Rect{0.01f * static_cast<float>(i), 0.6f, 0.01f, 0.01f}, 8, 7};
    }
  }
  std::ifstream file(GRACE_FIXTURES "/demo/topics.json");
  REQUIRE(file);
  std::stringstream text;
  text << file.rdbuf();
  const protocol::Json topics = protocol::Json::parse(text.str());
  view::PageView page;
  std::string why;
  const auto& s = view::test::space("demo");
  REQUIRE(page.load(view::test::decoded<protocol::SpacePages>(s.pages),
                    view::test::decoded<protocol::SettingsDescription>(s.settings), why));
  REQUIRE(page.open("demo.year"));
  for (const auto& [topic, body] : topics.items()) {
    page.set_topic(topic, body);
  }
  for (const char* look : {"full", "plain", "shapes"}) {
    CAPTURE(look);
    const bool baked = std::string_view(look) != "shapes";
    view::Fonts fonts = view::test::fonts();
    fonts.map_sprites = baked ? &sprites : nullptr;
    page.set_plain_graphs(std::string_view(look) == "plain");
    view::DisplayList list;
    page.layout(view::Viewport{1920, 1080, 1}, fonts, list);
    // Drawn plain it costs no more than full: its discs and icons are the atlas's sprites too, not circles (34,840
    // vertices before, past the room the menu's fades have).
    const auto drawn = std::count_if(list.items.begin(), list.items.end(), [&](const Item& i) {
      return i.shape == Shape::sprite && i.uv == sprites.orbs[0][static_cast<std::size_t>(view::GraphOrb::body)].uv;
    });
    CHECK((drawn > 0) == baked);
    abi::DrawListData out;
    const draw::Stats stats = draw::tessellate(list, tokens::kGrace.colour, kAtlas, out);
    CHECK(stats.vertices * sizeof(GraceUiDrawVert) <= GRACEUI_DRAW_VERTEX_BYTES_MAX);
    CHECK(stats.indices * sizeof(std::uint16_t) <= GRACEUI_DRAW_INDEX_BYTES_MAX);
    CHECK(stats.vertices <= draw::kMenuVerticesMax);
    MESSAGE("the demo's year, ", look, ": ", stats.vertices, " vertices");
  }
}

TEST_CASE("a polyline: four vertices a point, one strip a run, nothing drawn across a lift (D316)") {
  view::DisplayList list;
  list.generation = 1;
  list.clips.push_back(view::Rect{0, 0, 1e6f, 1e6f});
  Item item;
  item.shape = Shape::polyline;
  item.colour = tokens::Colour::map_thread;
  item.width = 3;
  item.rect = view::Rect{0, 0, 400, 100};
  item.mesh_first = 0;
  item.mesh_count = 5;
  list.mesh_vertices = {{10, 10, 1, 0}, {100, 20, 1, 0}, {200, 10, 1, 0}, {300, 50, 0.5f, 1}, {390, 60, 1, 0}};
  list.items.push_back(item);
  abi::DrawListData out;
  const draw::Stats stats = draw::tessellate(list, tokens::kGrace.colour, kAtlas, out);
  CHECK(stats.vertices == 20);
  CHECK(stats.indices == (2 + 1) * 18);  // the first run's two segments, the second's one
  // The fourth point's solid edge at half the alpha: its fade.
  CHECK((out.vertices[13].colour >> 24) == ((out.vertices[1].colour >> 24) + 1) / 2);  // rounded
  // No triangle joins the third point to the fourth.
  for (std::size_t i = 0; i < out.indices.size(); i += 3) {
    bool third = false;
    bool fourth = false;
    for (std::size_t j = 0; j < 3; ++j) {
      third = third || (out.indices[i + j] >= 8 && out.indices[i + j] < 12);
      fourth = fourth || (out.indices[i + j] >= 12 && out.indices[i + j] < 16);
    }
    CHECK_FALSE((third && fourth));
  }
  CHECK(list.dump().find("polyline") != std::string::npos);
}

TEST_CASE("a long trail in game: forty parts of 256 points, every one drawn within a mod's bounds (D316)") {
  view::PageView page;
  std::string why;
  const auto& s = view::test::space("demo");
  REQUIRE(page.load(view::test::decoded<protocol::SpacePages>(s.pages),
                    view::test::decoded<protocol::SettingsDescription>(s.settings), why));
  REQUIRE(page.open("demo.map"));
  page.set_values(protocol::Json::object({{"isle.walk_shown", true}}));
  page.set_topic("isle.revision", protocol::Json::object({{"rev", 1}}));
  auto land = std::make_shared<view::ReliefField>();
  land->columns = 65;
  land->rows = 65;
  land->metres_w = 8000;
  land->metres_h = 8000;
  land->samples.assign(65 * 65, 50.0f);
  land->top = 50;
  constexpr std::uint64_t kMap = 0x4D41500000000000ull;
  page.set_map_texture("isle",
                       view::PageView::MapTexture{view::PageView::MapPicture::ready, kMap, 2048, 2048, 1, land});
  // A wandering walk of 10,240 points, three level-0 pixels a step, in forty lines of 256, each starting where the last
  // ended, as a space publishes a trail in its parts (D308).
  protocol::Json lines = protocol::Json::array();
  double x = 2048;
  double y = 2048;
  for (int part = 0; part < 40; ++part) {
    protocol::Json points = protocol::Json::array();
    for (int k = 0; k < 256; ++k) {
      const int step = part * 255 + k;
      const double a = std::sin(step / 97.0) * 3.1 + std::cos(step / 23.0);
      x = std::clamp(x + 3 * std::cos(a), 10.0, 4086.0);
      y = std::clamp(y + 3 * std::sin(a), 10.0, 4086.0);
      points.push_back({x, y});
    }
    lines.push_back({{"id", "w" + std::to_string(part)}, {"points", points}});
    x = points.back()[0].get<double>();
    y = points.back()[1].get<double>();
  }
  page.set_topic("isle.walk", protocol::Json{{"items", lines}});
  view::DisplayList list;
  page.layout(view::Viewport{1920, 1080, 1}, view::test::fonts(), list);
  const std::vector<std::string> drawn = page.map_items_drawn("isle");
  const auto parts = std::count_if(drawn.begin(), drawn.end(), [](const std::string& id) {
    return id.starts_with("walk/");
  });
  CHECK(parts == 40);  // every part of it, where segments of their own would have spent the budget on a few
  abi::DrawListData out;
  const draw::Stats stats = draw::tessellate(list, tokens::kGrace.colour, kAtlas, out);
  abi::DrawContext context;
  context.width = 1920;
  context.height = 1080;
  context.atlas = kAtlas.texture;
  context.atlas_generation = 1;
  context.textures = &kMap;
  context.texture_count = 1;
  out.atlas_generation = 1;
  CHECK(abi::check_draw_list(out, context) == abi::Refusal::none);
  CHECK(stats.vertices * sizeof(GraceUiDrawVert) <= GRACEUI_DRAW_VERTEX_BYTES_MAX);
  CHECK(stats.indices * sizeof(std::uint16_t) <= GRACEUI_DRAW_INDEX_BYTES_MAX);
  MESSAGE("the map page with a trail of 10,240 points: ", parts, " parts drawn, ", stats.vertices, " vertices");
}

TEST_CASE("a grid of goods is cheap to draw: few commands, and no more corners than its pictures and words need (D524)") {
  std::string json = R"({"title": "Wares", "layout": "grid", "note": "1,240", "note_picture": 0, "tab": "all",
    "tabs": [{"id": "all", "label": "All goods", "picture": 1}, {"id": "arms", "label": "Arms", "picture": 2}], "rows": [)";
  for (int i = 0; i < 40; ++i) {
    const std::string k = std::to_string(i);
    json += (i > 0 ? "," : "") + std::string(R"({"id": "g)") + k + R"(", "label": "Thing )" + k + R"(", "picture": )" +
            std::to_string(3 + i) + R"(, "value": "1,240", "value_note": "3", "kind": "Tool", "note": "What it is for, said in a line or two of words."})";
  }
  view::ListBody goods;
  std::string why;
  REQUIRE_MESSAGE(view::read_list(json + "]}", goods, why), why);
  view::ListView list;
  list.set(std::move(goods));
  list.set_pictures(view::ListPictures{77, 1280, 1280, 160, 160});
  list.set_held(true);
  view::DisplayList shown;
  list.layout(575, 864, 1.25f, view::test::fonts(), shown);
  abi::DrawListData out;
  draw::tessellate(shown, tokens::kGrace.colour, kAtlas, out, 0, 0, 1);
  MESSAGE("a grid of fifteen goods in sight: ", shown.items.size(), " items, ", out.vertices.size(), " vertices, ",
          out.indices.size(), " indices, ", out.commands.size(), " commands");
  CHECK(out.commands.size() == 3);  // under the pictures, the pictures, over them
  CHECK(out.vertices.size() < 3500);
}

TEST_CASE("the fullest grid there can be has room to stand in the world (D519, D524)") {
  // The narrowest letters in every place that takes words, no pictures, tabs or foot, so that the most goods are seen.
  std::string json = R"({"title": "W", "layout": "grid", "columns": 8, "rows": [)";
  for (int i = 0; i < 120; ++i) {
    json += (i > 0 ? "," : "") + std::string(R"({"id": "g)") + std::to_string(i) + R"(", "label": ")" +
            std::string(200, i % 2 == 0 ? 'i' : 'l') + R"(", "value": ")" + std::string(24, 'i') + R"(", "value_note": ")" +
            std::string(40, 'l') + R"("})";
  }
  view::ListBody goods;
  std::string why;
  REQUIRE_MESSAGE(view::read_list(json + "]}", goods, why), why);
  std::size_t most = 0;
  for (const float scale : {0.5f, 0.6f, 0.75f, 0.9f, 1.0f, 1.25f, 1.5f}) {
    view::ListView list;
    list.set(goods);
    view::DisplayList shown;
    list.layout(std::round(list.design_width() * scale), std::round(1080 * list.most_high()), scale, view::test::fonts(),
                shown);
    abi::DrawListData out;
    draw::tessellate(shown, tokens::kGrace.colour, kAtlas, out, 0, 0, 1);
    CAPTURE(scale);
    CHECK(out.vertices.size() <= 2 * std::size_t{abi::kDrawVerticesMax});
    most = std::max(most, out.vertices.size());
  }
  MESSAGE("the fullest grid: ", most, " vertices of ", 2 * std::size_t{abi::kDrawVerticesMax});
}
