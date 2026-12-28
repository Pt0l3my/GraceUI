// SPDX-License-Identifier: MIT
// trail.cpp: when a panel that stands in the world is seen (trail.h).
#include "grace/draw/trail.h"

#include <algorithm>
#include <cmath>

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
  return p;
}

bool is_cut(const WorldPlace& a, const WorldPlace& b) noexcept {
  return dot(a.forward, b.forward) < kTrailCutTurn || dot(a.up, b.up) < kTrailCutTurn || far(a.camera, b.camera) ||
         far(a.beside, b.beside) || far(a.faces, b.faces);
}

void Trail::take(const PlacedPanel& newest) noexcept {
  const std::int64_t before = heard_us_;
  heard_us_ = newest.at_us;
  PlacedPanel& last = kept_[newest_];
  std::int64_t stood_us = newest.at_us;
  if (count_ != 0 && newest.panel == last.panel) {
    if (newest.at_us == before) {
      return;
    }
    if (newest.frame != 0 && newest.frame == last.frame) {
      last.place = newest.place;  // said twice for one of the game's frames: the later words, the same moment
      return;
    }
    const std::int64_t gap = newest.at_us - said_us_;
    if (gap <= 0) {
      count_ = 0;  // a clock that went back: nothing before it counts
    } else if (gap <= kTrailGapUs) {
      const auto said = static_cast<float>(gap);
      gap_us_ = gap_us_ > 0 ? gap_us_ + (said - gap_us_) * 0.1f : said;
      if (last.frame != 0 && newest.frame > last.frame) {
        // As many frames after the last as the mod counts, drawn a little towards when it was said, so that the two
        // never part; and never further from that than a frame, which is as old as a reading can be.
        const auto frames = static_cast<float>(newest.frame - last.frame);
        frame_us_ = frame_us_ > 0 ? frame_us_ + (said / frames - frame_us_) * std::min(0.5f, 0.04f * frames) : said / frames;
        frames_ = frames_ > 0 ? frames_ + (frames - frames_) * 0.1f : frames;
        if (frames_ >= kTrailSkips) {
          const float off = (static_cast<float>(last.at_us - newest.at_us) + frames * frame_us_) * 0.92f;
          stood_us += static_cast<std::int64_t>(std::clamp(off, -frame_us_, frame_us_));
          stood_us = std::max(stood_us, last.at_us + 1);
        }
      }
      // The next place has to be there when the last one's moment is drawn. A single late one is a hitch: it holds then.
      const float need = std::min(static_cast<float>(newest.at_us - last.at_us), 1.5f * gap_us_);
      need_us_ = need > need_us_ ? need : need_us_ + (need - need_us_) * 0.02f;
    }
  } else {
    count_ = 0;
    gap_us_ = frame_us_ = frames_ = need_us_ = delay_us_ = 0;
  }
  said_us_ = newest.at_us;
  newest_ = (newest_ + 1) % kept_.size();
  kept_[newest_] = newest;
  kept_[newest_].at_us = stood_us;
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
