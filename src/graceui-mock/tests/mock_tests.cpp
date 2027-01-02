// SPDX-License-Identifier: MIT
// The mock of ABI 1 (D285): its table, its answers as GraceUI's, what it records, the events it gives poll, and a mod's
// logic in C tested on it end to end.
#include <doctest/doctest.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "graceui_mock.h"

extern "C" {
GraceUiStatus c_mod_start(const GraceUiApi1* api);
int c_mod_poll(void);
}

namespace {

struct Connected {
  GraceUiStatus status = GRACEUI_REFUSED;
  GraceUiConnectAnswer answer{};
};

Connected connect(const char* id, std::uint32_t floor = 0, std::uint32_t abi_minor = GRACEUI_ABI1_MINOR) {
  GraceUiConnectRequest request{};
  request.size = sizeof request;
  request.abi_minor = abi_minor;
  request.version = GRACEUI_VERSION_PACK(1, 0, 0);
  request.floor = floor;
  request.id = id;
  request.id_length = std::strlen(id);
  request.name = "A mod";
  request.name_length = 5;
  Connected out;
  out.answer.size = sizeof out.answer;
  out.status = graceui_mock_api()->connect(&request, &out.answer);
  return out;
}

GraceUiStatus register_space(GraceUiConsumer me) {
  static const char pages[] = R"({"space":"a-mod","name":"A mod","minor":0,"categories":[],"pages":[],"topics":[],"commands":[]})";
  static const char settings[] = R"({"schema":{"number":1,"hash":"0"},"settings":[]})";
  GraceUiSpaceDesc space{};
  space.size = sizeof space;
  space.views = GRACEUI_VIEW_BROWSER;
  space.pages = pages;
  space.pages_length = sizeof pages - 1;
  space.settings = settings;
  space.settings_length = sizeof settings - 1;
  space.increment = "0.2";
  space.increment_length = 3;
  return graceui_mock_api()->register_pages(me, &space);
}

GraceUiStatus publish(GraceUiConsumer me, std::string_view frame) {
  return graceui_mock_api()->publish(me, frame.data(), frame.size());
}

GraceUiStatus notice(GraceUiConsumer me, std::string_view text, std::uint32_t key = 0) {
  GraceUiNotice n{};
  n.size = sizeof n;
  n.key = key;
  n.text = text.data();
  n.text_length = text.size();
  return graceui_mock_api()->notice(me, &n);
}

struct Polled {
  GraceUiStatus status = GRACEUI_REFUSED;
  GraceUiEvent event{};
  std::string frame;
};

Polled poll(GraceUiConsumer me, std::uint32_t size = sizeof(GraceUiEvent), std::uint64_t capacity = 4096) {
  static char buffer[GRACEUI_FRAME_FROM_PAGE_MAX];
  Polled out;
  out.event.size = size;
  out.event.frame = buffer;
  out.event.frame_capacity = capacity;
  out.status = graceui_mock_api()->poll(me, &out.event);
  if (out.status == GRACEUI_OK && out.event.frame_length != 0) {
    out.frame.assign(buffer, static_cast<std::size_t>(out.event.frame_length));
  }
  return out;
}

std::uint64_t make_panel(GraceUiConsumer me, std::uint32_t layer = GRACEUI_LAYER_PANEL,
                         std::uint32_t flags = GRACEUI_PANEL_TAKES_INPUT) {
  GraceUiPanelDesc desc{};
  desc.size = sizeof desc;
  desc.layer = layer;
  desc.flags = flags;
  desc.width = 100;
  desc.height = 50;
  std::uint64_t id = 0;
  REQUIRE(graceui_mock_api()->create_panel(me, &desc, &id) == GRACEUI_OK);
  return id;
}

GraceUiInputAnswer request_input(GraceUiConsumer me, std::uint64_t panel, std::uint32_t flags = 0,
                                 std::uint32_t kind = GRACEUI_HOLDER_PANEL, GraceUiStatus* status = nullptr) {
  GraceUiInputRequest request{};
  request.size = sizeof request;
  request.kind = kind;
  request.wants = GRACEUI_WANT_KEYBOARD;
  request.panel = panel;
  request.flags = flags;
  GraceUiInputAnswer answer{};
  answer.size = sizeof answer;
  const GraceUiStatus got = graceui_mock_api()->request_input(me, &request, &answer);
  if (status != nullptr) {
    *status = got;
  }
  return answer;
}

GraceUiHotkeyDesc hotkey_desc(std::uint32_t key, const char* action, std::uint32_t chord = 0) {
  GraceUiHotkeyDesc desc{};
  desc.size = sizeof desc;
  desc.key = key;
  desc.pad_chord = chord;
  desc.action = action;
  desc.action_length = std::strlen(action);
  desc.name = "A hotkey";
  desc.name_length = 8;
  return desc;
}

GraceUiStatus register_hotkey(GraceUiConsumer me, const GraceUiHotkeyDesc& desc, std::uint32_t* id = nullptr) {
  std::uint32_t got = 0;
  const GraceUiStatus status = graceui_mock_api()->register_hotkey(me, &desc, &got);
  if (id != nullptr) {
    *id = got;
  }
  return status;
}

GraceUiStatus world(GraceUiConsumer me, std::uint32_t flags) {
  GraceUiWorldState state{};
  state.size = sizeof state;
  state.flags = flags;
  return graceui_mock_api()->set_world_state(me, &state);
}

}  // namespace

TEST_CASE("a fresh mock: the table of this header's minor, this GraceUI's version and its caps but wake") {
  graceui_mock_reset();
  const GraceUiApi1* api = graceui_mock_api();
  CHECK(api->size == sizeof(GraceUiApi1));
  CHECK(api->abi_minor == GRACEUI_ABI1_MINOR);
  CHECK(api->graceui_version == GRACEUI_VERSION_PACK(GRACE_BUILD_MAJOR, GRACE_BUILD_MINOR, GRACE_BUILD_PATCH));
  CHECK(api->graceui_version == GRACEUI_MOCK_VERSION);  // the build's define, which its users see too
  CHECK(GRACEUI_API1_COVERS(api, answer_tile));
  for (const char* cap : {GRACEUI_CAP_NOTICES, GRACEUI_CAP_PAGES, GRACEUI_CAP_ON_PRESENT, GRACEUI_CAP_HOTKEY_PAUSE,
                          GRACEUI_CAP_TILES}) {
    CHECK(api->has_cap(cap, std::strlen(cap)) == 1);
  }
  CHECK(api->has_cap(GRACEUI_CAP_WAKE, 4) == 0);  // no wake event to give
  CHECK(api->has_cap("map", 3) == 0);
  CHECK(api->has_cap("page", 4) == 0);  // a cap's name whole, never its start
  graceui_mock_set_caps("notices panels");
  CHECK(api->has_cap("panels", 6) == 1);
  CHECK(api->has_cap("pages", 5) == 0);
  CHECK(graceui_mock_count(GRACEUI_MOCK_HAS_CAP) == 10);
}

TEST_CASE("an older minor: its table's size, its GraceUI's version and caps, and what it did not read") {
  graceui_mock_reset();
  graceui_mock_set_minor(4);
  const GraceUiApi1* api = graceui_mock_api();
  CHECK(api->abi_minor == 4);
  CHECK(api->graceui_version == GRACEUI_VERSION_PACK(0, 2, 16));
  CHECK(GRACEUI_API1_COVERS(api, describe_hotkey));
  CHECK_FALSE(GRACEUI_API1_COVERS(api, wake_event));
  CHECK_FALSE(GRACEUI_API1_COVERS(api, set_hotkey_enabled));
  CHECK(api->has_cap(GRACEUI_CAP_HOTKEY_BINDINGS, std::strlen(GRACEUI_CAP_HOTKEY_BINDINGS)) == 1);
  CHECK(api->has_cap(GRACEUI_CAP_ON_PRESENT, std::strlen(GRACEUI_CAP_ON_PRESENT)) == 0);
  graceui_mock_set_minor(2);
  const GraceUiConsumer me = connect("old-host-mod").answer.consumer;
  std::uint32_t id = 0;
  CHECK(register_hotkey(me, hotkey_desc(0x77, "trim", GRACEUI_PAD_CHORD(0x0001, 0x0020)), &id) == GRACEUI_OK);
  GraceUiHotkeyBinding binding{};
  binding.size = sizeof binding;
  graceui_mock_set_minor(4);  // describe it: the chord was never read by a GraceUI before 1.3
  CHECK(api->describe_hotkey(me, id, &binding) == GRACEUI_OK);
  CHECK(binding.bound == GRACEUI_HOTKEY_KEY_BOUND);
  CHECK(binding.pad_chord == 0);
  graceui_mock_set_minor(5);
  CHECK(graceui_mock_push_hotkey(me, id, 1) == 1);
  CHECK(poll(me).event.hotkey_by == 0);  // before ABI 1.7 nothing is written there
  graceui_mock_set_minor(0);
  CHECK(GRACEUI_API1_COVERS(api, log));
  CHECK_FALSE(GRACEUI_API1_COVERS(api, set_caret));
  graceui_mock_set_version(GRACEUI_VERSION_PACK(0, 1, 9));
  CHECK(api->graceui_version == GRACEUI_VERSION_PACK(0, 1, 9));
  graceui_mock_set_minor(99);
  CHECK(api->abi_minor == GRACEUI_ABI1_MINOR);
}

TEST_CASE("connect answers as GraceUI does") {
  graceui_mock_reset();
  const Connected first = connect("first-mod");
  CHECK(first.status == GRACEUI_OK);
  CHECK(first.answer.consumer == 1);
  CHECK(first.answer.display_width == 1920);
  CHECK(first.answer.ui_scale == doctest::Approx(1.0));
  CHECK(connect("first-mod").status == GRACEUI_DUPLICATE_ID);
  CHECK(connect("second").answer.consumer == 2);
  const Connected bad = connect("No Caps");
  CHECK(bad.status == GRACEUI_REFUSED);
  CHECK(bad.answer.reason == GRACEUI_REFUSED_ID);
  CHECK(bad.answer.consumer == 0);
  graceui_mock_set_version(GRACEUI_VERSION_PACK(0, 2, 10));
  const Connected old = connect("needs-newer", GRACEUI_VERSION_PACK(0, 2, 70));
  CHECK(old.status == GRACEUI_TOO_OLD);
  CHECK(old.answer.floor == GRACEUI_VERSION_PACK(0, 2, 70));
  CHECK(old.answer.graceui_version == GRACEUI_VERSION_PACK(0, 2, 10));
  CHECK(graceui_mock_api()->connect(nullptr, nullptr) == GRACEUI_REFUSED);
  const GraceUiMockCall* last = graceui_mock_last(GRACEUI_MOCK_CONNECT);
  REQUIRE(last != nullptr);
  CHECK(last->status == GRACEUI_REFUSED);
  CHECK(std::string(graceui_mock_call(0)->text) == "first-mod");
  CHECK(graceui_mock_call(0)->value == GRACEUI_ABI1_MINOR);
}

TEST_CASE("the notice-only mode: inactive with a handle, notices with the anti-cheat's reason alone") {
  graceui_mock_reset();
  graceui_mock_set_inactive(GRACEUI_INACTIVE_ANTI_CHEAT);
  const Connected mod = connect("quiet-mod");
  CHECK(mod.status == GRACEUI_INACTIVE);
  CHECK(mod.answer.reason == GRACEUI_INACTIVE_ANTI_CHEAT);
  REQUIRE(mod.answer.consumer != 0);
  CHECK(notice(mod.answer.consumer, "Only notices now.") == GRACEUI_OK);
  CHECK(register_space(mod.answer.consumer) == GRACEUI_INACTIVE);
  CHECK(poll(mod.answer.consumer).status == GRACEUI_INACTIVE);
  CHECK(graceui_mock_api()->log(mod.answer.consumer, GRACEUI_LOG_INFO, "x", 1) == GRACEUI_INACTIVE);
  CHECK(graceui_mock_api()->disconnect(mod.answer.consumer) == GRACEUI_OK);
  CHECK(notice(mod.answer.consumer, "Gone.") == GRACEUI_NOT_CONNECTED);
  graceui_mock_set_inactive(GRACEUI_INACTIVE_HOST_FAILED);
  const Connected dark = connect("dark-mod");
  CHECK(dark.status == GRACEUI_INACTIVE);
  CHECK(notice(dark.answer.consumer, "Nothing is drawn.") == GRACEUI_INACTIVE);
}

TEST_CASE("log: provided from ABI 1.14 (D323), declared but not yet before it; its line kept for the test") {
  graceui_mock_reset();
  GraceUiConsumer me = connect("a-mod").answer.consumer;
  CHECK(graceui_mock_api()->log(me, GRACEUI_LOG_WARNING, "a line", 6) == GRACEUI_OK);
  CHECK(std::string(graceui_mock_last(GRACEUI_MOCK_LOG)->text) == "a line");
  CHECK(graceui_mock_last(GRACEUI_MOCK_LOG)->id == GRACEUI_LOG_WARNING);
  CHECK(graceui_mock_api()->log(me, 3, "x", 1) == GRACEUI_REFUSED);
  CHECK(graceui_mock_api()->log(me, GRACEUI_LOG_INFO, "", 0) == GRACEUI_REFUSED);
  CHECK(graceui_mock_api()->log(me, GRACEUI_LOG_INFO, nullptr, 3) == GRACEUI_REFUSED);
  CHECK(graceui_mock_api()->has_cap(GRACEUI_CAP_LOG, sizeof GRACEUI_CAP_LOG - 1) != 0);
  // At ABI 1.13 GraceUI declared the slot and answered not yet.
  graceui_mock_reset();
  graceui_mock_set_minor(13);
  me = connect("a-mod").answer.consumer;
  CHECK(graceui_mock_api()->log(me, GRACEUI_LOG_WARNING, "a line", 6) == GRACEUI_NOT_YET);
  CHECK(std::string(graceui_mock_last(GRACEUI_MOCK_LOG)->text) == "a line");
  CHECK(graceui_mock_api()->has_cap(GRACEUI_CAP_LOG, sizeof GRACEUI_CAP_LOG - 1) == 0);
}

TEST_CASE("a refused call's text is never read past its slot's bound") {
  graceui_mock_reset();
  const GraceUiConsumer me = connect("a-mod").answer.consumer;
  static const char tiny[] = "x";
  GraceUiNotice n{};
  n.size = sizeof n;
  n.text = tiny;
  n.text_length = GRACEUI_NOTICE_TEXT_MAX + 1;  // a length the mod's buffer does not have: ASan would see a read
  CHECK(graceui_mock_api()->notice(me, &n) == GRACEUI_REFUSED);
  CHECK(graceui_mock_last(GRACEUI_MOCK_NOTICE)->text_length == 0);
  n.text_length = UINT64_MAX;
  CHECK(graceui_mock_api()->notice(me, &n) == GRACEUI_REFUSED);
  CHECK(graceui_mock_api()->publish(me, tiny, UINT64_MAX) == GRACEUI_NOT_YET);
  CHECK(graceui_mock_last(GRACEUI_MOCK_PUBLISH)->text_length == 0);
}

TEST_CASE("a call's record holds until reset, however many calls come after it") {
  graceui_mock_reset();
  const GraceUiConsumer me = connect("a-mod").answer.consumer;
  REQUIRE(notice(me, "The first.") == GRACEUI_OK);
  const GraceUiMockCall* first = graceui_mock_last(GRACEUI_MOCK_NOTICE);
  for (int i = 0; i < 5000; ++i) {
    notice(me, "Another.");
  }
  CHECK(std::string(first->text) == "The first.");
  CHECK(graceui_mock_count(GRACEUI_MOCK_NOTICE) == 5001);
  CHECK(graceui_mock_call(graceui_mock_call_count()) == nullptr);
}

TEST_CASE("a space: registered once, published to after, every frame recorded as given") {
  graceui_mock_reset();
  const GraceUiConsumer me = connect("a-mod").answer.consumer;
  CHECK(publish(me, R"({"v":1,"t":"state"})") == GRACEUI_NOT_YET);
  CHECK(register_space(me) == GRACEUI_OK);
  CHECK(register_space(me) == GRACEUI_DUPLICATE_ID);
  CHECK(publish(me, R"({"v":1,"t":"state","space":"a-mod","topic":"t","rev":1,"body":{}})") == GRACEUI_OK);
  CHECK(publish(me, "") == GRACEUI_REFUSED);
  CHECK(graceui_mock_last(GRACEUI_MOCK_PUBLISH)->status == GRACEUI_REFUSED);
  CHECK(graceui_mock_count(GRACEUI_MOCK_PUBLISH) == 3);
  CHECK(std::string(graceui_mock_call(graceui_mock_call_count() - 2)->text).find("\"rev\":1") != std::string::npos);
  CHECK(std::string(graceui_mock_last(GRACEUI_MOCK_REGISTER_PAGES)->text).empty());  // the refused second one's
  for (int i = 1; i < 16; ++i) {
    const std::string id = "space-" + std::to_string(i);
    REQUIRE(register_space(connect(id.c_str()).answer.consumer) == GRACEUI_OK);
  }
  CHECK(register_space(connect("seventeenth").answer.consumer) == GRACEUI_FULL);
}

