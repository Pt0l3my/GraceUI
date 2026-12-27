// A graph in game (D362): its body read as the browser's readGraphBody reads it, and its camera and projection the
// browser's own, to the numbers web/src/graph/orbit.ts and overlay.ts give for the same input.
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "grace/protocol/codec.h"
#include "grace/view/graph_scene.h"

using namespace grace::view;
using grace::protocol::Json;

namespace {

grace::protocol::GraphInfo info_of(bool detail) {
  grace::protocol::GraphInfo info;
  info.id = "year";
  info.name = "The year";
  info.kinds = {{"event", "Events", grace::protocol::Icon::spark, std::nullopt},
                {"person", "People", grace::protocol::Icon::person, std::nullopt}};
  info.links = {{"met", "Met", std::nullopt}};
  if (detail) {
    info.detail_family = "lantern.lamp";
  }
  return info;
}

}  // namespace

TEST_CASE("a graph's body is read whole or left out, as the browser reads it (D362)") {
  const Json body = Json::parse(R"({
    "nodes": [
      {"id": "a", "kind": "person", "label": "Orla", "t": 0, "group": "north", "detail": "harbour", "tip": "Met"},
      {"id": "b", "kind": "event", "label": "A lamp lit", "t": 60},
      {"id": "c", "kind": "weather", "label": "Rain", "t": 60},
      {"id": "d", "kind": "event", "label": "Two\nlines", "t": 60},
      {"id": "e", "kind": "event", "label": "Half", "t": 1.5},
      {"id": "f", "kind": "event", "label": "Grouped", "t": 2, "group": 3},
      {"id": "a", "kind": "event", "label": "Again", "t": 5},
      {"id": "g", "kind": "event", "label": "A tip too long", "t": 7, "tip": "Not\none line"},
      "not a node"
    ],
    "links": [
      {"from": "a", "to": "b", "kind": "met"},
      {"from": "a", "to": "c", "kind": "met"},
      {"from": "a", "to": "a", "kind": "met"},
      {"from": "a", "to": "b", "kind": "loves"},
      {"from": "b", "to": "g"}
    ]
  })");
  const GraphBody read = read_graph_body(info_of(true), body);
  REQUIRE(read.nodes.size() == 3);
  CHECK(read.nodes[0].id == "a");
  CHECK(read.nodes[0].label == "Orla");
  CHECK(read.nodes[0].has_group);
  CHECK(read.nodes[0].detail == "harbour");
  CHECK(read.nodes[0].tip == "Met");
  CHECK(read.nodes[1].id == "b");
  CHECK(read.nodes[2].id == "g");
  CHECK(read.nodes[2].tip.empty());  // a tip of two lines is left out, its node kept
  REQUIRE(read.links.size() == 1);
  CHECK(read.links[0].to == "b");
  // A detail only where the graph has a detail family.
  CHECK(read_graph_body(info_of(false), body).nodes[0].detail.empty());
  // A label counts characters, not bytes: 64 two-byte characters are within it, 65 are not.
  std::string long_label;
  for (int i = 0; i < 64; ++i) {
    long_label += "\xc3\xa9";
  }
  Json one = Json::parse(R"({"nodes": [{"id": "x", "kind": "event", "t": 0}], "links": []})");
  one["nodes"][0]["label"] = long_label;
  CHECK(read_graph_body(info_of(false), one).nodes.size() == 1);
  one["nodes"][0]["label"] = long_label + "e";
  CHECK(read_graph_body(info_of(false), one).nodes.empty());
  CHECK(read_graph_body(info_of(false), Json::array()).nodes.empty());
}

