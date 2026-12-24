// SPDX-License-Identifier: MIT
// text_field_tests.cpp: GraceUI's own text field (text_field.h; §5.6, D57, G38).
#include <doctest/doctest.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "grace/view/text.h"
#include "grace/view/text_field.h"

using grace::view::TextField;
using Move = TextField::Move;

namespace {

// Ten pixels a character, whatever it is.
float tens(std::string_view run) {
  float w = 0;
  for (const char b : run) {
    if ((static_cast<unsigned char>(b) & 0xC0u) != 0x80u) {
      w += 10;
    }
  }
  return w;
}

TextField typed(std::string_view text, std::size_t max = 1024) {
  TextField f(std::string_view{}, max);
  std::size_t at = 0;
  while (at < text.size()) {
    // ASCII only in these helpers: one byte a character.
    f.type(static_cast<unsigned char>(text[at]));
    ++at;
  }
  return f;
}

}  // namespace

TEST_CASE("typing: characters go in at the caret, over a selection, within the room") {
  TextField f = typed("keeper");
  CHECK(f.text() == "keeper");
  CHECK(f.caret() == 6);
  f.move(Move::home, false);
  CHECK(f.type(U'A'));
  CHECK(f.text() == "Akeeper");
  f.move(Move::end, false);
  f.move(Move::left, true);
  f.move(Move::left, true);
  CHECK(f.selection() == "er");
  CHECK(f.type(U'!'));
  CHECK(f.text() == "Akeep!");
  CHECK_FALSE(f.selected());
  // A control character, a lone surrogate and a new line are not typed.
  CHECK_FALSE(f.type(U'\n'));
  CHECK_FALSE(f.type(U'\t'));
  CHECK_FALSE(f.type(char32_t{0x1B}));
  CHECK_FALSE(f.type(char32_t{0xD800}));
  CHECK(f.text() == "Akeep!");
  // The room is in bytes, and a character never goes in by halves.
  TextField small = typed("abc", 4);
  CHECK(small.type(U'd'));
  CHECK_FALSE(small.type(U'e'));
  small.move(Move::left, false);
  small.backspace();
  CHECK(small.text() == "abd");
  CHECK_FALSE(small.type(U'é'));  // two bytes: one is left
  CHECK(small.text() == "abd");
}

TEST_CASE("UTF-8: the caret steps over a whole character, the field keeps only valid text") {
  TextField f("aé\U0001F56F", 64);  // a, é and a candle: 1, 2 and 4 bytes
  CHECK(f.text().size() == 7);
  CHECK(f.characters() == 3);
  f.move(Move::left, false);
  CHECK(f.caret() == 3);
  f.move(Move::left, false);
  CHECK(f.caret() == 1);
  CHECK(f.backspace());
  CHECK(f.text() == "é\U0001F56F");
  f.place(1);  // inside é: back to its start
  CHECK(f.caret() == 0);
  // Invalid bytes, an overlong form and an encoded surrogate are dropped; a cut-off character too.
  TextField bad(std::string_view("o\xFFk\xC0\xAF\xED\xA0\x80!\xE2\x82"), 64);
  CHECK(bad.text() == "ok!");
  // Built over the room: cut at a character's boundary.
  TextField cut("abé", 3);
  CHECK(cut.text() == "ab");
}

TEST_CASE("paste: one paragraph, its control characters as spaces, cut to the room") {
  TextField f = typed("the ");
  CHECK(f.paste("old\r\nbridge\tkeeper\n"));
  CHECK(f.text() == "the old bridge keeper ");
  TextField room = typed("ab", 5);
  CHECK(room.paste("cdefgh"));
  CHECK(room.text() == "abcde");
  CHECK_FALSE(room.paste("x"));
  CHECK_FALSE(typed("").paste(""));
  CHECK_FALSE(typed("").paste("\xFF"));
}