TEST_CASE("poll: frames into the mod's buffer, a full one kept, events its size cannot hold passed by") {
  graceui_mock_reset();
  const GraceUiConsumer me = connect("a-mod").answer.consumer;
  CHECK(poll(me).event.kind == GRACEUI_EVENT_NONE);
  const std::string sub = R"({"v":1,"t":"sub","space":"a-mod","id":1,"topic":"t"})";
  CHECK(graceui_mock_push_frame(me, GRACEUI_EVENT_WATCHED, sub.c_str()) == 1);
  const Polled tight = poll(me, sizeof(GraceUiEvent), 8);
  CHECK(tight.status == GRACEUI_FULL);
  CHECK(tight.event.frame_length == sub.size());
  const Polled watched = poll(me);
  CHECK(watched.status == GRACEUI_OK);
  CHECK(watched.event.kind == GRACEUI_EVENT_WATCHED);
  CHECK(watched.frame == sub);

  // A mod of GraceUI 0.1's event size: a frame waits for a poll of 0.2's size; a hotkey's press comes.
  std::uint32_t hotkey = 0;
  REQUIRE(register_hotkey(me, hotkey_desc(0x7A, "open"), &hotkey) == GRACEUI_OK);
  CHECK(graceui_mock_push_frame(me, GRACEUI_EVENT_COMMAND, R"({"v":1,"t":"cmd"})") == 2);
  CHECK(graceui_mock_push_hotkey(me, hotkey, 2) == 1);
  const Polled small = poll(me, 16);
  CHECK(small.event.kind == GRACEUI_EVENT_HOTKEY);
  CHECK(small.event.count == 2);
  CHECK(poll(me, 16).event.kind == GRACEUI_EVENT_NONE);
  const Polled command = poll(me);
  CHECK(command.event.kind == GRACEUI_EVENT_COMMAND);
  CHECK(command.event.reply == 2);

  GraceUiEvent tiny{};
  tiny.size = 4;  // too small to name its kind
  tiny.kind = GRACEUI_EVENT_DISPLAY;
  CHECK(graceui_mock_push_event(me, &tiny) == 0);
  CHECK(graceui_mock_push_frame(99, GRACEUI_EVENT_WATCHED, sub.c_str()) == 0);
}

TEST_CASE("poll's order is GraceUI's: a holder's, the display, hotkeys, then frames") {
  graceui_mock_reset();
  const GraceUiConsumer me = connect("a-mod").answer.consumer;
  std::uint32_t hotkey = 0;
  REQUIRE(register_hotkey(me, hotkey_desc(0x7A, "open"), &hotkey) == GRACEUI_OK);
  graceui_mock_push_frame(me, GRACEUI_EVENT_WATCHED, R"({"v":1,"t":"sub"})");
  graceui_mock_push_hotkey(me, hotkey, 1);
  GraceUiEvent display{};
  display.size = sizeof display;
  display.kind = GRACEUI_EVENT_DISPLAY;
  display.display_width = 2560;
  graceui_mock_push_event(me, &display);
  GraceUiEvent key{};
  key.size = sizeof key;
  key.kind = GRACEUI_EVENT_KEY;
  key.key = 0x41;
  graceui_mock_push_event(me, &key);
  CHECK(poll(me, static_cast<std::uint32_t>(offsetof(GraceUiEvent, display_width))).event.kind == GRACEUI_EVENT_KEY);
  // An event of ABI 1.1's size cannot hold the display: the hotkey comes before it.
  CHECK(poll(me, static_cast<std::uint32_t>(offsetof(GraceUiEvent, display_width))).event.kind == GRACEUI_EVENT_HOTKEY);
  const Polled shown = poll(me);
  CHECK(shown.event.kind == GRACEUI_EVENT_DISPLAY);
  CHECK(shown.event.display_width == 2560);
  CHECK(poll(me).event.kind == GRACEUI_EVENT_WATCHED);
  CHECK(graceui_mock_last(GRACEUI_MOCK_POLL)->id == GRACEUI_EVENT_WATCHED);
}

TEST_CASE("answer: a command's reply taken once, by the mod it was for") {
  graceui_mock_reset();
  const GraceUiConsumer me = connect("a-mod").answer.consumer;
  const GraceUiConsumer other = connect("other").answer.consumer;
  REQUIRE(register_space(me) == GRACEUI_OK);
  const std::uint64_t reply = graceui_mock_push_frame(me, GRACEUI_EVENT_COMMAND, R"({"v":1,"t":"cmd","id":7})");
  const std::string ok = R"({"v":1,"t":"result","space":"a-mod","id":7,"ok":true})";
  CHECK(graceui_mock_answer_to(reply) == nullptr);
  CHECK(graceui_mock_api()->answer(other, reply, ok.data(), ok.size()) == GRACEUI_REFUSED);
  CHECK(graceui_mock_api()->answer(me, reply, ok.data(), ok.size()) == GRACEUI_OK);
  CHECK(graceui_mock_api()->answer(me, reply, ok.data(), ok.size()) == GRACEUI_REFUSED);
  CHECK(graceui_mock_api()->answer(me, 999, ok.data(), ok.size()) == GRACEUI_REFUSED);
  REQUIRE(graceui_mock_answer_to(reply) != nullptr);
  CHECK(std::string(graceui_mock_answer_to(reply)) == ok);
}

TEST_CASE("a command answered with a file: checked as GraceUI checks it, kept for the test (ABI 1.24, D464)") {
  graceui_mock_reset();
  const GraceUiApi1* api = graceui_mock_api();
  const GraceUiConsumer me = connect("logs-mod").answer.consumer;
  CHECK(api->has_cap(GRACEUI_CAP_FILES, std::strlen(GRACEUI_CAP_FILES)) == 1);
  const std::uint64_t reply = graceui_mock_push_frame(me, GRACEUI_EVENT_COMMAND, "{}");
  REQUIRE(reply != 0);
  const std::string ok = R"({"v":1,"t":"result","space":"logs-mod","id":0,"ok":true})";
  const std::string name = "mod-logs-2026-12-25-0130.7z";
  const std::vector<std::uint8_t> bytes = {0x37, 0x7A, 0, 1, 2};
  GraceUiFile file{};
  file.size = sizeof file;
  file.name = name.data();
  file.name_length = name.size();
  file.bytes = bytes.data();
  file.length = bytes.size();
  const auto give = [&](const GraceUiFile* f) { return api->answer_file(me, reply, ok.data(), ok.size(), f); };
  CHECK(give(nullptr) == GRACEUI_REFUSED);
  for (const char* bad : {"logs.exe", "../logs.7z", ".7z", "", "logs"}) {
    CAPTURE(bad);
    GraceUiFile wrong = file;
    wrong.name = bad;
    wrong.name_length = std::strlen(bad);
    CHECK(give(&wrong) == GRACEUI_REFUSED);
  }
  GraceUiFile empty = file;
  empty.length = 0;
  CHECK(give(&empty) == GRACEUI_REFUSED);
  CHECK(graceui_mock_file_answer(reply, nullptr, nullptr, nullptr) == 0);
  CHECK(graceui_mock_answer_to(reply) == nullptr);  // and it still waits
  CHECK(give(&file) == GRACEUI_OK);
  CHECK(give(&file) == GRACEUI_REFUSED);  // once
  const char* kept = nullptr;
  const std::uint8_t* held = nullptr;
  std::uint64_t length = 0;
  REQUIRE(graceui_mock_file_answer(reply, &kept, &held, &length) == 1);
  CHECK(std::string(kept) == name);
  CHECK(std::vector<std::uint8_t>(held, held + length) == bytes);
  CHECK(std::string(graceui_mock_answer_to(reply)) == ok);
  graceui_mock_reset();
  graceui_mock_set_minor(23);
  CHECK_FALSE(GRACEUI_API1_COVERS(graceui_mock_api(), answer_file));
  CHECK(graceui_mock_api()->has_cap(GRACEUI_CAP_FILES, std::strlen(GRACEUI_CAP_FILES)) == 0);
}

TEST_CASE("a tile request: polled as its frame, answered once by answer_tile, held to its kind's length (D298)") {
  graceui_mock_reset();
  const GraceUiConsumer me = connect("a-mod").answer.consumer;
  const GraceUiConsumer other = connect("other").answer.consumer;
  const GraceUiConsumer old = connect("old-mod", 0, 11).answer.consumer;
  REQUIRE(register_space(me) == GRACEUI_OK);
  CHECK(graceui_mock_api()->has_cap(GRACEUI_CAP_TILES, std::strlen(GRACEUI_CAP_TILES)) == 1);
  CHECK(graceui_mock_push_tile(old, "isle", "image", 1, 0, 0, 0) == 0);  // never asked of a mod before 1.12
  CHECK(graceui_mock_push_tile(me, "Isle", "image", 1, 0, 0, 0) == 0);   // not a name the route takes
  CHECK(graceui_mock_push_tile(me, "isle", "texture", 1, 0, 0, 0) == 0);
  const std::uint64_t height = graceui_mock_push_tile(me, "isle", "height", 4, 1, 3, 2);
  const std::uint64_t image = graceui_mock_push_tile(me, "isle", "image", 4, 0, 0, 0);
  const std::uint64_t late = graceui_mock_push_tile(me, "isle", "image", 4, 0, 1, 0);
  REQUIRE(height != 0);
  const Polled polled = poll(me);
  REQUIRE(polled.status == GRACEUI_OK);
  CHECK(polled.event.kind == GRACEUI_EVENT_TILE);
  CHECK(polled.event.reply == height);
  CHECK(polled.frame == R"({"v":1,"t":"tile","space":"a-mod","map":"isle","kind":"height","rev":4,"level":1,"x":3,"y":2})");
  std::vector<std::uint8_t> bytes(GRACEUI_TILE_IMAGE_LENGTH, 9);
  GraceUiTile tile{};
  tile.size = sizeof tile;
  tile.status = GRACEUI_TILE_BYTES;
  tile.bytes = bytes.data();
  tile.length = GRACEUI_TILE_IMAGE_LENGTH;  // an image's length for a height tile
  CHECK(graceui_mock_api()->answer_tile(me, height, &tile) == GRACEUI_REFUSED);
  tile.length = GRACEUI_TILE_HEIGHT_LENGTH;
  CHECK(graceui_mock_api()->answer_tile(other, height, &tile) == GRACEUI_REFUSED);
  CHECK(graceui_mock_api()->answer_tile(me, height, nullptr) == GRACEUI_REFUSED);
  const std::string ok = R"({"v":1,"t":"result","id":1,"ok":true})";
  CHECK(graceui_mock_api()->answer(me, height, ok.data(), ok.size()) == GRACEUI_REFUSED);  // a tile's is answer_tile's
  CHECK(graceui_mock_tile_answer(height, nullptr, nullptr, nullptr) == 0);
  CHECK(graceui_mock_api()->answer_tile(me, height, &tile) == GRACEUI_OK);
  CHECK(graceui_mock_api()->answer_tile(me, height, &tile) == GRACEUI_REFUSED);  // once
  std::uint32_t status = 0;
  const std::uint8_t* got = nullptr;
  std::uint64_t length = 0;
  REQUIRE(graceui_mock_tile_answer(height, &status, &got, &length) == 1);
  CHECK(status == GRACEUI_TILE_BYTES);
  CHECK(length == GRACEUI_TILE_HEIGHT_LENGTH);
  CHECK(got[0] == 9);
  // None with bytes is refused; none alone taken.
  GraceUiTile none{};
  none.size = sizeof none;
  none.status = GRACEUI_TILE_NONE;
  none.bytes = bytes.data();
  CHECK(graceui_mock_api()->answer_tile(me, image, &none) == GRACEUI_REFUSED);
  none.bytes = nullptr;
  CHECK(graceui_mock_api()->answer_tile(me, image, &none) == GRACEUI_OK);
  REQUIRE(graceui_mock_tile_answer(image, &status, &got, &length) == 1);
  CHECK(status == GRACEUI_TILE_NONE);
  CHECK(got == nullptr);
  CHECK(length == 0);
  // Past its time: too late once, then refused.
  CHECK(graceui_mock_time_out_tile(late) == 1);
  CHECK(graceui_mock_api()->answer_tile(me, late, &none) == GRACEUI_TOO_LATE);
  CHECK(graceui_mock_api()->answer_tile(me, late, &none) == GRACEUI_REFUSED);
  CHECK(graceui_mock_tile_answer(late, nullptr, nullptr, nullptr) == 0);
  CHECK(graceui_mock_time_out_tile(height) == 0);  // answered already
  CHECK(graceui_mock_last(GRACEUI_MOCK_ANSWER_TILE)->status == GRACEUI_REFUSED);
  CHECK(graceui_mock_last(GRACEUI_MOCK_ANSWER_TILE)->value == GRACEUI_TILE_NONE);
  // A GraceUI before 1.12 has no such slot.
  graceui_mock_set_minor(11);
  CHECK_FALSE(GRACEUI_API1_COVERS(graceui_mock_api(), answer_tile));
  CHECK(graceui_mock_api()->has_cap(GRACEUI_CAP_TILES, std::strlen(GRACEUI_CAP_TILES)) == 0);
}

TEST_CASE("hotkeys: defaults taken and refused as GraceUI's, described, paused and freed by a disconnect") {
  graceui_mock_reset();
  const GraceUiConsumer me = connect("a-mod").answer.consumer;
  const GraceUiConsumer old = connect("old-mod", 0, 2).answer.consumer;
  std::uint32_t first = 0;
  std::uint32_t second = 0;
  CHECK(register_hotkey(me, hotkey_desc(0x77, "trim"), &first) == GRACEUI_OK);
  CHECK(register_hotkey(old, hotkey_desc(0x77, "trim"), &second) == GRACEUI_UNBOUND);  // F8 is taken
  CHECK(second != 0);
  CHECK(std::string(graceui_mock_last(GRACEUI_MOCK_REGISTER_HOTKEY)->text) == "trim");
  CHECK(register_hotkey(me, hotkey_desc(0x74, "menu-like")) == GRACEUI_UNBOUND);  // the menu key, F5
  CHECK(register_hotkey(me, hotkey_desc(0x00, "none")) == GRACEUI_UNBOUND);     // no default at all
  GraceUiHotkeyBinding binding{};
  binding.size = sizeof binding;
  CHECK(graceui_mock_api()->describe_hotkey(me, first, &binding) == GRACEUI_OK);
  CHECK(binding.bound == GRACEUI_HOTKEY_KEY_BOUND);
  CHECK(binding.key == 0x77);
  CHECK(graceui_mock_api()->describe_hotkey(me, second, &binding) == GRACEUI_REFUSED);  // not its own
  CHECK(graceui_mock_api()->set_hotkey_enabled(me, first, 0) == GRACEUI_OK);
  CHECK(graceui_mock_hotkey_enabled(first) == 0);
  CHECK(graceui_mock_api()->set_hotkey_enabled(me, first, 1) == GRACEUI_OK);
  CHECK(graceui_mock_hotkey_enabled(first) == 1);

  const std::uint32_t chord = GRACEUI_PAD_CHORD(0x0001, 0x0020);  // D-pad Up, then View
  CHECK(register_hotkey(old, hotkey_desc(0, "chord", chord)) == GRACEUI_NOT_YET);  // built before ABI 1.3
  CHECK(register_hotkey(me, hotkey_desc(0x78, "both", chord)) == GRACEUI_OK);
  // A key free and a chord taken: unbound, as GraceUI's, and the key alone bound.
  std::uint32_t half = 0;
  CHECK(register_hotkey(me, hotkey_desc(0x79, "half", chord), &half) == GRACEUI_UNBOUND);
  CHECK(graceui_mock_api()->describe_hotkey(me, half, &binding) == GRACEUI_OK);
  CHECK(binding.bound == GRACEUI_HOTKEY_KEY_BOUND);

  for (const GraceUiHotkeyDesc& bad :
       {hotkey_desc(0x77, "trim"), hotkey_desc(0x1B, "esc"), hotkey_desc(0x10, "shift"), hotkey_desc(0x01, "click"),
        hotkey_desc(0, "same", GRACEUI_PAD_CHORD(0x0001, 0x0001)),
        hotkey_desc(0, "trigger", GRACEUI_PAD_CHORD(0x0400, 0x0001)), hotkey_desc(0x41, "Bad Name")}) {
    CHECK_MESSAGE(register_hotkey(me, bad) == GRACEUI_REFUSED, bad.action);
  }
  GraceUiHotkeyDesc alt_f4 = hotkey_desc(0x73, "quit");
  alt_f4.modifiers = GRACEUI_MOD_ALT;
  CHECK(register_hotkey(me, alt_f4) == GRACEUI_REFUSED);
  GraceUiHotkeyDesc odd = hotkey_desc(0x42, "odd");
  odd.modifiers = 8;
  CHECK(register_hotkey(me, odd) == GRACEUI_REFUSED);

  CHECK(graceui_mock_api()->disconnect(me) == GRACEUI_OK);
  const GraceUiConsumer again = connect("a-mod").answer.consumer;
  CHECK(register_hotkey(again, hotkey_desc(0x77, "trim")) == GRACEUI_OK);  // its old default freed
}

