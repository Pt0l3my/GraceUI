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
inline constexpr std::size_t kGraphMaxChains = 256;  // a body's chains, across its parts (1.30)
inline constexpr std::size_t kGraphTitleMax = 80;    // a chain's title, characters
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
  std::string chain;   // its chain's id, one the bodies hold (1.30), or empty
  bool has_chain = false;
  std::string detail;  // a member of the graph's detail family, or empty
  std::string tip;
  std::string image;   // a picture key of its space's (1.31), or empty: its face, where the picture is there
};

// A chain (1.30, proposal 0021 §2.1): its steps are the nodes naming it, in order of time, then id.
struct GraphChain {
  std::string id;
  std::string title;
  std::string kind;    // one of the graph's kinds: its tone, icon and legend entry
  std::string detail;  // a member of the graph's detail family, or empty
};

struct GraphLink {
  std::string from;
  std::string to;
  std::string kind;
};

struct GraphBody {
  std::vector<GraphNode> nodes;
  std::vector<GraphLink> links;
  std::vector<GraphChain> chains;  // as declared, the first of an id; a chain no node names has no strand or row
};

// A body's nodes and links, those whole and within the limits, as the browser's readGraphBody: a node of a kind not
// declared, of a bad id, label or time is left out, and so is a link to a node not kept, a link to itself or of a kind
// not declared; a detail only where the graph has a detail family, and only of an id's form. Nothing is guessed at
// (invariant 2).
//
// `parts` are the bodies of the members the topic's body names as its parts (D364), in their order (one not yet
// published, null): their nodes and links come first, then the topic's own, an id seen before left out and the limits
// counted across them all; a link may join nodes of two bodies. As the browser's readGraphBody with its parts.
//
// Chains (1.30): at most 256 across the bodies, each `{id, title, kind, detail?}` whole (an id's form, a title of one
// line of 1 to 80 characters, a declared kind, a detail only where the graph has a detail family), the first of an id.
// A node's `chain` that is not a string leaves the node out, as a bad group does; one of an id's form that no chain
// holds is let go, the node kept.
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
// With the places of the things it shows, it is the nearest that holds them all, their middle in the frame's (D509): a
// graph of a few things, all to one side of the axis, would stand at the frame's edge otherwise. Without any, the
// extent's own. As the browser's graphHome.
GraphOrbit graph_home(GraphExtent extent, float aspect, std::span<const m4::Vec3> points = {}) noexcept;
// An orbit kept near the graph: the target within reach, the distance bounded, the yaw within a turn, the pitch short
// of straight above or below.
GraphOrbit graph_clamp(const GraphOrbit& o, GraphExtent extent) noexcept;
// Turned by a drag of dx, dy pixels: a full width of drag a half turn.
GraphOrbit graph_turned(const GraphOrbit& o, float dx, float dy, float width) noexcept;
// Panned by dx, dy pixels in the plane facing the eye, the point under the pointer staying under it.
GraphOrbit graph_panned(const GraphOrbit& o, float dx, float dy, float height) noexcept;
// Zoomed by a factor, above 1 nearer.
GraphOrbit graph_zoomed(const GraphOrbit& o, float factor) noexcept;
// The view that frames some points (a chain's steps, proposal 0021 §2.5): its yaw and pitch kept, its target their
// middle, its distance the one that holds them all with a body's margin, at least 3. As the browser's graphFit.
GraphOrbit graph_fit(const GraphOrbit& o, std::span<const m4::Vec3> points, float aspect) noexcept;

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

// What the menu draws of a graph within its share of a page's vertices (6,000 of D76's 13,107 a submission, the rest
// the page's own, as a map's layers keep to theirs, D312), in order of the nodes' claim (the focus, its neighbours,
// then the nearest). A node of the rest whose middle falls in a cell of `cell` pixels where a nearer drawn node's middle
// falls, and which is no larger than the cell, is drawn as that node: it would cover the same few pixels, and its links
// go there (D367). Every node drawn is a dot at least (one sprite), within three fifths of the nodes' share, the cells
// made twice as large, three times at most, while more would be needed; what the share leaves makes the nearest whole
// (its body, light, rim, glow, shadow and icon), then lit discs. The links between two drawn nodes, each pair once: the
// focus's, then each thread as one line through its drawn nodes in order (four vertices a point, thinned while it
// would overrun), then the nearest; each its core first, then their glow while the share allows. Nothing is torn: what
// is drawn is drawn whole, coarser before it is left out, so that a journey of thousands of moments is drawn to its
// end.
inline constexpr std::uint32_t kGraphVertices = 6000;
// The pictures a graph wears as faces in game: one batch's cells, its newest first (G47, proposal 0021 §3.5, D371).
inline constexpr std::size_t kGraphPictures = 210;
inline constexpr std::uint32_t kGraphWholeNode = 32;  // eight sprites of four vertices
inline constexpr std::uint32_t kGraphDiscNode = 8;
inline constexpr std::uint32_t kGraphDotNode = 4;
inline constexpr std::uint32_t kGraphGlowLink = 16;   // two strips of two points, four vertices a point
inline constexpr std::uint32_t kGraphCoreLink = 8;
inline constexpr std::uint32_t kGraphThreadPoint = 4;  // a thread's point, its core; its glow as much again
// What a node costs drawn from the atlas's sprites, in either look; and drawn as shapes, where the bake had no room for
// the sprites (D313): a far dot a plain square, any other a circle in a ring at their finest, without its icon (D376).
struct GraphCosts {
  std::uint32_t whole = kGraphWholeNode;
  std::uint32_t disc = kGraphDiscNode;
};
inline constexpr GraphCosts kGraphShapeCosts{304, 304};  // a circle's 96 and a ring's 208 at the most
inline constexpr std::size_t kGraphNoNode = static_cast<std::size_t>(-1);
enum class GraphLook : std::uint8_t { none, dot, disc, whole };
struct GraphLinkAt {
  std::size_t a = 0;
  std::size_t b = 0;
  bool thread = false;
};
struct GraphPlan {
  std::vector<GraphLook> node;
  std::vector<std::size_t> as;     // the drawn node each node is drawn as: itself, a nearer one, or kGraphNoNode
  std::vector<std::uint8_t> link;  // 0: not drawn (or drawn in a thread); 1: its core; 2: its core and its glow, between
                                   // its ends' `as`
  std::vector<std::size_t> thread;        // the threads' drawn nodes in order, one line, runs one after another
  std::vector<std::uint8_t> thread_lift;  // 1 where a run starts
  bool thread_glow = false;
  std::vector<std::size_t> order;  // the drawn nodes, the farthest first
  std::uint32_t vertices = 0;
  float cell = 0;                  // the cell's side the nodes were merged at, in pixels
};
void graph_plan(const std::vector<GraphOnScreen>& at, const std::vector<bool>& shown,
                const std::vector<GraphLinkAt>& links, int focus, std::uint32_t budget, GraphPlan& out,
                float cell = 0, GraphCosts costs = {});

// The labels a graph draws at the most, and what a page leaves them (D376): what the longest that many may cost beyond
// it (four vertices a character, a plate's 24) comes off the graph's share, a third of it kept.
inline constexpr std::size_t kGraphLabels = 14;
inline constexpr std::uint32_t kGraphLabelVertices = 1200;
std::uint32_t graph_share(std::vector<std::uint32_t>& characters) noexcept;  // each shown node's label's; reordered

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
