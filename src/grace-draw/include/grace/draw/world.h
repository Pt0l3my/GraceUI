// SPDX-License-Identifier: MIT
// world.h: a panel standing in the world (G54, D519; proposal 0023): a flat list in the panel's own pixels, placed as an
// upright screen beside somebody and turned to face somewhere, seen through the game's camera as the panel's mod gave it
// (GraceUI never reads the game). One of the panel's pixels is one of the display's at the person's distance, so its
// words are as large and as sharp as on the screen, until the screen would stand higher than its most; or its mod gives
// it a size of its own in the world, and it grows and shrinks on the display as the person does (D539). It stands on the
// side of the person that the camera sees better, changes sides through a fade, and fades out as the camera comes to see
// it edge-on or from behind. Pure: no Win32, no Dear ImGui; everything here runs on the present thread, waits for nothing
// and allocates nothing once its lists have their room (invariant 10).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "grace/abi/drawlist.h"

namespace grace::draw {

struct Vec3 {
  float x = 0;
  float y = 0;
  float z = 0;
};

// A rod with round ends, in the game's metres: a part of a figure that stands before the screen (D551).
struct Capsule {
  Vec3 a;
  Vec3 b;
  float radius = 0;
};
inline constexpr std::size_t kFrontMost = 16;  // GRACEUI_FRONT_MAX
struct Front {
  std::array<Capsule, kFrontMost> at{};
  std::uint32_t count = 0;  // what lies past it is all 0
};

// What the mod says for one frame, in the game's own units, metres in all but name, with either handedness.
struct WorldPlace {
  Vec3 camera;   // where it is, and its three unit vectors
  Vec3 right;    // the display's right
  Vec3 up;       // the display's up
  Vec3 forward;  // into the picture
  float fov_y = 0;   // the picture's vertical field of view, in radians
  float aspect = 0;  // the picture's width by its height, when it has bars around it; 0: the display's own
  Vec3 world_up;     // away from the ground, a unit vector
  Vec3 beside;       // the person's feet
  float height = 0;  // the person's
  float radius = 0;  // half their width, for somebody large; 0: a person's
  Vec3 faces;        // what the screen faces: the player's character
  float object_size = 0;  // its size in the world, 1 being kWorldPixel; 0: it keeps its size on the display (D539)
  Front front;            // the figure that is seen before the screen (D551)
};

// Whether `place` can be used: every number finite and of a sane size, its vectors of length 1 and, the camera's, at right
// angles, a field of view and a height that somebody has.
bool valid_place(const WorldPlace& place) noexcept;

inline constexpr float kWorldGap = 0.45f;         // between the person's middle and the screen's near edge...
inline constexpr float kWorldClear = 0.15f;       // ... or this much clear of somebody wider than that
inline constexpr float kWorldTallest = 3.6f;      // the screen's height at most: further off it grows smaller instead
inline constexpr float kWorldGround = 0.15f;      // its lower edge above the person's feet, at the least
inline constexpr float kWorldAtHead = 0.83f;      // its middle, of the person's height...
inline constexpr float kWorldHighest = 2.2f;      // ... but beside a giant no higher than anybody looks
inline constexpr float kWorldFull = 1.134f;       // seen whole up to 65 degrees off its face...
inline constexpr float kWorldGone = 1.396f;       // ... and not at all from 80
inline constexpr float kWorldBetter = 0.21f;      // the other side has to be 12 degrees better...
inline constexpr float kWorldTaken = 1.8f;        // ... a quarter of it behind the figure counting as 26 (D551)...
inline constexpr float kWorldBetterFor = 1.0f;    // ... for a second before it changes sides
inline constexpr float kWorldFade = 0.15f;        // seconds from nothing to all of it
inline constexpr float kWorldSliver = 24.0f;      // pixels of it on the display, across and down, at least to be seen
inline constexpr float kWorldAnother = 1.5f;      // nobody moves this far in a frame: it stands beside somebody else now

// A screen of a fixed size in the world (object_size, D539). At 100 % one of the panel's pixels, at 1080 lines, is this
// many metres: what it was at a talk's distance before (5.5 m, seen with 48 degrees), less a quarter (the owner,
// 2027-01-01: "make the default size the current's 75%").
inline constexpr float kWorldPixel = 0.0034f;
inline constexpr float kWorldSizeLeast = 0.25f;
inline constexpr float kWorldSizeMost = 4.0f;
inline constexpr float kWorldMostOfDisplay = 0.9f;  // close by it grows no larger than this much of the picture
inline constexpr float kWorldMargin = 0.02f;      // in use it is kept this much of the picture's height within it...
inline constexpr float kWorldSlideMost = 2.0f;    // ... by sliding up or down, metres at most

// What is kept of one panel between frames, the present thread's own.
struct WorldState {
  int side = 0;          // 1 or -1 once it stands
  bool leaving = false;  // fading out to change sides
  float better = 0;      // how long the other side has been better, in seconds
  float shown = 0;       // 0 to 1: how far it has faded in
  float kept_in = 0;     // 0 to 1: how far it is slid into the picture, as it comes into use and goes out of it
  Vec3 beside;           // where the person stood in the last frame
};

// The screen as it stands in one frame.
struct WorldScreen {
  bool visible = false;
  float alpha = 0;      // of everything on it
  float angle = 0;      // between its face and the camera, in radians
  Vec3 corner;          // the panel's top left
  Vec3 across;          // one of the panel's pixels to its right
  Vec3 down;            // and downwards
  WorldPlace seen;      // the camera it is seen through
  float lens = 0;       // the display's pixels to one of depth
  float middle_x = 0;   // the picture's middle
  float middle_y = 0;
  float width = 0;      // the panel's own size
  float height = 0;
};

// Where the panel, `width` by `height` of its own pixels, stands in this frame, `seconds` after the last one. `in_use`:
// it holds input; one of a fixed size in the world is then slid up or down just so far that it is seen whole.
WorldScreen stand(const WorldPlace& place, float width, float height, float display_width, float display_height,
                  float seconds, WorldState& state, bool in_use = false) noexcept;

// The sizes a list's letters are baked at for a screen in the world, of the menu's own (D544): the first is the large one,
// drawn between the display's pixels (D523), for a screen seen near its own size; each other is for one seen about that
// small, where the large letters would lose strokes between the display's pixels.
inline constexpr std::array<float, 4> kLetters = {1.0f, 0.71f, 0.5f, 0.35f};
// The display's pixels to one of the panel's, down its middle: 0 for a screen nobody sees.
float drawn_at(const WorldScreen& screen) noexcept;
// Which of them a screen drawn that large takes, having `now`: another only once it is clearly nearer to it, so that no
// breath of the camera's changes them back and forth.
int letters_for(float drawn_at, int now) noexcept;

// One of the panel's points on the display: false if it lies behind the camera.
bool to_display(const WorldScreen& screen, float x, float y, float& display_x, float& display_y) noexcept;
// And back: the panel's point under one of the display's, for the pointer. False if the ray never meets the screen.
bool from_display(const WorldScreen& screen, float display_x, float display_y, float& x, float& y) noexcept;

// `flat`, in the panel's own pixels, as the display sees it on `screen`, into `out`, in the display's pixels: each
// triangle cut at its command's clip and at the panel's own size first, since a tilted clip is no rectangle any more, and
// its commands' clips the whole display. A triangle with a corner that is no number is left out. `out` keeps to the room its vectors have: false, with `out` empty, for a list that needs more.
bool place_list(const abi::DrawListData& flat, const WorldScreen& screen, float display_width, float display_height,
                abi::DrawListData& out) noexcept;

}  // namespace grace::draw