TEST_CASE("panels, textures and faces: the registration window, list bounds, warm-up") {
  graceui_mock_reset();
  const GraceUiConsumer me = connect("a-mod").answer.consumer;
  const GraceUiConsumer other = connect("other").answer.consumer;
  const std::uint64_t panel = make_panel(me);
  GraceUiPanelDesc no_layer{};
  no_layer.size = sizeof no_layer;
  no_layer.width = 10;
  no_layer.height = 10;
  std::uint64_t id = 0;
  CHECK(graceui_mock_api()->create_panel(me, &no_layer, &id) == GRACEUI_REFUSED);
  const std::uint32_t pixels[4] = {0, 0, 0, 0};
  GraceUiTextureDesc texture{};
  texture.size = sizeof texture;
  texture.width = 2;
  texture.height = 2;
  texture.row_bytes = 8;
  texture.pixels = pixels;
  std::uint64_t texture_id = 0;
  CHECK(graceui_mock_api()->register_texture(me, &texture, &texture_id) == GRACEUI_REFUSED);  // no format
  texture.format = GRACEUI_TEXTURE_RGBA8;
  CHECK(graceui_mock_api()->register_texture(me, &texture, &texture_id) == GRACEUI_OK);
  CHECK(texture_id == 1);
  texture.width = 2048;
  texture.height = 2048;  // 16 MiB: past a mod's 8
  texture.row_bytes = 8192;
  CHECK(graceui_mock_api()->register_texture(me, &texture, &texture_id) == GRACEUI_FULL);
  GraceUiDrawList list{};
  list.size = sizeof list;
  list.command_size = 0;
  CHECK(graceui_mock_api()->submit(me, panel, &list) == GRACEUI_REFUSED);  // a stride below 1.0's command
  texture.width = 2;
  texture.height = 2;
  texture.row_bytes = 8;
  CHECK(graceui_mock_api()->register_texture(me, &texture, &texture_id) == GRACEUI_TOO_LATE);  // closed all the same
  list.command_size = sizeof(GraceUiDrawCommand);
  CHECK(graceui_mock_api()->submit(me, panel, &list) == GRACEUI_OK);
  list.command_count = GRACEUI_DRAW_COMMANDS_MAX + 1;
  CHECK(graceui_mock_api()->submit(me, panel, &list) == GRACEUI_REFUSED);
  CHECK(graceui_mock_api()->submit(other, panel, &list) == GRACEUI_REFUSED);  // another mod's panel
  CHECK(graceui_mock_api()->show_panel(me, panel) == GRACEUI_OK);
  CHECK(graceui_mock_panel_shown(panel) == 1);

  const unsigned char font[4] = {0, 1, 0, 0};
  GraceUiFaceDesc face{};
  face.size = sizeof face;
  face.pixel_height = 20;
  face.data = font;
  face.data_length = sizeof font;
  std::uint32_t face_id = 0;
  CHECK(graceui_mock_api()->register_face(other, &face, &face_id) == GRACEUI_OK);
  CHECK(face_id == 16);  // after GraceUI's own faces
  GraceUiGlyphTable table{};
  table.size = sizeof table;
  CHECK(graceui_mock_api()->glyph_table(other, face_id, &table) == GRACEUI_NOT_READY);
  GraceUiGlyphTable baked{};
  baked.generation = 3;
  graceui_mock_set_glyph_table(&baked);
  CHECK(graceui_mock_api()->glyph_table(other, face_id, &table) == GRACEUI_OK);
  CHECK(table.generation == 3);
  CHECK(table.face_id == face_id);
  CHECK(graceui_mock_api()->register_face(other, &face, &face_id) == GRACEUI_TOO_LATE);
  face.pixel_height = 200;
  CHECK(graceui_mock_api()->register_face(other, &face, &face_id) == GRACEUI_REFUSED);
}

TEST_CASE("a face's soft edges: their own table, for a face registered with them alone (ABI 1.25, D491)") {
  graceui_mock_reset();
  const GraceUiConsumer me = connect("a-mod").answer.consumer;
  CHECK(graceui_mock_api()->has_cap(GRACEUI_CAP_FACE_EDGES, std::strlen(GRACEUI_CAP_FACE_EDGES)) == 1);
  const unsigned char font[4] = {0, 1, 0, 0};
  GraceUiFaceDesc face{};
  face.size = sizeof face;
  face.pixel_height = 20;
  face.data = font;
  face.data_length = sizeof font;
  face.flags = 8;  // no flag of GraceUI's
  std::uint32_t plain = 0;
  std::uint32_t edged = 0;
  CHECK(graceui_mock_api()->register_face(me, &face, &plain) == GRACEUI_REFUSED);
  face.flags = GRACEUI_FACE_SCALED;
  REQUIRE(graceui_mock_api()->register_face(me, &face, &plain) == GRACEUI_OK);
  face.flags = GRACEUI_FACE_SCALED | GRACEUI_FACE_EDGE;
  REQUIRE(graceui_mock_api()->register_face(me, &face, &edged) == GRACEUI_OK);
  GraceUiGlyphTable baked{};
  baked.generation = 1;
  graceui_mock_set_glyph_table(&baked);
  GraceUiGlyphTable table{};
  table.size = sizeof table;
  CHECK(graceui_mock_api()->glyph_table(me, edged, &table) == GRACEUI_OK);
  CHECK(graceui_mock_api()->glyph_table(me, GRACEUI_FACE_EDGES_OF(edged), &table) == GRACEUI_OK);
  CHECK(table.face_id == GRACEUI_FACE_EDGES_OF(edged));
  CHECK(graceui_mock_api()->glyph_table(me, GRACEUI_FACE_EDGES_OF(plain), &table) == GRACEUI_REFUSED);
  CHECK(graceui_mock_api()->glyph_table(me, GRACEUI_FACE_EDGES_OF(edged + 1), &table) == GRACEUI_REFUSED);
  graceui_mock_reset();
  graceui_mock_set_minor(24);  // an older GraceUI: no capability, and the flag refused
  CHECK(graceui_mock_api()->has_cap(GRACEUI_CAP_FACE_EDGES, std::strlen(GRACEUI_CAP_FACE_EDGES)) == 0);
  const GraceUiConsumer older = connect("a-mod").answer.consumer;
  CHECK(graceui_mock_api()->register_face(older, &face, &edged) == GRACEUI_REFUSED);
}

TEST_CASE("a face in smaller sizes too: three tables of their own, for a face registered with the flag (ABI 1.31, D548)") {
  graceui_mock_reset();
  const GraceUiConsumer me = connect("a-mod").answer.consumer;
  for (const char* cap : {GRACEUI_CAP_FACE_SIZES, GRACEUI_CAP_LIST_APART}) {
    CHECK(graceui_mock_api()->has_cap(cap, std::strlen(cap)) == 1);
  }
  const unsigned char font[4] = {0, 1, 0, 0};
  GraceUiFaceDesc face{};
  face.size = sizeof face;
  face.pixel_height = 20;
  face.data = font;
  face.data_length = sizeof font;
  std::uint32_t plain = 0;
  std::uint32_t sized = 0;
  REQUIRE(graceui_mock_api()->register_face(me, &face, &plain) == GRACEUI_OK);
  face.flags = GRACEUI_FACE_SCALED | GRACEUI_FACE_SMALLER;
  REQUIRE(graceui_mock_api()->register_face(me, &face, &sized) == GRACEUI_OK);
  GraceUiGlyphTable baked{};
  const GraceUiGlyph glyphs[] = {{'A', 12, 1, 4, 11, 16, 0.1f, 0.2f, 0.3f, 0.4f}, {'V', 10, 0, 4, 10, 16, 0.5f, 0.2f, 0.7f, 0.4f}};
  const GraceUiPair pairs[] = {{'A', 'V', 2, 0}};
  baked.generation = 1;
  baked.pixel_height = 20;
  baked.ascent = 16;
  baked.descent = -4;
  baked.glyph_count = 2;
  baked.glyphs = glyphs;
  baked.pair_count = 1;
  baked.pairs = pairs;
  graceui_mock_set_glyph_table(&baked);
  GraceUiGlyphTable table{};
  table.size = sizeof table;
  CHECK(graceui_mock_api()->glyph_table(me, sized, &table) == GRACEUI_OK);
  CHECK(table.pixel_height == 20);
  for (const auto& [step, height] : {std::pair{1u, 14.2f}, std::pair{2u, 10.0f}, std::pair{3u, 7.0f}}) {
    CHECK(graceui_mock_api()->glyph_table(me, GRACEUI_FACE_SMALLER_OF(sized, step), &table) == GRACEUI_OK);
    CHECK(table.face_id == GRACEUI_FACE_SMALLER_OF(sized, step));
    CHECK(table.pixel_height == doctest::Approx(height));
    // Every measure in proportion, as GraceUI's are: words laid out by one stand as by another.
    const float times = height / 20;
    REQUIRE(table.glyph_count == 2);
    REQUIRE(table.pair_count == 1);
    CHECK(table.ascent == doctest::Approx(16 * times));
    CHECK(table.descent == doctest::Approx(-4 * times));
    CHECK(table.glyphs[1].code_point == 'V');
    CHECK(table.glyphs[1].advance == doctest::Approx(10 * times));
    CHECK(table.glyphs[0].y1 == doctest::Approx(16 * times));
    CHECK(table.glyphs[0].u1 == 0.3f);
    CHECK(table.pairs[0].room == doctest::Approx(2 * times));
  }
  CHECK(graceui_mock_api()->glyph_table(me, GRACEUI_FACE_SMALLER_OF(sized, 4), &table) == GRACEUI_REFUSED);
  CHECK(graceui_mock_api()->glyph_table(me, GRACEUI_FACE_SMALLER_OF(plain, 1), &table) == GRACEUI_REFUSED);
  CHECK(graceui_mock_api()->glyph_table(me, GRACEUI_FACE_EDGES_OF(sized), &table) == GRACEUI_REFUSED);
  graceui_mock_reset();
  graceui_mock_set_minor(30);  // an older GraceUI: no capability, and the flag refused
  CHECK(graceui_mock_api()->has_cap(GRACEUI_CAP_FACE_SIZES, std::strlen(GRACEUI_CAP_FACE_SIZES)) == 0);
  const GraceUiConsumer older = connect("a-mod").answer.consumer;
  CHECK(graceui_mock_api()->register_face(older, &face, &sized) == GRACEUI_REFUSED);
}

TEST_CASE("a glyph table's pairs: given with the glyphs, and no byte past an older mod's table (ABI 1.26, D493)") {
  graceui_mock_reset();
  const GraceUiConsumer me = connect("a-mod").answer.consumer;
  CHECK(graceui_mock_api()->has_cap(GRACEUI_CAP_GLYPH_PAIRS, std::strlen(GRACEUI_CAP_GLYPH_PAIRS)) == 1);
  const unsigned char font[4] = {0, 1, 0, 0};
  GraceUiFaceDesc face{};
  face.size = sizeof face;
  face.pixel_height = 20;
  face.data = font;
  face.data_length = sizeof font;
  std::uint32_t id = 0;
  REQUIRE(graceui_mock_api()->register_face(me, &face, &id) == GRACEUI_OK);
  const GraceUiPair pairs[] = {{'f', '!', 1.5f, 0}, {'f', 'i', 0.8f, 0xFB01}, {'f', 'l', 2.0f, 0xFB02}};
  GraceUiGlyphTable baked{};
  baked.generation = 1;
  baked.pair_count = 3;
  baked.pairs = pairs;
  graceui_mock_set_glyph_table(&baked);
  GraceUiGlyphTable table{};
  table.size = sizeof table;
  REQUIRE(graceui_mock_api()->glyph_table(me, id, &table) == GRACEUI_OK);
  CHECK(table.pair_count == 3);
  CHECK(table.pairs == pairs);
  GraceUiGlyphTable older{};
  older.size = offsetof(GraceUiGlyphTable, pair_count);  // a mod built before 1.26
  older.pair_count = 77;
  REQUIRE(graceui_mock_api()->glyph_table(me, id, &older) == GRACEUI_OK);
  CHECK(older.generation == 1);
  CHECK(older.pair_count == 77);
  CHECK(older.pairs == nullptr);
  graceui_mock_reset();
  graceui_mock_set_minor(25);  // an older GraceUI: no capability, and none of its bytes there
  CHECK(graceui_mock_api()->has_cap(GRACEUI_CAP_GLYPH_PAIRS, std::strlen(GRACEUI_CAP_GLYPH_PAIRS)) == 0);
  const GraceUiConsumer again = connect("a-mod").answer.consumer;
  REQUIRE(graceui_mock_api()->register_face(again, &face, &id) == GRACEUI_OK);
  graceui_mock_set_glyph_table(&baked);
  table = GraceUiGlyphTable{};
  table.size = sizeof table;
  REQUIRE(graceui_mock_api()->glyph_table(again, id, &table) == GRACEUI_OK);
  CHECK(table.pair_count == 0);
  CHECK(table.pairs == nullptr);
}

TEST_CASE("input: GraceUI's checks, one holder, and every way it ends") {
  graceui_mock_reset();
  const GraceUiConsumer me = connect("a-mod").answer.consumer;
  const GraceUiConsumer other = connect("other").answer.consumer;
  const std::uint64_t panel = make_panel(me);
  GraceUiStatus status = GRACEUI_OK;
  CHECK(request_input(me, panel).answer == GRACEUI_INPUT_NOT_NOW);  // not shown yet
  CHECK(request_input(me, panel).why == GRACEUI_NOT_NOW_NOT_READY);
  REQUIRE(graceui_mock_api()->show_panel(me, panel) == GRACEUI_OK);
  request_input(me, panel, 0, GRACEUI_HOLDER_MODAL, &status);
  CHECK(status == GRACEUI_REFUSED);  // a modal holder needs a panel on the modal layer
  const std::uint64_t plain = make_panel(me, GRACEUI_LAYER_PANEL, 0);
  REQUIRE(graceui_mock_api()->show_panel(me, plain) == GRACEUI_OK);
  request_input(me, plain, 0, GRACEUI_HOLDER_PANEL, &status);
  CHECK(status == GRACEUI_REFUSED);  // a panel that may not take input
  request_input(me, panel, 8, GRACEUI_HOLDER_PANEL, &status);
  CHECK(status == GRACEUI_REFUSED);  // an unknown flag

  CHECK(request_input(me, panel, GRACEUI_INPUT_EVENTS).answer == GRACEUI_INPUT_GRANTED);
  CHECK(graceui_mock_input_holder() == me);
  const std::uint64_t theirs = make_panel(other);
  REQUIRE(graceui_mock_api()->show_panel(other, theirs) == GRACEUI_OK);
  const GraceUiInputAnswer refused = request_input(other, theirs);
  CHECK(refused.answer == GRACEUI_INPUT_REFUSED);
  CHECK(std::string(refused.holder) == "a-mod");

  // Hiding the holding panel ends the holder; its mod hears why.
  CHECK(graceui_mock_api()->hide_panel(me, panel) == GRACEUI_OK);
  CHECK(graceui_mock_input_holder() == 0);
  const Polled ended = poll(me);
  CHECK(ended.event.kind == GRACEUI_EVENT_INPUT_ENDED);
  CHECK(ended.event.why == GRACEUI_CLOSED_RELEASED);

  // A provider's danger ends it, and makes the next request not now.
  REQUIRE(graceui_mock_api()->show_panel(me, panel) == GRACEUI_OK);
  REQUIRE(request_input(me, panel, GRACEUI_INPUT_EVENTS).answer == GRACEUI_INPUT_GRANTED);
  CHECK(world(other, GRACEUI_WORLD_DANGER) == GRACEUI_OK);
  CHECK(graceui_mock_input_holder() == 0);
  CHECK(poll(me).event.why == GRACEUI_CLOSED_DANGER);
  const GraceUiInputAnswer danger = request_input(me, panel);
  CHECK(danger.answer == GRACEUI_INPUT_NOT_NOW);
  CHECK(danger.why == GRACEUI_NOT_NOW_DANGER);
  CHECK(world(other, 0) == GRACEUI_OK);
  CHECK(world(other, 64) == GRACEUI_REFUSED);

  // release_input, and the test's own answer for the menu holding input.
  REQUIRE(request_input(me, panel).answer == GRACEUI_INPUT_GRANTED);
  CHECK(graceui_mock_api()->release_input(me) == GRACEUI_OK);
  CHECK(poll(me).event.kind == GRACEUI_EVENT_NONE);  // it asked for no events this time
  graceui_mock_set_input_answer(GRACEUI_INPUT_REFUSED, 0, "graceui");
  const GraceUiInputAnswer menu = request_input(other, theirs);
  CHECK(menu.answer == GRACEUI_INPUT_REFUSED);
  CHECK(menu.holder_kind == GRACEUI_HOLDER_MENU);

  // The pad keyboard: the holder's alone; a null keyboard closes, always ok.
  CHECK(graceui_mock_api()->pad_keyboard(me, nullptr) == GRACEUI_OK);
  GraceUiPadKeyboard keyboard{};
  keyboard.size = sizeof keyboard;
  keyboard.panel = panel;
  keyboard.width = 10;
  keyboard.height = 10;
  CHECK(graceui_mock_api()->pad_keyboard(me, &keyboard) == GRACEUI_REFUSED);  // it does not hold input
}

