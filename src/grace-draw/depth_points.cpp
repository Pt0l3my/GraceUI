// SPDX-License-Identifier: MIT
// depth_points.cpp: the depth test's points and what they say (depth_points.h).
#include "grace/draw/depth_points.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "vec3.h"

namespace grace::draw {
namespace {

constexpr float kNearest = 0.1f;       // metres before the camera, at the least
constexpr float kMargin = 0.01f;       // of the display: no point this near its edge
constexpr float kPersonDeep = 0.12f;   // from a person's middle to their front
constexpr float kPersonWide = 0.18f;   // to their side, for what stands before them
constexpr std::size_t kFewest = 3;     // points that say anything by themselves
constexpr float kNearLeast = 0.001f;   // metres: no game's camera has its near distance outside these. With one of some
constexpr float kNearMost = 1.0f;      // metres, any numbers at all would fit points that are all about as far away

// How far along a ray from `from`, whose direction is `along` (of length 1), a ball begins; none: -1.
float into_ball(Vec3 from, Vec3 along, Vec3 middle, float radius) noexcept {
  const Vec3 m = from - middle;
  const float b = dot(m, along);
  const float inside = b * b - dot(m, m) + radius * radius;
  return inside < 0 ? -1.0f : -b - std::sqrt(inside);
}

// The same for a rod with round ends: its side, or one of its two ends, whichever comes first.
float into_rod(Vec3 from, Vec3 along, const Capsule& rod) noexcept {
  float first = -1;
  const auto take = [&first](float t) {
    if (t > 0 && (first < 0 || t < first)) {
      first = t;
    }
  };
  take(into_ball(from, along, rod.a, rod.radius));
  take(into_ball(from, along, rod.b, rod.radius));
  const Vec3 axis = rod.b - rod.a;
  const float length = std::sqrt(dot(axis, axis));
  if (length > 1.0e-4f) {
    const Vec3 u = axis * (1 / length);
    const Vec3 m = from - rod.a;
    const Vec3 across = along - u * dot(along, u);  // both seen from the rod's end
    const Vec3 beside = m - u * dot(m, u);
    const float a = dot(across, across);
    const float b = dot(beside, across);
    const float inside = b * b - a * (dot(beside, beside) - rod.radius * rod.radius);
    if (a > 1.0e-8f && inside >= 0) {
      const float t = (-b - std::sqrt(inside)) / a;
      if (const float s = dot(m, u) + t * dot(along, u); s >= 0 && s <= length) {
        take(t);
      }
    }
  }
  return first;
}

// The median of the first `count`, which are put in another order.
float median(std::span<float> of) noexcept {
  if (of.empty()) {
    return 0;
  }
  const auto middle = of.begin() + static_cast<std::ptrdiff_t>(of.size() / 2);
  std::nth_element(of.begin(), middle, of.end());
  return *middle;
}

bool usable(float d) noexcept { return d >= 0 && d <= 1; }  // and no NaN

}  // namespace

DepthPoints depth_points(const WorldScreen& s, float display_width, float display_height) noexcept {
  DepthPoints out;
  if (!(s.lens > 0) || !(display_width > 0) || !(display_height > 0)) {
    return out;
  }
  const WorldPlace& place = s.seen;
  const std::uint32_t rods = std::min<std::uint32_t>(place.front.count, kFrontMost);
  const Capsule person{place.beside + place.world_up * (kPersonWide), place.beside + place.world_up * place.height, kPersonWide};
  // What is known to be nearest where `p` shows, along the camera's view, and whether that is the person: a point is kept
  // if it is what it was chosen for.
  const auto keep = [&](Vec3 p, DepthPoint::On on) {
    const Vec3 to = p - place.camera;
    const float depth = dot(to, place.forward);
    if (depth < kNearest || out.count == out.at.size()) {
      return;
    }
    const float x = (s.middle_x + dot(to, place.right) * s.lens / depth) / display_width;
    const float y = (s.middle_y - dot(to, place.up) * s.lens / depth) / display_height;
    if (!(x > kMargin && x < 1 - kMargin && y > kMargin && y < 1 - kMargin)) {
      return;
    }
    const Vec3 along = to * (1 / std::sqrt(dot(to, to)));
    const float straight = dot(along, place.forward);
    float figure = -1;
    for (std::uint32_t i = 0; i < rods; ++i) {
      if (const float t = into_rod(place.camera, along, place.front.at[i]); t > 0 && (figure < 0 || t < figure)) {
        figure = t;
      }
    }
    float away = figure * straight;
    if (on == DepthPoint::On::person) {
      away = depth - kPersonDeep;
      if (figure > 0 && figure * straight < depth) {
        return;  // the player stands before them there
      }
    } else if (const float t = into_rod(place.camera, along, person); figure < 0 || (t > 0 && t < figure)) {
      return;  // and here the person before the player
    }
    if (away > kNearest) {
      out.at[out.count++] = {x, y, away, on};
    }
  };
  for (std::uint32_t i = 0; i < rods; ++i) {
    const Capsule& rod = place.front.at[i];
    for (std::size_t k = 0; k < kDepthAlong; ++k) {
      const float t = (static_cast<float>(k) + 0.5f) / static_cast<float>(kDepthAlong);
      keep(rod.a + (rod.b - rod.a) * t, DepthPoint::On::figure);
    }
  }
  for (std::size_t k = 0; k < kDepthUp; ++k) {  // from the knees to the chin, whoever it is
    const float t = 0.3f + 0.12f * static_cast<float>(k);
    keep(place.beside + place.world_up * (place.height * t), DepthPoint::On::person);
  }
  for (std::size_t row = 0; row < kDepthDown; ++row) {
    for (std::size_t column = 0; column < kDepthAcross && out.count < out.at.size(); ++column) {
      out.at[out.count++] = {(static_cast<float>(column) + 0.5f) / static_cast<float>(kDepthAcross),
                             (static_cast<float>(row) + 0.5f) / static_cast<float>(kDepthDown), 0, DepthPoint::On::grid};
    }
  }
  return out;
}

bool depth_person(const WorldScreen& s, float display_height, float& x, float& y) noexcept {
  const WorldPlace& place = s.seen;
  const Vec3 to = place.beside + place.world_up * (place.height / 2) - place.camera;
  const float depth = dot(to, place.forward);
  if (depth < kNearest || !(display_height > 0)) {
    return false;
  }
  x = dot(to, place.right) * s.lens / depth / display_height;
  y = -dot(to, place.up) * s.lens / depth / display_height;
  return true;
}

DepthFit depth_fit(const DepthPoints& points, std::span<const float> read) noexcept {
  DepthFit out;
  const std::size_t count = std::min({static_cast<std::size_t>(points.count), read.size(), points.at.size()});
  std::array<float, kDepthPoints> some{};
  // The near distance each known point says, one way and the other; the middle of them is the camera's, if they agree.
  const auto near_by = [&](bool reversed, const auto& wanted) {
    std::size_t n = 0;
    for (std::size_t i = 0; i < count; ++i) {
      const DepthPoint& p = points.at[i];
      if (p.on != DepthPoint::On::grid && wanted(p.on) && usable(read[i])) {
        some[n++] = (reversed ? read[i] : 1 - read[i]) * p.away;
      }
    }
    return n >= kFewest ? median(std::span<float>(some.data(), n)) : 0.0f;
  };
  const auto away_of = [](float d, bool reversed, float near_m) {
    const float x = reversed ? d : 1 - d;
    return x > 1.0e-7f ? near_m / x : 1.0e6f;
  };
  const auto agreeing = [&](bool reversed, float near_m, DepthPoint::On only, bool all) {
    std::uint32_t n = 0;
    for (std::size_t i = 0; i < count; ++i) {
      const DepthPoint& p = points.at[i];
      if (p.on != DepthPoint::On::grid && (all || p.on == only) && usable(read[i]) && near_m > kNearLeast && near_m < kNearMost &&
          std::fabs(away_of(read[i], reversed, near_m) - p.away) < kDepthAgree) {
        ++n;
      }
    }
    return n;
  };
  const auto everyone = [](DepthPoint::On) { return true; };
  std::size_t cells = 0;
  for (std::size_t i = 0; i < count; ++i) {
    const DepthPoint& p = points.at[i];
    out.unusable += usable(read[i]) ? 0u : 1u;
    out.known += p.on != DepthPoint::On::grid ? 1u : 0u;
    out.person += p.on == DepthPoint::On::person ? 1u : 0u;
    if (p.on == DepthPoint::On::grid && usable(read[i])) {
      some[cells++] = read[i];
    }
  }
  if (cells != 0) {
    std::sort(some.begin(), some.begin() + static_cast<std::ptrdiff_t>(cells));
    out.least = some[0];
    out.most = some[cells - 1];
    out.different = 1;
    for (std::size_t i = 1; i < cells; ++i) {
      out.different += some[i] != some[i - 1] ? 1u : 0u;
    }
  }
  const float middle = cells != 0 ? some[cells / 2] : 0;
  const auto away_at = [&](DepthPoint::On on) {
    std::size_t n = 0;
    for (std::size_t i = 0; i < count; ++i) {
      if (points.at[i].on == on) {
        some[n++] = points.at[i].away;
      }
    }
    return median(std::span<float>(some.data(), n));
  };
  out.apart_m = out.person != 0 && out.person != out.known
                    ? std::fabs(away_at(DepthPoint::On::person) - away_at(DepthPoint::On::figure))
                    : 0.0f;
  if (out.known < kFewest) {
    return out;
  }
  out.any = true;
  const float forwards = near_by(false, everyone);
  const float backwards = near_by(true, everyone);
  const std::uint32_t with_forwards = agreeing(false, forwards, DepthPoint::On::figure, true);
  const std::uint32_t with_backwards = agreeing(true, backwards, DepthPoint::On::figure, true);
  // Where both say the same, as for a picture all of one depth, the one whose near distance a camera may have.
  out.reversed = with_backwards != with_forwards ? with_backwards > with_forwards : backwards < forwards;
  out.near_m = out.reversed ? backwards : forwards;
  out.agree = std::max(with_forwards, with_backwards);
  out.person_agree = agreeing(out.reversed, out.near_m, DepthPoint::On::person, false);
  out.near_figure = near_by(out.reversed, [](DepthPoint::On on) { return on == DepthPoint::On::figure; });
  out.near_person = near_by(out.reversed, [](DepthPoint::On on) { return on == DepthPoint::On::person; });
  std::size_t n = 0;
  for (std::size_t i = 0; i < count; ++i) {
    if (points.at[i].on != DepthPoint::On::grid && usable(read[i])) {
      some[n++] = std::fabs(away_of(read[i], out.reversed, out.near_m) - points.at[i].away);
    }
  }
  out.off_m = median(std::span<float>(some.data(), n));
  out.nearest_m = away_of(out.reversed ? out.most : out.least, out.reversed, out.near_m);
  out.middle_m = away_of(middle, out.reversed, out.near_m);
  return out;
}

DepthVerdict depth_person_found(const DepthFit& fit) noexcept {
  if (fit.different < kDepthScene) {
    return DepthVerdict::no;
  }
  if (!fit.any || fit.person < kDepthPerson) {
    return DepthVerdict::unknown;
  }
  return fit.person_agree * 5 >= fit.person * 4 ? DepthVerdict::yes : DepthVerdict::no;
}

DepthVerdict depth_verdict(const DepthFit& fit) noexcept {
  if (fit.different < kDepthScene) {
    return DepthVerdict::no;
  }
  const std::uint32_t figure = fit.known - fit.person;
  if (!fit.any || figure < kDepthFigure || fit.person < kDepthPerson || fit.apart_m < kDepthApart) {
    return DepthVerdict::unknown;
  }
  return fit.near_m > kNearLeast && fit.near_m < kNearMost && (fit.agree - fit.person_agree) * 5 >= figure * 4 &&
                 fit.person_agree * 5 >= fit.person * 4
             ? DepthVerdict::yes
             : DepthVerdict::no;
}

std::size_t depth_fit_words(const DepthFit& f, char* out, std::size_t size) noexcept {
  if (out == nullptr || size == 0) {
    return 0;
  }
  const int first = std::snprintf(out, size, "%s, %.5f to %.5f with %u different depths of %zu",
                                  f.different >= kDepthScene ? "a scene" : "no scene", static_cast<double>(f.least),
                                  static_cast<double>(f.most), f.different, kDepthAcross * kDepthDown);
  std::size_t at = std::min(static_cast<std::size_t>(std::max(first, 0)), size - 1);
  if (f.unusable != 0) {
    const int more = std::snprintf(out + at, size - at, ", %u no depth at all", f.unusable);
    at = std::min(at + static_cast<std::size_t>(std::max(more, 0)), size - 1);
  }
  if (f.any) {
    const int more = std::snprintf(
        out + at, size - at,
        "; the nearest is %d; near distance %.4f m (the figure's %.4f, the person's %.4f); %u of %u known points within "
        "%.0f cm, %.0f cm off at the middle of them, the person's %u of %u, who is %.1f m from the figure in depth; the "
        "nearest of the grid %.1f m, its middle %.1f m",
        f.reversed ? 1 : 0, static_cast<double>(f.near_m), static_cast<double>(f.near_figure),
        static_cast<double>(f.near_person), f.agree, f.known, static_cast<double>(kDepthAgree * 100),
        static_cast<double>(f.off_m * 100), f.person_agree, f.person, static_cast<double>(f.apart_m), static_cast<double>(f.nearest_m),
        static_cast<double>(f.middle_m));
    at = std::min(at + static_cast<std::size_t>(std::max(more, 0)), size - 1);
  }
  return at;
}

}  // namespace grace::draw
