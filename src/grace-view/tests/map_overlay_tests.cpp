// SPDX-License-Identifier: MIT
// A map's layers over its relief in game (D312): where items land through the relief's camera, the label rule, what
// lies under the pointer, the focus walk, the budget that keeps the nearest items, and an area's triangles. The same
// rules as the browser's web/tests/unit/overlay.test.ts.
#include <doctest/doctest.h>

#include <cmath>
#include <limits>
#include <string>
#include <vector>

#include "grace/view/map_overlay.h"

using namespace grace::view;
using grace::protocol::MapLayerKind;

namespace {

constexpr float kMetres = 4096;  // a 4096-pixel map at a metre a pixel
const Rect kFrame{100, 50, 800, 800};

ReliefField field_of(float height) {
  ReliefField f;
  f.columns = 9;
  f.rows = 9;
  f.metres_w = kMetres;
  f.metres_h = kMetres;
  f.samples.assign(81, height);
  f.top = std::isnan(height) ? 0 : height;
  return f;
}

MapItem item(std::string id, std::vector<MapPoint> points, std::string text = {}) {
  MapItem it;
  it.id = std::move(id);
  it.points = std::move(points);
  it.text = std::move(text);
  return it;
}

MapLayerDrawn layer(std::string id, MapLayerKind kind, std::vector<MapItem> items) {
  MapLayerDrawn l;
  l.id = std::move(id);
  l.name = l.id;
  l.kind = kind;
  l.tone = default_tone(kind);
  l.items = std::move(items);
  return l;
}

float measure(std::string_view text, MapItemSize) { return static_cast<float>(text.size()) * 7.0f; }

MapPlacement place(const std::vector<MapLayerDrawn>& layers, const ReliefField& field, const Orbit& o,
                   double time = std::numeric_limits<double>::infinity(), std::uint32_t budget = kMapLayerVertices) {
  MapPlacement out;
  place_map_layers(layers, relief_projection(field, o, kFrame), 1, 1, time, 1, measure, budget, out);
  return out;
}

std::vector<std::string> ids(const MapPlacement& p, const std::vector<MapLayerDrawn>& layers) {
  std::vector<std::string> out;
  for (const MapPlaced& it : p.placed) {
    out.push_back(layers[it.layer].items[it.item].id);
  }
  return out;
}

}  // namespace

TEST_CASE("map overlay: a mark at the map's middle lands at the frame's middle; its corners inside it") {
  const ReliefField flat = field_of(0);
  const Orbit home = relief_home(flat, 1);
  const std::vector<MapLayerDrawn> layers{layer("m", MapLayerKind::marks, {item("mid", {{2048, 2048, {}}}),
                                                                           item("nw", {{0, 0, {}}}),
                                                                           item("se", {{4096, 4096, {}}})})};
  const MapPlacement p = place(layers, flat, home);
  REQUIRE(p.placed.size() == 3);
  CHECK(std::fabs(p.placed[0].anchor.x - (kFrame.x + 400)) < 1);
  CHECK(std::fabs(p.placed[0].anchor.y - (kFrame.y + 400)) < 1);
  CHECK(p.placed[1].anchor.x < kFrame.x + 400);
  CHECK(p.placed[1].anchor.x >= kFrame.x);
  CHECK(p.placed[2].anchor.y > kFrame.y + 400);
  CHECK(p.placed[2].anchor.y <= kFrame.bottom());
}

TEST_CASE("map overlay: a point over land not shown sits at the datum, as one at height 0 (EldenNet's answer (f))") {
  Orbit o = relief_home(field_of(0), 1);
  o.pitch = 0.7f;
  const std::vector<MapLayerDrawn> layers{layer("m", MapLayerKind::marks, {item("a", {{1500, 2600, {}}})})};
  const MapPlacement none = place(layers, field_of(std::numeric_limits<float>::quiet_NaN()), o);
  const MapPlacement datum = place(layers, field_of(0), o);
  ReliefField raised = field_of(300);
  raised.samples[4 * 9 + 4] = 0;  // the ground under the camera's target stays at the datum; the point's is raised
  const MapPlacement high = place(layers, raised, o);
  REQUIRE(none.placed.size() == 1);
  CHECK(none.placed[0].anchor == datum.placed[0].anchor);
  CHECK_FALSE(high.placed[0].anchor == datum.placed[0].anchor);
}