TEST_CASE("Backspace, Delete and their word forms") {
  TextField f = typed("the old  bridge");
  CHECK(f.backspace(true));
  CHECK(f.text() == "the old  ");
  CHECK(f.backspace(true));
  CHECK(f.text() == "the ");
  f.move(Move::home, false);
  CHECK(f.erase(true));
  CHECK(f.text() == "");  // the word and the spaces after it, as Ctrl+Delete goes
  CHECK_FALSE(f.erase());
  CHECK_FALSE(f.backspace());
  TextField g = typed("abc");
  g.move(Move::home, false);
  CHECK(g.erase());
  CHECK(g.text() == "bc");
}

TEST_CASE("moving: by character, by word, to the ends, and with Shift a selection") {
  TextField f = typed("keep the  lamp lit");
  f.move(Move::word_left, false);
  CHECK(f.caret() == 15);  // "lit"
  f.move(Move::word_left, false);
  CHECK(f.caret() == 10);  // "lamp", past two spaces
  f.move(Move::word_right, false);
  CHECK(f.caret() == 15);
  f.move(Move::word_left, true);
  CHECK(f.selection() == "lamp ");
  f.move(Move::right, false);  // → on a selection: to its end
  CHECK(f.caret() == 15);
  CHECK_FALSE(f.selected());
  f.move(Move::home, true);
  CHECK(f.selection() == "keep the  lamp ");
  f.move(Move::left, false);  // ← on a selection: to its start
  CHECK(f.caret() == 0);
  f.select_all();
  CHECK(f.cut() == "keep the  lamp lit");
  CHECK(f.text().empty());
  CHECK(f.cut().empty());
}

TEST_CASE("words: runs that are not spaces") {
  CHECK(typed("").words() == 0);
  CHECK(typed("  ").words() == 0);
  CHECK(typed("one").words() == 1);
  CHECK(typed(" hums an  old road song ").words() == 5);
}

TEST_CASE("wrapping: after spaces, a long word broken, and the caret's line") {
  const TextField f = typed("hums an old road song");
  // 80 px: eight characters a line.
  const auto lines = f.wrap(80, tens);
  REQUIRE(lines.size() == 3);
  CHECK(f.text().substr(lines[0].begin, lines[0].end - lines[0].begin) == "hums an ");
  CHECK(f.text().substr(lines[1].begin, lines[1].end - lines[1].begin) == "old road ");  // its space hangs
  CHECK(f.text().substr(lines[2].begin, lines[2].end - lines[2].begin) == "song");
  CHECK(TextField::line_of(lines, 0) == 0);
  CHECK(TextField::line_of(lines, 8) == 1);  // at a break: the next line's start
  CHECK(TextField::line_of(lines, f.text().size()) == 2);
  const TextField word = typed("lanternlight!");
  const auto broken = word.wrap(50, tens);
  REQUIRE(broken.size() == 3);
  CHECK(broken[0].end == 5);
  CHECK(broken[2].end == 13);
  const auto none = TextField().wrap(50, tens);
  REQUIRE(none.size() == 1);
  CHECK(none[0].end == 0);
  // Narrower than one character: one a line, so that it ends.
  CHECK(typed("abc").wrap(1, tens).size() == 3);
}

TEST_CASE("a last line of one short word takes the word before it with it (D451)") {
  const auto told = [](std::string_view words, float width) {
    const TextField f(words, words.size() + 4);
    std::vector<TextField::Line> lines = f.wrap(width, tens);
    const std::size_t before = lines.size();
    keep_last_word_company(f.text(), lines, width, tens);
    CHECK(lines.size() == before);
    std::string all;
    std::size_t at = 0;
    for (const TextField::Line& line : lines) {
      CHECK(line.begin == at);  // nothing lost, nothing twice
      at = line.end;
      all += (all.empty() ? "" : "|") + f.text().substr(line.begin, line.end - line.begin);
    }
    CHECK(at == f.text().size());
    return all;
  };
  CHECK(told("Answers in 0.6 s", 150) == "Answers in |0.6 s");
  CHECK(told("one for each job, each under its own name.", 240) == "one for each job, each |under its own name.");
  CHECK(told("give one to each job under its name", 310) == "give one to each job under |its name");
  // Left as they are: a line's worth, a word over a third of the width, two words, and a line of one word before.
  CHECK(told("Answers in", 150) == "Answers in");
  CHECK(told("Answers at once", 110) == "Answers at |once");
  CHECK(told("a boat to the far landing", 170) == "a boat to the far |landing");
  CHECK(told("lantern-keeper a", 140) == "lantern-keeper |a");
  // Never a last line longer than the one before, nor wider than the room; and no part of a broken word.
  CHECK(told("a riverwarden s", 135) == "a riverwarden |s");
  CHECK(told("lanternlight", 100) == "lanternlig|ht");
  CHECK(told("", 100) == "");
}

