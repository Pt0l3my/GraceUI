// SPDX-License-Identifier: MIT
// world.cpp: a panel standing in the world (world.h).
#include "grace/draw/world.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

#include "grace/draw/front.h"
#include "vec3.h"

namespace grace::draw {
namespace {

constexpr float kNearest = 0.05f;    // in front of the camera, at the least
// How far up the picture a metre upwards takes a corner, in pictures of depth 1: with this little a slide is of no help,
// and with that much it is done whole (D546).
constexpr float kSlideNone = 0.1f;
constexpr float kSlideAll = 0.45f;
constexpr float kFarthest = 1.0e6f;  // a place's numbers at most
constexpr float kBeyondMost = 2;     // a soft edge past the panel's own, in its pixels
constexpr float kLines = 1080;       // the display that kWorldPixel is for: the panel's own pixels go by its lines

bool sane(const Vec3& a) noexcept {
  return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z) && std::fabs(a.x) < kFarthest &&
         std::fabs(a.y) < kFarthest && std::fabs(a.z) < kFarthest;
}
bool is_unit(const Vec3& a) noexcept { return sane(a) && std::fabs(dot(a, a) - 1) < 0.02f; }

// `a` along the ground, of length 1; `otherwise` when it points straight up or down, or nowhere.
Vec3 level(const Vec3& a, const Vec3& up, const Vec3& otherwise) noexcept {
  const Vec3 flat = a - up * dot(a, up);
  const float l = length(flat);
  return l > 1.0e-3f ? flat * (1 / l) : otherwise;
}

// The screen on one side of the person: its middle, the way it faces, and the angle at which the camera sees it.
struct Stance {
  Vec3 middle;
  Vec3 face;
  float angle = 0;
};

Stance stance(const WorldPlace& p, const Vec3& to_faces, int side, float wide, float high) noexcept {
  Stance s;
  const Vec3 sideways = cross(p.world_up, to_faces) * static_cast<float>(side);
  s.middle = p.beside + sideways * (std::max(kWorldGap, p.radius + kWorldClear) + wide / 2) + p.world_up * high;
  s.face = level(p.faces - s.middle, p.world_up, to_faces);
  // Off its face by the ground's way and from above alike: from high over it an upright screen is as thin as from its edge.
  const Vec3 to_camera = p.camera - s.middle;
  const float far = length(to_camera);
  s.angle = far > 1.0e-3f ? std::acos(std::clamp(dot(s.face, to_camera) / far, -1.0f, 1.0f)) : 0.0f;
  return s;
}

float faded(float angle) noexcept {
  return std::clamp((kWorldGone - angle) / (kWorldGone - kWorldFull), 0.0f, 1.0f);
}

// How far a screen about `middle` goes up (less than 0: down), in metres, for its corners to lie between the display's
// lines `top` and `bottom`: as little as will do, or its middle between them when it is taller than that.
float slide(const WorldScreen& s, const Vec3& middle, const Vec3& half_across, const Vec3& half_up, float top,
            float bottom) noexcept {
  const WorldPlace& p = s.seen;
  const float lift = dot(p.world_up, p.up);        // what a metre upwards is, up the picture...
  const float deepen = dot(p.world_up, p.forward);  // ... and into it
  float highest = kWorldSlideMost;
  float lowest = -kWorldSlideMost;
  float helps = 1;  // how much of it is done: less and less as it stops being of any help, and so never a jump (D546)
  for (const float side : {-1.0f, 1.0f}) {
    for (const bool upper : {true, false}) {
      const Vec3 from = middle + half_across * side + half_up * (upper ? 1.0f : -1.0f) - p.camera;
      const float depth = dot(from, p.forward);
      const float line = (s.middle_y - (upper ? top : bottom)) / s.lens;  // where it may be at the most, one unit off
      const float per = lift - line * deepen;
      if (depth <= kNearest || per <= kSlideNone) {
        return 0;  // behind the camera, or seen from straight above or below: nothing to be done so
      }
      helps = std::min({helps, (per - kSlideNone) / (kSlideAll - kSlideNone), depth / kNearest - 1});
      const float there = (line * depth - dot(from, p.up)) / per;
      (upper ? highest : lowest) = upper ? std::min(highest, there) : std::max(lowest, there);
    }
  }
  const float by = lowest <= highest ? std::clamp(0.0f, lowest, highest) : (lowest + highest) / 2;
  return std::clamp(by, -kWorldSlideMost, kWorldSlideMost) * helps * helps;
}

// How much of the display the screen about `s.middle` takes, as a share of the most it may, by its four corners as they
// are seen: over 1, it is too large. One with a corner behind the camera is much too large.
float filled(const WorldScreen& s, const Stance& at, const Vec3& half_across, const Vec3& half_up, float most_wide,
             float most_high) noexcept {
  const WorldPlace& p = s.seen;
  float left = 1.0e9f;
  float top = 1.0e9f;
  float right = -1.0e9f;
  float bottom = -1.0e9f;
  for (const float side : {-1.0f, 1.0f}) {
    for (const float end : {-1.0f, 1.0f}) {
      const Vec3 from = at.middle + half_across * side + half_up * end - p.camera;
      const float depth = dot(from, p.forward);
      if (depth < kNearest) {
        return 2;
      }
      const float x = dot(from, p.right) * s.lens / depth;
      const float y = dot(from, p.up) * s.lens / depth;
      left = std::min(left, x);
      right = std::max(right, x);
      top = std::min(top, y);
      bottom = std::max(bottom, y);
    }
  }
  return std::max((right - left) / most_wide, (bottom - top) / most_high);
}

GraceUiDrawVert between(const GraceUiDrawVert& a, const GraceUiDrawVert& b, float t) noexcept {
  GraceUiDrawVert v{};
  v.x = a.x + (b.x - a.x) * t;
  v.y = a.y + (b.y - a.y) * t;
  v.u = a.u + (b.u - a.u) * t;
  v.v = a.v + (b.v - a.v) * t;
  for (unsigned shift = 0; shift < 32; shift += 8) {
    const float ca = static_cast<float>((a.colour >> shift) & 0xFFu);
    const float cb = static_cast<float>((b.colour >> shift) & 0xFFu);
    v.colour |= static_cast<std::uint32_t>(std::clamp(ca + (cb - ca) * t + 0.5f, 0.0f, 255.0f)) << shift;
  }
  return v;
}

// The panel's plane as the display sees it, worked out once for a whole list: each point's place is then three sums and
// one division.
struct Lens {
  explicit Lens(const WorldScreen& s) noexcept {
    const Vec3 from = s.corner - s.seen.camera;
    depth = {dot(from, s.seen.forward), dot(s.across, s.seen.forward), dot(s.down, s.seen.forward)};
    right = {dot(from, s.seen.right) * s.lens, dot(s.across, s.seen.right) * s.lens, dot(s.down, s.seen.right) * s.lens};
    up = {dot(from, s.seen.up) * s.lens, dot(s.across, s.seen.up) * s.lens, dot(s.down, s.seen.up) * s.lens};
    middle_x = s.middle_x;
    middle_y = s.middle_y;
  }
  static float at(const Vec3& v, float x, float y) noexcept { return v.x + v.y * x + v.z * y; }
  bool place(float x, float y, float& display_x, float& display_y) const noexcept {
    const float d = at(depth, x, y);
    if (!(d >= kNearest)) {
      return false;
    }
    const float per = 1 / d;
    display_x = middle_x + at(right, x, y) * per;
    display_y = middle_y - at(up, x, y) * per;
    return true;
  }
  Vec3 depth;  // each: at the panel's top left, and more for one of its pixels to the right, and downwards
  Vec3 right;
  Vec3 up;
  float middle_x = 0;
  float middle_y = 0;
};

// A triangle cut at four edges has seven corners at the most.
struct Polygon {
  std::array<GraceUiDrawVert, 8> at{};
  std::size_t count = 0;
};

// What of `in` lies on the kept side of one edge: `along` picks x or y, `keep` 1 for the greater side of `edge`.
Polygon cut(const Polygon& in, bool along_x, float edge, float keep) noexcept {
  Polygon out;
  for (std::size_t i = 0; i < in.count; ++i) {
    const GraceUiDrawVert& a = in.at[i];
    const GraceUiDrawVert& b = in.at[(i + 1) % in.count];
    const float da = ((along_x ? a.x : a.y) - edge) * keep;
    const float db = ((along_x ? b.x : b.y) - edge) * keep;
    if (da >= 0 && out.count < out.at.size()) {
      out.at[out.count++] = a;
    }
    if ((da >= 0) != (db >= 0) && out.count < out.at.size()) {
      out.at[out.count++] = between(a, b, da / (da - db));
    }
  }
  return out;
}

}  // namespace

