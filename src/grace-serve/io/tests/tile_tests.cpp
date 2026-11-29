// SPDX-License-Identifier: MIT
// tile_tests.cpp: the tile route (D298, D299) in the server suite: a GET checked as an API call, held to the map's
// bounds before the space hears of it, asked of the space, answered 200 with its bytes, 204 for none, 404 for a stale
// revision, 503 when 8 wait; kept in memory, its bytes and its entries bounded, the cache emptied at the map's new
// revision; a request that times out answered none, and the space's late answer told so.
#include <doctest/doctest.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "harness.h"

using namespace grace::serve;
using namespace grace::serve::iotest;
using grace::protocol::Json;

namespace {

std::string tile_get(std::uint16_t port, std::string_view path, std::string_view cookie,
                     std::string_view extra = "Sec-Fetch-Site: same-origin\r\nSec-Fetch-Mode: cors\r\n"
                                              "Sec-Fetch-Dest: empty\r\n") {
  std::string fields(extra);
  if (!cookie.empty()) {
    fields += "Cookie: en_session=" + std::string(cookie) + "\r\n";
  }
  return plain_get(port, path, fields);
}

std::vector<std::uint8_t> bytes_of(TileKind kind, std::uint8_t fill) {
  return std::vector<std::uint8_t>(tile_bytes(kind), fill);
}

}  // namespace

TEST_CASE("a tile: asked of its space once, sent with its bytes, kept; none is 204; a stale revision 404 (D299)") {
  Fixture fixture;
  REQUIRE(fixture.started == StartResult::ok);
  const std::string cookie = fixture.cookie();
  fixture.demo->set_on_tile([&](const SpaceEvent& event) {
    if (event.tile.x == 3) {
      fixture.demo->port->answer_tile(event.reply, TileStatus::none, {});
    } else if (event.tile.rev != 1) {
      fixture.demo->port->answer_tile(event.reply, TileStatus::stale, {});
    } else {
      CHECK(fixture.demo->port->answer_tile(event.reply, TileStatus::bytes, bytes_of(event.tile.kind, 7)) ==
            TileAnswer::ok);
    }
  });
  const Reply first = request(fixture.port, tile_get(fixture.port, "/tiles/demo/isle/image/1/2/1/0", cookie));
  REQUIRE(first.status == 200);
  CHECK(first.body.size() == 262144);
  CHECK(first.body[0] == 7);
  CHECK(first.field("content-type") == "application/octet-stream");
  CHECK(first.field("cache-control") == "no-store");
  CHECK(first.field("x-content-type-options") == "nosniff");
  const auto asked = [&]() {
    const auto events = fixture.demo->events();
    return std::count_if(events.begin(), events.end(), [](const std::string& e) { return e.starts_with("tile "); });
  };
  CHECK(asked() == 1);
  CHECK(fixture.demo->events().back() == "tile isle image 1 2 1 0");
  // Again: from the cache, the space not asked.
  const Reply again = request(fixture.port, tile_get(fixture.port, "/tiles/demo/isle/image/1/2/1/0", cookie));
  CHECK(again.status == 200);
  CHECK(again.body == first.body);
  CHECK(asked() == 1);
  CHECK(fixture.server.stats().tiles_cached == 1);
  // A height tile, of its own size.
  const Reply height = request(fixture.port, tile_get(fixture.port, "/tiles/demo/isle/height/1/0/2/2", cookie));
  CHECK(height.status == 200);
  CHECK(height.body.size() == 8450);
  // None: 204, with no content; kept too.
  const Reply none = request(fixture.port, tile_get(fixture.port, "/tiles/demo/isle/image/1/2/3/0", cookie));
  CHECK(none.status == 204);
  CHECK(none.body.empty());
  CHECK_FALSE(none.field("content-length").has_value());
  CHECK(request(fixture.port, tile_get(fixture.port, "/tiles/demo/isle/image/1/2/3/0", cookie)).status == 204);
  CHECK(asked() == 3);
  // Stale: 404, never kept, so a later ask reaches the space again.
  CHECK(request(fixture.port, tile_get(fixture.port, "/tiles/demo/isle/image/9/2/1/0", cookie)).status == 404);
  CHECK(request(fixture.port, tile_get(fixture.port, "/tiles/demo/isle/image/9/2/1/0", cookie)).status == 404);
  CHECK(asked() == 5);
  CHECK(fixture.server.stats().tile_cache_bytes == 262144 + 8450);
}

