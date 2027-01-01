// The input holder (holder.h): its answers, the one close routine from every exit path, and the player's exit.
#include <doctest/doctest.h>

#include <algorithm>
#include <atomic>
#include <thread>
#include <vector>

#include "grace/input/holder.h"

namespace {

using namespace grace::input;

constexpr Conditions kReady{true, false, false, false};
constexpr std::int64_t kStart = 100000;  // the tests' clock starts well after zero, as GetTickCount64's does

}  // namespace

TEST_CASE("request_input: granted, then refused naming the holder") {
  Capture capture;
  const Request first = capture.request(7, Kind::panel, want_all, kReady, kStart);
  REQUIRE(first.answer == Answer::granted);
  CHECK(first.holder.owner == 7);
  CHECK(first.holder.kind == Kind::panel);
  CHECK(first.holder.phase == Phase::active);
  CHECK(first.holder.generation == 1);

  const Request second = capture.request(9, Kind::menu, want_all, kReady, kStart + 1);
  CHECK(second.answer == Answer::refused);
  CHECK(second.holder.owner == 7);  // refused names the holder: its owner and its kind
  CHECK(second.holder.kind == Kind::panel);
  CHECK(capture.holder() == first.holder);  // nothing deposed it

  // The holder asking again for the same kind is told it holds input; for another kind it is refused like anyone.
  const Request again = capture.request(7, Kind::panel, want_all, kReady, kStart + 2);
  CHECK(again.answer == Answer::granted);
  CHECK(again.holder == first.holder);
  CHECK(capture.request(7, Kind::modal, want_all, kReady, kStart + 3).answer == Answer::refused);
}

TEST_CASE("request_input: not_now with its reason, and nothing queued behind it") {
  Capture capture;
  Request answer = capture.request(1, Kind::menu, want_all, Conditions{}, kStart);
  CHECK(answer.answer == Answer::not_now);
  CHECK(answer.why == NotNow::not_ready);
  answer = capture.request(1, Kind::menu, want_all, Conditions{true, true, false, false}, kStart);
  CHECK(answer.why == NotNow::danger);
  answer = capture.request(1, Kind::menu, want_all, Conditions{true, false, true, false}, kStart);
  CHECK(answer.why == NotNow::loading);
  answer = capture.request(1, Kind::menu, want_all, Conditions{true, false, false, true}, kStart);
  CHECK(answer.why == NotNow::game_menu);
  answer = capture.request(1, Kind::none, want_all, kReady, kStart);
  CHECK(answer.why == NotNow::invalid);
  answer = capture.request(1, Kind::panel, 0, kReady, kStart);
  CHECK(answer.why == NotNow::invalid);
  CHECK_FALSE(capture.holder().holds());  // a not_now leaves no holder and no request waiting
  CHECK(capture.request(1, Kind::menu, want_all, kReady, kStart).answer == Answer::granted);
}

TEST_CASE("a holder is refused to everyone, whatever the conditions") {
  Capture capture;
  REQUIRE(capture.request(3, Kind::panel, want_keyboard, kReady, kStart).answer == Answer::granted);
  const Request answer = capture.request(4, Kind::modal, want_all, Conditions{false, true, true, true}, kStart);
  CHECK(answer.answer == Answer::refused);
  CHECK(answer.holder.owner == 3);
}

TEST_CASE("release: only the holder's own ends it") {
  Capture capture;
  REQUIRE(capture.request(5, Kind::panel, want_all, kReady, kStart).answer == Answer::granted);
  CHECK_FALSE(capture.release(6, kStart + 10));
  CHECK(capture.holder().holds());
  CHECK(capture.release(5, kStart + 20));
  CHECK_FALSE(capture.holder().holds());
  CHECK(capture.last_close().why == Closed::released);
  CHECK(capture.last_close().holder.owner == 5);
  CHECK(capture.closes() == 1);
  CHECK(capture.closed_at() == kStart + 20);
  CHECK_FALSE(capture.release(5, kStart + 30));  // already ended
  CHECK(capture.closes() == 1);
}

