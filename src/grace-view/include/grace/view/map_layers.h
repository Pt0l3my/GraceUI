// SPDX-License-Identifier: MIT
// map_layers.h: a map's layers (§4.13, D307 to D310): the items a space published in each layer's topic, and in the
// members its parts name, read by the rules both views keep. Pure. The browser view's web/src/map/layers.ts does the
// same, and both run fixtures/map-layer-cases.json: an item that breaks a rule of a field it has is left out, never
// mended (the lint refuses it in a space's fixtures, tools/pages/build.py); a field neither view knows is ignored.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "grace/protocol/codec.h"
#include "grace/protocol/messages.h"

namespace grace::view {

inline constexpr std::size_t kMapLayerItems = 4096;  // a layer's items, counted across its parts (D307, D308)
inline constexpr std::size_t kMapItemPoints = 256;   // a line's or an area's points
inline constexpr std::size_t kMapLayerParts = 64;    // the members a lines layer's parts name (D308)
inline constexpr std::size_t kMapTipBytes = 160;     // a tooltip, one line
inline constexpr std::size_t kMapLabelBytes = 64;    // a mark's label, or a label's text

// The page data's "small", "normal" and "large"; `little`, since Windows' headers define `small` as a macro.
enum class MapItemSize : std::uint8_t { little, normal, large };

// A point in level 0's pixels (x to the east, y to the south); a line's point may carry its own time.
struct MapPoint {
  double x = 0;
  double y = 0;
  std::optional<double> t{};
  bool operator==(const MapPoint&) const = default;
};

// One item of a layer, as its space published it. A mark and a label have one point; a line 2 to 256; an area 3 to 256,
// one simple polygon.
struct MapItem {
  std::string id;
  std::vector<MapPoint> points;
  std::string text;    // a mark's label, or a label's text; empty for none
  std::string tip;     // its tooltip; empty for none
  std::string detail;  // the key of its member in the layer's detail family; empty for none
  std::optional<double> t{};  // play seconds when it happened (D309)
  bool fresh = false;         // "new": it flares once when the map opens (D310)
  bool fade = false;          // a line's older points drawn fainter (D89)
  MapItemSize size = MapItemSize::normal;
  std::vector<std::uint16_t> triangles;  // an area's, as indices into its points, found once when it is read (D317)
  bool operator==(const MapItem&) const = default;
};

// What one body holds: its items kept, in order, and for a lines layer with a family the keys its parts name.
struct MapLayerBody {
  std::vector<MapItem> items;
  std::vector<std::string> parts;
};

// The rules for one layer: its kind, level 0's grid in pixels, and whether it declares a detail family and a family of
// parts.
struct MapLayerRules {
  protocol::MapLayerKind kind = protocol::MapLayerKind::marks;
  double width = 0;
  double height = 0;
  bool detail = false;
  bool parts = false;
};

MapLayerRules map_layer_rules(const protocol::MapInfo& map, const protocol::MapLayer& layer);

// One body of a layer (its topic's, or a part's member): the items that keep every rule, in the order given. `parts`
// only from the topic's own body, and only where the layer has a family; a part's member holds items alone.
MapLayerBody read_map_layer_body(const protocol::Json& body, const MapLayerRules& rules, bool topic);

// A layer's items as drawn: each part's member's in the order the parts name them (an unpublished one is skipped), then
// the topic's own; an id seen before in the layer is left out, and so is everything past the 4096th.
std::vector<MapItem> map_layer_items(const MapLayerBody& topic, const std::vector<const MapLayerBody*>& members);

// The timeline (D309). An item without `t`, or whose `t` is at or before `time`, is drawn; a line's point takes its own
// `t`, else the point's before it, else its item's; a line is drawn to its last point by `time`, and not at all with
// fewer than two. Writes the points drawn into `out` and answers whether anything is drawn.
bool map_item_at(const MapItem& item, protocol::MapLayerKind kind, double time, std::vector<MapPoint>& out);

// Whether a layer's items carry any time, so the map shows its timeline; the earliest such time (or 0) to `first`, and
// the latest to `last`.
bool map_items_timed(const std::vector<MapItem>& items, double& first, double& last);

// Whether `points` are one simple polygon: no two edges cross or touch, but neighbours at their shared corner.
bool simple_polygon(const std::vector<MapPoint>& points);

// A simple polygon's triangles by ear clipping, as indices into `points` (three a triangle), whichever way it winds;
// none for fewer than three points or more than 65,535. Each scan carries on from the last ear, so a polygon of n
// corners takes some n * n steps, a comb's included; one that is not simple is clipped as far as it can be (D317).
std::vector<std::uint16_t> map_polygon_triangles(const std::vector<MapPoint>& points);

}  // namespace grace::view
