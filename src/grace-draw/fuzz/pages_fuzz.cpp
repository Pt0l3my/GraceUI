// SPDX-License-Identifier: MIT
// The whole in-game menu under libFuzzer (D476): the input is a player's and a mod's session over one space, as bytes.
// The player opens pages and tabs, presses keys, types, pastes and moves the mouse; the mod publishes each topic's own
// body with something in it changed (a value of another kind, a list gone or far too long, a key left out, another
// topic's body), answers commands or refuses them, and sends its settings' values; the menu is copied and goes on as the
// copy (D469), and the clock runs. After each step the page is laid out as the game's menu lays it out, tessellated and
// checked as a submission is. Nothing may crash, throw, read past its own memory, or give a list that is refused or past
// the room the menu's fades have. The spaces are the built-in two, with what fixtures/<space>/topics.json publishes, or
// a folder of the same files named in GRACE_FUZZ_SPACE (EldenNet's, written by its own tool).
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fake_face.h"
#include "grace/abi/drawlist.h"
#include "grace/draw/tessellate.h"
#include "grace/protocol/codec.h"
#include "grace/tokens.h"
#include "grace/view/page_view.h"
#include "grace/view/structure.h"

namespace {

using grace::protocol::Json;
using namespace grace::view;

constexpr grace::draw::Atlas kAtlas{test::kAtlas, 0.5f / 64, 0.5f / 64};
constexpr int kSteps = 60;  // a session's, at most

struct Space {
  std::string id;
  grace::protocol::SpacePages pages;
  grace::protocol::SettingsDescription settings;
  std::vector<std::pair<std::string, Json>> topics;
  Json paged = Json::object();  // its page commands' rows, by command
};

std::string read(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}

std::optional<Space> from(std::string_view id, const std::string& folder, std::string_view pages, std::string_view settings) {
  Space out;
  out.id = id;
  out.pages = test::decoded<grace::protocol::SpacePages>(pages);
  out.settings = test::decoded<grace::protocol::SettingsDescription>(settings);
  const Json topics = Json::parse(read(folder + "/topics.json"), nullptr, false);
  const Json& bodies = topics.is_object() && topics.contains("topics") ? topics["topics"] : topics;
  if (!bodies.is_object() || bodies.empty()) {
    return std::nullopt;
  }
  for (const auto& [topic, body] : bodies.items()) {
    out.topics.emplace_back(topic, body);
  }
  const Json paged = Json::parse(read(folder + "/paged.json"), nullptr, false);
  if (paged.is_object() && paged.contains("commands")) {
    out.paged = paged["commands"];
  }
  return out;
}

const std::vector<Space>& spaces() {
  static const std::vector<Space> all = [] {
    std::vector<Space> out;
    const auto add = [&](std::optional<Space> space, const std::string& folder) {
      if (!space) {
        std::fprintf(stderr, "no topics in %s\n", folder.c_str());
        std::exit(2);
      }
      out.push_back(std::move(*space));
    };
    if (const char* folder = std::getenv("GRACE_FUZZ_SPACE")) {
      const std::string at(folder);
      add(from("folder", at, read(at + "/pages.json"), read(at + "/settings.json")), at);
    } else {
      for (const char* id : {"demo", "graceui"}) {
        const std::string at = std::string(GRACE_FIXTURES) + "/" + id;
        add(from(id, at, test::space(id).pages, test::space(id).settings), at);
      }
    }
    return out;
  }();
  return all;
}

// The input, a byte at a time; nothing but zeros past its end, where the session ends too.
struct Bytes {
  const std::uint8_t* at;
  const std::uint8_t* end;
  bool done() const { return at >= end; }
  std::uint8_t one() { return done() ? 0 : *at++; }
  std::size_t below(std::size_t n) {
    const std::size_t v = n > 256 ? static_cast<std::size_t>(one()) << 8 | one() : one();
    return n == 0 ? 0 : v % n;
  }
};

const std::array<std::string, 12>& words() {
  static const std::array<std::string, 12> all{
    "", " ", "one two", std::string(3000, 'w'), "a\nb\n\nc", std::string("nul\0in", 6), "\xF0\x9F\x95\xAF\xEF\xB8\x8F\xE2\x80\x8D",
    "\xE2\x80\xAE" "back" "\xE2\x80\xAC", "https://example.com/a", "2026-12-25T21:00:00Z", "-1e999", "\t%s%n{}",
  };
  return all;
}

// One change somewhere in a body: walked to by the input's bytes, its root still an object.
void change(Json& body, Bytes& in, const Space& space) {
  Json* at = &body;
  Json* over = nullptr;  // what holds it
  std::string key;
  for (int depth = 0; depth < 8 && at->is_structured() && !at->empty(); ++depth) {
    if (depth > 0 && in.below(4) == 0) {
      break;
    }
    const std::size_t i = in.below(at->size());
    over = at;
    if (at->is_object()) {
      auto it = at->begin();
      std::advance(it, static_cast<std::ptrdiff_t>(i));
      key = it.key();
      at = &it.value();
    } else {
      at = &(*at)[i];
    }
  }
  if (over == nullptr) {
    return;
  }
  switch (in.below(14)) {
    case 0: *at = nullptr; break;
    case 1: *at = in.below(2) == 0; break;
    case 2: *at = static_cast<int>(in.one()) - 128; break;
    case 3: {
      constexpr std::array<double, 6> odd{1e308, -1e308, 0.1, 1e-300, 9007199254740993.0, -0.0};
      *at = odd[in.below(odd.size())];
      break;
    }
    case 4: case 5: *at = words()[in.below(words().size())]; break;
    case 6: *at = Json::array(); break;
    case 7: *at = Json::object(); break;
    case 8:  // a list's first as often as the byte says, or this one a list of itself
      if (at->is_array() && !at->empty()) {
        auto& all = at->get_ref<Json::array_t&>();
        const Json first = all.front();
        all.insert(all.end(), in.one(), first);
      } else {
        const Json one = *at;
        *at = Json::array({one, one});
      }
      break;
    case 9:
      if (over->is_object()) {
        over->erase(key);
      }
      break;
    case 10: {  // another topic's body in its place
      const Json other = space.topics[in.below(space.topics.size())].second;
      *at = other;
      break;
    }
    case 11:  // its neighbour's value
      if (over->is_object()) {
        auto it = over->begin();
        std::advance(it, static_cast<std::ptrdiff_t>(in.below(over->size())));
        const Json value = it.value();
        *at = value;
      }
      break;
    case 12:
      if (at->is_string()) {
        const std::string word = at->get<std::string>();
        *at = word + words()[in.below(words().size())] + word;
      }
      break;
    default:  // a long whole number, as an id or a time in milliseconds is
      *at = std::int64_t{1} << in.below(63);
  }
}

struct Session {
  const Space& space;
  PageView view;
  std::vector<std::string> pages;
  std::vector<std::string> sent;        // the elements commands came from, for their answers
  std::vector<std::string> named;       // those commands' names
  std::int64_t now = 1000;
  Viewport port{1920, 1080, 1};
  DisplayList list;

