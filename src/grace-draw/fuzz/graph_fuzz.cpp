// SPDX-License-Identifier: MIT
// A space's graph under libFuzzer (D361 to D372): the input is a JSON object of topic bodies (a topic's id to the body
// its space would publish), given to the demo space's graph page, as a mod publishes its graph, its parts (D364), its
// chains (1.30) and its detail family. The page is laid out as the game's menu lays it out, at two sizes; the graph is
// explored with the arrows and Enter, a node's card or detail opened and closed, its links walked, the legend's kinds
// switched, the range's ends moved and the chains' rows framed; and each list is tessellated and checked as a
// submission is. Nothing may crash, throw, read past its own memory, or give a list that is refused or past the room the
// menu's fades have.
#include <cstddef>
#include <cstdint>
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

constexpr grace::draw::Atlas kAtlas{test::kAtlas, 0.5f / 64, 0.5f / 64};

const MapSprites& sprites() {
  static const MapSprites table = [] {
    MapSprites s;
    s.texture = test::kAtlas;
    for (std::size_t size = 0; size < kGraphOrbSizes; ++size) {
      for (std::size_t o = 0; o < kGraphOrbs; ++o) {
        s.orbs[size][o] = MapSpriteUv{Rect{0.01f * static_cast<float>(o), 0.5f, 0.01f, 0.01f}, 30, 28};
      }
    }
    for (std::size_t size = 0; size < kMapSizes; ++size) {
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
  out.atlas_generation = 1;
  // Longer than a mod's list may be is no fault of the menu's, within the room its fades have (D376).
  const grace::abi::Refusal refusal = grace::abi::check_draw_list(out, context);
  if ((refusal != grace::abi::Refusal::none && refusal != grace::abi::Refusal::too_large) ||
      stats.vertices > grace::draw::kMenuVerticesMax || out.commands.size() > GRACEUI_DRAW_COMMANDS_MAX) {
    __builtin_trap();
  }
}

void press(PageView& view, Key key, int times = 1) {
  for (int i = 0; i < times; ++i) {
    view.input(Input{key, false});
  }
}

// Focus moved to the stop whose name starts with `prefix`, up then down; false if the page has none.
bool to(PageView& view, std::string_view prefix) {
  for (int i = 0; i < 64 && !view.focused().starts_with(prefix); ++i) {
    press(view, Key::up);
  }
  for (int i = 0; i < 128 && !view.focused().starts_with(prefix); ++i) {
    press(view, Key::down);
  }
  return view.focused().starts_with(prefix);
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
      !view.open("demo.year")) {
    __builtin_trap();
  }
  std::size_t given = 0;
  for (const auto& [topic, body] : topics.items()) {
    if (++given > 80) {
      break;
    }
    if (topic == "values") {
      view.set_values(body);
    } else {
      view.set_topic(topic, body);
    }
  }
  // Its three looks: full, plain (ui.menu.graphs), and as shapes, where the atlas's bake had no room for the sprites.
  const Fonts shapes = test::fonts();
  Fonts fonts = shapes;
  fonts.map_sprites = &sprites();
  draw(view, Viewport{1920, 1080, 1}, fonts);
  draw(view, Viewport{1920, 1080, 1}, shapes);
  view.set_plain_graphs(true);
  draw(view, Viewport{1920, 1080, 1}, fonts);
  draw(view, Viewport{1280, 720, 1.5f}, shapes);
  view.set_plain_graphs(false);
  // Explored: Enter, then through the shown things in time and along the focused one's links, its card or detail
  // opened and closed.
  if (to(view, "graph:")) {
    press(view, Key::activate);
    for (const Key key : {Key::right, Key::right, Key::down, Key::right, Key::left, Key::down, Key::up}) {
      press(view, key);
      draw(view, Viewport{1280, 720, 1}, fonts);
    }
    press(view, Key::activate);
    draw(view, Viewport{1920, 1080, 1}, fonts);
    press(view, Key::back, 2);
  }
  // The legend's kinds switched, the range's ends moved, the chains' rows framed and let go.
  if (to(view, "graph-kind:")) {
    press(view, Key::activate);
    press(view, Key::down);
    press(view, Key::activate);
  }
  if (to(view, "graph-from:")) {
    press(view, Key::right, 3);
  }
  if (to(view, "graph-to:")) {
    press(view, Key::left, 3);
  }
  draw(view, Viewport{1920, 1080, 1}, fonts);
  if (to(view, "graph-chain:")) {
    press(view, Key::activate);
    draw(view, Viewport{1920, 1080, 1}, fonts);
    press(view, Key::down);
    press(view, Key::activate);
    draw(view, Viewport{1280, 720, 1.5f}, fonts);
    press(view, Key::activate);
  }
  draw(view, Viewport{960, 540, 1}, shapes);
  return 0;
}
