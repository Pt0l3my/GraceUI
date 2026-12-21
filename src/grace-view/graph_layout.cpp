// SPDX-License-Identifier: MIT
// A graph's layout (proposal 0020 §2.4): see graph_layout.h. Every step follows web/src/graph/layout.ts, in the same
// order and with the same operations, so that the two agree to the last digits fixtures/graph-cases.json keeps.
#include "grace/view/graph_layout.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <set>
#include <unordered_map>

namespace grace::view {

namespace {

constexpr double kMaxSafe = 9007199254740991.0;  // JavaScript's Number.MAX_SAFE_INTEGER, as the reference's bound

double golden() { return std::numbers::pi * (3 - std::sqrt(5.0)); }

}  // namespace

bool graph_id(const std::string& id) {
  if (id.empty() || id.size() > 64) {
    return false;
  }
  return std::all_of(id.begin(), id.end(), [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '/' || c == '-';
  });
}

bool picture_key(const std::string& key) {
  if (key.empty() || key.size() > 64 || key == "." || key == ".." || !std::all_of(key.begin(), key.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
      })) {
    return false;
  }
  const std::string stem = key.substr(0, key.find('.'));
  if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul") {
    return false;
  }
  return !(stem.size() == 4 && (stem.compare(0, 3, "com") == 0 || stem.compare(0, 3, "lpt") == 0) && stem[3] >= '0' &&
           stem[3] <= '9');
}

std::vector<GraphNodeIn> graph_accepted(const std::vector<std::string>& kinds, const std::vector<GraphNodeIn>& nodes) {
  const std::set<std::string> declared(kinds.begin(), kinds.end());
  std::set<std::string> seen;
  std::vector<GraphNodeIn> out;
  for (const GraphNodeIn& n : nodes) {
    const bool whole = std::isfinite(n.t) && n.t == std::floor(n.t) && n.t >= 0 && n.t <= kMaxSafe;
    if (!graph_id(n.id) || declared.count(n.kind) == 0 || !whole || (n.has_group && !graph_id(n.group)) ||
        (n.has_chain && !graph_id(n.chain)) || seen.count(n.id) != 0) {
      continue;
    }
    seen.insert(n.id);
    out.push_back(n);
  }
  return out;
}