// The same cases as web/tests/unit/graph-view.test.ts, "a body in parts".
TEST_CASE("a node's image (1.31) is a picture key, or let go and the node kept, as the browser reads it") {
  const Json body = Json::parse(R"({"nodes": [
    {"id": "a", "kind": "event", "label": "Kept", "t": 0, "image": "j3.s41"},
    {"id": "b", "kind": "event", "label": "Capital", "t": 1, "image": "J3.s41"},
    {"id": "c", "kind": "event", "label": "A device", "t": 2, "image": "nul.s1"},
    {"id": "d", "kind": "event", "label": "A slash", "t": 3, "image": "j3/s41"},
    {"id": "e", "kind": "event", "label": "Not a string", "t": 4, "image": 41},
    {"id": "f", "kind": "event", "label": "A device's name inside", "t": 5, "image": "j3.con"},
    {"id": "g", "kind": "event", "label": "com10 is no device", "t": 6, "image": "com10"}
  ]})");
  const GraphBody read = read_graph_body(info_of(false), body);
  REQUIRE(read.nodes.size() == 7);
  const std::vector<std::string> want = {"j3.s41", "", "", "", "", "j3.con", "com10"};
  for (std::size_t i = 0; i < want.size(); ++i) {
    CHECK(read.nodes[i].image == want[i]);
  }
  CHECK_FALSE(picture_key(std::string(65, 'a')));
  CHECK(picture_key(std::string(64, 'a')));
  CHECK_FALSE(picture_key("lpt9"));
  CHECK(picture_key("lpt"));
}

TEST_CASE("chains (1.30): whole or left out, the first of an id, across the parts; a node's chain let go if none "
          "holds it") {
  const grace::protocol::GraphInfo year = info_of(true);
  const Json part = Json::parse(R"({"chains": [{"id": "c.orla", "title": "Orla Venn", "kind": "person",
                                                "detail": "orla"}],
    "nodes": [{"id": "orla", "kind": "person", "label": "Orla Venn", "t": 60, "chain": "c.orla"}], "links": []})");
  Json topic = Json::parse(R"({"chains": [
      {"id": "c.orla", "title": "Again", "kind": "person"},
      {"id": "c.foes", "title": "Great foes felled", "kind": "event"},
      {"id": "c.bad", "title": "Two\nlines", "kind": "event"},
      {"id": "c.odd", "title": "Weather", "kind": "weather"},
      {"id": "Bad Id", "title": "Bad", "kind": "event"}],
    "nodes": [
      {"id": "m1", "kind": "event", "label": "A lamp lit", "t": 300, "chain": "c.orla"},
      {"id": "m2", "kind": "event", "label": "The tide", "t": 400, "chain": "c.none"},
      {"id": "m3", "kind": "event", "label": "Odd", "t": 500, "chain": 7},
      {"id": "m4", "kind": "event", "label": "A foe felled", "t": 900, "chain": "c.foes"}],
    "links": []})");
  topic["chains"].push_back(Json{{"id", "c.long"}, {"title", std::string(81, 'x')}, {"kind", "event"}});
  const std::vector<const Json*> parts{&part};
  const GraphBody read = read_graph_body(year, topic, parts);
  REQUIRE(read.chains.size() == 2);
  CHECK(read.chains[0].id == "c.orla");
  CHECK(read.chains[0].title == "Orla Venn");  // the part's stands
  CHECK(read.chains[0].kind == "person");
  CHECK(read.chains[0].detail == "orla");
  CHECK(read.chains[1].id == "c.foes");
  CHECK(read.chains[1].detail.empty());
  REQUIRE(read.nodes.size() == 4);
  CHECK((read.nodes[0].id == "orla" && read.nodes[0].chain == "c.orla" && read.nodes[0].has_chain));
  CHECK((read.nodes[1].id == "m1" && read.nodes[1].chain == "c.orla"));
  CHECK((read.nodes[2].id == "m2" && !read.nodes[2].has_chain && read.nodes[2].chain.empty()));  // kept, let go
  CHECK((read.nodes[3].id == "m4" && read.nodes[3].chain == "c.foes"));  // m3's chain is no string: left out
  // A detail only where the graph has a detail family.
  CHECK(read_graph_body(info_of(false), part).chains[0].detail.empty());
}

