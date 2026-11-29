// SPDX-License-Identifier: MIT
// mod_log_tests.cpp: the log slot's rules (ABI 1.14, D323): a mod's line, and each mod's budget of lines.
#include <doctest/doctest.h>

#include <string>
#include <string_view>

#include "grace/abi/mod_log.h"

using namespace grace::abi;

namespace {

std::string line_of(std::string_view id, std::uint32_t level, std::string_view text, std::size_t room = 160,
                    ModLogCheck* check = nullptr) {
  std::string out(room, '\x7F');
  std::size_t length = 0;
  const ModLogCheck c = mod_log_line(id, level, text, out.data(), room, length);
  if (check != nullptr) {
    *check = c;
  }
  CHECK(length < room);
  CHECK(out[length] == '\0');
  return out.substr(0, length);
}

}  // namespace

TEST_CASE("a mod's line: its id, its level's word and its text, one line for one call (D323)") {
  CHECK(line_of("lantern-keeper", GRACEUI_LOG_INFO, "the lamps are lit") == "lantern-keeper info: the lamps are lit");
  CHECK(line_of("lantern-keeper", GRACEUI_LOG_WARNING, "oil low") == "lantern-keeper warning: oil low");
  CHECK(line_of("lantern-keeper", GRACEUI_LOG_ERROR, "no oil") == "lantern-keeper error: no oil");
  // Control characters, a line feed and a C1 one among them, are spaces.
  CHECK(line_of("lk", GRACEUI_LOG_INFO, "one\ntwo\tthree\r\xC2\x85" "four") == "lk info: one two three  four");
  // UTF-8 kept as it is.
  CHECK(line_of("lk", GRACEUI_LOG_INFO, "caf\xC3\xA9 \xE2\x9C\x93") == "lk info: caf\xC3\xA9 \xE2\x9C\x93");
}

TEST_CASE("a mod's line refused: an unknown level, or a text that is empty, too long or not UTF-8 (D323)") {
  ModLogCheck check = ModLogCheck::ok;
  CHECK(line_of("lk", 3, "x", 160, &check).empty());
  CHECK(check == ModLogCheck::level);
  line_of("lk", GRACEUI_LOG_INFO, "", 160, &check);
  CHECK(check == ModLogCheck::text);
  line_of("lk", GRACEUI_LOG_INFO, std::string(kModLogTextMax + 1, 'a'), 160, &check);
  CHECK(check == ModLogCheck::text);
  line_of("lk", GRACEUI_LOG_INFO, "bad \xC3", 160, &check);
  CHECK(check == ModLogCheck::text);
  line_of("lk", GRACEUI_LOG_INFO, std::string(kModLogTextMax, 'a'), 160, &check);
  CHECK(check == ModLogCheck::ok);
}

TEST_CASE("a long line is cut at a character's start and ends with an ellipsis; one that fits whole is not (D323)") {
  // Exactly the room: whole, no mark.
  const std::string prefix = "lk info: ";
  const std::string fits(20 - 1 - prefix.size(), 'a');
  CHECK(line_of("lk", GRACEUI_LOG_INFO, fits, 20) == prefix + fits);
  // One byte more: cut, with the mark, within the room.
  const std::string cut = line_of("lk", GRACEUI_LOG_INFO, fits + "b", 20);
  CHECK(cut.size() <= 19);
  CHECK(cut.ends_with("\xE2\x80\xA6"));
  CHECK(cut.starts_with(prefix + "aaaa"));
  // Never inside a character: a run of two-byte letters is cut between them.
  std::string accents;
  for (int i = 0; i < 40; ++i) {
    accents += "\xC3\xA9";
  }
  const std::string cut2 = line_of("lk", GRACEUI_LOG_INFO, accents, 32);
  const std::string body = cut2.substr(prefix.size(), cut2.size() - prefix.size() - 3);
  CHECK(body.size() % 2 == 0);
  CHECK(cut2.ends_with("\xE2\x80\xA6"));
  // GraceUI's own log lines' room: the whole line stays within it.
  CHECK(line_of("a-mod-with-a-rather-long-id-name", GRACEUI_LOG_ERROR, std::string(500, 'x')).size() <= 159);
}

TEST_CASE("each mod's budget: 32 at once, then 8 a second; a line over it dropped and counted once (D323)") {
  ModLogBudget budget;
  std::int64_t now = 1000;
  for (std::uint32_t i = 0; i < kModLogBurst; ++i) {
    CHECK(budget.take(1, now).ok);
  }
  CHECK_FALSE(budget.take(1, now).ok);
  CHECK_FALSE(budget.take(1, now + 50).ok);
  // Another mod's budget is its own.
  CHECK(budget.take(2, now).ok);
  // A second later, eight more; the first says how many were dropped before it, and only it.
  now += 1000;
  const ModLogBudget::Taken first = budget.take(1, now);
  CHECK(first.ok);
  CHECK(first.dropped_before == 2);
  CHECK(budget.take(1, now).dropped_before == 0);
  for (int i = 0; i < 6; ++i) {
    CHECK(budget.take(1, now).ok);
  }
  CHECK_FALSE(budget.take(1, now).ok);
  // An eighth of a second earns one: the remainder is kept, so a steady 8 a second always passes.
  for (int i = 1; i <= 16; ++i) {
    CHECK(budget.take(1, now + i * 125).ok);
  }
  // Long quiet: back to the burst, never above it.
  now += 60000;
  for (std::uint32_t i = 0; i < kModLogBurst; ++i) {
    CHECK(budget.take(1, now).ok);
  }
  CHECK_FALSE(budget.take(1, now).ok);
  // A number given to another mod starts whole; an owner out of range takes nothing.
  budget.forget(1);
  CHECK(budget.take(1, now).ok);
  CHECK(budget.take(1, now).dropped_before == 0);
  CHECK_FALSE(budget.take(0, now).ok);
  CHECK_FALSE(budget.take(kMaxConsumers + 1, now).ok);
}
