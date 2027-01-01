// SPDX-License-Identifier: MIT
// A mod's list and where its panel stands, under libFuzzer (D519, D520): the input begins with a mod's JSON, up to its
// first zero byte, and goes on with what the player does and where the camera is. The JSON is read as set_panel_list
// reads it; taken, it is laid out, given keys, a mouse and other lists, tessellated and checked as a submission is, then
// put into the world through whatever camera the bytes make, if valid_place takes it, into the room the host gives. Nothing
// may crash, throw, read past its own memory, give a list that is refused, or leave the display's list with a vertex that
// is no number.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>

#include "fake_face.h"
#include "grace/abi/drawlist.h"
#include "grace/draw/front.h"
#include "grace/draw/tessellate.h"
#include "grace/draw/world.h"
#include "grace/tokens.h"
#include "grace/view/list_view.h"

namespace {

using namespace grace::view;

constexpr std::uint64_t kSheet = 99;  // the texture of a grid's pictures (D524)
constexpr grace::draw::Atlas kAtlas{test::kAtlas, 0.5f / 64, 0.5f / 64};

struct Bytes {
  const std::uint8_t* at;
  std::size_t left;
  std::uint8_t one() {
    if (left == 0) {
      return 0;
    }
    --left;
    return *at++;
  }
  float number(float least, float most) {
    const unsigned v = one() | static_cast<unsigned>(one()) << 8;
    return least + (most - least) * static_cast<float>(v) / 65535.0f;
  }
  float any() {  // any bits at all
    std::array<std::uint8_t, 4> raw{one(), one(), one(), one()};
    float out = 0;
    std::memcpy(&out, raw.data(), sizeof out);
    return out;
  }
};

void must(bool ok) {
  if (!ok) {
    std::abort();
  }
}

// What stands before the screen (D551): up to a rod too many, near, far or of any numbers at all.
void front_of(Bytes& in, bool any, grace::draw::Front& front) {
  front.count = in.one() % (grace::draw::kFrontMost + 2);
  for (std::size_t i = 0; i < std::min<std::size_t>(front.count, grace::draw::kFrontMost); ++i) {
    grace::draw::Capsule& rod = front.at[i];
    if (any) {
      rod = {{in.any(), in.any(), in.any()}, {in.any(), in.any(), in.any()}, in.any()};
    } else {
      rod.a = {in.number(-20, 20), in.number(-5, 5), in.number(-20, 20)};
      rod.b = (in.one() & 3) == 0 ? rod.a
                                  : grace::draw::Vec3{in.number(-20, 20), in.number(-5, 5), in.number(-20, 20)};
      rod.radius = in.number(0.01f, 2);
    }
  }
}

grace::draw::WorldPlace place_of(Bytes& in) {
  grace::draw::WorldPlace p;
  if (in.one() % 8 == 0) {  // nothing GraceUI has to take
    p.camera = {in.any(), in.any(), in.any()};
    p.right = {in.any(), in.any(), in.any()};
    p.up = {in.any(), in.any(), in.any()};
    p.forward = {in.any(), in.any(), in.any()};
    p.world_up = {in.any(), in.any(), in.any()};
    p.beside = {in.any(), in.any(), in.any()};
    p.faces = {in.any(), in.any(), in.any()};
    p.fov_y = in.any();
    p.aspect = in.any();
    p.height = in.any();
    p.radius = in.any();
    p.object_size = in.any();
    front_of(in, true, p.front);
    return p;
  }
  const float yaw = in.number(0, 6.3f);
  const float pitch = in.number(-1.5f, 1.5f);
  const float hand = (in.one() & 1) != 0 ? 1.0f : -1.0f;
  p.forward = {std::sin(yaw) * std::cos(pitch) * hand, -std::sin(pitch), std::cos(yaw) * std::cos(pitch)};
  p.right = {std::cos(yaw) * hand, 0, -std::sin(yaw)};
  p.up = {std::sin(yaw) * std::sin(pitch) * hand, std::cos(pitch), std::cos(yaw) * std::sin(pitch)};
  p.world_up = {0, 1, 0};
  p.camera = {in.number(-20, 20), in.number(-5, 5), in.number(-20, 20)};
  p.beside = {in.number(-20, 20), in.number(-5, 5), in.number(-20, 20)};
  p.faces = {in.number(-20, 20), in.number(-5, 5), in.number(-20, 20)};
  p.fov_y = in.number(0.06f, 2.9f);
  p.aspect = (in.one() & 1) != 0 ? 0.0f : in.number(0.3f, 9);
  p.height = in.number(0.1f, 90);
  p.radius = in.number(0, 90);
  p.object_size = (in.one() & 1) != 0 ? 0.0f : in.number(grace::draw::kWorldSizeLeast, grace::draw::kWorldSizeMost);
  front_of(in, false, p.front);
  return p;
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  const std::string all(data, data + size);
  const std::size_t end = std::min(all.find('\0'), all.size());
  ListBody body;
  std::string why;
  if (!read_list(std::string_view(all).substr(0, end), body, why)) {
    must(!why.empty());
    return 0;
  }
  Bytes in{data + end, size - end};
  const ListBody other = body;
  ListView view;
  view.set(std::move(body));
  DisplayList list;
  grace::abi::DrawListData flat;
  static grace::abi::DrawListData room = [] {
    grace::abi::DrawListData out;
    out.vertices.reserve(2 * std::size_t{grace::abi::kDrawVerticesMax});
    out.indices.reserve(std::size_t{grace::abi::kDrawIndicesMax} * 3 / 2);
    out.commands.reserve(grace::abi::kDrawCommandsMax);
    return out;
  }();
  const std::size_t vertex_room = room.vertices.capacity();
  grace::draw::WorldState state;
  float seen_at = 0;  // the display's pixels to one of the panel's, as it last stood: 0 for one on the display (D544)
  int letters = 0;
  for (int step = 0; step < 24 && in.left > 0; ++step) {
    const float scale = in.number(0.5f, 4);
    const float width = std::round(view.design_width() * scale);
    // 46 % of a display at Menu size's largest, and up; a grid has more of it.
    const float most = std::round(scale * in.number(view.body().grid ? 330.0f : 230.0f, 1200));
    if ((in.one() & 3) == 0) {  // its pictures come, change or go: any sheet the host takes
      ListPictures sheet;
      sheet.texture = (in.one() & 7) != 0 ? kSheet : 0;
      sheet.width = 16u + in.one() * 8u;
      sheet.height = 16u + in.one() * 8u;
      sheet.cell_width = std::min(sheet.width, 16u + in.one() * 2u);
      sheet.cell_height = std::min(sheet.height, 16u + in.one() * 2u);
      // Its smaller copies, as add_copies has them for cells of that size (D545).
      const std::uint32_t both = sheet.cell_width | sheet.cell_height;
      sheet.copies = both % 4 == 0 ? 2 : both % 2 == 0 ? 1 : 0;
      view.set_pictures(sheet);
    }
    view.set_seen_at(seen_at);
    view.layout(width, most, scale, test::fonts(), list);
    const float height = std::ceil(view.height());
    must(std::isfinite(height) && height >= 1 && height <= most + 1);
    // As the host draws it, for the size it is seen at, or askew by any number a caller might give.
    const std::uint8_t askew = in.one();
    grace::draw::tessellate(list, grace::tokens::kGrace.colour, kAtlas, flat, 0, 0,
                            (askew & 8) != 0 && seen_at > 0 ? std::max(1.0f, 1.0f / seen_at)
                                                            : static_cast<float>(askew & 7) * 0.5f);
    must(std::isfinite(flat.beyond) && flat.beyond >= 0);
    grace::abi::DrawContext context;
    context.width = width;
    context.height = std::max(most, height);
    context.atlas = kAtlas.texture;
    context.atlas_generation = 1;
    context.textures = &kSheet;
    context.texture_count = 1;
    context.vertices_max = 65536;
    // Never more commands than a panel may have: a grid's pictures are drawn together (D524).
    must(flat.commands.size() <= grace::abi::kDrawCommandsMax);
    must(grace::abi::check_draw_list(flat, context) == grace::abi::Refusal::none ||
         flat.indices.size() > grace::abi::kDrawIndicesMax);
    if (const grace::draw::WorldPlace place = place_of(in); grace::draw::valid_place(place)) {
      const grace::draw::WorldScreen screen =
          grace::draw::stand(place, width, height, 1920, 1080, in.number(0, 0.3f), state, (in.one() & 1) != 0);
      seen_at = grace::draw::drawn_at(screen);
      must(std::isfinite(seen_at) && seen_at >= 0);
      letters = grace::draw::letters_for(seen_at, letters);
      must(letters >= 0 && static_cast<std::size_t>(letters) < grace::draw::kLetters.size());
      const grace::draw::FrontSeen front = grace::draw::front_seen(screen);
      must(front.count <= place.front.count);
      for (std::uint32_t i = 0; i < front.count; ++i) {
        const grace::draw::FrontRod& rod = front.rods[i];
        must(std::isfinite(rod.ax) && std::isfinite(rod.ay) && std::isfinite(rod.bx) && std::isfinite(rod.by) &&
             std::isfinite(rod.radius) && std::isfinite(rod.near_a) && std::isfinite(rod.near_b));
      }
      const float left = grace::draw::left_of_it(front, in.number(0, 1920), in.number(0, 1080));
      must(left >= 0 && left <= 1);  // not a number is neither
      const float taken = grace::draw::taken(screen);
      must(taken >= 0 && taken <= 1);
      if (screen.visible && grace::draw::place_list(flat, screen, 1920, 1080, room)) {
        must(room.vertices.capacity() == vertex_room);
        for (const GraceUiDrawVert& v : room.vertices) {
          must(std::isfinite(v.x) && std::isfinite(v.y));
        }
        for (const GraceUiDrawCommand& c : room.commands) {
          must(std::size_t{c.vertex_offset} + c.vertex_count <= room.vertices.size() &&
               std::size_t{c.index_offset} + c.index_count <= room.indices.size());
          for (std::uint32_t i = 0; i < c.index_count; ++i) {
            must(room.indices[c.index_offset + i] < c.vertex_count);
          }
        }
        float x = 0;
        float y = 0;
        static_cast<void>(grace::draw::from_display(screen, in.number(-100, 2000), in.number(-100, 1200), x, y));
      }
    }
    // Up to four things between two layouts, as between two wakes of GraceUI's thread: a press may meet a list newer than
    // what was drawn.
    for (int between = 1 + in.one() % 4; between > 0; --between) {
      const std::uint8_t what = in.one();
      switch (what % 5) {
        case 0: view.set_held((what & 0x40) != 0); break;
        case 1:
          view.input(Input{static_cast<Key>(in.one() % 19), false, (what & 0x40) != 0, (what & 0x80) != 0});
          break;
        case 2:
        case 3: {
          Pointer p;
          p.kind = static_cast<Pointer::Kind>(in.one() % 5);
          p.x = in.number(-50, width + 50);
          p.y = in.number(-50, most + 50);
          p.wheel = in.number(-5, 5);
          view.pointer(p);
          break;
        }
        default: {
          ListBody next = other;
          next.rows.resize(next.rows.empty() ? 0 : in.one() % (next.rows.size() + 1));
          next.tabs.resize(next.tabs.empty() ? 0 : in.one() % (next.tabs.size() + 1));
          next.tab = next.tabs.empty() ? std::string() : next.tabs.front().id;
          view.set(std::move(next));
          break;
        }
      }
    }
  }
  return 0;
}
