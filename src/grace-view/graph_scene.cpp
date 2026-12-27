// SPDX-License-Identifier: MIT
// graph_scene.cpp: a graph in game (D362): its body read as the browser reads it, its camera and its projection, each
// the browser's twin (web/src/graph/body.ts, orbit.ts, overlay.ts). Pure.
#include "grace/view/graph_scene.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <unordered_map>
#include <unordered_set>

namespace grace::view {
namespace {

constexpr float kPi = 3.14159265358979f;
constexpr float kHomeYaw = -0.32f;
constexpr float kHomePitch = 0.3f;
constexpr float kHomeFill = 0.84f;   // the share of the frame the things fill, the rest for their labels
constexpr float kHomeMargin = 0.7f;  // round each thing, in the world's units: its body and its light
constexpr float kHomeNearest = 12;   // so that one thing alone keeps its size, with its floor about it

// One line of words of at most `max` characters (code points), or false: as the browser's words().
bool one_line(const protocol::Json& v, std::size_t max, std::string& out) {
  if (!v.is_string()) {
    return false;
  }
  const std::string& s = v.get_ref<const std::string&>();
  if (s.empty() || s.find_first_of("\r\n") != std::string::npos) {
    return false;
  }
  std::size_t points = 0;
  for (const unsigned char c : s) {
    points += (c & 0xC0) != 0x80 ? 1 : 0;
  }
  if (points > max) {
    return false;
  }
  out = s;
  return true;
}

const protocol::Json* member(const protocol::Json& o, const char* name) {
  const auto at = o.find(name);
  return at == o.end() ? nullptr : &*at;
}

// A thing at a across, b up and c towards the eye is within the frame when |a − A| + margin ≤ tan × (E − c), the eye at A
// across, B up and E out: so A and B are each the middle of the two sides' bounds, and E the least that parts them.
GraphOrbit graph_holding(std::span<const m4::Vec3> points, float tan_x, float tan_y) noexcept {
  const float sy = std::sin(kHomeYaw);
  const float cy = std::cos(kHomeYaw);
  const float sp = std::sin(kHomePitch);
  const float cp = std::cos(kHomePitch);
  const m4::Vec3 right{cy, 0, -sy};
  const m4::Vec3 up{-sp * sy, cp, -sp * cy};
  const m4::Vec3 out{cp * sy, sp, cp * cy};
  const auto dot = [](const m4::Vec3& p, const m4::Vec3& q) { return p[0] * q[0] + p[1] * q[1] + p[2] * q[2]; };
  struct Bounds {
    float lo = std::numeric_limits<float>::infinity();
    float hi = -std::numeric_limits<float>::infinity();
    void hold(float from, float to) noexcept {
      lo = std::min(lo, from);
      hi = std::max(hi, to);
    }
    [[nodiscard]] float middle() const noexcept { return (lo + hi) / 2; }
  };
  Bounds x;
  Bounds y;
  Bounds z;
  for (const m4::Vec3& p : points) {
    const float a = dot(p, right);
    const float b = dot(p, up);
    const float c = dot(p, out);
    x.hold(a - tan_x * c, a + tan_x * c);
    y.hold(b - tan_y * c, b + tan_y * c);
    z.hold(c, c);
  }
  const float eye = std::max((x.hi - x.lo + 2 * kHomeMargin) / (2 * tan_x), (y.hi - y.lo + 2 * kHomeMargin) / (2 * tan_y));
  const float a = x.middle();
  const float b = y.middle();
  const float c = z.middle();
  GraphOrbit o{{}, std::max(eye - c, kHomeNearest), kHomeYaw, kHomePitch};
  for (std::size_t k = 0; k < 3; ++k) {
    o.target[k] = a * right[k] + b * up[k] + c * out[k];
  }
  return o;
}

}  // namespace

const std::string* graph_family(const protocol::GraphInfo& info) {
  if (!info.family || !graph_id(*info.family) || (info.detail_family && *info.detail_family == *info.family)) {
    return nullptr;
  }
  return &*info.family;
}

void graph_part_keys(const protocol::GraphInfo& info, const protocol::Json& body, std::vector<std::string_view>& out) {
  out.clear();
  const protocol::Json* parts = body.is_object() ? member(body, "parts") : nullptr;
  if (graph_family(info) == nullptr || parts == nullptr || !parts->is_array()) {
    return;
  }
  for (const protocol::Json& key : *parts) {
    if (out.size() == kGraphMaxParts) {
      break;
    }
    if (!key.is_string()) {
      continue;
    }
    const std::string& k = key.get_ref<const std::string&>();
    const bool form = !k.empty() && k.size() <= 32 && std::all_of(k.begin(), k.end(), [](char ch) {
      return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '.' || ch == '_' || ch == '-';
    });
    if (form && std::find(out.begin(), out.end(), std::string_view(k)) == out.end()) {
      out.emplace_back(k);
    }
  }
}

GraphBody read_graph_body(const protocol::GraphInfo& info, const protocol::Json& body,
                          std::span<const protocol::Json* const> parts) {
  GraphBody out;
  if (!body.is_object()) {
    return out;
  }
  // The parts' bodies in their order, then the topic's own (D364).
  std::vector<const protocol::Json*> bodies;
  for (const protocol::Json* part : parts) {
    if (part != nullptr && part->is_object()) {
      bodies.push_back(part);
    }
  }
  bodies.push_back(&body);
  const auto each = [&](const char* name, std::size_t most, const auto& take) {
    std::size_t seen = 0;
    for (const protocol::Json* b : bodies) {
      const protocol::Json* list = member(*b, name);
      if (list == nullptr || !list->is_array()) {
        continue;
      }
      for (const protocol::Json& v : *list) {
        if (seen == most) {
          return;  // the limits counted across them all
        }
        ++seen;
        take(v);
      }
    }
  };
  // The chains, before the nodes that name them (1.30).
  std::unordered_set<std::string> declared_kinds;
  for (const protocol::GraphKind& k : info.kinds) {
    declared_kinds.insert(k.id);
  }
  std::unordered_set<std::string> chain_ids;
  each("chains", kGraphMaxChains, [&](const protocol::Json& v) {
    if (!v.is_object()) {
      return;
    }
    GraphChain chain;
    const protocol::Json* id = member(v, "id");
    const protocol::Json* title = member(v, "title");
    const protocol::Json* kind = member(v, "kind");
    if (id == nullptr || !id->is_string() || !graph_id(id->get<std::string>()) || title == nullptr ||
        !one_line(*title, kGraphTitleMax, chain.title) || kind == nullptr || !kind->is_string() ||
        declared_kinds.count(kind->get<std::string>()) == 0 || chain_ids.count(id->get<std::string>()) != 0) {
      return;
    }
    chain.id = id->get<std::string>();
    chain.kind = kind->get<std::string>();
    if (const protocol::Json* detail = member(v, "detail");
        info.detail_family && detail != nullptr && detail->is_string() && graph_id(detail->get<std::string>())) {
      chain.detail = detail->get<std::string>();
    }
    chain_ids.insert(chain.id);
    out.chains.push_back(std::move(chain));
  });
  std::vector<GraphNode> raw;
  std::vector<GraphNodeIn> in;
  each("nodes", kGraphMaxNodes, [&](const protocol::Json& v) {
    if (!v.is_object()) {
      return;
    }
    GraphNode node;
    const protocol::Json* id = member(v, "id");
    const protocol::Json* kind = member(v, "kind");
    const protocol::Json* t = member(v, "t");
    const protocol::Json* label = member(v, "label");
    if (label == nullptr || !one_line(*label, kGraphLabelMax, node.label) || id == nullptr || !id->is_string() ||
        kind == nullptr || !kind->is_string() || t == nullptr || !t->is_number()) {
      return;
    }
    node.id = id->get<std::string>();
    node.kind = kind->get<std::string>();
    node.t = t->get<double>();
    if (const protocol::Json* group = member(v, "group"); group != nullptr) {
      if (!group->is_string()) {
        return;
      }
      node.group = group->get<std::string>();
      node.has_group = true;
    }
    if (const protocol::Json* chain = member(v, "chain"); chain != nullptr) {
      if (!chain->is_string()) {
        return;
      }
      node.chain = chain->get<std::string>();
      node.has_chain = true;
    }
    if (const protocol::Json* detail = member(v, "detail");
        info.detail_family && detail != nullptr && detail->is_string() && graph_id(detail->get<std::string>())) {
      node.detail = detail->get<std::string>();
    }
    if (const protocol::Json* tip = member(v, "tip"); tip != nullptr) {
      one_line(*tip, kGraphTipMax, node.tip);
    }
    if (const protocol::Json* image = member(v, "image");
        image != nullptr && image->is_string() && picture_key(image->get<std::string>())) {
      node.image = image->get<std::string>();  // a key that is not one is let go: the node keeps its body
    }
    in.push_back(GraphNodeIn{node.id, node.kind, node.t, node.group, node.has_group, node.chain, node.has_chain});
    raw.push_back(std::move(node));
  });
  // The same nodes the layout takes (graph_accepted), each the first of its id.
  std::vector<std::string> kinds;
  for (const protocol::GraphKind& k : info.kinds) {
    kinds.push_back(k.id);
  }
  std::unordered_map<std::string, std::size_t> first;
  for (std::size_t i = 0; i < raw.size(); ++i) {
    first.emplace(raw[i].id, i);
  }
  std::unordered_set<std::string> kept;
  for (const GraphNodeIn& a : graph_accepted(kinds, in)) {
    out.nodes.push_back(raw[first.at(a.id)]);
    if (out.nodes.back().has_chain && chain_ids.count(out.nodes.back().chain) == 0) {
      out.nodes.back().chain.clear();  // a chain no body holds: the node kept, on no strand
      out.nodes.back().has_chain = false;
    }
    kept.insert(a.id);
  }
  std::unordered_set<std::string> link_kinds;
  for (const protocol::GraphLinkKind& l : info.links) {
    link_kinds.insert(l.id);
  }
  each("links", kGraphMaxLinks, [&](const protocol::Json& v) {
    if (!v.is_object()) {
      return;
    }
    const protocol::Json* from = member(v, "from");
    const protocol::Json* to = member(v, "to");
    const protocol::Json* kind = member(v, "kind");
    if (from == nullptr || !from->is_string() || to == nullptr || !to->is_string() || kind == nullptr ||
        !kind->is_string()) {
      return;
    }
    GraphLink link{from->get<std::string>(), to->get<std::string>(), kind->get<std::string>()};
    if (kept.count(link.from) != 0 && kept.count(link.to) != 0 && link.from != link.to &&
        link_kinds.count(link.kind) != 0) {
      out.links.push_back(std::move(link));
    }
  });
  return out;
}

GraphOrbit graph_home(GraphExtent extent, float aspect, std::span<const m4::Vec3> points) noexcept {
  const float half_x = extent.length / 2 + extent.radius * 0.6f + 0.8f;
  const float half_y = extent.radius + 1.2f;
  const float tan_y = std::tan(kGraphFovY / 2);
  const float tan_x = tan_y * std::max(aspect, 0.2f);
  if (!points.empty()) {
    return graph_holding(points, tan_x * kHomeFill, tan_y * kHomeFill);
  }
  const float distance = std::max({half_x / tan_x, half_y / tan_y, 5.0f}) + extent.radius * 0.6f;
  // A little below the axis, so that the floor beneath it shows too.
  return GraphOrbit{{0, -extent.radius * 0.3f, 0}, distance, kHomeYaw, kHomePitch};
}

GraphOrbit graph_clamp(const GraphOrbit& o, GraphExtent extent) noexcept {
  const float reach = extent.length / 2 + extent.radius * 4 + 10;
  GraphOrbit out;
  out.target = {std::clamp(o.target[0], -reach, reach), std::clamp(o.target[1], -reach / 2, reach / 2),
                std::clamp(o.target[2], -reach, reach)};
  out.distance = std::clamp(o.distance, 1.5f, reach * 6 + 40);
  const float turn = 2 * kPi;
  out.yaw = std::fmod(std::fmod(o.yaw, turn) + 3 * kPi, turn) - kPi;
  out.pitch = std::clamp(o.pitch, -kGraphPitchLimit, kGraphPitchLimit);
  return out;
}

GraphOrbit graph_turned(const GraphOrbit& o, float dx, float dy, float width) noexcept {
  const float k = kPi / std::max(width, 1.0f);
  GraphOrbit out = o;
  out.yaw = o.yaw - dx * k;
  out.pitch = o.pitch + dy * k;
  return out;
}

GraphOrbit graph_panned(const GraphOrbit& o, float dx, float dy, float height) noexcept {
  const float per_pixel = (2 * o.distance * std::tan(kGraphFovY / 2)) / std::max(height, 1.0f);
  const m4::Vec3 right{std::cos(o.yaw), 0, -std::sin(o.yaw)};
  const m4::Vec3 up{-std::sin(o.pitch) * std::sin(o.yaw), std::cos(o.pitch), -std::sin(o.pitch) * std::cos(o.yaw)};
  const m4::Vec3& t = o.target;
  GraphOrbit out = o;
  out.target = {t[0] - (right[0] * dx - up[0] * dy) * per_pixel, t[1] + up[1] * dy * per_pixel,
                t[2] - (right[2] * dx - up[2] * dy) * per_pixel};
  return out;
}

GraphOrbit graph_fit(const GraphOrbit& o, std::span<const m4::Vec3> points, float aspect) noexcept {
  if (points.empty()) {
    return o;
  }
  m4::Vec3 lo{points[0]};
  m4::Vec3 hi{points[0]};
  for (const m4::Vec3& p : points) {
    for (std::size_t k = 0; k < 3; ++k) {
      lo[k] = std::min(lo[k], p[k]);
      hi[k] = std::max(hi[k], p[k]);
    }
  }
  const m4::Vec3 target{(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (lo[2] + hi[2]) / 2};
  float r = 0;
  for (const m4::Vec3& p : points) {
    r = std::max(r, std::hypot(p[0] - target[0], p[1] - target[1], p[2] - target[2]));
  }
  const float tan = std::tan(kGraphFovY / 2) * std::min(1.0f, std::max(aspect, 0.2f));
  GraphOrbit out = o;
  out.target = target;
  out.distance = std::max((r + 1) / tan, 3.0f);
  return out;
}

GraphOrbit graph_zoomed(const GraphOrbit& o, float factor) noexcept {
  GraphOrbit out = o;
  out.distance = o.distance / factor;
  return out;
}

GraphProjection::Point GraphProjection::project(float x, float y, float z) const noexcept {
  const m4::Clip c = m4::transform(vp, x, y, z);
  Point p;
  p.depth = c.w;
  p.front = c.w > 0;
  if (!p.front) {
    return p;
  }
  p.x = frame.x + (c.x / c.w * 0.5f + 0.5f) * frame.w;
  p.y = frame.y + (0.5f - c.y / c.w * 0.5f) * frame.h;
  return p;
}

GraphProjection graph_projection(const GraphOrbit& o, GraphExtent extent, Rect frame) noexcept {
  const float cp = std::cos(o.pitch);
  const m4::Vec3 eye{o.target[0] + o.distance * cp * std::sin(o.yaw), o.target[1] + o.distance * std::sin(o.pitch),
                     o.target[2] + o.distance * cp * std::cos(o.yaw)};
  const float reach = extent.length + extent.radius * 8 + 20;
  const float z_near = std::max(0.05f, o.distance * 0.01f);
  const float z_far = o.distance + reach * 2;
  const float aspect = frame.w / std::max(frame.h, 1.0f);
  const m4::Mat4 proj = m4::perspective(kGraphFovY, aspect, z_near, z_far);
  GraphProjection out;
  out.vp = m4::multiply(proj, m4::look_at(eye, o.target, {0, 1, 0}));
  out.frame = frame;
  out.focal = proj[5] * frame.h / 2;
  out.eye = eye;
  return out;
}

void graph_on_screen(const GraphProjection& p, const GraphLayout& layout, std::vector<GraphOnScreen>& out) {
  out.resize(layout.nodes.size());
  for (std::size_t i = 0; i < layout.nodes.size(); ++i) {
    const GraphPlaced& n = layout.nodes[i];
    const GraphProjection::Point at =
        p.project(static_cast<float>(n.x), static_cast<float>(n.y), static_cast<float>(n.z));
    out[i] = GraphOnScreen{at.x, at.y, at.depth,
                           at.front ? kGraphNodeRadius * static_cast<float>(n.size) * p.focal / at.depth : 0.0f,
                           at.front};
  }
}

int graph_pick(const std::vector<GraphOnScreen>& at, const std::vector<bool>& shown, float x, float y, float reach) {
  int best = -1;
  float best_depth = 0;
  for (std::size_t i = 0; i < at.size(); ++i) {
    const GraphOnScreen& p = at[i];
    if (!p.front || (i < shown.size() && !shown[i])) {
      continue;
    }
    const float r = std::max(p.r, reach);
    if ((p.x - x) * (p.x - x) + (p.y - y) * (p.y - y) <= r * r && (best < 0 || p.depth < best_depth)) {
      best = static_cast<int>(i);
      best_depth = p.depth;
    }
  }
  return best;
}

void graph_plan(const std::vector<GraphOnScreen>& at, const std::vector<bool>& shown,
                const std::vector<GraphLinkAt>& links, int focus, std::uint32_t budget, GraphPlan& out, float cell,
                GraphCosts costs) {
  const std::size_t n = at.size();
  out.node.assign(n, GraphLook::none);
  out.as.assign(n, kGraphNoNode);
  out.link.assign(links.size(), 0);
  out.order.clear();
  out.vertices = 0;
  const auto visible = [&](std::size_t i) { return i < n && at[i].front && (i >= shown.size() || shown[i]); };
  // The nodes' claim: the focus, its neighbours, then the nearest.
  std::vector<std::size_t> claim;
  std::vector<std::uint8_t> claimed(n, 0);
  const auto take = [&](std::size_t i) {
    if (visible(i) && claimed[i] == 0) {
      claimed[i] = 1;
      claim.push_back(i);
    }
  };
  if (focus >= 0) {
    take(static_cast<std::size_t>(focus));
    for (const GraphLinkAt& l : links) {
      if (l.a == static_cast<std::size_t>(focus)) take(l.b);
      if (l.b == static_cast<std::size_t>(focus)) take(l.a);
    }
    // Its neighbours the nearest first, as the rest.
    std::stable_sort(claim.begin() + std::min<std::ptrdiff_t>(1, static_cast<std::ptrdiff_t>(claim.size())),
                     claim.end(), [&](std::size_t a, std::size_t b) { return at[a].depth < at[b].depth; });
  }
  const std::size_t own = claim.size();  // the focus and its neighbours: each drawn as itself
  std::vector<std::size_t> rest;
  for (std::size_t i = 0; i < n; ++i) {
    if (visible(i) && claimed[i] == 0) {
      rest.push_back(i);
    }
  }
  std::stable_sort(rest.begin(), rest.end(), [&](std::size_t a, std::size_t b) { return at[a].depth < at[b].depth; });
  claim.insert(claim.end(), rest.begin(), rest.end());
  // The nodes that stand for themselves; a small one whose cell a nearer one holds is drawn as that one. The dots may
  // take three fifths of the nodes' share (a little over half the page's); while more would be needed, the cells are
  // made twice as large, three times at most, and only then are the farthest left out.
  const std::uint32_t for_nodes = budget / 20 * 11;
  const std::uint32_t for_dots = for_nodes / 5 * 3;
  std::vector<std::size_t> kept;
  std::unordered_map<std::uint64_t, std::size_t> cells;
  const auto merge = [&](float side) {
    kept.clear();
    cells.clear();
    const auto cell_of = [&](const GraphOnScreen& p) {
      const auto cx = static_cast<std::int64_t>(std::floor(p.x / side));
      const auto cy = static_cast<std::int64_t>(std::floor(p.y / side));
      return (static_cast<std::uint64_t>(cx) << 32) ^ (static_cast<std::uint64_t>(cy) & 0xFFFFFFFFu);
    };
    for (std::size_t k = 0; k < claim.size(); ++k) {
      const std::size_t i = claim[k];
      if (side > 0 && std::isfinite(at[i].x) && std::isfinite(at[i].y) && std::abs(at[i].x) < 1e6f &&
          std::abs(at[i].y) < 1e6f) {
        const auto [it, fresh] = cells.try_emplace(cell_of(at[i]), i);
        if (!fresh && k >= own && at[i].r <= side) {
          out.as[i] = it->second;
          continue;
        }
      }
      out.as[i] = i;
      kept.push_back(i);
    }
  };
  float side = cell;
  merge(side);
  for (int coarser = 0; side > 0 && coarser < 3 && kept.size() * kGraphDotNode > for_dots; ++coarser) {
    side *= 2;
    merge(side);
  }
  out.cell = side;
  // Every kept node a dot, the nearest first, while the dots' part allows; then what the nodes' share leaves makes the
  // nearest whole, then lit discs. What the nodes leave goes to the links.
  const std::size_t fit = std::min<std::size_t>(kept.size(), for_dots / kGraphDotNode);
  for (std::size_t k = 0; k < fit; ++k) {
    out.node[kept[k]] = GraphLook::dot;
    out.vertices += kGraphDotNode;
  }
  for (std::size_t k = 0; k < fit; ++k) {
    if (out.vertices + (costs.whole - kGraphDotNode) <= for_nodes) {
      out.node[kept[k]] = GraphLook::whole;
      out.vertices += costs.whole - kGraphDotNode;
    } else if (out.vertices + (costs.disc - kGraphDotNode) <= for_nodes) {
      out.node[kept[k]] = GraphLook::disc;
      out.vertices += costs.disc - kGraphDotNode;
    } else {
      break;
    }
  }
  for (std::size_t i = 0; i < n; ++i) {
    if (out.as[i] != kGraphNoNode && out.node[out.as[i]] == GraphLook::none) {
      out.as[i] = kGraphNoNode;
    }
  }
  // The links between two drawn nodes, a pair once: the focus's first, each a line of its own; then the threads, each
  // one line through its drawn nodes in order (four vertices a point, D316's polyline), thinned while it would overrun
  // the share; then the rest, the nearest first, each a line of its own. Each its core first, so that a long thread is
  // drawn to its end; then what is left gives the focus's, the threads' and the rest's their glow, in that order.
  const auto lit = [&](const GraphLinkAt& l) {
    return focus >= 0 && (l.a == static_cast<std::size_t>(focus) || l.b == static_cast<std::size_t>(focus));
  };
  const auto drawable = [&](const GraphLinkAt& l) {
    return l.a < n && l.b < n && out.as[l.a] != kGraphNoNode && out.as[l.b] != kGraphNoNode &&
           out.as[l.a] != out.as[l.b];
  };
  std::unordered_set<std::uint64_t> pairs;
  const auto first_of_pair = [&](const GraphLinkAt& l) {
    const std::size_t a = std::min(out.as[l.a], out.as[l.b]);
    const std::size_t b = std::max(out.as[l.a], out.as[l.b]);
    return pairs.insert((static_cast<std::uint64_t>(a) << 32) ^ static_cast<std::uint64_t>(b)).second;
  };
  std::vector<std::size_t> lit_cores;
  for (std::size_t k = 0; k < links.size(); ++k) {
    if (drawable(links[k]) && lit(links[k]) && out.vertices + kGraphCoreLink <= budget && first_of_pair(links[k])) {
      out.link[k] = 1;
      out.vertices += kGraphCoreLink;
      lit_cores.push_back(k);
    }
  }
  // The threads: chains of thread links, from to to, each link once; a node not drawn breaks its run, and one drawn as
  // the point before is that point.
  out.thread.clear();
  out.thread_lift.clear();
  out.thread_glow = false;
  std::vector<std::size_t> next_of(n, kGraphNoNode);
  std::vector<std::uint8_t> entered(n, 0);
  const auto threaded = [&](const GraphLinkAt& l) { return l.thread && l.a < n && l.b < n; };
  for (std::size_t k = 0; k < links.size(); ++k) {
    if (threaded(links[k])) {
      if (next_of[links[k].a] == kGraphNoNode) {
        next_of[links[k].a] = k;
      }
      entered[links[k].b] = 1;
    }
  }
  std::vector<std::uint8_t> used(links.size(), 0);
  const auto walk = [&](std::size_t k) {
    std::size_t last = kGraphNoNode;
    std::size_t run = out.thread.size();
    const auto close = [&] {
      if (out.thread.size() - run < 2) {
        out.thread.resize(run);
        out.thread_lift.resize(run);
      }
      run = out.thread.size();
      last = kGraphNoNode;
    };
    const auto point = [&](std::size_t node) {
      const std::size_t d = out.as[node];
      if (d == kGraphNoNode) {
        close();
      } else if (d != last) {
        out.thread_lift.push_back(last == kGraphNoNode ? 1 : 0);
        out.thread.push_back(d);
        last = d;
      }
    };
    point(links[k].a);
    for (; k != kGraphNoNode && used[k] == 0; k = next_of[links[k].b]) {
      used[k] = 1;
      if (drawable(links[k])) {
        first_of_pair(links[k]);
      }
      point(links[k].b);
    }
    close();
  };
  for (std::size_t k = 0; k < links.size(); ++k) {
    if (threaded(links[k]) && used[k] == 0 && (entered[links[k].a] == 0 || next_of[links[k].a] != k)) {
      walk(k);  // a chain's start, or a branch
    }
  }
  for (std::size_t k = 0; k < links.size(); ++k) {
    if (threaded(links[k]) && used[k] == 0) {
      walk(k);  // a ring
    }
  }
  // Thinned while it would overrun what is left: each run's ends kept and every second point between, at most four
  // times; past that the farthest runs, in their order, are left out.
  const auto left = [&] { return budget > out.vertices ? budget - out.vertices : 0u; };
  for (int coarser = 0; coarser < 4 && out.thread.size() * kGraphThreadPoint > left(); ++coarser) {
    std::size_t w = 0;
    for (std::size_t r = 0; r < out.thread.size();) {
      std::size_t e = r + 1;
      while (e < out.thread.size() && out.thread_lift[e] == 0) {
        ++e;
      }
      const std::size_t start = w;
      for (std::size_t j = r; j < e; ++j) {
        if ((j == r || j + 1 == e || (j - r) % 2 == 0) && (w == start || out.thread[w - 1] != out.thread[j])) {
          out.thread[w] = out.thread[j];
          out.thread_lift[w] = w == start ? 1 : 0;
          ++w;
        }
      }
      w = w - start < 2 ? start : w;  // no run of one point
      r = e;
    }
    out.thread.resize(w);
    out.thread_lift.resize(w);
  }
  if (out.thread.size() * kGraphThreadPoint > left()) {
    std::size_t keep = left() / kGraphThreadPoint;
    while (keep > 0 && out.thread_lift[keep - 1] == 1) {
      --keep;  // no run of one point
    }
    out.thread.resize(keep);
    out.thread_lift.resize(keep);
  }
  out.vertices += static_cast<std::uint32_t>(out.thread.size()) * kGraphThreadPoint;
  // The rest, the nearest first.
  std::vector<std::size_t> lclaim;
  for (std::size_t k = 0; k < links.size(); ++k) {
    if (drawable(links[k]) && !lit(links[k]) && !links[k].thread) {
      lclaim.push_back(k);
    }
  }
  const auto depth = [&](std::size_t k) { return at[out.as[links[k].a]].depth + at[out.as[links[k].b]].depth; };
  std::stable_sort(lclaim.begin(), lclaim.end(), [&](std::size_t x, std::size_t y) { return depth(x) < depth(y); });
  std::vector<std::size_t> cores;
  for (const std::size_t k : lclaim) {
    if (out.vertices + kGraphCoreLink > budget) {
      break;
    }
    if (first_of_pair(links[k])) {
      out.link[k] = 1;
      out.vertices += kGraphCoreLink;
      cores.push_back(k);
    }
  }
  // Their glow.
  const auto glow = [&](const std::vector<std::size_t>& some) {
    for (const std::size_t k : some) {
      if (out.vertices + (kGraphGlowLink - kGraphCoreLink) > budget) {
        return;
      }
      out.link[k] = 2;
      out.vertices += kGraphGlowLink - kGraphCoreLink;
    }
  };
  glow(lit_cores);
  if (!out.thread.empty() && out.vertices + out.thread.size() * kGraphThreadPoint <= budget) {
    out.thread_glow = true;
    out.vertices += static_cast<std::uint32_t>(out.thread.size()) * kGraphThreadPoint;
  }
  glow(cores);
  for (std::size_t i = 0; i < n; ++i) {
    if (out.node[i] != GraphLook::none) {
      out.order.push_back(i);
    }
  }
  std::stable_sort(out.order.begin(), out.order.end(),
                   [&](std::size_t a, std::size_t b) { return at[a].depth > at[b].depth; });
}

std::uint32_t graph_share(std::vector<std::uint32_t>& characters) noexcept {
  const std::size_t most = std::min(characters.size(), kGraphLabels);
  std::partial_sort(characters.begin(), characters.begin() + static_cast<std::ptrdiff_t>(most), characters.end(),
                    std::greater<>());
  std::uint32_t words = 0;
  for (std::size_t i = 0; i < most; ++i) {
    words += 24 + 4 * characters[i];
  }
  const std::uint32_t over = words > kGraphLabelVertices ? words - kGraphLabelVertices : 0;
  return std::max(kGraphVertices / 3, kGraphVertices - std::min(over, kGraphVertices));
}

void graph_place_labels(const std::vector<GraphOnScreen>& at, const std::vector<bool>& shown,
                        const std::vector<float>& widths, const std::vector<int>& wanted, std::size_t max, Rect frame,
                        float plate_h, float gap, const std::vector<Rect>& taken, std::vector<GraphLabel>& out) {
  out.clear();
  const std::size_t n = at.size();
  const auto visible = [&](std::size_t i) { return i < n && at[i].front && (i >= shown.size() || shown[i]); };
  std::vector<std::size_t> order;
  std::vector<std::uint8_t> seen(n, 0);
  for (const int w : wanted) {
    if (w >= 0 && static_cast<std::size_t>(w) < n && seen[static_cast<std::size_t>(w)] == 0) {
      seen[static_cast<std::size_t>(w)] = 1;
      order.push_back(static_cast<std::size_t>(w));
    }
  }
  std::vector<std::size_t> rest;
  for (std::size_t i = 0; i < n; ++i) {
    if (seen[i] == 0 && visible(i)) {
      rest.push_back(i);
    }
  }
  std::stable_sort(rest.begin(), rest.end(), [&](std::size_t a, std::size_t b) { return at[a].depth < at[b].depth; });
  order.insert(order.end(), rest.begin(), rest.end());
  const auto overlaps = [&](const Rect& a, const Rect& q) {
    return a.x < q.right() + gap && q.x < a.right() + gap && a.y < q.bottom() + gap / 2 && q.y < a.bottom() + gap / 2;
  };
  for (const std::size_t i : order) {
    if (out.size() >= max) {
      break;
    }
    if (!visible(i) || i >= widths.size()) {
      continue;
    }
    const GraphOnScreen& p = at[i];
    const float w = widths[i];
    const Rect plate{std::round(p.x - w / 2), std::round(p.y + p.r + gap), w, plate_h};
    if (plate.x < frame.x + 2 || plate.y < frame.y + 2 || plate.right() > frame.right() - 2 ||
        plate.bottom() > frame.bottom() - 2) {
      continue;
    }
    bool clear = true;
    for (const Rect& q : taken) {
      clear = clear && !overlaps(plate, q);
    }
    for (const GraphLabel& q : out) {
      clear = clear && !overlaps(plate, q.plate);
    }
    if (clear) {
      out.push_back(GraphLabel{i, plate});
    }
  }
}

std::vector<GraphTick> graph_axis_ticks(const std::vector<std::pair<double, double>>& axis, std::size_t max) {
  static constexpr double kSteps[] = {60, 300, 600, 900, 1800, 3600, 7200, 10800, 21600, 43200, 86400, 172800, 432000};
  std::vector<GraphTick> out;
  if (axis.empty()) {
    return out;
  }
  const double first = axis.front().first;
  const double last = axis.back().first;
  if (axis.size() == 1 || last == first) {
    out.push_back({first, axis.front().second});
    return out;
  }
  double step = kSteps[std::size(kSteps) - 1];
  for (const double s : kSteps) {
    if (std::floor(last / s) - std::ceil(first / s) + 1 <= static_cast<double>(max)) {
      step = s;
      break;
    }
  }
  std::size_t j = 0;
  for (double t = std::ceil(first / step) * step; t <= last; t += step) {
    while (j + 2 < axis.size() && axis[j + 1].first < t) {
      ++j;
    }
    const auto [t0, x0] = axis[j];
    const auto [t1, x1] = axis[j + 1];
    out.push_back({t, t1 == t0 ? x0 : x0 + ((t - t0) / (t1 - t0)) * (x1 - x0)});
  }
  return out;
}

}  // namespace grace::view
