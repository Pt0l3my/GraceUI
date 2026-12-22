// SPDX-License-Identifier: MIT
// pictures_tests.cpp: a capture's key and crop, its pixels and the picture's size, the queue's answers and order, and a
// mod's store's room and forget (proposal 0021 §3.1 to §3.3, D369).
#include <doctest/doctest.h>

#include <cmath>
#include <limits>
#include <string>

#include "grace/pictures/pictures.h"

using grace::pictures::Ask;
using grace::pictures::Crop;
using grace::pictures::Job;
using grace::pictures::Queue;
using grace::pictures::Store;
using grace::pictures::crop_rect;
using grace::pictures::picture_size;
using grace::pictures::valid_crop;
using grace::pictures::valid_key;
using grace::pictures::valid_prefix;

TEST_CASE("a key is 1 to 64 of a-z, 0-9, '.', '_' and '-', and no device's name") {
  CHECK(valid_key("j3.s41"));
  CHECK(valid_key("a"));
  CHECK(valid_key(std::string(64, 'k')));
  CHECK_FALSE(valid_key(""));
  CHECK_FALSE(valid_key(std::string(65, 'k')));
  CHECK_FALSE(valid_key("J3"));
  CHECK_FALSE(valid_key("a/b"));
  CHECK_FALSE(valid_key("a\\b"));
  CHECK_FALSE(valid_key("a b"));
  CHECK_FALSE(valid_key("."));  // a path's own names (D377)
  CHECK_FALSE(valid_key(".."));
  CHECK(valid_key("..."));
  CHECK_FALSE(valid_key("a:b"));
  CHECK_FALSE(valid_key(std::string("a\0b", 3)));
  for (const char* device : {"con", "prn", "aux", "nul", "com1", "lpt9", "nul.x", "com0.thumb"}) {
    CAPTURE(device);
    CHECK_FALSE(valid_key(device));
  }
  CHECK(valid_key("console"));
  CHECK(valid_key("com10"));
  CHECK(valid_key("x.nul"));
}

TEST_CASE("a prefix may be empty, else is a key's characters") {
  CHECK(valid_prefix(""));
  CHECK(valid_prefix("j3."));
  CHECK(valid_prefix("nul"));  // a prefix names no file
  CHECK_FALSE(valid_prefix("J"));
  CHECK_FALSE(valid_prefix("../"));
  CHECK_FALSE(valid_prefix(std::string(65, 'a')));
}

TEST_CASE("a crop is finite, inside the frame and at least a sixteenth each way") {
  CHECK(valid_crop(Crop{}));
  CHECK(valid_crop(Crop{0.25f, 0.5f, 0.5f, 0.5f}));
  CHECK(valid_crop(Crop{0.9375f, 0.9375f, 0.0625f, 0.0625f}));
  CHECK(valid_crop(Crop{0.3f, 0.3f, 0.7005f, 0.7f}));  // a thousandth's leeway
  CHECK_FALSE(valid_crop(Crop{0.3f, 0.3f, 0.71f, 0.7f}));
  CHECK_FALSE(valid_crop(Crop{-0.01f, 0.0f, 0.5f, 0.5f}));
  CHECK_FALSE(valid_crop(Crop{0.0f, 0.0f, 0.06f, 0.5f}));
  CHECK_FALSE(valid_crop(Crop{0.0f, 0.0f, 0.5f, 0.0f}));
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const float inf = std::numeric_limits<float>::infinity();
  CHECK_FALSE(valid_crop(Crop{nan, 0.0f, 0.5f, 0.5f}));
  CHECK_FALSE(valid_crop(Crop{0.0f, 0.0f, inf, 0.5f}));
}

