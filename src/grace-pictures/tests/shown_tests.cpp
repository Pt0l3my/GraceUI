// SPDX-License-Identifier: MIT
// shown_tests.cpp: the kept picture each mod shows in its own panels (proposal 0022, D434): the slots, an ask's course,
// and what a mod is told, once.
#include <doctest/doctest.h>

#include <cstdint>

#include "grace/pictures/shown.h"

using grace::pictures::kShownSlots;
using grace::pictures::Shown;
using grace::pictures::ShownEnd;
using grace::pictures::ShownEvent;
using grace::pictures::ShownJob;

namespace {

// What the mod is told next: `none` for nothing.
ShownEnd told(Shown& shown, std::uint64_t mod, ShownEvent* out = nullptr) {
  ShownEvent event;
  const bool any = shown.take(mod, event);
  CHECK(any == (event.how != ShownEnd::none));
  if (out != nullptr) {
    *out = event;
  }
  return event.how;
}

// The mod's ask read and drawn: answers its serial.
std::uint32_t draw(Shown& shown) {
  ShownJob job;
  REQUIRE(shown.next(job));
  REQUIRE(shown.coming(job.slot, job.serial, 300, 200));
  shown.drawn(job.slot, job.serial);
  return job.serial;
}

}  // namespace

TEST_CASE("an ask is read once, drawn, and told ready once with its size") {
  Shown shown;
  const std::uint32_t slot = shown.ask(7, "mod.one", "j1.p.a", 256);
  REQUIRE(slot < kShownSlots);
  CHECK(shown.slot_of(7) == slot);
  ShownJob job;
  REQUIRE(shown.next(job));
  CHECK(job.slot == slot);
  CHECK(job.id == "mod.one");
  CHECK(job.key == "j1.p.a");
  CHECK(job.side == 256);
  CHECK(shown.wanted(slot) == job.serial);
  ShownJob again;
  CHECK_FALSE(shown.next(again));
  CHECK(shown.drawn(slot, job.serial) == 0);  // not handed over yet
  REQUIRE(shown.coming(slot, job.serial, 256, 144));
  CHECK(shown.on_its_way(slot, job.serial));
  CHECK(shown.drawn(slot, 0) == 0);
  CHECK(told(shown, 7) == ShownEnd::none);
  CHECK(shown.drawn(slot, job.serial) == 7);
  ShownEvent event;
  CHECK(told(shown, 7, &event) == ShownEnd::ready);
  CHECK(event.width == 256);
  CHECK(event.height == 144);
  CHECK(told(shown, 7) == ShownEnd::none);
  CHECK(shown.drawn(slot, job.serial) == 0);
  CHECK(told(shown, 7) == ShownEnd::none);
}

TEST_CASE("a newer ask takes the slot at once, and the older one's end is told to nobody") {
  Shown shown;
  const std::uint32_t slot = shown.ask(7, "mod.one", "a", 512);
  const std::uint32_t first = draw(shown);  // ready, not yet told
  CHECK(shown.ask(7, "mod.one", "b", 512) == slot);
  CHECK(told(shown, 7) == ShownEnd::none);
  CHECK(shown.wanted(slot) != first);
  ShownJob job;
  REQUIRE(shown.next(job));
  CHECK(job.key == "b");
  // Another before its pixels are there: they are let go of.
  shown.ask(7, "mod.one", "c", 512);
  CHECK_FALSE(shown.coming(slot, job.serial, 10, 10));
  CHECK(shown.failed(slot, job.serial, ShownEnd::not_there) == 0);
  CHECK(told(shown, 7) == ShownEnd::none);
  draw(shown);
  CHECK(told(shown, 7) == ShownEnd::ready);
}