bool valid_place(const WorldPlace& p) noexcept {
  return sane(p.camera) && sane(p.beside) && sane(p.faces) && is_unit(p.right) && is_unit(p.up) && is_unit(p.forward) &&
         is_unit(p.world_up) && std::fabs(dot(p.right, p.up)) < 0.02f && std::fabs(dot(p.right, p.forward)) < 0.02f &&
         std::fabs(dot(p.up, p.forward)) < 0.02f && p.fov_y > 0.05f && p.fov_y < 3.0f && p.height > 0.05f &&
         p.height < 100 && p.radius >= 0 && p.radius < 100 && (p.aspect == 0 || (p.aspect > 0.2f && p.aspect < 10)) &&
         (p.object_size == 0 || (p.object_size >= kWorldSizeLeast && p.object_size <= kWorldSizeMost)) &&  // not a number is never within
         p.front.count <= kFrontMost &&
         std::all_of(p.front.at.begin(), p.front.at.begin() + static_cast<std::ptrdiff_t>(p.front.count), [](const Capsule& c) {
           return sane(c.a) && sane(c.b) && c.radius >= 0.01f && c.radius <= 2;
         });
}

WorldScreen stand(const WorldPlace& place, float width, float height, float display_width, float display_height,
                  float seconds, WorldState& state, bool in_use) noexcept {
  WorldScreen screen;
  if (state.side != 0 && length(place.beside - state.beside) > kWorldAnother) {
    state = WorldState{};  // beside another: it fades in there, on the better side, and never slides across
  }
  state.beside = place.beside;
  const float step = std::clamp(seconds, 0.0f, 0.25f) / kWorldFade;
  const float picture = place.aspect > 0 ? std::min(display_height, display_width / place.aspect) : display_height;
  screen.seen = place;
  screen.lens = picture / 2 / std::tan(place.fov_y / 2);
  screen.width = width;
  screen.height = height;
  screen.middle_x = display_width / 2;
  screen.middle_y = display_height / 2;
  const float head = std::min(place.height * kWorldAtHead, kWorldHighest);
  const float away = dot(place.beside + place.world_up * head - place.camera, place.forward);
  if (away < kNearest || width < 1 || height < 1) {
    state.shown = std::max(0.0f, state.shown - step);  // the person is behind the camera
    return screen;
  }
  // One of the panel's pixels is one of the display's at the person's distance; or it is so much of the world, the
  // panel's pixels being as many more as the display has lines, until it would fill the picture.
  const float one = away / screen.lens;
  float metres =
      place.object_size > 0
          ? std::min({place.object_size * kWorldPixel * kLines / display_height, one * kWorldMostOfDisplay * picture / height,
                      one * kWorldMostOfDisplay * display_width / width})
          : std::min(one, kWorldTallest / height);
  float wide = width * metres;
  float tall = height * metres;
  float high = std::max(head, tall / 2 + kWorldGround);
  const Vec3 to_faces = level(place.faces - place.beside, place.world_up,
                              level(place.camera - place.beside, place.world_up, place.right));
  const Stance sides[2] = {stance(place, to_faces, 1, wide, high), stance(place, to_faces, -1, wide, high)};
  // Its right, as whoever stands before it and looks at it has it. The camera's own three say which way round this
  // world's axes go.
  const float hand = dot(cross(place.up, place.forward), place.right) < 0 ? -1.0f : 1.0f;
  const auto set = [&](WorldScreen& on, const Stance& at) {
    const Vec3 to_right = cross(place.world_up, at.face) * -hand;
    on.across = to_right * metres;
    on.down = place.world_up * -metres;
    on.corner = at.middle - to_right * (wide / 2) + place.world_up * (tall / 2);
  };
  // How well the camera sees each side: the angle, and much worse when its middle lies off the picture.
  float worth[2];
  bool gone_off[2];
  for (int k = 0; k < 2; ++k) {
    const Vec3 d = sides[k].middle - place.camera;
    const float depth = dot(d, place.forward);
    const bool off = depth < kNearest || std::fabs(dot(d, place.right)) * screen.lens > depth * display_width / 2 ||
                     std::fabs(dot(d, place.up)) * screen.lens > depth * display_height / 2;
    worth[k] = sides[k].angle + (off ? 1.0f : 0.0f);
    gone_off[k] = off;
  }
  // And worse where the figure before it takes more of it (D551); but a side past the picture's edge is no way out of that.
  if (place.front.count != 0 && !gone_off[0] && !gone_off[1]) {
    for (int k = 0; k < 2; ++k) {
      WorldScreen there = screen;
      there.visible = true;
      set(there, sides[k]);
      worth[k] += kWorldTaken * taken(there);
    }
  }
  if (state.side == 0) {
    state.side = worth[1] < worth[0] ? -1 : 1;
  }
  const std::size_t mine = state.side > 0 ? 0 : 1;
  if (worth[1 - mine] + kWorldBetter < worth[mine]) {
    state.better += std::clamp(seconds, 0.0f, 0.25f);
    // At once while nothing of it shows; else through a fade, once the other has been better for a while.
    state.leaving = state.leaving || state.better >= kWorldBetterFor || faded(sides[mine].angle) <= 0;
  } else {
    state.better = 0;
    state.leaving = false;
  }
  if (state.leaving) {
    state.shown = std::max(0.0f, state.shown - step);
    if (state.shown <= 0) {
      state.side = -state.side;
      state.leaving = false;
      state.better = 0;
    }
  } else {
    state.shown = std::min(1.0f, state.shown + step);
  }
  Stance now = sides[state.side > 0 ? 0 : 1];
  Vec3 across = cross(place.world_up, now.face) * -hand;
  // The screen turned towards the character has one end nearer to the camera than the person is: smaller still, until it
  // is within its most as it is seen. Each step takes what is too much; few are ever needed.
  for (int i = 0; place.object_size > 0 && i < 8; ++i) {
    const float much = filled(screen, now, across * (wide / 2), place.world_up * (tall / 2),
                              kWorldMostOfDisplay * display_width, kWorldMostOfDisplay * picture);
    if (much <= 1.001f) {
      break;
    }
    metres /= much;
    wide = width * metres;
    tall = height * metres;
    high = std::max(head, tall / 2 + kWorldGround);
    now = stance(place, to_faces, state.side > 0 ? 1 : -1, wide, high);
    across = cross(place.world_up, now.face) * -hand;
  }
  screen.angle = now.angle;
  screen.alpha = state.shown * faded(now.angle);
  state.kept_in = std::clamp(state.kept_in + (in_use ? step : -step), 0.0f, 1.0f);
  if (place.object_size > 0 && state.kept_in > 0) {
    const float margin = (display_height - picture) / 2 + kWorldMargin * picture;
    now.middle = now.middle + place.world_up * (state.kept_in * slide(screen, now.middle, across * (wide / 2),
                                                                      place.world_up * (tall / 2), margin,
                                                                      display_height - margin));
  }
  screen.across = across * metres;
  screen.down = place.world_up * -metres;
  screen.corner = now.middle - across * (wide / 2) + place.world_up * (tall / 2);
  screen.visible = screen.alpha > 0.004f;
  float left = 1.0e9f;
  float top = 1.0e9f;
  float right = -1.0e9f;
  float bottom = -1.0e9f;
  for (const float x : {0.0f, width}) {
    for (const float y : {0.0f, height}) {
      float dx = 0;
      float dy = 0;
      screen.visible = screen.visible && to_display(screen, x, y, dx, dy);
      left = std::min(left, dx);
      right = std::max(right, dx);
      top = std::min(top, dy);
      bottom = std::max(bottom, dy);
    }
  }
  // Something of it is on the display, or there is nothing to see and nothing to choose from.
  screen.visible = screen.visible && std::min(right, display_width) - std::max(left, 0.0f) >= kWorldSliver &&
                   std::min(bottom, display_height) - std::max(top, 0.0f) >= kWorldSliver;
  return screen;
}

