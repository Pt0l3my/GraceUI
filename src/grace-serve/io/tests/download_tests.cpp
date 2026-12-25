// SPDX-License-Identifier: MIT
// download_tests.cpp: the file route (D464) in the server suite (§9.1): a space answers a download command with a file;
// the result names a one-use ticket to the session that asked, and GET /file with it, on the loopback listener alone
// and under a tile's checks, gives the bytes once. Each refusal: no ticket, two, an unknown, a used and an expired one,
// a session gone, a query, a POST, a cross-site request, no cookie, the network listener and a paired device; and what a
// space may not give: a file to another command, with an error, under a name that is not one, or of no bytes.
#include <doctest/doctest.h>

#include <chrono>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "grace/serve/downloads.h"
#include "grace/serve/pairing.h"
#include "harness.h"

using namespace grace::serve;
using namespace grace::serve::iotest;
namespace protocol = grace::protocol;
using grace::protocol::Json;

namespace {

constexpr std::array<std::uint8_t, 4> kHome{127, 0, 0, 2};
constexpr std::string_view kSave = "keepers.roster";  // the demo space's download command

std::string roster(std::size_t size) {
  std::string out;
  while (out.size() < size) {
    out += "An invented keeper, " + std::to_string(out.size()) + "\n";
  }
  out.resize(size);
  out[size / 2] = '\0';  // bytes, not text
  return out;
}

std::vector<std::uint8_t> bytes_of(const std::string& text) { return {text.begin(), text.end()}; }

// The demo space, which gives `file` as `name` for the download command and answers any other ok.
struct Giver {
  std::mutex mutex;
  std::string name = "harbour roster.7z";
  std::string file;
  std::vector<bool> given;  // whether each answer_file was taken

  void attach(TestSpace& space) {
    space.set_on_command([this, &space](const SpaceEvent& event) {
      protocol::Result result;
      result.id = event.reply.id;
      result.ok = true;
      result.body = Json{{"command", event.command}};
      std::lock_guard lock(mutex);
      if (event.command == kSave) {
        given.push_back(space.port->answer_file(event.reply, result, name, bytes_of(file)));
        if (given.back()) {
          return;
        }
      }
      space.port->answer(event.reply, std::move(result));
    });
  }
};

Json ask(std::uint32_t id, std::string_view command = kSave) {
  return frame("cmd", {{"space", "demo"}, {"id", id}, {"name", std::string(command)}, {"args", Json::object()}});
}

std::optional<Json> result_of(WsClient& ws, std::uint32_t id) {
  for (int i = 0; i < 10; ++i) {
    std::optional<Json> result = ws.next_of("result");
    if (!result || (*result)["id"] == id) {
      return result;
    }
  }
  return std::nullopt;
}

std::string get_head(std::uint16_t port, std::string_view cookie, std::string_view ticket, std::string_view extra = "",
                     std::string_view path = "/file", std::string_view site = "same-origin") {
  std::string head = "GET " + std::string(path) + " HTTP/1.1\r\nHost: " + host_of(port) + "\r\nSec-Fetch-Site: " +
                     std::string(site) + "\r\nSec-Fetch-Mode: cors\r\nSec-Fetch-Dest: empty\r\n";
  if (!cookie.empty()) {
    head += "Cookie: en_session=" + std::string(cookie) + "\r\n";
  }
  if (!ticket.empty()) {
    head += "Grace-File-Ticket: " + std::string(ticket) + "\r\n";
  }
  return head + std::string(extra) + "\r\n";
}

bool wait_for(const std::function<bool()>& condition, Millis limit = 2s) {
  const auto end = std::chrono::steady_clock::now() + limit;
  while (!condition()) {
    if (std::chrono::steady_clock::now() >= end) {
      return false;
    }
    std::this_thread::sleep_for(5ms);
  }
  return true;
}

// Asks for the file and answers its ticket; empty if the result gave none.
std::string ticket_of(WsClient& ws, std::uint32_t id) {
  if (!ws.send_json(ask(id))) {
    return {};
  }
  const std::optional<Json> result = result_of(ws, id);
  return result && result->contains("file") ? (*result)["file"]["ticket"].get<std::string>() : std::string();
}

}  // namespace