TEST_CASE("the one close routine, from every exit path") {
  const Closed paths[] = {Closed::released, Closed::menu_key,   Closed::danger, Closed::loading,
                          Closed::focus_lost, Closed::no_render, Closed::fault,  Closed::player};
  for (const Kind kind : {Kind::menu, Kind::panel, Kind::modal}) {
    Capture capture;
    std::uint64_t closes = 0;
    for (const Closed why : paths) {
      CAPTURE(static_cast<int>(why));
      CAPTURE(static_cast<int>(kind));
      const Request granted = capture.request(2, kind, want_all, kReady, kStart);
      REQUIRE(granted.answer == Answer::granted);
      const Holder closed = capture.close(why, kStart + 5);
      CHECK(closed.generation == granted.holder.generation);
      CHECK(closed.kind == kind);
      CHECK_FALSE(capture.holder().holds());
      CHECK(capture.last_close().why == why);
      CHECK(capture.last_close().holder.generation == granted.holder.generation);
      CHECK(capture.closes() == ++closes);
      CHECK(capture.closes_by(kind, why) == 1);  // counted by its kind and its way out (D339)
      // A second close of the same holder does nothing: one close per holder, whoever asks first.
      CHECK_FALSE(capture.close(Closed::fault, kStart + 6).holds());
      CHECK(capture.closes() == closes);
      CHECK(capture.last_close().why == why);
    }
    // Every way out once for this kind, and nothing for the others; the fault the second closes asked for, once.
    for (const Kind other : {Kind::menu, Kind::panel, Kind::modal}) {
      for (const Closed why : paths) {
        CAPTURE(static_cast<int>(other));
        CAPTURE(static_cast<int>(why));
        CHECK(capture.closes_by(other, why) == (other == kind ? 1u : 0u));
      }
    }
    CHECK(capture.closes_by(kind, Closed::none) == 0);
    CHECK(capture.closes_by(static_cast<Kind>(9), Closed::released) == 0);  // out of range: none
  }
}

TEST_CASE("a close aimed at an earlier holder leaves the new one alone") {
  Capture capture;
  const Request first = capture.request(1, Kind::panel, want_all, kReady, kStart);
  capture.close(Closed::released, kStart + 1);
  const Request second = capture.request(2, Kind::panel, want_all, kReady, kStart + 2);
  REQUIRE(second.answer == Answer::granted);
  CHECK(second.holder.generation == first.holder.generation + 1);
  CHECK_FALSE(capture.close(Closed::no_render, kStart + 3, first.holder.generation).holds());
  CHECK(capture.holder().owner == 2);
  CHECK(capture.close(Closed::no_render, kStart + 3, second.holder.generation).holds());
}

TEST_CASE("the menu key: opens with no holder, closes the menu, warns before the player's exit") {
  Capture capture;
  CHECK(capture.menu_key(kStart) == MenuKey::open_menu);

  REQUIRE(capture.request(1, Kind::menu, want_all, kReady, kStart).answer == Answer::granted);
  CHECK(capture.menu_key(kStart + 100) == MenuKey::closed_menu);
  CHECK(capture.last_close().why == Closed::menu_key);

  // Another holder: the first press says "‹Mod› has the controls"; a second within 2 s is the player's exit.
  REQUIRE(capture.request(8, Kind::panel, want_all, kReady, kStart + 200).answer == Answer::granted);
  CHECK(capture.menu_key(kStart + 300) == MenuKey::notice);
  CHECK(capture.notices() == 1);
  CHECK(capture.holder().holds());
  CHECK(capture.menu_key(kStart + 300 + 2000) == MenuKey::player_exit);
  CHECK(capture.last_close().why == Closed::player);
  CHECK(capture.last_close().holder.owner == 8);
}

TEST_CASE("the menu key: a second press after 2 s, or after another holder's notice, warns again") {
  Capture capture;
  REQUIRE(capture.request(8, Kind::modal, want_all, kReady, kStart).answer == Answer::granted);
  CHECK(capture.menu_key(kStart + 10) == MenuKey::notice);
  CHECK(capture.menu_key(kStart + 10 + 2001) == MenuKey::notice);
  CHECK(capture.holder().holds());
  CHECK(capture.notices() == 2);
  capture.close(Closed::released, kStart + 3000);
  REQUIRE(capture.request(9, Kind::panel, want_all, kReady, kStart + 3001).answer == Answer::granted);
  CHECK(capture.menu_key(kStart + 3002) == MenuKey::notice);  // the last holder's notice does not count
  CHECK(capture.holder().owner == 9);
}

