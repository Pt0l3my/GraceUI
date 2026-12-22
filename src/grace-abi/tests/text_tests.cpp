// The string checks (text.h): UTF-8 that decodes, and the shapes of an id, a display name, caps and a notice's text.
#include <doctest/doctest.h>

#include <string>
#include <string_view>

#include "grace/abi/text.h"
#include "graceui.h"

using namespace grace::abi;
using namespace std::string_view_literals;

TEST_CASE("UTF-8: every well-formed sequence decodes, and nothing else") {
  CHECK(valid_utf8(""));
  CHECK(valid_utf8("plain"));
  CHECK(valid_utf8("caf\xC3\xA9"));                  // é, two bytes
  CHECK(valid_utf8("\xE3\x81\x82"));                 // あ, three bytes
  CHECK(valid_utf8("\xF0\x9F\x98\x80"));             // U+1F600, four bytes
  CHECK(valid_utf8("\xF4\x8F\xBF\xBF"));             // U+10FFFF, the last code point

  CHECK_FALSE(valid_utf8("\x80"));                   // a continuation byte alone
  CHECK_FALSE(valid_utf8("\xC3"));                   // a lead byte with nothing after it
  CHECK_FALSE(valid_utf8("\xE3\x81"));               // a three-byte sequence cut short
  CHECK_FALSE(valid_utf8("\xC0\xAF"));               // an overlong '/'
  CHECK_FALSE(valid_utf8("\xE0\x80\xAF"));           // another
  CHECK_FALSE(valid_utf8("\xF0\x80\x80\xAF"));       // and another
  CHECK_FALSE(valid_utf8("\xED\xA0\x80"));           // U+D800, a surrogate
  CHECK_FALSE(valid_utf8("\xED\xBF\xBF"));           // U+DFFF
  CHECK_FALSE(valid_utf8("\xF4\x90\x80\x80"));       // U+110000, beyond Unicode
  CHECK_FALSE(valid_utf8("\xF8\x88\x80\x80\x80"));   // a five-byte form
  CHECK_FALSE(valid_utf8("\xFF"));
  CHECK_FALSE(valid_utf8("ok\xC3("));                // a lead byte followed by ASCII

  std::size_t at = 0;
  char32_t point = 0;
  const std::string_view mixed = "a\xC3\xA9\xF0\x9F\x98\x80";
  REQUIRE(next_code_point(mixed, at, point));
  CHECK(point == U'a');
  REQUIRE(next_code_point(mixed, at, point));
  CHECK(point == 0xE9);
  REQUIRE(next_code_point(mixed, at, point));
  CHECK(point == 0x1F600);
  CHECK(at == mixed.size());
  CHECK_FALSE(next_code_point(mixed, at, point));  // nothing left
}

TEST_CASE("an id is 3 to 32 of a-z, 0-9 and '-'") {
  CHECK(valid_id("eldennet"));
  CHECK(valid_id("abc"));
  CHECK(valid_id("hello-notice"));
  CHECK(valid_id("mod-2"));
  CHECK(valid_id(std::string(32, 'a')));
  CHECK_FALSE(valid_id("ab"));                      // too short
  CHECK_FALSE(valid_id(std::string(33, 'a')));      // too long
  CHECK_FALSE(valid_id("Elden"));                   // a capital
  CHECK_FALSE(valid_id("my mod"));                  // a space
  CHECK_FALSE(valid_id("my_mod"));                  // an underscore
  CHECK_FALSE(valid_id("caf\xC3\xA9"));             // beyond ASCII
  CHECK_FALSE(valid_id(""));
  CHECK_FALSE(valid_id("ab\0c"sv));                 // a NUL inside
}

