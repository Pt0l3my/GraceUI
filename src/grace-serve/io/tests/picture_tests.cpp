// SPDX-License-Identifier: MIT
// picture_tests.cpp: the picture route (D370) in the server suite: a GET checked as a tile's, its path held to a
// registered space and a picture key before the host's reader is asked, the reader called on the worker, its bytes sent
// as a JPEG with no-store; none, a reader that throws and one that answers too much are 404; at most 8 read at once,
// the ninth told to ask again; and no reader at all, every picture 404. A paired device's is in network_tests.cpp.
#include <doctest/doctest.h>

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "harness.h"

using namespace grace::serve;
using namespace grace::serve::iotest;

namespace {

constexpr std::string_view kFetch = "Sec-Fetch-Site: same-origin\r\nSec-Fetch-Mode: cors\r\nSec-Fetch-Dest: empty\r\n";

std::string picture_get(std::uint16_t port, std::string_view path, std::string_view cookie,
                        std::string_view extra = kFetch) {
  std::string fields(extra);
  if (!cookie.empty()) {
    fields += "Cookie: en_session=" + std::string(cookie) + "\r\n";
  }
  return plain_get(port, path, fields);
}

// The host's reader, as a test keeps it: the calls it took, in order, under a lock.
struct Reader {
  std::mutex mutex;
  std::vector<std::string> calls;
  std::vector<std::string> taken() {
    std::lock_guard lock(mutex);
    return calls;
  }
};

}  // namespace

TEST_CASE("a picture: read on the worker, sent as a JPEG with no-store; none is 404; a bad path is never read (D370)") {
  Reader reader;
  Fixture::Options options;
  options.pictures = [&](std::string_view space, std::string_view key, std::string& out) {
    {
      std::lock_guard lock(reader.mutex);
      reader.calls.push_back(std::string(space) + "/" + std::string(key));
    }
    if (key == "j3.s41") {
      out = "\xFF\xD8 a picture of the harbour light \xFF\xD9";
      return true;
    }
    if (key == "empty") {
      return true;  // true with no bytes: none
    }
    return false;
  };
  Fixture fixture(options);
  REQUIRE(fixture.started == StartResult::ok);
  const std::string cookie = fixture.cookie();
  const Reply kept = request(fixture.port, picture_get(fixture.port, "/api/picture/demo/j3.s41", cookie));
  REQUIRE(kept.status == 200);
  CHECK(kept.body == "\xFF\xD8 a picture of the harbour light \xFF\xD9");
  CHECK(kept.field("content-type") == "image/jpeg");
  CHECK(kept.field("cache-control") == "no-store");
  CHECK(kept.field("x-content-type-options") == "nosniff");
  CHECK(reader.taken() == std::vector<std::string>{"demo/j3.s41"});
  // None kept under a key: 404, as an empty answer is.
  CHECK(request(fixture.port, picture_get(fixture.port, "/api/picture/demo/j3.s42", cookie)).status == 404);
  CHECK(request(fixture.port, picture_get(fixture.port, "/api/picture/demo/empty", cookie)).status == 404);
  CHECK(reader.taken().size() == 3);
  // What is not a registered space's picture key is answered without asking the reader.
  for (const char* path : {"/api/picture/demo/J3.s41", "/api/picture/demo/nul.s1", "/api/picture/demo/j3/s41",
                           "/api/picture/demo/", "/api/picture/demo", "/api/picture/nobody/j3.s41",
                           "/api/picture/con/j3.s41", "/api/picture/../j3.s41", "/api/picture/demo/j3.s41?again=1",
                           "/api/picture/demo/%6A3.s41"}) {
    CAPTURE(path);
    const int status = request(fixture.port, picture_get(fixture.port, path, cookie)).status;
    CHECK((status == 404 || status == 400));  // a path the head parser refuses is 400 before any route
  }
  CHECK(reader.taken().size() == 3);
  const ServerStats stats = fixture.server.stats();
  CHECK(stats.pictures_sent == 1);
  CHECK(stats.pictures_none >= 2);
  CHECK(stats.pictures_reading == 0);
}