TEST_CASE("the player's exit: Escape held 1 s while a holder has input, from either source") {
  for (const Source source : {Source::messages, Source::direct_input}) {
    Capture capture;
    REQUIRE(capture.request(4, Kind::panel, want_all, kReady, kStart).answer == Answer::granted);
    capture.rendered(kStart);
    capture.escape(source, true, kStart + 100);
    capture.escape(source, true, kStart + 600);  // still down: the first time stands
    capture.rendered(kStart + 1000);
    CHECK_FALSE(capture.tick(kStart + 1099).holds());
    const Holder closed = capture.tick(kStart + 1100);
    CHECK(closed.owner == 4);
    CHECK(capture.last_close().why == Closed::player);
  }
}

TEST_CASE("the player's exit: a short press, or one released, is not an exit") {
  Capture capture;
  REQUIRE(capture.request(4, Kind::panel, want_all, kReady, kStart).answer == Answer::granted);
  capture.escape(Source::messages, true, kStart + 100);
  capture.escape(Source::messages, false, kStart + 300);
  capture.rendered(kStart + 2000);
  CHECK_FALSE(capture.tick(kStart + 2000).holds());
  // The other source's own press counts on its own.
  capture.escape(Source::direct_input, true, kStart + 2100);
  capture.rendered(kStart + 3000);
  CHECK_FALSE(capture.tick(kStart + 3000).holds());
  CHECK(capture.tick(kStart + 3100).holds());
}

TEST_CASE("the player's exit counts only the time the holder has had input") {
  Capture capture;
  capture.escape(Source::messages, true, kStart);  // Escape already down, as the game's own menu opens
  REQUIRE(capture.request(4, Kind::panel, want_all, kReady, kStart + 5000).answer == Answer::granted);
  capture.rendered(kStart + 5900);
  CHECK_FALSE(capture.tick(kStart + 5900).holds());
  CHECK(capture.tick(kStart + 6000).holds());
}

TEST_CASE("the watchdog: 2 s without an overlay frame ends the holder") {
  Capture capture;
  REQUIRE(capture.request(4, Kind::menu, want_all, kReady, kStart).answer == Answer::granted);
  capture.rendered(kStart + 500);
  CHECK_FALSE(capture.tick(kStart + 2500).holds());
  const Holder closed = capture.tick(kStart + 2501);
  CHECK(closed.owner == 4);
  CHECK(capture.last_close().why == Closed::no_render);
  CHECK_FALSE(capture.tick(kStart + 9000).holds());  // nobody to close
}

TEST_CASE("one holder at a time, whatever the threads do (ThreadSanitizer)") {
  // Four threads ask, release and close at once. Each grant must have taken input from nobody: then every grant has a
  // generation of its own, one more than the last, and every close ended exactly one holder.
  Capture capture;
  std::atomic<bool> go{false};
  std::atomic<int> closed{0};
  std::vector<std::vector<std::uint32_t>> grants(4);
  std::vector<std::thread> threads;
  for (int t = 0; t < 4; ++t) {
    threads.emplace_back([&, t] {
      const auto owner = static_cast<std::uint16_t>(t + 1);
      while (!go.load()) {
      }
      for (int i = 0; i < 2000; ++i) {
        const Request answer = capture.request(owner, Kind::panel, want_all, kReady, kStart);
        if (answer.answer == Answer::granted) {
          if (grants[t].empty() || grants[t].back() != answer.holder.generation) {
            grants[t].push_back(answer.holder.generation);
          }
          if (capture.release(owner, kStart)) {
            closed.fetch_add(1);
          }
        } else if (i % 7 == 0 && capture.close(Closed::fault, kStart).holds()) {
          closed.fetch_add(1);
        }
      }
    });
  }
  go.store(true);
  for (std::thread& thread : threads) {
    thread.join();
  }
  std::vector<std::uint32_t> all;
  for (const std::vector<std::uint32_t>& own : grants) {
    all.insert(all.end(), own.begin(), own.end());
  }
  std::sort(all.begin(), all.end());
  CHECK(std::adjacent_find(all.begin(), all.end()) == all.end());
  REQUIRE_FALSE(all.empty());
  CHECK(all.back() == all.size());  // generations 1 to n, each granted once
  CHECK(capture.holder().generation == all.size());
  CHECK(static_cast<std::uint64_t>(closed.load()) == capture.closes());
  CHECK(capture.closes() <= all.size());
}

