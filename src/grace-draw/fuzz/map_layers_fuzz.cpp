// SPDX-License-Identifier: MIT
// A space's map layers under libFuzzer (D307 to D317): the input is a JSON object of topic bodies (a topic's id to the
// body its space would publish), given to the demo space's isle with its land in relief, as a mod publishes its layers,
// their parts and its time now. The map page is laid out as the game's menu lays it out, with marks as shapes and from
// the atlas's sprites, at two sizes; its items are walked with F and the arrows, a chosen item's detail opened, its
// timeline stepped back; and each list is tessellated and checked as a submission is. Nothing may crash, throw, read
// past its own memory, or give a list that is refused or past a mod's bounds.
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

#include "fake_face.h"
#include "grace/abi/drawlist.h"
#include "grace/draw/tessellate.h"
#include "grace/protocol/codec.h"
#include "grace/tokens.h"
#include "grace/view/map_sprites.h"
#include "grace/view/page_view.h"

namespace {

using grace::protocol::Json;
using namespace grace::view;

constexpr std::uint64_t kMap = 0x4D41500000000000ull;
constexpr grace::draw::Atlas kAtlas{test::kAtlas, 0.5f / 64, 0.5f / 64};

const MapSprites& sprites() {
  static const MapSprites table = [] {
    MapSprites s;
    s.texture = test::kAtlas;
    for (std::size_t size = 0; size < kMapSizes; ++size) {
      for (std::size_t d = 0; d < kMapDiscs; ++d) {
        s.discs[size][d] = MapSpriteUv{Rect{0.01f * static_cast<float>(d), 0.5f, 0.01f, 0.01f}, 12, 11};
      }
      for (std::size_t i = 0; i < kMapIcons; ++i) {
        s.icons[size][i] = MapSpriteUv{Rect{0.005f * static_cast<float>(i), 0.6f, 0.005f, 0.01f}, 8, 7};
      }
    }
    return s;
  }();
  return table;
}

// The page drawn and checked as GraceUI's thread draws it for the present thread: refused or past the bounds, a
// finding.
void draw(PageView& view, const Viewport& viewport, const Fonts& fonts) {
  DisplayList list;
  view.layout(viewport, fonts, list);
  grace::abi::DrawListData out;
  const grace::draw::Stats stats = grace::draw::tessellate(list, grace::tokens::kGrace.colour, kAtlas, out);
  grace::abi::DrawContext context;
  context.width = static_cast<std::uint32_t>(viewport.width);
  context.height = static_cast<std::uint32_t>(viewport.height);
  context.atlas = kAtlas.texture;
  context.atlas_generation = 1;
  context.textures = &kMap;
  context.texture_count = 1;
  out.atlas_generation = 1;
  if (grace::abi::check_draw_list(out, context) != grace::abi::Refusal::none ||
      stats.vertices * sizeof(GraceUiDrawVert) > GRACEUI_DRAW_VERTEX_BYTES_MAX ||
      stats.indices * sizeof(std::uint16_t) > GRACEUI_DRAW_INDEX_BYTES_MAX) {
    __builtin_trap();
  }
}

void press(PageView& view, Key key, int times = 1) {
  for (int i = 0; i < times; ++i) {
    view.input(Input{key, false});
  }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  const Json topics = Json::parse(data, data + size, nullptr, false);
  if (!topics.is_object()) {
    return 0;
  }
  static const auto& space = test::space("demo");
  PageView view;
  std::string why;
  if (!view.load(test::decoded<grace::protocol::SpacePages>(space.pages),
                 test::decoded<grace::protocol::SettingsDescription>(space.settings), why) ||
      !view.open("demo.map")) {
    __builtin_trap();
  }
  view.set_values(Json::object({{"isle.walk_shown", true}}));
  view.set_topic("isle.revision", Json::object({{"rev", 1}}));
  auto land = std::make_shared<ReliefField>();
  land->columns = 17;
  land->rows = 17;
  land->metres_w = 8000;
  land->metres_h = 8000;
  for (std::uint32_t j = 0; j < 17; ++j) {
    for (std::uint32_t i = 0; i < 17; ++i) {
      land->samples.push_back(i == 8 && j == 8 ? std::nanf("") : 150 * std::sin(i / 3.0f) * std::cos(j / 4.0f) + 150);
    }
  }
  land->top = 300;
  view.set_map_texture("isle", PageView::MapTexture{PageView::MapPicture::ready, kMap, 2048, 2048, 1, land});
  std::size_t given = 0;
  for (const auto& [topic, body] : topics.items()) {
    if (++given > 80) {
      break;
    }
    if (topic == "values") {
      view.set_values(body);  // the glow's level, the walk shown or not
    } else {
      view.set_topic(topic, body);
    }
  }
  const Fonts plain = test::fonts();
  Fonts baked = plain;
  baked.map_sprites = &sprites();
  draw(view, Viewport{1920, 1080, 1}, plain);
  draw(view, Viewport{1280, 720, 1.5f}, baked);
  // The walk: the map moved, F to the nearest item, the arrows, its detail, back; then the timeline stepped back.
  for (int i = 0; i < 48 && view.focused() != "map:isle"; ++i) {
    press(view, Key::up);
  }
  press(view, Key::activate);
  draw(view, Viewport{1920, 1080, 1}, baked);
  press(view, Key::find);
  draw(view, Viewport{1920, 1080, 1}, baked);
  for (const Key key : {Key::right, Key::down, Key::left, Key::up, Key::down, Key::down}) {
    press(view, key);  // the walk's steps are found in the placement the last layout left
  }
  press(view, Key::activate);
  draw(view, Viewport{1920, 1080, 1}, baked);
  press(view, Key::back, 2);
  for (int i = 0; i < 48 && view.focused().rfind("map-time:", 0) != 0; ++i) {
    press(view, Key::down);
  }
  press(view, Key::left, 5);
  draw(view, Viewport{1920, 1080, 1}, plain);
  return 0;
}