TEST_CASE("set_panel_bounds (ABI 1.15, D350): a panel moved or resized in place, its layer and flags its own") {
  graceui_mock_reset();
  const GraceUiApi1* api = graceui_mock_api();
  CHECK(GRACEUI_API1_COVERS(api, set_panel_bounds));
  CHECK(api->has_cap(GRACEUI_CAP_PANEL_BOUNDS, std::strlen(GRACEUI_CAP_PANEL_BOUNDS)) == 1);
  const GraceUiConsumer me = connect("bounds-mod").answer.consumer;
  const std::uint64_t panel = make_panel(me);
  REQUIRE(api->show_panel(me, panel) == GRACEUI_OK);
  GraceUiPanelDesc bounds{};
  bounds.size = sizeof bounds;
  bounds.layer = GRACEUI_LAYER_PANEL;
  bounds.flags = GRACEUI_PANEL_TAKES_INPUT;
  bounds.anchor = GRACEUI_ANCHOR_BOTTOM;
  bounds.y = 40;
  bounds.width = 1280;
  bounds.height = 200;
  CHECK(api->set_panel_bounds(me, panel, &bounds) == GRACEUI_OK);
  GraceUiPanelDesc now{};
  REQUIRE(graceui_mock_panel_bounds(panel, &now) == 1);
  CHECK(now.anchor == GRACEUI_ANCHOR_BOTTOM);
  CHECK(now.width == 1280);
  CHECK(now.height == 200);
  CHECK(graceui_mock_panel_shown(panel) == 1);  // still shown, the same panel
  // As many moves as the mod likes, and none takes a panel of its sixteen.
  for (int i = 0; i < 40; ++i) {
    bounds.width = 100.0f + static_cast<float>(i);
    CHECK(api->set_panel_bounds(me, panel, &bounds) == GRACEUI_OK);
  }
  for (std::uint32_t i = 1; i < GRACEUI_PANELS_PER_MOD; ++i) {
    make_panel(me);
  }
  // Refused: another layer or flags, bad bounds, a null, a panel that is not the mod's.
  GraceUiPanelDesc other = bounds;
  other.layer = GRACEUI_LAYER_MODAL;
  CHECK(api->set_panel_bounds(me, panel, &other) == GRACEUI_REFUSED);
  other = bounds;
  other.flags = 0;
  CHECK(api->set_panel_bounds(me, panel, &other) == GRACEUI_REFUSED);
  other = bounds;
  other.width = 0;
  CHECK(api->set_panel_bounds(me, panel, &other) == GRACEUI_REFUSED);
  other = bounds;
  other.x = 16385.0f;  // offsets as the host takes them: finite, within 16384 either way (D352)
  CHECK(api->set_panel_bounds(me, panel, &other) == GRACEUI_REFUSED);
  other = bounds;
  other.y = -std::numeric_limits<float>::infinity();
  CHECK(api->set_panel_bounds(me, panel, &other) == GRACEUI_REFUSED);
  CHECK(api->set_panel_bounds(me, panel, nullptr) == GRACEUI_REFUSED);
  const GraceUiConsumer them = connect("other-mod").answer.consumer;
  CHECK(api->set_panel_bounds(them, panel, &bounds) == GRACEUI_REFUSED);
  REQUIRE(graceui_mock_panel_bounds(panel, &now) == 1);
  CHECK(now.width == 139);  // the last move that was taken
  CHECK(graceui_mock_count(GRACEUI_MOCK_SET_PANEL_BOUNDS) == 48);
  // An older table has no such slot.
  graceui_mock_set_minor(14);
  CHECK_FALSE(GRACEUI_API1_COVERS(graceui_mock_api(), set_panel_bounds));
  CHECK(api->has_cap(GRACEUI_CAP_PANEL_BOUNDS, std::strlen(GRACEUI_CAP_PANEL_BOUNDS)) == 0);
}

namespace {

GraceUiWindowDesc window_desc(const char* key, std::uint32_t flags = 0) {
  GraceUiWindowDesc desc{};
  desc.size = sizeof desc;
  desc.flags = flags;
  desc.title = "Notes";
  desc.title_length = 5;
  desc.key = key;
  desc.key_length = std::strlen(key);
  desc.width = 400;
  desc.height = 300;
  desc.anchor = GRACEUI_ANCHOR_CENTRE;
  return desc;
}

GraceUiInputAnswer open_window(GraceUiConsumer me, std::uint64_t panel) {
  GraceUiInputAnswer answer{};
  answer.size = sizeof answer;
  REQUIRE(graceui_mock_api()->open_window(me, panel, &answer) == GRACEUI_OK);
  return answer;
}

}  // namespace

TEST_CASE("windows (ABI 1.16, G46): made closed, opened in the desktop, focused, closed, each told to its mod") {
  graceui_mock_reset();
  const GraceUiApi1* api = graceui_mock_api();
  REQUIRE(GRACEUI_API1_COVERS(api, open_window));
  CHECK(api->has_cap(GRACEUI_CAP_WINDOWS, std::strlen(GRACEUI_CAP_WINDOWS)) == 1);
  const GraceUiConsumer me = connect("windows-mod").answer.consumer;
  const GraceUiConsumer them = connect("other-windows").answer.consumer;
  GraceUiWindowDesc desc = window_desc("notes", GRACEUI_WINDOW_RESIZABLE);
  std::uint64_t notes = 0;
  REQUIRE(api->create_window(me, &desc, &notes) == GRACEUI_OK);
  CHECK(graceui_mock_panel_shown(notes) == 0);  // made closed
  // Refused: the same key again, a key out of its alphabet, flags or a reserved field it does not know, sizes that
  // cross, a mod built before 1.16.
  std::uint64_t refused = 0;
  CHECK(api->create_window(me, &desc, &refused) == GRACEUI_REFUSED);
  GraceUiWindowDesc bad = window_desc("No Caps");
  CHECK(api->create_window(me, &bad, &refused) == GRACEUI_REFUSED);
  bad = window_desc("flags", 4);
  CHECK(api->create_window(me, &bad, &refused) == GRACEUI_REFUSED);
  bad = window_desc("reserved");
  bad.reserved = 1;
  CHECK(api->create_window(me, &bad, &refused) == GRACEUI_REFUSED);
  bad = window_desc("crossed");
  bad.min_width = 500;
  bad.max_width = 400;
  CHECK(api->create_window(me, &bad, &refused) == GRACEUI_REFUSED);
  const GraceUiConsumer old = connect("older-mod", 0, 15).answer.consumer;
  bad = window_desc("old");
  CHECK(api->create_window(old, &bad, &refused) == GRACEUI_REFUSED);
  // A window is not shown or held as a panel is.
  CHECK(api->show_panel(me, notes) == GRACEUI_REFUSED);
  GraceUiInputRequest request{};
  request.size = sizeof request;
  request.kind = GRACEUI_HOLDER_PANEL;
  request.wants = 7;
  request.panel = notes;
  GraceUiInputAnswer held{};
  held.size = sizeof held;
  CHECK(api->request_input(me, &request, &held) == GRACEUI_REFUSED);
  // Opened: the desktop opens; opened with its size, then focused.
  CHECK(open_window(me, notes).answer == GRACEUI_INPUT_GRANTED);
  CHECK(graceui_mock_desktop_open() == 1);
  Polled event = poll(me);
  CHECK(event.event.kind == GRACEUI_EVENT_WINDOW);
  CHECK(event.event.panel_id == notes);
  CHECK(event.event.window_event == GRACEUI_WINDOW_OPENED);
  CHECK(event.event.window_width == 400);
  CHECK(poll(me).event.window_event == GRACEUI_WINDOW_FOCUSED);
  // A smaller event never gets a window's.
  graceui_mock_resize_window(notes, 500, 320);
  CHECK(poll(me, static_cast<std::uint32_t>(offsetof(GraceUiEvent, panel_id))).event.kind == GRACEUI_EVENT_NONE);
  event = poll(me);
  CHECK(event.event.window_event == GRACEUI_WINDOW_RESIZED);
  CHECK(event.event.window_width == 500);
  // Another mod's window takes the focus; a click gives it back.
  desc = window_desc("log");
  std::uint64_t log = 0;
  REQUIRE(api->create_window(them, &desc, &log) == GRACEUI_OK);
  CHECK(open_window(them, log).answer == GRACEUI_INPUT_GRANTED);  // the desktop is open: it joins it
  CHECK(poll(me).event.window_event == GRACEUI_WINDOW_UNFOCUSED);
  CHECK(poll(them).event.window_event == GRACEUI_WINDOW_OPENED);
  CHECK(poll(them).event.window_event == GRACEUI_WINDOW_FOCUSED);
  CHECK(graceui_mock_focus_window(notes) == 1);
  CHECK(poll(them).event.window_event == GRACEUI_WINDOW_UNFOCUSED);
  CHECK(poll(me).event.window_event == GRACEUI_WINDOW_FOCUSED);
  // No in-game panel holds input while the desktop is open.
  const std::uint64_t panel = make_panel(them);
  REQUIRE(api->show_panel(them, panel) == GRACEUI_OK);
  request.panel = panel;
  REQUIRE(api->request_input(them, &request, &held) == GRACEUI_OK);
  CHECK(held.answer == GRACEUI_INPUT_REFUSED);
  CHECK(std::string(held.holder) == "graceui");
  // Closed by its close button: the focus goes to the other window.
  CHECK(graceui_mock_close_window(notes, GRACEUI_WINDOW_BY_CLOSE_BUTTON) == 1);
  event = poll(me);
  CHECK(event.event.window_event == GRACEUI_WINDOW_CLOSED);
  CHECK(event.event.window_why == GRACEUI_WINDOW_BY_CLOSE_BUTTON);
  CHECK(poll(them).event.window_event == GRACEUI_WINDOW_FOCUSED);
  GraceUiMockWindow state{};
  REQUIRE(graceui_mock_window(log, &state) == 1);
  CHECK(state.focused == 1);
  // hide_panel closes it, told why; danger closes the desktop.
  CHECK(open_window(me, notes).answer == GRACEUI_INPUT_GRANTED);
  while (poll(me).event.kind != GRACEUI_EVENT_NONE) {
  }
  while (poll(them).event.kind != GRACEUI_EVENT_NONE) {
  }
  CHECK(api->hide_panel(me, notes) == GRACEUI_OK);
  event = poll(me);
  CHECK(event.event.window_event == GRACEUI_WINDOW_CLOSED);
  CHECK(event.event.window_why == GRACEUI_WINDOW_BY_MOD);
  graceui_mock_close_desktop(GRACEUI_WINDOW_BY_DANGER);
  while ((event = poll(them)).event.kind != GRACEUI_EVENT_NONE && event.event.window_event != GRACEUI_WINDOW_CLOSED) {
  }
  CHECK(event.event.window_why == GRACEUI_WINDOW_BY_DANGER);
  CHECK(graceui_mock_desktop_open() == 0);
  // A danger refuses the next opening; a panel's holder refuses it, naming the mod.
  graceui_mock_set_input_answer(GRACEUI_INPUT_NOT_NOW, GRACEUI_NOT_NOW_DANGER, "");
  CHECK(open_window(me, notes).answer == GRACEUI_INPUT_NOT_NOW);
  graceui_mock_set_input_answer(GRACEUI_INPUT_GRANTED, 0, "");
  REQUIRE(api->request_input(them, &request, &held) == GRACEUI_OK);
  REQUIRE(held.answer == GRACEUI_INPUT_GRANTED);
  const GraceUiInputAnswer blocked = open_window(me, notes);
  CHECK(blocked.answer == GRACEUI_INPUT_REFUSED);
  CHECK(std::string(blocked.holder) == "other-windows");
  CHECK(api->open_window(them, notes, &held) == GRACEUI_REFUSED);  // not that mod's window
  // An older table has neither slot nor the cap.
  graceui_mock_set_minor(15);
  CHECK_FALSE(GRACEUI_API1_COVERS(graceui_mock_api(), create_window));
  CHECK(api->has_cap(GRACEUI_CAP_WINDOWS, std::strlen(GRACEUI_CAP_WINDOWS)) == 0);
}

TEST_CASE("fail_next: the slot's next call alone; wake_event has no event") {
  graceui_mock_reset();
  const GraceUiConsumer me = connect("a-mod").answer.consumer;
  graceui_mock_fail_next(GRACEUI_MOCK_NOTICE, GRACEUI_FAULT);
  CHECK(notice(me, "One.") == GRACEUI_FAULT);
  CHECK(notice(me, "Two.") == GRACEUI_OK);
  CHECK(graceui_mock_count(GRACEUI_MOCK_NOTICE) == 2);
  CHECK(std::string(graceui_mock_last(GRACEUI_MOCK_NOTICE)->text) == "Two.");
  CHECK(notice(me, "", 0) == GRACEUI_REFUSED);  // an empty text withdraws a keyed notice, and only that
  CHECK(notice(me, "", 3) == GRACEUI_OK);
  CHECK(graceui_mock_api()->wake_event(me, nullptr) == GRACEUI_REFUSED);
  void* wake = &wake;
  CHECK(graceui_mock_api()->wake_event(me, &wake) == GRACEUI_NOT_YET);
  CHECK(wake == nullptr);
}

namespace {
struct Present {
  std::uint32_t calls = 0;
  std::uint32_t vertices = 0;         // what the callback says it drew
  GraceUiStatus inside = GRACEUI_OK;  // what a slot called from inside answered
  GraceUiConsumer me = 0;
  std::vector<GraceUiDrawVert> room = std::vector<GraceUiDrawVert>(128);
};
std::uint32_t draw_each_frame(void* user, const GraceUiPresentFrame* frame, GraceUiDrawList* list) {
  Present& p = *static_cast<Present*>(user);
  ++p.calls;
  p.inside = graceui_mock_api()->log(p.me, GRACEUI_LOG_INFO, "inside", 6);
  list->vertex_count = p.vertices;
  list->vertices = p.room.data();
  return frame->panel != 0 && list->command_size == sizeof(GraceUiDrawCommand) ? GRACEUI_PRESENT_DRAW
                                                                                : GRACEUI_PRESENT_KEEP;
}
}  // namespace

TEST_CASE("set_on_present: the callback run by graceui_mock_present, within its room, no slot from inside it") {
  graceui_mock_reset();
  Present p;
  p.me = connect("a-mod").answer.consumer;
  const std::uint64_t panel = make_panel(p.me);
  GraceUiDrawList list{};
  CHECK(graceui_mock_present(panel, nullptr, &list) == GRACEUI_PRESENT_KEEP);  // none yet
  GraceUiPresentHook hook{};
  hook.size = sizeof hook;
  hook.vertex_capacity = 64;
  hook.index_capacity = 96;
  hook.command_capacity = 1;
  hook.callback = &draw_each_frame;
  hook.user = &p;
  CHECK(graceui_mock_api()->set_on_present(p.me, panel, &hook) == GRACEUI_OK);
  p.vertices = 4;
  CHECK(graceui_mock_present(panel, nullptr, &list) == GRACEUI_PRESENT_DRAW);
  CHECK(p.calls == 1);
  CHECK(p.inside == GRACEUI_REFUSED);
  p.vertices = 65;  // past the room it asked for: the submitted list is drawn instead
  CHECK(graceui_mock_present(panel, nullptr, &list) == GRACEUI_PRESENT_KEEP);
  hook.vertex_capacity = 0;
  CHECK(graceui_mock_api()->set_on_present(p.me, panel, &hook) == GRACEUI_REFUSED);
  hook.callback = nullptr;
  CHECK(graceui_mock_api()->set_on_present(p.me, panel, &hook) == GRACEUI_OK);  // cleared: capacities not read
  CHECK(graceui_mock_present(panel, nullptr, &list) == GRACEUI_PRESENT_KEEP);
  hook.vertex_capacity = 64;
  hook.callback = &draw_each_frame;
  for (int i = 0; i < 4; ++i) {
    REQUIRE(graceui_mock_api()->set_on_present(p.me, make_panel(p.me), &hook) == GRACEUI_OK);
  }
  CHECK(graceui_mock_api()->set_on_present(p.me, make_panel(p.me), &hook) == GRACEUI_FULL);  // four a mod
}