namespace {

// The wrapping as it was before 2026-11-29, measuring the run at every character: the reference the faster one must
// match break for break.
std::vector<TextField::Line> wrapped_slowly(const TextField& f, float width, float (*measure)(std::string_view)) {
  const std::string& text = f.text();
  std::vector<TextField::Line> lines;
  std::size_t begin = 0;
  const std::size_t n = text.size();
  if (n == 0) {
    lines.push_back(TextField::Line{0, 0});
    return lines;
  }
  const auto next = [&](std::size_t at) {
    do {
      ++at;
    } while (at < n && !grace::view::at_boundary(text, at));
    return at;
  };
  while (begin < n) {
    std::size_t fit = begin;
    std::size_t last_break = begin;
    std::size_t at = begin;
    while (at < n) {
      const std::size_t after = next(at);
      if (measure(std::string_view(text).substr(begin, after - begin)) > width && text[at] != ' ') {
        break;
      }
      fit = after;
      if (text[at] == ' ') {
        last_break = after;
      }
      at = after;
    }
    std::size_t end = fit;
    if (fit < n && last_break > begin) {
      end = last_break;
    }
    if (end == begin) {
      end = next(begin);
    }
    lines.push_back(TextField::Line{begin, end});
    begin = end;
  }
  return lines;
}

// Widths that differ by character, as a proportional face's do: an i narrow, an m wide, a space between.
float proportional(std::string_view run) {
  float w = 0;
  for (std::size_t at = 0; at < run.size(); ++at) {
    const auto b = static_cast<unsigned char>(run[at]);
    if ((b & 0xC0u) == 0x80u) {
      continue;
    }
    w += b == 'i' ? 3.5f : b == 'm' ? 13.0f : b == ' ' ? 4.0f : b >= 0x80 ? 11.0f : 7.0f + static_cast<float>(b % 5);
  }
  return w;
}

}  // namespace

TEST_CASE("wrapping by doubling and halving breaks where measuring every character did (EldenNet's fuzz run)") {
  // Invented texts: words of every length, runs of spaces, a word longer than any line, and two-byte characters.
  std::uint32_t state = 12345;
  const auto random = [&](std::uint32_t below) {
    state = state * 1664525u + 1013904223u;
    return (state >> 8) % below;
  };
  static constexpr const char* kPieces[] = {"lamp", "i", "mm", "a", "lanternlight", "é", "harbourmaster's", "  ",
                                            "  ", "tide", "smallest", "wick", "ü", "imminently"};
  for (int round = 0; round < 300; ++round) {
    std::string text;
    const std::uint32_t words = 1 + random(round % 7 == 0 ? 400 : 40);
    for (std::uint32_t w = 0; w < words; ++w) {
      text += kPieces[random(sizeof kPieces / sizeof kPieces[0])];
      if (random(4) != 0) {
        text += ' ';
      }
    }
    const TextField f(text, 1u << 20);
    REQUIRE(f.text() == text);
    for (const float width : {1.0f, 9.0f, 40.0f, 75.5f, 120.0f, 333.0f, 1000.0f, 1e6f}) {
      CAPTURE(round);
      CAPTURE(width);
      const auto fast = f.wrap(width, proportional);
      const auto slow = wrapped_slowly(f, width, proportional);
      REQUIRE(fast.size() == slow.size());
      for (std::size_t i = 0; i < fast.size(); ++i) {
        CHECK(fast[i].begin == slow[i].begin);
        CHECK(fast[i].end == slow[i].end);
      }
    }
  }
}

