// SPDX-License-Identifier: MIT
// graph_layout.h: a graph's layout (proposal 0020 §2.4), from its body alone and the same in both views. Pure. The
// browser view's web/src/graph/layout.ts is the reference, and fixtures/graph-cases.json holds both to the same
// numbers: time along x, each distinct play time in order with its gap compressed by its square root, the axis
// STEP × √(times − 1) long and centred; round the axis each group a direction the golden angle apart in the order the
// groups first appear, a node with no group its kind's direction half a turn round, and each kind a radius of its own,
// the first declared nearest; close nodes of one group and kind parted round the axis; a node's size grows with its
// links.
// Nothing random, and nothing that moves once computed (invariant 14). It is computed when a body arrives, never on the
// present thread's frame (invariant 10).
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace grace::view {

struct GraphNodeIn {
  std::string id;
  std::string kind;
  double t = 0;  // play time in whole seconds; anything else leaves the node out
  std::string group;
  bool has_group = false;
  std::string chain;  // its chain's id (1.30, proposal 0021 §2.2): on that chain's strand, its group unused
  bool has_chain = false;
};

struct GraphLinkIn {
  std::string from;
  std::string to;
};

struct GraphPlaced {
  std::string id;
  double x = 0;
  double y = 0;
  double z = 0;
  double size = 1;
};

struct GraphLayout {
  std::vector<GraphPlaced> nodes;               // in order of time, then kind, then id
  std::vector<std::string> chains;              // the chains' ids in the order of their strands (1.30)
  std::vector<std::pair<double, double>> axis;  // each distinct play time and its x, for the axis's ticks
  double length = 0;
  double radius = 0;
};

inline constexpr double kGraphStep = 2.4;
inline constexpr double kGraphRing = 2;
inline constexpr double kGraphNear = 0.75;
inline constexpr double kGraphPart = 0.8;

// Whether an id or a group has the protocol's form: [a-z0-9._/-]{1,64}.
bool graph_id(const std::string& id);

// Whether a node's image is a picture key (1.31; grace-pictures' valid_key, D369): 1 to 64 of a-z, 0-9, '.', '_' and
// '-', not "." or "..", and not a name Windows keeps for a device (con, prn, aux, nul, com0 to com9, lpt0 to lpt9)
// before its first '.'.
bool picture_key(const std::string& key);

// The nodes a layout takes, in their given order: of a declared kind, an id of the protocol's form, a whole play time
// of 0 or more, a group of the id's form if any; the first of an id twice.
std::vector<GraphNodeIn> graph_accepted(const std::vector<std::string>& kinds, const std::vector<GraphNodeIn>& nodes);

GraphLayout layout_graph(const std::vector<std::string>& kinds, const std::vector<GraphNodeIn>& nodes,
                         const std::vector<GraphLinkIn>& links);

// Each chain's steps (1.30, proposal 0021 §2.1), in the order of `layout.chains`: the places in `layout.nodes` of the
// nodes naming it (`chain_of[i]` the chain of layout.nodes[i], empty for none; `t_of[i]` its time), in order of time,
// then id. As the browser's chainSteps.
std::vector<std::vector<std::size_t>> graph_chain_steps(const GraphLayout& layout,
                                                        const std::vector<std::string>& chain_of,
                                                        const std::vector<double>& t_of);

}  // namespace grace::view