// ---- The providers' claims against a request on another thread (D143, invariant 9).

namespace {

// A world of claims as the host keeps it: one word other threads write, read by the conditions' reader.
struct World {
  // Mutable: the reader is handed the world as a const context, and its first read may act as a writer.
  mutable std::atomic<bool> danger{false};
  mutable std::atomic<bool> loading{false};
  mutable std::atomic<bool> off{false};
  // A writer that runs inside the request's first read, after it has read the conditions and before its grant: the
  // interleaving the review found (a claim and its settle() between a request's read and its compare-and-swap).
  Capture* capture = nullptr;
  mutable std::atomic<int> reads{0};
  bool claim_during_first_read = false;
  bool off_during_first_read = false;
  mutable Holder settled{};
};

Conditions read_world(const void* context) noexcept {
  const World* world = static_cast<const World*>(context);
  Conditions conditions;
  conditions.ready = true;
  conditions.danger = world->danger.load();
  conditions.loading = world->loading.load();
  conditions.off = world->off.load();
  if (world->reads.fetch_add(1) == 0 && (world->claim_during_first_read || world->off_during_first_read)) {
    (world->off_during_first_read ? world->off : world->danger).store(true);
    world->settled = world->capture->settle(&read_world, world, kStart);  // finds nobody to end yet
  }
  return conditions;
}

}  // namespace

TEST_CASE("a danger claim made between a request's read and its grant ends the new holder at once") {
  Capture capture;
  World world;
  world.capture = &capture;
  world.claim_during_first_read = true;
  const Request answer = capture.request(3, Kind::panel, want_all, &read_world, &world, kStart);
  CHECK_FALSE(world.settled.holds());  // the provider's own settle() came before the grant: it found no holder
  CHECK(answer.answer == Answer::not_now);
  CHECK(answer.why == NotNow::danger);
  CHECK(answer.holder.holds());  // the holder the second read ended
  CHECK(answer.holder.owner == 3);
  CHECK_FALSE(capture.holder().holds());
  CHECK(capture.last_close().why == Closed::danger);
  // The claim stands: the next request is not granted either.
  CHECK(capture.request(3, Kind::panel, want_all, &read_world, &world, kStart).why == NotNow::danger);
}

TEST_CASE("input turned off between a request's read and its grant ends the new holder (fault)") {
  Capture capture;
  World world;
  world.capture = &capture;
  world.off_during_first_read = true;
  const Request answer = capture.request(3, Kind::modal, want_all, &read_world, &world, kStart);
  CHECK(answer.answer == Answer::not_now);
  CHECK(answer.why == NotNow::not_ready);
  CHECK_FALSE(capture.holder().holds());
  CHECK(capture.last_close().why == Closed::fault);
}

TEST_CASE("settle: the newest claims decide, whatever order the writers' settle() calls come in") {
  Capture capture;
  World world;
  REQUIRE(capture.request(5, Kind::panel, want_all, &read_world, &world, kStart).answer == Answer::granted);
  // A provider that cleared its claims settles late, after another claimed danger: the claim is what is read.
  world.danger.store(true);
  const Holder ended = capture.settle(&read_world, &world, kStart);
  CHECK(ended.owner == 5);
  CHECK(capture.last_close().why == Closed::danger);
  CHECK_FALSE(capture.settle(&read_world, &world, kStart).holds());  // nobody left; the claim stays
  CHECK(capture.request(5, Kind::panel, want_all, &read_world, &world, kStart).why == NotNow::danger);
  world.danger.store(false);
  CHECK_FALSE(capture.settle(&read_world, &world, kStart).holds());  // no claim: nothing ends
  world.loading.store(true);
  CHECK(capture.request(5, Kind::panel, want_all, &read_world, &world, kStart).why == NotNow::loading);
  world.loading.store(false);
  const Request granted = capture.request(5, Kind::panel, want_all, &read_world, &world, kStart);
  CHECK(granted.answer == Answer::granted);
  world.loading.store(true);
  CHECK(capture.settle(&read_world, &world, kStart).generation == granted.holder.generation);
  CHECK(capture.last_close().why == Closed::loading);
}

