// A graph's layout (proposal 0020 §2.4): fixtures/graph-cases.json's bodies give the places web/src/graph/layout.ts
// gives them (its expect, filled in by web/tools/graph-cases.ts), so that both views draw the same graph.
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>

#include "grace/protocol/codec.h"
#include "grace/view/graph_layout.h"

using namespace grace::view;
using grace::protocol::Json;

namespace {

Json read_cases() {
  std::ifstream file(GRACE_GRAPH_CASES);
  REQUIRE(file.good());
  std::stringstream text;
  text << file.rdbuf();
  return Json::parse(text.str());
}

// A node of the body as the browser's parser hands it on: an id, kind, group or chain that is not a string, or a time
// that is not a number, leaves it out (the reference's typeof checks).
GraphNodeIn node_of(const Json& j) {
  GraphNodeIn n;
  n.id = j.contains("id") && j["id"].is_string() ? j["id"].get<std::string>() : std::string();
  n.kind = j.contains("kind") && j["kind"].is_string() ? j["kind"].get<std::string>() : std::string();
  n.t = j.contains("t") && j["t"].is_number() ? j["t"].get<double>() : std::numeric_limits<double>::quiet_NaN();
  if (j.contains("group")) {
    n.has_group = true;
    n.group = j["group"].is_string() ? j["group"].get<std::string>() : std::string();
  }
  if (j.contains("chain")) {
    n.has_chain = true;
    n.chain = j["chain"].is_string() ? j["chain"].get<std::string>() : std::string();
  }
  return n;
}

double rounded(double x) {
  const double r = std::round(x * 1e6) / 1e6;
  return r == 0 ? 0 : r;
}

}  // namespace

TEST_CASE("a graph's layout: every case of fixtures/graph-cases.json gives the reference's places (proposal 0020)") {
  const Json doc = read_cases();
  REQUIRE(doc["cases"].size() >= 10);
  for (const Json& c : doc["cases"]) {
    CAPTURE(c["name"].get<std::string>());
    std::vector<std::string> kinds;
    for (const Json& k : c["kinds"]) {
      kinds.push_back(k.get<std::string>());
    }
    std::vector<GraphNodeIn> nodes;
    for (const Json& n : c["nodes"]) {
      nodes.push_back(node_of(n));
    }
    std::vector<GraphLinkIn> links;
    for (const Json& l : c["links"]) {
      links.push_back(GraphLinkIn{l["from"].get<std::string>(), l["to"].get<std::string>()});
    }
    const GraphLayout got = layout_graph(kinds, nodes, links);
    const Json& want = c["expect"];
    CHECK(rounded(got.length) == doctest::Approx(want["length"].get<double>()).epsilon(1e-9));
    CHECK(rounded(got.radius) == doctest::Approx(want["radius"].get<double>()).epsilon(1e-9));
    REQUIRE(got.axis.size() == want["axis"].size());
    for (std::size_t i = 0; i < got.axis.size(); ++i) {
      CHECK(got.axis[i].first == want["axis"][i][0].get<double>());
      CHECK(std::abs(rounded(got.axis[i].second) - want["axis"][i][1].get<double>()) < 2e-6);
    }
    REQUIRE(got.nodes.size() == want["nodes"].size());
    for (std::size_t i = 0; i < got.nodes.size(); ++i) {
      const Json& w = want["nodes"][i];
      CAPTURE(got.nodes[i].id);
      CHECK(got.nodes[i].id == w[0].get<std::string>());
      CHECK(std::abs(rounded(got.nodes[i].x) - w[1].get<double>()) < 2e-6);
      CHECK(std::abs(rounded(got.nodes[i].y) - w[2].get<double>()) < 2e-6);
      CHECK(std::abs(rounded(got.nodes[i].z) - w[3].get<double>()) < 2e-6);
      CHECK(std::abs(rounded(got.nodes[i].size) - w[4].get<double>()) < 2e-6);
    }
    // The strands' order, where a case has chains (1.30).
    std::vector<std::string> chains;
    if (want.contains("chains")) {
      for (const Json& id : want["chains"]) {
        chains.push_back(id.get<std::string>());
      }
    }
    CHECK(got.chains == chains);
  }
}

TEST_CASE("a graph's layout: the same body twice gives the same places; nothing random") {
  const std::vector<std::string> kinds{"event", "person"};
  std::vector<GraphNodeIn> nodes;
  for (int i = 0; i < 50; ++i) {
    nodes.push_back(GraphNodeIn{"n" + std::to_string(i), i % 3 == 0 ? "person" : "event",
                                static_cast<double>(i * 37 % 11), "g" + std::to_string(i % 4), i % 5 != 0,
                                "c" + std::to_string(i % 3), i % 7 == 0});
  }
  const GraphLayout a = layout_graph(kinds, nodes, {});
  const GraphLayout b = layout_graph(kinds, nodes, {});
  REQUIRE(a.nodes.size() == 50);
  for (std::size_t i = 0; i < a.nodes.size(); ++i) {
    CHECK(a.nodes[i].id == b.nodes[i].id);
    CHECK(a.nodes[i].x == b.nodes[i].x);
    CHECK(a.nodes[i].y == b.nodes[i].y);
    CHECK(a.nodes[i].z == b.nodes[i].z);
  }
}

TEST_CASE("each chain's steps (1.30): in the strands' order, each by time, then id; a node of no chain in none") {
  const std::vector<GraphNodeIn> nodes{{"b2", "event", 50, "", false, "c.b", true},
                                       {"a1", "person", 10, "", false, "c.a", true},
                                       {"a3", "event", 30, "", false, "c.a", true},
                                       {"a2", "place", 30, "", false, "c.a", true},
                                       {"b1", "person", 20, "", false, "c.b", true},
                                       {"loose", "event", 25, "", false, "", false}};
  const GraphLayout l = layout_graph({"event", "person", "place"}, nodes, {});
  CHECK(l.chains == std::vector<std::string>{"c.a", "c.b"});
  std::vector<std::string> chain_of;
  std::vector<double> t_of;
  for (const GraphPlaced& p : l.nodes) {
    const auto n = std::find_if(nodes.begin(), nodes.end(), [&](const GraphNodeIn& x) { return x.id == p.id; });
    chain_of.push_back(n->chain);
    t_of.push_back(n->t);
  }
  const auto steps = graph_chain_steps(l, chain_of, t_of);
  REQUIRE(steps.size() == 2);
  std::vector<std::string> a;
  for (const std::size_t i : steps[0]) {
    a.push_back(l.nodes[i].id);
  }
  std::vector<std::string> b;
  for (const std::size_t i : steps[1]) {
    b.push_back(l.nodes[i].id);
  }
  CHECK(a == std::vector<std::string>{"a1", "a2", "a3"});
  CHECK(b == std::vector<std::string>{"b1", "b2"});
}