TEST_CASE("a tile outside what its map declared, or of no map, is 404 and its space never hears of it (D299)") {
  Fixture fixture;
  REQUIRE(fixture.started == StartResult::ok);
  const std::string cookie = fixture.cookie();
  for (const char* path : {
           "/tiles/demo/isle/image/1/3/0/0",    // no fourth level
           "/tiles/demo/isle/image/1/2/4/0",    // past level 2's grid
           "/tiles/demo/isle/image/1/0/16/0",   // past level 0's
           "/tiles/demo/isle/height/1/3/0/0",   // no fourth height level
           "/tiles/demo/isle/height/1/2/2/0",   // past height level 2's 2 x 2
           "/tiles/demo/atlas/image/1/0/0/0",   // no such map
           "/tiles/graceui/isle/image/1/0/0/0",  // a space without it
           "/tiles/nowhere/isle/image/1/0/0/0",  // no such space
           "/tiles/demo/isle/image/01/0/0/0",   // not the route's form
           "/tiles/demo/isle/image/1/0/0/0?x=1",
       }) {
    CAPTURE(path);
    CHECK(request(fixture.port, tile_get(fixture.port, path, cookie)).status == 404);
  }
  for (const std::string& e : fixture.demo->events()) {
    CHECK_FALSE(e.starts_with("tile "));
  }
}

TEST_CASE("a tile is checked as an API call: the cookie, same-origin, never a page load (D299)") {
  Fixture fixture;
  REQUIRE(fixture.started == StartResult::ok);
  const std::string cookie = fixture.cookie();
  const std::string path = "/tiles/demo/isle/image/1/2/0/0";
  CHECK(request(fixture.port, tile_get(fixture.port, path, "")).status == 403);
  CHECK(request(fixture.port, tile_get(fixture.port, path, "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA")).status == 403);
  CHECK(request(fixture.port, tile_get(fixture.port, path, cookie, "Sec-Fetch-Site: cross-site\r\n"
                                                                   "Sec-Fetch-Mode: cors\r\n")).status == 403);
  CHECK(request(fixture.port, tile_get(fixture.port, path, cookie, "Sec-Fetch-Site: same-origin\r\n"
                                                                   "Sec-Fetch-Mode: navigate\r\n")).status == 403);
  CHECK(request(fixture.port, tile_get(fixture.port, path, cookie, "Origin: http://attacker.example\r\n"
                                                                   "Sec-Fetch-Site: same-origin\r\n"
                                                                   "Sec-Fetch-Mode: cors\r\n")).status == 403);
  CHECK(fixture.server.stats().tiles_refused == 5);
}

TEST_CASE("a tile unanswered in its time is none for now, and the space's late answer is told so (D298)") {
  Fixture::Options options;
  options.timings.tile = std::chrono::milliseconds(300);
  Fixture fixture(options);
  REQUIRE(fixture.started == StartResult::ok);
  const std::string cookie = fixture.cookie();
  std::mutex mutex;
  std::vector<CommandRef> held;
  fixture.demo->set_on_tile([&](const SpaceEvent& event) {
    std::lock_guard lock(mutex);
    held.push_back(event.reply);  // not answered
  });
  const auto started = std::chrono::steady_clock::now();
  const Reply reply = request(fixture.port, tile_get(fixture.port, "/tiles/demo/isle/image/1/2/0/0", cookie));
  CHECK(reply.status == 204);
  CHECK(std::chrono::steady_clock::now() - started >= std::chrono::milliseconds(250));
  std::lock_guard lock(mutex);
  REQUIRE(held.size() == 1);
  CHECK(fixture.demo->port->answer_tile(held[0], TileStatus::bytes, bytes_of(TileKind::image, 1)) ==
        TileAnswer::too_late);
  CHECK(fixture.demo->port->answer_tile(CommandRef{12345, 9, false}, TileStatus::none, {}) == TileAnswer::refused);
}

