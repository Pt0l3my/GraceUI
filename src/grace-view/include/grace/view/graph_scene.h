// SPDX-License-Identifier: MIT
// graph_scene.h: a graph in game (D362), pure: its body as the menu reads it, its camera and where each node falls on
// the frame. Each part is the twin of the browser view's (web/src/graph/body.ts, orbit.ts and overlay.ts), so that both
// views read the same nodes, open on the same view and place a node at the same pixel: the world is the layout's, x
// along time, y up, z across; the camera orbits a target, its yaw round the vertical and its pitch above the level, and
// moves only when the player drags, scrolls or presses (invariant 14).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "grace/protocol/messages.h"
#include "grace/view/display.h"
#include "grace/view/graph_layout.h"
#include "grace/view/mat4.h"

namespace grace::view {

inline constexpr std::size_t kGraphMaxNodes = 4096;
inline constexpr std::size_t kGraphMaxLinks = 16384;
inline constexpr std::size_t kGraphLabelMax = 64;   // characters
inline constexpr std::size_t kGraphTipMax = 160;
inline constexpr std::size_t kGraphMaxParts = 64;   // the members a body's parts name (D364)
inline constexpr float kGraphNodeRadius = 0.3f;     // a node's body at size 1, in the world's units
inline constexpr float kGraphFovY = 0.698131701f;   // 40°, as the browser's
inline constexpr float kGraphPitchLimit = 1.396263402f;  // 80°: up stays up

// A node as the menu draws it: what the space sent, whole.
struct GraphNode {
  std::string id;
  std::string kind;
  std::string label;
  double t = 0;
  std::string group;
  bool has_group = false;
  std::string detail;  // a member of the graph's detail family, or empty
  std::string tip;
};

struct GraphLink {
  std::string from;
  std::string to;
  std::string kind;
};

struct GraphBody {
  std::vector<GraphNode> nodes;
  std::vector<GraphLink> links;
};

// A body's nodes and links, those whole and within the limits, as the browser's readGraphBody: a node of a kind not
// declared, of a bad id, label or time is left out, and so is a link to a node not kept, a link to itself or of a kind
// not declared; a detail only where the graph has a detail family, and only of an id's form. Nothing is guessed at
// (invariant 2).
//
// `parts` are the bodies of the members the topic's body names as its parts (D364), in their order (one not yet
// published, null): their nodes and links come first, then the topic's own, an id seen before left out and the limits
// counted across them all; a link may join nodes of two bodies. As the browser's readGraphBody with its parts.
GraphBody read_graph_body(const protocol::GraphInfo& info, const protocol::Json& body,
                          std::span<const protocol::Json* const> parts = {});

// The graph's family of parts (D364): its `family`, an id's form and not its detail family; else none.
const std::string* graph_family(const protocol::GraphInfo& info);

// The keys a graph's topic body names as its parts (D364), in its order: each of 1 to 32 of a-z, 0-9, '.', '_' and
// '-', once, at most 64; none for a graph without a family. `out` is cleared and refilled, views into `body`, so that a
// frame's check of the parts allocates nothing once it has grown (invariant 10). As the browser's graphParts.
void graph_part_keys(const protocol::GraphInfo& info, const protocol::Json& body, std::vector<std::string_view>& out);

// The camera.
struct GraphOrbit {
  m4::Vec3 target{};
  float distance = 5;
  float yaw = 0;    // radians round the vertical; 0 looks along −z, across the time axis
  float pitch = 0;  // radians above the level
  bool operator==(const GraphOrbit&) const = default;
};

struct GraphExtent {
  float length = 0;  // the time axis's length
  float radius = 0;  // the outermost kind's radius
};

// The view that shows the whole graph, a little from the side and above, for a frame of `aspect` (width over height).
GraphOrbit graph_home(GraphExtent extent, float aspect) noexcept;
// An orbit kept near the graph: the target within reach, the distance bounded, the yaw within a turn, the pitch short
// of straight above or below.
GraphOrbit graph_clamp(const GraphOrbit& o, GraphExtent extent) noexcept;
// Turned by a drag of dx, dy pixels: a full width of drag a half turn.
GraphOrbit graph_turned(const GraphOrbit& o, float dx, float dy, float width) noexcept;
// Panned by dx, dy pixels in the plane facing the eye, the point under the pointer staying under it.
GraphOrbit graph_panned(const GraphOrbit& o, float dx, float dy, float height) noexcept;
// Zoomed by a factor, above 1 nearer.
GraphOrbit graph_zoomed(const GraphOrbit& o, float factor) noexcept;

// The camera's projection onto a frame.
struct GraphProjection {
  m4::Mat4 vp{};
  Rect frame{};
  float focal = 1;  // pixels a world unit spans at a distance of 1 along the view
  m4::Vec3 eye{};
  struct Point {
    float x = 0;
    float y = 0;
    float depth = 0;  // the eye's distance along its view: larger is farther
    bool front = false;
  };
  Point project(float x, float y, float z) const noexcept;
};
GraphProjection graph_projection(const GraphOrbit& o, GraphExtent extent, Rect frame) noexcept;

// Where each node falls on the frame, as the browser's onScreen: its middle, its depth and its body's radius in pixels.
struct GraphOnScreen {
  float x = 0;
  float y = 0;
  float depth = 0;
  float r = 0;
  bool front = false;
};
void graph_on_screen(const GraphProjection& p, const GraphLayout& layout, std::vector<GraphOnScreen>& out);

// The shown node under a point, the nearest the eye where bodies overlap, a target of `reach` pixels at least; −1 for
// none. As the browser's pick.
int graph_pick(const std::vector<GraphOnScreen>& at, const std::vector<bool>& shown, float x, float y, float reach);

// What the menu draws of a graph within its share of a page's vertices (D76's 13,107 a submission, as a map's layers
// keep to theirs, D312): the nodes in order of their claim (the focus, its neighbours, then the nearest), each whole
// (its body, light, rim, glow, shadow and icon) while the share allows, then as a lit disc, then not at all; the links
// between two drawn nodes likewise, the focus's and the threads first, with their glow or as a core alone. Nothing is
// torn: what is drawn is drawn whole, coarser before it is left out.
inline constexpr std::uint32_t kGraphVertices = 9000;
inline constexpr std::uint32_t kGraphWholeNode = 32;  // eight sprites of four vertices
inline constexpr std::uint32_t kGraphDiscNode = 8;
inline constexpr std::uint32_t kGraphGlowLink = 16;   // two strips of two points, four vertices a point
inline constexpr std::uint32_t kGraphCoreLink = 8;
struct GraphLinkAt {
  std::size_t a = 0;
  std::size_t b = 0;
  bool thread = false;
};
struct GraphPlan {
  std::vector<std::uint8_t> node;  // 0: not drawn; 1: a lit disc; 2: whole
  std::vector<std::uint8_t> link;  // 0: not drawn; 1: its core; 2: its core and its glow
  std::vector<std::size_t> order;  // the drawn nodes, the farthest first
  std::uint32_t vertices = 0;
};
void graph_plan(const std::vector<GraphOnScreen>& at, const std::vector<bool>& shown,
                const std::vector<GraphLinkAt>& links, int focus, std::uint32_t budget, GraphPlan& out);

// The labels to draw, as the browser's placeLabels: the wanted ones first, in their order, then the nearest shown
// nodes, up to `max`; each on a plate below its body, left out where it would overlap one placed or a rectangle
// `taken`, or fall off the frame.
struct GraphLabel {
  std::size_t node = 0;
  Rect plate{};
};
void graph_place_labels(const std::vector<GraphOnScreen>& at, const std::vector<bool>& shown,
                        const std::vector<float>& widths, const std::vector<int>& wanted, std::size_t max, Rect frame,
                        float plate_h, float gap, const std::vector<Rect>& taken, std::vector<GraphLabel>& out);

// The time axis's ticks: round play times a step apart, at most `max`, each at its place along the axis, as the
// browser's axisTicks.
struct GraphTick {
  double t = 0;
  double x = 0;
};
std::vector<GraphTick> graph_axis_ticks(const std::vector<std::pair<double, double>>& axis, std::size_t max = 8);

}  // namespace grace::view