TEST_CASE("map overlay: the timeline places what had happened by then; a line only to its last point by then") {
  const ReliefField flat = field_of(0);
  const Orbit home = relief_home(flat, 1);
  MapItem early = item("early", {{1000, 1000, {}}});
  early.t = 10;
  MapItem late = item("late", {{3000, 3000, {}}});
  late.t = 50;
  const std::vector<MapLayerDrawn> layers{
      layer("m", MapLayerKind::marks, {early, late}),
      layer("l", MapLayerKind::lines, {item("walk", {{1000, 1000, 10}, {2048, 1000, 20}, {3000, 1000, 60}})})};
  const MapPlacement at30 = place(layers, flat, home, 30);
  CHECK(ids(at30, layers) == std::vector<std::string>{"early", "walk"});
  const MapPlacement now = place(layers, flat, home);
  CHECK(now.placed[2].count > at30.placed[1].count);  // draped, and longer by now
  const MapScreenPoint end = at30.points[at30.placed[1].first + at30.placed[1].count - 1];
  CHECK(std::fabs(end.x - (kFrame.x + 400)) < 1);  // it ends at its point of t 20
}

TEST_CASE("map overlay: labels never meet, nor cover a mark; a mark's own label is left out where one is") {
  const ReliefField flat = field_of(0);
  const Orbit home = relief_home(flat, 1);
  const std::vector<MapLayerDrawn> layers{
      layer("m", MapLayerKind::marks, {item("lamp", {{2048, 2048, {}}}, "Lamp")}),
      layer("n", MapLayerKind::labels, {item("a", {{1000, 1000, {}}}, "First"), item("b", {{1010, 1000, {}}}, "Second"),
                                        item("c", {{2048, 2048, {}}}, "On the lamp"),
                                        item("d", {{3000, 3000, {}}}, "Far")})};
  const MapPlacement p = place(layers, flat, home);
  CHECK(ids(p, layers) == std::vector<std::string>{"lamp", "a", "d"});
  CHECK(p.placed[0].labelled);
  const std::vector<MapLayerDrawn> first{
      layer("n", MapLayerKind::labels, {item("a", {{2150, 2048, {}}}, "Here first")}),
      layer("m", MapLayerKind::marks, {item("lamp", {{2048, 2048, {}}}, "Lamp")})};
  const MapPlacement q = place(first, flat, home);
  CHECK(ids(q, first) == std::vector<std::string>{"a", "lamp"});
  CHECK_FALSE(q.placed[1].labelled);
}

TEST_CASE("map overlay: what lies under the pointer, and the focus walk") {
  const ReliefField flat = field_of(0);
  const Orbit home = relief_home(flat, 1);
  const std::vector<MapLayerDrawn> layers{
      layer("a", MapLayerKind::areas,
            {item("harbour", {{1500, 1500, {}}, {2600, 1500, {}}, {2600, 2600, {}}, {1500, 2600, {}}})}),
      layer("l", MapLayerKind::lines, {item("road", {{1600, 2300, {}}, {2500, 2300, {}}})}),
      layer("m", MapLayerKind::marks, {item("lamp", {{2048, 2048, {}}}), item("east", {{3000, 2100, {}}}),
                                       item("north", {{2048, 800, {}}}), item("north-east", {{2248, 1598, {}}})})};
  const MapPlacement p = place(layers, flat, home);
  REQUIRE(p.placed.size() == 6);
  const auto id = [&](int i) { return i < 0 ? std::string() : layers[p.placed[i].layer].items[p.placed[i].item].id; };
  const MapScreenPoint lamp = p.placed[2].anchor;
  CHECK(id(map_hit(p, layers, lamp.x + 3, lamp.y - 3, 1)) == "lamp");
  const MapScreenPoint road = p.placed[1].anchor;
  CHECK(id(map_hit(p, layers, road.x, road.y + 4, 1)) == "road");
  CHECK(id(map_hit(p, layers, lamp.x - 40, lamp.y - 40, 1)) == "harbour");
  CHECK(map_hit(p, layers, kFrame.x + 2, kFrame.y + 2, 1) == -1);
  // The walk: the middle first; items at one place in turn (the harbour's middle and the lamp); then by direction.
  const int start = map_nearest(p, kFrame.x + 400, kFrame.y + 400);
  CHECK((id(start) == "harbour" || id(start) == "lamp"));
  CHECK(id(map_step(p, 0, 0, 1)) == "lamp");
  CHECK(id(map_step(p, 2, 1, 0)) == "east");
  CHECK(id(map_step(p, 2, 0, -1)) == "north-east");
  CHECK(map_step(p, 3, 1, 0) == -1);  // nothing east of the east lamp
  CHECK(map_nearest(MapPlacement{}, 0, 0) == -1);
}