TEST_CASE("a body in parts (D364): the parts' first, in order, then the topic's own; each id once; links across") {
  grace::protocol::GraphInfo year = info_of(true);
  year.links = {{"then", "Then", grace::protocol::GraphLinkStyle::thread}};
  year.family = "year.part";
  REQUIRE(graph_family(year) != nullptr);
  const Json topic = Json::parse(R"({"parts": ["spring", "Bad Key", "summer", "spring", "autumn"],
    "nodes": [{"id": "c", "kind": "event", "label": "C", "t": 30},
              {"id": "a", "kind": "event", "label": "A again", "t": 31}],
    "links": [{"from": "b", "to": "c", "kind": "then"}, {"from": "c", "to": "z", "kind": "then"}]})");
  std::vector<std::string_view> keys;
  graph_part_keys(year, topic, keys);
  CHECK(keys == std::vector<std::string_view>{"spring", "summer", "autumn"});
  graph_part_keys(info_of(true), topic, keys);
  CHECK(keys.empty());  // no family: no parts
  const Json spring = Json::parse(R"({"nodes": [{"id": "a", "kind": "event", "label": "A", "t": 10}], "links": []})");
  const Json summer = Json::parse(R"({"nodes": [{"id": "b", "kind": "event", "label": "B", "t": 20}],
    "links": [{"from": "a", "to": "b", "kind": "then"}], "parts": ["deeper"]})");  // a part's own parts are not read
  const std::vector<const Json*> parts{&spring, &summer, nullptr};  // autumn not yet published
  const GraphBody read = read_graph_body(year, topic, parts);
  REQUIRE(read.nodes.size() == 3);
  CHECK(read.nodes[0].id == "a");
  CHECK(read.nodes[0].label == "A");
  CHECK(read.nodes[1].id == "b");
  CHECK(read.nodes[2].id == "c");
  REQUIRE(read.links.size() == 2);
  CHECK((read.links[0].from == "a" && read.links[0].to == "b"));
  CHECK((read.links[1].from == "b" && read.links[1].to == "c"));
  // The limits counted across them all.
  const auto half = [](int from) {
    Json out = Json::parse(R"({"nodes": [], "links": []})");
    for (int i = 0; i < static_cast<int>(kGraphMaxNodes / 2) + 5; ++i) {
      out["nodes"].push_back(Json{{"id", "n" + std::to_string(from + i)}, {"kind", "event"}, {"label", "E"},
                                  {"t", from + i}});
    }
    return out;
  };
  const Json first = half(0);
  const Json second = half(static_cast<int>(kGraphMaxNodes));
  const std::vector<const Json*> halves{&first, &second};
  const Json own = Json::parse(R"({"nodes": [{"id": "own", "kind": "event", "label": "O", "t": 1}], "links": []})");
  CHECK(read_graph_body(year, own, halves).nodes.size() == kGraphMaxNodes);
  Json many = Json::parse(R"({"parts": []})");
  for (int i = 0; i < 70; ++i) {
    many["parts"].push_back("p" + std::to_string(i));
  }
  graph_part_keys(year, many, keys);
  CHECK(keys.size() == kGraphMaxParts);
  // A family that is its detail family is no family.
  year.family = year.detail_family;
  CHECK(graph_family(year) == nullptr);
}