TEST_CASE("a crop's pixels are rounded, held to the frame and never empty") {
  const auto r = crop_rect(Crop{0.25f, 0.5f, 0.5f, 0.5f}, 1920, 1080);
  CHECK(r.x == 480);
  CHECK(r.y == 540);
  CHECK(r.w == 960);
  CHECK(r.h == 540);
  const auto whole = crop_rect(Crop{}, 3840, 2160);
  CHECK(whole.x == 0);
  CHECK(whole.w == 3840);
  CHECK(whole.h == 2160);
  const auto leeway = crop_rect(Crop{0.3f, 0.3f, 0.7005f, 0.7f}, 1000, 1000);
  CHECK(leeway.x + leeway.w == 1000);  // held to the frame
  const auto tiny = crop_rect(Crop{0.9999f, 0.0f, 0.0625f, 0.0625f}, 4, 4);
  CHECK(tiny.x == 3);
  CHECK(tiny.w == 1);
  CHECK(crop_rect(Crop{}, 0, 1080).w == 0);
}

TEST_CASE("the picture's longer side is 512 at most") {
  auto s = picture_size(1920, 1080);
  CHECK(s.w == 512);
  CHECK(s.h == 288);
  s = picture_size(1080, 1920);
  CHECK(s.w == 288);
  s = picture_size(400, 300);  // never enlarged
  CHECK(s.w == 400);
  CHECK(s.h == 300);
  s = picture_size(16384, 10);
  CHECK(s.w == 512);
  CHECK(s.h == 1);  // at least one
  s = picture_size(3840, 2160);
  CHECK(s.h == 288);
  CHECK(picture_size(0, 5).w == 0);
}

TEST_CASE("the queue answers at once: a mod's one in flight and two waiting, then busy") {
  Queue q;
  std::uint64_t t1 = 0;
  std::uint64_t t2 = 0;
  std::uint64_t t3 = 0;
  std::uint64_t t4 = 0;
  CHECK(q.ask(7, "a", nullptr, t1) == Ask::ok);
  CHECK(t1 == 1);
  Job job;
  REQUIRE(q.start(job));
  CHECK(job.ticket == t1);
  CHECK_FALSE(job.cropped);
  CHECK(q.ask(7, "b", nullptr, t2) == Ask::ok);
  CHECK(q.ask(7, "c", nullptr, t3) == Ask::ok);
  CHECK(q.ask(7, "d", nullptr, t4) == Ask::busy);
  CHECK(t4 == 0);
  // Another mod's is its own.
  std::uint64_t other = 0;
  CHECK(q.ask(9, "a", nullptr, other) == Ask::ok);
  CHECK_FALSE(q.start(job));  // one in flight at a time
  CHECK_FALSE(q.finish(t2));  // not the one in flight
  CHECK(q.finish(t1));
  CHECK_FALSE(q.finish(t1));
  REQUIRE(q.start(job));
  CHECK(job.ticket == t2);  // the oldest waiting, of any mod
  CHECK(q.ask(7, "d", nullptr, t4) == Ask::ok);  // b in flight, c waiting: room for one more
  CHECK(q.ask(7, "e", nullptr, t4) == Ask::busy);
  CHECK(q.finish(t2));
  CHECK(q.ask(7, "e", nullptr, t4) == Ask::ok);  // c and d waiting, none of 7's in flight: three may wait
  CHECK(q.ask(7, "f", nullptr, t4) == Ask::busy);
}

TEST_CASE("a bad key or crop is refused, and takes no ticket") {
  Queue q;
  std::uint64_t t = 99;
  CHECK(q.ask(1, "NO", nullptr, t) == Ask::refused);
  CHECK(t == 0);
  const Crop thin{0.0f, 0.0f, 0.01f, 1.0f};
  CHECK(q.ask(1, "ok", &thin, t) == Ask::refused);
  const Crop box{0.5f, 0.25f, 0.25f, 0.5f};
  CHECK(q.ask(1, "ok", &box, t) == Ask::ok);
  CHECK(t == 1);  // the refused took none
  Job job;
  REQUIRE(q.start(job));
  CHECK(job.cropped);
  CHECK(job.crop.x == 0.5f);
  CHECK(job.key == "ok");
}

