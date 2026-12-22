// SPDX-License-Identifier: MIT
// island.h: the invented island the map's tests are drawn on (proposal 0016 §8), the C++ copy of web/src/map/island.ts.
// Its heights are integers alone, so both copies give the same samples to the bit (a test of each holds the same
// values). The east quarter is the map piece not held at revision 0: its tiles are "none" until the revision is 1.
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

namespace grace::dev::island {

inline constexpr const char* kMapId = "isle";
inline constexpr int kLevels[3][2] = {{16, 16}, {8, 8}, {4, 4}};
inline constexpr int kLevelCount = 3;
inline constexpr int kHeightTiles = 8;     // 8 × 8 height tiles at level 0
inline constexpr int kHeightLevels = 3;    // level k: ceil(8 / 2^k) a side
inline constexpr const char* kRevisionTopic = "isle.revision";
inline constexpr std::int16_t kNotShown = -32768;  // D297
inline constexpr int kMetres = 8000;       // the ground the whole map covers, each way
inline constexpr int kTilePx = 256;
inline constexpr int kSamples = 65;

std::uint32_t hash32(std::int32_t x, std::int32_t y, std::uint32_t seed);

/** The island's height at a global sample (0 to 512 each way), in decimetres above its datum, the sea. */
std::int32_t sample(std::int32_t gx, std::int32_t gy);

/** Whether a fraction of the map across is in the piece not held at a revision. */
bool hidden(double u, std::uint32_t rev);

/** Whether a pixel of an image level `across` pixels wide lies on the map, inside its round edge (D402): past it the
 *  image is see-through, though the heights go on, as a game's tiles do once cut to their map. */
bool on_map(int px, int py, int across);

/** A height tile of a level, 65 × 65 int16 samples (the sea drawn flat at 0, a sample in the piece not held not shown),
 *  or nothing for "none" when nothing of it is shown. */
std::optional<std::vector<std::int16_t>> height_tile(int level, int x, int y, std::uint32_t rev);

/** An image tile, 256 × 256 RGBA8, see-through past the map's edge, or nothing for "none", when none of the map is in it. */
std::optional<std::vector<std::uint8_t>> image_tile(int level, int x, int y, std::uint32_t rev);

}  // namespace grace::dev::island
