// SPDX-License-Identifier: MIT
// dump.cpp: a page's in-game structure and draw list, without Windows (dump.h).
#include "dump.h"

#include <cstdio>
#include <set>

#include "fake_face.h"  // grace-view's tests' face: the golden dumps' own measures
#include "grace/abi/drawlist.h"
#include "grace/draw/tessellate.h"
#include "grace/pages/settings_store.h"
#include "grace/tokens.h"
#include "grace/view/page_view.h"

namespace grace::dev {
namespace {

// A stream's rows the menu keeps (grace-spaces' kGameStreamRows, D257): the dump gives the view as many.
constexpr std::size_t kStreamRows = 200;

std::string fixed(double value, int digits) {
  char text[32];
  std::snprintf(text, sizeof text, "%.*f", digits, value);
  return text;
}

}  // namespace

bool dump_page(const SpaceData& space, const DumpRequest& request, DumpResult& out, std::string& why) {
  view::PageView view;
  if (!view.load(space.pages, space.settings, why)) {
    why = space.origin + ": " + why;
    return false;
  }
  if (!view.open(request.page)) {
    why = space.origin + ": it has no page " + request.page;
    return false;
  }
  pages::SettingsStore store;
  if (!store.load(space.settings, why)) {
    why = space.origin + ": " + why;
    return false;
  }
  if (space.id == "graceui") {
    // GraceUI's own Menu page shows the scale and the theme the menu is drawn at.
    store.set("ui.scale", protocol::Json(request.ui_scale));
    store.set("ui.menu.theme", protocol::Json(request.clear ? "clear" : "grace"));
  }
  view.set_values(store.values());
  // The components drawn in game (D181, D184) show their topics' fixtures, as the menu shows what a space publishes.
  // A master list's topic chooses its first row, whose member (<family>/<key>, D215) the page then asks for too: as
  // the menu watches each topic its components need, the dump gives them until none is new (a few passes at most).
  // What the page waits for a moment and no fixture has (a tab's topic, a scope, D431, D432) is then over.
  std::set<std::string> given;
  std::int64_t now = 0;
  for (int pass = 0; pass < 8; ++pass) {
    bool more = false;
    for (const std::string& topic : view.component_topics()) {
      if (!given.insert(topic).second) {
        continue;
      }
      const auto found = space.fixtures.find(topic);
      if (found != space.fixtures.end() && found->is_object()) {
        view.set_topic(topic, *found);
        more = true;
      } else if (found != space.fixtures.end() && found->is_array()) {
        // A stream's rows (D262): the menu's copy of them, {"rows": [...]}, oldest first and its newest
        // kStreamRows alone, as GraceUI's registry keeps them for the game (D257).
        protocol::Json rows = protocol::Json::array();
        const std::size_t from = found->size() > kStreamRows ? found->size() - kStreamRows : 0;
        for (std::size_t i = from; i < found->size(); ++i) {
          rows.push_back((*found)[i]);
        }
        view.set_topic(topic, protocol::Json::object({{"rows", std::move(rows)}}));
        more = true;
      }
    }
    if (!more && !view.timed()) {
      break;
    }
    if (!more) {
      view.tick(now += 1000);
    }
  }
  const float scale = request.height / 1080.0f * static_cast<float>(request.ui_scale);  // §3.13, as D167 draws
  const view::Fonts fonts = view::test::fonts();
  view::DisplayList list;
  view.layout(view::Viewport{request.width, request.height, scale}, fonts, list);
  if (view.timed()) {
    view.tick(now += 1000);  // what the page draws and nobody published is said to be nothing after a moment (D437)
    view.layout(view::Viewport{request.width, request.height, scale}, fonts, list);
  }

  constexpr draw::Atlas atlas{view::test::kAtlas, 0.5f / 64, 0.5f / 64};
  abi::DrawListData data;
  const tokens::Palette& palette = request.clear ? tokens::kClear.colour : tokens::kGrace.colour;
  const draw::Stats stats = draw::tessellate(list, palette, atlas, data);
  abi::DrawContext context;
  context.width = request.width;
  context.height = request.height;
  context.atlas = atlas.texture;
  context.atlas_generation = fonts.generation;
  context.vertices_max = draw::kMenuVerticesMax;  // the menu's own room, not a mod's (D391)
  const abi::Refusal refusal = abi::check_draw_list(data, context);
  out.passes = refusal == abi::Refusal::none;

  const std::string size = std::to_string(static_cast<int>(request.width)) + "x" +
                           std::to_string(static_cast<int>(request.height));
  out.text = "# " + space.id + " " + request.page + ": " + size + ", ui.scale " + fixed(request.ui_scale, 2) +
             ", scale " + fixed(scale, 3) + ", theme " + (request.clear ? "clear" : "grace") +
             ", the fake face, settings at their defaults\n";
  out.text += list.dump();
  out.text += "# " + std::to_string(stats.items) + " items, " + std::to_string(stats.vertices) + " vertices, " +
              std::to_string(stats.indices) + " indices, " + std::to_string(stats.commands) +
              " commands; check_draw_list: " +
              (out.passes ? std::string("passes") : std::string("refused (") + abi::refusal_name(refusal) + ")") +
              "\n";
  return true;
}

}  // namespace grace::dev