TEST_CASE("a display name is 1 to 64 bytes of UTF-8 text") {
  CHECK(valid_name("Hello notice"));
  CHECK(valid_name("Caf\xC3\xA9 des r\xC3\xAAves"));
  CHECK(valid_name(std::string(64, 'n')));
  CHECK_FALSE(valid_name(""));
  CHECK_FALSE(valid_name(std::string(65, 'n')));
  CHECK_FALSE(valid_name("two\nlines"));            // a name is one line
  CHECK_FALSE(valid_name("tab\there"));
  CHECK_FALSE(valid_name("bell\x07"));
  CHECK_FALSE(valid_name("del\x7F"));
  CHECK_FALSE(valid_name("c1\xC2\x85"));            // U+0085, a C1 control
  CHECK_FALSE(valid_name("bad\xC3"));
}

TEST_CASE("caps are cap names separated by single spaces") {
  CHECK(valid_caps(""));
  CHECK(valid_caps("notices"));
  CHECK(valid_caps("notices panels input"));
  CHECK_FALSE(valid_caps(" notices"));
  CHECK_FALSE(valid_caps("notices "));
  CHECK_FALSE(valid_caps("notices  panels"));
  CHECK_FALSE(valid_caps("Notices"));
  CHECK_FALSE(valid_caps("notices,panels"));
  CHECK_FALSE(valid_caps(std::string(33, 'c')));    // a name longer than an id may be
  std::string many;
  while (many.size() < 256) {
    many += many.empty() ? "abcdefg" : " abcdefg";
  }
  CHECK_FALSE(valid_caps(many));                    // past 256 bytes
}

TEST_CASE("a notice's text is 1 to 512 bytes of UTF-8, line feeds allowed") {
  CHECK(valid_notice_text("Saved."));
  CHECK(valid_notice_text("First line\nsecond line"));
  CHECK(valid_notice_text("\xE3\x81\x82\xE3\x81\x84"));
  CHECK(valid_notice_text(std::string(512, 'x')));
  CHECK_FALSE(valid_notice_text(""));
  CHECK_FALSE(valid_notice_text(std::string(513, 'x')));
  CHECK_FALSE(valid_notice_text("carriage\rreturn"));
  CHECK_FALSE(valid_notice_text("tab\t"));
  CHECK_FALSE(valid_notice_text("\xED\xA0\x80"));
}

TEST_CASE("a notice's {menu_key} is the menu key's name, wherever and however often it stands (ABI 1.21, D393)") {
  const auto filled = [](std::string_view text, std::string_view key, std::size_t room = 1024) {
    std::string out(room, '#');
    out.resize(fill_menu_key(text, key, out.data(), room));
    return out;
  };
  CHECK(filled("Press {menu_key} to begin.", "F5") == "Press F5 to begin.");
  CHECK(filled("{menu_key}", "PageDown") == "PageDown");
  CHECK(filled("{menu_key}, then {menu_key}{menu_key}", "F6") == "F6, then F6F6");
  CHECK(filled("Press {menu_key}.", "") == "Press the menu key.");  // a key with no name
  for (const char* as_it_is :
       {"No key here.", "{menu_key", "menu_key}", "{Menu_key} { menu_key}", "{{menu_ke}y}", "\u2192"}) {
    CHECK(filled(as_it_is, "F5") == as_it_is);
  }
  CHECK(filled("{{menu_key}}", "F5") == "{F5}");
  // The longest text of nothing else, with a name as long as any may be: the whole of it fits twice a notice's room.
  std::string longest;
  while (longest.size() + 10 <= GRACEUI_NOTICE_TEXT_MAX) {
    longest += "{menu_key}";
  }
  CHECK(filled(longest, std::string(20, 'K')) == std::string(51 * 20, 'K'));
  // Past the room, whole characters only, and nothing after the first that does not fit.
  CHECK(filled("ab\u00e9{menu_key}", "F5", 3) == "ab");
  CHECK(filled("ab{menu_key}cd", "\u00e9\u00e9", 5) == "ab\u00e9");
  CHECK(filled("ab{menu_key}cd", "F5", 0).empty());
}