TEST_CASE("a mod's logic in C, tested on the mock: connected, registered, a watch and two commands answered") {
  graceui_mock_reset();
  REQUIRE(c_mod_start(graceui_mock_api()) == GRACEUI_OK);
  const GraceUiConsumer mod = graceui_mock_last(GRACEUI_MOCK_CONNECT)->consumer;
  CHECK(std::string(graceui_mock_last(GRACEUI_MOCK_REGISTER_PAGES)->text).find("\"c-mod\"") != std::string::npos);
  graceui_mock_push_frame(mod, GRACEUI_EVENT_WATCHED, R"({"v":1,"t":"sub","space":"c-mod","id":1,"topic":"c.count"})");
  const std::uint64_t add = graceui_mock_push_frame(mod, GRACEUI_EVENT_COMMAND, R"({"v":1,"t":"cmd","id":2,"name":"c.add"})");
  const std::uint64_t odd = graceui_mock_push_frame(mod, GRACEUI_EVENT_COMMAND, R"({"v":1,"t":"cmd","id":3,"name":"c.odd"})");
  CHECK(c_mod_poll() == 3);
  REQUIRE(graceui_mock_answer_to(add) != nullptr);
  CHECK(std::string(graceui_mock_answer_to(add)).find("\"ok\":true") != std::string::npos);
  REQUIRE(graceui_mock_answer_to(odd) != nullptr);
  CHECK(std::string(graceui_mock_answer_to(odd)).find("C mod has no such command.") != std::string::npos);
  CHECK(std::string(graceui_mock_last(GRACEUI_MOCK_PUBLISH)->text).find("The count is 1.") != std::string::npos);
  CHECK(graceui_mock_count(GRACEUI_MOCK_PUBLISH) == 3);
  graceui_mock_reset();
  graceui_mock_set_caps("notices");
  CHECK(c_mod_start(graceui_mock_api()) == GRACEUI_NOT_YET);  // a GraceUI without pages: the mod stays headless
}

TEST_CASE("a page key (ABI 1.13, D306): its page kept, a chord or a page that is no id refused, an older table's "
          "an ordinary hotkey") {
  graceui_mock_reset();
  const GraceUiConsumer me = connect("a-mod").answer.consumer;
  GraceUiHotkeyDesc map = hotkey_desc(0x47, "map");
  map.opens = "a-mod.map";
  map.opens_length = 9;
  std::uint32_t id = 0;
  CHECK(register_hotkey(me, map, &id) == GRACEUI_OK);
  CHECK(std::string(graceui_mock_hotkey_opens(id)) == "a-mod.map");
  GraceUiHotkeyDesc chorded = hotkey_desc(0x48, "chorded", GRACEUI_PAD_CHORD(0x0100, 0x0200));
  chorded.opens = "a-mod.map";
  chorded.opens_length = 9;
  CHECK(register_hotkey(me, chorded) == GRACEUI_REFUSED);  // keyboard only for now
  GraceUiHotkeyDesc odd = hotkey_desc(0x49, "odd");
  odd.opens = "Not A Page";
  odd.opens_length = 10;
  CHECK(register_hotkey(me, odd) == GRACEUI_REFUSED);
  // A desc of 1.12's size: read as far as name_length, an ordinary hotkey whatever lies past it.
  GraceUiHotkeyDesc older = hotkey_desc(0x4A, "older");
  older.size = offsetof(GraceUiHotkeyDesc, opens);
  older.opens = "a-mod.map";
  older.opens_length = 9;
  std::uint32_t plain = 0;
  CHECK(register_hotkey(me, older, &plain) == GRACEUI_OK);
  CHECK(std::string(graceui_mock_hotkey_opens(plain)).empty());
  // A table of 1.12 never reads it either.
  graceui_mock_reset();
  graceui_mock_set_minor(12);
  const GraceUiConsumer then = connect("a-mod").answer.consumer;
  CHECK(register_hotkey(then, map, &plain) == GRACEUI_OK);
  CHECK(std::string(graceui_mock_hotkey_opens(plain)).empty());
}

TEST_CASE("pictures (ABI 1.17, 1.18): kept by key, or for their bytes, taken once; three at most; forget spares bytes") {
  graceui_mock_reset();
  const GraceUiApi1* api = graceui_mock_api();
  REQUIRE(GRACEUI_API1_COVERS(api, take_capture));
  CHECK(api->has_cap(GRACEUI_CAP_PICTURE_BYTES, std::strlen(GRACEUI_CAP_PICTURE_BYTES)) == 1);
  const GraceUiConsumer me = connect("vision-mod").answer.consumer;
  // A kept picture: by its key, ended ok, in the store.
  GraceUiCaptureRequest kept{};
  kept.size = sizeof kept;
  kept.key = "j1.s1";
  kept.key_length = 5;
  std::uint64_t first = 0;
  REQUIRE(api->capture(me, &kept, &first) == GRACEUI_OK);
  CHECK(graceui_mock_end_capture(first, GRACEUI_CAPTURE_OK, 512, 288) == 1);
  CHECK(graceui_mock_has_picture(me, "j1.s1") == 1);
  CHECK(poll(me).event.picture_bytes == 0);
  // For its bytes: no key; its side checked; ended with bytes, held until taken.
  GraceUiCaptureRequest bytes{};
  bytes.size = sizeof bytes;
  bytes.flags = GRACEUI_CAPTURE_BYTES;
  bytes.longest_side = 1280;
  std::uint64_t ticket = 0;
  REQUIRE(api->capture(me, &bytes, &ticket) == GRACEUI_OK);
  CHECK(graceui_mock_end_capture(ticket, GRACEUI_CAPTURE_OK, 1280, 720) == 0);  // ok ends with its bytes alone
  const std::uint8_t jpeg[] = {0xFF, 0xD8, 'a', 'b', 'c', 0xFF, 0xD9};
  REQUIRE(graceui_mock_end_capture_bytes(ticket, 1280, 720, jpeg, sizeof jpeg) == 1);
  const Polled ended = poll(me);
  CHECK(ended.event.kind == GRACEUI_EVENT_CAPTURED);
  CHECK(ended.event.capture_status == GRACEUI_CAPTURE_OK);
  CHECK(ended.event.picture_width == 1280);
  CHECK(ended.event.picture_bytes == sizeof jpeg);
  CHECK(graceui_mock_pictures(me) == 1);  // never kept in the store
  std::uint8_t small[4] = {};
  std::uint64_t length = 0;
  CHECK(api->take_capture(me, ticket, small, sizeof small, &length) == GRACEUI_FULL);
  CHECK(length == sizeof jpeg);
  std::uint8_t whole[16] = {};
  CHECK(api->take_capture(me, ticket, whole, sizeof whole, &length) == GRACEUI_OK);
  CHECK(length == sizeof jpeg);
  CHECK(std::memcmp(whole, jpeg, sizeof jpeg) == 0);
  CHECK(api->take_capture(me, ticket, whole, sizeof whole, &length) == GRACEUI_REFUSED);  // taken once
  CHECK(length == 0);
  CHECK(api->take_capture(me, ticket, whole, sizeof whole, nullptr) == GRACEUI_REFUSED);
  // Refused: a side out of 64 to 2,048, flags it does not know, a mod built before 1.18; a side of 0 asks 1,280.
  bytes.longest_side = 32;
  CHECK(api->capture(me, &bytes, &ticket) == GRACEUI_REFUSED);
  bytes.longest_side = 4096;
  CHECK(api->capture(me, &bytes, &ticket) == GRACEUI_REFUSED);
  bytes.longest_side = 0;
  bytes.flags = GRACEUI_CAPTURE_BYTES | 8u;
  CHECK(api->capture(me, &bytes, &ticket) == GRACEUI_REFUSED);
  const GraceUiConsumer old = connect("older-pictures", 0, 17).answer.consumer;
  bytes.flags = GRACEUI_CAPTURE_BYTES;
  CHECK(api->capture(old, &bytes, &ticket) == GRACEUI_REFUSED);
  CHECK(api->take_capture(old, 1, whole, sizeof whole, &length) == GRACEUI_REFUSED);
  // Held bytes count with the mod's three; a forget of all its pictures spares a bytes capture waiting; and bytes not
  // taken are let go as GraceUI's are, after 10 s.
  std::uint64_t a = 0;
  std::uint64_t b = 0;
  std::uint64_t c = 0;
  REQUIRE(api->capture(me, &bytes, &a) == GRACEUI_OK);
  REQUIRE(graceui_mock_end_capture_bytes(a, 1280, 720, jpeg, sizeof jpeg) == 1);
  REQUIRE(api->capture(me, &bytes, &b) == GRACEUI_OK);
  REQUIRE(api->capture(me, &bytes, &c) == GRACEUI_OK);
  (void)poll(me);  // a's end read; its bytes still held
  std::uint64_t d = 0;
  CHECK(api->capture(me, &bytes, &d) == GRACEUI_BUSY);  // a held, b and c waiting
  CHECK(api->forget_pictures(me, "", 0) == GRACEUI_OK);
  CHECK(graceui_mock_pictures(me) == 0);
  std::uint64_t waiting[4] = {};
  CHECK(graceui_mock_captures_waiting(me, waiting, 4) == 2);  // b and c spared
  CHECK(graceui_mock_expire_bytes() == 1);
  CHECK(api->take_capture(me, a, whole, sizeof whole, &length) == GRACEUI_REFUSED);
}

TEST_CASE("a kept picture in the mod's own panels (ABI 1.23): one at a time, its texture the mod's own, told once") {
  graceui_mock_reset();
  const GraceUiApi1* api = graceui_mock_api();
  REQUIRE(GRACEUI_API1_COVERS(api, show_picture));
  CHECK(api->has_cap(GRACEUI_CAP_PANEL_PICTURE, std::strlen(GRACEUI_CAP_PANEL_PICTURE)) == 1);
  const GraceUiConsumer me = connect("portrait-mod").answer.consumer;
  const auto show = [&](GraceUiConsumer who, const std::string& key, std::uint64_t& texture, std::uint32_t side = 0) {
    GraceUiPictureRequest request{};
    request.size = sizeof request;
    request.longest_side = side;
    request.key = key.c_str();
    request.key_length = key.size();
    return api->show_picture(who, &request, &texture);
  };
  // Captured for its panels: ready with its size, scaled to the side asked, never enlarged.
  GraceUiCaptureRequest kept{};
  kept.size = sizeof kept;
  kept.flags = GRACEUI_CAPTURE_PANEL;
  kept.key = "j1.p.a";
  kept.key_length = 6;
  std::uint64_t ticket = 0;
  REQUIRE(api->capture(me, &kept, &ticket) == GRACEUI_OK);
  REQUIRE(graceui_mock_end_capture(ticket, GRACEUI_CAPTURE_OK, 512, 384) == 1);
  (void)poll(me);
  std::uint64_t texture = 0;
  REQUIRE(show(me, "j1.p.a", texture, 256) == GRACEUI_OK);
  CHECK(texture != 0);
  CHECK(std::string(graceui_mock_shown_picture(me)) == "j1.p.a");
  Polled told = poll(me);
  CHECK(told.event.kind == GRACEUI_EVENT_PICTURE);
  CHECK(told.event.picture_status == GRACEUI_PICTURE_READY);
  CHECK(told.event.picture_width == 256);
  CHECK(told.event.picture_height == 192);
  CHECK(poll(me).event.kind == GRACEUI_EVENT_NONE);
  // Another, not there: the texture the same, the first gone at once and untold; and one kept without the flag.
  std::uint64_t again = 0;
  REQUIRE(show(me, "j1.p.b", again) == GRACEUI_OK);
  CHECK(again == texture);
  CHECK(std::string(graceui_mock_shown_picture(me)).empty());
  CHECK(poll(me).event.picture_status == GRACEUI_PICTURE_NOT_THERE);
  REQUIRE(graceui_mock_keep_picture(me, "plain", 512, 512, 0) == 1);
  REQUIRE(show(me, "plain", again) == GRACEUI_OK);
  CHECK(poll(me).event.picture_status == GRACEUI_PICTURE_NOT_THERE);
  // An older word not polled is not told once another was asked.
  REQUIRE(graceui_mock_keep_picture(me, "old", 300, 300, 1) == 1);
  REQUIRE(show(me, "plain", again) == GRACEUI_OK);
  REQUIRE(show(me, "old", again) == GRACEUI_OK);
  CHECK(poll(me).event.picture_status == GRACEUI_PICTURE_READY);
  CHECK(poll(me).event.kind == GRACEUI_EVENT_NONE);
  // Forgotten while shown, and turned off: gone; asked while off: off.
  CHECK(api->forget_pictures(me, "ol", 2) == GRACEUI_OK);
  CHECK(poll(me).event.picture_status == GRACEUI_PICTURE_GONE);
  REQUIRE(show(me, "j1.p.a", again) == GRACEUI_OK);
  CHECK(poll(me).event.picture_status == GRACEUI_PICTURE_READY);
  graceui_mock_set_pictures_off(me, 1);
  CHECK(poll(me).event.picture_status == GRACEUI_PICTURE_GONE);
  REQUIRE(show(me, "j1.p.a", again) == GRACEUI_OK);
  CHECK(poll(me).event.picture_status == GRACEUI_PICTURE_OFF);
  graceui_mock_set_pictures_off(me, 0);
  // Let go: nothing shown, nothing told, the texture's id still the mod's.
  REQUIRE(show(me, "j1.p.a", again) == GRACEUI_OK);
  REQUIRE(show(me, "", again) == GRACEUI_OK);
  CHECK(again == texture);
  CHECK(std::string(graceui_mock_shown_picture(me)).empty());
  CHECK(poll(me).event.kind == GRACEUI_EVENT_NONE);
  // Refused: a key or a side that is not valid, nulls, a mod built before 1.23; full past four mods; a small event
  // never gets the word.
  CHECK(show(me, "J1", again) == GRACEUI_REFUSED);
  CHECK(show(me, "old", again, 15) == GRACEUI_REFUSED);
  CHECK(show(me, "old", again, 513) == GRACEUI_REFUSED);
  CHECK(api->show_picture(me, nullptr, &again) == GRACEUI_REFUSED);
  const GraceUiConsumer older = connect("older-portrait", 0, 22).answer.consumer;
  CHECK(show(older, "old", again) == GRACEUI_REFUSED);
  kept.flags = GRACEUI_CAPTURE_PANEL | GRACEUI_CAPTURE_BYTES;
  CHECK(api->capture(me, &kept, &ticket) == GRACEUI_REFUSED);
  kept.flags = GRACEUI_CAPTURE_PANEL;
  CHECK(api->capture(older, &kept, &ticket) == GRACEUI_REFUSED);
  GraceUiConsumer others[4] = {};
  for (int i = 0; i < 4; ++i) {
    others[i] = connect(("other-" + std::to_string(i)).c_str()).answer.consumer;
    CHECK(show(others[i], "none", again) == (i < 3 ? GRACEUI_OK : GRACEUI_FULL));
  }
  CHECK(api->disconnect(me) == GRACEUI_OK);
  CHECK(show(others[3], "none", again) == GRACEUI_OK);
  // A very flat picture is a pixel high at least. An older GraceUI refuses the flag and has no such slot, whatever the
  // mod was built for.
  REQUIRE(graceui_mock_keep_picture(others[0], "flat", 512, 9, 1) == 1);
  REQUIRE(show(others[0], "flat", again, 16) == GRACEUI_OK);
  Polled flat = poll(others[0]);
  while (flat.event.kind == GRACEUI_EVENT_PICTURE && flat.event.picture_status == GRACEUI_PICTURE_NOT_THERE) {
    flat = poll(others[0]);
  }
  CHECK(flat.event.picture_width == 16);
  CHECK(flat.event.picture_height == 1);
  graceui_mock_reset();
  graceui_mock_set_minor(22);
  CHECK_FALSE(GRACEUI_API1_COVERS(api, show_picture));
  CHECK(api->has_cap(GRACEUI_CAP_PANEL_PICTURE, std::strlen(GRACEUI_CAP_PANEL_PICTURE)) == 0);
  const GraceUiConsumer newer = connect("portrait-mod").answer.consumer;
  CHECK(api->capture(newer, &kept, &ticket) == GRACEUI_REFUSED);
}

