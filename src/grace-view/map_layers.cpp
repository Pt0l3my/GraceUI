// SPDX-License-Identifier: MIT
// map_layers.cpp: a map's layers read by the rules both views keep (map_layers.h).
#include "grace/view/map_layers.h"

#include <algorithm>
#include <numeric>
#include <cmath>
#include <unordered_set>

namespace grace::view {
namespace {

using protocol::Json;
using protocol::MapLayerKind;

// 1 to 32 of a-z, 0-9, '.', '_' and '-': a member's key (a detail, a part), as a map's id is (D296).
bool map_key(std::string_view key) {
  if (key.empty() || key.size() > 32) {
    return false;
  }
  return std::all_of(key.begin(), key.end(), [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
  });
}

bool number(const Json& value, double& out) {
  if (!value.is_number()) {
    return false;
  }
  out = value.get<double>();
  return std::isfinite(out);
}

// A string of 1 to `max` bytes; with `one_line`, no line break or tab in it.
bool words(const Json& value, std::size_t max, bool one_line, std::string& out) {
  if (!value.is_string()) {
    return false;
  }
  const auto& text = value.get_ref<const std::string&>();
  if (text.empty() || text.size() > max) {
    return false;
  }
  if (one_line && text.find_first_of("\n\r\t") != std::string::npos) {
    return false;
  }
  out = text;
  return true;
}

bool point(const Json& value, const MapLayerRules& rules, bool timed, MapPoint& out) {
  if (!value.is_array() || value.size() < 2 || value.size() > (timed ? 3u : 2u)) {
    return false;
  }
  if (!number(value[0], out.x) || !number(value[1], out.y)) {
    return false;
  }
  if (out.x < 0 || out.y < 0 || out.x > rules.width || out.y > rules.height) {
    return false;  // outside level 0's grid (D307)
  }
  if (value.size() == 3) {
    double t = 0;
    if (!number(value[2], t) || t < 0) {
      return false;
    }
    out.t = t;
  }
  return true;
}

int orient(const MapPoint& p, const MapPoint& q, const MapPoint& r) {
  const double v = (q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x);
  return (v > 0) - (v < 0);
}

bool on_segment(const MapPoint& p, const MapPoint& q, const MapPoint& r) {
  return std::min(p.x, q.x) <= r.x && r.x <= std::max(p.x, q.x) && std::min(p.y, q.y) <= r.y &&
         r.y <= std::max(p.y, q.y);
}

bool segments_cross(const MapPoint& a, const MapPoint& b, const MapPoint& c, const MapPoint& d) {
  const int o1 = orient(a, b, c);
  const int o2 = orient(a, b, d);
  const int o3 = orient(c, d, a);
  const int o4 = orient(c, d, b);
  if (o1 != o2 && o3 != o4) {
    return true;
  }
  return (o1 == 0 && on_segment(a, b, c)) || (o2 == 0 && on_segment(a, b, d)) || (o3 == 0 && on_segment(c, d, a)) ||
         (o4 == 0 && on_segment(c, d, b));
}

// One item, or nothing where it breaks a rule of a field it has.
std::optional<MapItem> read_item(const Json& value, const MapLayerRules& rules) {
  if (!value.is_object()) {
    return std::nullopt;
  }
  MapItem item;
  const auto find = [&](const char* name) -> const Json* {
    const auto it = value.find(name);
    return it == value.end() ? nullptr : &*it;
  };
  const Json* id = find("id");
  if (id == nullptr || !words(*id, 64, false, item.id)) {
    return std::nullopt;
  }
  if (const Json* tip = find("tip"); tip != nullptr && !words(*tip, kMapTipBytes, true, item.tip)) {
    return std::nullopt;
  }
  if (const Json* detail = find("detail"); detail != nullptr) {
    if (!rules.detail || !detail->is_string() || !map_key(detail->get_ref<const std::string&>())) {
      return std::nullopt;
    }
    item.detail = detail->get<std::string>();
  }
  if (const Json* t = find("t"); t != nullptr) {
    double when = 0;
    if (!number(*t, when) || when < 0) {
      return std::nullopt;
    }
    item.t = when;
  }
  if (const Json* fresh = find("new"); fresh != nullptr) {
    if (!fresh->is_boolean()) {
      return std::nullopt;
    }
    item.fresh = fresh->get<bool>();
  }
  const MapLayerKind kind = rules.kind;
  const bool one_point = kind == MapLayerKind::marks || kind == MapLayerKind::labels;
  if (one_point) {
    if (const Json* size = find("size"); size != nullptr) {
      if (*size == "small") {
        item.size = MapItemSize::little;
      } else if (*size == "large") {
        item.size = MapItemSize::large;
      } else if (*size != "normal") {
        return std::nullopt;
      }
    }
    const Json* at = find("at");
    MapPoint p;
    if (at == nullptr || !point(*at, rules, false, p)) {
      return std::nullopt;
    }
    item.points.push_back(p);
  }
  if (kind == MapLayerKind::marks) {
    if (const Json* label = find("label"); label != nullptr && !words(*label, kMapLabelBytes, false, item.text)) {
      return std::nullopt;
    }
  } else if (kind == MapLayerKind::labels) {
    const Json* text = find("text");
    if (text == nullptr || !words(*text, kMapLabelBytes, true, item.text)) {
      return std::nullopt;
    }
  } else {
    const std::size_t low = kind == MapLayerKind::lines ? 2 : 3;
    const Json* points = find("points");
    if (points == nullptr || !points->is_array() || points->size() < low || points->size() > kMapItemPoints) {
      return std::nullopt;
    }
    item.points.reserve(points->size());
    for (const Json& each : *points) {
      MapPoint p;
      if (!point(each, rules, kind == MapLayerKind::lines, p)) {
        return std::nullopt;
      }
      item.points.push_back(p);
    }
    if (kind == MapLayerKind::lines) {
      if (const Json* fade = find("fade"); fade != nullptr) {
        if (!fade->is_boolean()) {
          return std::nullopt;
        }
        item.fade = fade->get<bool>();
      }
    } else if (!simple_polygon(item.points)) {
      return std::nullopt;
    } else {
      item.triangles = map_polygon_triangles(item.points);  // once, here, rather than at every layout (D317)
    }
  }
  return item;
}

}  // namespace

MapLayerRules map_layer_rules(const protocol::MapInfo& map, const protocol::MapLayer& layer) {
  MapLayerRules rules;
  rules.kind = layer.kind;
  if (!map.levels.empty() && map.levels[0].tiles.size() == 2) {
    rules.width = static_cast<double>(map.levels[0].tiles[0]) * 256.0;
    rules.height = static_cast<double>(map.levels[0].tiles[1]) * 256.0;
  }
  rules.detail = layer.detail_family.has_value();
  rules.parts = layer.family.has_value() && layer.kind == MapLayerKind::lines;
  return rules;
}

MapLayerBody read_map_layer_body(const Json& body, const MapLayerRules& rules, bool topic) {
  MapLayerBody out;
  if (!body.is_object()) {
    return out;
  }
  if (const auto items = body.find("items"); items != body.end() && items->is_array()) {
    out.items.reserve(std::min(items->size(), kMapLayerItems));
    for (const Json& each : *items) {
      if (out.items.size() == kMapLayerItems) {
        break;
      }
      if (auto item = read_item(each, rules)) {
        out.items.push_back(std::move(*item));
      }
    }
  }
  if (topic && rules.parts) {
    if (const auto parts = body.find("parts"); parts != body.end() && parts->is_array()) {
      for (const Json& key : *parts) {
        if (out.parts.size() == kMapLayerParts) {
          break;
        }
        if (key.is_string() && map_key(key.get_ref<const std::string&>()) &&
            std::find(out.parts.begin(), out.parts.end(), key.get_ref<const std::string&>()) == out.parts.end()) {
          out.parts.push_back(key.get<std::string>());
        }
      }
    }
  }
  return out;
}

std::vector<MapItem> map_layer_items(const MapLayerBody& topic, const std::vector<const MapLayerBody*>& members) {
  std::vector<MapItem> out;
  std::unordered_set<std::string> seen;
  const auto take = [&](const MapLayerBody& body) {
    for (const MapItem& item : body.items) {
      if (out.size() == kMapLayerItems) {
        return;
      }
      if (seen.insert(item.id).second) {
        out.push_back(item);
      }
    }
  };
  for (const MapLayerBody* member : members) {
    if (member != nullptr) {
      take(*member);
    }
  }
  take(topic);
  return out;
}

bool map_item_at(const MapItem& item, MapLayerKind kind, double time, std::vector<MapPoint>& out) {
  out.clear();
  if (item.t && *item.t > time) {
    return false;
  }
  if (kind != MapLayerKind::lines) {
    out = item.points;
    return !out.empty();
  }
  std::optional<double> last = item.t;
  for (const MapPoint& p : item.points) {
    if (p.t) {
      last = p.t;
    }
    if (last && *last > time) {
      break;
    }
    out.push_back(p);
  }
  if (out.size() < 2) {
    out.clear();
    return false;
  }
  return true;
}

bool map_items_timed(const std::vector<MapItem>& items, double& first, double& last) {
  bool timed = false;
  first = 0;
  last = 0;
  const auto note = [&](double t) {
    if (!timed) {
      first = t;
      last = t;
      timed = true;
    } else {
      first = std::min(first, t);
      last = std::max(last, t);
    }
  };
  for (const MapItem& item : items) {
    if (item.t) {
      note(*item.t);
    }
    for (const MapPoint& p : item.points) {
      if (p.t) {
        note(*p.t);
      }
    }
  }
  return timed;
}

bool simple_polygon(const std::vector<MapPoint>& points) {
  const std::size_t n = points.size();
  if (n < 3) {
    return false;
  }
  for (std::size_t i = 0; i < n; ++i) {
    const MapPoint& a = points[i];
    const MapPoint& b = points[(i + 1) % n];
    if (a.x == b.x && a.y == b.y) {
      return false;
    }
    for (std::size_t j = i + 1; j < n; ++j) {
      if ((j + 1) % n == i || j == (i + 1) % n) {
        continue;  // neighbours share a corner
      }
      if (segments_cross(a, b, points[j], points[(j + 1) % n])) {
        return false;
      }
    }
  }
  return true;
}

std::vector<std::uint16_t> map_polygon_triangles(const std::vector<MapPoint>& points) {
  std::vector<std::uint16_t> out;
  const std::size_t n = points.size();
  if (n < 3 || n > 0xFFFF) {
    return out;
  }
  // Its winding, by its signed area: the ears are the corners that turn the same way as the whole.
  double area = 0;
  for (std::size_t i = 0, j = n - 1; i < n; j = i++) {
    area += points[j].x * points[i].y - points[i].x * points[j].y;
  }
  const double sign = area >= 0 ? 1.0 : -1.0;
  std::vector<std::uint16_t> left(n);
  std::iota(left.begin(), left.end(), std::uint16_t{0});
  const auto cross = [&](std::uint16_t a, std::uint16_t b, std::uint16_t c) {
    const MapPoint& p = points[a];
    const MapPoint& q = points[b];
    const MapPoint& r = points[c];
    return ((q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x)) * sign;
  };
  const auto contains = [&](std::uint16_t a, std::uint16_t b, std::uint16_t c, std::uint16_t p) {
    return cross(a, b, p) >= 0 && cross(b, c, p) >= 0 && cross(c, a, p) >= 0;
  };
  out.reserve(3 * (n - 2));
  std::size_t i = 0;
  std::size_t misses = 0;  // corners looked at since the last ear: a whole round of them and none is an ear
  bool straight = false;   // past such a round, a straight corner is clipped too (a corner in the middle of an edge)
  while (left.size() > 3) {
    if (misses >= left.size()) {
      if (straight) {
        break;  // what is left is not simple: drawn no further
      }
      straight = true;
      misses = 0;
    }
    i %= left.size();
    const std::uint16_t a = left[(i + left.size() - 1) % left.size()];
    const std::uint16_t b = left[i];
    const std::uint16_t c = left[(i + 1) % left.size()];
    const double turn = cross(a, b, c);
    bool ear = turn > 0 || (straight && turn == 0);  // a reflex corner is no ear
    for (std::size_t k = 0; ear && k < left.size(); ++k) {
      const std::uint16_t p = left[k];
      ear = p == a || p == b || p == c || !contains(a, b, c, p);
    }
    if (ear) {
      out.insert(out.end(), {a, b, c});
      left.erase(left.begin() + static_cast<std::ptrdiff_t>(i));  // the next corner to look at is c, now at i
      misses = 0;
      straight = false;
    } else {
      ++i;
      ++misses;
    }
  }
  if (left.size() == 3 && cross(left[0], left[1], left[2]) > 0) {
    out.insert(out.end(), {left[0], left[1], left[2]});
  }
  return out;
}

}  // namespace grace::view