TEST_CASE("wrapping a long paragraph measures a few times a line, not once a character (EldenNet's fuzz run)") {
  std::string text;
  for (int i = 0; i < 2000; ++i) {
    text += "the lamplighter walks the harbour wall ";
  }
  const TextField f(text, 1u << 20);
  static std::size_t measured = 0;
  measured = 0;
  const auto lines = f.wrap(600, [](std::string_view run) {
    measured += run.size();
    return tens(run);
  });
  CHECK(lines.size() > 1000);
  // Each line of about 60 characters, measured in runs of at most twice its length a dozen times: far below the
  // quadratic count, about 1,800 bytes a line, that measuring every character's run cost.
  MESSAGE("bytes measured a line: ", measured / lines.size());
  CHECK(measured / lines.size() < 1000);
}

TEST_CASE("↑ and ↓ in a wrapped field keep the caret's x, and leave at the ends") {
  TextField f = typed("hums an old road song");
  auto lines = f.wrap(80, tens);
  f.place(3);  // "hum|s"
  f.move_line(1, lines, false, tens);
  CHECK(f.caret() == 11);  // "old|"
  f.move_line(1, lines, false, tens);
  CHECK(f.caret() == 20);  // "son|g"
  f.move_line(1, lines, false, tens);
  CHECK(f.caret() == f.text().size());
  f.move_line(-1, lines, true, tens);
  CHECK(f.selected());
  f.place(2);
  f.move_line(-1, lines, false, tens);
  CHECK(f.caret() == 0);
  // From the end of a long first line, the caret stays before the next line's break.
  f.place(7);  // "hums an|"
  f.move_line(1, lines, false, tens);
  CHECK(f.caret() == 15);
}

TEST_CASE("a click: the boundary nearest the pointer") {
  const TextField f = typed("lamp");
  CHECK(f.offset_at(0, 4, -5, tens) == 0);
  CHECK(f.offset_at(0, 4, 4, tens) == 0);
  CHECK(f.offset_at(0, 4, 6, tens) == 1);
  CHECK(f.offset_at(0, 4, 200, tens) == 4);
}

TEST_CASE("a cap in characters as well as bytes (an editor's field, D217)") {
  TextField f("lamplight", 1024, 5);
  CHECK(f.text() == "lampl");
  CHECK_FALSE(f.type(U'x'));
  f.select_all();
  CHECK(f.type(U'\u00E9'));  // over a selection: its characters given back first
  CHECK(f.text() == "\u00E9");
  CHECK(f.paste("abcdefgh"));
  CHECK(f.text() == "\u00E9abcd");
  CHECK(f.characters() == 5);
}

TEST_CASE("a face finds each glyph it holds, at its offset or by halving, and none it lacks") {
  // Invented tables: one unbroken from the space, one with gaps and a run far above it.
  std::vector<grace::view::Glyph> table;
  for (std::uint32_t c = 32; c < 127; ++c) {
    table.push_back(grace::view::Glyph{c, static_cast<float>(c)});
  }
  for (const std::uint32_t c : {0xA0u, 0xE9u, 0x2014u, 0x2192u, 0x1F600u}) {
    table.push_back(grace::view::Glyph{c, static_cast<float>(c)});
  }
  grace::view::Face face;
  face.glyphs = table;
  for (const grace::view::Glyph& g : table) {
    const grace::view::Glyph* found = face.find(g.code_point);
    REQUIRE(found != nullptr);
    CHECK(found->code_point == g.code_point);
  }
  for (const std::uint32_t c : {0u, 31u, 127u, 0xA1u, 0x2015u, 0x10FFFFu}) {
    CHECK(face.find(c) == nullptr);
  }
  std::vector<grace::view::Glyph> sparse{{65, 1}, {67, 1}, {70, 1}};
  face.glyphs = sparse;
  CHECK(face.find(67) == &sparse[1]);  // its offset holds another glyph: found by halving
  CHECK(face.find(70) == &sparse[2]);
  CHECK(face.find(66) == nullptr);
  face.glyphs = {};
  CHECK(face.find(65) == nullptr);
}