TEST_CASE("a picture is refused without the session cookie, across sites and as a page load, and nothing is read") {
  Reader reader;
  Fixture::Options options;
  options.pictures = [&](std::string_view, std::string_view key, std::string& out) {
    std::lock_guard lock(reader.mutex);
    reader.calls.push_back(std::string(key));
    out = "x";
    return true;
  };
  Fixture fixture(options);
  REQUIRE(fixture.started == StartResult::ok);
  const std::string cookie = fixture.cookie();
  CHECK(request(fixture.port, picture_get(fixture.port, "/api/picture/demo/j3.s41", "")).status == 403);
  CHECK(request(fixture.port, picture_get(fixture.port, "/api/picture/demo/j3.s41", "not-the-cookie")).status == 403);
  CHECK(request(fixture.port, picture_get(fixture.port, "/api/picture/demo/j3.s41", cookie,
                                          "Sec-Fetch-Site: cross-site\r\nSec-Fetch-Mode: no-cors\r\n"
                                          "Sec-Fetch-Dest: image\r\n"))
            .status == 403);
  CHECK(request(fixture.port, picture_get(fixture.port, "/api/picture/demo/j3.s41", cookie,
                                          "Sec-Fetch-Site: same-origin\r\nSec-Fetch-Mode: navigate\r\n"
                                          "Sec-Fetch-Dest: document\r\n"))
            .status == 403);
  CHECK(reader.taken().empty());
  CHECK(fixture.server.stats().pictures_refused == 4);
  // An image element's own fetch, same origin, is taken.
  CHECK(request(fixture.port, picture_get(fixture.port, "/api/picture/demo/j3.s41", cookie,
                                          "Sec-Fetch-Site: same-origin\r\nSec-Fetch-Mode: no-cors\r\n"
                                          "Sec-Fetch-Dest: image\r\n"))
            .status == 200);
}

TEST_CASE("a reader that throws, or answers more than 1 MiB, is none; with no reader every picture is 404") {
  Fixture::Options options;
  options.pictures = [](std::string_view, std::string_view key, std::string& out) -> bool {
    if (key == "boom") {
      throw std::runtime_error("the disk went away");
    }
    out.assign(kMaxPictureBytes + (key == "big" ? 1 : 0), 'x');
    return true;
  };
  Fixture fixture(options);
  REQUIRE(fixture.started == StartResult::ok);
  const std::string cookie = fixture.cookie();
  CHECK(request(fixture.port, picture_get(fixture.port, "/api/picture/demo/boom", cookie)).status == 404);
  CHECK(request(fixture.port, picture_get(fixture.port, "/api/picture/demo/big", cookie)).status == 404);
  const Reply whole = request(fixture.port, picture_get(fixture.port, "/api/picture/demo/whole", cookie), 5s);
  CHECK(whole.status == 200);
  CHECK(whole.body.size() == kMaxPictureBytes);
  Fixture none;
  REQUIRE(none.started == StartResult::ok);
  CHECK(request(none.port, picture_get(none.port, "/api/picture/demo/j3.s41", none.cookie())).status == 404);
}

TEST_CASE("at most 8 pictures are read at once; the ninth is told to ask again in a second (D370)") {
  std::mutex mutex;
  std::condition_variable wake;
  bool open = false;
  Fixture::Options options;
  options.pictures = [&](std::string_view, std::string_view, std::string& out) {
    std::unique_lock lock(mutex);
    wake.wait(lock, [&] { return open; });  // the worker held, so that the reads queue behind it
    out = "picture";
    return true;
  };
  Fixture fixture(options);
  REQUIRE(fixture.started == StartResult::ok);
  const std::string cookie = fixture.cookie();
  std::vector<std::thread> threads;
  std::atomic<int> sent{0};
  for (int i = 0; i < 8; ++i) {
    threads.emplace_back([&, i] {
      const std::string path = "/api/picture/demo/s" + std::to_string(i);
      if (request(fixture.port, picture_get(fixture.port, path, cookie), 5s).status == 200) {
        sent.fetch_add(1);
      }
    });
  }
  CHECK(fixture.demo->wait_for([&] { return fixture.server.stats().pictures_reading == 8; }));
  const Reply ninth = request(fixture.port, picture_get(fixture.port, "/api/picture/demo/s8", cookie));
  CHECK(ninth.status == 503);
  CHECK(ninth.field("retry-after") == "1");
  {
    std::lock_guard lock(mutex);
    open = true;
  }
  wake.notify_all();
  for (std::thread& t : threads) {
    t.join();
  }
  CHECK(sent.load() == 8);
  CHECK(fixture.demo->wait_for([&] { return fixture.server.stats().pictures_reading == 0; }));
}