float drawn_at(const WorldScreen& s) noexcept {
  const Vec3 middle = s.corner + s.across * (s.width / 2) + s.down * (s.height / 2);
  const float depth = dot(middle - s.seen.camera, s.seen.forward);
  return s.visible && depth > kNearest ? length(s.down) * s.lens / depth : 0.0f;
}

int letters_for(float drawn_at, int now) noexcept {
  constexpr float kUpTo = 1.09f;  // a bake serves a screen up to this much larger than it...
  constexpr float kClearly = 1.04f;  // ... and is left this much later than it is taken
  constexpr int kLast = static_cast<int>(kLetters.size()) - 1;
  int at = std::clamp(now, 0, kLast);
  if (!(drawn_at > 0)) {
    return at;
  }
  while (at < kLast && drawn_at * kClearly < kLetters[static_cast<std::size_t>(at) + 1] * kUpTo) {
    ++at;
  }
  while (at > 0 && drawn_at > kLetters[static_cast<std::size_t>(at)] * kUpTo * kClearly) {
    --at;
  }
  return at;
}

bool to_display(const WorldScreen& s, float x, float y, float& display_x, float& display_y) noexcept {
  return Lens(s).place(x, y, display_x, display_y);
}

bool from_display(const WorldScreen& s, float display_x, float display_y, float& x, float& y) noexcept {
  if (s.lens <= 0) {
    return false;
  }
  const Vec3 ray = s.seen.forward + s.seen.right * ((display_x - s.middle_x) / s.lens) +
                   s.seen.up * ((s.middle_y - display_y) / s.lens);
  const Vec3 normal = cross(s.across, s.down);
  const float towards = dot(ray, normal);
  if (std::fabs(towards) < 1.0e-12f) {
    return false;
  }
  const float t = dot(s.corner - s.seen.camera, normal) / towards;
  if (!(t > 0)) {
    return false;
  }
  const Vec3 on = s.seen.camera + ray * t - s.corner;
  x = dot(on, s.across) / dot(s.across, s.across);
  y = dot(on, s.down) / dot(s.down, s.down);
  return std::isfinite(x) && std::isfinite(y);
}

