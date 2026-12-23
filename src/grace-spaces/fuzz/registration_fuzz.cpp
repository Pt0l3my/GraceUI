// SPDX-License-Identifier: MIT
// A mod's page data under libFuzzer (§9.1, D292): the path register_pages takes, from any bytes. The input is the page
// data, a NUL, the settings description, a NUL and, if any, a JSON object of topic bodies (a topic's id to the body its
// space would publish). Registry::add takes the space or refuses it, never crashing and never throwing. A space it takes
// is then drawn as the game's menu draws it: every page and every tab laid out, its focus walked, with those bodies as
// its topics, at two sizes. Nothing may crash, throw or read past its own memory.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "fake_face.h"
#include "grace/protocol/codec.h"
#include "grace/spaces/registry.h"
#include "grace/view/page_view.h"

namespace {

// The input's parts, each up to the next NUL.
std::string_view part(std::string_view& rest) {
  const std::size_t nul = rest.find('\0');
  const std::string_view out = rest.substr(0, nul);
  rest = nul == std::string_view::npos ? std::string_view() : rest.substr(nul + 1);
  return out;
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  using grace::protocol::Json;
  const std::string text(data, data + size);
  std::string_view rest = text;
  const std::string_view pages_text = part(rest);
  const std::string_view settings_text = part(rest);
  const std::string_view topics_text = part(rest);

  grace::spaces::Registry registry;
  grace::spaces::Registration in;
  in.views = grace::spaces::kViewGame | grace::spaces::kViewBrowser;
  in.version = "1.0.0";
  in.increment = "0.2";
  in.pages = pages_text;
  in.settings = settings_text;
  std::string why;
  if (registry.add(1, "fuzz", in, why) != grace::spaces::Status::ok) {
    return 0;
  }

  // Taken: the menu's view of it, as the host loads one (menu.cpp), with the input's topic bodies.
  grace::protocol::SpacePages pages;
  grace::protocol::SettingsDescription settings;
  grace::protocol::DecodeError error;
  if (!grace::protocol::decode(Json::parse(pages_text.begin(), pages_text.end(), nullptr, false), pages, "", error) ||
      !grace::protocol::decode(Json::parse(settings_text.begin(), settings_text.end(), nullptr, false), settings, "",
                               error)) {
    __builtin_trap();  // the registry took what does not decode
  }
  grace::view::PageView view;
  if (!view.load(pages, settings, why)) {
    __builtin_trap();  // the registry took what the view refuses
  }
  const Json topics = Json::parse(topics_text.begin(), topics_text.end(), nullptr, false);
  if (topics.is_object()) {
    std::size_t given = 0;
    for (const auto& [topic, body] : topics.items()) {
      if (++given > 64) {
        break;
      }
      view.set_topic(topic, body);
    }
  }
  for (const std::string& id : view.page_ids()) {
    if (!view.open(id)) {
      continue;  // a page of a later increment, or one shown with a setting that is off
    }
    // Each of the page's tabs, at most four, or the page once if it has none: a page without tabs laid out four times
    // over spent a large space's runs on nothing new (EldenNet's fuzz run, 2026-11-29).
    std::size_t tabs = 1;
    for (const grace::protocol::Page& page : pages.pages) {
      if (page.id == id && page.tabs && !page.tabs->empty()) {
        tabs = std::min<std::size_t>(page.tabs->size(), 4);
      }
    }
    for (std::size_t tab = 0; tab < tabs; ++tab) {
      for (const grace::view::Viewport viewport : {grace::view::Viewport{1920, 1080, 1.25f},
                                                   grace::view::Viewport{1024, 768, 1.5f}}) {
        grace::view::DisplayList list;
        view.layout(viewport, grace::view::test::fonts(), list);
      }
      // Down its controls to the first row that opens, if one is near, and that opened: its drawer, and its document
      // (D400), drawn at both widths.
      bool opened = false;
      for (int step = 0; step < 12 && !opened; ++step) {
        view.input(grace::view::Input{grace::view::Key::down, false});
        if (view.focused().rfind("drawer:", 0) == 0) {
          view.input(grace::view::Input{grace::view::Key::activate, false});
          opened = true;
        }
      }
      grace::view::DisplayList list;
      view.layout(grace::view::Viewport{1920, 1080, 1.25f}, grace::view::test::fonts(), list);
      if (opened) {
        // What the open row's member holds, published once it is watched, as a space does.
        for (const std::string& topic : view.component_topics()) {
          if (topics.is_object() && topic.find('/') != std::string::npos && topics.contains(topic)) {
            view.set_topic(topic, topics[topic]);
          }
        }
        view.layout(grace::view::Viewport{1920, 1080, 1.25f}, grace::view::test::fonts(), list);
        view.layout(grace::view::Viewport{1024, 768, 1.5f}, grace::view::test::fonts(), list);
      }
      view.input(grace::view::Input{grace::view::Key::next_tab, false});
    }
  }
  return 0;
}
