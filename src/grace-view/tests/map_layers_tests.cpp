// A map's layers (D307 to D310): fixtures/map-layer-cases.json's bodies, layers and timeline, which the browser view's
// web/tests/unit/layers.test.ts runs too, so that both views draw the same items; and the demo isle's own layers.
#include <doctest/doctest.h>

#include <cmath>
#include <fstream>
#include <sstream>
#include <string>

#include "grace/view/map_layers.h"

using namespace grace::view;
using grace::protocol::Json;
using grace::protocol::MapLayerKind;

namespace {

Json read_json(const std::string& path) {
  std::ifstream file(path);
  REQUIRE(file.good());
  std::stringstream text;
  text << file.rdbuf();
  return Json::parse(text.str());
}

// {"repeat": x, "times": n} stands for n copies of x; a repeated item whose id is empty takes its index.
Json expand(const Json& value) {
  if (value.is_object() && value.contains("repeat") && value.contains("times") && value.size() == 2) {
    Json out = Json::array();
    const auto n = value["times"].get<std::size_t>();
    for (std::size_t i = 0; i < n; ++i) {
      Json copy = expand(value["repeat"]);
      if (copy.is_object() && copy.contains("id") && copy["id"] == "") {
        copy["id"] = "m" + std::to_string(i);
      }
      out.push_back(std::move(copy));
    }
    return out;
  }
  if (value.is_object()) {
    Json out = Json::object();
    for (const auto& [k, v] : value.items()) {
      out[k] = expand(v);
    }
    return out;
  }
  if (value.is_array()) {
    Json out = Json::array();
    for (const Json& v : value) {
      out.push_back(expand(v));
    }
    return out;
  }
  return value;
}

MapLayerKind kind_of(const Json& c) {
  MapLayerKind kind{};
  REQUIRE(grace::protocol::from_string(c.value("kind", std::string("marks")), kind));
  return kind;
}

MapLayerRules rules_of(const Json& cases, const Json& c) {
  MapLayerRules rules;
  rules.kind = kind_of(c);
  rules.width = cases["grid"][0].get<double>();
  rules.height = cases["grid"][1].get<double>();
  rules.detail = c.value("detail", false);
  rules.parts = c.value("parts", false);
  return rules;
}

std::vector<std::string> ids(const std::vector<MapItem>& items) {
  std::vector<std::string> out;
  for (const MapItem& item : items) {
    out.push_back(item.id);
  }
  return out;
}

// A layer case's body: {"items": [ids]} or {"count": n, "prefix": p}.
MapLayerBody body_of(const Json& spec) {
  MapLayerBody body;
  if (spec.contains("items")) {
    for (const Json& id : spec["items"]) {
      MapItem item;
      item.id = id.get<std::string>();
      body.items.push_back(std::move(item));
    }
  } else {
    for (std::size_t i = 0; i < spec["count"].get<std::size_t>(); ++i) {
      MapItem item;
      item.id = spec["prefix"].get<std::string>() + std::to_string(i);
      body.items.push_back(std::move(item));
    }
  }
  return body;
}

Json points_json(const std::vector<MapPoint>& points) {
  Json out = Json::array();
  for (const MapPoint& p : points) {
    Json one = Json::array({p.x, p.y});
    if (p.t) {
      one.push_back(*p.t);
    }
    out.push_back(one);
  }
  return out;
}

}  // namespace

TEST_CASE("map layers: each shared case keeps the same items and parts") {
  const Json cases = read_json(GRACE_MAP_LAYER_CASES);
  for (const Json& c : cases["cases"]) {
    INFO(c["name"].get<std::string>());
    const MapLayerBody body = read_map_layer_body(expand(c["body"]), rules_of(cases, c), c.value("topic", true));
    if (c.contains("kept_count")) {
      CHECK(body.items.size() == c["kept_count"].get<std::size_t>());
    } else {
      CHECK(ids(body.items) == c["kept"].get<std::vector<std::string>>());
    }
    CHECK(body.parts == c.value("parts_kept", std::vector<std::string>{}));
  }
}