GraphLayout layout_graph(const std::vector<std::string>& kinds, const std::vector<GraphNodeIn>& nodes,
                         const std::vector<GraphLinkIn>& links) {
  std::unordered_map<std::string, std::size_t> kind_of;
  for (std::size_t i = 0; i < kinds.size(); ++i) {
    kind_of.emplace(kinds[i], i);  // the first of a kind twice
  }
  std::vector<GraphNodeIn> sorted = graph_accepted(kinds, nodes);
  std::stable_sort(sorted.begin(), sorted.end(), [&](const GraphNodeIn& a, const GraphNodeIn& b) {
    if (a.t != b.t) {
      return a.t < b.t;
    }
    const std::size_t ka = kind_of.at(a.kind);
    const std::size_t kb = kind_of.at(b.kind);
    if (ka != kb) {
      return ka < kb;
    }
    return a.id < b.id;
  });
  GraphLayout out;
  if (sorted.empty()) {
    return out;
  }
  // Time along x.
  std::vector<double> times;
  for (const GraphNodeIn& n : sorted) {
    if (times.empty() || times.back() != n.t) {
      times.push_back(n.t);
    }
  }
  std::vector<double> along{0};
  for (std::size_t i = 1; i < times.size(); ++i) {
    along.push_back(along[i - 1] + std::sqrt(times[i] - times[i - 1]));
  }
  const double total = along.back();
  const double length = kGraphStep * std::sqrt(static_cast<double>(times.size() - 1));
  std::map<double, double> x_of;
  for (std::size_t i = 0; i < times.size(); ++i) {
    const double x = total > 0 ? (along[i] / total) * length - length / 2 : 0;
    x_of.emplace(times[i], x);
    out.axis.emplace_back(times[i], x);
  }
  // Each group's direction, in the order the groups first appear.
  std::unordered_map<std::string, std::size_t> group_of;
  for (const GraphNodeIn& n : sorted) {
    if (n.has_group && group_of.count(n.group) == 0) {
      group_of.emplace(n.group, group_of.size());
    }
  }
  // Each chain's strand, in the order the chains first appear (1.30).
  std::unordered_map<std::string, std::size_t> chain_of;
  for (const GraphNodeIn& n : sorted) {
    if (n.has_chain && chain_of.count(n.chain) == 0) {
      chain_of.emplace(n.chain, chain_of.size());
      out.chains.push_back(n.chain);
    }
  }
  // Each node's links, at both ends; a link to a node left out, or to itself, counts for neither.
  std::set<std::string> ids;
  for (const GraphNodeIn& n : sorted) {
    ids.insert(n.id);
  }
  std::unordered_map<std::string, int> degree;
  for (const GraphLinkIn& l : links) {
    if (l.from != l.to && ids.count(l.from) != 0 && ids.count(l.to) != 0) {
      ++degree[l.from];
      ++degree[l.to];
    }
  }
  // Place each, parting the close ones of one cell (group and kind, or chain).
  struct Run {
    double start = 0;
    int count = 0;
  };
  std::unordered_map<std::string, Run> runs;
  const double turn = golden();
  for (const GraphNodeIn& n : sorted) {
    const std::size_t k = kind_of.at(n.kind);
    const double c = n.has_chain ? static_cast<double>(chain_of.at(n.chain)) : -1;
    const double r = c >= 0 ? kGraphRing * std::sqrt(c + 1) : kGraphRing * static_cast<double>(k + 1);
    out.radius = std::max(out.radius, r);
    const double x = x_of.at(n.t);
    const double theta = c >= 0          ? c * turn
                         : n.has_group ? static_cast<double>(group_of.at(n.group)) * turn
                                       : static_cast<double>(k) * turn + std::numbers::pi;
    const std::string cell = c >= 0 ? std::string(1, '\1') + n.chain
                                    : (n.has_group ? n.group : std::string()) + std::string(1, '\0') + n.kind;
    int count = 0;
    const auto run = runs.find(cell);
    if (run != runs.end() && x - run->second.start < kGraphNear) {
      count = run->second.count + 1;
      run->second.count = count;
    } else {
      runs[cell] = Run{x, 0};
    }
    const double side = count == 0 ? 0 : count % 2 == 1 ? (count + 1) / 2 : -(count / 2);
    const double angle = theta + (side * kGraphPart) / r;
    const auto d = degree.find(n.id);
    const double links_of = d == degree.end() ? 0 : d->second;
    out.nodes.push_back(GraphPlaced{n.id, x, r * std::cos(angle), r * std::sin(angle),
                                    1 + 0.15 * std::min(std::log2(1 + links_of), 4.0)});
  }
  out.length = length;
  return out;
}

std::vector<std::vector<std::size_t>> graph_chain_steps(const GraphLayout& layout,
                                                        const std::vector<std::string>& chain_of,
                                                        const std::vector<double>& t_of) {
  std::unordered_map<std::string, std::size_t> at;
  for (std::size_t c = 0; c < layout.chains.size(); ++c) {
    at.emplace(layout.chains[c], c);
  }
  std::vector<std::vector<std::size_t>> out(layout.chains.size());
  for (std::size_t i = 0; i < layout.nodes.size() && i < chain_of.size() && i < t_of.size(); ++i) {
    const auto c = chain_of[i].empty() ? at.end() : at.find(chain_of[i]);
    if (c != at.end()) {
      out[c->second].push_back(i);
    }
  }
  for (std::vector<std::size_t>& steps : out) {
    std::stable_sort(steps.begin(), steps.end(), [&](std::size_t a, std::size_t b) {
      if (t_of[a] != t_of[b]) {
        return t_of[a] < t_of[b];
      }
      return layout.nodes[a].id < layout.nodes[b].id;
    });
  }
  return out;
}

}  // namespace grace::view