TEST_CASE("a name too long for its room keeps its end, from a character's start (the review's L12)") {
  using grace::abi::utf8_tail_start;
  CHECK(utf8_tail_start("second-copy\\graceui.dll", 64) == 0);  // it fits: whole
  const std::string_view ascii = "abcdefghij";
  CHECK(utf8_tail_start(ascii, 4) == 6);  // "ghij"
  // "x" then three of U+3042 (three bytes each) then "\\graceui.dll": a cut inside a character moves past it.
  const std::string_view mixed = "x\xE3\x81\x82\xE3\x81\x82\xE3\x81\x82\\graceui.dll";
  const std::size_t tail = 12;  // "\\graceui.dll"
  CHECK(utf8_tail_start(mixed, tail) == mixed.size() - tail);
  CHECK(utf8_tail_start(mixed, tail + 1) == mixed.size() - tail);      // one byte of U+3042: not kept
  CHECK(utf8_tail_start(mixed, tail + 2) == mixed.size() - tail);      // two of its three: not kept
  CHECK(utf8_tail_start(mixed, tail + 3) == mixed.size() - tail - 3);  // the whole character
  std::size_t at = utf8_tail_start(mixed, tail + 5);
  CHECK(grace::abi::valid_utf8(mixed.substr(at)));
  CHECK(utf8_tail_start("", 0) == 0);
  CHECK(utf8_tail_start("\xE3\x81\x82", 2) == 3);  // nothing whole fits: empty
}

TEST_CASE("a log line that seems to name a place on the player's machine is caught (PV3, D282)") {
  using grace::abi::names_a_path;
  CHECK(names_a_path("could not read C:\\Games\\x"));
  CHECK(names_a_path("at d:/steam/x"));
  CHECK(names_a_path("share \\\\pc\\games"));
  CHECK(names_a_path("in \\USERS\\someone"));
  CHECK(names_a_path("in /home/someone"));
  CHECK(names_a_path("in /Users/someone"));
  CHECK(names_a_path("in /root/x"));                    // D291
  CHECK(names_a_path("on /run/media/deck/card/x"));     // a Steam Deck's SD card
  CHECK(names_a_path("on /media/someone/x"));
  CHECK(names_a_path("on /mnt/games/x"));
  CHECK(names_a_path("in /var/home/someone"));
  CHECK(names_a_path("in ~/games"));
  CHECK_FALSE(names_a_path("the menu's key is F5"));
  CHECK_FALSE(names_a_path("a second copy at second-copy\\graceui.dll idles"));  // a folder's tail, as the notice keeps
  CHECK_FALSE(names_a_path("ratio 3:2 at 16:9"));
  CHECK_FALSE(names_a_path("x:"));
  CHECK_FALSE(names_a_path(""));
}

TEST_CASE("a log line that seems to name an address, a SteamID or a key is caught too (PV3, PV6, PV7, D348)") {
  using grace::abi::names_something_personal;
  const auto has = [](const std::string& text) { return names_something_personal(text); };
  // Invented values, built in parts.
  CHECK(has("paired with " + std::string("192.") + "168.40.7"));
  CHECK(has("paired with " + std::string("10.") + "1.2.3."));  // a sentence's full stop after it
  CHECK(has("from [" + std::string("2001:") + "db8:4:2::17]:8642"));
  CHECK(has("from " + std::string("fe80") + "::1c:2d"));
  CHECK(has("asked by someone" + std::string("@") + "example.org today"));
  CHECK(has("player " + std::string("7656119") + "8000000001"));
  CHECK(has("key " + std::string("sk") + "-abcdefghijklmnop1234"));
  CHECK(has("Authorization: " + std::string("Bearer") + " abcdefghijklmnop.qrst"));
  CHECK(has("the " + std::string("api_") + "key = abcd1234efgh"));
  CHECK(has("the " + std::string("API") + "-KEY: abcd1234efgh"));
  // GraceUI's own lines, and what only looks like one of them.
  CHECK_FALSE(has("serving the browser view on http://127.0.0.1:41234/"));
  CHECK_FALSE(has("listening on [::1]:41234 and 0.0.0.0 never"));
  CHECK_FALSE(has("GraceUI 0.2.124 started (ABI 1.14); Dear ImGui 1.93.0"));
  CHECK_FALSE(has("a library v1.2.3.4, version " + std::string("10.20.") + "30.40, Version: 1.2.3.4"));
  CHECK_FALSE(has("1.2.3.4.5 is no address, nor 300.1.1.1, nor 1.2.3.4567"));
  CHECK_FALSE(has("grace::host::input took it at 12:34:56; ratio 3:2"));
  CHECK_FALSE(has("add::face and cafe::bead hold no digit"));
  CHECK_FALSE(has("someone@localhost, an @ alone, a@b.c"));
  CHECK_FALSE(has("76561198000000001234 is too long a number"));
  CHECK_FALSE(has("task-abcdefghijklmnopqrst, bearer of news, the api key is set"));
  CHECK_FALSE(has(""));
}