TEST_CASE("a graph's camera opens, moves and projects as the browser's (D362)") {
  const GraphExtent extent{10, 8};
  const GraphOrbit home = graph_home(extent, 1.6f);
  CHECK(home.target[0] == doctest::Approx(0));
  CHECK(home.target[1] == doctest::Approx(-2.4));
  CHECK(home.distance == doctest::Approx(30.0767922589).epsilon(1e-5));
  CHECK(home.yaw == doctest::Approx(-0.32));
  CHECK(home.pitch == doctest::Approx(0.3));
  // A point of the world onto a frame of 800 by 500 at (10, 20): the browser's pixel.
  const GraphProjection p = graph_projection(home, extent, Rect{10, 20, 800, 500});
  const GraphProjection::Point at = p.project(1, 2, 3);
  CHECK(at.front);
  CHECK(at.x == doctest::Approx(459.331244168).epsilon(1e-4));
  CHECK(at.y == doctest::Approx(179.963171337).epsilon(1e-4));
  CHECK(at.depth == doctest::Approx(26.3565028906).epsilon(1e-4));
  CHECK(p.focal == doctest::Approx(686.869382858).epsilon(1e-4));
  // Turned, panned, zoomed and kept near, as the browser's.
  const GraphOrbit moved =
      graph_clamp(graph_zoomed(graph_panned(graph_turned(home, 120, -40, 800), 30, 15, 500), 1.25f), extent);
  CHECK(moved.target[0] == doctest::Approx(-0.85690934).epsilon(1e-4));
  CHECK(moved.target[1] == doctest::Approx(-1.74987338).epsilon(1e-4));
  CHECK(moved.target[2] == doctest::Approx(-1.00006341).epsilon(1e-4));
  CHECK(moved.distance == doctest::Approx(24.0614338).epsilon(1e-4));
  CHECK(moved.yaw == doctest::Approx(-0.791238898).epsilon(1e-4));
  CHECK(moved.pitch == doctest::Approx(0.142920367).epsilon(1e-4));
  const GraphOrbit kept = graph_clamp(GraphOrbit{{999, -999, 3}, 0.1f, 7.5f, 3}, extent);
  CHECK(kept.target[0] == doctest::Approx(47));
  CHECK(kept.target[1] == doctest::Approx(-23.5));
  CHECK(kept.distance == doctest::Approx(1.5));
  CHECK(kept.yaw == doctest::Approx(1.21681469).epsilon(1e-4));
  CHECK(kept.pitch == doctest::Approx(kGraphPitchLimit));
  // Behind the eye: not in front, never drawn.
  CHECK_FALSE(p.project(p.eye[0] * 2, p.eye[1] * 2, p.eye[2] * 2).front);
}

// The same numbers as the browser's: web/tests/unit/graph-view.test.ts, "the first view".
TEST_CASE("a graph's first view holds its things, their middle in the frame's, as the browser's (D509)") {
  const GraphExtent extent{10, 8};
  // A few things all to one side of the axis: in the middle all the same, and no nearer than one alone.
  const std::vector<m4::Vec3> few{{-3, 4, -2}, {0.5f, 4.6f, -2.4f}, {3.2f, 3.1f, -1.5f}};
  const GraphOrbit o = graph_home(extent, 1.6f, few);
  CHECK(o.target[0] == doctest::Approx(-0.23996921).epsilon(1e-4));
  CHECK(o.target[1] == doctest::Approx(4.05451879).epsilon(1e-4));
  CHECK(o.target[2] == doctest::Approx(-2.02707447).epsilon(1e-4));
  CHECK(o.distance == doctest::Approx(12));
  CHECK(o.yaw == doctest::Approx(-0.32));
  CHECK(o.pitch == doctest::Approx(0.3));
  // One alone: in the very middle.
  const std::vector<m4::Vec3> one{{0, 2.949476f, -2.701961f}};
  CHECK(graph_home(extent, 1.6f, one).target[1] == doctest::Approx(2.949476).epsilon(1e-4));
  CHECK(graph_home(extent, 1.6f, one).distance == doctest::Approx(12));
  // Many, near and far, in a wide frame, a tall one and a narrow one: every one within it with room for its body, the
  // outermost near its edges, and as much left over on one side as on the other.
  std::vector<m4::Vec3> many;
  for (int i = 0; i < 60; ++i) {
    const auto t = static_cast<float>(i);
    many.push_back({t * 0.4f - 5, 7 * std::sin(t * 2.4f) + 2, 7 * std::cos(t * 2.4f)});
  }
  for (const float aspect : {0.5f, 1.0f, 1.6f, 3.5f}) {
    const Rect frame{0, 0, 600 * aspect, 600};
    const GraphProjection p = graph_projection(graph_home(extent, aspect, many), extent, frame);
    float x0 = 1e9f;
    float x1 = -1e9f;
    float y0 = 1e9f;
    float y1 = -1e9f;
    for (const m4::Vec3& at : many) {
      const GraphProjection::Point on = p.project(at[0], at[1], at[2]);
      REQUIRE(on.front);
      x0 = std::min(x0, on.x);
      x1 = std::max(x1, on.x);
      y0 = std::min(y0, on.y);
      y1 = std::max(y1, on.y);
    }
    INFO("aspect ", aspect);
    CHECK(x0 > frame.w * 0.07f);
    CHECK(x1 < frame.w * 0.93f);
    CHECK(y0 > frame.h * 0.07f);
    CHECK(y1 < frame.h * 0.93f);
    CHECK(std::max((x1 - x0) / frame.w, (y1 - y0) / frame.h) > 0.7f);
    CHECK(std::abs((x0 + x1) / 2 - frame.w / 2) < frame.w * 0.05f);
    CHECK(std::abs((y0 + y1) / 2 - frame.h / 2) < frame.h * 0.05f);
  }
}