TEST_CASE("the holder's pointer (ABI 1.19): where it starts, the mouse dropped and taken back, and its shape") {
  graceui_mock_reset();
  const GraceUiApi1* api = graceui_mock_api();
  REQUIRE(GRACEUI_API1_COVERS(api, set_pointer_shape));
  CHECK(api->has_cap(GRACEUI_CAP_POINTER, std::strlen(GRACEUI_CAP_POINTER)) == 1);
  const GraceUiConsumer me = connect("chat-mod").answer.consumer;
  const std::uint64_t panel = make_panel(me);
  REQUIRE(api->show_panel(me, panel) == GRACEUI_OK);
  GraceUiInputRequest request{};
  request.size = sizeof request;
  request.kind = GRACEUI_HOLDER_PANEL;
  request.wants = GRACEUI_WANT_KEYBOARD | GRACEUI_WANT_MOUSE;
  request.panel = panel;
  request.flags = GRACEUI_INPUT_POINTER_AT;
  GraceUiInputAnswer answer{};
  answer.size = sizeof answer;
  // Refused: outside the panel (100 by 50), not a number, without the mouse, or in a request of 1.1's size.
  for (const auto& [x, y] : {std::pair{101.0f, 10.0f}, {10.0f, -1.0f}, {std::nanf(""), 10.0f}}) {
    request.pointer_x = x;
    request.pointer_y = y;
    CHECK(api->request_input(me, &request, &answer) == GRACEUI_REFUSED);
  }
  request.pointer_x = 96.0f;
  request.pointer_y = 40.0f;
  request.wants = GRACEUI_WANT_KEYBOARD;
  CHECK(api->request_input(me, &request, &answer) == GRACEUI_REFUSED);
  request.wants = GRACEUI_WANT_KEYBOARD | GRACEUI_WANT_MOUSE;
  request.size = offsetof(GraceUiInputRequest, pointer_x);
  CHECK(api->request_input(me, &request, &answer) == GRACEUI_REFUSED);
  CHECK(graceui_mock_input_holder() == 0);
  // Granted with its start: the arrow, and the mouse taken.
  request.size = sizeof request;
  REQUIRE(api->request_input(me, &request, &answer) == GRACEUI_OK);
  REQUIRE(answer.answer == GRACEUI_INPUT_GRANTED);
  std::uint32_t wants = 0;
  std::uint32_t shape = 9;
  float x = 0.0f;
  float y = 0.0f;
  REQUIRE(graceui_mock_input_pointer(&wants, &shape, &x, &y) == 1);
  CHECK(wants == (GRACEUI_WANT_KEYBOARD | GRACEUI_WANT_MOUSE));
  CHECK(shape == GRACEUI_POINTER_ARROW);
  CHECK(x == 96.0f);
  CHECK(y == 40.0f);
  // Its shape, then Ctrl: the mouse dropped, the hold kept; a shape set meanwhile is ignored.
  CHECK(api->set_pointer_shape(me, GRACEUI_POINTER_RESIZE_NWSE) == GRACEUI_OK);
  CHECK(api->set_pointer_shape(me, 5) == GRACEUI_REFUSED);
  CHECK(api->set_input_wants(me, GRACEUI_WANT_KEYBOARD) == GRACEUI_OK);
  CHECK(api->set_pointer_shape(me, GRACEUI_POINTER_MOVE) == GRACEUI_OK);
  REQUIRE(graceui_mock_input_pointer(&wants, &shape, nullptr, nullptr) == 1);
  CHECK(wants == GRACEUI_WANT_KEYBOARD);
  CHECK(shape == GRACEUI_POINTER_RESIZE_NWSE);
  CHECK(graceui_mock_input_holder() == me);
  // Refused wants change nothing; the mouse taken back.
  CHECK(api->set_input_wants(me, 0) == GRACEUI_REFUSED);
  CHECK(api->set_input_wants(me, 8) == GRACEUI_REFUSED);
  CHECK(api->set_input_wants(me, GRACEUI_WANT_KEYBOARD | GRACEUI_WANT_MOUSE) == GRACEUI_OK);
  REQUIRE(graceui_mock_input_pointer(&wants, nullptr, nullptr, nullptr) == 1);
  CHECK(wants == (GRACEUI_WANT_KEYBOARD | GRACEUI_WANT_MOUSE));
  // Another mod's calls change nothing of it; with no holder, OK and nothing done.
  const GraceUiConsumer other = connect("other-mod").answer.consumer;
  CHECK(api->set_input_wants(other, GRACEUI_WANT_MOUSE) == GRACEUI_OK);
  CHECK(api->set_pointer_shape(other, GRACEUI_POINTER_TEXT) == GRACEUI_OK);
  REQUIRE(graceui_mock_input_pointer(&wants, &shape, nullptr, nullptr) == 1);
  CHECK(wants == (GRACEUI_WANT_KEYBOARD | GRACEUI_WANT_MOUSE));
  CHECK(shape == GRACEUI_POINTER_RESIZE_NWSE);
  REQUIRE(api->release_input(me) == GRACEUI_OK);
  CHECK(graceui_mock_input_pointer(&wants, &shape, &x, &y) == 0);
  CHECK(api->set_input_wants(me, GRACEUI_WANT_MOUSE) == GRACEUI_OK);
  // A new grant starts with the arrow, and no start named reads -1.
  request.flags = 0;
  REQUIRE(api->request_input(me, &request, &answer) == GRACEUI_OK);
  REQUIRE(graceui_mock_input_pointer(nullptr, &shape, &x, &y) == 1);
  CHECK(shape == GRACEUI_POINTER_ARROW);
  CHECK(x == -1.0f);
  // A table of 1.18 has neither slot.
  graceui_mock_reset();
  graceui_mock_set_minor(18);
  CHECK_FALSE(GRACEUI_API1_COVERS(graceui_mock_api(), set_input_wants));
  CHECK(graceui_mock_api()->has_cap(GRACEUI_CAP_POINTER, std::strlen(GRACEUI_CAP_POINTER)) == 0);
}

TEST_CASE("notice-keys (ABI 1.21, D393): the cap of its minor alone, and a notice's text kept as the mod wrote it") {
  graceui_mock_reset();
  const Connected mod = connect("a-mod");
  const GraceUiApi1* api = graceui_mock_api();
  CHECK(api->has_cap(GRACEUI_CAP_NOTICE_KEYS, std::strlen(GRACEUI_CAP_NOTICE_KEYS)) == 1);
  const char text[] = "Press {menu_key} to begin.";
  GraceUiNotice notice{};
  notice.size = sizeof notice;
  notice.text = text;
  notice.text_length = std::strlen(text);
  CHECK(api->notice(mod.answer.consumer, &notice) == GRACEUI_OK);
  graceui_mock_reset();
  graceui_mock_set_minor(20);
  CHECK(graceui_mock_api()->has_cap(GRACEUI_CAP_NOTICE_KEYS, std::strlen(GRACEUI_CAP_NOTICE_KEYS)) == 0);
  graceui_mock_reset();
}

TEST_CASE("open_page (ABI 1.20): GraceUI's menu on one of the mod's pages, its holder handing input over") {
  graceui_mock_reset();
  const GraceUiApi1* api = graceui_mock_api();
  REQUIRE(GRACEUI_API1_COVERS(api, open_page));
  CHECK(api->has_cap(GRACEUI_CAP_OPEN_PAGE, std::strlen(GRACEUI_CAP_OPEN_PAGE)) == 1);
  const GraceUiConsumer me = connect("chat-mod").answer.consumer;
  static const char pages[] =
      R"({"space":"chat-mod","name":"Chat","minor":0,"categories":[{"id":"settings","name":"Settings"}],)"
      R"("pages":[{"id": "settings.interface","category":"settings","name":"Interface"}],"topics":[],"commands":[]})";
  static const char settings[] = R"({"schema":{"number":1,"hash":"0"},"settings":[]})";
  GraceUiSpaceDesc space{};
  space.size = sizeof space;
  space.views = GRACEUI_VIEW_GAME | GRACEUI_VIEW_BROWSER;
  space.pages = pages;
  space.pages_length = sizeof pages - 1;
  space.settings = settings;
  space.settings_length = sizeof settings - 1;
  space.increment = "0.2";
  space.increment_length = 3;
  REQUIRE(api->register_pages(me, &space) == GRACEUI_OK);
  GraceUiInputAnswer answer{};
  answer.size = sizeof answer;
  const char page[] = "settings.interface";
  // Refused: a page not among its ids, an empty one, a null answer.
  CHECK(api->open_page(me, "settings.nowhere", 16, &answer) == GRACEUI_REFUSED);
  CHECK(api->open_page(me, page, 0, &answer) == GRACEUI_REFUSED);
  CHECK(api->open_page(me, page, sizeof page - 1, nullptr) == GRACEUI_REFUSED);
  CHECK(graceui_mock_menu_page(nullptr, 0) == 0);
  // Not now while danger is claimed: nothing done, the holder kept.
  const std::uint64_t panel = make_panel(me);
  REQUIRE(api->show_panel(me, panel) == GRACEUI_OK);
  GraceUiInputRequest request{};
  request.size = sizeof request;
  request.kind = GRACEUI_HOLDER_PANEL;
  request.wants = GRACEUI_WANT_KEYBOARD | GRACEUI_WANT_MOUSE;
  request.panel = panel;
  request.flags = GRACEUI_INPUT_EVENTS;
  REQUIRE(api->request_input(me, &request, &answer) == GRACEUI_OK);
  REQUIRE(answer.answer == GRACEUI_INPUT_GRANTED);
  graceui_mock_set_input_answer(GRACEUI_INPUT_NOT_NOW, GRACEUI_NOT_NOW_GAME_MENU, nullptr);
  CHECK(api->open_page(me, page, sizeof page - 1, &answer) == GRACEUI_OK);
  CHECK(answer.answer == GRACEUI_INPUT_NOT_NOW);
  CHECK(answer.why == GRACEUI_NOT_NOW_GAME_MENU);
  CHECK(graceui_mock_input_holder() == me);
  graceui_mock_set_input_answer(GRACEUI_INPUT_GRANTED, 0, nullptr);
  // Granted: its holder ends, told GRACEUI_CLOSED_OPEN_PAGE, and the menu is open on the page.
  CHECK(api->open_page(me, page, sizeof page - 1, &answer) == GRACEUI_OK);
  CHECK(answer.answer == GRACEUI_INPUT_GRANTED);
  CHECK(graceui_mock_input_holder() == 0);
  char opened[65] = {};
  REQUIRE(graceui_mock_menu_page(opened, sizeof opened) == 1);
  CHECK(std::string(opened) == page);
  GraceUiEvent event{};
  event.size = sizeof event;
  bool ended = false;
  while (api->poll(me, &event) == GRACEUI_OK && event.kind != GRACEUI_EVENT_NONE) {
    if (event.kind == GRACEUI_EVENT_INPUT_ENDED) {
      ended = true;
      CHECK(event.why == GRACEUI_CLOSED_OPEN_PAGE);
    }
  }
  CHECK(ended);
  // The menu holds input now: another mod's request is refused naming GraceUI; danger closes the menu.
  const GraceUiConsumer other = connect("other-mod").answer.consumer;
  const std::uint64_t other_panel = make_panel(other);
  REQUIRE(api->show_panel(other, other_panel) == GRACEUI_OK);
  request.panel = other_panel;
  REQUIRE(api->request_input(other, &request, &answer) == GRACEUI_OK);
  CHECK(answer.answer == GRACEUI_INPUT_REFUSED);
  CHECK(std::string(answer.holder) == "graceui");
  graceui_mock_close_desktop(GRACEUI_WINDOW_BY_DESKTOP);
  CHECK(graceui_mock_menu_page(nullptr, 0) == 0);
  // Another mod holding input: refused naming it.
  REQUIRE(api->request_input(other, &request, &answer) == GRACEUI_OK);
  REQUIRE(answer.answer == GRACEUI_INPUT_GRANTED);
  CHECK(api->open_page(me, page, sizeof page - 1, &answer) == GRACEUI_OK);
  CHECK(answer.answer == GRACEUI_INPUT_REFUSED);
  CHECK(std::string(answer.holder) == "other-mod");
  CHECK(graceui_mock_input_holder() == other);
  // A mod built for 1.19 is refused; a table of 1.19 has no slot.
  const GraceUiConsumer older = connect("older-mod", 0, 19).answer.consumer;
  CHECK(api->open_page(older, page, sizeof page - 1, &answer) == GRACEUI_REFUSED);
  graceui_mock_reset();
  graceui_mock_set_minor(19);
  CHECK_FALSE(GRACEUI_API1_COVERS(graceui_mock_api(), open_page));
  CHECK(graceui_mock_api()->has_cap(GRACEUI_CAP_OPEN_PAGE, std::strlen(GRACEUI_CAP_OPEN_PAGE)) == 0);
}

TEST_CASE("browser_view and stop_serving (ABI 1.22): the state in the game, and a process that serves alone") {
  graceui_mock_reset();
  const GraceUiApi1* api = graceui_mock_api();
  REQUIRE(GRACEUI_API1_COVERS(api, stop_serving));
  CHECK(api->has_cap(GRACEUI_CAP_BROWSER_VIEW, std::strlen(GRACEUI_CAP_BROWSER_VIEW)) == 1);
  const GraceUiConsumer me = connect("example-mod").answer.consumer;
  GraceUiBrowserView view{};
  view.size = sizeof view;
  CHECK(api->browser_view(me, &view) == GRACEUI_OK);
  CHECK(view.port == 0);
  CHECK(view.tabs == 0);
  CHECK(view.serve_only == 0);
  CHECK(view.idle_ms == GRACEUI_NO_TAB_YET);
  graceui_mock_set_browser_view(8642, 1, 0);
  CHECK(api->browser_view(me, &view) == GRACEUI_OK);
  CHECK(view.port == 8642);
  CHECK(view.tabs == 1);
  CHECK(view.idle_ms == 0);
  CHECK(api->browser_view(me, nullptr) == GRACEUI_REFUSED);
  view.size = sizeof view - 1;
  CHECK(api->browser_view(me, &view) == GRACEUI_REFUSED);
  view.size = sizeof view;
  CHECK(api->stop_serving(me) == GRACEUI_REFUSED);  // the game's

  graceui_mock_set_serve_only(1);
  for (const char* cap : {GRACEUI_CAP_PAGES, GRACEUI_CAP_TILES, GRACEUI_CAP_LOG, GRACEUI_CAP_BROWSER_VIEW}) {
    CHECK(api->has_cap(cap, std::strlen(cap)) == 1);
  }
  for (const char* cap : {GRACEUI_CAP_NOTICES, GRACEUI_CAP_PANELS, GRACEUI_CAP_HOTKEYS, GRACEUI_CAP_PICTURES}) {
    CHECK(api->has_cap(cap, std::strlen(cap)) == 0);
  }
  GraceUiNotice hello{};
  hello.size = sizeof hello;
  hello.text = "Hello";
  hello.text_length = 5;
  CHECK(api->notice(me, &hello) == GRACEUI_INACTIVE);
  CHECK(api->log(me, GRACEUI_LOG_INFO, "Hello", 5) == GRACEUI_OK);
  CHECK(api->browser_view(me, &view) == GRACEUI_OK);
  CHECK(view.serve_only == 1);
  CHECK(api->stop_serving(me) == GRACEUI_OK);
  CHECK(api->browser_view(me, &view) == GRACEUI_INACTIVE);
  CHECK(api->stop_serving(me) == GRACEUI_INACTIVE);
  CHECK(connect("another-mod").answer.reason == GRACEUI_INACTIVE_STOPPED);

  graceui_mock_reset();
  graceui_mock_set_minor(21);
  CHECK_FALSE(GRACEUI_API1_COVERS(graceui_mock_api(), browser_view));
  CHECK(graceui_mock_api()->has_cap(GRACEUI_CAP_BROWSER_VIEW, std::strlen(GRACEUI_CAP_BROWSER_VIEW)) == 0);
}

namespace {

GraceUiPlace somewhere(std::uint64_t frame = 0) {
  GraceUiPlace place{};
  place.size = sizeof place;
  place.frame = frame;
  place.camera[2] = -4;
  place.camera_right[0] = 1;
  place.camera_up[1] = 1;
  place.camera_forward[2] = 1;
  place.fov_y = 0.84f;
  place.world_up[1] = 1;
  place.beside_height = 1.8f;
  place.faces[2] = -2;
  return place;
}

}  // namespace