TEST_CASE("map layers: a kept item holds what its space published") {
  const Json cases = read_json(GRACE_MAP_LAYER_CASES);
  const Json& c = cases["cases"][0];
  const MapLayerBody body = read_map_layer_body(expand(c["body"]), rules_of(cases, c), true);
  REQUIRE(body.items.size() >= 2);
  const MapItem& b = body.items[1];
  CHECK(b.points == std::vector<MapPoint>{{4096, 4096, std::nullopt}});
  CHECK(b.tip == "At the corner");
  CHECK(b.size == MapItemSize::large);
  CHECK(b.t == 5);
  CHECK(b.fresh);
  CHECK(b.detail == "b-1");
  CHECK(body.items[2].text == "Pier");
  CHECK(body.items[4].points == std::vector<MapPoint>{{1.5, 2.25, std::nullopt}});
}

TEST_CASE("map layers: a layer draws its parts' items, then its topic's own") {
  const Json cases = read_json(GRACE_MAP_LAYER_CASES);
  for (const Json& c : cases["layers"]) {
    INFO(c["name"].get<std::string>());
    const MapLayerBody topic = body_of(c["topic"]);
    std::vector<MapLayerBody> members;
    for (const Json& m : c["members"]) {
      members.push_back(m.is_null() ? MapLayerBody{} : body_of(m));
    }
    std::vector<const MapLayerBody*> named;
    for (std::size_t i = 0; i < members.size(); ++i) {
      named.push_back(c["members"][i].is_null() ? nullptr : &members[i]);
    }
    const std::vector<MapItem> items = map_layer_items(topic, named);
    if (c.contains("kept_count")) {
      CHECK(items.size() == c["kept_count"].get<std::size_t>());
      CHECK(items.back().id == c["last"].get<std::string>());
    } else {
      CHECK(ids(items) == c["kept"].get<std::vector<std::string>>());
    }
  }
}

TEST_CASE("map layers: the timeline draws the same points") {
  const Json cases = read_json(GRACE_MAP_LAYER_CASES);
  for (const Json& c : cases["timeline"]) {
    INFO(c["name"].get<std::string>());
    MapLayerRules rules = rules_of(cases, c);
    const MapLayerBody body = read_map_layer_body(Json{{"items", Json::array({c["item"]})}}, rules, true);
    REQUIRE(body.items.size() == 1);
    std::vector<MapPoint> points;
    const bool drawn = map_item_at(body.items[0], rules.kind, c["time"].get<double>(), points);
    if (c["points"].is_null()) {
      CHECK_FALSE(drawn);
      CHECK(points.empty());
    } else {
      CHECK(drawn);
      CHECK(points_json(points) == c["points"]);
    }
  }
  for (const Json& c : cases["timed"]) {
    INFO(c["name"].get<std::string>());
    const MapLayerBody body = read_map_layer_body(Json{{"items", c["items"]}}, rules_of(cases, c), true);
    double first = -1;
    double last = -1;
    CHECK(map_items_timed(body.items, first, last) == c["timed"].get<bool>());
    if (c["timed"].get<bool>()) {
      CHECK(first == c["first"].get<double>());
      CHECK(last == c["last"].get<double>());
    }
  }
}