TEST_CASE("a file a space gives: its ticket with the result, its bytes once, for this PC's page (D464)") {
  Giver giver;  // before the fixture, whose space's thread uses it to the end
  Fixture f;
  giver.file = roster(3 * 1024 * 1024 + 17);
  giver.attach(*f.demo);
  const std::unique_ptr<WsClient> ws = f.join();
  REQUIRE(ws != nullptr);
  const std::string cookie = f.cookie();
  REQUIRE(ws->send_json(ask(7)));
  const std::optional<Json> result = result_of(*ws, 7);
  REQUIRE(result.has_value());
  CHECK((*result)["ok"] == true);
  CHECK((*result)["body"]["command"] == kSave);
  REQUIRE(result->contains("file"));
  CHECK((*result)["file"]["name"] == "harbour roster.7z");
  CHECK((*result)["file"]["bytes"] == giver.file.size());
  const std::string ticket = (*result)["file"]["ticket"].get<std::string>();
  REQUIRE(ticket.size() == kTokenChars);
  const Reply got = request(f.port, get_head(f.port, cookie, ticket), 10s);
  CHECK(got.status == 200);
  CHECK(got.body == giver.file);
  CHECK(got.field("content-type") == "application/octet-stream");
  CHECK(got.field("content-disposition") == "attachment");
  CHECK(got.field("cache-control") == "no-store");
  CHECK(got.field("x-content-type-options") == "nosniff");
  CHECK(request(f.port, get_head(f.port, cookie, ticket)).status == 403);  // once
  CHECK(f.server.stats().files_given == 1);
  for (const std::string& line : f.logs()) {
    CAPTURE(line);
    CHECK(line.find(ticket) == std::string::npos);
    CHECK(line.find("harbour") == std::string::npos);
  }
}

TEST_CASE("a given file's ticket: none, two, unknown, expired, replaced, its session gone (D464)") {
  Fixture::Options options;
  options.timings = fast_timings();
  options.timings.file_ticket = 600ms;
  Giver giver;
  Fixture f(options);
  giver.file = roster(4096);
  giver.attach(*f.demo);
  const std::unique_ptr<WsClient> ws = f.join();
  REQUIRE(ws != nullptr);
  const std::string cookie = f.cookie();
  CHECK(request(f.port, get_head(f.port, cookie, "")).status == 403);
  CHECK(request(f.port, get_head(f.port, cookie, std::string(kTokenChars, 'A'))).status == 403);
  CHECK(request(f.port, get_head(f.port, cookie, "short")).status == 403);
  const std::string first = ticket_of(*ws, 1);
  REQUIRE_FALSE(first.empty());
  CHECK(request(f.port, get_head(f.port, cookie, first, "Grace-File-Ticket: " + first + "\r\n")).status == 403);
  // A request refused before its ticket is looked at leaves it as it was.
  CHECK(request(f.port, get_head(f.port, "", first)).status == 403);
  CHECK(request(f.port, get_head(f.port, std::string(kTokenChars, 'B'), first)).status == 403);
  CHECK(request(f.port, get_head(f.port, cookie, first, "", "/file", "cross-site")).status == 403);
  CHECK(request(f.port, get_head(f.port, cookie, first, "", "/file?ticket=" + first)).status == 404);
  std::string post = get_head(f.port, cookie, first, "Origin: " + origin_of(f.port) + "\r\nContent-Length: 0\r\n");
  post.replace(0, 3, "POST");
  CHECK(request(f.port, post).status == 404);
  // One a session: the newer answer's file takes the place of one never fetched.
  const std::string second = ticket_of(*ws, 2);
  REQUIRE_FALSE(second.empty());
  CHECK(request(f.port, get_head(f.port, cookie, first)).status == 403);
  CHECK(request(f.port, get_head(f.port, cookie, second)).status == 200);
  // Not fetched in its time, it is let go, and the server then waits for nothing.
  const std::string late = ticket_of(*ws, 3);
  REQUIRE_FALSE(late.empty());
  std::this_thread::sleep_for(800ms);
  CHECK(request(f.port, get_head(f.port, cookie, late)).status == 403);
  // Its session gone, its file with it.
  const std::string left = ticket_of(*ws, 4);
  REQUIRE_FALSE(left.empty());
  f.server.renew_session();
  CHECK(ws->gone(2s));
  CHECK(request(f.port, get_head(f.port, cookie, left)).status == 403);
  CHECK(request(f.port, get_head(f.port, f.cookie(), left)).status == 403);
  CHECK(f.server.stats().files_given == 1);
}

