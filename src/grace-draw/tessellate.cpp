// SPDX-License-Identifier: MIT
// tessellate.cpp: the display list as ABI 1's draw list (tessellate.h).
#include "grace/draw/tessellate.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace grace::draw {
namespace {

using view::Item;
using view::Rect;
using view::Shape;

constexpr float kFringe = 1.0f;          // the anti-aliasing fringe's width, in the display's pixels
constexpr std::uint32_t kMaxVertices = 65536;  // a command's vertices (D76)
constexpr int kMaxArc = 12;              // segments a quarter circle takes at most
constexpr float kPi = 3.14159265358979f;

struct Point {
  float x;
  float y;
};

class Writer {
 public:
  Writer(abi::DrawListData& out, const Atlas& atlas, float dx, float dy) : out_(out), atlas_(atlas), dx_(dx), dy_(dy) {}

  // Starts the vertices of a shape of `count` vertices: a new command if the texture or clip changes, or if the
  // command would pass its vertex bound.
  std::uint32_t begin(std::uint32_t count, std::uint64_t texture, const Rect& clip) {
    const bool same = !out_.commands.empty() && out_.commands.back().texture == texture &&
                      out_.commands.back().clip_x0 == clip.x + dx_ && out_.commands.back().clip_y0 == clip.y + dy_ &&
                      out_.commands.back().clip_x1 == clip.right() + dx_ &&
                      out_.commands.back().clip_y1 == clip.bottom() + dy_ &&
                      out_.commands.back().vertex_count + count <= kMaxVertices;
    if (!same) {
      GraceUiDrawCommand command{};
      command.clip_x0 = clip.x + dx_;
      command.clip_y0 = clip.y + dy_;
      command.clip_x1 = clip.right() + dx_;
      command.clip_y1 = clip.bottom() + dy_;
      command.texture = texture;
      command.vertex_offset = static_cast<std::uint32_t>(out_.vertices.size());
      command.index_offset = static_cast<std::uint32_t>(out_.indices.size());
      out_.commands.push_back(command);
    }
    GraceUiDrawCommand& command = out_.commands.back();
    const std::uint32_t base = command.vertex_count;
    command.vertex_count += count;
    return base;  // the shape's first vertex, relative to its command
  }
  void vertex(float x, float y, std::uint32_t colour, float u, float v) {
    out_.vertices.push_back(GraceUiDrawVert{x + dx_, y + dy_, u, v, colour});
  }
  void solid(float x, float y, std::uint32_t colour) { vertex(x, y, colour, atlas_.white_u, atlas_.white_v); }
  void triangle(std::uint32_t a, std::uint32_t b, std::uint32_t c) {
    out_.indices.push_back(static_cast<std::uint16_t>(a));
    out_.indices.push_back(static_cast<std::uint16_t>(b));
    out_.indices.push_back(static_cast<std::uint16_t>(c));
    out_.commands.back().index_count += 3;
  }
  std::uint64_t solid_texture() const { return atlas_.texture; }