TEST_CASE("map overlay: past the budget, the items nearest the middle are kept, in their order") {
  const ReliefField flat = field_of(0);
  const Orbit home = relief_home(flat, 1);
  std::vector<MapItem> marks;
  for (int i = 0; i < 20; ++i) {
    marks.push_back(item("m" + std::to_string(i), {{200.0 * i + 100, 2048, {}}}));
  }
  const std::vector<MapLayerDrawn> layers{layer("m", MapLayerKind::marks, marks)};
  const MapPlacement all = place(layers, flat, home);
  REQUIRE(all.placed.size() == 20);
  const std::uint32_t one = all.placed[0].cost;
  const MapPlacement some = place(layers, flat, home, std::numeric_limits<double>::infinity(), one * 4);
  CHECK(ids(some, layers) == std::vector<std::string>{"m8", "m9", "m10", "m11"});
}

TEST_CASE("map overlay: an area's triangles by ear clipping, either winding, a concave one too") {
  const std::vector<MapScreenPoint> square{{0, 0}, {10, 0}, {10, 10}, {0, 10}};
  CHECK(map_triangulate(square).size() == 6);
  const std::vector<MapScreenPoint> back{{0, 10}, {10, 10}, {10, 0}, {0, 0}};
  CHECK(map_triangulate(back).size() == 6);
  // An L: six corners, four triangles, none of them outside it (their area is the L's).
  const std::vector<MapScreenPoint> l{{0, 0}, {10, 0}, {10, 4}, {4, 4}, {4, 10}, {0, 10}};
  const std::vector<std::uint16_t> t = map_triangulate(l);
  REQUIRE(t.size() == 12);
  float area = 0;
  for (std::size_t i = 0; i < t.size(); i += 3) {
    const MapScreenPoint& a = l[t[i]];
    const MapScreenPoint& b = l[t[i + 1]];
    const MapScreenPoint& c = l[t[i + 2]];
    area += std::fabs((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x)) / 2;
  }
  CHECK(area == doctest::Approx(64));
  CHECK(map_triangulate({{0, 0}, {1, 1}}).empty());
}

TEST_CASE("map overlay: with the marks baked into the atlas a mark costs its quads, a new one a fifth more (D313)") {
  const ReliefField flat = field_of(0);
  const Orbit home = relief_home(flat, 1);
  MapItem fresh = item("new", {{3000, 2048, {}}});
  fresh.fresh = true;
  const std::vector<MapLayerDrawn> layers{layer("m", MapLayerKind::marks, {item("old", {{1000, 2048, {}}}), fresh})};
  MapPlacement shapes;
  place_map_layers(layers, relief_projection(flat, home, kFrame), 1, 1, std::numeric_limits<double>::infinity(), 1,
                   measure, kMapLayerVertices, shapes);
  MapPlacement sprites;
  place_map_layers(layers, relief_projection(flat, home, kFrame), 1, 1, std::numeric_limits<double>::infinity(), 1,
                   measure, kMapLayerVertices, sprites, true);
  REQUIRE(sprites.placed.size() == 2);
  CHECK(sprites.placed[0].cost == 16);  // its glow, its disc, its halo and its icon or middle
  CHECK(sprites.placed[1].cost == 20);  // and a new thing's ring
  CHECK(shapes.placed[0].cost > 5 * sprites.placed[0].cost);
}

