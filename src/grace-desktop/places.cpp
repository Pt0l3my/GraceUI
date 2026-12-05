// SPDX-License-Identifier: MIT
// places.cpp: the windows' remembered places (G46, proposal 0019 §6): see places.h. The file's lines:
//
//   # comments and blank lines
//   area <x> <y> <w> <h>
//   window <mod id> <key> <x> <y> <w> <h>
//
// x and y fractions from 0 to 1, w and h pixels at scale 1 from 1 to 16384, written with four places.
#include "grace/desktop/places.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace grace::desktop {

namespace {

constexpr float kSideMax = 16384;

// The next field of a line, past spaces and tabs.
std::string_view field(std::string_view& line) noexcept {
  std::size_t at = 0;
  while (at < line.size() && (line[at] == ' ' || line[at] == '\t')) {
    ++at;
  }
  std::size_t end = at;
  while (end < line.size() && line[end] != ' ' && line[end] != '\t') {
    ++end;
  }
  const std::string_view out = line.substr(at, end - at);
  line = line.substr(end);
  return out;
}

// A plain decimal: digits, at most one point, no sign, exponent or spaces; at most 12 bytes.
bool number(std::string_view text, float& out) noexcept {
  if (text.empty() || text.size() > 12) {
    return false;
  }
  bool point = false;
  bool digits = false;
  double value = 0;
  double place = 1;
  for (const char c : text) {
    if (c == '.') {
      if (point) {
        return false;
      }
      point = true;
    } else if (c >= '0' && c <= '9') {
      digits = true;
      if (point) {
        place /= 10;
        value += (c - '0') * place;
      } else {
        value = value * 10 + (c - '0');
      }
    } else {
      return false;
    }
  }
  if (!digits) {
    return false;
  }
  out = static_cast<float>(value);
  return std::isfinite(out);
}

bool four(std::string_view& line, Place& out) noexcept {
  return number(field(line), out.x) && number(field(line), out.y) && number(field(line), out.w) &&
         number(field(line), out.h) && field(line).empty() && valid_place(out);
}

void put(std::string& out, float value) {
  char buffer[32];
  const int n = std::snprintf(buffer, sizeof buffer, "%.4f", static_cast<double>(value));
  if (n > 0) {
    out.append(buffer, static_cast<std::size_t>(n));
  }
}

}  // namespace

