// SPDX-License-Identifier: MIT
// depth.h (D552): what a trial that only listens makes of the game's own calls: which depth pictures there are, how a
// frame uses each, in the order the lists are handed in rather than the order they were recorded, and in which state a
// frame leaves it; told in words with no address in them; with a room that is never overrun and nothing allocated.
#include <doctest/doctest.h>

#include <array>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "alloc_counter.h"
#include "grace/draw/depth.h"

namespace {

using namespace grace::draw;

constexpr std::uint32_t kPixelRead = 0x80;
constexpr DepthLike kMain = {1280, 720, 19, 1, 0x2, 1, 1};
constexpr DepthLike kShadow = {2048, 2048, 39, 1, 0x2, 4, 1};
constexpr DepthChange kToRead = {kDepthWrite, kDepthRead | kPixelRead};
constexpr DepthChange kToWrite = {kDepthRead | kPixelRead, kDepthWrite};

using Words = std::array<char, 4096>;

std::string use_of(const DepthWatch& watch, int picture) {
  Words words{};
  const std::size_t length = depth_use_words(watch.told(), picture, words.data(), words.size());
  CHECK(length == std::string(words.data()).size());
  return words.data();
}

std::string picture_of(const DepthWatch& watch, int picture) {
  Words words{};
  depth_picture_words(watch.told(), picture, words.data(), words.size());
  return words.data();
}

std::string order_of(const DepthWatch& watch) {
  Words words{};
  depth_order_words(watch.told(), words.data(), words.size());
  return words.data();
}

void submit(DepthWatch& watch, std::initializer_list<DepthName> lists) {
  watch.submitted(std::span<const DepthName>(lists.begin(), lists.size()));
}

TEST_CASE("depth watch: a picture read after it is written, every frame") {
  const auto watch = std::make_unique<DepthWatch>();
  CHECK_FALSE(watch->has(0x1000));
  watch->viewed(0x1000, kMain, 20, false);
  watch->viewed(0x1000, kMain, 20, true);
  CHECK(watch->has(0x1000));
  CHECK_FALSE(watch->has(0x2000));
  CHECK_FALSE(watch->has(0));
  for (int frame = 0; frame < 10; ++frame) {
    watch->changed(7, 0x1000, kMain, kToRead);
    watch->changed(7, 0x1000, kMain, kToWrite);
    CHECK(watch->waiting());
    submit(*watch, {7});
    CHECK_FALSE(watch->waiting());
    watch->presented();
  }
  const DepthTold& told = watch->told();
  CHECK(told.count == 1);
  CHECK(told.frames == 10);
  CHECK(told.lost == 0);
  CHECK(told.pictures[0].state == kDepthWrite);
  CHECK(told.pictures[0].broken == 0);
  CHECK(picture_of(*watch, 0) ==
        "1: 1280x720, R32G8X24 typeless, a shader may read it; 2 views as D32 S8X24, 1 for reading alone");
  CHECK(use_of(*watch, 0) ==
        "1: changed in 10 of 10 frames, 20 times: 10 write > depth read+pixel read, 10 depth read+pixel read > write; "
        "a frame leaves it in write (10)");
  CHECK(order_of(*watch) ==
        "one frame in order, 1 list: [0] 1 write > depth read+pixel read, [0] 1 depth read+pixel read > write");
}

TEST_CASE("depth watch: the order is the lists' as they are handed in, not as they were recorded") {
  const auto watch = std::make_unique<DepthWatch>();
  watch->viewed(0x1000, kMain, 0, false);
  watch->changed(22, 0x1000, kMain, kToWrite);  // recorded first, by another thread, and handed in second
  watch->changed(11, 0x1000, kMain, kToRead);
  submit(*watch, {5, 11, 22, 11});
  watch->presented();
  CHECK(watch->told().lists == 2);
  CHECK(watch->told().pictures[0].broken == 0);
  CHECK(watch->told().pictures[0].state == kDepthWrite);
  CHECK(order_of(*watch) ==
        "one frame in order, 2 lists: [0] 1 write > depth read+pixel read, [1] 1 depth read+pixel read > write");

  // A list recorded in one frame and handed in with the next counts with the next.
  watch->changed(33, 0x1000, kMain, kToRead);
  watch->presented();
  CHECK(watch->told().pictures[0].frames == 1);
  submit(*watch, {33});
  watch->presented();
  CHECK(watch->told().pictures[0].frames == 2);
  CHECK(watch->told().pictures[0].ends[0].frames == 1);
  CHECK(watch->told().pictures[0].ends[1].state == (kDepthRead | kPixelRead));
  CHECK(use_of(*watch, 0) ==
        "1: changed in 2 of 3 frames, 3 times: 2 write > depth read+pixel read, 1 depth read+pixel read > write; a "
        "frame leaves it in write (1), depth read+pixel read (1)");
}

TEST_CASE("depth watch: heard of by its use alone, and what a change says of its parts") {
  const auto watch = std::make_unique<DepthWatch>();
  watch->changed(1, 0x3000, kMain, kToRead);
  CHECK(watch->has(0x3000));
  // The stencil's own change, and the first half of a split one, leave the depth's state as it was.
  watch->changed(1, 0x3000, kMain, {kDepthRead | kPixelRead, kDepthWrite, 1, false});
  watch->changed(1, 0x3000, kMain, {kDepthRead | kPixelRead, kDepthWrite, kWholePicture, true});
  submit(*watch, {1});
  CHECK(watch->told().pictures[0].state == (kDepthRead | kPixelRead));
  watch->changed(1, 0x3000, kMain, {0, 0x800, 0, false});  // does not begin where the last ended
  submit(*watch, {1});
  watch->presented();
  CHECK(watch->told().pictures[0].broken == 1);
  CHECK(picture_of(*watch, 0) ==
        "1: 1280x720, R32G8X24 typeless, a shader may read it; made before GraceUI listened");
  CHECK(use_of(*watch, 0) ==
        "1: changed in 1 of 1 frames, 4 times: 1 write > depth read+pixel read, 1 depth read+pixel read > write "
        "(part 1), 1 depth read+pixel read > write (begun), 1 common > copy from (part 0); a frame leaves it in copy "
        "from (1); 1 did not follow on");

  // A picture of four layers, changed one by one: the first one's state is told as that, and no more is claimed.
  const auto layers = std::make_unique<DepthWatch>();
  for (std::uint32_t layer = 0; layer < 4; ++layer) {
    layers->changed(1, 0x4000, kShadow, {kDepthWrite, kPixelRead, layer, false});
  }
  layers->changed(1, 0x4000, kShadow, {kDepthWrite, kPixelRead, kWholePicture, false});
  submit(*layers, {1});
  layers->presented();
  CHECK(picture_of(*layers, 0) ==
        "1: 2048x2048, R32 typeless, 4 layers, a shader may read it; made before GraceUI listened");
  CHECK(use_of(*layers, 0).ends_with("; a frame leaves its first part in pixel read (1)"));
}

TEST_CASE("depth watch: a trial that begins anew knows nothing of the last") {
  const auto watch = std::make_unique<DepthWatch>();
  watch->viewed(0x1000, kMain, 0, false);
  watch->viewed(0x2000, kShadow, 0, false);
  watch->changed(1, 0x1000, kMain, kToRead);
  submit(*watch, {1});
  watch->presented();
  watch->changed(2, 0x1000, kMain, kToWrite);  // recorded, and handed in while nobody listens
  watch->clear();
  CHECK_FALSE(watch->waiting());
  CHECK_FALSE(watch->has(0x1000));
  CHECK(watch->told().count == 0);
  CHECK(watch->told().frames == 0);
  CHECK(order_of(*watch).empty());
  watch->changed(3, 0x1000, kMain, kToRead);
  submit(*watch, {3});
  watch->presented();
  CHECK(watch->told().pictures[0].broken == 0);
  CHECK(use_of(*watch, 0) ==
        "1: changed in 1 of 1 frames, 1 times: 1 write > depth read+pixel read; a frame leaves it in depth read+pixel "
        "read (1)");
}

TEST_CASE("depth watch: memory that changes hands, and another picture where one had been") {
  const auto watch = std::make_unique<DepthWatch>();
  watch->viewed(0x1000, kMain, 20, false);
  watch->aliased(0x1000, 0x5000);
  watch->aliased(0, 0x1000);
  watch->aliased(0x6000, 0x5000);
  watch->aliased(0, 0);
  CHECK(watch->told().pictures[0].shared == 2);
  CHECK(use_of(*watch, 0) ==
        "1: never changed from one use to another in 0 frames; its memory changed hands 2 times");
  watch->viewed(0x1000, kShadow, 0, false);
  CHECK(watch->told().count == 1);
  CHECK(watch->told().pictures[0].shared == 0);
  CHECK(watch->told().pictures[0].views == 1);
  // Heard by its use alone too: the display's size changed, and the game made its pictures again.
  watch->changed(1, 0x1000, kMain, kToRead);
  CHECK(watch->told().pictures[0].like == kMain);
  // And a picture of colours made at its name: it is gone, and nothing of the new one's is told as its own.
  DepthLike colours = kMain;
  colours.flags = 0x1;
  colours.format = 28;
  watch->changed(1, 0x1000, colours, {0x4, kPixelRead});
  CHECK_FALSE(watch->has(0x1000));
  CHECK(picture_of(*watch, 0).ends_with("; gone since, its memory another picture's"));
  submit(*watch, {1});
  watch->presented();
  CHECK(watch->told().pictures[0].changes == 1);
  watch->changed(1, 0x9000, colours, {0x4, kPixelRead});  // never one of them
  CHECK(watch->told().count == 1);
  CHECK_FALSE(watch->waiting());

  DepthLike refused = kMain;
  refused.flags = 0xA;
  refused.format = 99;
  refused.samples = 4;
  refused.mips = 2;
  watch->viewed(0x2000, refused, 0, false);
  CHECK(picture_of(*watch, 1) == "2: 1280x720, format 99, 4 samples, 2 mips, no shader may read it; 1 view as format 99");
}

TEST_CASE("depth watch: no room is ever overrun, and nothing waits for ever") {
  const auto watch = std::make_unique<DepthWatch>();
  for (DepthName name = 1; name <= 100; ++name) {
    watch->viewed(name << 12, kMain, 0, false);
  }
  CHECK(watch->told().count == DepthTold::kPictures);
  CHECK(watch->told().not_kept == 100 - DepthTold::kPictures);
  int known = 0;
  for (DepthName name = 1; name <= 100; ++name) {
    known += watch->has(name << 12) ? 1 : 0;
  }
  CHECK(known == DepthTold::kPictures);
  // The place of one that is gone is the next one's.
  DepthLike colours = kMain;
  colours.flags = 0x1;
  watch->changed(1, 2 << 12, colours, {0x4, kPixelRead});
  watch->viewed(200 << 12, kShadow, 0, false);
  CHECK(watch->has(200 << 12));
  CHECK(watch->told().pictures[1].like == kShadow);
  CHECK(watch->told().not_kept == 100 - DepthTold::kPictures);
  watch->changed(1, 90 << 12, kMain, kToRead);  // one there was no room for
  CHECK_FALSE(watch->waiting());
  constexpr int kMany = DepthWatch::kWaiting + 300;
  for (int i = 0; i < kMany; ++i) {
    watch->changed(1, 1 << 12, kMain, i % 2 == 0 ? kToRead : kToWrite);
  }
  CHECK(watch->told().lost == 300);
  submit(*watch, {2});
  CHECK(watch->waiting());
  for (int i = 0; i < 9; ++i) {
    watch->presented();
  }
  CHECK_FALSE(watch->waiting());  // the list was thrown away
  CHECK(watch->told().lost == kMany);
  for (DepthName list = 1000; list < 1000 + 300; ++list) {  // more lists than there is room for
    watch->changed(list, 1 << 12, kMain, kToRead);
  }
  CHECK(watch->told().lost == kMany + 300 - DepthWatch::kLists);
  for (int i = 0; i < 9; ++i) {
    watch->presented();
  }
  CHECK_FALSE(watch->waiting());
  for (std::uint32_t i = 0; i < 100; ++i) {  // a hundred kinds of change, and a hundred steps in one frame
    watch->changed(1, 1 << 12, kMain, {i, i + 1, kWholePicture, false});
  }
  submit(*watch, {1});
  watch->presented();
  CHECK(watch->told().step_count == DepthTold::kSteps);
  CHECK(watch->told().steps_left_out == 100 - DepthTold::kSteps);
  CHECK(watch->told().pictures[0].more == 92);
  CHECK(order_of(*watch).find(", and 68 more") != std::string::npos);

  // A line that does not fit is cut, and always ends.
  for (std::size_t size = 0; size < 200; ++size) {
    std::array<char, 201> small{};
    small.fill('#');
    const std::size_t length = depth_use_words(watch->told(), 0, small.data(), size);
    CHECK(length <= (size == 0 ? 0 : size - 1));
    CHECK(small[size] == '#');
    if (size != 0) {
      CHECK(small[length] == '\0');
    }
  }
  CHECK(use_of(*watch, -1).empty());
  CHECK(use_of(*watch, DepthTold::kPictures).empty());
  CHECK(picture_of(*watch, -1).empty());
}

TEST_CASE("depth watch: a frame of a thousand changes in fifteen lists recorded at once, none lost (D560)") {
  const auto watch = std::make_unique<DepthWatch>();
  constexpr DepthName kPicture = 0x1000;
  constexpr int kInList = 70;  // the game of the owner's round changed its own some 900 times in a frame
  std::vector<DepthName> lists;
  for (DepthName list = 1; list <= 15; ++list) {
    lists.push_back(list);
  }
  for (int frame = 0; frame < 40; ++frame) {
    for (int i = 0; i < kInList; ++i) {
      for (const DepthName list : lists) {  // each on a thread of its own, all at once; each leaves it as it finds it
        watch->changed(list, kPicture, kMain, i % 2 == 0 ? DepthChange{kDepthWrite, kPixelRead, 0, false}
                                                         : DepthChange{kPixelRead, kDepthWrite, 0, false});
      }
    }
    watch->submitted(lists);
    watch->presented();
  }
  const DepthPicture& p = watch->told().pictures[0];
  CHECK(watch->told().lost == 0);
  CHECK(p.changes == 40 * 15 * kInList);
  CHECK(p.broken == 0);
  CHECK(p.alike == 40);
  CHECK(p.ends[0].state == kDepthWrite);
  CHECK(p.ends[0].frames == 40);
  CHECK_FALSE(watch->waiting());
}

TEST_CASE("depth watch: how long every frame has ended alike, and what makes it begin anew (D560)") {
  const auto watch = std::make_unique<DepthWatch>();
  constexpr DepthName kPicture = 0x1000;
  const auto frame = [&](const std::vector<DepthChange>& changes, bool missed = false) {
    for (const DepthChange& change : changes) {
      watch->changed(1, kPicture, kMain, change);
    }
    watch->submitted(std::vector<DepthName>{1});
    watch->presented(missed);
    return watch->own(1280, 720);
  };
  const std::vector<DepthChange> usual{{kDepthWrite, kPixelRead, 0, false}, {kPixelRead, kDepthWrite, 0, false}};
  for (int i = 1; i <= 50; ++i) {
    const DepthOwn own = frame(usual);
    CHECK(own.name == kPicture);
    CHECK(own.state == kDepthWrite);
    CHECK(own.alike == static_cast<std::uint64_t>(i));
    CHECK(own.in_last);
  }
  // The stencil's own changes say nothing of the depth.
  CHECK(frame({{kDepthWrite, kPixelRead, 1, false}, {kPixelRead, kDepthWrite, 1, false}}).alike == 51);
  CHECK(frame(usual).alike == 52);
  // Something unheard, a change that doesn't follow on, one only begun, memory that changed hands: nothing is sure then.
  CHECK(frame(usual, true).alike == 0);
  CHECK(frame(usual).alike == 1);
  CHECK(frame({{kPixelRead, kDepthWrite, 0, false}}).alike == 0);
  CHECK(frame(usual).alike == 1);
  CHECK(frame({{kDepthWrite, kPixelRead, 0, true}}).alike == 0);
  CHECK(frame({{kDepthWrite, kPixelRead, 0, false}, {kPixelRead, kDepthWrite, 0, false}}).alike == 1);
  watch->aliased(kPicture, 0x9000);
  CHECK(frame(usual).alike == 0);
  CHECK(frame(usual).alike == 1);
  // Another state at the end is a beginning too, and a frame without it changes nothing but that it was not in it.
  CHECK(frame({{kDepthWrite, kPixelRead, 0, false}}).alike == 1);
  CHECK(watch->own(1280, 720).state == kPixelRead);
  watch->presented();
  CHECK(watch->own(1280, 720).alike == 1);
  CHECK_FALSE(watch->own(1280, 720).in_last);
}

TEST_CASE("depth watch: which picture is the game's own (D560)") {
  const auto watch = std::make_unique<DepthWatch>();
  const auto like = [](std::uint64_t width, std::uint32_t height, std::uint32_t format, std::uint32_t flags = 0x2) {
    DepthLike out;
    out.width = width;
    out.height = height;
    out.format = format;
    out.flags = flags;
    return out;
  };
  const DepthLike shadow = like(4096, 4096, 53);
  const DepthLike half = like(960, 540, 19);
  const DepthLike whole = like(1920, 1080, 19);
  const DepthLike unread = like(1920, 1080, 19, 0x2 | 0x8);  // no shader may read it
  const DepthLike typed = like(1920, 1080, 20);              // made as a depth, which no shader can name
  const auto frames = [&](const std::vector<std::pair<DepthName, DepthLike>>& pictures, int count) {
    for (int i = 0; i < count; ++i) {
      for (const auto& [name, one] : pictures) {
        watch->changed(1, name, one, {kDepthWrite, kPixelRead, 0, false});
        watch->changed(1, name, one, {kPixelRead, kDepthWrite, 0, false});
      }
      watch->submitted(std::vector<DepthName>{1});
      watch->presented();
    }
  };
  CHECK(watch->own(1920, 1080).name == 0);
  frames({{0x1000, shadow}, {0x2000, unread}, {0x3000, typed}}, 10);
  CHECK(watch->own(1920, 1080).name == 0);
  frames({{0x4000, half}}, 30);
  CHECK(watch->own(1920, 1080).name == 0x4000);  // an upscaler's, drawn smaller
  frames({{0x4000, half}, {0x5000, whole}}, 60);
  CHECK(watch->own(1920, 1080).name == 0x5000);
  CHECK(watch->own(1920, 1080, 1).name == 0x4000);  // the next one, where the first was not it
  CHECK(watch->own(1920, 1080, 2).name == 0);
  CHECK(watch->own(2560, 1080).name == 0);  // of another shape than the display
  CHECK(watch->own(0, 0).name == 0);
  CHECK(depth_read_as(19) == 21);
  CHECK(depth_read_as(28) == 0);
}

TEST_CASE("depth watch: who handed a picture's changes in, in the last frame that has any (D560)") {
  const auto watch = std::make_unique<DepthWatch>();
  constexpr DepthName kPicture = 0x1000;
  const auto hand_in = [&](DepthName list, const DepthHand& by) {
    watch->changed(list, kPicture, kMain, {kDepthWrite, kPixelRead, 0, false});
    watch->changed(list, kPicture, kMain, {kPixelRead, kDepthWrite, 0, false});
    watch->submitted(std::vector<DepthName>{list}, by);
  };
  const DepthHand one{7, 100};
  const auto frame = [&](const DepthHand& first, const DepthHand& second) {
    hand_in(1, first);
    hand_in(2, second);
    watch->presented();
    return watch->own(1280, 720);
  };
  CHECK(frame(one, one).by == one);
  CHECK(frame(one, one).alike == 2);
  CHECK(frame(one, {7, 101}).alike == 0);  // another thread has a part in it: nobody has the last word
  CHECK(frame(one, one).alike == 1);
  CHECK(frame(one, one).alike == 2);
  CHECK(frame({8, 100}, {8, 100}).alike == 1);  // another queue, which begins anew
  CHECK(watch->own(1280, 720).by.queue == 8);
  CHECK(frame({8, 100}, {8, 100}).alike == 2);
  CHECK_FALSE(watch->own(1280, 720).begun);
  hand_in(1, {8, 100});  // the next frame's first list, before this one's picture is looked at
  CHECK(watch->own(1280, 720).begun);
}

TEST_CASE("depth watch: a picture made later is the game's own as soon as it is used, and one left behind no more (D560)") {
  const auto watch = std::make_unique<DepthWatch>();
  const auto like = [](std::uint64_t width, std::uint32_t height) {
    DepthLike out = kMain;
    out.width = width;
    out.height = height;
    return out;
  };
  const auto frames = [&](DepthName name, const DepthLike& one, int count) {
    for (int i = 0; i < count; ++i) {
      watch->changed(1, name, one, {kDepthWrite, kPixelRead, 0, false});
      watch->changed(1, name, one, {kPixelRead, kDepthWrite, 0, false});
      watch->submitted(std::vector<DepthName>{1});
      watch->presented();
    }
  };
  frames(0x1000, like(1920, 1080), 500);
  CHECK(watch->own(1920, 1080).name == 0x1000);
  // The game goes to a smaller picture, as its settings are changed: the old one is never named again.
  frames(0x2000, like(1280, 720), 61);
  CHECK(watch->own(1920, 1080).name == 0x2000);
  CHECK(watch->own(1920, 1080).alike == 61);
  // And one made up to the next 16 of the display's size, whose part that is used is told.
  frames(0x3000, like(1920, 1088), 10);
  const DepthOwn own = watch->own(1920, 1080);
  CHECK(own.name == 0x3000);
  CHECK(own.wide == 1);
  CHECK(own.high == doctest::Approx(1080.0 / 1088));
  CHECK(watch->own(1920, 1072).name == 0);  // a whole 16 more is another size
}

TEST_CASE("depth watch: a list handed in long after it was recorded puts that frame in doubt (D560)") {
  const auto watch = std::make_unique<DepthWatch>();
  constexpr DepthName kPicture = 0x1000;
  const auto frames = [&](int count) {
    for (int i = 0; i < count; ++i) {
      watch->changed(1, kPicture, kMain, {kDepthWrite, kPixelRead, 0, false});
      watch->changed(1, kPicture, kMain, {kPixelRead, kDepthWrite, 0, false});
      watch->submitted(std::vector<DepthName>{1});
      watch->presented();
    }
  };
  frames(20);
  watch->changed(2, kPicture, kMain, {kDepthWrite, kPixelRead, 0, false});  // recorded, and put aside
  frames(20);
  CHECK(watch->own(1280, 720).alike == 40);
  CHECK_FALSE(watch->waiting());
  CHECK(watch->heeds());
  CHECK(watch->told().lost == 1);
  watch->submitted(std::vector<DepthName>{2});
  frames(1);
  CHECK(watch->own(1280, 720).alike == 0);
  frames(40);
  CHECK(watch->own(1280, 720).alike == 40);
  CHECK_FALSE(watch->heeds());
  // Recorded anew it is a list like any other; and a name kept gives way to those that are needed.
  watch->changed(2, kPicture, kMain, {kDepthWrite, kPixelRead, 0, false});
  frames(10);
  watch->changed(2, kPicture, kMain, {kDepthWrite, kPixelRead, 0, false});
  watch->changed(2, kPicture, kMain, {kPixelRead, kDepthWrite, 0, false});
  watch->submitted(std::vector<DepthName>{2});
  frames(1);
  CHECK(watch->own(1280, 720).alike == 51);
  for (int round = 0; round < 3; ++round) {
    for (DepthName list = 1000; list < 1000 + DepthWatch::kLists; ++list) {
      watch->changed(list + static_cast<DepthName>(round) * 1000, kPicture, kMain, {kDepthWrite, kPixelRead, 0, false});
    }
    for (int i = 0; i < 9; ++i) {
      watch->presented();
    }
  }
  CHECK(watch->told().lost == 2 + 3 * DepthWatch::kLists);  // each found room, and was given up in its turn
  for (int i = 0; i < 300; ++i) {
    watch->presented();
  }
  CHECK_FALSE(watch->heeds());
}

TEST_CASE("depth watch: allocates nothing, and its states have names") {
  const auto watch = std::make_unique<DepthWatch>();
  Words words{};
  grace::abi::test::Counts counts{};
  {
    const grace::abi::test::Counting counting;
    watch->viewed(0x1000, kMain, 0, false);
    for (int i = 0; i < 50; ++i) {
      watch->changed(7, 0x1000, kMain, kToRead);
      const DepthName list = 7;
      watch->submitted(std::span<const DepthName>(&list, 1));
      watch->presented();
    }
    depth_use_words(watch->told(), 0, words.data(), words.size());
    depth_order_words(watch->told(), words.data(), words.size());
    counts = counting.counts();
  }
  CHECK(counts.allocations == 0);
  CHECK(counts.frees == 0);

  const auto named = [&words](std::uint32_t state) {
    depth_state_words(state, words.data(), words.size());
    return std::string(words.data());
  };
  CHECK(named(0) == "common");
  CHECK(named(kStateUnknown) == "unknown");
  CHECK(named(kDepthWrite) == "write");
  CHECK(named(kDepthRead | 0x40 | 0x80) == "depth read+shader read+pixel read");
  CHECK(named(0x800 | 0x200000) == "copy from+0x200000");
}

}  // namespace
