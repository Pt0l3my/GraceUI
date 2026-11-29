// SPDX-License-Identifier: MIT
// map_overlay.h: a map's layers over its relief in game (§4.13, D312), pure: the browser's web/src/map/overlay.ts
// placing, through the relief's own camera (ReliefProjection), within the in-game draw path's budget. Each item lands
// on the land at the height under it (the datum, flat, where none is shown), a line is draped over the land between its
// points, and everything is painted over the land as map pins are. A mark claims its disc; a label, or a mark's own
// label, that would meet one placed before it is left out. Past the vertices the page leaves the layers, the items
// nearest the frame's middle are kept and the farthest left out, with no count shown (proposal 0018 §4).
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "grace/protocol/messages.h"
#include "grace/view/display.h"
#include "grace/view/map_layers.h"
#include "grace/view/map_relief.h"

namespace grace::view {

// The vertices a page with its map leaves its layers (D76's 13,107 for a submission, less the land's 4,225 and the
// page's own words and controls), as the tessellator draws each shape; and those kept aside for the walk's item's line
// icon and glow as strokes, the one mark drawn with its icon where the atlas holds no sprites (D312, D313).
inline constexpr std::uint32_t kMapLayerVertices = 5000;
inline constexpr std::uint32_t kMapWalkVertices = 800;
inline constexpr std::uint32_t kMapAreaOutline = 64;  // an area of more corners is filled without its outline

// A layer as the view draws it: its items already read (map_layers.h), its tone resolved.
struct MapLayerDrawn {
  std::string id;
  std::string name;
  protocol::MapLayerKind kind = protocol::MapLayerKind::marks;
  protocol::MapTone tone = protocol::MapTone::mark;
  std::optional<protocol::Icon> icon{};
  std::vector<MapItem> items;
};

// The tone a layer of a kind takes when its page data names none.
protocol::MapTone default_tone(protocol::MapLayerKind kind) noexcept;

struct MapScreenPoint {
  float x = 0;
  float y = 0;
  bool lift = false;  // a line's point that starts a new run: the line was off the frame before it (D316)
  bool operator==(const MapScreenPoint&) const = default;
};

// Where an item lands on the frame, in display pixels.
struct MapPlaced {
  std::uint16_t layer = 0;        // its layer's index among those drawn
  std::uint32_t item = 0;         // its index among its layer's items
  std::uint32_t first = 0;        // its points in MapPlacement::points: a mark's or label's one, a line's draped and
  std::uint32_t count = 0;        // thinned in runs on the frame (D316), an area's corners
  MapScreenPoint anchor{};        // where its focus ring and its words in the status line belong
  Rect box{};                     // a label's words, or a mark's own label
  bool labelled = false;          // a mark's own label is drawn beside it
  std::uint32_t cost = 0;         // its vertices, estimated
};

struct MapPlacement {
  std::vector<MapPlaced> placed;
  std::vector<MapScreenPoint> points;
  void clear() {
    placed.clear();
    points.clear();
  }
};

// The sizes the overlay draws at, in display pixels for a scale: a mark's radius by its size, a label's line height.
float map_mark_radius(MapItemSize size, float scale) noexcept;
float map_label_height(MapItemSize size, float scale) noexcept;

// Every drawn item placed at the timeline's `time`, bottom layer first and in each layer's order, within `budget`
// vertices. `per_pixel` is the metres a level-0 pixel covers; `measure` gives a text's width in display pixels (a
// mark's label at `small`). With `sprites`, a mark costs what its quads of the atlas cost (D313), else its shapes'.
void place_map_layers(const std::vector<MapLayerDrawn>& layers, const ReliefProjection& projection, float per_pixel_x,
                      float per_pixel_y, double time, float scale,
                      const std::function<float(std::string_view, MapItemSize)>& measure, std::uint32_t budget,
                      MapPlacement& out, bool sprites = false);

// The item under a point of the frame, the topmost drawn first: a mark within its disc, a label within its words, a
// line within 6 pixels, an area containing it; -1 for none.
int map_hit(const MapPlacement& placement, const std::vector<MapLayerDrawn>& layers, float x, float y,
            float scale) noexcept;
// The item nearest a point (the frame's middle), where the focus walk starts; -1 for none.
int map_nearest(const MapPlacement& placement, float x, float y) noexcept;
// The focus walk's step: items at one place first, in the order they are drawn; then the nearest the way (dx, dy)
// points, one more across than along costing more; -1 where there is none.
int map_step(const MapPlacement& placement, int from, float dx, float dy) noexcept;

// A simple polygon's triangles by ear clipping, as indices into `points` (three a triangle), whichever way it winds;
// none for fewer than three points.
std::vector<std::uint16_t> map_triangulate(const std::vector<MapScreenPoint>& points);

}  // namespace grace::view
