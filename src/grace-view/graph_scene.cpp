// SPDX-License-Identifier: MIT
// graph_scene.cpp: a graph in game (D362): its body read as the browser reads it, its camera and its projection, each
// the browser's twin (web/src/graph/body.ts, orbit.ts, overlay.ts). Pure.
#include "grace/view/graph_scene.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

namespace grace::view {
namespace {

constexpr float kPi = 3.14159265358979f;
constexpr float kHomeYaw = -0.32f;
constexpr float kHomePitch = 0.3f;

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
    if (const protocol::Json* detail = member(v, "detail");
        info.detail_family && detail != nullptr && detail->is_string() && graph_id(detail->get<std::string>())) {
      node.detail = detail->get<std::string>();
    }
    if (const protocol::Json* tip = member(v, "tip"); tip != nullptr) {
      one_line(*tip, kGraphTipMax, node.tip);
    }
    in.push_back(GraphNodeIn{node.id, node.kind, node.t, node.group, node.has_group});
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

GraphOrbit graph_home(GraphExtent extent, float aspect) noexcept {
  const float half_x = extent.length / 2 + extent.radius * 0.6f + 0.8f;
  const float half_y = extent.radius + 1.2f;
  const float tan_y = std::tan(kGraphFovY / 2);
  const float tan_x = tan_y * std::max(aspect, 0.2f);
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
                const std::vector<GraphLinkAt>& links, int focus, std::uint32_t budget, GraphPlan& out) {
  const std::size_t n = at.size();
  out.node.assign(n, 0);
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
  std::vector<std::size_t> rest;
  for (std::size_t i = 0; i < n; ++i) {
    if (visible(i) && claimed[i] == 0) {
      rest.push_back(i);
    }
  }
  std::stable_sort(rest.begin(), rest.end(), [&](std::size_t a, std::size_t b) { return at[a].depth < at[b].depth; });
  claim.insert(claim.end(), rest.begin(), rest.end());
  // The nodes keep a little over half the share; what they leave goes to the links.
  const std::uint32_t for_nodes = budget / 20 * 11;
  for (const std::size_t i : claim) {
    if (out.vertices + kGraphWholeNode <= for_nodes) {
      out.node[i] = 2;
      out.vertices += kGraphWholeNode;
    } else if (out.vertices + kGraphDiscNode <= for_nodes) {
      out.node[i] = 1;
      out.vertices += kGraphDiscNode;
    }
  }
  // The links' claim: the focus's, then the threads, then the nearest, between two drawn nodes.
  std::vector<std::size_t> lclaim;
  for (std::size_t k = 0; k < links.size(); ++k) {
    const GraphLinkAt& l = links[k];
    if (l.a < n && l.b < n && out.node[l.a] != 0 && out.node[l.b] != 0) {
      lclaim.push_back(k);
    }
  }
  const auto rank = [&](std::size_t k) {
    const GraphLinkAt& l = links[k];
    const bool lit = focus >= 0 && (l.a == static_cast<std::size_t>(focus) || l.b == static_cast<std::size_t>(focus));
    return lit ? 0 : l.thread ? 1 : 2;
  };
  std::stable_sort(lclaim.begin(), lclaim.end(), [&](std::size_t x, std::size_t y) {
    const int rx = rank(x);
    const int ry = rank(y);
    if (rx != ry) {
      return rx < ry;
    }
    return at[links[x].a].depth + at[links[x].b].depth < at[links[y].a].depth + at[links[y].b].depth;
  });
  for (const std::size_t k : lclaim) {
    if (out.vertices + kGraphGlowLink <= budget) {
      out.link[k] = 2;
      out.vertices += kGraphGlowLink;
    } else if (out.vertices + kGraphCoreLink <= budget) {
      out.link[k] = 1;
      out.vertices += kGraphCoreLink;
    }
  }
  for (std::size_t i = 0; i < n; ++i) {
    if (out.node[i] != 0) {
      out.order.push_back(i);
    }
  }
  std::stable_sort(out.order.begin(), out.order.end(),
                   [&](std::size_t a, std::size_t b) { return at[a].depth > at[b].depth; });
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
