// grace-spaces (D169): a mod's space across the ABI, end to end through the real server on loopback: its registration
// checked; a view's sub and cmd reaching the mod as frames from poll; its state reaching the view; its answer routed by
// the reply handle, once; a buffer too small kept for the next poll; an unanswered command answered internal; a mod that
// disconnects taking its space with it. And GraceUI's own space: the settings topic and its commands, shared with the
// in-game menu through one store.
#include <doctest/doctest.h>

#include <algorithm>
#include <atomic>

#include <chrono>
#include <map>
#include <numeric>
#include <string>
#include <thread>
#include <vector>

#include "client.h"
#include "grace/pages/builtin.h"
#include "grace/serve/codec.h"
#include "grace/spaces/own_space.h"
#include "grace/spaces/registry.h"
#include "harness.h"

namespace {

using namespace grace;
using namespace grace::serve::iotest;
using protocol::Json;
using spaces::EventKind;
using spaces::Status;

constexpr std::uint64_t kMod = 7;

std::string demo_pages() { return std::string(pages::builtin_spaces()[1].pages); }
std::string demo_settings() { return std::string(pages::builtin_spaces()[1].settings); }

spaces::Registration demo_registration(const std::string& pages, const std::string& settings,
                                       std::uint32_t views = spaces::kViewBrowser) {
  spaces::Registration in;
  in.views = views;
  in.version = "1.0.0";
  in.increment = "0.2";
  in.pages = pages;
  in.settings = settings;
  return in;
}

struct Polled {
  Status status = Status::ok;
  EventKind kind = EventKind::none;
  std::uint64_t reply = 0;
  std::uint64_t length = 0;
  std::string frame;
};

Polled poll(spaces::Registry& registry, std::size_t capacity = 16384) {
  Polled out;
  std::string buffer(capacity, '\0');
  out.status = registry.poll(kMod, buffer.data(), capacity, out.kind, out.reply, out.length);
  if (out.status == Status::ok) {
    out.frame = buffer.substr(0, out.length);
  }
  return out;
}

// Polls until an event comes, at most 2 s.
Polled wait_event(spaces::Registry& registry) {
  for (int i = 0; i < 200; ++i) {
    Polled polled = poll(registry);
    if (polled.kind != EventKind::none || polled.status != Status::ok) {
      return polled;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  return {};
}

Fixture::Options no_spaces() {
  Fixture::Options options;
  options.spaces = false;
  return options;
}

}  // namespace

TEST_CASE("a registration is checked: views, its own id, decodable page data, one space a mod") {
  spaces::Registry registry;
  const std::string pages = demo_pages();
  const std::string settings = demo_settings();
  std::string why;
  CHECK(registry.add(kMod, "lantern", demo_registration(pages, settings), why) == Status::refused);
  CHECK(why.find("another space") != std::string::npos);
  CHECK(registry.add(kMod, "demo", demo_registration(pages, settings, 0), why) == Status::refused);
  CHECK(registry.add(kMod, "demo", demo_registration(pages, "{\"schema\":1}"), why) == Status::refused);
  std::string broken = pages;
  broken.replace(broken.find("\"lantern.wicks\""), 15, "\"lantern.wickz\"");
  CHECK(registry.add(kMod, "demo", demo_registration(broken, settings), why) == Status::refused);
  // A destructive action must carry the words its second press shows (§7.3, D173), whatever a mod's tools checked.
  std::string unconfirmed = pages;
  const std::string confirm = ",\"confirm\":\"The log's lines are removed. The journal is kept.\"";
  REQUIRE(unconfirmed.find(confirm) != std::string::npos);
  unconfirmed.erase(unconfirmed.find(confirm), confirm.size());
  CHECK(registry.add(kMod, "demo", demo_registration(unconfirmed, settings), why) == Status::refused);
  CHECK(why == "a destructive action without its confirm text");
  // Page data written for a newer GraceUI is refused, both minors named (D264): what this one cannot read would be drawn
  // without it, such as a page kept to this PC shown on a device.
  std::string newer = pages;
  const std::string minor = "\"minor\":" + std::to_string(grace::protocol::kProtocolMinor);
  REQUIRE(newer.find(minor) != std::string::npos);
  newer.replace(newer.find(minor), minor.size(), "\"minor\":" + std::to_string(grace::protocol::kProtocolMinor + 1));
  CHECK(registry.add(kMod, "demo", demo_registration(newer, settings), why) == Status::too_new);
  CHECK(why == "page data for protocol 1." + std::to_string(grace::protocol::kProtocolMinor + 1) +
                   "; this GraceUI reads up to 1." + std::to_string(grace::protocol::kProtocolMinor));
  // Newer page data usually holds what this GraceUI cannot decode: still named too new, not refused as broken.
  std::string undecodable = newer;
  const std::string component = "\"component\":\"stat_tiles\"";
  REQUIRE(undecodable.find(component) != std::string::npos);
  undecodable.replace(undecodable.find(component), component.size(), "\"component\":\"a_later_widget\"");
  CHECK(registry.add(kMod, "demo", demo_registration(undecodable, settings), why) == Status::too_new);
  // A space's topics: 128 at the most (D379), each a topic of its own.
  const auto with_topics = [&](std::size_t count) {
    grace::protocol::Json many = grace::protocol::Json::parse(pages);
    for (std::size_t i = many["topics"].size(); i < count; ++i) {
      many["topics"].push_back({{"id", "lantern.more" + std::to_string(i)}, {"shape", "state"}});
    }
    return many.dump();
  };
  {
    spaces::Registry roomy;
    CHECK(roomy.add(kMod, "demo", demo_registration(with_topics(128), settings), why) == Status::ok);
  }
  CHECK(registry.add(kMod, "demo", demo_registration(with_topics(129), settings), why) == Status::refused);
  CHECK(why.find("topics") != std::string::npos);
  // GraceUI's own space's id is not a mod's.
  std::string own = pages;
  own.replace(own.find("\"space\":\"demo\""), 14, "\"space\":\"graceui\"");
  CHECK(registry.add(kMod, "graceui", demo_registration(own, settings), why) == Status::refused);
  CHECK(why.find("GraceUI's own") != std::string::npos);
  // The pages topic is the framework's: a space may not declare its own.
  std::string pages_topic = pages;
  const std::string status_topic = "{\"id\":\"lantern.status\"";
  pages_topic.replace(pages_topic.find(status_topic), status_topic.size(), "{\"id\":\"pages\"");
  CHECK(registry.add(kMod, "demo", demo_registration(pages_topic, settings), why) == Status::refused);
  CHECK(why == "pages is the framework's own topic");
  CHECK(registry.add(kMod, "demo", demo_registration(pages, settings), why) == Status::ok);
  CHECK(registry.add(kMod, "demo", demo_registration(pages, settings), why) == Status::duplicate);
  CHECK(registry.add(kMod + 1, "demo", demo_registration(pages, settings), why) == Status::duplicate);
  CHECK(registry.wants_browser());
  registry.remove_owner(kMod);
  CHECK(registry.count() == 0);
  CHECK_FALSE(registry.wants_browser());
}

TEST_CASE("sub, publish, cmd and answer across the ABI, end to end through the server") {
  Fixture fixture(no_spaces());
  REQUIRE(fixture.started == serve::StartResult::ok);
  spaces::Registry registry;
  registry.attach(fixture.server);
  const std::string pages = demo_pages();
  const std::string settings = demo_settings();
  std::string why;
  REQUIRE(registry.add(kMod, "demo", demo_registration(pages, settings), why) == Status::ok);
  REQUIRE(fixture.wait_files());

  Json welcome;
  auto view = fixture.join(&welcome);
  REQUIRE(view != nullptr);
  CHECK(welcome["spaces"].size() == 1);
  CHECK(welcome["spaces"][0]["id"] == "demo");
  CHECK(welcome["spaces"][0]["version"] == "1.0.0");

  // The view watches a topic: the mod polls a sub frame for it.
  REQUIRE(view->send_json(frame("sub", {{"space", "demo"}, {"id", 1}, {"topic", "lantern.status"}})));
  Polled watched = wait_event(registry);
  REQUIRE(watched.kind == EventKind::watched);
  const Json sub = Json::parse(watched.frame);
  CHECK(sub["t"] == "sub");
  CHECK(sub["topic"] == "lantern.status");

  // The mod publishes its state: the view gets it.
  CHECK(registry.publish(kMod, R"({"v":1,"t":"state","space":"demo","topic":"lantern.status","rev":1,"body":{"tiles":[]}})",
                         why) == Status::ok);
  const auto state = view->next_of("state");
  REQUIRE(state);
  CHECK((*state)["body"] == Json::object({{"tiles", Json::array()}}));
  // Another space's frame, an undeclared topic, the wrong shape, and not a frame at all are refused.
  CHECK(registry.publish(kMod, R"({"v":1,"t":"state","space":"graceui","topic":"settings","rev":1,"body":{}})", why) ==
        Status::refused);
  CHECK(registry.publish(kMod, R"({"v":1,"t":"state","space":"demo","topic":"lantern.smoke","rev":1,"body":{}})", why) ==
        Status::refused);
  CHECK(registry.publish(kMod, R"({"v":1,"t":"state","space":"demo","topic":"lantern.log","rev":1,"body":{}})", why) ==
        Status::refused);
  CHECK(registry.publish(kMod, "lantern", why) == Status::refused);
  // A mod with no space: not yet, whatever it sends, as graceui.h promises (D286).
  CHECK(registry.publish(kMod + 1, R"({"v":1,"t":"state","space":"demo","topic":"lantern.status","rev":1,"body":{}})",
                         why) == Status::not_yet);
  CHECK(registry.publish(kMod + 1, "lantern", why) == Status::not_yet);

  // A command: the mod polls its cmd frame and a reply handle; a buffer too small keeps it for the next poll.
  REQUIRE(view->send_json(frame("cmd", {{"space", "demo"}, {"id", 42}, {"name", "lantern.trim"}, {"args", Json::object()}})));
  Polled small;
  for (int i = 0; i < 200 && small.kind == EventKind::none; ++i) {
    small = poll(registry, 8);
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  CHECK(small.status == Status::full);
  CHECK(small.kind == EventKind::command);
  const Polled command = poll(registry);
  REQUIRE(command.kind == EventKind::command);
  CHECK(command.length == small.length);
  CHECK(command.reply == small.reply);
  const Json cmd = Json::parse(command.frame);
  CHECK(cmd["name"] == "lantern.trim");
  CHECK(cmd["id"] == 42);

  // The answer goes to the view by the reply handle, with its space and id set by GraceUI; once only.
  CHECK(registry.answer(kMod, command.reply, R"({"v":1,"t":"result","space":"x","id":0,"ok":true})", why) == Status::ok);
  const auto result = view->next_of("result");
  REQUIRE(result);
  CHECK((*result)["id"] == 42);
  CHECK((*result)["space"] == "demo");
  CHECK((*result)["ok"] == true);
  CHECK(registry.answer(kMod, command.reply, R"({"v":1,"t":"result","space":"demo","id":42,"ok":true})", why) ==
        Status::refused);
  CHECK(registry.answer(kMod, command.reply + 99, R"({"v":1,"t":"result","space":"demo","id":1,"ok":true})", why) ==
        Status::refused);
  CHECK(registry.pending() == 0);

  // A mod that disconnects takes its space: the view's later sub is an unknown topic.
  registry.remove_owner(kMod);
  REQUIRE(view->send_json(frame("sub", {{"space", "demo"}, {"id", 2}, {"topic", "lantern.log"}})));
  const auto refused = view->next_of("error");
  REQUIRE(refused);
  CHECK((*refused)["code"] == "unknown_topic");
}

TEST_CASE("a refused answer and a refused frame are logged with the reason, each once, never a mod's words (D512)") {
  Fixture fixture(no_spaces());
  REQUIRE(fixture.started == serve::StartResult::ok);
  std::vector<std::string> logged;
  spaces::Registry registry([&](std::string_view line) { logged.emplace_back(line); });
  registry.attach(fixture.server);
  const std::string pages = demo_pages();
  const std::string settings = demo_settings();
  std::string why;
  REQUIRE(registry.add(kMod, "demo", demo_registration(pages, settings), why) == Status::ok);
  REQUIRE(fixture.wait_files());
  auto view = fixture.join();
  REQUIRE(view != nullptr);
  REQUIRE(view->send_json(frame("cmd", {{"space", "demo"}, {"id", 5}, {"name", "lantern.clear_log"},
                                        {"args", Json::object({{"confirm", true}})}})));
  const Polled command = wait_event(registry);
  REQUIRE(command.kind == EventKind::command);
  const auto answer = [&](const char* rest) {
    return registry.answer(kMod, command.reply,
                           std::string(R"({"v":1,"t":"result","space":"demo","id":5,)") + rest + "}", why);
  };
  // An error word that is none of the protocol's, twice; ok: false beside an error; then a right one, which still counts.
  CHECK(answer(R"("error":"not_found","detail":"No lantern of that name.")") == Status::refused);
  CHECK(answer(R"("error":"not_found","detail":"No lantern of that name.")") == Status::refused);
  REQUIRE(logged.size() == 1);
  CHECK(logged[0].rfind("space demo: its answer to a command was refused: its error: ", 0) == 0);
  CHECK(logged[0].find("not_found") == std::string::npos);
  CHECK(logged[0].find("lantern") == std::string::npos);
  CHECK(answer(R"("ok":false,"error":"not_now")") == Status::refused);
  REQUIRE(logged.size() == 2);
  CHECK(logged[1].find("a result is ok: true or names an error, not both") != std::string::npos);
  CHECK(answer(R"("error":"not_now")") == Status::ok);
  // A frame of a topic it does not have; before it has pages at all, a frame is only too early.
  CHECK(registry.publish(kMod, R"({"v":1,"t":"state","space":"demo","topic":"lantern.nothing","rev":1,"body":{}})", why) ==
        Status::refused);
  REQUIRE(logged.size() == 3);
  CHECK(logged[2] == "space demo: a frame it published was refused: not a topic the space declares");
  CHECK(registry.publish(kMod + 1, "{}", why) == Status::not_yet);
  CHECK(logged.size() == 3);
  // No more than 64 such lines a session.
  for (int i = 0; i < 100; ++i) {
    std::string bad = R"({"v":1,"t":"state","space":"demo","topic":"lantern.status","rev":1,"body":{}})";
    bad.insert(bad.size() - 1, ",\"x" + std::to_string(i) + "\":");
    registry.publish(kMod, bad, why);
    registry.answer(kMod + 2 + static_cast<std::uint64_t>(i), 1, "{", why);
  }
  CHECK(logged.size() <= 64);
}

TEST_CASE("a command left unanswered is answered internal after the deadline, with one log line") {
  Fixture fixture(no_spaces());
  REQUIRE(fixture.started == serve::StartResult::ok);
  std::vector<std::string> logged;
  spaces::Registry registry([&](std::string_view line) { logged.emplace_back(line); });
  registry.attach(fixture.server);
  const std::string pages = demo_pages();
  const std::string settings = demo_settings();
  std::string why;
  REQUIRE(registry.add(kMod, "demo", demo_registration(pages, settings), why) == Status::ok);
  REQUIRE(fixture.wait_files());
  auto view = fixture.join();
  REQUIRE(view != nullptr);
  REQUIRE(view->send_json(frame("cmd", {{"space", "demo"}, {"id", 5}, {"name", "lantern.clear_log"},
                                        {"args", Json::object({{"confirm", true}})}})));
  const Polled command = wait_event(registry);
  REQUIRE(command.kind == EventKind::command);
  CHECK(registry.expire(std::chrono::steady_clock::now()) == 0);
  CHECK(registry.expire(std::chrono::steady_clock::now() + spaces::kAnswerDeadline + std::chrono::seconds(1)) == 1);
  const auto result = view->next_of("result");
  REQUIRE(result);
  CHECK((*result)["error"] == "internal");
  REQUIRE(logged.size() == 1);
  CHECK(logged[0].find("demo") != std::string::npos);
  CHECK(registry.answer(kMod, command.reply, R"({"v":1,"t":"result","space":"demo","id":5,"ok":true})", why) ==
        Status::refused);  // past its deadline
}

TEST_CASE("GraceUI's own space: the settings topic and its commands, one store for both views") {
  Fixture fixture(no_spaces());
  REQUIRE(fixture.started == serve::StartResult::ok);
  spaces::OwnSpace own;
  std::string why;
  REQUIRE_MESSAGE(own.load(why), why);
  int disconnects = 0;
  own.attach(fixture.server, "0.2.0", spaces::OwnSpace::Hooks{[&] { ++disconnects; }, {}, {}});
  REQUIRE(fixture.wait_files());
  auto view = fixture.join();
  REQUIRE(view != nullptr);
  // Frames as they come, kept by kind: a command's result and the state it changed may arrive in either order.
  std::vector<Json> results;
  std::vector<Json> states;
  const auto serve_until = [&](std::string_view kind) {
    std::vector<Json>& kept = kind == "result" ? results : states;
    for (int i = 0; i < 300 && kept.empty(); ++i) {
      own.serve();
      if (auto json = view->next_json(std::chrono::milliseconds(10))) {
        ((*json)["t"] == "result" ? results : states).push_back(*json);
      }
    }
    if (kept.empty()) {
      return std::optional<Json>();
    }
    std::optional<Json> first = kept.front();
    kept.erase(kept.begin());
    return first;
  };

  REQUIRE(view->send_json(frame("sub", {{"space", "graceui"}, {"id", 1}, {"topic", "settings"}})));
  auto state = serve_until("state");
  REQUIRE(state);
  CHECK((*state)["body"]["values"]["ui.scale"] == 1.25);
  CHECK((*state)["body"]["changed"].empty());

  // The browser sets a value: answered ok, and the topic goes out again.
  REQUIRE(view->send_json(frame("cmd", {{"space", "graceui"}, {"id", 9}, {"name", "settings.set"},
                                        {"args", {{"key", "ui.scale"}, {"value", 1.1}}}})));
  auto result = serve_until("result");
  REQUIRE(result);
  CHECK((*result)["ok"] == true);
  state = serve_until("state");
  REQUIRE(state);
  CHECK((*state)["body"]["values"]["ui.scale"] == 1.1);
  CHECK(own.revision() == 2);

  // The in-game menu's change reaches the browser through the same store.
  protocol::Cmd from_menu{"graceui", 0, "settings.set", Json::object({{"key", "ui.menu.theme"}, {"value", "clear"}})};
  CHECK(own.apply(from_menu).ok);
  state = serve_until("state");
  REQUIRE(state);
  CHECK((*state)["body"]["values"]["ui.menu.theme"] == "clear");

  // A refusal carries the store's code and words; menu.close has no menu in the browser; disconnect renews.
  REQUIRE(view->send_json(frame("cmd", {{"space", "graceui"}, {"id", 10}, {"name", "settings.set"},
                                        {"args", {{"key", "ui.scale"}, {"value", 9.0}}}})));
  result = serve_until("result");
  REQUIRE(result);
  CHECK((*result)["error"] == "invalid_value");
  CHECK((*result).contains("detail"));
  // dashboard.pair has no code to show in a browser (D66); Forget needs a paired device's id.
  REQUIRE(view->send_json(frame("cmd", {{"space", "graceui"}, {"id", 13}, {"name", "dashboard.pair"},
                                        {"args", Json::object()}})));
  result = serve_until("result");
  REQUIRE(result);
  CHECK((*result)["error"] != nullptr);
  REQUIRE(view->send_json(frame("cmd", {{"space", "graceui"}, {"id", 11}, {"name", "menu.close"},
                                        {"args", Json::object()}})));
  result = serve_until("result");
  REQUIRE(result);
  CHECK((*result)["error"] == "not_now");
  REQUIRE(view->send_json(frame("cmd", {{"space", "graceui"}, {"id", 12}, {"name", "dashboard.disconnect"},
                                        {"args", Json::object({{"confirm", true}})}})));
  result = serve_until("result");
  REQUIRE(result);
  CHECK((*result)["ok"] == true);
  CHECK(disconnects == 1);
}

TEST_CASE("GraceUI's own stream, the Log page's: rows appended, a ring kept, every row to a new watcher (D328)") {
  Fixture fixture(no_spaces());
  REQUIRE(fixture.started == serve::StartResult::ok);
  spaces::OwnSpace own;
  std::string why;
  REQUIRE_MESSAGE(own.load(why), why);
  own.attach(fixture.server, "0.2.0", spaces::OwnSpace::Hooks{});
  REQUIRE(fixture.wait_files());
  // A stream takes rows, never a state; a state topic takes no rows.
  CHECK_FALSE(own.set_state("graceui.log", Json::object()));
  CHECK_FALSE(own.append_rows("graceui.mods", {Json::object({{"line", "x"}})}));
  CHECK(own.state_of("graceui.log") == nullptr);
  const std::uint64_t before = own.states_revision();
  REQUIRE(own.append_rows("graceui.log", {Json{{"time", "19:02:11"}, {"line", "first"}},
                                          Json{{"time", "19:02:12"}, {"line", "second"}}}));
  CHECK(own.states_revision() == before + 1);
  REQUIRE(own.state_of("graceui.log") != nullptr);
  const Json& held = (*own.state_of("graceui.log"))["rows"];
  REQUIRE(held.size() == 2);
  CHECK(held[0]["seq"] == 1);
  CHECK(held[1]["line"] == "second");
  // A view that starts to watch it has every row held, as one batch from the first one's seq.
  auto view = fixture.join();
  REQUIRE(view != nullptr);
  REQUIRE(view->send_json(frame("sub", {{"space", "graceui"}, {"id", 1}, {"topic", "graceui.log"}})));
  const auto rows_frame = [&]() {
    std::optional<Json> got;
    for (int i = 0; i < 300 && !got; ++i) {
      own.serve();
      if (auto json = view->next_json(std::chrono::milliseconds(10)); json && (*json)["t"] == "rows") {
        got = json;
      }
    }
    return got;
  };
  const std::optional<Json> all = rows_frame();
  REQUIRE(all);
  CHECK((*all)["from_seq"] == 1);
  REQUIRE((*all)["rows"].size() == 2);
  CHECK((*all)["rows"][0]["line"] == "first");
  CHECK_FALSE((*all)["rows"][0].contains("seq"));  // the batch's from_seq gives it (protocol 1.1)
  // A row appended later goes to it alone, from its own seq.
  REQUIRE(own.append_rows("graceui.log", {Json{{"time", "19:03:00"}, {"line", "third"}}}));
  const std::optional<Json> later = rows_frame();
  REQUIRE(later);
  CHECK((*later)["from_seq"] == 3);
  REQUIRE((*later)["rows"].size() == 1);
  CHECK((*later)["rows"][0]["line"] == "third");
  // The ring the page data declares (500) keeps the newest.
  std::vector<Json> many;
  for (int i = 0; i < 600; ++i) {
    many.push_back(Json{{"time", "19:04:00"}, {"line", "line " + std::to_string(i)}});
  }
  REQUIRE(own.append_rows("graceui.log", std::move(many)));
  const Json& kept = (*own.state_of("graceui.log"))["rows"];
  CHECK(kept.size() == 500);
  CHECK(kept.back()["line"] == "line 599");
  CHECK(kept.back()["seq"] == 603);
  // What the ring holds goes out in batches of at most 100 (the port refuses a larger one), each from the seq after the
  // last: to the view watching (a gap from 4 to 104, past the rows the ring dropped, which starts its stream over) and
  // to a view that starts to watch again.
  const auto batches = [&]() {
    std::vector<std::pair<std::uint64_t, std::size_t>> got;  // each batch's from_seq and size
    std::size_t total = 0;
    for (int i = 0; i < 600 && total < 500; ++i) {
      own.serve();
      if (auto json = view->next_json(std::chrono::milliseconds(10)); json && (*json)["t"] == "rows") {
        got.emplace_back((*json)["from_seq"].get<std::uint64_t>(), (*json)["rows"].size());
        total += (*json)["rows"].size();
      }
    }
    return got;
  };
  const std::vector<std::pair<std::uint64_t, std::size_t>> five = {{104, 100}, {204, 100}, {304, 100}, {404, 100},
                                                                    {504, 100}};
  CHECK(batches() == five);
  REQUIRE(view->send_json(frame("unsub", {{"space", "graceui"}, {"id", 1}, {"topic", "graceui.log"}})));
  for (int i = 0; i < 20; ++i) {
    own.serve();
    view->next_json(std::chrono::milliseconds(5));
  }
  REQUIRE(view->send_json(frame("sub", {{"space", "graceui"}, {"id", 2}, {"topic", "graceui.log"}})));
  CHECK(batches() == five);
}

TEST_CASE("GraceUI's other topics and commands (D181): bodies the host sets, published to a watching view") {
  Fixture fixture(no_spaces());
  REQUIRE(fixture.started == serve::StartResult::ok);
  spaces::OwnSpace own;
  std::string why;
  REQUIRE_MESSAGE(own.load(why), why);
  std::vector<protocol::Cmd> taken;
  spaces::OwnSpace::Hooks hooks;
  hooks.command = [&](const protocol::Cmd& command) {
    taken.push_back(command);
    pages::Outcome outcome;
    outcome.ok = command.args.value("on", true);
    if (!outcome.ok) {
      outcome.error = protocol::ErrorCode::not_now;
      outcome.detail = "Not now.";
    }
    return outcome;
  };
  own.attach(fixture.server, "0.2.0", hooks);
  REQUIRE(fixture.wait_files());
  // Before the host sets it, a topic has no body; an undeclared topic is never taken.
  CHECK(own.state_of("graceui.mods") == nullptr);
  CHECK_FALSE(own.set_state("graceui.nothing", Json::object()));
  const Json mods = {{"columns", Json::array()}, {"rows", Json::array({{{"id", "demo"}}})}};
  REQUIRE(own.set_state("graceui.mods", mods));
  REQUIRE(own.state_of("graceui.mods") != nullptr);
  CHECK(*own.state_of("graceui.mods") == mods);
  CHECK(own.states_revision() == 1);

  auto view = fixture.join();
  REQUIRE(view != nullptr);
  REQUIRE(view->send_json(frame("sub", {{"space", "graceui"}, {"id", 1}, {"topic", "graceui.mods"}})));
  std::optional<Json> state;
  for (int i = 0; i < 300 && !state; ++i) {
    own.serve();
    if (auto json = view->next_json(std::chrono::milliseconds(10)); json && (*json)["t"] == "state") {
      state = json;
    }
  }
  REQUIRE(state);
  CHECK((*state)["topic"] == "graceui.mods");
  CHECK((*state)["body"] == mods);
  // A newer body reaches the watching view.
  const Json quieter = {{"columns", Json::array()}, {"rows", Json::array()}};
  REQUIRE(own.set_state("graceui.mods", quieter));
  std::optional<Json> newer;
  for (int i = 0; i < 300 && !newer; ++i) {
    own.serve();
    if (auto json = view->next_json(std::chrono::milliseconds(10)); json && (*json)["t"] == "state") {
      newer = json;
    }
  }
  REQUIRE(newer);
  CHECK((*newer)["body"] == quieter);

  // A declared command of the host's, from the browser and from the menu, reaches the hook; its refusal carries its words.
  REQUIRE(view->send_json(frame("cmd", {{"space", "graceui"}, {"id", 5}, {"name", "mods.notices"},
                                        {"args", {{"id", "demo"}, {"on", false}}}})));
  std::optional<Json> result;
  for (int i = 0; i < 300 && !result; ++i) {
    own.serve();
    if (auto json = view->next_json(std::chrono::milliseconds(10)); json && (*json)["t"] == "result") {
      result = json;
    }
  }
  REQUIRE(result);
  CHECK((*result)["error"] == "not_now");
  CHECK((*result)["detail"] == "Not now.");
  CHECK(own.apply(protocol::Cmd{"graceui", 0, "mods.notices", Json::object({{"id", "demo"}, {"on", true}})}).ok);
  REQUIRE(taken.size() == 2);
  CHECK(taken[0].args["id"] == "demo");
  // dashboard.disconnect and menu.close never reach the command hook; an undeclared command is refused.
  CHECK_FALSE(own.apply(protocol::Cmd{"graceui", 0, "menu.close", Json::object()}).ok);
  CHECK_FALSE(own.apply(protocol::Cmd{"graceui", 0, "mods.everything", Json::object()}).ok);
  CHECK(taken.size() == 2);
}

TEST_CASE("the menu's side, with no server: the space listed, a watch, its state, a command and its result (D171)") {
  spaces::Registry registry;
  int wakes = 0;
  registry.set_game_wake([&] { ++wakes; });
  const std::string pages = demo_pages();
  const std::string settings = demo_settings();
  std::string why;
  REQUIRE(registry.add(kMod, "demo", demo_registration(pages, settings, spaces::kViewGame), why) == Status::ok);
  const auto listed = registry.game_spaces();
  REQUIRE(listed.size() == 1);
  CHECK(listed[0].id == "demo");
  CHECK(listed[0].name == "Demo space");
  CHECK(listed[0].pages->pages.size() == 14);  // its setup flow (D278), the isle (D300) and the year (D361)
  CHECK(listed[0].settings->settings.size() == 26);  // the isle's walk (D307) and glow (D314), the oil's grade (D444)

  registry.game_watch("demo", "settings", true);
  registry.game_watch("demo", "settings", true);  // twice: still one watch, one event
  Polled watched = poll(registry);
  REQUIRE(watched.kind == EventKind::watched);
  CHECK(Json::parse(watched.frame)["topic"] == "settings");
  CHECK(poll(registry).kind == EventKind::none);

  CHECK(registry.publish(kMod, R"({"v":1,"t":"state","space":"demo","topic":"settings","rev":4,"body":{"values":{"lantern.wicks":5}}})",
                         why) == Status::ok);
  Json body;
  std::uint64_t rev = 0;
  REQUIRE(registry.game_state("demo", "settings", 0, body, rev));
  CHECK(rev == 4);
  CHECK(body["values"]["lantern.wicks"] == 5);
  CHECK_FALSE(registry.game_state("demo", "settings", 4, body, rev));  // nothing newer
  CHECK(wakes >= 1);
  // The settings topic is held to the registration: a secret's value never leaves (only whether it is set), and a
  // description other than the registered one is refused (invariants 5 and 12, as framework guards).
  CHECK(registry.publish(kMod, R"({"v":1,"t":"state","space":"demo","topic":"settings","rev":5,"body":{"values":{"lantern.oil_token":"Zq7-wick-tallow-99","lantern.keeper":"Ivo"}}})",
                         why) == Status::ok);
  REQUIRE(registry.game_state("demo", "settings", 4, body, rev));
  CHECK(body["values"]["lantern.oil_token"] == "set");
  CHECK(body["values"]["lantern.keeper"] == "Ivo");
  CHECK(body.dump().find("Zq7") == std::string::npos);
  CHECK(registry.publish(kMod, R"({"v":1,"t":"state","space":"demo","topic":"settings","rev":6,"body":{"description":[],"values":{}}})",
                         why) == Status::refused);
  CHECK(why == "its settings description is not the one it registered");

  std::uint64_t ticket = 0;
  REQUIRE(registry.game_command("demo", protocol::Cmd{"demo", 3, "settings.set",
                                                      Json::object({{"key", "lantern.wicks"}, {"value", 6}})},
                                ticket));
  CHECK_FALSE(registry.game_command("elsewhere", protocol::Cmd{}, ticket));
  const Polled command = poll(registry);
  REQUIRE(command.kind == EventKind::command);
  CHECK(Json::parse(command.frame)["name"] == "settings.set");
  CHECK(Json::parse(command.frame)["view"] == "game");  // the in-game menu's (§7.3, D224)
  CHECK(registry.answer(kMod, command.reply,
                        R"({"v":1,"t":"result","space":"demo","id":0,"error":"invalid_value","detail":"No."})",
                        why) == Status::ok);
  const auto results = registry.take_game_results();
  REQUIRE(results.size() == 1);
  CHECK(results[0].ticket == command.reply);
  CHECK(results[0].result.id == 3);
  CHECK(results[0].result.error == protocol::ErrorCode::invalid_value);
  CHECK(registry.take_game_results().empty());

  registry.game_watch("demo", "settings", false);
  CHECK(poll(registry).kind == EventKind::unwatched);
  CHECK_FALSE(registry.game_state("demo", "settings", 0, body, rev));  // forgotten with the watch
}

TEST_CASE("a stream on the menu's side: its newest rows kept as {rows}, each with its seq; resent rows once; a clear (D257)") {
  spaces::Registry registry;
  const std::string pages = demo_pages();
  const std::string settings = demo_settings();
  std::string why;
  REQUIRE(registry.add(kMod, "demo", demo_registration(pages, settings, spaces::kViewGame), why) == Status::ok);
  registry.game_watch("demo", "lantern.log", true);
  REQUIRE(poll(registry).kind == EventKind::watched);
  CHECK(registry.publish(kMod, R"({"v":1,"t":"rows","space":"demo","topic":"lantern.log","from_seq":1,"rows":[{"time":"19:02","line":"Lit."},{"time":"19:16","line":"Trimmed."}],"dropped":0})",
                         why) == Status::ok);
  Json body;
  std::uint64_t rev = 0;
  REQUIRE(registry.game_state("demo", "lantern.log", 0, body, rev));
  REQUIRE(body["rows"].size() == 2);
  CHECK(body["rows"][0]["seq"] == 1);
  CHECK(body["rows"][1]["line"] == "Trimmed.");
  const std::uint64_t first = rev;
  // Sent again from the oldest for a new watcher, then a new row: each row once.
  CHECK(registry.publish(kMod, R"({"v":1,"t":"rows","space":"demo","topic":"lantern.log","from_seq":1,"rows":[{"time":"19:02","line":"Lit."},{"time":"19:16","line":"Trimmed."},{"time":"19:40","line":"Guttered."}],"dropped":0})",
                         why) == Status::ok);
  REQUIRE(registry.game_state("demo", "lantern.log", first, body, rev));
  REQUIRE(body["rows"].size() == 3);
  CHECK(body["rows"][2]["seq"] == 3);
  // At most kGameStreamRows, the newest: three batches of a hundred (a batch's most).
  for (int b = 0; b < 3; ++b) {
    Json many = Json::array();
    for (int i = 0; i < 100; ++i) {
      many.push_back(Json::object({{"time", "20:00"}, {"line", "Row " + std::to_string(b * 100 + i)}}));
    }
    const std::string batch = Json::object({{"v", 1}, {"t", "rows"}, {"space", "demo"}, {"topic", "lantern.log"},
                                            {"from_seq", 4 + b * 100}, {"rows", many}, {"dropped", 0}}).dump();
    CHECK(registry.publish(kMod, batch, why) == Status::ok);
  }
  REQUIRE(registry.game_state("demo", "lantern.log", rev, body, rev));
  CHECK(body["rows"].size() == spaces::kGameStreamRows);
  CHECK(body["rows"].back()["line"] == "Row 299");
  // An empty batch past a gap clears it (protocol 1.1), as a browser's.
  CHECK(registry.publish(kMod, R"({"v":1,"t":"rows","space":"demo","topic":"lantern.log","from_seq":900,"rows":[],"dropped":0})",
                         why) == Status::ok);
  REQUIRE(registry.game_state("demo", "lantern.log", rev, body, rev));
  CHECK(body["rows"].empty());
  registry.game_watch("demo", "lantern.log", false);
  CHECK_FALSE(registry.game_state("demo", "lantern.log", 0, body, rev));  // forgotten with the watch
}

TEST_CASE("a family's member through the registry: watched by the menu, published, kept; the family itself refused (D215)") {
  spaces::Registry registry;
  const std::string pages = demo_pages();
  const std::string settings = demo_settings();
  std::string why;
  REQUIRE(registry.add(kMod, "demo", demo_registration(pages, settings, spaces::kViewGame), why) == Status::ok);
  registry.game_watch("demo", "lantern.lamp/fish-steps", true);
  const Polled watched = poll(registry);
  REQUIRE(watched.kind == EventKind::watched);
  CHECK(Json::parse(watched.frame)["topic"] == "lantern.lamp/fish-steps");
  CHECK(registry.publish(kMod, R"({"v":1,"t":"state","space":"demo","topic":"lantern.lamp/fish-steps","rev":2,"body":{"sentence":"Low."}})",
                         why) == Status::ok);
  Json body;
  std::uint64_t rev = 0;
  REQUIRE(registry.game_state("demo", "lantern.lamp/fish-steps", 0, body, rev));
  CHECK(body["sentence"] == "Low.");
  // A member nobody watches: taken, and dropped; the family itself, a stream's member and a key with '/': refused.
  CHECK(registry.publish(kMod, R"({"v":1,"t":"state","space":"demo","topic":"lantern.lamp/old-crane","rev":1,"body":{}})",
                         why) == Status::ok);
  CHECK_FALSE(registry.game_state("demo", "lantern.lamp/old-crane", 0, body, rev));
  CHECK(registry.publish(kMod, R"({"v":1,"t":"state","space":"demo","topic":"lantern.lamp","rev":1,"body":{}})",
                         why) == Status::refused);
  CHECK(why == "a family: its members are published, each as <family>/<key>");
  CHECK(registry.publish(kMod, R"({"v":1,"t":"state","space":"demo","topic":"lantern.log/one","rev":1,"body":{}})",
                         why) == Status::refused);
  CHECK(registry.publish(kMod, R"({"v":1,"t":"state","space":"demo","topic":"lantern.lamp/a/b","rev":1,"body":{}})",
                         why) == Status::refused);
  registry.game_watch("demo", "lantern.lamp/fish-steps", false);
  CHECK(poll(registry).kind == EventKind::unwatched);
  CHECK_FALSE(registry.game_state("demo", "lantern.lamp/fish-steps", 0, body, rev));
}

TEST_CASE("a slow command waits 90 s for its answer, any other 10 s (D216)") {
  spaces::Registry registry;
  const std::string pages = demo_pages();
  const std::string settings = demo_settings();
  std::string why;
  REQUIRE(registry.add(kMod, "demo", demo_registration(pages, settings, spaces::kViewGame), why) == Status::ok);
  std::uint64_t slow = 0;
  std::uint64_t quick = 0;
  REQUIRE(registry.game_command("demo", protocol::Cmd{"demo", 1, "oil.order", Json::object()}, slow));
  REQUIRE(registry.game_command("demo", protocol::Cmd{"demo", 2, "lantern.trim", Json::object()}, quick));
  const auto now = std::chrono::steady_clock::now();
  CHECK(registry.expire(now + std::chrono::seconds(11)) == 1);  // the trim alone
  auto results = registry.take_game_results();
  REQUIRE(results.size() == 1);
  CHECK(results[0].ticket == quick);
  CHECK(registry.expire(now + std::chrono::seconds(60)) == 0);
  CHECK(registry.expire(now + std::chrono::seconds(91)) == 1);
  results = registry.take_game_results();
  REQUIRE(results.size() == 1);
  CHECK(results[0].ticket == slow);
  CHECK(results[0].result.error == protocol::ErrorCode::internal);
}

TEST_CASE("the menu's watch and the browser's merge: one WATCHED, one UNWATCHED, whichever comes first") {
  Fixture fixture(no_spaces());
  REQUIRE(fixture.started == serve::StartResult::ok);
  spaces::Registry registry;
  registry.attach(fixture.server);
  const std::string pages = demo_pages();
  const std::string settings = demo_settings();
  std::string why;
  REQUIRE(registry.add(kMod, "demo", demo_registration(pages, settings, spaces::kViewGame | spaces::kViewBrowser),
                       why) == Status::ok);
  REQUIRE(fixture.wait_files());
  auto view = fixture.join();
  REQUIRE(view != nullptr);
  REQUIRE(view->send_json(frame("sub", {{"space", "demo"}, {"id", 1}, {"topic", "lantern.status"}})));
  REQUIRE(wait_event(registry).kind == EventKind::watched);
  // Published while only the browser watches: the menu, watching it later, has it at once (D184), for the mod
  // publishes again only on a change.
  CHECK(registry.publish(kMod, R"({"v":1,"t":"state","space":"demo","topic":"lantern.status","rev":1,"body":{"tiles":[]}})",
                         why) == Status::ok);
  REQUIRE(view->next_of("state"));
  registry.game_watch("demo", "lantern.status", true);  // the mod builds it already
  CHECK(poll(registry).kind == EventKind::none);
  Json first;
  std::uint64_t first_rev = 0;
  CHECK(registry.game_state("demo", "lantern.status", 0, first, first_rev));
  CHECK(first_rev == 1);
  // A state goes to both: the browser's view, and the menu's copy.
  CHECK(registry.publish(kMod, R"({"v":1,"t":"state","space":"demo","topic":"lantern.status","rev":2,"body":{"tiles":[]}})",
                         why) == Status::ok);
  REQUIRE(view->next_of("state"));
  Json body;
  std::uint64_t rev = 0;
  CHECK(registry.game_state("demo", "lantern.status", 0, body, rev));
  REQUIRE(view->send_json(frame("unsub", {{"space", "demo"}, {"id", 2}, {"topic", "lantern.status"}})));
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  CHECK(poll(registry).kind == EventKind::none);  // the menu still watches it
  registry.game_watch("demo", "lantern.status", false);
  CHECK(poll(registry).kind == EventKind::unwatched);
}

TEST_CASE("a registry gone before its server: a view's watch ending then touches nothing of it") {
  Fixture fixture(no_spaces());
  REQUIRE(fixture.started == serve::StartResult::ok);
  decltype(fixture.join()) view;
  {
    spaces::Registry registry;
    registry.attach(fixture.server);
    const std::string pages = demo_pages();
    const std::string settings = demo_settings();
    std::string why;
    REQUIRE(registry.add(kMod, "demo", demo_registration(pages, settings, spaces::kViewBrowser), why) == Status::ok);
    REQUIRE(fixture.wait_files());
    view = fixture.join();
    REQUIRE(view != nullptr);
    REQUIRE(view->send_json(frame("sub", {{"space", "demo"}, {"id", 1}, {"topic", "lantern.status"}})));
    REQUIRE(wait_event(registry).kind == EventKind::watched);
  }
  view.reset();  // the server's thread sees it go, and wakes the mod whose registry has gone
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
}

TEST_CASE("a browser that opens what the menu has open is given what the menu holds: the mod publishes only on a "
          "change (D392)") {
  Fixture fixture(no_spaces());
  REQUIRE(fixture.started == serve::StartResult::ok);
  spaces::Registry registry;
  registry.attach(fixture.server);
  const std::string pages = demo_pages();
  const std::string settings = demo_settings();
  std::string why;
  REQUIRE(registry.add(kMod, "demo", demo_registration(pages, settings, spaces::kViewGame | spaces::kViewBrowser),
                       why) == Status::ok);
  REQUIRE(fixture.wait_files());
  // The menu opens the page first: the mod builds its topics and publishes each once.
  for (const char* topic : {"lantern.status", "lantern.journal", "settings"}) {
    registry.game_watch("demo", topic, true);
    REQUIRE(poll(registry).kind == EventKind::watched);
  }
  const auto publish = [&](const std::string& frame_text) { return registry.publish(kMod, frame_text, why); };
  REQUIRE(publish(R"({"v":1,"t":"state","space":"demo","topic":"lantern.status","rev":3,)"
                  R"("body":{"sentence":"Low on oil."}})") == Status::ok);
  REQUIRE(publish(R"({"v":1,"t":"state","space":"demo","topic":"settings","rev":1,)"
                  R"("body":{"values":{"lantern.enabled":false}}})") == Status::ok);
  const auto rows = [&](std::uint64_t from, int count) {
    Json batch = Json::array();
    for (int i = 0; i < count; ++i) {
      batch.push_back(Json{{"line", "line " + std::to_string(from + static_cast<std::uint64_t>(i))}});
    }
    return Json{{"v", 1}, {"t", "rows"}, {"space", "demo"}, {"topic", "lantern.journal"}, {"from_seq", from},
                {"rows", batch}, {"dropped", 0}}
        .dump();
  };
  REQUIRE(publish(rows(1, 100)) == Status::ok);
  REQUIRE(publish(rows(101, 50)) == Status::ok);
  // A browser opens the same page: it has all three at once, and the mod is asked for nothing.
  auto view = fixture.join();
  REQUIRE(view != nullptr);
  REQUIRE(view->send_json(frame("sub", {{"space", "demo"}, {"id", 1}, {"topic", "lantern.status"}})));
  REQUIRE(view->send_json(frame("sub", {{"space", "demo"}, {"id", 2}, {"topic", "settings"}})));
  REQUIRE(view->send_json(frame("sub", {{"space", "demo"}, {"id", 3}, {"topic", "lantern.journal"}})));
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  // A row that comes before the mod's next poll starts no stream of its own in the browser, without the older ones.
  REQUIRE(publish(rows(151, 1)) == Status::ok);
  std::map<std::string, Json> states;
  std::vector<std::uint64_t> seqs;
  const auto take = [&](int most) {
    for (int i = 0; i < most; ++i) {
      CHECK(poll(registry).kind == EventKind::none);
      const auto got = view->next_json(std::chrono::milliseconds(10));
      if (!got) {
        continue;
      }
      if ((*got)["t"] == "state") {
        states[(*got)["topic"].get<std::string>()] = (*got)["body"];
      } else if ((*got)["t"] == "rows") {
        for (std::size_t r = 0; r < (*got)["rows"].size(); ++r) {
          seqs.push_back((*got)["from_seq"].get<std::uint64_t>() + r);
          CHECK((*got)["rows"][r]["line"] == "line " + std::to_string(seqs.back()));
          CHECK_FALSE((*got)["rows"][r].contains("seq"));  // the batch's from_seq gives it (protocol 1.1)
        }
      }
    }
  };
  take(100);
  REQUIRE(states.count("lantern.status") == 1);
  CHECK(states["lantern.status"]["sentence"] == "Low on oil.");
  REQUIRE(states.count("settings") == 1);
  CHECK(states["settings"]["values"]["lantern.enabled"] == false);
  std::vector<std::uint64_t> all(151);
  std::iota(all.begin(), all.end(), std::uint64_t{1});
  CHECK(seqs == all);
  // From then on the mod's own go to both, once each.
  REQUIRE(publish(rows(152, 2)) == Status::ok);
  take(30);
  all.push_back(152);
  all.push_back(153);
  CHECK(seqs == all);
  // The menu closes: the browser still watches, so the mod goes on building; the browser goes: it is told to stop.
  registry.game_watch("demo", "lantern.status", false);
  CHECK(poll(registry).kind == EventKind::none);
  REQUIRE(view->send_json(frame("unsub", {{"space", "demo"}, {"id", 4}, {"topic", "lantern.status"}})));
  CHECK(wait_event(registry).kind == EventKind::unwatched);
}

TEST_CASE("the menu's command left unanswered: internal after the deadline, in the menu's results") {
  spaces::Registry registry;
  const std::string pages = demo_pages();
  const std::string settings = demo_settings();
  std::string why;
  REQUIRE(registry.add(kMod, "demo", demo_registration(pages, settings, spaces::kViewGame), why) == Status::ok);
  std::uint64_t ticket = 0;
  REQUIRE(registry.game_command("demo", protocol::Cmd{"demo", 9, "lantern.trim", Json::object()}, ticket));
  REQUIRE(poll(registry).kind == EventKind::command);
  CHECK(registry.expire(std::chrono::steady_clock::now() + spaces::kAnswerDeadline + std::chrono::seconds(1)) == 1);
  const auto results = registry.take_game_results();
  REQUIRE(results.size() == 1);
  CHECK(results[0].ticket == ticket);
  CHECK(results[0].result.error == protocol::ErrorCode::internal);
}

TEST_CASE("the menu's command is held to the server's rules: declared, and a destructive one confirmed (D173)") {
  spaces::Registry registry;
  const std::string pages = demo_pages();
  const std::string settings = demo_settings();
  std::string why;
  REQUIRE(registry.add(kMod, "demo", demo_registration(pages, settings, spaces::kViewGame), why) == Status::ok);
  std::uint64_t unknown = 0;
  std::uint64_t unconfirmed = 0;
  std::uint64_t confirmed = 0;
  REQUIRE(registry.game_command("demo", protocol::Cmd{"demo", 1, "lantern.smoke", Json::object()}, unknown));
  REQUIRE(registry.game_command("demo", protocol::Cmd{"demo", 2, "lantern.clear_log", Json::object()}, unconfirmed));
  REQUIRE(registry.game_command("demo", protocol::Cmd{"demo", 3, "lantern.clear_log",
                                                      Json::object({{"confirm", true}})}, confirmed));
  const Polled command = poll(registry);  // the confirmed one alone reaches the mod
  REQUIRE(command.kind == EventKind::command);
  CHECK(command.reply == confirmed);
  CHECK(poll(registry).kind == EventKind::none);
  const auto results = registry.take_game_results();
  REQUIRE(results.size() == 2);
  CHECK(results[0].ticket == unknown);
  CHECK(results[0].result.error == protocol::ErrorCode::unknown_command);
  CHECK(results[1].ticket == unconfirmed);
  CHECK(results[1].result.error == protocol::ErrorCode::confirm_required);
}

TEST_CASE("G34's parts are checked at registration: row actions, a row secret, a form, choices from a topic") {
  const Json demo = Json::parse(demo_pages());
  const Json described = Json::parse(demo_settings());
  // The demo space's Keepers page uses all four: its first section's table, its second's form.
  const auto keepers = [](Json& pages) -> Json& {
    for (Json& page : pages["pages"]) {
      if (page["id"] == "demo.keepers") {
        return page["sections"];
      }
    }
    FAIL("no demo.keepers");
    return pages;
  };
  const auto refused = [&](Json pages, Json settings, const std::string& words) {
    spaces::Registry registry;
    std::string why;
    CHECK(registry.add(kMod, "demo", demo_registration(pages.dump(), settings.dump()), why) == Status::refused);
    CHECK_MESSAGE(why.find(words) != std::string::npos, why);
  };
  {
    spaces::Registry registry;
    std::string why;
    CHECK(registry.add(kMod, "demo", demo_registration(demo.dump(), described.dump()), why) == Status::ok);
  }
  Json pages = demo;
  keepers(pages)[0]["blocks"][0]["row_actions"][0].erase("confirm");
  refused(pages, described, "a destructive row action without its confirm text");
  pages = demo;
  keepers(pages)[0]["blocks"][0]["row_actions"][0]["command"] = "keepers.sack";
  refused(pages, described, "a command the space does not declare");
  pages = demo;
  keepers(pages)[0]["blocks"][0]["row_secret"]["command"] = "keepers.whisper";
  refused(pages, described, "a row secret's command is not one the space declares");
  pages = demo;
  keepers(pages)[0]["blocks"][0]["component"] = "stat_tiles";
  refused(pages, described, "row actions and a row secret go on a table");
  pages = demo;
  keepers(pages)[1]["blocks"][0]["fields"][0]["max"] = 201;
  refused(pages, described, "a max outside 1 to 200");
  pages = demo;
  keepers(pages)[1]["blocks"][0].erase("submit");
  refused(pages, described, "a form block has a declared command, one to four fields and a submit label");
  pages = demo;
  keepers(pages)[2]["blocks"][0]["command"] = "keepers.hire";
  refused(pages, described, "a form block, and only a form block");
  // A file command is sent only by an upload block (D229).
  pages = demo;
  keepers(pages)[1]["blocks"][0]["command"] = "keepers.import";
  refused(pages, described, "keepers.import is a file command, which only an upload block sends");
  pages = demo;
  keepers(pages)[0]["blocks"][0]["row_actions"][0]["command"] = "keepers.import";
  refused(pages, described, "keepers.import is a file command, which only an upload block sends");
  // A download command is an action's alone, sensitive, and takes no file itself (D464).
  pages = demo;
  keepers(pages)[1]["blocks"][0]["command"] = "keepers.roster";
  refused(pages, described, "keepers.roster is a download command, which only a page's, a section's or a row's action");
  pages = demo;
  keepers(pages)[0]["blocks"][0]["row_actions"][0]["command"] = "keepers.roster";
  keepers(pages)[0]["blocks"][0]["row_actions"][0]["capture"] = "key";
  refused(pages, described, "keepers.roster is a download command, which only a page's, a section's or a row's action");
  for (const char* wrong : {"keepers.import", "keepers.hire", "settings.set", "no.such"}) {
    CAPTURE(wrong);
    pages = demo;
    pages["download_commands"] = Json::array({wrong});  // a file command, one not sensitive, a setting's, none
    refused(pages, described, "is a declared command of the space's own, marked sensitive, and takes no file itself");
  }
  Json settings = described;
  for (Json& s : settings["settings"]) {
    if (s["key"] == "lantern.oil_kind") {
      s["choices_from"] = "lantern.log";  // a stream
    }
  }
  refused(demo, settings, "choices_from is on a text setting, naming a state topic");
}

TEST_CASE("a destructive row action is held to its confirmation from the menu too (D192)") {
  spaces::Registry registry;
  std::string why;
  REQUIRE(registry.add(kMod, "demo", demo_registration(demo_pages(), demo_settings(), spaces::kViewGame), why) ==
          Status::ok);
  std::uint64_t unconfirmed = 0;
  std::uint64_t confirmed = 0;
  REQUIRE(registry.game_command("demo", protocol::Cmd{"demo", 1, "keepers.dismiss", Json::object({{"id", "k1"}})},
                                unconfirmed));
  REQUIRE(registry.game_command("demo", protocol::Cmd{"demo", 2, "keepers.dismiss",
                                                      Json::object({{"id", "k1"}, {"confirm", true}})}, confirmed));
  const Polled command = poll(registry);
  REQUIRE(command.kind == EventKind::command);
  CHECK(command.reply == confirmed);
  const auto results = registry.take_game_results();
  REQUIRE(results.size() == 1);
  CHECK(results[0].result.error == protocol::ErrorCode::confirm_required);
}

TEST_CASE("a row secret's command reaches its space; its result comes back with no body (D194, invariant 5)") {
  Fixture fixture(no_spaces());
  REQUIRE(fixture.started == serve::StartResult::ok);
  spaces::Registry registry;
  registry.attach(fixture.server);
  std::string why;
  REQUIRE(registry.add(kMod, "demo", demo_registration(demo_pages(), demo_settings()), why) == Status::ok);
  REQUIRE(fixture.wait_files());
  auto view = fixture.join(nullptr);
  REQUIRE(view != nullptr);
  REQUIRE(view->send_json(frame("cmd", {{"space", "demo"}, {"id", 5}, {"name", "keepers.ward"},
                                        {"args", {{"id", "k2"}, {"value", "invented-word"}}}})));
  const Polled command = wait_event(registry);
  REQUIRE(command.kind == EventKind::command);
  CHECK(Json::parse(command.frame)["args"]["value"] == "invented-word");  // the space alone sees it
  CHECK(registry.answer(kMod, command.reply,
                        R"({"v":1,"t":"result","space":"demo","id":5,"ok":true,"body":{"echo":"invented-word"}})",
                        why) == Status::ok);
  const auto result = view->next_of("result");
  REQUIRE(result);
  CHECK((*result)["ok"] == true);
  CHECK_FALSE(result->contains("body"));
  // Another command's body is passed as before. A view that names itself the game is not believed (§7.3, D224).
  REQUIRE(view->send_json(frame("cmd", {{"space", "demo"}, {"id", 6}, {"name", "lantern.trim"}, {"args", Json::object()},
                                        {"view", "game"}})));
  const Polled trim = wait_event(registry);
  REQUIRE(trim.kind == EventKind::command);
  CHECK(Json::parse(trim.frame)["view"] == "browser");
  CHECK(registry.answer(kMod, trim.reply, R"({"v":1,"t":"result","space":"demo","id":6,"ok":true,"body":{"trimmed":1}})",
                        why) == Status::ok);
  const auto kept = view->next_of("result");
  REQUIRE(kept);
  CHECK((*kept)["body"]["trimmed"] == 1);
}

TEST_CASE("a section's own actions and status are checked at registration; a destructive one needs its confirm (D202)") {
  const Json demo = Json::parse(demo_pages());
  const std::string settings = demo_settings();
  const auto keepers = [](Json& pages) -> Json& {
    for (Json& page : pages["pages"]) {
      if (page["id"] == "demo.keepers") {
        return page["sections"];
      }
    }
    FAIL("no demo.keepers");
    return pages;
  };
  const auto refused = [&](const Json& pages, const std::string& words) {
    spaces::Registry registry;
    std::string why;
    CHECK(registry.add(kMod, "demo", demo_registration(pages.dump(), settings), why) == Status::refused);
    CHECK_MESSAGE(why.find(words) != std::string::npos, why);
  };
  Json pages = demo;
  keepers(pages)[0]["actions"][0].erase("confirm");
  refused(pages, "a destructive section action without its confirm text");
  pages = demo;
  keepers(pages)[2]["actions"][0]["command"] = "oil.steal";
  refused(pages, "a command the space does not declare");
  pages = demo;
  keepers(pages)[2]["status"]["topic"] = "lantern.log";
  refused(pages, "status names no state topic of the space's own");
  // From the menu, a destructive section action is held to its confirmation as the server holds a view's.
  spaces::Registry registry;
  std::string why;
  REQUIRE(registry.add(kMod, "demo", demo_registration(demo_pages(), settings, spaces::kViewGame), why) == Status::ok);
  std::uint64_t ticket = 0;
  REQUIRE(registry.game_command("demo", protocol::Cmd{"demo", 1, "keepers.dismiss_all", Json::object()}, ticket));
  const auto results = registry.take_game_results();
  REQUIRE(results.size() == 1);
  CHECK(results[0].result.error == protocol::ErrorCode::confirm_required);
}

namespace {
std::atomic<int> g_owner_wakes{0};
std::atomic<std::uint64_t> g_woken_owner{0};
void owner_woken(std::uint64_t owner) noexcept {
  g_owner_wakes.fetch_add(1);
  g_woken_owner.store(owner);
}
}  // namespace

TEST_CASE("the menu's watch, unwatch and command wake the space's owner, for its mod's wait handle (D212)") {
  spaces::Registry registry;
  registry.set_owner_wake(&owner_woken);
  g_owner_wakes.store(0);
  const std::string pages = demo_pages();
  const std::string settings = demo_settings();
  std::string why;
  REQUIRE(registry.add(kMod, "demo", demo_registration(pages, settings, spaces::kViewGame), why) == Status::ok);
  registry.game_watch("demo", "settings", true);
  CHECK(g_owner_wakes.load() == 1);
  CHECK(g_woken_owner.load() == kMod);
  registry.game_watch("demo", "settings", true);  // already watched: no event, no wake
  CHECK(g_owner_wakes.load() == 1);
  std::uint64_t ticket = 0;
  REQUIRE(registry.game_command("demo", protocol::Cmd{"demo", 3, "settings.set",
                                                      Json::object({{"key", "lantern.enabled"}, {"value", false}})},
                                ticket));
  CHECK(g_owner_wakes.load() == 2);
  registry.game_watch("demo", "settings", false);
  CHECK(g_owner_wakes.load() == 3);
}

namespace {

std::string sha256_hex(std::string_view bytes) {
  serve::Sha256 sha;
  sha.update(bytes);
  const std::array<std::uint8_t, 32> digest = sha.finish();
  constexpr std::string_view kHex = "0123456789abcdef";
  std::string out;
  for (const std::uint8_t b : digest) {
    out += kHex[b >> 4];
    out += kHex[b & 0xF];
  }
  return out;
}

// A browser's upload of `file` for keepers.import: its ticket over the WebSocket, then the POST. The POST's status.
int upload(Fixture& fixture, WsClient& view, std::uint32_t id, const std::string& file) {
  REQUIRE(view.send_json(frame("upload", {{"space", "demo"}, {"id", id}, {"name", "keepers.import"},
                                          {"args", Json::object()}, {"size", file.size()},
                                          {"sha256", sha256_hex(file)}})));
  const std::optional<Json> ticket = view.next_of("upload_ticket");
  REQUIRE(ticket.has_value());
  const std::string cookie = fixture.cookie();
  const std::string head = "POST /upload HTTP/1.1\r\nHost: " + host_of(fixture.port) + "\r\nOrigin: " +
                           origin_of(fixture.port) +
                           "\r\nSec-Fetch-Site: same-origin\r\nContent-Type: application/octet-stream\r\n"
                           "Cookie: en_session=" + cookie + "\r\nGrace-Upload-Ticket: " +
                           (*ticket)["ticket"].get<std::string>() + "\r\nContent-Length: " +
                           std::to_string(file.size()) + "\r\n\r\n";
  return request(fixture.port, head + file, 10s).status;
}

}  // namespace

TEST_CASE("a file command's file reaches the mod beside its frame, once, by ABI 1.6's poll (D226)") {
  Fixture fixture(no_spaces());
  REQUIRE(fixture.started == serve::StartResult::ok);
  spaces::Registry registry;
  registry.attach(fixture.server);
  std::string why;
  REQUIRE(registry.add(kMod, "demo", demo_registration(demo_pages(), demo_settings()), why) == Status::ok);
  REQUIRE(fixture.wait_files());
  auto view = fixture.join(nullptr);
  REQUIRE(view != nullptr);
  const std::string file(70000, 'r');
  REQUIRE(upload(fixture, *view, 5, file) == 202);
  // A file buffer too small: full, both lengths set, the event kept.
  std::string frame_buffer(16384, '\0');
  std::vector<std::uint8_t> small(1024);
  spaces::FileOut out;
  out.buffer = small.data();
  out.capacity = small.size();
  out.takes = true;
  EventKind kind = EventKind::none;
  std::uint64_t reply = 0;
  std::uint64_t length = 0;
  Status status = Status::ok;
  for (int i = 0; i < 200 && kind == EventKind::none; ++i) {
    status = registry.poll(kMod, frame_buffer.data(), frame_buffer.size(), kind, reply, length, out);
    if (kind == EventKind::none) {
      std::this_thread::sleep_for(10ms);
    }
  }
  CHECK(status == Status::full);
  CHECK(kind == EventKind::command);
  CHECK(out.length == file.size());
  // Room for it: the frame and the file, once.
  std::vector<std::uint8_t> room(file.size());
  out.buffer = room.data();
  out.capacity = room.size();
  status = registry.poll(kMod, frame_buffer.data(), frame_buffer.size(), kind, reply, length, out);
  REQUIRE(status == Status::ok);
  CHECK(kind == EventKind::command);
  CHECK(out.length == file.size());
  CHECK(std::string(room.begin(), room.end()) == file);
  const Json cmd = Json::parse(frame_buffer.substr(0, length));
  CHECK(cmd["name"] == "keepers.import");
  CHECK(cmd["view"] == "browser");
  CHECK(registry.answer(kMod, reply, R"({"v":1,"t":"result","space":"demo","id":0,"ok":true})", why) == Status::ok);
  const std::optional<Json> result = view->next_of("result");
  REQUIRE(result.has_value());
  CHECK((*result)["id"] == 5);
  CHECK((*result)["ok"] == true);
  // A mod whose event takes no file: GraceUI answers the command for it, and the mod never sees it.
  REQUIRE(upload(fixture, *view, 6, file) == 202);
  spaces::FileOut none;
  kind = EventKind::none;
  for (int i = 0; i < 100 && kind == EventKind::none; ++i) {
    registry.poll(kMod, frame_buffer.data(), frame_buffer.size(), kind, reply, length, none);
    std::this_thread::sleep_for(10ms);
  }
  CHECK(kind == EventKind::none);
  const std::optional<Json> refused = view->next_of("result");
  REQUIRE(refused.has_value());
  CHECK((*refused)["id"] == 6);
  CHECK((*refused)["error"] == "not_now");
}

TEST_CASE("a download command's answer gives its page a file; the menu's, another's or a wrong one is refused and still "
          "waits (D464)") {
  Fixture fixture(no_spaces());
  REQUIRE(fixture.started == serve::StartResult::ok);
  spaces::Registry registry;
  registry.attach(fixture.server);
  std::string why;
  REQUIRE(registry.add(kMod, "demo", demo_registration(demo_pages(), demo_settings(), spaces::kViewBrowser | spaces::kViewGame),
                       why) == Status::ok);
  REQUIRE(fixture.wait_files());
  auto view = fixture.join(nullptr);
  REQUIRE(view != nullptr);
  const std::string bytes(70000, 'l');
  const std::vector<std::uint8_t> packed(bytes.begin(), bytes.end());
  const spaces::GivenFile file{"harbour logs.7z", packed};
  const std::string ok = R"({"v":1,"t":"result","space":"demo","id":0,"ok":true,"body":{"lines":3},"file":{"name":"x.txt","bytes":1,"ticket":"t"}})";
  const auto ask = [&](std::uint32_t id, const char* command) {
    return view->send_json(frame("cmd", {{"space", "demo"}, {"id", id}, {"name", command}, {"args", Json::object()}}));
  };
  // Another command's: refused with a file, answered without.
  REQUIRE(ask(1, "lantern.trim"));
  Polled other = wait_event(registry);
  REQUIRE(other.kind == EventKind::command);
  CHECK(registry.answer(kMod, other.reply, ok, why, &file) == Status::refused);
  CHECK(why.find("download command") != std::string::npos);
  CHECK(registry.answer(kMod, other.reply, ok, why) == Status::ok);
  std::optional<Json> result = view->next_of("result");
  REQUIRE(result.has_value());
  CHECK_FALSE(result->contains("file"));  // never the mod's own word for one
  // The download command's: an error, a bad name and no bytes are refused; it still waits, and the file goes.
  REQUIRE(ask(2, "keepers.roster"));
  const Polled roster = wait_event(registry);
  REQUIRE(roster.kind == EventKind::command);
  CHECK(Json::parse(roster.frame)["view"] == "browser");
  CHECK(registry.answer(kMod, roster.reply, R"({"v":1,"t":"result","space":"demo","id":0,"error":"not_now"})", why, &file) ==
        Status::refused);
  const spaces::GivenFile program{"logs.exe", file.bytes};
  CHECK(registry.answer(kMod, roster.reply, ok, why, &program) == Status::refused);
  const spaces::GivenFile nothing{"logs.7z", {}};
  CHECK(registry.answer(kMod, roster.reply, ok, why, &nothing) == Status::refused);
  CHECK(registry.answer(kMod + 1, roster.reply, ok, why, &file) == Status::refused);
  CHECK(registry.pending() == 1);
  // Words that fill a frame, and are past its size once the file is named in it: said so, and it waits on (D475).
  const std::string start = R"({"v":1,"t":"result","space":"demo","id":0,"ok":true,"body":{"pad":")";
  const std::string longest = start + std::string(protocol::kFrameToPage - start.size() - 3, 'w') + "\"}}";
  CHECK(registry.answer(kMod, roster.reply, longest, why, &file) == Status::refused);
  CHECK(why.find("still waits") != std::string::npos);
  CHECK(registry.pending() == 1);
  CHECK(registry.answer(kMod, roster.reply, ok, why, &file) == Status::ok);
  CHECK(registry.answer(kMod, roster.reply, ok, why, &file) == Status::refused);  // once
  result = view->next_of("result");
  REQUIRE(result.has_value());
  CHECK((*result)["id"] == 2);
  CHECK((*result)["body"]["lines"] == 3);
  CHECK((*result)["file"]["name"] == "harbour logs.7z");
  CHECK((*result)["file"]["bytes"] == bytes.size());
  const std::string head = "GET /file HTTP/1.1\r\nHost: " + host_of(fixture.port) +
                           "\r\nSec-Fetch-Site: same-origin\r\nSec-Fetch-Mode: cors\r\nSec-Fetch-Dest: empty\r\n"
                           "Cookie: en_session=" + fixture.cookie() + "\r\nGrace-File-Ticket: " +
                           (*result)["file"]["ticket"].get<std::string>() + "\r\n\r\n";
  CHECK(request(fixture.port, head).body == bytes);
  // The menu's: told its view, and answered without a file.
  std::uint64_t ticket = 0;
  protocol::Cmd menu;
  menu.name = "keepers.roster";
  menu.args = Json::object();
  REQUIRE(registry.game_command("demo", menu, ticket));
  const Polled game = wait_event(registry);
  REQUIRE(game.kind == EventKind::command);
  CHECK(Json::parse(game.frame)["view"] == "game");
  CHECK(registry.answer(kMod, game.reply, ok, why, &file) == Status::refused);
  CHECK(registry.answer(kMod, game.reply, ok, why) == Status::ok);
  CHECK(registry.take_game_results().size() == 1);
}

TEST_CASE("a file held on FULL past its deadline is let go, never delivered after the view was answered (D229)") {
  Fixture fixture(no_spaces());
  REQUIRE(fixture.started == serve::StartResult::ok);
  spaces::Registry registry;
  registry.attach(fixture.server);
  std::string why;
  REQUIRE(registry.add(kMod, "demo", demo_registration(demo_pages(), demo_settings()), why) == Status::ok);
  REQUIRE(fixture.wait_files());
  auto view = fixture.join(nullptr);
  REQUIRE(view != nullptr);
  const std::string file(4096, 'h');
  REQUIRE(upload(fixture, *view, 8, file) == 202);
  std::string frame_buffer(16384, '\0');
  std::vector<std::uint8_t> small(16);
  spaces::FileOut out;
  out.buffer = small.data();
  out.capacity = small.size();
  out.takes = true;
  EventKind kind = EventKind::none;
  std::uint64_t reply = 0;
  std::uint64_t length = 0;
  Status status = Status::ok;
  for (int i = 0; i < 200 && kind == EventKind::none; ++i) {
    status = registry.poll(kMod, frame_buffer.data(), frame_buffer.size(), kind, reply, length, out);
    if (kind == EventKind::none) {
      std::this_thread::sleep_for(10ms);
    }
  }
  REQUIRE(status == Status::full);
  // The mod never comes back with room in time: the view is answered, and the held file goes with its deadline.
  CHECK(registry.expire(std::chrono::steady_clock::now() + 200s) == 1);
  const std::optional<Json> late = view->next_of("result");
  REQUIRE(late.has_value());
  CHECK((*late)["id"] == 8);
  CHECK((*late)["error"] == "internal");
  std::vector<std::uint8_t> room(file.size());
  out.buffer = room.data();
  out.capacity = room.size();
  status = registry.poll(kMod, frame_buffer.data(), frame_buffer.size(), kind, reply, length, out);
  CHECK(status == Status::ok);
  CHECK(kind == EventKind::none);  // nothing delivered a second time
  CHECK(out.length == 0);
}

TEST_CASE("a slow file command: its file held no longer than any, its answer waited for 90 s once the mod has it (D500)") {
  Json pages = Json::parse(demo_pages());
  pages["slow_commands"].push_back("keepers.import");
  for (const bool taken : {false, true}) {
    CAPTURE(taken);
    Fixture fixture(no_spaces());
    REQUIRE(fixture.started == serve::StartResult::ok);
    spaces::Registry registry;
    registry.attach(fixture.server);
    std::string why;
    REQUIRE_MESSAGE(registry.add(kMod, "demo", demo_registration(pages.dump(), demo_settings()), why) == Status::ok, why);
    REQUIRE(fixture.wait_files());
    auto view = fixture.join(nullptr);
    REQUIRE(view != nullptr);
    const std::string file(4096, 's');
    REQUIRE(upload(fixture, *view, 8, file) == 202);
    std::string frame_buffer(16384, '\0');
    std::vector<std::uint8_t> room(taken ? file.size() : 16);
    spaces::FileOut out;
    out.buffer = room.data();
    out.capacity = room.size();
    out.takes = true;
    EventKind kind = EventKind::none;
    std::uint64_t reply = 0;
    std::uint64_t length = 0;
    Status status = Status::ok;
    for (int i = 0; i < 200 && kind == EventKind::none; ++i) {
      status = registry.poll(kMod, frame_buffer.data(), frame_buffer.size(), kind, reply, length, out);
      if (kind == EventKind::none) {
        std::this_thread::sleep_for(10ms);
      }
    }
    REQUIRE(status == (taken ? Status::ok : Status::full));
    const auto now = std::chrono::steady_clock::now();
    CHECK(registry.expire(now + 11s) == (taken ? 0 : 1));  // held, it goes with the 10 s of any other
    CHECK(registry.expire(now + 60s) == 0);
    CHECK(registry.expire(now + 91s) == (taken ? 1 : 0));
    const std::optional<Json> late = view->next_of("result");
    REQUIRE(late.has_value());
    CHECK((*late)["error"] == "internal");
  }
}

TEST_CASE("the menu never sends a file command: only the upload route does (D229)") {
  spaces::Registry registry;
  const std::string pages = demo_pages();
  const std::string settings = demo_settings();
  std::string why;
  REQUIRE(registry.add(kMod, "demo", demo_registration(pages, settings, spaces::kViewGame), why) == Status::ok);
  std::uint64_t ticket = 0;
  REQUIRE(registry.game_command("demo", protocol::Cmd{"demo", 1, "keepers.import", Json::object()}, ticket));
  CHECK(poll(registry).kind == EventKind::none);  // the mod never sees it
  const auto results = registry.take_game_results();
  REQUIRE(results.size() == 1);
  CHECK(results[0].ticket == ticket);
  CHECK(results[0].result.error == protocol::ErrorCode::invalid_value);
  CHECK(results[0].result.detail == "This takes a file: add it in the browser view on this PC.");
}

TEST_CASE("a space with file commands needs a mod built for ABI 1.6 (D226)") {
  spaces::Registry registry;
  std::string why;
  const std::string pages = demo_pages();  // the registration's views point into these
  const std::string settings = demo_settings();
  spaces::Registration older = demo_registration(pages, settings, spaces::kViewGame);
  older.takes_files = false;
  CHECK(registry.add(kMod, "demo", older, why) == Status::refused);
  CHECK(why.find("ABI 1.6") != std::string::npos);
  older.takes_files = true;
  CHECK(registry.add(kMod, "demo", older, why) == Status::ok);
}

TEST_CASE("a tile through the registry: polled as its own frame, answered once by answer_tile, served (D298)") {
  Fixture fixture(no_spaces());
  REQUIRE(fixture.started == serve::StartResult::ok);
  spaces::Registry registry;
  registry.attach(fixture.server);
  const std::string pages = demo_pages();
  const std::string settings = demo_settings();
  std::string why;
  REQUIRE(registry.add(kMod, "demo", demo_registration(pages, settings), why) == Status::ok);
  REQUIRE(fixture.wait_files());
  const std::string cookie = fixture.cookie();
  serve::iotest::Reply served;
  std::thread view([&] {
    served = request(fixture.port,
                     plain_get(fixture.port, "/tiles/demo/isle/height/1/1/3/2",
                               "Sec-Fetch-Site: same-origin\r\nSec-Fetch-Mode: cors\r\nSec-Fetch-Dest: empty\r\n"
                               "Cookie: en_session=" + cookie + "\r\n"),
                     5s);
  });
  const Polled tile = wait_event(registry);
  REQUIRE(tile.kind == EventKind::tile);
  CHECK(tile.frame ==
        R"({"v":1,"t":"tile","space":"demo","map":"isle","kind":"height","rev":1,"level":1,"x":3,"y":2})");
  const std::vector<std::uint8_t> image(serve::kImageTileBytes, 1);
  const std::vector<std::uint8_t> height(serve::kHeightTileBytes, 2);
  using Answered = spaces::Registry::TileAnswered;
  // Another mod's answer, a wrong length, and bytes with none: refused, and the request still waits.
  CHECK(registry.answer_tile(kMod + 1, tile.reply, serve::TileStatus::bytes, height) == Answered::refused);
  CHECK(registry.answer_tile(kMod, tile.reply, serve::TileStatus::bytes, image) == Answered::refused);
  CHECK(registry.answer_tile(kMod, tile.reply, serve::TileStatus::none, height) == Answered::refused);
  CHECK(registry.answer_tile(kMod, tile.reply, serve::TileStatus::bytes, height) == Answered::ok);
  CHECK(registry.answer_tile(kMod, tile.reply, serve::TileStatus::bytes, height) == Answered::refused);  // once
  view.join();
  CHECK(served.status == 200);
  CHECK(served.body.size() == serve::kHeightTileBytes);
  CHECK(served.body == std::string(height.begin(), height.end()));
}

TEST_CASE("a space with maps needs a mod built for ABI 1.12 (D298)") {
  spaces::Registry registry;
  std::string why;
  const std::string pages = demo_pages();
  const std::string settings = demo_settings();
  spaces::Registration older = demo_registration(pages, settings, spaces::kViewGame);
  older.takes_tiles = false;
  CHECK(registry.add(kMod, "demo", older, why) == Status::refused);
  CHECK(why.find("ABI 1.12") != std::string::npos);
  older.takes_tiles = true;
  CHECK(registry.add(kMod, "demo", older, why) == Status::ok);
}

TEST_CASE("a space's graphs are checked at registration: declared whole, each block naming one (D361, D364, D365)") {
  const std::string settings = demo_settings();
  const std::string pages = demo_pages();
  const auto refused = [&](const std::string& from, const std::string& to, const std::string& words) {
    spaces::Registry registry;
    std::string why;
    std::string changed = pages;
    REQUIRE(changed.find(from) != std::string::npos);
    changed.replace(changed.find(from), from.size(), to);
    CAPTURE(to);  // the change refused
    CHECK(registry.add(kMod, "demo", demo_registration(changed, settings, spaces::kViewGame), why) == Status::refused);
    CAPTURE(why);
    CHECK(why.find(words) != std::string::npos);
  };
  spaces::Registry registry;
  std::string why;
  CHECK(registry.add(kMod, "demo", demo_registration(pages, settings, spaces::kViewGame), why) == Status::ok);
  refused(R"("props":{"graph":"year"})", R"("props":{"graph":"decade"})", "names one of the space's graphs");
  refused(R"("component":"graph","topic":"lantern.year")", R"("component":"graph","topic":"lantern.lamp")",
          "a graph block's topic is a state topic");
  refused(R"("time":"Play time","detail_family":"lantern.lamp")",  // the graph's, not the isle's layer's
          R"("time":"Play time","detail_family":"lantern.status")", "its detail family");
  // A private detail family from 1.30 (proposal 0021 §2.6): a step's words drawn in its blocks alone (D274).
  {
    spaces::Registry with_private;
    std::string changed = pages;
    const std::string lamp = R"({"id":"lantern.lamp","shape":"state","family":true})";
    REQUIRE(changed.find(lamp) != std::string::npos);
    changed.replace(changed.find(lamp), lamp.size(),
                    R"({"id":"lantern.lamp","shape":"state","family":true,"private":true})");
    CHECK(with_private.add(kMod, "demo", demo_registration(changed, settings, spaces::kViewGame), why) == Status::ok);
    CAPTURE(why);
  }
  // Its family of parts (D364): a state family of the space's, not private, other than its detail family.
  refused(R"("family":"lantern.year_part")", R"("family":"lantern.status")", "its family of parts");
  refused(R"("family":"lantern.year_part")", R"("family":"lantern.lamp")", "other than its detail family");
  refused(R"("family":"lantern.year_part")", R"("family":"lantern.nowhere")", "its family of parts");
  // A family topic, the scope's member drawn (D365): on a scoped page alone, and never one of the graph's own families.
  refused(R"("props":{"field":"facts"}}]}],"scoped":true},{"id":"demo.lightings")",
          R"("props":{"field":"facts"}}]}]},{"id":"demo.lightings")", "or on a scoped page a family");
  refused(R"("component":"graph","topic":"lantern.year")", R"("component":"graph","topic":"lantern.year_part")",
          "or on a scoped page a family");
  refused(R"({"id":"met","name":"Met at"})", R"({"id":"then","name":"Met at"})", "its link kinds are 1 to 8");
  refused(R"({"id":"person","name":"People","icon":"person"})", R"({"id":"event","name":"People","icon":"person"})",
          "its kinds are 1 to 16");
  refused(R"("graphs":[{"id":"year")", R"("graphs":[{"id":"year/one")", "its id is 1 to 32");
}

TEST_CASE("the in-game map's tiles: asked through the mod's poll as a view's, answered to the menu (D302)") {
  spaces::Registry registry;
  std::string why;
  const std::string pages = demo_pages();
  const std::string settings = demo_settings();
  REQUIRE(registry.add(kMod, "demo", demo_registration(pages, settings, spaces::kViewGame), why) == Status::ok);
  using Answered = spaces::Registry::TileAnswered;
  serve::TileKey key;
  key.map = "isle";
  key.kind = serve::TileKind::image;
  key.rev = 2;
  key.level = 1;
  key.x = 7;
  key.y = 0;
  std::uint64_t ticket = 0;
  REQUIRE(registry.game_tile("demo", key, ticket) == spaces::Registry::TileAsked::asked);
  CHECK(registry.game_tiles_waiting() == 1);
  const Polled tile = poll(registry);
  REQUIRE(tile.kind == EventKind::tile);
  CHECK(tile.reply == ticket);
  CHECK(tile.frame == R"({"v":1,"t":"tile","space":"demo","map":"isle","kind":"image","rev":2,"level":1,"x":7,"y":0})");
  // Held to its kind's length; once.
  const std::vector<std::uint8_t> image(serve::kImageTileBytes, 5);
  const std::vector<std::uint8_t> height(serve::kHeightTileBytes, 5);
  CHECK(registry.answer_tile(kMod, ticket, serve::TileStatus::bytes, height) == Answered::refused);
  CHECK(registry.answer_tile(kMod, ticket, serve::TileStatus::none, image) == Answered::refused);
  CHECK(registry.answer_tile(kMod, ticket, serve::TileStatus::bytes, image) == Answered::ok);
  CHECK(registry.answer_tile(kMod, ticket, serve::TileStatus::bytes, image) == Answered::refused);
  std::vector<spaces::Registry::GameTile> came = registry.take_game_tiles();
  REQUIRE(came.size() == 1);
  CHECK(came[0].ticket == ticket);
  CHECK(came[0].status == serve::TileStatus::bytes);
  CHECK(came[0].bytes == image);
  CHECK_FALSE(came[0].timed_out);
  CHECK(registry.game_tiles_waiting() == 0);

  // Outside what the map declared, of no map, or of no such space: never asked.
  serve::TileKey outside = key;
  outside.x = 8;
  CHECK(registry.game_tile("demo", outside, ticket) == spaces::Registry::TileAsked::none);
  serve::TileKey no_map = key;
  no_map.map = "atlas";
  CHECK(registry.game_tile("demo", no_map, ticket) == spaces::Registry::TileAsked::none);
  CHECK(registry.game_tile("nowhere", key, ticket) == spaces::Registry::TileAsked::none);
  CHECK(poll(registry).kind == EventKind::none);

  // Eight wait at once; the ninth is not asked.
  std::vector<std::uint64_t> tickets;
  for (std::uint32_t x = 0; x < 8; ++x) {
    serve::TileKey k = key;
    k.x = x;
    std::uint64_t t = 0;
    REQUIRE(registry.game_tile("demo", k, t) == spaces::Registry::TileAsked::asked);
    tickets.push_back(t);
  }
  CHECK(registry.game_tile("demo", key, ticket) == spaces::Registry::TileAsked::busy);  // asked again once one has come
  // Unanswered past its time: none for now, and a late answer is too late.
  registry.expire(std::chrono::steady_clock::now() + spaces::kGameTileDeadline + std::chrono::seconds(1));
  came = registry.take_game_tiles();
  CHECK(came.size() == 8);
  CHECK(std::all_of(came.begin(), came.end(), [](const auto& t) { return t.timed_out && t.bytes.empty(); }));
  CHECK(registry.answer_tile(kMod, tickets[0], serve::TileStatus::bytes, image) == Answered::too_late);
  CHECK(registry.game_tiles_waiting() == 0);

  // The space gone: what still waits is none.
  REQUIRE(registry.game_tile("demo", key, ticket) == spaces::Registry::TileAsked::asked);
  registry.remove_owner(kMod);
  came = registry.take_game_tiles();
  REQUIRE(came.size() == 1);
  CHECK(came[0].ticket == ticket);
  CHECK(came[0].timed_out);
}

TEST_CASE("game_page: a page of the mod's own space that the game's menu shows (open_page, D375)") {
  spaces::Registry registry;
  const std::string pages = demo_pages();
  const std::string settings = demo_settings();
  std::string why;
  std::string space;
  CHECK_FALSE(registry.game_page(kMod, "demo.overview", space));  // no space yet
  SUBCASE("a space with the game's view") {
    REQUIRE(registry.add(kMod, "demo", demo_registration(pages, settings, spaces::kViewGame | spaces::kViewBrowser),
                         why) == Status::ok);
    CHECK(registry.game_page(kMod, "demo.overview", space));
    CHECK(space == "demo");
    CHECK(registry.game_page(kMod, "demo.setup", space));
    CHECK_FALSE(registry.game_page(kMod, "demo.workbench", space));  // browser_only: not in the game's menu
    CHECK_FALSE(registry.game_page(kMod, "demo.nowhere", space));
    CHECK_FALSE(registry.game_page(kMod, "", space));
    CHECK_FALSE(registry.game_page(kMod + 1, "demo.overview", space));  // another mod's consumer has no such page
  }
  SUBCASE("a space for the browser alone") {
    REQUIRE(registry.add(kMod, "demo", demo_registration(pages, settings, spaces::kViewBrowser), why) == Status::ok);
    CHECK_FALSE(registry.game_page(kMod, "demo.overview", space));
  }
}

TEST_CASE("GraceUI's own space with no game: what only the game has is left out, kept and nobody's to change (D408)") {
  spaces::OwnSpace own;
  std::string why;
  REQUIRE_MESSAGE(own.load(why), why);
  const auto send = [&](const char* name, Json args) {
    grace::protocol::Cmd command;
    command.space = "graceui";
    command.name = name;
    command.args = std::move(args);
    return own.apply(command);
  };
  // As the player left it in the game.
  own.restore_settings(Json{{"hotkeys.menu", "F6"}, {"dashboard.lan", true}, {"ui.scale", 1.5}});
  own.without_game();
  for (const grace::protocol::Page& page : own.pages().pages) {
    CHECK(page.id != "graceui.hotkeys");
    CHECK(std::find(page.related.begin(), page.related.end(), "graceui.hotkeys") == page.related.end());
    for (const grace::protocol::PageSection& section : page.sections.value_or(std::vector<grace::protocol::PageSection>{})) {
      CHECK(section.id != "other-devices");
      CHECK_FALSE(section.blocks.empty());
    }
  }
  for (const grace::protocol::Category& category : own.pages().categories) {
    CHECK(std::find(category.pages.begin(), category.pages.end(), "graceui.hotkeys") == category.pages.end());
  }
  // Nothing of them is left in what a view is given: no topic, no command, no word.
  const std::string described = grace::protocol::encode(own.pages()).dump();
  for (const char* gone : {"graceui.hotkeys", "graceui.devices", "other-devices", "hotkeys.menu", "hotkeys.key",
                           "dashboard.lan", "dashboard.pair", "dashboard.forget_device", "desktop.reset_places"}) {
    CAPTURE(gone);
    CHECK(described.find(gone) == std::string::npos);
  }
  CHECK(described.find("dashboard.disconnect") != std::string::npos);
  CHECK(send("dashboard.pair", Json::object()).error == grace::protocol::ErrorCode::unknown_command);
  const grace::protocol::SettingsBody body = own.settings_body();
  for (const char* key : {"hotkeys.menu", "dashboard.lan"}) {
    CAPTURE(key);
    CHECK_FALSE(body.values.contains(key));
    CHECK(std::find(body.changed.begin(), body.changed.end(), key) == body.changed.end());
    CHECK(std::none_of(body.description.begin(), body.description.end(), [&](const auto& s) { return s.key == key; }));
  }
  CHECK(body.values["ui.scale"] == 1.5);
  CHECK_FALSE(send("settings.set", {{"key", "dashboard.lan"}, {"value", false}}).ok);
  CHECK_FALSE(send("settings.reset", {{"scope", "key"}, {"target", "hotkeys.menu"}}).ok);
  // Every setting reset, and the page of one: those shown alone.
  CHECK(send("settings.reset", {{"scope", "page"}, {"target", "graceui.browser"}, {"confirm", true}}).ok);
  CHECK(send("settings.reset", {{"scope", "all"}, {"confirm", true}}).ok);
  CHECK(own.saved_settings() == Json{{"hotkeys.menu", "F6"}, {"dashboard.lan", true}});
}

TEST_CASE("what another process wrote is taken setting by setting, but for those changed here too (D408)") {
  using Changes = std::vector<std::pair<std::string, std::optional<Json>>>;
  const Json base{{"a", 1}, {"b", 2}, {"c", 3}};
  CHECK(spaces::saved_changes(base, base, base).empty());
  CHECK(spaces::saved_changes(base, base, Json{{"a", 5}, {"c", 3}, {"d", 4}}) ==
        Changes{{"a", Json(5)}, {"d", Json(4)}, {"b", std::nullopt}});
  // `a` changed here as well, `b` made the default here: both stay as they are here.
  CHECK(spaces::saved_changes(base, Json{{"a", 9}, {"c", 3}}, Json{{"a", 5}, {"b", 7}, {"c", 8}}) ==
        Changes{{"c", Json(8)}});
  CHECK(spaces::saved_changes(Json::object(), Json::object(), Json{{"a", 1}}) == Changes{{"a", Json(1)}});
  CHECK(spaces::saved_changes(base, base, Json("not an object")).empty());

  using Ids = std::vector<std::pair<std::string, bool>>;
  CHECK(spaces::id_changes({"one", "two"}, {"one", "two"}, {"two", "three"}) == Ids{{"three", true}, {"one", false}});
  CHECK(spaces::id_changes({"one"}, {"four"}, {"one", "four"}).empty());

  spaces::OwnSpace own;
  std::string why;
  REQUIRE_MESSAGE(own.load(why), why);
  own.restore_settings(Json{{"ui.scale", 1.5}});
  const std::uint64_t before = own.revision();
  CHECK(own.take_saved(Json{{"ui.scale", 1.5}}, Json{{"dashboard.port", 9000}, {"ui.scale", 99}}) == 1);  // 99 refused
  CHECK(own.saved_settings() == Json{{"ui.scale", 1.5}, {"dashboard.port", 9000}});
  CHECK(own.take_saved(Json{{"ui.scale", 1.5}, {"dashboard.port", 9000}}, Json::object()) == 2);  // the defaults again
  CHECK(own.saved_settings().empty());
  CHECK(own.revision() > before);  // the views hear of it
}