TEST_CASE("a graph's axis ticks are the browser's (D362)") {
  const std::vector<GraphTick> ticks = graph_axis_ticks({{0, -5}, {120, -3}, {900, 1}, {4000, 5}}, 8);
  const double expect[][2] = {{0, -5}, {600, -0.538461538}, {1200, 1.387096774}, {1800, 2.161290323},
                              {2400, 2.935483871}, {3000, 3.709677419}, {3600, 4.483870968}};
  REQUIRE(ticks.size() == std::size(expect));
  for (std::size_t i = 0; i < ticks.size(); ++i) {
    CHECK(ticks[i].t == doctest::Approx(expect[i][0]));
    CHECK(ticks[i].x == doctest::Approx(expect[i][1]).epsilon(1e-6));
  }
  CHECK(graph_axis_ticks({}).empty());
  CHECK(graph_axis_ticks({{30, 0}}).size() == 1);
}

TEST_CASE("a graph's share: long labels come off it, short ones cost it nothing, a third of it always kept (D376)") {
  std::vector<std::uint32_t> none;
  CHECK(graph_share(none) == kGraphVertices);
  std::vector<std::uint32_t> names(200, 12);  // fourteen of 24 + 48: 1,008
  CHECK(graph_share(names) == kGraphVertices);
  std::vector<std::uint32_t> words(200, 64);  // fourteen of 24 + 256: 3,920, some 2,720 past what the page leaves
  CHECK(graph_share(words) == kGraphVertices - 2720);
  std::vector<std::uint32_t> endless(20, 100000);
  CHECK(graph_share(endless) == kGraphVertices / 3);
}