 private:
  abi::DrawListData& out_;
  const Atlas& atlas_;
  float dx_;
  float dy_;
};

int arc_segments(float radius) {
  return std::clamp(static_cast<int>(std::ceil(radius / 2.0f)), 2, kMaxArc);
}

// A rectangle's outline as a convex polygon, clockwise on the display, its corners rounded by `radius`.
int outline(const Rect& r, float radius, std::array<Point, 4 * (kMaxArc + 1)>& points) {
  radius = std::min({radius, r.w / 2, r.h / 2});
  if (radius < 0.5f) {
    points[0] = {r.x, r.y};
    points[1] = {r.right(), r.y};
    points[2] = {r.right(), r.bottom()};
    points[3] = {r.x, r.bottom()};
    return 4;
  }
  const int n = arc_segments(radius);
  const Point centres[4] = {{r.right() - radius, r.y + radius},
                            {r.right() - radius, r.bottom() - radius},
                            {r.x + radius, r.bottom() - radius},
                            {r.x + radius, r.y + radius}};
  int count = 0;
  // A point on the last one is left out: where the radius is half the side, two corners' arcs meet in one point, and
  // an edge of no length would give its neighbours a doubled offset (a ring, a pill, D277's review).
  const auto near = [](Point a, Point b) { return std::fabs(a.x - b.x) < 0.01f && std::fabs(a.y - b.y) < 0.01f; };
  for (int corner = 0; corner < 4; ++corner) {
    const float start = -kPi / 2 + static_cast<float>(corner) * kPi / 2;
    for (int i = 0; i <= n; ++i) {
      const float a = start + (kPi / 2) * static_cast<float>(i) / static_cast<float>(n);
      const Point p{centres[corner].x + radius * std::cos(a), centres[corner].y + radius * std::sin(a)};
      if (count > 0 && near(points[static_cast<std::size_t>(count - 1)], p)) {
        continue;
      }
      points[static_cast<std::size_t>(count++)] = p;
    }
  }
  if (count > 1 && near(points[static_cast<std::size_t>(count - 1)], points[0])) {
    --count;
  }
  return count;
}

// Each point's outward normal, averaged from its two edges, scaled to keep an offset of 1 along both.
template <std::size_t N>
void normals(const std::array<Point, N>& p, int count, std::array<Point, N>& out) {
  for (int i = 0; i < count; ++i) {
    const Point& prev = p[static_cast<std::size_t>((i + count - 1) % count)];
    const Point& here = p[static_cast<std::size_t>(i)];
    const Point& next = p[static_cast<std::size_t>((i + 1) % count)];
    const auto edge_normal = [](const Point& a, const Point& b) {
      const float dx = b.x - a.x;
      const float dy = b.y - a.y;
      const float len = std::sqrt(dx * dx + dy * dy);
      return len > 0 ? Point{dy / len, -dx / len} : Point{0, 0};
    };
    const Point n0 = edge_normal(prev, here);
    const Point n1 = edge_normal(here, next);
    Point n{(n0.x + n1.x) / 2, (n0.y + n1.y) / 2};
    const float d2 = n.x * n.x + n.y * n.y;
    if (d2 > 1e-6f) {
      const float k = std::min(1.0f / d2, 4.0f);
      n = {n.x * k, n.y * k};
    }
    out[static_cast<std::size_t>(i)] = n;
  }
}

// A filled convex polygon: its body opaque, and a fringe from its edge to nothing.
template <std::size_t N>
void fill_convex(Writer& w, const std::array<Point, N>& p, int count, std::uint32_t colour, const Rect& clip,
                 float fringe) {
  std::array<Point, N> n{};
  normals(p, count, n);
  const std::uint32_t clear = colour & 0x00FFFFFFu;
  const auto c = static_cast<std::uint32_t>(count);
  const std::uint32_t base = w.begin(2 * c, w.solid_texture(), clip);
  for (int i = 0; i < count; ++i) {
    const Point& q = p[static_cast<std::size_t>(i)];
    const Point& m = n[static_cast<std::size_t>(i)];
    w.solid(q.x - m.x * fringe * 0.5f, q.y - m.y * fringe * 0.5f, colour);
  }
  for (int i = 0; i < count; ++i) {
    const Point& q = p[static_cast<std::size_t>(i)];
    const Point& m = n[static_cast<std::size_t>(i)];
    w.solid(q.x + m.x * fringe * 0.5f, q.y + m.y * fringe * 0.5f, clear);
  }
  for (std::uint32_t i = 1; i + 1 < c; ++i) {
    w.triangle(base, base + i, base + i + 1);
  }
  for (std::uint32_t i = 0; i < c; ++i) {
    const std::uint32_t j = (i + 1) % c;
    w.triangle(base + i, base + c + i, base + c + j);
    w.triangle(base + i, base + c + j, base + j);
  }
}

// A picture cut to a convex polygon (a graph's node face, a row's step picture, D371): `texture` over the rectangle `r`
// from its part `uv`, each point's place in it by where the point lies in `r`, white in `colour`'s alpha; a fringe from
// its edge to nothing, its texels those of the edge's own (clamped to the part, so that no neighbour's colour comes in).
template <std::size_t N>
void fill_textured(Writer& w, const std::array<Point, N>& p, int count, const Rect& r, const Rect& uv,
                   std::uint64_t texture, std::uint32_t colour, const Rect& clip, float fringe) {
  std::array<Point, N> n{};
  normals(p, count, n);
  const std::uint32_t clear = colour & 0x00FFFFFFu;
  const auto c = static_cast<std::uint32_t>(count);
  const std::uint32_t base = w.begin(2 * c, texture, clip);
  const auto u_of = [&](float x) { return uv.x + std::clamp((x - r.x) / std::max(r.w, 1e-3f), 0.0f, 1.0f) * uv.w; };
  const auto v_of = [&](float y) { return uv.y + std::clamp((y - r.y) / std::max(r.h, 1e-3f), 0.0f, 1.0f) * uv.h; };
  for (int i = 0; i < count; ++i) {
    const Point& q = p[static_cast<std::size_t>(i)];
    const Point& m = n[static_cast<std::size_t>(i)];
    const float x = q.x - m.x * fringe * 0.5f;
    const float y = q.y - m.y * fringe * 0.5f;
    w.vertex(x, y, colour, u_of(x), v_of(y));
  }
  for (int i = 0; i < count; ++i) {
    const Point& q = p[static_cast<std::size_t>(i)];
    const Point& m = n[static_cast<std::size_t>(i)];
    w.vertex(q.x + m.x * fringe * 0.5f, q.y + m.y * fringe * 0.5f, clear, u_of(q.x), v_of(q.y));
  }
  for (std::uint32_t i = 1; i + 1 < c; ++i) {
    w.triangle(base, base + i, base + i + 1);
  }
  for (std::uint32_t i = 0; i < c; ++i) {
    const std::uint32_t j = (i + 1) % c;
    w.triangle(base + i, base + c + i, base + c + j);
    w.triangle(base + i, base + c + j, base + j);
  }
}

// A closed outline `width` wide, inside the polygon's edge, with a fringe on both sides.
template <std::size_t N>
void stroke_convex(Writer& w, const std::array<Point, N>& p, int count, float width, std::uint32_t colour,
                   const Rect& clip, float fringe) {
  std::array<Point, N> n{};
  normals(p, count, n);
  const std::uint32_t clear = colour & 0x00FFFFFFu;
  const auto c = static_cast<std::uint32_t>(count);
  const std::uint32_t base = w.begin(4 * c, w.solid_texture(), clip);
  const float body = std::max(width - fringe, 0.0f);
  // Four rings, outermost first: clear at +half a fringe, solid at -half, solid at -(half + body), clear at -(width).
  const float offsets[4] = {fringe * 0.5f, -fringe * 0.5f, -fringe * 0.5f - body, -width - fringe * 0.5f};
  const std::uint32_t colours[4] = {clear, colour, colour, clear};
  for (int ring = 0; ring < 4; ++ring) {
    for (int i = 0; i < count; ++i) {
      const Point& q = p[static_cast<std::size_t>(i)];
      const Point& m = n[static_cast<std::size_t>(i)];
      w.solid(q.x + m.x * offsets[ring], q.y + m.y * offsets[ring], colours[ring]);
    }
  }
  for (std::uint32_t ring = 0; ring < 3; ++ring) {
    for (std::uint32_t i = 0; i < c; ++i) {
      const std::uint32_t j = (i + 1) % c;
      const std::uint32_t a = base + ring * c;
      const std::uint32_t b = base + (ring + 1) * c;
      w.triangle(a + i, b + i, b + j);
      w.triangle(a + i, b + j, a + j);
    }
  }
}

void quad(Writer& w, float x0, float y0, float x1, float y1, std::uint32_t colour, const Rect& clip) {
  const std::uint32_t base = w.begin(4, w.solid_texture(), clip);
  w.solid(x0, y0, colour);
  w.solid(x1, y0, colour);
  w.solid(x1, y1, colour);
  w.solid(x0, y1, colour);
  w.triangle(base, base + 1, base + 2);
  w.triangle(base, base + 2, base + 3);
}

}  // namespace