TEST_CASE("no holder outlives a danger claim, whatever the threads do (ThreadSanitizer)") {
  // One thread asks for input while another claims danger and settles, many times over: once both are done, a claim
  // of danger stands, so no holder may remain.
  for (int round = 0; round < 2000; ++round) {
    Capture capture;
    World world;
    std::atomic<int> ready{0};
    std::thread asker([&] {
      ready.fetch_add(1);
      while (ready.load() < 2) {
      }
      (void)capture.request(1, Kind::panel, want_all, &read_world, &world, kStart);
    });
    std::thread provider([&] {
      ready.fetch_add(1);
      while (ready.load() < 2) {
      }
      world.danger.store(true);
      (void)capture.settle(&read_world, &world, kStart);
    });
    asker.join();
    provider.join();
    REQUIRE_FALSE(capture.holder().holds());
  }
}

TEST_CASE("set_wants: the holder drops and takes back a device without ending its hold (D374)") {
  Capture capture;
  const Request granted = capture.request(7, Kind::panel, want_keyboard | want_mouse, kReady, kStart);
  REQUIRE(granted.answer == Answer::granted);
  CHECK(capture.releases(want_mouse) == 0);
  CHECK(capture.taken_at() == kStart);

  // Ctrl held: the mouse goes back to the game, the keyboard stays the holder's.
  const Holder dropped = capture.set_wants(7, want_keyboard, kStart + 10);
  CHECK(dropped.phase == Phase::active);
  CHECK(dropped.generation == granted.holder.generation);  // the same hold
  CHECK(dropped.wants == want_keyboard);
  CHECK(capture.holder() == dropped);
  CHECK_FALSE(capture.holder().takes(want_mouse));
  CHECK(capture.releases(want_mouse) == 1);  // the mouse's release, counted for its masks
  CHECK(capture.released_at(want_mouse) == kStart + 10);
  CHECK(capture.releases(want_keyboard) == 0);  // the keyboard was never let go
  CHECK(capture.releases(want_pad) == 0);
  CHECK(capture.closes() == 0);
  CHECK(capture.changes() == 1);
  CHECK(capture.taken_at() == kStart);  // nothing taken

  // Ctrl released: the mouse is the holder's again, from now.
  const Holder taken = capture.set_wants(7, want_keyboard | want_mouse, kStart + 20);
  CHECK(taken.wants == (want_keyboard | want_mouse));
  CHECK(taken.generation == granted.holder.generation);
  CHECK(capture.holder().takes(want_mouse));
  CHECK(capture.releases(want_mouse) == 1);
  CHECK(capture.taken_at() == kStart + 20);
  CHECK(capture.changes() == 2);

  // The same wants again change nothing; a pad it never asked for may be taken as well.
  CHECK(capture.set_wants(7, want_keyboard | want_mouse, kStart + 30) == taken);
  CHECK(capture.changes() == 2);
  CHECK(capture.set_wants(7, want_all, kStart + 31).takes(want_pad));

  // Its close lets go of what it holds then, each device counted once.
  capture.set_wants(7, want_keyboard | want_pad, kStart + 40);
  CHECK(capture.releases(want_mouse) == 2);
  REQUIRE(capture.release(7, kStart + 50));
  CHECK(capture.releases(want_keyboard) == 1);
  CHECK(capture.releases(want_pad) == 1);
  CHECK(capture.releases(want_mouse) == 2);  // dropped before the close: not let go twice
  CHECK(capture.released_at(want_keyboard) == kStart + 50);
  CHECK(capture.closes() == 1);
}