TEST_CASE("a wrong length is refused and the request still waits; 8 waiting, the next is 503 (D298, D299)") {
  Fixture fixture;
  REQUIRE(fixture.started == StartResult::ok);
  const std::string cookie = fixture.cookie();
  std::mutex mutex;
  std::vector<SpaceEvent> held;
  fixture.demo->set_on_tile([&](const SpaceEvent& event) {
    std::lock_guard lock(mutex);
    held.push_back(event);
  });
  // Eight requests held, each its own connection.
  std::vector<std::thread> waiting;
  std::atomic<int> answered_200{0};
  for (int i = 0; i < 8; ++i) {
    waiting.emplace_back([&, i] {
      const std::string path = "/tiles/demo/isle/image/1/0/" + std::to_string(i) + "/0";
      if (request(fixture.port, tile_get(fixture.port, path, cookie), 5s).status == 200) {
        answered_200.fetch_add(1);
      }
    });
  }
  REQUIRE(fixture.demo->wait_for([&] {
    std::lock_guard lock(mutex);
    return held.size() == 8;
  }));
  const Reply busy = request(fixture.port, tile_get(fixture.port, "/tiles/demo/isle/image/1/0/0/1", cookie));
  CHECK(busy.status == 503);
  CHECK(busy.field("retry-after") == "1");
  {
    std::lock_guard lock(mutex);
    // A wrong length: refused, and the request still waits for a right one.
    CHECK(fixture.demo->port->answer_tile(held[0].reply, TileStatus::bytes, bytes_of(TileKind::height, 1)) ==
          TileAnswer::refused);
    CHECK(fixture.demo->port->answer_tile(held[0].reply, TileStatus::none, bytes_of(TileKind::image, 1)) ==
          TileAnswer::refused);
    for (const SpaceEvent& e : held) {
      CHECK(fixture.demo->port->answer_tile(e.reply, TileStatus::bytes, bytes_of(TileKind::image, 2)) ==
            TileAnswer::ok);
      CHECK(fixture.demo->port->answer_tile(e.reply, TileStatus::bytes, bytes_of(TileKind::image, 2)) !=
            TileAnswer::ok);  // once
    }
  }
  for (std::thread& t : waiting) {
    t.join();
  }
  CHECK(answered_200.load() == 8);
}

TEST_CASE("the cache holds so many entries at most, a none's among them though it holds no bytes (D320)") {
  Fixture::Options options;
  options.tile_cache_entries = 4;
  Fixture fixture(options);
  REQUIRE(fixture.started == StartResult::ok);
  const std::string cookie = fixture.cookie();
  fixture.demo->set_on_tile([&](const SpaceEvent& event) {
    fixture.demo->port->answer_tile(event.reply, TileStatus::none, {});
  });
  const auto path = [](int x) { return "/tiles/demo/isle/image/1/0/" + std::to_string(x) + "/0"; };
  for (int x = 0; x < 8; ++x) {
    CHECK(request(fixture.port, tile_get(fixture.port, path(x), cookie)).status == 204);
  }
  CHECK(fixture.server.stats().tile_cache_entries == 4);
  CHECK(fixture.server.stats().tile_cache_bytes == 0);
  // The newest four kept; the oldest gone, and its space asked again.
  CHECK(request(fixture.port, tile_get(fixture.port, path(7), cookie)).status == 204);
  CHECK(fixture.server.stats().tiles_cached == 1);
  CHECK(request(fixture.port, tile_get(fixture.port, path(0), cookie)).status == 204);
  CHECK(fixture.server.stats().tiles_cached == 1);
  CHECK(fixture.server.stats().tiles_asked == 9);
  CHECK(fixture.server.stats().tile_cache_entries == 4);
}

TEST_CASE("the map's revision topic published anew empties its tiles from the cache (D299)") {
  Fixture fixture;
  REQUIRE(fixture.started == StartResult::ok);
  const std::string cookie = fixture.cookie();
  fixture.demo->set_on_tile([&](const SpaceEvent& event) {
    fixture.demo->port->answer_tile(event.reply, TileStatus::bytes, bytes_of(event.tile.kind, 3));
  });
  CHECK(request(fixture.port, tile_get(fixture.port, "/tiles/demo/isle/image/1/2/0/0", cookie)).status == 200);
  CHECK(fixture.server.stats().tile_cache_bytes == 262144);
  grace::protocol::State state;
  state.space = "demo";
  state.topic = "isle.revision";
  state.rev = 7;
  state.body = Json{{"rev", 2}, {"name", "The isle"}};
  REQUIRE(fixture.demo->port->publish(grace::protocol::Message{state}));
  REQUIRE(fixture.demo->wait_for([&] { return fixture.server.stats().tile_cache_bytes == 0; }));
  // The same state again changes nothing; a tile kept since stays.
  CHECK(request(fixture.port, tile_get(fixture.port, "/tiles/demo/isle/image/2/2/0/0", cookie)).status == 200);
  REQUIRE(fixture.demo->port->publish(grace::protocol::Message{state}));
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  CHECK(fixture.server.stats().tile_cache_bytes == 262144);
}
