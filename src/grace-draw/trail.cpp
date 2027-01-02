// SPDX-License-Identifier: MIT
// trail.cpp: when a panel that stands in the world is seen (trail.h).
#include "grace/draw/trail.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace grace::draw {
namespace {

float dot(const Vec3& a, const Vec3& b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 less(const Vec3& a, const Vec3& b, float s) noexcept { return {a.x - b.x * s, a.y - b.y * s, a.z - b.z * s}; }
float mix(float a, float b, float t) noexcept { return a + (b - a) * t; }
Vec3 mix(const Vec3& a, const Vec3& b, float t) noexcept { return {mix(a.x, b.x, t), mix(a.y, b.y, t), mix(a.z, b.z, t)}; }
Vec3 unit(const Vec3& a, const Vec3& otherwise) noexcept {
  const float l = std::sqrt(dot(a, a));
  return l > 1.0e-3f ? Vec3{a.x / l, a.y / l, a.z / l} : otherwise;
}
bool far(const Vec3& a, const Vec3& b) noexcept {
  const Vec3 d = less(a, b, 1);
  return !(dot(d, d) <= kTrailCutMove * kTrailCutMove);
}

}  // namespace

WorldPlace between(const WorldPlace& a, const WorldPlace& b, float t) noexcept {
  WorldPlace p = b;
  p.camera = mix(a.camera, b.camera, t);
  p.forward = unit(mix(a.forward, b.forward, t), b.forward);
  const Vec3 right = mix(a.right, b.right, t);
  p.right = unit(less(right, p.forward, dot(right, p.forward)), b.right);
  const Vec3 up = mix(a.up, b.up, t);
  const Vec3 level = less(up, p.forward, dot(up, p.forward));
  p.up = unit(less(level, p.right, dot(level, p.right)), b.up);
  p.fov_y = mix(a.fov_y, b.fov_y, t);
  p.beside = mix(a.beside, b.beside, t);
  p.height = mix(a.height, b.height, t);
  p.radius = mix(a.radius, b.radius, t);
  p.faces = mix(a.faces, b.faces, t);
  if (a.object_size > 0 && b.object_size > 0) {
    p.object_size = mix(a.object_size, b.object_size, t);  // from or to a size kept on the display, at once
  }
  for (std::uint32_t i = 0; a.front.count == b.front.count && i < b.front.count; ++i) {  // another figure: the newest, at once
    p.front.at[i].a = mix(a.front.at[i].a, b.front.at[i].a, t);
    p.front.at[i].b = mix(a.front.at[i].b, b.front.at[i].b, t);
    p.front.at[i].radius = mix(a.front.at[i].radius, b.front.at[i].radius, t);
  }
  return p;
}

bool same_place(const WorldPlace& a, const WorldPlace& b) noexcept {
  static_assert(sizeof(WorldPlace) % sizeof(float) == 0 && alignof(WorldPlace) == alignof(float));  // nothing between
  return std::memcmp(&a, &b, sizeof a) == 0;
}

bool is_cut(const WorldPlace& a, const WorldPlace& b) noexcept {
  return dot(a.forward, b.forward) < kTrailCutTurn || dot(a.up, b.up) < kTrailCutTurn || far(a.camera, b.camera) ||
         far(a.beside, b.beside) || far(a.faces, b.faces);
}

void Trail::take(const PlacedPanel& newest) noexcept {
  const std::int64_t before = heard_us_;
  heard_us_ = newest.at_us;
  PlacedPanel& last = kept_[newest_];
  if (count_ != 0 && newest.panel == last.panel) {
    if (newest.at_us == before) {
      return;
    }
    if (newest.frame != 0 && newest.frame == last.frame) {
      last.place = newest.place;  // said twice for one of the game's frames: the later words, the same moment
      return;
    }
    const std::int64_t gap = newest.at_us - last.at_us;
    if (gap > 0 && same_place(newest.place, last.place)) {
      return;  // nothing moved: heard, and no measure of the beat, however often a mod says so (D532)
    }
    if (gap <= 0) {
      count_ = 0;  // a clock that went back: nothing before it counts
    } else if (gap > kTrailGapUs) {
      // It stood, and sets off: there until a beat ago, so that its first step is as long as those after it.
      if (need_us_ > 0) {
        PlacedPanel stood = last;
        stood.at_us = newest.at_us - static_cast<std::int64_t>(need_us_);
        keep(stood);
      }
    } else {
      const auto said = static_cast<float>(gap);
      // The first is no more than a guess: one that came late would hold the panel back for a second and more.
      const bool first = gap_us_ <= 0;
      gap_us_ = first ? std::min(said, kTrailFirstUs) : gap_us_ + (said - gap_us_) * 0.1f;
      // The next place has to be there when the last one is drawn. A single late one is a hitch: the panel holds then.
      const float need = first ? gap_us_ : std::min(said, 1.5f * gap_us_);
      need_us_ = need > need_us_ ? need : need_us_ + (need - need_us_) * 0.02f;
    }
  } else {
    count_ = 0;
    gap_us_ = need_us_ = delay_us_ = 0;
  }
  keep(newest);
}

void Trail::keep(const PlacedPanel& place) noexcept {
  newest_ = (newest_ + 1) % kept_.size();
  kept_[newest_] = place;
  count_ = std::min(count_ + 1, kept_.size());
}

bool Trail::at(std::int64_t now_us, WorldPlace& out) noexcept {
  if (count_ == 0) {
    return false;
  }
  // The delay follows the need slowly: the panel's time runs a little slower or faster for it, and never back.
  const auto passed = static_cast<float>(std::clamp<std::int64_t>(now_us - shown_us_, 0, kTrailGapUs));
  shown_us_ = now_us;
  delay_us_ = delay_us_ > 0 ? delay_us_ + std::clamp(need_us_ - delay_us_, -0.05f * passed, 0.15f * passed) : need_us_;
  const std::int64_t when = now_us - static_cast<std::int64_t>(delay_us_);
  const PlacedPanel* to = &kept_[newest_];
  for (std::size_t back = 1; back < count_ && when < to->at_us; ++back) {
    const PlacedPanel* from = &kept_[(newest_ + kept_.size() - back) % kept_.size()];
    if (when >= from->at_us) {
      const float t = static_cast<float>(when - from->at_us) / static_cast<float>(to->at_us - from->at_us);
      out = is_cut(from->place, to->place) ? (t < 0.5f ? from : to)->place : between(from->place, to->place, t);
      return true;
    }
    to = from;
  }
  out = to->place;
  return true;
}

}  // namespace grace::draw