TEST_CASE("set_wants: refused, changing nothing, but to the holder and for a real set of devices") {
  Capture capture;
  CHECK_FALSE(capture.set_wants(7, want_keyboard, kStart).holds());  // nobody holds input
  REQUIRE(capture.request(7, Kind::panel, want_all, kReady, kStart).answer == Answer::granted);
  const Holder holder = capture.holder();
  CHECK_FALSE(capture.set_wants(9, want_keyboard, kStart + 1).holds());  // not the holder
  CHECK_FALSE(capture.set_wants(7, 0, kStart + 1).holds());              // nothing: release_input ends a hold
  CHECK_FALSE(capture.set_wants(7, 8, kStart + 1).holds());              // a device GraceUI does not know
  CHECK_FALSE(capture.set_wants(7, want_mouse | 16, kStart + 1).holds());
  CHECK(capture.holder() == holder);
  CHECK(capture.changes() == 0);
  for (const std::uint8_t device : {std::uint8_t{want_keyboard}, std::uint8_t{want_mouse}, std::uint8_t{want_pad}}) {
    CHECK(capture.releases(device) == 0);
  }
  CHECK(capture.releases(want_all) == 0);  // not one device: no count
  capture.close(Closed::danger, kStart + 2);
  CHECK_FALSE(capture.set_wants(7, want_keyboard, kStart + 3).holds());  // ended: nothing to change
  CHECK(capture.changes() == 0);
}

TEST_CASE("set_wants and the close routine on two threads: every release counted once (ThreadSanitizer)") {
  constexpr int kRounds = 400;
  Capture capture;
  std::atomic<bool> stop{false};
  std::uint64_t holders = 0;
  std::thread changer([&] {
    std::uint8_t wants = want_keyboard;
    while (!stop.load(std::memory_order_acquire)) {
      capture.set_wants(1, wants, kStart);
      wants = wants == want_keyboard ? std::uint8_t{want_keyboard | want_mouse} : std::uint8_t{want_keyboard};
    }
  });
  for (int round = 0; round < kRounds; ++round) {
    if (capture.request(1, Kind::panel, want_keyboard | want_mouse, kReady, kStart).answer == Answer::granted) {
      ++holders;
    }
    capture.close(Closed::released, kStart);
  }
  stop.store(true, std::memory_order_release);
  changer.join();
  // The keyboard is never dropped: let go once per holder, at its close. Each holder let go of the mouse at least once,
  // by a drop or at its close (a drop whose swap was lost may count once more, which arms nothing).
  CHECK(capture.releases(want_keyboard) == holders);
  CHECK(capture.releases(want_mouse) >= holders);
  CHECK(capture.closes() == holders);
  CHECK_FALSE(capture.holder().holds());
}

namespace {

struct Claims {
  bool danger = false;
  bool loading = false;
  bool game_menu = false;
  bool ready = true;
  mutable int reads = 0;
  int danger_from_read = 0;  // 0: never; n: the nth read onwards reports danger
};

Conditions read_claims(const void* context) noexcept {
  const Claims* claims = static_cast<const Claims*>(context);
  ++claims->reads;
  Conditions conditions;
  conditions.ready = claims->ready;
  conditions.danger = claims->danger || (claims->danger_from_read != 0 && claims->reads >= claims->danger_from_read);
  conditions.loading = claims->loading;
  conditions.game_menu = claims->game_menu;
  return conditions;
}

}  // namespace

TEST_CASE("hand_to_menu: the holder's input goes to the menu in one step, its devices masked (D375)") {
  Capture capture;
  Claims claims;
  const Request granted = capture.request(3, Kind::panel, want_keyboard | want_mouse, kReady, kStart);
  REQUIRE(granted.answer == Answer::granted);
  const std::uint64_t keyboard = capture.releases(want_keyboard);
  const std::uint64_t mouse = capture.releases(want_mouse);
  const std::uint64_t pad = capture.releases(want_pad);
  const std::uint64_t closes = capture.closes();
  const Capture::Handover handed = capture.hand_to_menu(3, &read_claims, &claims, kStart + 40);
  CHECK(handed.request.answer == Answer::granted);
  CHECK(handed.request.holder.kind == Kind::menu);
  CHECK(handed.request.holder.owner == 0);
  CHECK(handed.request.holder.wants == want_all);
  CHECK(handed.request.holder.generation == granted.holder.generation + 1);
  CHECK(handed.ended == granted.holder);
  CHECK(capture.holder() == handed.request.holder);
  CHECK(capture.last_close().holder == granted.holder);
  CHECK(capture.last_close().why == Closed::open_page);
  CHECK(capture.closes_by(Kind::panel, Closed::open_page) == 1);
  CHECK(capture.closes() == closes + 1);
  CHECK(capture.releases(want_keyboard) == keyboard + 1);  // what was held of them is masked until released
  CHECK(capture.releases(want_mouse) == mouse + 1);
  CHECK(capture.releases(want_pad) == pad);  // the holder never had the pad
  CHECK(capture.granted_at() == kStart + 40);
  // The menu is the holder now: the mod asking again is refused, naming it.
  CHECK(capture.request(3, Kind::panel, want_keyboard, kReady, kStart + 50).answer == Answer::refused);
}