TEST_CASE("a panel that stands in the world: the newest frame's place, a bad one refused, lifted (ABI 1.27, D519)") {
  graceui_mock_reset();
  const GraceUiApi1* api = graceui_mock_api();
  CHECK(GRACEUI_API1_COVERS(api, set_panel_place));
  CHECK(api->has_cap(GRACEUI_CAP_WORLD_PANELS, std::strlen(GRACEUI_CAP_WORLD_PANELS)) == 1);
  const GraceUiConsumer me = connect("a-mod").answer.consumer;
  const GraceUiConsumer them = connect("another").answer.consumer;
  const std::uint64_t panel = make_panel(me);
  GraceUiPlace now{};
  CHECK(graceui_mock_panel_place(panel, &now) == 0);

  GraceUiPlace place = somewhere(10);
  CHECK(api->set_panel_place(me, panel, &place) == GRACEUI_OK);
  REQUIRE(graceui_mock_panel_place(panel, &now) == 1);
  CHECK(now.camera[2] == doctest::Approx(-4));
  place.camera[2] = -5;
  place.frame = 9;  // late
  CHECK(api->set_panel_place(me, panel, &place) == GRACEUI_OK);
  REQUIRE(graceui_mock_panel_place(panel, &now) == 1);
  CHECK(now.camera[2] == doctest::Approx(-4));
  place.frame = 11;
  CHECK(api->set_panel_place(me, panel, &place) == GRACEUI_OK);
  REQUIRE(graceui_mock_panel_place(panel, &now) == 1);
  CHECK(now.camera[2] == doctest::Approx(-5));

  const auto refused = [&](auto&& change) {
    GraceUiPlace bad = somewhere();
    change(bad);
    CHECK(api->set_panel_place(me, panel, &bad) == GRACEUI_REFUSED);
  };
  refused([](GraceUiPlace& p) { p.size = 8; });
  refused([](GraceUiPlace& p) { p.flags = 1; });
  refused([](GraceUiPlace& p) { p.fov_y = 0; });
  refused([](GraceUiPlace& p) { p.beside_height = 0; });
  refused([](GraceUiPlace& p) { p.beside_radius = -1; });
  refused([](GraceUiPlace& p) { p.camera_up[1] = 2; });
  refused([](GraceUiPlace& p) { p.camera_right[0] = 0; p.camera_right[1] = 1; });
  refused([](GraceUiPlace& p) { p.camera[0] = std::numeric_limits<float>::quiet_NaN(); });
  CHECK(api->set_panel_place(them, panel, &place) == GRACEUI_REFUSED);

  CHECK(api->set_panel_place(me, panel, nullptr) == GRACEUI_OK);
  CHECK(graceui_mock_panel_place(panel, nullptr) == 0);
  place = somewhere(1);  // its numbers begin anew
  CHECK(api->set_panel_place(me, panel, &place) == GRACEUI_OK);
  CHECK(graceui_mock_panel_place(panel, nullptr) == 1);

  graceui_mock_reset();
  graceui_mock_set_minor(26);
  CHECK_FALSE(GRACEUI_API1_COVERS(graceui_mock_api(), set_panel_place));
  CHECK(graceui_mock_api()->has_cap(GRACEUI_CAP_WORLD_PANELS, std::strlen(GRACEUI_CAP_WORLD_PANELS)) == 0);
}

TEST_CASE("a list on a panel: kept as given, no list of the mod's beside it, what is chosen told (ABI 1.27, D520)") {
  graceui_mock_reset();
  const GraceUiApi1* api = graceui_mock_api();
  const GraceUiConsumer me = connect("a-mod").answer.consumer;
  const std::uint64_t panel = make_panel(me);
  const std::string_view wares = R"({"title":"Tinker","rows":[{"id":"kettle","label":"Copper kettle"}]})";
  CHECK(graceui_mock_panel_list(panel) == nullptr);
  CHECK(api->set_panel_list(me, panel, wares.data(), wares.size()) == GRACEUI_OK);
  REQUIRE(graceui_mock_panel_list(panel) != nullptr);
  CHECK(graceui_mock_panel_list(panel) == wares);
  CHECK(api->set_panel_list(me, panel, "[]", 2) == GRACEUI_REFUSED);
  CHECK(api->set_panel_list(me, panel, nullptr, 4) == GRACEUI_REFUSED);
  CHECK(api->set_panel_list(me, panel + 1, wares.data(), wares.size()) == GRACEUI_REFUSED);

  GraceUiDrawList empty{};
  empty.size = sizeof empty;
  empty.command_size = sizeof(GraceUiDrawCommand);
  CHECK(api->submit(me, panel, &empty) == GRACEUI_REFUSED);
  // Its size is GraceUI's, its place the mod's.
  GraceUiPanelDesc bounds{};
  REQUIRE(graceui_mock_panel_bounds(panel, &bounds) == 1);
  bounds.x = 40;
  bounds.width = 7;
  CHECK(api->set_panel_bounds(me, panel, &bounds) == GRACEUI_OK);
  REQUIRE(graceui_mock_panel_bounds(panel, &bounds) == 1);
  CHECK(bounds.x == doctest::Approx(40));
  CHECK(bounds.width == doctest::Approx(100));

  CHECK(graceui_mock_choose(panel, GRACEUI_LIST_ROW, "kettle") == 0);  // it holds no input
  REQUIRE(api->show_panel(me, panel) == GRACEUI_OK);
  REQUIRE(request_input(me, panel, GRACEUI_INPUT_EVENTS).answer == GRACEUI_INPUT_GRANTED);
  REQUIRE(graceui_mock_choose(panel, GRACEUI_LIST_ROW, "kettle") == 1);
  REQUIRE(graceui_mock_choose(panel, GRACEUI_LIST_BACK, nullptr) == 1);
  CHECK(poll(me, static_cast<std::uint32_t>(offsetof(GraceUiEvent, list_event))).event.kind == GRACEUI_EVENT_NONE);
  CHECK(poll(me, sizeof(GraceUiEvent), 3).status == GRACEUI_FULL);
  const Polled row = poll(me);
  CHECK(row.event.kind == GRACEUI_EVENT_LIST);
  CHECK(row.event.list_event == GRACEUI_LIST_ROW);
  CHECK(row.event.panel_id == panel);
  CHECK(row.frame == "kettle");
  const Polled back = poll(me);
  CHECK(back.event.list_event == GRACEUI_LIST_BACK);
  CHECK(back.event.frame_length == 0);

  CHECK(api->set_panel_list(me, panel, nullptr, 0) == GRACEUI_OK);  // the mod's to draw again
  CHECK(graceui_mock_panel_list(panel) == nullptr);
  CHECK(api->submit(me, panel, &empty) == GRACEUI_OK);
}

TEST_CASE("what stands before a screen goes with its place, copied (ABI 1.32, D551)") {
  graceui_mock_reset();
  const GraceUiApi1* api = graceui_mock_api();
  const GraceUiConsumer me = connect("a-mod").answer.consumer;
  const std::uint64_t panel = make_panel(me);
  CHECK(api->has_cap(GRACEUI_CAP_WORLD_FRONT, std::strlen(GRACEUI_CAP_WORLD_FRONT)) == 1);
  GraceUiCapsule rods[2] = {{{0, 1, 0}, {0, 1.5f, 0}, 0.25f}, {{0, 1.6f, 0}, {0, 1.7f, 0}, 0.16f}};
  GraceUiPlace place = somewhere(1);
  place.front = rods;
  place.front_count = 2;
  place.front_size = sizeof rods[0];
  REQUIRE(api->set_panel_place(me, panel, &place) == GRACEUI_OK);
  rods[1].radius = 9;  // the mod's own again after the call
  GraceUiPlace kept{};
  REQUIRE(graceui_mock_panel_place(panel, &kept) == 1);
  REQUIRE(kept.front_count == 2);
  CHECK(kept.front[1].radius == doctest::Approx(0.16f));
  CHECK(kept.front[1].b[1] == doctest::Approx(1.7f));
  CHECK(api->set_panel_place(me, panel, &place) == GRACEUI_REFUSED);  // a rod 9 m thick
  rods[1].radius = 0.16f;
  place.front_count = GRACEUI_FRONT_MAX + 1;
  CHECK(api->set_panel_place(me, panel, &place) == GRACEUI_REFUSED);
  place.front_count = 2;
  place.front = nullptr;
  CHECK(api->set_panel_place(me, panel, &place) == GRACEUI_REFUSED);
  // A place of the size before has none, whatever lies after it.
  place.size = static_cast<std::uint32_t>(offsetof(GraceUiPlace, front));
  REQUIRE(api->set_panel_place(me, panel, &place) == GRACEUI_OK);
  REQUIRE(graceui_mock_panel_place(panel, &kept) == 1);
  CHECK(kept.front_count == 0);
  CHECK(kept.front == nullptr);
}

TEST_CASE("the list the mouse reaches while another panel holds input (ABI 1.31, D549)") {
  graceui_mock_reset();
  const GraceUiApi1* api = graceui_mock_api();
  const GraceUiConsumer me = connect("a-mod").answer.consumer;
  const std::uint64_t list = make_panel(me);
  const std::uint64_t box = make_panel(me);
  const std::uint64_t other = make_panel(me);
  CHECK(api->set_pointer_list(me, list) == GRACEUI_REFUSED);  // it has no list yet
  const std::string_view asked = R"({"title":"Tinker","rows":[{"id":"mill","label":"By the mill"}]})";
  REQUIRE(api->set_panel_list(me, list, asked.data(), asked.size()) == GRACEUI_OK);
  CHECK(api->set_pointer_list(me, list) == GRACEUI_OK);
  CHECK(api->set_pointer_list(me, other) == GRACEUI_REFUSED);
  REQUIRE(api->show_panel(me, list) == GRACEUI_OK);
  REQUIRE(api->show_panel(me, box) == GRACEUI_OK);
  CHECK(graceui_mock_choose(list, GRACEUI_LIST_ROW, "mill") == 0);  // nothing of the mod's holds input
  REQUIRE(request_input(me, box, GRACEUI_INPUT_EVENTS).answer == GRACEUI_INPUT_GRANTED);
  CHECK(graceui_mock_choose(list, GRACEUI_LIST_ROW, "mill") == 0);  // it took the keyboard alone
  REQUIRE(api->set_input_wants(me, GRACEUI_WANT_KEYBOARD | GRACEUI_WANT_MOUSE) == GRACEUI_OK);
  CHECK(graceui_mock_choose(list, GRACEUI_LIST_BACK, nullptr) == 0);  // Back is a key's
  REQUIRE(graceui_mock_choose(list, GRACEUI_LIST_ROW, "mill") == 1);
  const Polled row = poll(me);
  CHECK(row.event.kind == GRACEUI_EVENT_LIST);
  CHECK(row.event.panel_id == list);
  CHECK(row.frame == "mill");
  CHECK(api->set_pointer_list(me, 0) == GRACEUI_OK);
  CHECK(graceui_mock_choose(list, GRACEUI_LIST_ROW, "mill") == 0);
  // Asked again for another panel, what the request names goes with it; for the same one, its wants stay (D550).
  CHECK(api->set_pointer_list(me, list) == GRACEUI_OK);
  REQUIRE(request_input(me, box, GRACEUI_INPUT_EVENTS).answer == GRACEUI_INPUT_GRANTED);
  CHECK(graceui_mock_choose(list, GRACEUI_LIST_ROW, "mill") == 1);  // the mouse is still its
  REQUIRE(api->set_pointer_shape(me, GRACEUI_POINTER_TEXT) == GRACEUI_OK);
  REQUIRE(api->show_panel(me, other) == GRACEUI_OK);
  REQUIRE(request_input(me, other, GRACEUI_INPUT_EVENTS).answer == GRACEUI_INPUT_GRANTED);
  CHECK(graceui_mock_choose(list, GRACEUI_LIST_ROW, "mill") == 0);  // the keyboard alone, as it asked
  std::uint32_t shape = 9;
  REQUIRE(graceui_mock_input_pointer(nullptr, &shape, nullptr, nullptr) == 1);
  CHECK(shape == GRACEUI_POINTER_ARROW);  // the field's beam stays behind (D553)
  // The list itself, with the mouse alone: a click is told, and no way back, which a key or the pad gives.
  REQUIRE(request_input(me, list, GRACEUI_INPUT_EVENTS).answer == GRACEUI_INPUT_GRANTED);
  REQUIRE(api->set_input_wants(me, GRACEUI_WANT_MOUSE) == GRACEUI_OK);
  CHECK(graceui_mock_choose(list, GRACEUI_LIST_ROW, "mill") == 1);
  CHECK(graceui_mock_choose(list, GRACEUI_LIST_BACK, nullptr) == 0);
  REQUIRE(api->set_input_wants(me, GRACEUI_WANT_MOUSE | GRACEUI_WANT_PAD) == GRACEUI_OK);
  CHECK(graceui_mock_choose(list, GRACEUI_LIST_BACK, nullptr) == 1);
  graceui_mock_reset();
  graceui_mock_set_minor(30);
  CHECK_FALSE(GRACEUI_API1_COVERS(graceui_mock_api(), set_pointer_list));
}

TEST_CASE("a list's sheet of pictures is counted, and refused when it is none (ABI 1.28, D524)") {
  graceui_mock_reset();
  const GraceUiApi1* api = graceui_mock_api();
  const GraceUiConsumer me = connect("a-mod").answer.consumer;
  const std::vector<std::uint32_t> pixels(256 * 128);
  GraceUiPictureSheet sheet{};
  sheet.size = sizeof sheet;
  sheet.width = 256;
  sheet.height = 128;
  sheet.row_bytes = 256 * 4;
  sheet.cell_width = sheet.cell_height = 64;
  sheet.pixels = pixels.data();
  CHECK(api->set_list_pictures(me, &sheet) == GRACEUI_OK);
  CHECK(graceui_mock_call(graceui_mock_call_count() - 1)->value == 8);  // eight pictures
  for (int k = 0; k < 4; ++k) {
    GraceUiPictureSheet bad = sheet;
    bad.cell_width = k == 0 ? 300 : bad.cell_width;
    bad.row_bytes = k == 1 ? 256 : bad.row_bytes;
    bad.pixels = k == 2 ? nullptr : bad.pixels;
    bad.width = k == 3 ? GRACEUI_SHEET_SIDE_MAX + 1 : bad.width;
    CHECK(api->set_list_pictures(me, &bad) == GRACEUI_REFUSED);
  }
  CHECK(api->set_list_pictures(me, nullptr) == GRACEUI_OK);
  graceui_mock_reset();
  graceui_mock_set_minor(27);
  CHECK_FALSE(GRACEUI_API1_COVERS(graceui_mock_api(), set_list_pictures));
}

TEST_CASE("taps for the game's own list: off until allowed, one at a time, and the choice held back (ABI 1.29, D530)") {
  graceui_mock_reset();
  const GraceUiApi1* api = graceui_mock_api();
  const GraceUiConsumer me = connect("a-mod").answer.consumer;
  const GraceUiConsumer other = connect("b-mod").answer.consumer;
  const auto tap = [&](std::uint32_t action, std::uint32_t key, GraceUiConsumer who) {
    GraceUiListTap asked{};
    asked.size = sizeof asked;
    asked.action = action;
    asked.key = key;
    GraceUiTapAnswer answer{};
    answer.size = sizeof answer;
    const GraceUiStatus status = api->tap_list(who, &asked, &answer);
    return std::pair(status, answer);
  };
  constexpr std::uint32_t kDown = 0x28;  // VK_DOWN
  CHECK(tap(GRACEUI_TAP_DOWN, kDown, me).second.answer == GRACEUI_TAP_NOT_ALLOWED);
  graceui_mock_allow_taps(me, 1);
  for (const std::uint32_t key : {0u, 0x1Bu, 0x10u, 0x11u, 0x5Bu, 0x74u, 0xFFu}) {
    CAPTURE(key);
    CHECK(tap(GRACEUI_TAP_DOWN, key, me).first == GRACEUI_REFUSED);
  }
  CHECK(tap(5, kDown, me).first == GRACEUI_REFUSED);
  graceui_mock_player_holds_a_key(1);
  CHECK(tap(GRACEUI_TAP_DOWN, kDown, me).second.answer == GRACEUI_TAP_PLAYER);
  graceui_mock_player_holds_a_key(0);
  const auto [status, taken] = tap(GRACEUI_TAP_DOWN, kDown, me);
  REQUIRE(status == GRACEUI_OK);
  REQUIRE(taken.answer == GRACEUI_TAP_TAKEN);
  CHECK(taken.ticket != 0);
  CHECK(tap(GRACEUI_TAP_DOWN, kDown, me).second.answer == GRACEUI_TAP_UNDER_WAY);
  std::uint32_t action = 0;
  std::uint32_t key = 0;
  GraceUiConsumer whose = 0;
  CHECK(graceui_mock_tap(&action, &key, &whose) == taken.ticket);
  CHECK(action == GRACEUI_TAP_DOWN);
  CHECK(key == kDown);
  CHECK(whose == me);
  REQUIRE(graceui_mock_end_tap(taken.ticket, GRACEUI_TAP_END_GIVEN) == 1);
  CHECK(graceui_mock_end_tap(taken.ticket, GRACEUI_TAP_END_GIVEN) == 0);
  CHECK(poll(other).event.kind == GRACEUI_EVENT_NONE);
  const Polled ended = poll(me);
  CHECK(ended.event.kind == GRACEUI_EVENT_TAP);
  CHECK(ended.event.ticket == taken.ticket);
  CHECK(ended.event.tap_end == GRACEUI_TAP_END_GIVEN);

  // The choice, held back first; it ends the holding back.
  graceui_mock_player_holds_a_key(1);
  CHECK(tap(GRACEUI_TAP_CHOOSE, 0x45, me).second.answer == GRACEUI_TAP_NOT_HELD_BACK);
  GraceUiTapAnswer held{};
  held.size = sizeof held;
  REQUIRE(api->hold_back_player(me, &held) == GRACEUI_OK);
  CHECK(held.answer == GRACEUI_TAP_TAKEN);
  CHECK(graceui_mock_held_back() == me);
  graceui_mock_allow_taps(other, 1);
  REQUIRE(api->hold_back_player(other, &held) == GRACEUI_OK);
  CHECK(held.answer == GRACEUI_TAP_UNDER_WAY);
  CHECK(tap(GRACEUI_TAP_DOWN, kDown, other).second.answer == GRACEUI_TAP_UNDER_WAY);  // the line stays where it is
  const auto choice = tap(GRACEUI_TAP_CHOOSE, 0x45, me).second;
  REQUIRE(choice.answer == GRACEUI_TAP_TAKEN);
  REQUIRE(graceui_mock_end_tap(choice.ticket, GRACEUI_TAP_END_STOPPED) == 1);
  CHECK(graceui_mock_held_back() == 0);
  CHECK(poll(me).event.tap_end == GRACEUI_TAP_END_STOPPED);

  // An older GraceUI has neither slot.
  graceui_mock_reset();
  graceui_mock_set_minor(28);
  CHECK_FALSE(GRACEUI_API1_COVERS(graceui_mock_api(), tap_list));
  CHECK_FALSE(GRACEUI_API1_COVERS(graceui_mock_api(), hold_back_player));
}