TEST_CASE("a graph's drawing keeps to its share of vertices: the focus and its own first, coarser before left out") {
  // Ten nodes in a row, nearer to the right; links from node 0 to each other, and a thread 8–9.
  std::vector<GraphOnScreen> at;
  for (int i = 0; i < 10; ++i) {
    at.push_back(GraphOnScreen{static_cast<float>(i * 20), 50, static_cast<float>(20 - i), 6, true});
  }
  const std::vector<bool> shown(10, true);
  std::vector<GraphLinkAt> links;
  for (std::size_t i = 1; i < 10; ++i) {
    links.push_back({0, i, false});
  }
  links.push_back({8, 9, true});
  GraphPlan plan;
  // Room for everything: every node whole, every link with its glow, drawn the farthest first.
  graph_plan(at, shown, links, -1, kGraphVertices, plan);
  CHECK(std::count(plan.node.begin(), plan.node.end(), GraphLook::whole) == 10);
  CHECK(std::count(plan.link.begin(), plan.link.end(), 2) == 9);
  // The thread 8–9 one line from its first to its last, with its glow (D367), not a link of its own.
  CHECK(plan.link[9] == 0);
  CHECK(plan.thread == std::vector<std::size_t>{8, 9});
  CHECK(plan.thread_lift == std::vector<std::uint8_t>{1, 0});
  CHECK(plan.thread_glow);
  CHECK(plan.order.front() == 0);
  CHECK(plan.order.back() == 9);
  CHECK(plan.vertices == 10 * kGraphWholeNode + 9 * kGraphGlowLink + 2 * 2 * kGraphThreadPoint);
  // Drawn as shapes (no sprites in the bake, D376): a circle in a ring costs some ten times as much, so fewer nodes are
  // more than a dot, and the plan still keeps its share.
  graph_plan(at, shown, links, -1, 1400, plan, 0, kGraphShapeCosts);
  CHECK(std::count(plan.node.begin(), plan.node.end(), GraphLook::whole) == 2);
  CHECK(std::count(plan.node.begin(), plan.node.end(), GraphLook::dot) == 8);
  CHECK(plan.vertices <= 1400);
  // A small share: the nearest are whole, then discs; the focus's links before the others.
  graph_plan(at, shown, links, 0, 400, plan);
  CHECK(plan.node[0] == GraphLook::whole);  // the focus, though the farthest
  CHECK(plan.vertices <= 400);
  std::size_t whole = 0;
  std::size_t coarser = 0;
  for (const GraphLook look : plan.node) {
    whole += look == GraphLook::whole ? 1 : 0;
    coarser += look == GraphLook::disc || look == GraphLook::dot ? 1 : 0;
  }
  CHECK(whole >= 1);
  CHECK(coarser >= 1);  // coarser before anything is left out
  CHECK(std::count(plan.node.begin(), plan.node.end(), GraphLook::none) == 0);  // ten dots fit in any share
  for (std::size_t i = 1; i < 10; ++i) {
    for (std::size_t j = 1; j < 10; ++j) {
      if (plan.node[i] < plan.node[j]) {
        CHECK(at[i].depth >= at[j].depth);  // the nearer are drawn the fuller
      }
    }
  }
  for (std::size_t k = 0; k < links.size(); ++k) {
    if (plan.link[k] != 0) {
      CHECK(plan.node[links[k].a] != GraphLook::none);
      CHECK(plan.node[links[k].b] != GraphLook::none);
    }
  }
  // A hidden node or one behind the eye is never drawn, nor its links.
  std::vector<bool> some = shown;
  some[3] = false;
  at[4].front = false;
  graph_plan(at, some, links, -1, kGraphVertices, plan);
  CHECK(plan.node[3] == GraphLook::none);
  CHECK(plan.node[4] == GraphLook::none);
  CHECK(plan.as[3] == kGraphNoNode);
  CHECK(plan.link[2] == 0);
  CHECK(plan.link[3] == 0);
  // The pick: the nearest the eye under the point, within the reach.
  CHECK(graph_pick(at, shown, 100, 52, 7) == 5);
  CHECK(graph_pick(at, shown, 100, 70, 7) == -1);
  CHECK(graph_pick(at, some, 60, 50, 7) == -1);  // node 3 is hidden
}