TEST_CASE("a panel with the mouse alone gives way to the menu in one step, told so (D550)") {
  Capture capture;
  Claims claims;
  const Request granted = capture.request(3, Kind::panel, want_mouse, kReady, kStart);
  REQUIRE(granted.holder.mouse_alone());
  CHECK(capture.menu_key(kStart + 10) == MenuKey::open_menu);
  CHECK(capture.notices() == 0);
  const Capture::Handover handed = capture.hand_to_menu(3, &read_claims, &claims, kStart + 10, Closed::menu_key);
  CHECK(handed.request.answer == Answer::granted);
  CHECK(handed.ended == granted.holder);
  CHECK(handed.why == Closed::menu_key);
  CHECK(capture.last_close().why == Closed::menu_key);
  CHECK(capture.closes_by(Kind::panel, Closed::menu_key) == 1);
  CHECK(capture.holder().kind == Kind::menu);
  // Where the menu can't open, it holds on, and the second press within 2 s is the player's way out.
  {
    Capture stuck;
    REQUIRE(stuck.request(3, Kind::panel, want_mouse, kReady, kStart).answer == Answer::granted);
    CHECK(stuck.menu_key(kStart + 10) == MenuKey::open_menu);
    CHECK(stuck.menu_key(kStart + 10 + 2001) == MenuKey::open_menu);
    CHECK(stuck.menu_key(kStart + 10 + 2001 + 1500) == MenuKey::player_exit);
    CHECK(stuck.last_close().why == Closed::player);
  }
  // It took the keyboard between the key and the handover: no longer one that gives way.
  {
    Capture typing;
    REQUIRE(typing.request(3, Kind::panel, want_mouse, kReady, kStart).answer == Answer::granted);
    REQUIRE(typing.set_wants(3, want_all, kStart + 5).holds());
    const Capture::Handover kept = typing.hand_to_menu(3, &read_claims, &claims, kStart + 10, Closed::menu_key);
    CHECK(kept.request.answer == Answer::refused);
    CHECK_FALSE(kept.ended.holds());
    CHECK(typing.holder().owner == 3);
  }
  // ... nor is the press that asked for the menu the first of the two that end what has the keyboard by now.
  {
    Capture typing;
    REQUIRE(typing.request(3, Kind::panel, want_mouse, kReady, kStart).answer == Answer::granted);
    CHECK(typing.menu_key(kStart + 10) == MenuKey::open_menu);
    REQUIRE(typing.set_wants(3, want_all, kStart + 20).holds());
    CHECK(typing.menu_key(kStart + 500) == MenuKey::notice);
    CHECK(typing.menu_key(kStart + 900) == MenuKey::player_exit);
  }
  // With the keyboard as well, or as a modal, it is asked twice as ever.
  for (const Kind kind : {Kind::panel, Kind::modal}) {
    Capture other;
    const auto wants = static_cast<std::uint8_t>(kind == Kind::panel ? want_mouse | want_keyboard : want_mouse);
    REQUIRE(other.request(3, kind, wants, kReady, kStart).answer == Answer::granted);
    CHECK_FALSE(other.holder().mouse_alone());
    CHECK(other.menu_key(kStart + 10) == MenuKey::notice);
  }
}