bool valid_mod_id(std::string_view id) noexcept {
  if (id.empty() || id.size() > kModIdBytes) {
    return false;
  }
  return std::all_of(id.begin(), id.end(),
                     [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'; });
}

bool valid_place(const Place& p) noexcept {
  const auto fraction = [](float v) { return std::isfinite(v) && v >= 0 && v <= 1; };
  const auto side = [](float v) { return std::isfinite(v) && v >= 1 && v <= kSideMax; };
  return fraction(p.x) && fraction(p.y) && side(p.w) && side(p.h);
}

void Places::clear() noexcept {
  count_ = 0;
  has_area_ = false;
  area_ = Place{};
}

bool Places::parse(std::string_view text) noexcept {
  clear();
  if (text.size() > kMaxPlacesFile) {
    return false;
  }
  std::size_t windows = 0;
  std::string_view rest = text;
  while (!rest.empty()) {
    const std::size_t end = rest.find('\n');
    std::string_view line = rest.substr(0, end);
    rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
    if (!line.empty() && line.back() == '\r') {
      line.remove_suffix(1);
    }
    const std::string_view word = field(line);
    if (word.empty() || word.front() == '#') {
      continue;
    }
    if (word == "area") {
      Place p;
      if (four(line, p)) {
        set_area(p);
      }
    } else if (word == "window") {
      if (++windows > kMaxPlaces) {
        clear();
        return false;
      }
      const std::string_view mod = field(line);
      const std::string_view key = field(line);
      Place p;
      if (valid_mod_id(mod) && valid_key(key) && four(line, p)) {
        set(mod, key, p);
      }
    }
  }
  return true;
}

std::string Places::write() const {
  std::string out = "# GraceUI's windows (G46): where the player left them. Ids, keys and numbers only.\n";
  const auto line = [&](const Place& p) {
    out += ' ';
    put(out, p.x);
    out += ' ';
    put(out, p.y);
    out += ' ';
    put(out, p.w);
    out += ' ';
    put(out, p.h);
    out += '\n';
  };
  if (has_area_) {
    out += "area";
    line(area_);
  }
  for (std::size_t i = 0; i < count_; ++i) {
    const Entry& e = entries_[i];
    out += "window ";
    out.append(e.mod.data(), e.mod_length);
    out += ' ';
    out.append(e.key.data(), e.key_length);
    line(e.place);
  }
  return out;
}

bool Places::find(std::string_view mod, std::string_view key, Place& out) const noexcept {
  for (std::size_t i = 0; i < count_; ++i) {
    const Entry& e = entries_[i];
    if (std::string_view(e.mod.data(), e.mod_length) == mod && std::string_view(e.key.data(), e.key_length) == key) {
      out = e.place;
      return true;
    }
  }
  return false;
}

bool Places::set(std::string_view mod, std::string_view key, const Place& place) noexcept {
  if (!valid_mod_id(mod) || !valid_key(key) || !valid_place(place)) {
    return false;
  }
  for (std::size_t i = 0; i < count_; ++i) {
    Entry& e = entries_[i];
    if (std::string_view(e.mod.data(), e.mod_length) == mod && std::string_view(e.key.data(), e.key_length) == key) {
      e.place = place;
      return true;
    }
  }
  if (count_ == kMaxPlaces) {
    return false;
  }
  Entry& e = entries_[count_++];
  std::copy(mod.begin(), mod.end(), e.mod.begin());
  e.mod_length = mod.size();
  std::copy(key.begin(), key.end(), e.key.begin());
  e.key_length = key.size();
  e.place = place;
  return true;
}

bool Places::area(Place& out) const noexcept {
  if (!has_area_) {
    return false;
  }
  out = area_;
  return true;
}

void Places::set_area(const Place& place) noexcept {
  if (valid_place(place)) {
    area_ = place;
    has_area_ = true;
  }
}

Place place_of(const Rect& c, const Rect& client, float scale) noexcept {
  const float s = std::isfinite(scale) && scale > 0 ? scale : 1.0f;
  Place p;
  p.x = c.w > 0 ? std::clamp((client.x - c.x) / c.w, 0.0f, 1.0f) : 0;
  p.y = c.h > 0 ? std::clamp((client.y - c.y) / c.h, 0.0f, 1.0f) : 0;
  p.w = std::clamp(client.w / s, 1.0f, kSideMax);
  p.h = std::clamp(client.h / s, 1.0f, kSideMax);
  return p;
}

Desktop::Placed placed_from(const Place& place, const Rect& c, float scale) noexcept {
  const float s = std::isfinite(scale) && scale > 0 ? scale : 1.0f;
  Desktop::Placed out;
  if (!valid_place(place)) {
    return out;
  }
  out.given = true;
  out.x = std::round(place.x * c.w);
  out.y = std::round(place.y * c.h);
  out.w = std::clamp(std::round(place.w * s), 1.0f, kSideMax);
  out.h = std::clamp(std::round(place.h * s), 1.0f, kSideMax);
  return out;
}

Place area_place_of(const Rect& area, float display_w, float display_h, float scale) noexcept {
  return place_of(Rect{0, 0, display_w, display_h}, area, scale);
}

Rect area_from(const Place& place, float display_w, float display_h, float scale) noexcept {
  const Desktop::Placed p = placed_from(place, Rect{0, 0, display_w, display_h}, scale);
  return Rect{p.x, p.y, p.w, p.h};
}

}  // namespace grace::desktop