TEST_CASE("map overlay: a long line is thinned on screen, and kept only where it comes near the frame (D316)") {
  const ReliefField flat = field_of(0);
  const Orbit home = relief_home(flat, 1);
  // Two thousand points a level-0 pixel apart, across the middle of the map: about 0.2 display pixels apart.
  std::vector<MapPoint> dense;
  for (int i = 0; i < 2000; ++i) {
    dense.push_back({1000.0 + i, 2048, {}});
  }
  const std::vector<MapLayerDrawn> layers{layer("l", MapLayerKind::lines, {item("trail", dense)})};
  const MapPlacement p = place(layers, flat, home);
  REQUIRE(p.placed.size() == 1);
  const MapPlaced& trail = p.placed[0];
  CHECK(trail.count < 200);  // some 390 display pixels long, a point every 3 or more
  CHECK(trail.count > 100);
  CHECK(trail.cost == 8 * trail.count);  // its stroke and its glow, four vertices a point each
  for (std::uint32_t k = trail.first + 1; k + 1 < trail.first + trail.count; ++k) {
    CHECK(std::hypot(p.points[k].x - p.points[k - 1].x, p.points[k].y - p.points[k - 1].y) >= 3 - 1e-3);
  }
  // Its ends are kept: the line still starts and ends where a line of its two ends alone does.
  const std::vector<MapLayerDrawn> straight{
      layer("l", MapLayerKind::lines, {item("ends", {{1000, 2048, {}}, {2999, 2048, {}}})})};
  const MapPlacement q = place(straight, flat, home);
  REQUIRE(q.placed.size() == 1);
  CHECK(std::fabs(p.points[trail.first].x - q.points[q.placed[0].first].x) < 0.01f);
  CHECK(std::fabs(p.points[trail.first + trail.count - 1].x - q.points[q.placed[0].first + q.placed[0].count - 1].x) <
        0.01f);
}

TEST_CASE("map overlay: a line that leaves the frame and comes back lifts the pen across the gap (D316)") {
  const ReliefField flat = field_of(0);
  Orbit o = relief_home(flat, 1);
  o.distance /= 4;  // zoomed in: the frame shows the middle quarter of the map
  // Out to the west, far past the frame, then back in further south.
  const std::vector<MapLayerDrawn> layers{layer(
      "l", MapLayerKind::lines,
      {item("loop", {{2048, 2000, {}}, {100, 2000, {}}, {100, 2100, {}}, {2048, 2100, {}}})})};
  const MapPlacement p = place(layers, flat, o);
  REQUIRE(p.placed.size() == 1);
  const MapPlaced& loop = p.placed[0];
  std::uint32_t lifts = 0;
  for (std::uint32_t k = loop.first; k < loop.first + loop.count; ++k) {
    lifts += p.points[k].lift ? 1 : 0;
  }
  CHECK(lifts == 1);  // one gap, where the line was off the frame
  CHECK_FALSE(p.points[loop.first].lift);
  // Nothing is hit in the gap between the runs, though both runs are there.
  const auto at = [&](std::uint32_t k) { return p.points[k]; };
  std::uint32_t lift = loop.first;
  while (!at(lift).lift) {
    ++lift;
  }
  const MapScreenPoint a = at(lift - 1);
  const MapScreenPoint b = at(lift);
  CHECK(map_hit(p, layers, (a.x + b.x) / 2 + 40, (a.y + b.y) / 2, 1) == -1);
  CHECK(map_hit(p, layers, at(loop.first).x, at(loop.first).y, 1) == 0);
}