Stats tessellate(const view::DisplayList& list, const tokens::Palette& palette, const Atlas& atlas,
                 abi::DrawListData& out, float offset_x, float offset_y, float askew) {
  out.vertices.clear();
  out.indices.clear();
  out.commands.clear();
  out.atlas_generation = list.generation;
  Writer w(out, atlas, offset_x, offset_y);
  // One of the display's pixels in the list's (D544): what a soft edge is wide, and a line at the least. A shape smaller
  // than its soft edge would be turned inside out: there it is as wide as the shape, or one, as it always was.
  const float pixel = askew > 0 ? std::max(askew, 1.0f) * kFringe : kFringe;
  const auto soft = [pixel](float smallest) { return std::min(pixel, std::max(kFringe, smallest)); };
  static const Rect kNoClip{0, 0, 1e6f, 1e6f};
  std::array<Point, 4 * (kMaxArc + 1)> points{};
  Stats stats;
  out.beyond = askew > 0 ? pixel / 2 : 0.0f;
  out.body_first = 0;
  out.body_end = 0;
  out.ring_first = 0;
  out.ring_end = 0;
  out.reveal_first = 0;
  out.reveal_end = 0;
  out.reveal_serial = list.reveal_serial;
  const bool body = list.body_end > list.body_first;
  const bool ring = list.ring_end > list.ring_first;
  const bool reveal = list.reveal_end > list.reveal_first;
  out.tint_count = std::min<std::uint32_t>(list.tint_count, static_cast<std::uint32_t>(abi::DrawListData::kTints));
  for (std::uint32_t t = 0; t < out.tint_count; ++t) {
    out.tints[t] = {0, 0, list.tints[t].born_ms};
  }
  // The page body's, the focus ring's, what just opened's and each tint's first and end vertices, as their items
  // begin and end (D272, D325); a run that ends with the list ends at its last vertex.
  const auto mark = [&](std::uint32_t index, std::uint32_t at) {
    if (body && index == list.body_first) {
      out.body_first = at;
    }
    if (body && index == list.body_end) {
      out.body_end = at;
    }
    if (ring && index == list.ring_first) {
      out.ring_first = at;
    }
    if (ring && index == list.ring_end) {
      out.ring_end = at;
    }
    if (reveal && index == list.reveal_first) {
      out.reveal_first = at;
    }
    if (reveal && index == list.reveal_end) {
      out.reveal_end = at;
    }
    for (std::uint32_t t = 0; t < out.tint_count; ++t) {
      if (index == list.tints[t].item) {
        out.tints[t].first = at;
      }
      if (index == list.tints[t].item + 1) {
        out.tints[t].end = at;
      }
    }
  };
  std::uint32_t index = 0;
  for (const Item& item : list.items) {
    const auto at = static_cast<std::uint32_t>(out.vertices.size());
    mark(index, at);
    ++index;
    const Rect& clip = item.clip < list.clips.size() ? list.clips[item.clip] : kNoClip;
    const std::uint32_t colour = pack(tokens::colour(palette, item.colour), item.alpha);
    // A segment's rectangle is its bounding box, flat for a level or upright one (D277).
    if ((colour >> 24) == 0 || (item.shape != Shape::segment && (item.rect.w <= 0 || item.rect.h <= 0))) {
      continue;  // nothing to draw
    }
    // Wholly outside its clip (a long page's rows above or below the view): nothing of it would show, so no vertex is
    // spent on it. A stroke's width reaches past its rectangle, hence the margin.
    const float margin = std::max(item.width, pixel) + pixel;
    if (item.rect.right() + margin < clip.x || item.rect.x - margin > clip.right() ||
        item.rect.bottom() + margin < clip.y || item.rect.y - margin > clip.bottom()) {
      continue;
    }
    ++stats.items;
    const Rect& r = item.rect;
    switch (item.shape) {
      case Shape::fill: {
        if (item.radius < 0.5f && askew <= 0) {
          quad(w, r.x, r.y, r.right(), r.bottom(), colour, clip);
        } else {
          const int count = outline(r, item.radius, points);
          fill_convex(w, points, count, colour, clip, soft(std::min(r.w, r.h) * 0.9f));  // its corners' reach further
        }
        break;
      }
      case Shape::stroke: {
        const int count = outline(r, item.radius, points);
        stroke_convex(w, points, count, std::max(item.width, pixel), colour, clip, pixel);
        break;
      }
      case Shape::line: {
        // A hairline snapped to whole device pixels: crisp at any scale. Askew, one of the display's at the least.
        const float x0 = std::round(r.x);
        const float y0 = std::floor(r.y);
        const float h = std::max(pixel, std::round(r.h));
        if (askew > 0) {
          const int count = outline(Rect{x0, y0, std::round(r.right()) - x0, h}, 0, points);
          fill_convex(w, points, count, colour, clip, pixel);
        } else {
          quad(w, x0, y0, std::round(r.right()), y0 + h, colour, clip);
        }
        break;
      }
      case Shape::circle: {
        const float radius = std::min(r.w, r.h) / 2;
        const Point centre{r.x + r.w / 2, r.y + r.h / 2};
        const int count = std::clamp(static_cast<int>(std::ceil(radius * 2)), 12, 4 * kMaxArc);
        for (int i = 0; i < count; ++i) {
          const float a = 2 * kPi * static_cast<float>(i) / static_cast<float>(count);
          points[static_cast<std::size_t>(i)] = {centre.x + radius * std::cos(a), centre.y + radius * std::sin(a)};
        }
        fill_convex(w, points, count, colour, clip, soft(radius));
        break;
      }
      case Shape::diamond: {
        points[0] = {r.x + r.w / 2, r.y};
        points[1] = {r.right(), r.y + r.h / 2};
        points[2] = {r.x + r.w / 2, r.bottom()};
        points[3] = {r.x, r.y + r.h / 2};
        stroke_convex(w, points, 4, std::max(item.width, pixel), colour, clip, pixel);
        break;
      }
      case Shape::triangle: {
        // Clockwise on the display, as fill_convex's normals need.
        switch (item.facing) {
          case view::Facing::right:
            points[0] = {r.x, r.y};
            points[1] = {r.right(), r.y + r.h / 2};
            points[2] = {r.x, r.bottom()};
            break;
          case view::Facing::down:
            points[0] = {r.x, r.y};
            points[1] = {r.right(), r.y};
            points[2] = {r.x + r.w / 2, r.bottom()};
            break;
          case view::Facing::left:
            points[0] = {r.right(), r.y};
            points[1] = {r.right(), r.bottom()};
            points[2] = {r.x, r.y + r.h / 2};
            break;
          case view::Facing::up:
            points[0] = {r.x + r.w / 2, r.y};
            points[1] = {r.right(), r.bottom()};
            points[2] = {r.x, r.bottom()};
            break;
        }
        fill_convex(w, points, 3, colour, clip, soft(std::min(r.w, r.h) / 2));
        break;
      }
      case Shape::segment: {
        // A line `width` wide between two corners of its rectangle, with a disc at each end for its round ends and
        // joins (D277): the quad clockwise on the display, as fill_convex's normals need.
        const Point a = item.facing == view::Facing::up ? Point{r.x, r.bottom()} : Point{r.x, r.y};
        const Point b = item.facing == view::Facing::up ? Point{r.right(), r.y} : Point{r.right(), r.bottom()};
        const float half = std::max(item.width, pixel) / 2;  // at least a pixel, as a stroke is
        const float dx = b.x - a.x;
        const float dy = b.y - a.y;
        const float length = std::sqrt(dx * dx + dy * dy);
        if (length > 0.01f) {
          const float nx = -dy / length * half;
          const float ny = dx / length * half;
          points[0] = {a.x - nx, a.y - ny};
          points[1] = {b.x - nx, b.y - ny};
          points[2] = {b.x + nx, b.y + ny};
          points[3] = {a.x + nx, a.y + ny};
          fill_convex(w, points, 4, colour, clip, pixel);
        }
        // A segment joined to the one before it (`radius` 1, D277) leaves its start's disc to that one's end.
        const bool joined = item.radius >= 0.5f;
        const int sides = half < 2.0f ? 8 : 12;  // a small end needs few
        for (int e = joined ? 1 : 0; e < 2; ++e) {
          const Point end = e == 0 ? a : b;
          for (int i = 0; i < sides; ++i) {
            const float t = 2 * kPi * static_cast<float>(i) / static_cast<float>(sides);
            points[static_cast<std::size_t>(i)] = {end.x + half * std::cos(t), end.y + half * std::sin(t)};
          }
          fill_convex(w, points, sides, colour, clip, pixel);
        }
        break;
      }
      case Shape::image: {
        // A texture of GraceUI's own (D304): one quad, or its rounded outline with a radius (D371), white at the item's alpha, its uv the item's part of it; clipped
        // as every shape is, by the command's clip rectangle.
        if (item.texture == 0) {
          break;
        }
        const std::uint32_t white = (std::uint32_t{item.alpha} << 24) | 0x00FFFFFFu;
        if (item.radius >= 0.5f) {
          // Cut to its rounded rectangle, a disc where the radius is half its side (a picture's face, D371).
          const int count = outline(r, item.radius, points);
          fill_textured(w, points, count, r, item.uv, item.texture, white, clip, soft(std::min(r.w, r.h) * 0.9f));
          break;
        }
        const std::uint32_t base = w.begin(4, item.texture, clip);
        const float u0 = item.uv.x;
        const float v0 = item.uv.y;
        const float u1 = item.uv.x + item.uv.w;
        const float v1 = item.uv.y + item.uv.h;
        w.vertex(r.x, r.y, white, u0, v0);
        w.vertex(r.right(), r.y, white, u1, v0);
        w.vertex(r.right(), r.bottom(), white, u1, v1);
        w.vertex(r.x, r.bottom(), white, u0, v1);
        w.triangle(base, base + 1, base + 2);
        w.triangle(base, base + 2, base + 3);
        break;
      }
      case Shape::mesh: {
        // The relief's triangles (D305), in the order the list holds them: farthest first, so the nearer land is
        // painted over what it hides. A mesh that would not fit one command, or names vertices it does not hold, is
        // not drawn.
        if (item.texture == 0 || item.mesh_count == 0 || item.mesh_count > kMaxVertices ||
            std::size_t{item.mesh_first} + item.mesh_count > list.mesh_vertices.size() ||
            std::size_t{item.index_first} + item.index_count > list.mesh_indices.size()) {
          break;
        }
        const std::uint32_t white = (std::uint32_t{item.alpha} << 24) | 0x00FFFFFFu;
        const std::uint32_t base = w.begin(item.mesh_count, item.texture, clip);
        for (std::uint32_t v = item.mesh_first; v < item.mesh_first + item.mesh_count; ++v) {
          const view::MeshVertex& p = list.mesh_vertices[v];
          w.vertex(p.x, p.y, white, p.u, p.v);
        }
        const std::uint32_t index_end = item.index_first + item.index_count;
        for (std::uint32_t i = item.index_first; i + 3 <= index_end; i += 3) {
          const std::uint16_t a = list.mesh_indices[i];
          const std::uint16_t b = list.mesh_indices[i + 1];
          const std::uint16_t c = list.mesh_indices[i + 2];
          if (a < item.mesh_count && b < item.mesh_count && c < item.mesh_count) {
            w.triangle(base + a, base + b, base + c);
          }
        }
        break;
      }
      case Shape::polygon: {
        // A map layer's area (D312): its triangles in the item's colour, as a mesh's are laid out; one that would not
        // fit one command, or names vertices it does not hold, is not drawn.
        if (item.mesh_count == 0 || item.mesh_count > kMaxVertices ||
            std::size_t{item.mesh_first} + item.mesh_count > list.mesh_vertices.size() ||
            std::size_t{item.index_first} + item.index_count > list.mesh_indices.size()) {
          break;
        }
        const std::uint32_t base = w.begin(item.mesh_count, w.solid_texture(), clip);
        for (std::uint32_t v = item.mesh_first; v < item.mesh_first + item.mesh_count; ++v) {
          const view::MeshVertex& p = list.mesh_vertices[v];
          w.solid(p.x, p.y, colour);
        }
        const std::uint32_t index_end = item.index_first + item.index_count;
        for (std::uint32_t i = item.index_first; i + 3 <= index_end; i += 3) {
          const std::uint16_t a = list.mesh_indices[i];
          const std::uint16_t b = list.mesh_indices[i + 1];
          const std::uint16_t c = list.mesh_indices[i + 2];
          if (a < item.mesh_count && b < item.mesh_count && c < item.mesh_count) {
            w.triangle(base + a, base + b, base + c);
          }
        }
        break;
      }
      case Shape::polyline: {
        // A map layer's line (D316): each run one strip of four vertices a point (clear, solid, solid, clear across
        // it), its joins mitred and held to twice its half width; a point's `u` scales its alpha (a fade), and `v` 1
        // starts a new run, nothing drawn from the point before. A run longer than a command holds is drawn in parts
        // that share a point. One that names vertices the list does not hold is not drawn.
        if (item.mesh_count < 2 || std::size_t{item.mesh_first} + item.mesh_count > list.mesh_vertices.size()) {
          break;
        }
        const view::MeshVertex* p = &list.mesh_vertices[item.mesh_first];
        const std::uint32_t n = item.mesh_count;
        const float half = std::max(item.width, pixel) / 2;
        const float inner = std::max(half - pixel * 0.5f, 0.0f);
        const float outer = half + pixel * 0.5f;
        const std::uint32_t rgb = colour & 0x00FFFFFFu;
        const float alpha = static_cast<float>(colour >> 24);
        constexpr std::uint32_t kPart = kMaxVertices / 4;
        const auto unit = [](float x, float y, float& ux, float& uy) {
          const float length = std::sqrt(x * x + y * y);
          if (length < 1e-4f) {
            return false;
          }
          ux = x / length;
          uy = y / length;
          return true;
        };
        for (std::uint32_t s = 0; s < n;) {
          std::uint32_t e = s + 1;
          while (e < n && p[e].v < 0.5f) {
            ++e;
          }
          for (std::uint32_t a = s; a + 1 < e;) {
            const std::uint32_t b = std::min(e, a + kPart);
            const std::uint32_t count = b - a;
            const std::uint32_t base = w.begin(4 * count, w.solid_texture(), clip);
            for (std::uint32_t k = a; k < b; ++k) {
              float px = 0;
              float py = 0;
              float qx = 0;
              float qy = 0;
              const bool before = k > s && unit(p[k].x - p[k - 1].x, p[k].y - p[k - 1].y, px, py);
              const bool after = k + 1 < e && unit(p[k + 1].x - p[k].x, p[k + 1].y - p[k].y, qx, qy);
              float nx = 0;
              float ny = 1;
              if (before && after) {
                float mx = 0;
                float my = 0;
                if (unit(-py - qy, px + qx, mx, my)) {
                  const float dot = std::max(mx * -py + my * px, 0.5f);  // the miter, at most twice the half width
                  nx = mx / dot;
                  ny = my / dot;
                } else {
                  nx = -py;  // it turns back on itself
                  ny = px;
                }
              } else if (before) {
                nx = -py;
                ny = px;
              } else if (after) {
                nx = -qy;
                ny = qx;
              }
              const auto a8 = static_cast<std::uint32_t>(std::clamp(alpha * p[k].u, 0.0f, 255.0f) + 0.5f);
              const std::uint32_t solid = rgb | (a8 << 24);
              w.solid(p[k].x + nx * outer, p[k].y + ny * outer, rgb);
              w.solid(p[k].x + nx * inner, p[k].y + ny * inner, solid);
              w.solid(p[k].x - nx * inner, p[k].y - ny * inner, solid);
              w.solid(p[k].x - nx * outer, p[k].y - ny * outer, rgb);
            }
            for (std::uint32_t i = 0; i + 1 < count; ++i) {
              const std::uint32_t v0 = base + 4 * i;
              const std::uint32_t v1 = v0 + 4;
              for (std::uint32_t r = 0; r < 3; ++r) {
                w.triangle(v0 + r, v1 + r, v1 + r + 1);
                w.triangle(v0 + r, v1 + r + 1, v0 + r + 1);
              }
            }
            if (b == e) {
              break;
            }
            a = b - 1;
          }
          s = e;
        }
        break;
      }
      case Shape::sprite: {
        // A mark's disc, glow or icon from the shared atlas (D313): one quad in the item's colour, as a glyph is.
        if (item.texture == 0) {
          break;
        }
        const std::uint32_t base = w.begin(4, item.texture, clip);
        const float u0 = item.uv.x;
        const float v0 = item.uv.y;
        const float u1 = item.uv.x + item.uv.w;
        const float v1 = item.uv.y + item.uv.h;
        w.vertex(r.x, r.y, colour, u0, v0);
        w.vertex(r.right(), r.y, colour, u1, v0);
        w.vertex(r.right(), r.bottom(), colour, u1, v1);
        w.vertex(r.x, r.bottom(), colour, u0, v1);
        w.triangle(base, base + 1, base + 2);
        w.triangle(base, base + 2, base + 3);
        break;
      }
      case Shape::text: {
        for (std::uint32_t g = item.glyph_first; g < item.glyph_first + item.glyph_count && g < list.glyphs.size(); ++g) {
          const view::PlacedGlyph& q = list.glyphs[g];
          const std::uint32_t base = w.begin(4, item.texture, clip);
          w.vertex(q.x0, q.y0, colour, q.u0, q.v0);
          w.vertex(q.x1, q.y0, colour, q.u1, q.v0);
          w.vertex(q.x1, q.y1, colour, q.u1, q.v1);
          w.vertex(q.x0, q.y1, colour, q.u0, q.v1);
          w.triangle(base, base + 1, base + 2);
          w.triangle(base, base + 2, base + 3);
        }
        break;
      }
    }
  }
  if (body && list.body_end >= list.items.size()) {
    out.body_end = static_cast<std::uint32_t>(out.vertices.size());  // the body ran to the list's end
  }
  if (ring && list.ring_end >= list.items.size()) {
    out.ring_end = static_cast<std::uint32_t>(out.vertices.size());
  }
  if (reveal && list.reveal_end >= list.items.size()) {
    out.reveal_end = static_cast<std::uint32_t>(out.vertices.size());
  }
  for (std::uint32_t t = 0; t < out.tint_count; ++t) {
    if (list.tints[t].item + 1 >= list.items.size()) {
      out.tints[t].end = static_cast<std::uint32_t>(out.vertices.size());
    }
  }
  stats.vertices = static_cast<std::uint32_t>(out.vertices.size());
  stats.indices = static_cast<std::uint32_t>(out.indices.size());
  stats.commands = static_cast<std::uint32_t>(out.commands.size());
  return stats;
}

}  // namespace grace::draw