TEST_CASE("what a space may not give: a file to another command, under a bad name, empty, or with an error (D464)") {
  std::mutex mutex;  // these two before the fixture, whose space's thread uses them to the end
  std::vector<std::string> wrong;
  Fixture f;
  f.demo->set_on_command([&](const SpaceEvent& event) {
    SpacePort& port = *f.demo->port;
    protocol::Result ok;
    ok.ok = true;
    protocol::Result error;
    error.error = protocol::ErrorCode::not_now;
    const std::string file = "roster";
    const auto taken = [&](const char* what, bool answered) {
      std::lock_guard lock(mutex);
      if (answered) {
        wrong.emplace_back(what);
      }
    };
    if (event.command != kSave) {
      taken("another command", port.answer_file(event.reply, ok, "a.txt", bytes_of(file)));
      // Nor by its own hand in the frame: GraceUI's word alone is sent.
      ok.file = protocol::GivenFile{"a.txt", 6, std::string(kTokenChars, 'A')};
    } else {
      taken("an error", port.answer_file(event.reply, error, "a.txt", bytes_of(file)));
      taken("a program", port.answer_file(event.reply, ok, "a.exe", bytes_of(file)));
      taken("a path", port.answer_file(event.reply, ok, "../a.txt", bytes_of(file)));
      taken("no bytes", port.answer_file(event.reply, ok, "a.txt", {}));
      protocol::Result long_body = ok;
      long_body.body = Json{{"words", std::string(protocol::kFrameToPage, 'x')}};
      taken("a body too long", port.answer_file(event.reply, long_body, "a.txt", bytes_of(file)));
    }
    port.answer(event.reply, std::move(ok));  // still waiting, so this is its answer
  });
  const std::unique_ptr<WsClient> ws = f.join();
  REQUIRE(ws != nullptr);
  for (const auto& [id, command] : {std::pair<std::uint32_t, std::string_view>{1, "lantern.trim"}, {2, kSave}}) {
    CAPTURE(command);
    REQUIRE(ws->send_json(ask(id, command)));
    const std::optional<Json> result = result_of(*ws, id);
    REQUIRE(result.has_value());
    CHECK((*result)["ok"] == true);
    CHECK_FALSE(result->contains("file"));
  }
  std::lock_guard lock(mutex);
  for (const std::string& what : wrong) {
    CAPTURE(what);
    CHECK(false);
  }
}

TEST_CASE("a given file is this PC's alone: never a paired device's (D464)") {
  Fixture::Options options;
  options.network = {kHome};
  Giver giver;
  Fixture f(std::move(options));  // moved: GCC 13 at -O3 misreads a copy of the address list (-Warray-bounds)
  giver.file = roster(2048);
  giver.attach(*f.demo);
  const std::unique_ptr<WsClient> ws = f.join();
  REQUIRE(ws != nullptr);
  const std::string ticket = ticket_of(*ws, 1);
  REQUIRE_FALSE(ticket.empty());
  f.server.set_network(true);
  REQUIRE(wait_for([&] { return !f.server.network_addresses().empty(); }));
  const std::string here = "127.0.0.2:" + std::to_string(f.port);
  const auto device_get = [&](std::string_view device) {
    return "GET /file HTTP/1.1\r\nHost: " + here + "\r\nSec-Fetch-Site: same-origin\r\nSec-Fetch-Mode: cors\r\n"
           "Sec-Fetch-Dest: empty\r\nGrace-File-Ticket: " + ticket + "\r\n" +
           (device.empty() ? std::string() : "Cookie: en_device=" + std::string(device) + "\r\n") + "\r\n";
  };
  CHECK(request_ipv4(kHome, f.port, device_get("")).status == 404);
  const std::string code = f.server.start_pairing();
  const std::string pair_body = Json{{"code", code}, {"name", "Phone"}}.dump();
  const auto device_post = [&](std::string_view path, std::string_view body, std::string_view device) {
    return "POST " + std::string(path) + " HTTP/1.1\r\nHost: " + here + "\r\nOrigin: http://" + here +
           "\r\nSec-Fetch-Site: same-origin\r\nContent-Type: application/json\r\n" +
           (device.empty() ? std::string() : "Cookie: en_device=" + std::string(device) + "\r\n") +
           "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + std::string(body);
  };
  const std::optional<std::string> set =
      request_ipv4(kHome, f.port, device_post(kPairRoute, pair_body, "")).field("set-cookie");
  REQUIRE(set.has_value());
  const std::string device = set->substr(10, set->find(';') - 10);
  CHECK(request_ipv4(kHome, f.port, device_get(device)).status == 404);  // even with the ticket itself
  const Json ticket_json = Json::parse(request_ipv4(kHome, f.port, device_post("/api/ticket", "{}", device)).body);
  WsClient phone;
  REQUIRE(phone.open_head(kHome, f.port,
                          "GET /api/ws HTTP/1.1\r\nHost: " + here + "\r\nOrigin: http://" + here +
                              "\r\nConnection: Upgrade\r\nUpgrade: websocket\r\nSec-WebSocket-Version: 13\r\n"
                              "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-Fetch-Site: same-origin\r\n"
                              "Cookie: en_device=" + device + "\r\n\r\n") == 101);
  REQUIRE(phone.hello(ticket_json["ticket"].get<std::string>()));
  REQUIRE(phone.send_json(ask(9)));
  const std::optional<Json> refused = result_of(phone, 9);
  REQUIRE(refused.has_value());
  CHECK((*refused)["error"] == "not_now");
  // And this PC's own page still has its file.
  CHECK(request(f.port, get_head(f.port, f.cookie(), ticket)).body == giver.file);
}
