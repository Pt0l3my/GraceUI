// SPDX-License-Identifier: MIT
// map_image.h: the in-game map's texture (D301), composed from a space's tiles. Pure: GraceUI's own thread plans a
// composition, asks the space for each tile it names (D302), puts each answer in as it comes, and composes the texture
// once every tile has come or its time is up, the tiles freed then. In game a map is drawn from this one texture, never
// from its tiles (invariant 11's one exception, G26 (a)).
//
// The image comes from the finest level whose whole grid, at its scale, fits kMapTextureMax pixels a side, or else
// from the coarsest, resampled to fit. Where the map has heights, the finest height level no denser than the texture
// lights it as the browser's relief does (D300): from the north-west, the heights drawn half as tall again; and where
// the space gave no image, the
// land is styled in the map tokens, a ramp by height with a contour every 50 m. A tile answered none, or never
// answered, leaves its square clear, and so does every height sample not shown (D297): nothing the space has not shown
// is drawn (invariant 2).
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "grace/protocol/messages.h"
#include "grace/view/map_relief.h"
#include "grace/tokens.h"

namespace grace::view {

inline constexpr std::uint32_t kMapTextureMax = 2048;   // a side, so at most 16 MiB of RGBA8 (EST, §4.13)
inline constexpr std::uint32_t kMapTilePixels = 256;    // D297
inline constexpr std::uint32_t kMapHeightSamples = 65;  // D297
inline constexpr std::size_t kMapImageTileBytes = std::size_t{kMapTilePixels} * kMapTilePixels * 4;
inline constexpr std::size_t kMapHeightTileBytes = std::size_t{kMapHeightSamples} * kMapHeightSamples * 2;
inline constexpr float kMapExaggeration = 1.5F;         // the relief's heights, as the browser's (D300)
inline constexpr float kMapContourMetres = 50.0F;       // a contour every 50 m (D300)

// A tile the composition needs: an image tile of `level`, or a height tile of height level `level`.
struct MapTileWant {
  bool height = false;
  std::uint32_t level = 0;
  std::uint32_t x = 0;
  std::uint32_t y = 0;
  bool operator==(const MapTileWant&) const = default;
};

// The styled relief's colours: the map tokens (one token file, invariant 13).
struct MapColours {
  tokens::Rgba sea;
  tokens::Rgba low;
  tokens::Rgba high;
  tokens::Rgba peak;
  tokens::Rgba contour;
};
MapColours map_colours(const tokens::Palette& palette) noexcept;

class MapImage {
 public:
  // Plans the composition of `map` at revision `rev`, forgetting any earlier one: false (nothing to ask) for a map with
  // no level, a level 0 grid that is empty, or a scale that is not above 0.
  bool plan(const protocol::MapInfo& map, std::uint32_t rev);

  std::uint32_t rev() const noexcept { return rev_; }
  std::uint32_t level() const noexcept { return level_; }   // the image level it is composed from
  std::uint32_t width() const noexcept { return width_; }   // the texture's, in pixels
  std::uint32_t height() const noexcept { return height_; }
  bool planned() const noexcept { return planned_; }

  // Every tile it needs, its image tiles first, row by row, then its height tiles.
  const std::vector<MapTileWant>& wants() const noexcept { return wants_; }
  // A tile's answer: its bytes, of its kind's length, or none (empty). False for a tile it does not need, one answered
  // already, or a wrong length; the tile is then still waited for.
  bool put(const MapTileWant& tile, std::span<const std::uint8_t> bytes);
  std::size_t answered() const noexcept { return answered_; }
  bool complete() const noexcept { return planned_ && answered_ == wants_.size(); }

  // The texture from what has come: RGBA8, straight alpha, width() × height(), rows top first. A tile that has not come
  // is treated as none. The tiles are freed; plan again to compose anew.
  void compose(const MapColours& colours, std::vector<std::uint8_t>& out);
  // The relief the texture is drawn on in game (D305), made by compose: the heights it was lit with, kept at most
  // kReliefSamplesMax samples a side, NaN where none was shown; flat at 0 for a map with no heights. Null before.
  std::shared_ptr<const ReliefField> relief() const noexcept { return relief_; }

 private:
  struct Field;
  bool planned_ = false;
  std::uint32_t rev_ = 0;
  std::uint32_t level_ = 0;
  std::uint32_t width_ = 0;
  std::uint32_t height_ = 0;
  double extent_w_ = 0;  // level 0's whole grid in the chosen level's pixels
  double extent_h_ = 0;
  std::uint32_t tiles_x_ = 0;  // the chosen level's tiles that cover it
  std::uint32_t tiles_y_ = 0;
  // Heights: the height level read, its grid, and the fraction of level 0's grid that grid covers.
  bool has_heights_ = false;
  std::uint32_t height_level_ = 0;
  std::uint32_t height_x_ = 0;
  std::uint32_t height_y_ = 0;
  double span_x_ = 1;
  double span_y_ = 1;
  double metres_w_ = 1;
  double metres_h_ = 1;
  std::vector<MapTileWant> wants_;
  std::vector<std::vector<std::uint8_t>> images_;   // by y * tiles_x_ + x; empty for none
  std::vector<std::vector<std::uint8_t>> heights_;  // by y * height_x_ + x; empty for none
  std::vector<std::uint8_t> came_;                  // by wants_' index
  std::size_t answered_ = 0;
  std::shared_ptr<const ReliefField> relief_;
};

}  // namespace grace::view