bool place_list(const abi::DrawListData& flat, const WorldScreen& screen, float display_width, float display_height,
                abi::DrawListData& out) noexcept {
  out.vertices.clear();
  out.indices.clear();
  out.commands.clear();
  out.atlas_generation = flat.atlas_generation;
  const auto give_up = [&] {
    out.vertices.clear();
    out.indices.clear();
    out.commands.clear();
    return false;
  };
  const Lens lens(screen);
  const bool fades = screen.alpha < 1.0f;
  const float beyond = flat.beyond > 0 ? std::min(flat.beyond, kBeyondMost) : 0.0f;
  const auto place_one = [&](GraceUiDrawVert v) {
    if (!lens.place(v.x, v.y, v.x, v.y)) {
      return false;
    }
    if (fades) {
      const std::uint32_t alpha = v.colour >> 24;
      const auto faded_to = static_cast<std::uint32_t>(static_cast<float>(alpha) * screen.alpha + 0.5f);
      v.colour = (v.colour & 0x00FFFFFFu) | (std::min(faded_to, 255u) << 24);
    }
    out.vertices.push_back(v);  // within the room checked before each call
    return true;
  };
  for (const GraceUiDrawCommand& command : flat.commands) {
    if (command.index_count == 0) {
      continue;
    }
    if (out.commands.size() == out.commands.capacity() ||
        out.vertices.capacity() - out.vertices.size() < command.vertex_count) {
      return give_up();
    }
    // A panel made smaller cuts its older list. At the panel's own edges there is room for the soft edge of what ends
    // there, or its border would be cut in steps (D544).
    const float clip_x0 = command.clip_x0 > 0 ? command.clip_x0 : -beyond;
    const float clip_y0 = command.clip_y0 > 0 ? command.clip_y0 : -beyond;
    const float clip_x1 = command.clip_x1 < screen.width ? command.clip_x1 : screen.width + beyond;
    const float clip_y1 = command.clip_y1 < screen.height ? command.clip_y1 : screen.height + beyond;
    GraceUiDrawCommand placed = command;
    placed.clip_x0 = 0;
    placed.clip_y0 = 0;
    placed.clip_x1 = display_width;
    placed.clip_y1 = display_height;
    placed.vertex_offset = static_cast<std::uint32_t>(out.vertices.size());
    placed.index_offset = static_cast<std::uint32_t>(out.indices.size());
    // Its vertices as they are, for the triangles that lie within its clip; a cut one's corners come after them.
    bool whole = true;  // every corner of the command within its clip, never with one that is no number
    for (std::uint32_t i = 0; i < command.vertex_count; ++i) {
      const GraceUiDrawVert& v = flat.vertices[std::size_t{command.vertex_offset} + i];
      whole = whole && v.x >= clip_x0 && v.x <= clip_x1 && v.y >= clip_y0 && v.y <= clip_y1;
      if (!place_one(v)) {
        // Beyond the camera's near side: only a point far outside the panel can be, and its triangles are cut below.
        out.vertices.push_back(GraceUiDrawVert{});
      }
    }
    // Nearly every command lies whole within its clip: its triangles are then taken as they are, all at once.
    const std::uint32_t corners_of = command.index_count - command.index_count % 3;
    if (whole) {
      if (out.indices.capacity() - out.indices.size() < corners_of) {
        return give_up();
      }
      const auto from = flat.indices.begin() + static_cast<std::ptrdiff_t>(command.index_offset);
      out.indices.insert(out.indices.end(), from, from + static_cast<std::ptrdiff_t>(corners_of));
    }
    for (std::uint32_t i = 0; !whole && i + 2 < command.index_count; i += 3) {
      bool inside = true;
      std::uint16_t corners[3];
      for (std::size_t k = 0; k < 3; ++k) {
        corners[k] = flat.indices[std::size_t{command.index_offset} + i + k];
        const GraceUiDrawVert& v = flat.vertices[std::size_t{command.vertex_offset} + corners[k]];
        inside = inside && v.x >= clip_x0 && v.x <= clip_x1 && v.y >= clip_y0 && v.y <= clip_y1;  // never with no number
      }
      if (out.indices.capacity() - out.indices.size() < 18) {
        return give_up();
      }
      if (inside) {
        for (const std::uint16_t corner : corners) {
          out.indices.push_back(corner);
        }
        continue;
      }
      Polygon shape;
      shape.count = 3;
      for (std::size_t k = 0; k < 3; ++k) {
        shape.at[k] = flat.vertices[std::size_t{command.vertex_offset} + corners[k]];
      }
      if (std::any_of(shape.at.begin(), shape.at.begin() + 3,
                      [](const GraceUiDrawVert& v) { return !std::isfinite(v.x) || !std::isfinite(v.y); })) {
        continue;
      }
      shape = cut(shape, true, clip_x0, 1);
      shape = cut(shape, true, clip_x1, -1);
      shape = cut(shape, false, clip_y0, 1);
      shape = cut(shape, false, clip_y1, -1);
      if (shape.count < 3) {
        continue;  // nothing of it is within the clip
      }
      const std::size_t first = out.vertices.size() - placed.vertex_offset;
      if (out.vertices.capacity() - out.vertices.size() < shape.count ||
          first + shape.count > abi::kCommandVerticesMax) {
        return give_up();
      }
      for (std::size_t k = 0; k < shape.count; ++k) {
        if (!place_one(shape.at[k])) {
          return give_up();
        }
      }
      for (std::size_t k = 1; k + 1 < shape.count; ++k) {
        out.indices.push_back(static_cast<std::uint16_t>(first));
        out.indices.push_back(static_cast<std::uint16_t>(first + k));
        out.indices.push_back(static_cast<std::uint16_t>(first + k + 1));
      }
    }
    placed.vertex_count = static_cast<std::uint32_t>(out.vertices.size()) - placed.vertex_offset;
    placed.index_count = static_cast<std::uint32_t>(out.indices.size()) - placed.index_offset;
    if (placed.index_count > 0) {
      out.commands.push_back(placed);
    }
  }
  return true;
}

}  // namespace grace::draw