TEST_CASE("a picture that is not there, and one let go") {
  Shown shown;
  const std::uint32_t slot = shown.ask(7, "mod.one", "a", 512);
  ShownJob job;
  REQUIRE(shown.next(job));
  CHECK(shown.failed(slot, job.serial, ShownEnd::not_there) == 7);
  CHECK(shown.wanted(slot) == 0);
  CHECK(told(shown, 7) == ShownEnd::not_there);
  shown.ask(7, "mod.one", "a", 512);
  draw(shown);
  shown.let_go(7);
  CHECK(shown.wanted(slot) == 0);
  CHECK(shown.slot_of(7) == slot);  // the slot stays the mod's, and so its texture's id
  CHECK(told(shown, 7) == ShownEnd::none);
}

TEST_CASE("a picture forgotten or turned off has gone if the mod knew it was drawn, and else never came") {
  Shown shown;
  const std::uint32_t slot = shown.ask(7, "mod.one", "j1.p.a", 512);
  CHECK_FALSE(shown.forgotten(7, "j2."));
  CHECK(shown.forgotten(7, "j1."));
  CHECK(told(shown, 7) == ShownEnd::not_there);
  CHECK_FALSE(shown.forgotten(7, ""));  // nothing is shown now
  shown.ask(7, "mod.one", "j1.p.a", 512);
  draw(shown);
  CHECK(told(shown, 7) == ShownEnd::ready);
  CHECK(shown.forgotten(7, ""));
  CHECK(shown.wanted(slot) == 0);
  CHECK(told(shown, 7) == ShownEnd::gone);
  shown.ask(7, "mod.one", "j1.p.a", 512);
  draw(shown);  // drawn, but the mod has not polled yet
  CHECK(shown.forgotten(7, "j1.p.a"));
  CHECK(told(shown, 7) == ShownEnd::not_there);
  shown.ask(7, "mod.one", "k", 512);
  CHECK(shown.turned_off("mod.two") == 0);
  CHECK(shown.turned_off("mod.one") == 7);
  CHECK(told(shown, 7) == ShownEnd::off);
  shown.ask(7, "mod.one", "k", 512);
  draw(shown);
  told(shown, 7);
  CHECK(shown.turned_off("mod.one") == 7);
  CHECK(told(shown, 7) == ShownEnd::gone);
}

TEST_CASE("after the graphics device goes a picture is read and drawn again without a word") {
  Shown shown;
  const std::uint32_t slot = shown.ask(7, "mod.one", "a", 512);
  const std::uint32_t serial = draw(shown);
  CHECK(told(shown, 7) == ShownEnd::ready);
  shown.device_lost();
  CHECK(shown.wanted(slot) == serial);  // the same ask
  CHECK(draw(shown) == serial);
  CHECK(told(shown, 7) == ShownEnd::none);
  // Lost while on its way: told ready once it is drawn at last. Its file gone meanwhile, after it was drawn: gone.
  shown.ask(7, "mod.one", "b", 512);
  ShownJob job;
  REQUIRE(shown.next(job));
  REQUIRE(shown.coming(job.slot, job.serial, 9, 9));
  shown.device_lost();
  CHECK_FALSE(shown.on_its_way(job.slot, job.serial));
  draw(shown);
  CHECK(told(shown, 7) == ShownEnd::ready);
  shown.device_lost();
  REQUIRE(shown.next(job));
  CHECK(shown.failed(job.slot, job.serial, ShownEnd::not_there) == 7);
  CHECK(told(shown, 7) == ShownEnd::gone);
}

TEST_CASE("a few mods at once, each its own slot until it goes") {
  Shown shown;
  for (std::uint64_t mod = 1; mod <= kShownSlots; ++mod) {
    CHECK(shown.ask(mod, "m", "a", 512) == mod - 1);
  }
  CHECK(shown.ask(99, "m", "a", 512) == kShownSlots);
  shown.let_go(2);
  CHECK(shown.ask(99, "m", "a", 512) == kShownSlots);  // let go is not given up
  shown.drop_mod(2);
  CHECK(shown.slot_of(2) == kShownSlots);
  CHECK(told(shown, 2) == ShownEnd::none);
  CHECK(shown.ask(99, "m", "a", 512) == 1);
  CHECK(shown.ask(0, "m", "a", 512) == kShownSlots);
  CHECK_FALSE(shown.forgotten(0, ""));
}