TEST_CASE("a long journey is drawn to its end within the share: far nodes as dots, one per few pixels (D367)") {
  // 2,090 nodes along an axis going away from the eye, their size falling with depth, as a journey of 120 hours seen
  // whole: the far ones crowd into a few pixels. A thread through them in order, and a link from each to one of 60.
  std::vector<GraphOnScreen> at;
  for (int k = 0; k < 2090; ++k) {
    const float depth = 10.0f + static_cast<float>(k) * 0.2f;
    const float lane = static_cast<float>((k * 37) % 11) - 5.0f;
    at.push_back(GraphOnScreen{960 + 6000 * (1 - 10 / depth) / 10 + lane * 400 / depth, 540 + lane * 300 / depth,
                               depth, 80 / depth, true});
  }
  const std::vector<bool> shown(at.size(), true);
  std::vector<GraphLinkAt> links;
  for (std::size_t k = 1; k < at.size(); ++k) {
    links.push_back({k - 1, k, true});
    links.push_back({k, k % 60, false});
  }
  GraphPlan plan;
  const float cell = 3;
  graph_plan(at, shown, links, -1, kGraphVertices, plan, cell);
  CHECK(plan.vertices <= kGraphVertices);
  std::size_t drawn = 0;
  for (std::size_t i = 0; i < at.size(); ++i) {
    // Every node is drawn, or drawn as a nearer one whose middle is in its cell.
    REQUIRE(plan.as[i] != kGraphNoNode);
    const std::size_t j = plan.as[i];
    CHECK(plan.node[j] != GraphLook::none);
    if (j == i) {
      ++drawn;
    } else {
      CHECK(at[j].depth <= at[i].depth);
      CHECK(std::floor(at[j].x / plan.cell) == std::floor(at[i].x / plan.cell));
      CHECK(std::floor(at[j].y / plan.cell) == std::floor(at[i].y / plan.cell));
    }
  }
  CHECK(drawn < at.size());  // the far crowd stands in for itself once a cell
  CHECK(plan.cell >= cell);
  CHECK(plan.cell <= cell * 8);  // made larger three times at most
  CHECK(plan.node[0] == GraphLook::whole);  // the nearest whole
  CHECK(plan.node[plan.order.front()] == GraphLook::dot);  // the farthest a dot
  // The thread one line through drawn nodes from the first moment to the last, never twice the same point in a row.
  REQUIRE(plan.thread.size() >= 2);
  CHECK(plan.thread.front() == plan.as[0]);
  CHECK(plan.thread.back() == plan.as[at.size() - 1]);
  CHECK(std::count(plan.thread_lift.begin(), plan.thread_lift.end(), 1) == 1);
  for (std::size_t j = 0; j < plan.thread.size(); ++j) {
    CHECK(plan.node[plan.thread[j]] != GraphLook::none);
    if (j > 0) {
      CHECK(plan.thread[j] != plan.thread[j - 1]);
    }
  }
  // Every other link drawn joins two drawn nodes, a pair once, and none of them is the thread's.
  std::set<std::pair<std::size_t, std::size_t>> pairs;
  std::size_t others = 0;
  for (std::size_t k = 0; k < links.size(); ++k) {
    if (plan.link[k] == 0) {
      continue;
    }
    const std::size_t a = plan.as[links[k].a];
    const std::size_t b = plan.as[links[k].b];
    CHECK(!links[k].thread);
    CHECK(a != b);
    CHECK(pairs.insert({std::min(a, b), std::max(a, b)}).second);
    ++others;
  }
  CHECK(others > 0);
  // Without a cell nothing is merged, and the share keeps the nearest.
  graph_plan(at, shown, links, -1, kGraphVertices, plan);
  CHECK(plan.vertices <= kGraphVertices);
  CHECK(plan.as[0] == 0);
  CHECK(plan.as[at.size() - 1] == kGraphNoNode);
}

TEST_CASE("a graph's labels: the wanted first, then the nearest, never two overlapping or off the frame") {
  std::vector<GraphOnScreen> at = {{100, 100, 5, 10, true}, {110, 100, 4, 10, true}, {300, 100, 9, 10, true},
                                   {100, 395, 3, 10, true}};
  const std::vector<bool> shown(4, true);
  const std::vector<float> widths(4, 60);
  std::vector<GraphLabel> out;
  graph_place_labels(at, shown, widths, {2}, 12, Rect{0, 0, 400, 400}, 20, 4, {}, out);
  REQUIRE(out.size() == 2);
  CHECK(out[0].node == 2);  // wanted
  CHECK(out[1].node == 1);  // the nearer of the two that overlap; node 3's would fall off the frame
  CHECK(out[1].plate.y == 114);
  graph_place_labels(at, shown, widths, {}, 1, Rect{0, 0, 400, 400}, 20, 4, {}, out);
  CHECK(out.size() == 1);
  graph_place_labels(at, shown, widths, {}, 12, Rect{0, 0, 400, 400}, 20, 4, {Rect{0, 100, 400, 40}}, out);
  CHECK(out.empty());
}
