// SPDX-License-Identifier: MIT
// display.cpp: the display list's structure dump (display.h).
#include "grace/view/display.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace grace::view {
namespace {

// A value rounded to a whole pixel before it is printed, half to even: printf's own rounding of a half differs between
// C runtimes (glibc's and MinGW's to even, the Microsoft CRT's away from zero), and the dump must read the same on all.
double whole(float value) noexcept { return std::nearbyint(static_cast<double>(value)); }

}  // namespace

void DisplayList::insert(std::size_t at, std::initializer_list<Item> put) {
  at = std::min(at, items.size());
  items.insert(items.begin() + static_cast<std::ptrdiff_t>(at), put);
  const auto n = static_cast<std::uint32_t>(put.size());
  // A run that starts at `at` or after moves with its items; one that ended at `at` keeps what it held, and an empty
  // one stays empty.
  const auto move = [&](std::uint32_t& first, std::uint32_t& end) {
    if (first == end) {
      if (first >= at) {
        first += n;
        end += n;
      }
      return;
    }
    if (first >= at) {
      first += n;
    }
    if (end > at) {
      end += n;
    }
  };
  move(body_first, body_end);
  move(ring_first, ring_end);
  move(reveal_first, reveal_end);
  for (std::uint32_t i = 0; i < tint_count; ++i) {
    if (tints[i].item >= at) {
      tints[i].item += n;
    }
  }
}

std::string DisplayList::dump() const {
  static constexpr const char* kShape[] = {"fill", "stroke", "line", "circle", "text", "diamond", "tri", "segment",
                                           "image", "mesh", "polygon", "sprite", "polyline"};
  static constexpr const char* kFacing[] = {">", "v", "<", "^"};
  std::string out;
  char line[160];
  for (const Item& item : items) {
    std::snprintf(line, sizeof line, "%-7s %-12s %4.0f,%4.0f %4.0fx%-4.0f", kShape[static_cast<int>(item.shape)],
                  tokens::kColourName[static_cast<int>(item.colour)], whole(item.rect.x), whole(item.rect.y),
                  whole(item.rect.w), whole(item.rect.h));
    out += line;
    if (item.radius > 0) {
      std::snprintf(line, sizeof line, " r%.0f", whole(item.radius));
      out += line;
    }
    if (item.width > 0) {
      std::snprintf(line, sizeof line, " w%.0f", whole(item.width));
      out += line;
    }
    if (item.alpha != 255) {
      std::snprintf(line, sizeof line, " a%u", item.alpha);
      out += line;
    }
    if (item.clip != 0) {
      std::snprintf(line, sizeof line, " clip%u", item.clip);
      out += line;
    }
    if (item.shape == Shape::triangle || item.shape == Shape::segment) {
      out += ' ';
      out += kFacing[static_cast<int>(item.facing)];
    }
    if (item.shape == Shape::image || item.shape == Shape::sprite) {
      // Its part of its texture, in thousandths, and never the texture's id (a session's number, D304).
      std::snprintf(line, sizeof line, " uv %.0f,%.0f %.0fx%.0f", whole(item.uv.x * 1000), whole(item.uv.y * 1000),
                    whole(item.uv.w * 1000), whole(item.uv.h * 1000));
      out += line;
    }
    if (item.shape == Shape::polyline) {
      // Its counts, never its points (a camera's floats, D316).
      std::snprintf(line, sizeof line, " points %u", item.mesh_count);
      out += line;
    }
    if (item.shape == Shape::mesh || item.shape == Shape::polygon) {
      // Its counts, never its points (a camera's floats) nor its texture's id (D305).
      std::snprintf(line, sizeof line, " vertices %u triangles %u", item.mesh_count, item.index_count / 3);
      out += line;
    }
    if (item.shape == Shape::text) {
      std::snprintf(line, sizeof line, " glyphs %u \"", item.glyph_count);
      out += line;
      out.append(text, item.text_first, item.text_size);
      out += '"';
    }
    out += '\n';
  }
  return out;
}

}  // namespace grace::view