TEST_CASE("a mod gone drops its waiting captures; one in flight runs to its end") {
  Queue q;
  std::uint64_t t = 0;
  REQUIRE(q.ask(1, "a", nullptr, t) == Ask::ok);
  REQUIRE(q.ask(1, "b", nullptr, t) == Ask::ok);
  REQUIRE(q.ask(2, "c", nullptr, t) == Ask::ok);
  Job job;
  REQUIRE(q.start(job));
  q.drop_mod(1);
  CHECK(q.waiting() == 1);
  CHECK(q.in_flight());
  CHECK(q.flight().mod == 1);
  CHECK(q.finish(job.ticket));
  REQUIRE(q.start(job));
  CHECK(job.mod == 2);
}

TEST_CASE("a store counts its bytes, replaces a key's, and forgets by prefix") {
  Store s;
  s.put("j3.s1", 100);
  s.put("j3.s2", 200);
  s.put("j30.s1", 50);
  s.put("j4.s1", 25);
  CHECK(s.bytes() == 375);
  s.put("j3.s1", 120);  // replaced
  CHECK(s.bytes() == 395);
  CHECK(s.count() == 4);
  const auto gone = s.forget("j3.");
  REQUIRE(gone.size() == 2);
  CHECK(gone[0] == "j3.s1");
  CHECK(gone[1] == "j3.s2");
  CHECK(s.has("j30.s1"));  // "j3." is not "j30."'s prefix
  CHECK(s.bytes() == 75);
  CHECK(s.forget("zz").empty());
  CHECK(s.forget("").size() == 2);
  CHECK(s.bytes() == 0);
  CHECK(s.count() == 0);
}

TEST_CASE("a store drops one key alone, not the keys it is a prefix of") {
  Store s;
  s.put("j3.s4", 10);
  s.put("j3.s41", 20);
  CHECK(s.drop("j3.s4"));
  CHECK_FALSE(s.has("j3.s4"));
  CHECK(s.has("j3.s41"));
  CHECK(s.bytes() == 20);
  CHECK_FALSE(s.drop("j3.s4"));
  CHECK(s.count() == 1);
}

TEST_CASE("a store stamps each picture anew at every put, never again a number it gave (G47)") {
  Store s;
  CHECK(s.stamp("j3.s1") == 0);
  s.put("j3.s1", 10);
  s.put("j3.s2", 10);
  const std::uint64_t first = s.stamp("j3.s1");
  CHECK(first != 0);
  CHECK(s.stamp("j3.s2") != first);
  s.put("j3.s1", 12);  // captured again: a new stamp
  CHECK(s.stamp("j3.s1") > s.stamp("j3.s2"));
  const std::uint64_t again = s.stamp("j3.s1");
  s.forget("j3.s1");
  CHECK(s.stamp("j3.s1") == 0);
  s.put("j3.s1", 12);  // forgotten, then taken once more: never its earlier stamp
  CHECK(s.stamp("j3.s1") > again);
  CHECK(s.drop("j3.s2"));
  CHECK(s.stamp("j3.s2") == 0);
}

TEST_CASE("a store past 256 MiB is full until some are forgotten") {
  Store s;
  s.put("a", grace::pictures::kStoreLimit - 1);
  CHECK_FALSE(s.full());
  s.put("b", 1);
  CHECK(s.full());
  s.forget("b");
  CHECK_FALSE(s.full());
}

TEST_CASE("results not yet told count against the mod's three") {
  Queue q;
  std::uint64_t t = 0;
  CHECK(q.ask(4, "a", nullptr, t, 2) == Ask::ok);
  CHECK(q.count_of(4) == 1);
  CHECK(q.ask(4, "b", nullptr, t, 2) == Ask::busy);
  CHECK(q.ask(4, "b", nullptr, t, 1) == Ask::ok);
}