TEST_CASE("a page of goods: a switch of its own, and the player's own press of the list's button (ABI 1.33, D556)") {
  graceui_mock_reset();
  const GraceUiApi1* api = graceui_mock_api();
  GraceUiConnectRequest request{};
  request.size = sizeof request;
  request.abi_minor = GRACEUI_ABI1_MINOR;
  request.id = "a-mod";
  request.id_length = 5;
  request.name = "A mod";
  request.name_length = 5;
  constexpr std::string_view kCaps = "panels input list-taps tap-goods";
  request.caps = kCaps.data();
  request.caps_length = kCaps.size();
  GraceUiConnectAnswer made{};
  made.size = sizeof made;
  REQUIRE(api->connect(&request, &made) == GRACEUI_OK);
  const GraceUiConsumer me = made.consumer;
  const auto tap = [&](std::uint32_t action, std::uint32_t where = GRACEUI_TAP_ON_GOODS) {
    GraceUiListTap asked{};
    asked.size = sizeof asked;
    asked.action = action;
    asked.key = 0x27;  // VK_RIGHT
    asked.where = where;
    GraceUiTapAnswer answer{};
    answer.size = sizeof answer;
    return api->tap_list(me, &asked, &answer) == GRACEUI_OK ? answer.answer : 100u;
  };
  const auto through = [&](std::uint32_t action) {
    const std::uint32_t answer = tap(action);
    if (answer == GRACEUI_TAP_TAKEN) {
      graceui_mock_end_tap(graceui_mock_tap(nullptr, nullptr, nullptr), GRACEUI_TAP_END_GIVEN);
    }
    return answer;
  };
  CHECK(tap(GRACEUI_TAP_TALK) == 100u);
  CHECK(tap(GRACEUI_TAP_LEFT, GRACEUI_TAP_ON_LIST) == 100u);
  CHECK(tap(GRACEUI_TAP_BACK, GRACEUI_TAP_ON_LIST) == 100u);
  CHECK(tap(GRACEUI_TAP_NEXT_KIND, GRACEUI_TAP_ON_LIST) == 100u);
  CHECK(tap(GRACEUI_TAP_NEXT_KIND + 1) == 100u);
  CHECK(tap(GRACEUI_TAP_DOWN, 2) == 100u);
  graceui_mock_allow_taps(me, 1);
  CHECK(tap(GRACEUI_TAP_RIGHT) == GRACEUI_TAP_NOT_ALLOWED);  // a yes to the lists counts for nothing here
  graceui_mock_allow_goods(me, 1);
  CHECK(tap(GRACEUI_TAP_RIGHT) == GRACEUI_TAP_NO_PRESS);

  const std::uint64_t panel = make_panel(me);
  const std::string_view plain = R"({"title":"Tinker","rows":[{"id":"rope","label":"Rope"}]})";
  const std::string_view sells = R"({"title":"Tinker","press":"Buy","rows":[{"id":"rope","label":"Rope"}]})";
  REQUIRE(api->show_panel(me, panel) == GRACEUI_OK);
  REQUIRE(api->set_panel_list(me, panel, plain.data(), plain.size()) == GRACEUI_OK);
  REQUIRE(request_input(me, panel, GRACEUI_INPUT_EVENTS).answer == GRACEUI_INPUT_GRANTED);
  REQUIRE(graceui_mock_choose(panel, GRACEUI_LIST_ROW, "rope") == 1);
  CHECK(tap(GRACEUI_TAP_RIGHT) == GRACEUI_TAP_NO_PRESS);  // no button, no press
  REQUIRE(api->set_panel_list(me, panel, sells.data(), sells.size()) == GRACEUI_OK);
  REQUIRE(graceui_mock_choose(panel, GRACEUI_LIST_ROW, "rope") == 1);
  REQUIRE(api->release_input(me) == GRACEUI_OK);
  for (const std::uint32_t action : {GRACEUI_TAP_RIGHT, GRACEUI_TAP_DOWN, GRACEUI_TAP_LEFT, GRACEUI_TAP_UP,
                                     GRACEUI_TAP_NEXT_KIND, GRACEUI_TAP_PREVIOUS_KIND}) {
    CHECK(through(action) == GRACEUI_TAP_TAKEN);
  }
  CHECK(tap(GRACEUI_TAP_CHOOSE) == GRACEUI_TAP_NOT_HELD_BACK);
  GraceUiTapAnswer held{};
  held.size = sizeof held;
  for (int i = 0; i < 2; ++i) {
    REQUIRE(api->hold_back_player(me, &held) == GRACEUI_OK);
    CHECK(held.answer == GRACEUI_TAP_TAKEN);
    CHECK(through(GRACEUI_TAP_CHOOSE) == GRACEUI_TAP_TAKEN);
  }
  REQUIRE(api->hold_back_player(me, &held) == GRACEUI_OK);
  CHECK(through(GRACEUI_TAP_CHOOSE) == GRACEUI_TAP_NO_PRESS);  // the good and the box: another piece, another press
  CHECK(through(GRACEUI_TAP_BACK) == GRACEUI_TAP_TAKEN);
  CHECK(graceui_mock_held_back() == 0);
  CHECK(tap(GRACEUI_TAP_BACK) == GRACEUI_TAP_NOT_HELD_BACK);

  // One that ends early ends them all, and so do the test's 30 seconds and the switch.
  REQUIRE(tap(GRACEUI_TAP_RIGHT) == GRACEUI_TAP_TAKEN);
  graceui_mock_end_tap(graceui_mock_tap(nullptr, nullptr, nullptr), GRACEUI_TAP_END_PLAYER);
  CHECK(tap(GRACEUI_TAP_RIGHT) == GRACEUI_TAP_NO_PRESS);
  const auto press_again = [&] {
    REQUIRE(request_input(me, panel, GRACEUI_INPUT_EVENTS).answer == GRACEUI_INPUT_GRANTED);
    REQUIRE(graceui_mock_choose(panel, GRACEUI_LIST_ROW, "rope") == 1);
    REQUIRE(api->release_input(me) == GRACEUI_OK);
  };
  press_again();
  CHECK(through(GRACEUI_TAP_RIGHT) == GRACEUI_TAP_TAKEN);
  graceui_mock_end_press();
  CHECK(tap(GRACEUI_TAP_RIGHT) == GRACEUI_TAP_NO_PRESS);
  press_again();
  graceui_mock_player_holds_a_key(1);
  CHECK(tap(GRACEUI_TAP_RIGHT) == GRACEUI_TAP_NO_PRESS);
  graceui_mock_player_holds_a_key(0);
  CHECK(tap(GRACEUI_TAP_RIGHT) == GRACEUI_TAP_NO_PRESS);  // it is over, and not put off
  press_again();
  REQUIRE(tap(GRACEUI_TAP_RIGHT) == GRACEUI_TAP_TAKEN);
  graceui_mock_allow_goods(me, 0);
  CHECK(graceui_mock_tap(nullptr, nullptr, nullptr) == 0);
  CHECK(tap(GRACEUI_TAP_RIGHT) == GRACEUI_TAP_NOT_ALLOWED);
  graceui_mock_allow_goods(me, 1);
  CHECK(tap(GRACEUI_TAP_RIGHT) == GRACEUI_TAP_NO_PRESS);

  // Allowed goods and no lists: the holding back goes by the press too, and says so without one.
  graceui_mock_allow_taps(me, 0);
  REQUIRE(api->hold_back_player(me, &held) == GRACEUI_OK);
  CHECK(held.answer == GRACEUI_TAP_NO_PRESS);
  press_again();
  REQUIRE(api->hold_back_player(me, &held) == GRACEUI_OK);
  CHECK(held.answer == GRACEUI_TAP_TAKEN);
  CHECK(through(GRACEUI_TAP_CHOOSE) == GRACEUI_TAP_TAKEN);
  CHECK(tap(GRACEUI_TAP_DOWN, GRACEUI_TAP_ON_LIST) == GRACEUI_TAP_NOT_ALLOWED);
  graceui_mock_end_press();

  // What is no press of a button: the list's own member says so, and the row's.
  const auto opens = [&](std::string_view list, const char* row) {
    REQUIRE(api->set_panel_list(me, panel, list.data(), list.size()) == GRACEUI_OK);
    REQUIRE(request_input(me, panel, GRACEUI_INPUT_EVENTS).answer == GRACEUI_INPUT_GRANTED);
    graceui_mock_choose(panel, GRACEUI_LIST_ROW, row);
    REQUIRE(api->release_input(me) == GRACEUI_OK);
    const bool open = through(GRACEUI_TAP_RIGHT) == GRACEUI_TAP_TAKEN;
    graceui_mock_end_press();
    return open;
  };
  CHECK(opens(R"({"title":"A","press" : "Buy" ,"rows":[{"id":"rope","label":"\"press\": \"x\""}]})", "rope"));
  CHECK_FALSE(opens(R"({"title":"A","press":"","rows":[{"id":"rope","label":"Rope"}]})", "rope"));
  CHECK_FALSE(opens(R"({"title":"A","rows":[{"id":"rope","label":"Rope","press":true}]})", "rope"));
  constexpr std::string_view kThree = R"({"title":"A","tabs":[{"id":"t","label":"T"}],"tab":"t","rows":[
      {"id":"rope","label":"Rope","press":false,"why":"Worn"},{"id":"bell","label":"Bell","facts":[{"id":"x"}]},
      {"id":"jar","label":"Jar","off":true}],"press":"Buy"})";
  CHECK_FALSE(opens(kThree, "rope"));
  CHECK(opens(kThree, "bell"));
  CHECK_FALSE(opens(kThree, "jar"));
  CHECK_FALSE(opens(kThree, "t"));
  CHECK_FALSE(opens(kThree, "gone"));

  graceui_mock_reset();
  graceui_mock_set_minor(32);
  CHECK(graceui_mock_api()->has_cap(GRACEUI_CAP_TAP_GOODS, std::strlen(GRACEUI_CAP_TAP_GOODS)) == 0);
}

TEST_CASE("a hotkey's release comes to a mod of ABI 1.27, after its press (D521)") {
  graceui_mock_reset();
  const GraceUiConsumer me = connect("a-mod").answer.consumer;
  std::uint32_t hotkey = 0;
  REQUIRE(register_hotkey(me, hotkey_desc(0x7A, "look"), &hotkey) == GRACEUI_OK);
  CHECK(graceui_mock_push_hotkey(me, hotkey, 1) == 1);
  CHECK(graceui_mock_release_hotkey(me, hotkey) == 1);
  CHECK(graceui_mock_release_hotkey(me, hotkey + 1) == 0);
  CHECK(poll(me).event.kind == GRACEUI_EVENT_HOTKEY);
  const Polled up = poll(me);
  CHECK(up.event.kind == GRACEUI_EVENT_HOTKEY_RELEASED);
  CHECK(up.event.hotkey_id == hotkey);
}

TEST_CASE("the camera turned while the mod holds the mouse, a place's size in the world, and the talk (ABI 1.30)") {
  graceui_mock_reset();
  const GraceUiApi1* api = graceui_mock_api();
  for (const char* cap : {GRACEUI_CAP_WORLD_OBJECT, GRACEUI_CAP_INPUT_LOOK, GRACEUI_CAP_LIST_PRESS, GRACEUI_CAP_TAP_TALK}) {
    CHECK(api->has_cap(cap, std::strlen(cap)) == 1);
  }
  GraceUiConnectRequest request{};
  request.size = sizeof request;
  request.abi_minor = GRACEUI_ABI1_MINOR;
  request.id = "talker";
  request.id_length = 6;
  request.name = "Talker";
  request.name_length = 6;
  request.caps = "list-taps tap-talk";
  request.caps_length = 18;
  GraceUiConnectAnswer answer{};
  answer.size = sizeof answer;
  REQUIRE(api->connect(&request, &answer) == GRACEUI_OK);
  const GraceUiConsumer me = answer.consumer;
  const GraceUiConsumer plain = connect("a-mod").answer.consumer;
  const std::uint64_t panel = make_panel(me);
  REQUIRE(api->show_panel(me, panel) == GRACEUI_OK);

  GraceUiPlace place = somewhere(1);
  for (const float good : {0.0f, 0.25f, 1.0f, 4.0f}) {
    place.object_size = good;
    CHECK(api->set_panel_place(me, panel, &place) == GRACEUI_OK);
  }
  for (const float bad : {0.1f, 5.0f, -1.0f, std::numeric_limits<float>::quiet_NaN()}) {
    place.object_size = bad;
    CHECK(api->set_panel_place(me, panel, &place) == GRACEUI_REFUSED);
  }

  CHECK(graceui_mock_look(1) == 0);  // nobody holds input
  GraceUiInputRequest asked{};
  asked.size = sizeof asked;
  asked.kind = GRACEUI_HOLDER_PANEL;
  asked.wants = GRACEUI_WANT_KEYBOARD | GRACEUI_WANT_PAD;
  asked.panel = panel;
  asked.flags = GRACEUI_INPUT_EVENTS | GRACEUI_INPUT_LOOK;
  GraceUiInputAnswer given{};
  given.size = sizeof given;
  CHECK(api->request_input(me, &asked, &given) == GRACEUI_REFUSED);  // without the mouse
  asked.wants |= GRACEUI_WANT_MOUSE;
  REQUIRE(api->request_input(me, &asked, &given) == GRACEUI_OK);
  REQUIRE(given.answer == GRACEUI_INPUT_GRANTED);

  const auto tap = [&](std::uint32_t action, GraceUiConsumer who) {
    GraceUiListTap one{};
    one.size = sizeof one;
    one.action = action;
    one.key = 'E';
    GraceUiTapAnswer out{};
    out.size = sizeof out;
    REQUIRE(api->tap_list(who, &one, &out) == GRACEUI_OK);
    return out.answer;
  };
  graceui_mock_allow_taps(me, 1);
  graceui_mock_allow_taps(plain, 1);
  CHECK(tap(GRACEUI_TAP_TALK, plain) == GRACEUI_TAP_NOT_ALLOWED);  // it never named the cap
  REQUIRE(graceui_mock_look(1) == 1);
  CHECK(tap(GRACEUI_TAP_DOWN, me) == GRACEUI_TAP_PLAYER);
  REQUIRE(graceui_mock_look(0) == 1);
  CHECK(tap(GRACEUI_TAP_TALK, me) == GRACEUI_TAP_TAKEN);
  GraceUiEvent event{};
  event.size = sizeof event;
  for (const std::uint32_t on : {1u, 0u}) {
    REQUIRE(api->poll(me, &event) == GRACEUI_OK);
    CHECK(event.kind == GRACEUI_EVENT_LOOK);
    CHECK(event.pressed == on);
  }
  // It ends with the holder, whose end alone is told.
  REQUIRE(graceui_mock_look(1) == 1);
  REQUIRE(api->poll(me, &event) == GRACEUI_OK);
  REQUIRE(api->release_input(me) == GRACEUI_OK);
  REQUIRE(api->poll(me, &event) == GRACEUI_OK);
  CHECK(event.kind == GRACEUI_EVENT_INPUT_ENDED);
  CHECK(graceui_mock_look(0) == 0);

  graceui_mock_reset();
  graceui_mock_set_minor(29);
  CHECK(graceui_mock_api()->has_cap(GRACEUI_CAP_TAP_TALK, std::strlen(GRACEUI_CAP_TAP_TALK)) == 0);
  graceui_mock_reset();
}