  explicit Session(const Space& s) : space(s) {}

  // The page drawn and checked as GraceUI's thread draws it for the present thread: refused or past the bounds, a
  // finding.
  void draw() {
    static const Fonts fonts = test::fonts();
    view.layout(port, fonts, list);
    grace::abi::DrawListData out;
    grace::draw::tessellate(list, grace::tokens::kGrace.colour, kAtlas, out);
    grace::abi::DrawContext context;
    context.width = static_cast<std::uint32_t>(port.width);
    context.height = static_cast<std::uint32_t>(port.height);
    context.atlas = kAtlas.texture;
    context.atlas_generation = 1;
    out.atlas_generation = 1;
    context.vertices_max = grace::draw::kMenuVerticesMax;
    const grace::abi::Refusal refusal = grace::abi::check_draw_list(out, context);
    if (refusal != grace::abi::Refusal::none) {
      std::fprintf(stderr, "refused (%s) on %s, focus %s, %.0f x %.0f at %.2f: %zu vertices, %zu commands, %zu items\n",
                   grace::abi::refusal_name(refusal), std::string(view.page()).c_str(), view.focused().c_str(), port.width,
                   port.height, port.scale, out.vertices.size(), out.commands.size(), list.items.size());
      __builtin_trap();
    }
  }

  void took(const Action& action) {
    if (action.kind == Action::Kind::command) {
      sent.push_back(view.focused());
      named.push_back(action.command.name);
    }
  }

  void ask(Bytes& in) {
    for (const PageView::PageRequest& request : view.take_page_requests()) {
      grace::protocol::Result result;
      result.ok = true;
      const auto rows = space.paged.find(request.command.name);
      if (rows == space.paged.end()) {
        result.ok = in.below(2) == 0;
      } else {
        result.body = answer_page(*rows, request.command.args);
        if (in.below(3) == 0) {
          change(*result.body, in, space);
        }
      }
      view.page_answer(request.where, result);
    }
  }

  void answer(Bytes& in) {
    if (sent.empty()) {
      return;
    }
    const std::size_t i = in.below(sent.size());
    const std::string where = sent[i];
    grace::protocol::Result result;
    result.ok = in.below(3) != 0;
    if (in.below(2) == 0) {
      result.detail = words()[in.below(words().size())];
    }
    if (in.below(2) == 0) {
      result.body = space.topics[in.below(space.topics.size())].second;
      change(*result.body, in, space);
    }
    view.finished(named[i]);
    view.editor_answer(where, result);
    if (*result.ok) {
      view.accepted(where, result.detail.value_or(""));
    } else {
      view.refused(where, result.detail.value_or("No."));
    }
    if (view.capture_open()) {
      view.capture_answered(*result.ok, in.below(2) == 0, result.detail.value_or(""));
    }
    sent.erase(sent.begin() + static_cast<std::ptrdiff_t>(i));
    named.erase(named.begin() + static_cast<std::ptrdiff_t>(i));
  }