TEST_CASE("forget drops the waiting captures under its prefix, and names them") {
  Queue q;
  std::uint64_t t1 = 0;
  std::uint64_t t2 = 0;
  std::uint64_t t3 = 0;
  REQUIRE(q.ask(1, "j3.s1", nullptr, t1) == Ask::ok);
  REQUIRE(q.ask(1, "j3.s2", nullptr, t2) == Ask::ok);
  REQUIRE(q.ask(1, "j4.s1", nullptr, t3) == Ask::ok);
  std::uint64_t other = 0;
  REQUIRE(q.ask(2, "j3.s9", nullptr, other) == Ask::ok);
  const auto dropped = q.drop_prefix(1, "j3.");
  REQUIRE(dropped.size() == 2);
  CHECK(dropped[0] == t1);
  CHECK(dropped[1] == t2);
  CHECK(q.waiting() == 2);  // j4.s1, and the other mod's
  CHECK(q.drop_prefix(1, "").size() == 1);
}

TEST_CASE("a capture for its bytes (ABI 1.18, D373): its side checked, no key, never dropped by a forget") {
  std::uint32_t side = 0;
  CHECK(grace::pictures::bytes_side(0, side));
  CHECK(side == 1280);  // none given: a vision model's default
  CHECK(grace::pictures::bytes_side(2048, side));
  CHECK(side == 2048);
  CHECK_FALSE(grace::pictures::bytes_side(63, side));
  CHECK_FALSE(grace::pictures::bytes_side(2049, side));
  const auto size = grace::pictures::picture_size(1920, 1080, 1280);
  CHECK(size.w == 1280);
  CHECK(size.h == 720);
  CHECK(grace::pictures::picture_size(800, 600, 1280).w == 800);  // never scaled up
  Queue q;
  std::uint64_t t = 0;
  CHECK(q.ask_bytes(7, 1280, nullptr, t) == Ask::ok);
  const std::uint64_t bytes_ticket = t;
  CHECK(q.ask(7, "j3.s1", nullptr, t) == Ask::ok);
  CHECK(q.ask_bytes(7, 1280, nullptr, t, 1) == Ask::busy);  // two waiting and one held: three
  CHECK(q.ask_bytes(8, 40, nullptr, t) == Ask::refused);
  grace::pictures::Crop bad;
  bad.w = 0.01f;
  CHECK(q.ask_bytes(8, 1280, &bad, t) == Ask::refused);
  CHECK(q.drop_prefix(7, "").size() == 1);  // the kept picture's waiting capture alone
  grace::pictures::Job job;
  REQUIRE(q.start(job));
  CHECK(job.ticket == bytes_ticket);
  CHECK(job.bytes);
  CHECK(job.key.empty());
  CHECK(job.side == 1280);
}

TEST_CASE("bytes held for their mod: taken once, a buffer too small told their length, let go after 10 s") {
  grace::pictures::Held held;
  held.put(7, 3, std::vector<std::uint8_t>{1, 2, 3, 4}, 1000);
  held.put(8, 4, std::vector<std::uint8_t>{9}, 1000);
  std::uint8_t buffer[8] = {};
  std::size_t length = 0;
  CHECK(held.take(8, 3, buffer, sizeof buffer, length) == grace::pictures::Take::none);  // another mod's ticket
  CHECK(held.take(7, 3, buffer, 2, length) == grace::pictures::Take::too_small);
  CHECK(length == 4);
  CHECK(held.count_of(7) == 1);  // kept
  CHECK(held.holds(7, 3));
  CHECK_FALSE(held.holds(8, 3));
  CHECK(held.take(7, 3, buffer, sizeof buffer, length) == grace::pictures::Take::ok);
  CHECK(length == 4);
  CHECK(buffer[3] == 4);
  CHECK(held.take(7, 3, buffer, sizeof buffer, length) == grace::pictures::Take::none);  // once
  CHECK(held.expire(10999) == 0);
  CHECK(held.expire(11000) == 1);
  CHECK(held.count() == 0);
  held.put(7, 5, std::vector<std::uint8_t>{1}, 0);
  held.drop_mod(7);
  CHECK(held.count() == 0);
}