TEST_CASE("hand_to_menu: not_now keeps the holder, whatever the reason (D375)") {
  struct Case {
    Claims claims;
    NotNow why;
  };
  Claims danger;
  danger.danger = true;
  Claims loading;
  loading.loading = true;
  Claims game_menu;
  game_menu.game_menu = true;
  Claims not_ready;
  not_ready.ready = false;
  for (const Case& c : {Case{danger, NotNow::danger}, Case{loading, NotNow::loading},
                        Case{game_menu, NotNow::game_menu}, Case{not_ready, NotNow::not_ready}}) {
    Capture capture;
    const Request granted = capture.request(4, Kind::modal, want_all, kReady, kStart);
    REQUIRE(granted.answer == Answer::granted);
    const Capture::Handover handed = capture.hand_to_menu(4, &read_claims, &c.claims, kStart + 10);
    CHECK(handed.request.answer == Answer::not_now);
    CHECK(handed.request.why == c.why);
    CHECK_FALSE(handed.ended.holds());
    CHECK(capture.holder() == granted.holder);  // kept, unchanged
    CHECK(capture.closes() == 0);
  }
}

TEST_CASE("hand_to_menu: with nothing of the caller's to hand over, the menu's own request (D375)") {
  Claims claims;
  SUBCASE("nobody holds input: the menu is granted") {
    Capture capture;
    const Capture::Handover handed = capture.hand_to_menu(5, &read_claims, &claims, kStart);
    CHECK(handed.request.answer == Answer::granted);
    CHECK(handed.request.holder.kind == Kind::menu);
    CHECK_FALSE(handed.ended.holds());
  }
  SUBCASE("the menu holds input: granted, unchanged") {
    Capture capture;
    const Request menu = capture.request(0, Kind::menu, want_all, kReady, kStart);
    const Capture::Handover handed = capture.hand_to_menu(5, &read_claims, &claims, kStart + 5);
    CHECK(handed.request.answer == Answer::granted);
    CHECK(handed.request.holder == menu.holder);
    CHECK_FALSE(handed.ended.holds());
    CHECK(capture.closes() == 0);
  }
  SUBCASE("another mod holds input: refused naming it, and it keeps input (invariant 17)") {
    Capture capture;
    const Request other = capture.request(6, Kind::panel, want_keyboard, kReady, kStart);
    const Capture::Handover handed = capture.hand_to_menu(5, &read_claims, &claims, kStart + 5);
    CHECK(handed.request.answer == Answer::refused);
    CHECK(handed.request.holder == other.holder);
    CHECK_FALSE(handed.ended.holds());
    CHECK(capture.holder() == other.holder);
  }
}

TEST_CASE("hand_to_menu: a danger claim made during the handover ends the menu at once (invariant 9, D375)") {
  Capture capture;
  Claims claims;
  claims.danger_from_read = 2;  // the first read finds no danger; the read after the handover does
  const Request granted = capture.request(3, Kind::panel, want_keyboard, kReady, kStart);
  const Capture::Handover handed = capture.hand_to_menu(3, &read_claims, &claims, kStart + 20);
  CHECK(handed.request.answer == Answer::not_now);
  CHECK(handed.request.why == NotNow::danger);
  CHECK(handed.ended == granted.holder);  // the mod's holder had already handed over
  CHECK(handed.request.holder.kind == Kind::menu);  // the menu that the claim ended
  CHECK_FALSE(capture.holder().holds());
  CHECK(capture.last_close().why == Closed::danger);
  CHECK(capture.closes_by(Kind::panel, Closed::open_page) == 1);
  CHECK(capture.closes_by(Kind::menu, Closed::danger) == 1);
  CHECK(handed.why == Closed::danger);  // its mod is told what ended it, not a page that never opened (D378)
}

TEST_CASE("hand_to_menu and other requests on two threads: one holder at a time (ThreadSanitizer)") {
  for (int round = 0; round < 200; ++round) {
    Capture capture;
    Claims claims;
    REQUIRE(capture.request(3, Kind::panel, want_all, kReady, kStart).answer == Answer::granted);
    std::atomic<bool> go{false};
    Capture::Handover handed;
    Request other;
    std::thread a([&] {
      while (!go.load()) {
      }
      handed = capture.hand_to_menu(3, &read_claims, &claims, kStart + 1);
    });
    std::thread b([&] {
      while (!go.load()) {
      }
      other = capture.request(7, Kind::modal, want_all, kReady, kStart + 1);
    });
    go.store(true);
    a.join();
    b.join();
    // The mod's holder is never free between the two: the other request is refused, and the menu holds input.
    CHECK(handed.request.answer == Answer::granted);
    CHECK(other.answer == Answer::refused);
    CHECK(capture.holder().kind == Kind::menu);
  }
}