TEST_CASE("the scrubs catch the forms a review found them missing (D352)") {
  using grace::abi::names_something_personal;
  const auto has = [](const std::string& text) { return names_something_personal(text); };
  const std::string value = std::string("abcd1234") + "efgh5678";
  const std::string letters = std::string("abcdefghij") + "klmnopqrstuvwx";
  // A key's name in its common forms: a space, a quoted JSON name, a prefix, and token, secret and password.
  CHECK(has("the " + std::string("API") + " key: " + value));
  CHECK(has("settings {\"" + std::string("api_") + "key\":\"" + value + "\", \"model\":\"x\"}"));
  CHECK(has(std::string("OPENAI_") + "API_KEY=" + value));
  CHECK(has("header " + std::string("x-api") + "-key: " + value));
  CHECK(has(std::string("client_") + "secret = '" + value + "'"));
  CHECK(has(std::string("access_") + "token=" + value));
  CHECK(has(std::string("Pass") + "word: " + value));
  // Providers' own shapes, with no name before them.
  CHECK(has("key " + std::string("gsk") + "_" + letters));
  CHECK(has("key " + std::string("xai") + "-" + letters));
  CHECK(has("key " + std::string("hf") + "_" + letters));
  CHECK(has("key " + std::string("ghp") + "_" + letters));
  CHECK(has("key " + std::string("AI") + "za" + letters + letters));
  // An IPv6 address after a label and one colon; an IPv4 address after an ellipsis.
  CHECK(has("relay " + std::string("IP:") + "2001:db8::17"));
  CHECK(has("relay " + std::string("host:") + "2001:db8::17"));
  CHECK(has("relay " + std::string("ipv6:") + "2001:db8:4:2::17 now"));
  CHECK(has("connecting..." + std::string("192.") + "0.2.17 now"));
  CHECK(has("connecting." + std::string("192.") + "0.2.17"));
  // SteamIDs in their older forms.
  CHECK(has("player " + std::string("STEAM_") + "1:0:12345678"));
  CHECK(has("player " + std::string("[U:") + "1:12345678]"));
  // Still none of these.
  CHECK_FALSE(has("the API key is set; api_key=(none); hotkey: F5; max_tokens=4096; tokens: 1234"));
  CHECK_FALSE(has("a token was dropped, the secretary: abcdefghij, a monkey: abcdefghijk"));
  CHECK_FALSE(has("at 12:34:56, id:12:34, grace::host::input, ratio 3:2"));
  CHECK_FALSE(has("1.2.3.4.5 is no address; v1.2.3.4 is a version; STEAM_ alone; [U:1:] alone"));
  CHECK_FALSE(has("gsk_short, xai-short, hf_short, AIzaShort"));
  // "sk-" and sixteen of its characters is a key; fifteen is not.
  CHECK(has("key " + std::string("sk") + "-" + letters.substr(0, 16)));
  CHECK_FALSE(has("key " + std::string("sk") + "-" + letters.substr(0, 15)));
}
