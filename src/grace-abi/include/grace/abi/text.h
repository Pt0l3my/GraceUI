// text.h: the checks a mod's strings pass before GraceUI keeps or shows them (D73): UTF-8 that decodes, and the shapes of
// an id, a display name, a list of caps and a notice's text. Pure: no Win32, no allocation.
#pragma once

#include <cstddef>
#include <string_view>

namespace grace::abi {

// Decodes the code point at `text[at]` and moves `at` past it; false for a byte sequence that is not UTF-8 (a stray or
// missing continuation byte, an overlong form, a surrogate, or beyond U+10FFFF), leaving `at` where it was.
bool next_code_point(std::string_view text, std::size_t& at, char32_t& point) noexcept;

// Every byte of `text` is UTF-8.
bool valid_utf8(std::string_view text) noexcept;

// A mod's id (D75): 3 to 32 of a-z, 0-9 and '-'.
bool valid_id(std::string_view id) noexcept;

// A display name: 1 to 64 bytes of UTF-8 with no control character.
bool valid_name(std::string_view name) noexcept;

// A mod's caps: empty, or cap names (1 to 32 of a-z, 0-9 and '-') separated by single spaces, 256 bytes at most.
bool valid_caps(std::string_view caps) noexcept;

// A notice's text: 1 to 512 bytes of UTF-8 with no control character but the line feed.
bool valid_notice_text(std::string_view text) noexcept;

// `text` with each "{menu_key}" in it (ABI 1.21, D393) replaced by `key`, the name of the key that opens the menu, or
// by "the menu key" if it has none, written into `out` of `room` bytes; answers its length. A text that holds none is
// copied as it is. What does not fit is left out, whole characters only: twice GRACEUI_NOTICE_TEXT_MAX holds any text
// of that length with a name of up to 20 bytes in it, longer than any key's.
std::size_t fill_menu_key(std::string_view text, std::string_view key, char* out, std::size_t room) noexcept;

// Where to start `text` so that its end fits in `room` bytes and it begins on a character, not inside one: 0 if the
// whole fits. A name too long for its notice keeps its end, the file's own name (L12).
std::size_t utf8_tail_start(std::string_view text, std::size_t room) noexcept;

// A line that seems to name a place on the player's machine (PV3, D282): a drive ("C:\", "d:/"), a share ("\\"), a
// home folder ("\Users\", "/home/", "/Users/", "/root/", "/var/home/", "~/") or a mount point ("/media/", "/run/media/",
// "/mnt/"), in any case (D291). GraceUI's log lines name none by rule; this keeps one that slipped out of the log file,
// which a player may send in a report.
bool names_a_path(std::string_view text) noexcept;

// A line that seems to name anything else personal (PV3, PV6, PV7; D348, after the fourth security review): an IPv4 or
// IPv6 address other than loopback's or the unspecified one (four numbers just after "v" or "version" are a version),
// an e-mail address, a SteamID or a key, the shapes the spike report's scan finds (D337, D346). GraceUI's log file and
// its Log page leave such a line out, as they leave out one that names a path: a mod's own lines may hold one (D323).
// It allocates nothing, so that any thread may log.
bool names_something_personal(std::string_view text) noexcept;

}  // namespace grace::abi
