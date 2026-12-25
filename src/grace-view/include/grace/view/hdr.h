// SPDX-License-Identifier: MIT
// hdr.h: the in-game HDR path's pure part (DESIGN §3.14, D26; EldenNet NPC §10.7; D321). Grace is defined once, in
// sRGB. Where the game's back buffer holds HDR, the host draws GraceUI's frame into a frame of its own, as it would
// draw it on an SDR screen, and composites that into the back buffer in linear light: scaled so that sRGB white is the
// player's paper white (scRGB, a 16-bit float buffer), or in BT.2020 encoded with PQ (HDR10, a 10-bit buffer). This
// file chooses the path, from the buffer's format, the display's colour space and the player's ui.hdr, and holds the
// arithmetic the composite's shader does, here for its tests and for the numbers the design states.
#pragma once

#include <cstdint>

namespace grace::view {

// The back buffer's format, as far as the HDR path cares.
enum class BufferFormat : std::uint8_t { rgba8, rgb10a2, rgba16f, other };
// The colour space of the display the swap chain is on, as its output reports it.
enum class DisplaySpace : std::uint8_t { sdr, hdr10, unknown };
// How the game says its own picture is encoded, by the swap chain's SetColorSpace1 (G51, D463): in SDR also where it has
// never said, which is DXGI's rule; unknown where GraceUI may have missed its word.
enum class GameSpace : std::uint8_t { unknown, sdr, hdr10 };
// ui.hdr: auto, off or on.
enum class HdrSetting : std::uint8_t { automatic, off, on };
// ui.menu.backdrop: auto (opaque in HDR), dim or opaque (D26).
enum class Backdrop : std::uint8_t { automatic, dim, opaque };
// How GraceUI's frame reaches the back buffer: drawn into it as it is, or composited from a frame of its own.
enum class HdrPath : std::uint8_t { direct, scrgb, hdr10 };

inline constexpr float kPaperWhiteDefault = 203.0f;  // nits: BT.2408's reference white
inline constexpr float kPaperWhiteMin = 80.0f;
inline constexpr float kPaperWhiteMax = 400.0f;
inline constexpr float kSrgbWhite = 80.0f;  // scRGB's 1.0, in nits

struct HdrChoice {
  HdrPath path = HdrPath::direct;
  float paper_white = kSrgbWhite;  // the nits sRGB white is drawn at
  bool hdr = false;                // the frame is drawn in HDR (the backdrop's auto, the Menu page's word)
};

// The path for a buffer's format on a display, under ui.hdr and ui.paper_white_nits, for a game's picture in `game`:
// - a 16-bit float buffer holds linear light whatever the setting (scRGB): at paper white in HDR (the display in HDR on
//   auto, or ui.hdr on), else at sRGB's own 80 nits, so that it looks as it does in SDR: an SDR display clips scRGB
//   above 1.0 (D324);
// - a 10-bit buffer holds either: on auto it is what the game says it is, whatever the display, for Windows shows an SDR
//   picture right on a display in HDR (D463), and with no word of the game's HDR10 when the display is in HDR; with
//   ui.hdr on it is HDR10; and otherwise SDR, drawn into directly;
// - an 8-bit buffer, or one of any other format, is drawn into directly.
HdrChoice hdr_choice(BufferFormat format, DisplaySpace display, GameSpace game, HdrSetting setting,
                     float paper_white) noexcept;

// ui.paper_white_nits held to 80–400; a value that is not a number is the default.
float clamp_paper_white(float nits) noexcept;

// Whether the menu's backdrop is opaque: auto is in HDR, where a bright sky behind a dimmed one shows as a blotch.
bool opaque_backdrop(Backdrop backdrop, const HdrChoice& choice) noexcept;

// One texel of GraceUI's own frame, premultiplied sRGB values from 0 to 1, or a value the composite writes.
struct Texel {
  float r = 0, g = 0, b = 0, a = 0;
};

float srgb_to_linear(float c) noexcept;
// SMPTE ST 2084: nits (0–10,000) to the signal, and back.
float pq_encode(float nits) noexcept;
float pq_decode(float signal) noexcept;
// The scale the shader takes: scRGB's paper white / 80, or HDR10's paper white in nits.
float composite_scale(const HdrChoice& choice) noexcept;
// What the composite writes for one texel, premultiplied, blended One and InvSrcAlpha over the game's pixel. The
// direct path writes the texel as it is.
Texel composite(Texel texel, const HdrChoice& choice) noexcept;
// The nits an opaque sRGB colour (0xRRGGBB) is shown at: its relative luminance times paper white (§3.14's ceiling).
float nits_of(std::uint32_t rgb, float paper_white) noexcept;

// The composite's HLSL: a full-screen triangle, and a pixel shader that does `composite` on the texel under it, with
// the scale and the path (1 scRGB, 2 HDR10) as root constants. Compiled at warm-up (vs_5_0, ps_5_0).
extern const char kCompositeHlsl[];
extern const unsigned kCompositeHlslLength;

}  // namespace grace::view