  void step(Bytes& in) {
    switch (in.below(16)) {
      case 0: case 1: view.open(pages[in.below(pages.size())]); break;
      case 2: case 3: case 4: case 5: {
        const std::uint8_t b = in.one();
        const std::uint8_t times = in.one();
        for (int i = 0; i <= times % 12; ++i) {
          took(view.input(Input{static_cast<Key>(b % 19), times >= 0xF0, (times & 0x10) != 0, (times & 0x20) != 0 && i > 0}));
        }
        break;
      }
      case 6: case 7: case 8: {
        const auto& [topic, body] = space.topics[in.below(space.topics.size())];
        Json changed = body;
        for (std::size_t n = in.below(4); n > 0; --n) {
          change(changed, in, space);
        }
        if (changed.is_object()) {
          view.set_topic(topic, changed);
        }
        break;
      }
      case 9: {
        const auto kind = static_cast<Pointer::Kind>(in.below(5));
        const float x = port.width * static_cast<float>(in.one()) / 255;
        const float y = port.height * static_cast<float>(in.one()) / 255;
        took(view.pointer(Pointer{kind, x, y, static_cast<float>(in.one()) / 16 - 8, static_cast<std::uint8_t>(in.below(3))}));
        break;
      }
      case 10:
        if (view.awaiting_key()) {
          took(view.captured(in.below(2) == 0 ? "Ctrl+K" : words()[in.below(words().size())]));
        } else {
          for (std::size_t n = in.below(6); n > 0; --n) {
            took(view.edit(PageView::EditInput{static_cast<PageView::EditKey>(in.below(14)), in.below(2) == 0, in.below(3) == 0}));
          }
        }
        break;
      case 11:
        if (in.below(2) == 0) {
          took(view.pasted(words()[in.below(words().size())]));
        } else {
          constexpr std::array<char32_t, 8> odd{U'a', U'7', U'.', U'-', U' ', 0x1F56F, 0x301, 0xFFFD};
          for (std::size_t n = in.below(9); n > 0; --n) {
            took(view.typed(odd[in.below(odd.size())]));
          }
        }
        break;
      case 12: view.tick(now += static_cast<std::int64_t>(in.one()) * 40); break;
      case 13: {
        PageView next = view;  // as grace-dev's walk goes on, the first one gone (D469)
        view = std::move(next);
        break;
      }
      case 14: answer(in); break;
      default: settings(in);
    }
    ask(in);
  }

  void settings(Bytes& in) {
    // The windows a game is played in, a narrow and a flat one too, at each Menu size (ui.scale): 1 at 1080 pixels high.
    constexpr std::array<std::pair<float, float>, 9> kWindows{{{1920, 1080}, {1280, 800}, {1280, 720}, {640, 480},
                                                               {800, 600}, {3440, 1440}, {3840, 2160}, {1080, 1920},
                                                               {1600, 400}}};
    switch (in.below(9)) {
      case 0: {
        const auto [width, height] = kWindows[in.below(kWindows.size())];
        port = Viewport{width, height, height / 1080 * (0.75f + 0.25f * static_cast<float>(in.below(4)))};
        break;
      }
      case 1: view.set_compact_rows(in.below(2) == 0); break;
      case 2: view.set_pad_mode(in.below(2) == 0); break;
      case 3: view.set_live_mode(static_cast<PageView::LiveMode>(in.below(3))); break;
      case 4: view.set_increment(in.below(2) == 0 ? "" : "0.4"); break;
      case 5: view.set_reduce_motion(in.below(2) == 0); break;
      case 6: view.focus_map_on_open(); break;
      case 7: {
        Json values = Json::object();
        for (std::size_t n = in.below(6); n > 0 && !space.settings.settings.empty(); --n) {
          const auto& setting = space.settings.settings[in.below(space.settings.settings.size())];
          Json value = Json::object({{"v", 1}});
          change(value, in, space);
          values[setting.key] = value.is_object() && value.contains("v") ? value["v"] : Json();
        }
        view.set_values(values);
        break;
      }
      default:
        if (view.sheet_open()) {
          view.close_sheet();
        } else {
          view.show_sheet({words()[in.below(words().size())], words()[in.below(words().size())],
                           {words()[in.below(words().size())], "two"}});
        }
    }
  }
};

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  Bytes in{data, data + size};
  const Space& space = spaces()[in.below(spaces().size())];
  Session session(space);
  std::string why;
  if (!session.view.load(space.pages, space.settings, why)) {
    __builtin_trap();
  }
  session.pages = session.view.page_ids();
  if (in.below(8) != 0) {  // as a mod that has answered already; else its topics come one by one
    for (const auto& [topic, body] : space.topics) {
      if (body.is_object()) {
        session.view.set_topic(topic, body);
      }
    }
  }
  session.view.open(session.pages[in.below(session.pages.size())]);
  session.draw();
  for (int i = 0; i < kSteps && !in.done(); ++i) {
    session.step(in);
    if (in.below(4) != 0) {  // now and then two steps in one frame
      session.draw();
    }
  }
  session.draw();
  return 0;
}