TEST_CASE("map layers: the demo isle's layers, as its fixtures publish them") {
  const Json pages = read_json(std::string(GRACE_FIXTURES) + "/demo/pages.json");
  const Json topics = read_json(std::string(GRACE_FIXTURES) + "/demo/topics.json");
  grace::protocol::SpacePages space;
  grace::protocol::DecodeError e;
  REQUIRE(grace::protocol::decode(pages, space, "pages", e));
  REQUIRE(space.maps.has_value());
  const grace::protocol::MapInfo& isle = space.maps->front();
  REQUIRE(isle.layers.has_value());
  CHECK(isle.now_topic == "isle.now");
  CHECK(isle.seen_command == "isle.seen");
  std::vector<std::string> drawn;
  for (const grace::protocol::MapLayer& layer : *isle.layers) {
    const MapLayerRules rules = map_layer_rules(isle, layer);
    CHECK(rules.width == 4096);
    const MapLayerBody topic = read_map_layer_body(topics[layer.topic], rules, true);
    std::vector<MapLayerBody> members;
    for (const std::string& key : topic.parts) {
      members.push_back(read_map_layer_body(topics[*layer.family + "/" + key], rules, false));
    }
    std::vector<const MapLayerBody*> named;
    for (const MapLayerBody& m : members) {
      named.push_back(&m);
    }
    for (const MapItem& item : map_layer_items(topic, named)) {
      drawn.push_back(layer.id + ":" + item.id);
    }
  }
  CHECK(drawn == std::vector<std::string>{"harbour:harbour", "walk:round-the-harbour", "walk:to-the-north",
                                          "lanterns:harbour-mouth", "lanterns:fish-steps", "lanterns:old-crane",
                                          "lanterns:north-light", "names:high-moor", "names:harbour",
                                          "names:west-shore"});
}

namespace {

// The area the triangles cover, and the polygon's own, by the shoelace.
double covered(const std::vector<MapPoint>& p, const std::vector<std::uint16_t>& t) {
  double sum = 0;
  for (std::size_t i = 0; i + 2 < t.size(); i += 3) {
    const MapPoint& a = p[t[i]];
    const MapPoint& b = p[t[i + 1]];
    const MapPoint& c = p[t[i + 2]];
    sum += std::fabs((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x)) / 2;
  }
  return sum;
}

double shoelace(const std::vector<MapPoint>& p) {
  double sum = 0;
  for (std::size_t i = 0, j = p.size() - 1; i < p.size(); j = i++) {
    sum += p[j].x * p[i].y - p[i].x * p[j].y;
  }
  return std::fabs(sum) / 2;
}

}  // namespace

TEST_CASE("map layers: an area's triangles, a comb of 256 corners and a corner mid-edge included (D317)") {
  // A comb: 63 teeth along a spine, every other corner reflex, the case that made a scan from the start slow.
  std::vector<MapPoint> comb;
  for (int k = 0; k < 63; ++k) {
    comb.push_back({10.0 + 20 * k, 100, {}});
    comb.push_back({20.0 + 20 * k, 100, {}});
    comb.push_back({20.0 + 20 * k, 10, {}});
    comb.push_back({30.0 + 20 * k, 10, {}});
  }
  comb.push_back({1300, 10, {}});
  comb.push_back({1300, 200, {}});
  comb.push_back({10, 200, {}});
  comb.push_back({10, 150, {}});
  REQUIRE(comb.size() == 256);
  REQUIRE(simple_polygon(comb));
  const std::vector<std::uint16_t> t = map_polygon_triangles(comb);
  CHECK(t.size() == 3 * (comb.size() - 2));
  CHECK(covered(comb, t) == doctest::Approx(shoelace(comb)));
  // A square with a corner in the middle of an edge: still whole, the straight corner clipped last.
  const std::vector<MapPoint> square{{0, 0, {}}, {10, 0, {}}, {20, 0, {}}, {20, 20, {}}, {0, 20, {}}};
  const std::vector<std::uint16_t> s = map_polygon_triangles(square);
  CHECK(covered(square, s) == doctest::Approx(400));
  // A body's area carries its triangles from the read on; a mark carries none.
  MapLayerRules rules;
  rules.kind = grace::protocol::MapLayerKind::areas;
  rules.width = 4096;
  rules.height = 4096;
  const MapLayerBody body = read_map_layer_body(
      Json{{"items", Json::array({{{"id", "a"}, {"points", Json::array({{0, 0}, {20, 0}, {20, 20}, {0, 20}})}}})}},
      rules, true);
  REQUIRE(body.items.size() == 1);
  CHECK(body.items[0].triangles.size() == 6);
}
