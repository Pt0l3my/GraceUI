// text.cpp: the string checks of text.h.
#include "grace/abi/text.h"

#include <cstdint>

#include "graceui.h"

namespace grace::abi {
namespace {

bool continuation(std::string_view text, std::size_t at) noexcept {
  return at < text.size() && (static_cast<unsigned char>(text[at]) & 0xC0u) == 0x80u;
}

// No C0 control character, no DEL and no C1 control character; the line feed only where `line_feed` allows it.
bool printable(char32_t point, bool line_feed) noexcept {
  if (point == U'\n') {
    return line_feed;
  }
  return point >= 0x20 && !(point >= 0x7F && point <= 0x9F);
}

bool printable_text(std::string_view text, bool line_feed) noexcept {
  std::size_t at = 0;
  char32_t point = 0;
  while (at < text.size()) {
    if (!next_code_point(text, at, point) || !printable(point, line_feed)) {
      return false;
    }
  }
  return true;
}

bool id_char(char c) noexcept { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'; }

// The shapes of names_something_personal (D348), each a walk over the text: no allocation, as any thread may log.
bool digit(char c) noexcept { return c >= '0' && c <= '9'; }
bool letter(char c) noexcept { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool alnum(char c) noexcept { return digit(c) || letter(c); }
bool word_char(char c) noexcept { return alnum(c) || c == '_'; }
char lower(char c) noexcept { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }
int hex_value(char c) noexcept {
  if (digit(c)) {
    return c - '0';
  }
  const char l = lower(c);
  return l >= 'a' && l <= 'f' ? l - 'a' + 10 : -1;
}
bool starts_with_word(std::string_view text, std::size_t at, std::string_view word) noexcept {
  if (at + word.size() > text.size()) {
    return false;
  }
  for (std::size_t i = 0; i < word.size(); ++i) {
    if (lower(text[at + i]) != word[i]) {
      return false;
    }
  }
  return true;
}

// Four numbers just after "v", or after "version" and any spaces, colons or equals signs, are a version.
bool version_before(std::string_view text, std::size_t at) noexcept {
  if (at >= 1 && lower(text[at - 1]) == 'v' && (at == 1 || !alnum(text[at - 2]))) {
    return true;
  }
  std::size_t end = at;
  while (end > 0 && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == ':' || text[end - 1] == '=')) {
    --end;
  }
  return end >= 7 && starts_with_word(text, end - 7, "version") && (end == 7 || !alnum(text[end - 8]));
}

// Four numbers of up to 255 joined by dots, not inside a longer run of numbers and dots (a sentence's full stop may
// follow), and neither loopback's (127.x.x.x) nor the unspecified 0.0.0.0, nor a version.
bool names_an_ipv4(std::string_view text) noexcept {
  for (std::size_t at = 0; at < text.size(); ++at) {
    if (!digit(text[at]) || (at > 0 && (digit(text[at - 1]) || text[at - 1] == '.'))) {
      continue;
    }
    unsigned parts[4] = {};
    std::size_t i = at;
    bool shaped = true;
    for (int part = 0; part < 4 && shaped; ++part) {
      if (part > 0) {
        if (i >= text.size() || text[i] != '.') {
          shaped = false;
          break;
        }
        ++i;
      }
      std::size_t digits = 0;
      unsigned value = 0;
      while (i < text.size() && digit(text[i]) && digits < 4) {
        value = value * 10 + static_cast<unsigned>(text[i] - '0');
        ++i;
        ++digits;
      }
      shaped = digits >= 1 && digits <= 3 && value <= 255;
      parts[part] = value;
    }
    if (!shaped || (i < text.size() && digit(text[i])) ||
        (i + 1 < text.size() && text[i] == '.' && digit(text[i + 1])) || version_before(text, at)) {
      continue;
    }
    if (parts[0] == 127 || (parts[0] == 0 && parts[1] == 0 && parts[2] == 0 && parts[3] == 0)) {
      continue;
    }
    return true;
  }
  return false;
}

// Groups of one to four hex digits joined by colons, at most `max`.
bool ipv6_groups(std::string_view part, std::uint16_t* out, int max, int& count) noexcept {
  count = 0;
  if (part.empty()) {
    return true;
  }
  std::size_t start = 0;
  while (true) {
    const std::size_t end = part.find(':', start);
    const std::size_t stop = end == std::string_view::npos ? part.size() : end;
    const std::string_view group = part.substr(start, stop - start);
    if (group.empty() || group.size() > 4 || count >= max) {
      return false;
    }
    unsigned value = 0;
    for (const char c : group) {
      const int h = hex_value(c);
      if (h < 0) {
        return false;
      }
      value = value * 16 + static_cast<unsigned>(h);
    }
    out[count++] = static_cast<std::uint16_t>(value);
    if (end == std::string_view::npos) {
      return true;
    }
    start = end + 1;
  }
}

// An IPv6 address's text (eight groups, or fewer with one "::"), and whether it is loopback's (::1) or the unspecified
// one (::).
bool ipv6_address(std::string_view text, bool& special) noexcept {
  std::uint16_t groups[8] = {};
  const std::size_t gap = text.find("::");
  if (gap == std::string_view::npos) {
    int count = 0;
    if (!ipv6_groups(text, groups, 8, count) || count != 8) {
      return false;
    }
  } else {
    if (text.find("::", gap + 1) != std::string_view::npos) {
      return false;
    }
    std::uint16_t head[8] = {};
    std::uint16_t tail[8] = {};
    int heads = 0;
    int tails = 0;
    if (!ipv6_groups(text.substr(0, gap), head, 8, heads) || !ipv6_groups(text.substr(gap + 2), tail, 8, tails) ||
        heads + tails > 7) {
      return false;
    }
    for (int i = 0; i < heads; ++i) {
      groups[i] = head[i];
    }
    for (int i = 0; i < tails; ++i) {
      groups[8 - tails + i] = tail[i];
    }
  }
  bool zeros = true;
  for (int i = 0; i < 7; ++i) {
    zeros = zeros && groups[i] == 0;
  }
  special = zeros && groups[7] <= 1;
  return true;
}

// A run of hex digits and colons standing alone (no letter, digit or colon either side), with a digit in it, that
// reads as an IPv6 address other than loopback's or the unspecified one: a C++ name ("grace::host") or a time
// ("12:34:56") is none.
bool names_an_ipv6(std::string_view text) noexcept {
  std::size_t at = 0;
  while (at < text.size()) {
    if (hex_value(text[at]) < 0 && text[at] != ':') {
      ++at;
      continue;
    }
    std::size_t end = at;
    bool has_digit = false;
    while (end < text.size() && (hex_value(text[end]) >= 0 || text[end] == ':')) {
      has_digit = has_digit || digit(text[end]);
      ++end;
    }
    const bool alone = (at == 0 || !alnum(text[at - 1])) && (end == text.size() || !alnum(text[end]));
    bool special = false;
    if (alone && has_digit && ipv6_address(text.substr(at, end - at), special) && !special) {
      return true;
    }
    at = end;
  }
  return false;
}

// An e-mail address: one character of a mailbox's before the "@", and after it a domain with a dot followed by two
// letters.
bool names_an_email(std::string_view text) noexcept {
  const auto local = [](char c) { return alnum(c) || c == '.' || c == '_' || c == '%' || c == '+' || c == '-'; };
  for (std::size_t at = 1; at < text.size(); ++at) {
    if (text[at] != '@' || !local(text[at - 1])) {
      continue;
    }
    std::size_t i = at + 1;
    if (i >= text.size() || !(alnum(text[i]) || text[i] == '-')) {
      continue;
    }
    for (; i < text.size() && (alnum(text[i]) || text[i] == '-' || text[i] == '.'); ++i) {
      if (text[i] == '.' && text[i - 1] != '.' && i + 2 < text.size() && letter(text[i + 1]) && letter(text[i + 2])) {
        return true;
      }
    }
  }
  return false;
}

// A SteamID: 7656119 and ten more digits, not inside a longer number.
bool names_a_steam_id(std::string_view text) noexcept {
  constexpr std::string_view kStart = "7656119";
  for (std::size_t at = text.find(kStart); at != std::string_view::npos; at = text.find(kStart, at + 1)) {
    const std::size_t end = at + 17;
    if ((at > 0 && digit(text[at - 1])) || end > text.size() || (end < text.size() && digit(text[end]))) {
      continue;
    }
    bool digits = true;
    for (std::size_t i = at + kStart.size(); i < end; ++i) {
      digits = digits && digit(text[i]);
    }
    if (digits) {
      return true;
    }
  }
  return false;
}

// A key: "sk-" and sixteen or more of its characters, "Bearer" and a token of sixteen or more, or "api key", "api_key",
// "api-key" or "apikey" with a colon or an equals sign and eight or more characters, each at the start of a word.
bool names_a_key(std::string_view text) noexcept {
  const auto run = [&](std::size_t from, auto&& in) {
    std::size_t n = 0;
    while (from + n < text.size() && in(text[from + n])) {
      ++n;
    }
    return n;
  };
  for (std::size_t at = 0; at < text.size(); ++at) {
    if (at > 0 && word_char(text[at - 1])) {
      continue;
    }
    if (starts_with_word(text, at, "sk-") &&
        run(at + 3, [](char c) { return word_char(c) || c == '-'; }) >= 16) {
      return true;
    }
    if (starts_with_word(text, at, "bearer")) {
      const std::size_t spaces = run(at + 6, [](char c) { return c == ' ' || c == '\t'; });
      const auto token = [](char c) {
        return alnum(c) || c == '.' || c == '_' || c == '~' || c == '+' || c == '/' || c == '-';
      };
      if (spaces > 0 && run(at + 6 + spaces, token) >= 16) {
        return true;
      }
    }
    if (starts_with_word(text, at, "api")) {
      std::size_t i = at + 3;
      if (i < text.size() && (text[i] == '_' || text[i] == '-')) {
        ++i;
      }
      if (!starts_with_word(text, i, "key")) {
        continue;
      }
      i += 3;
      i += run(i, [](char c) { return c == ' ' || c == '\t'; });
      if (i >= text.size() || (text[i] != ':' && text[i] != '=')) {
        continue;
      }
      ++i;
      i += run(i, [](char c) { return c == ' ' || c == '\t'; });
      if (run(i, [](char c) { return c != ' ' && c != '\t' && c != '\n'; }) >= 8) {
        return true;
      }
    }
  }
  return false;
}

}  // namespace

bool next_code_point(std::string_view text, std::size_t& at, char32_t& point) noexcept {
  if (at >= text.size()) {
    return false;
  }
  const auto lead = static_cast<unsigned char>(text[at]);
  std::size_t length = 0;
  char32_t value = 0;
  char32_t least = 0;
  if (lead < 0x80u) {
    point = lead;
    ++at;
    return true;
  }
  if ((lead & 0xE0u) == 0xC0u) {
    length = 2;
    value = lead & 0x1Fu;
    least = 0x80;
  } else if ((lead & 0xF0u) == 0xE0u) {
    length = 3;
    value = lead & 0x0Fu;
    least = 0x800;
  } else if ((lead & 0xF8u) == 0xF0u) {
    length = 4;
    value = lead & 0x07u;
    least = 0x10000;
  } else {
    return false;  // a continuation byte where a character should start, or 0xF8 and above
  }
  for (std::size_t i = 1; i < length; ++i) {
    if (!continuation(text, at + i)) {
      return false;
    }
    value = (value << 6) | (static_cast<unsigned char>(text[at + i]) & 0x3Fu);
  }
  if (value < least || value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF)) {
    return false;  // overlong, beyond Unicode, or a surrogate
  }
  point = value;
  at += length;
  return true;
}

bool valid_utf8(std::string_view text) noexcept {
  std::size_t at = 0;
  char32_t point = 0;
  while (at < text.size()) {
    if (!next_code_point(text, at, point)) {
      return false;
    }
  }
  return true;
}

bool valid_id(std::string_view id) noexcept {
  if (id.size() < 3 || id.size() > GRACEUI_ID_MAX) {
    return false;
  }
  for (const char c : id) {
    if (!id_char(c)) {
      return false;
    }
  }
  return true;
}

bool valid_name(std::string_view name) noexcept {
  return !name.empty() && name.size() <= GRACEUI_NAME_MAX && printable_text(name, false);
}

bool valid_caps(std::string_view caps) noexcept {
  if (caps.size() > GRACEUI_CAPS_MAX) {
    return false;
  }
  std::size_t word = 0;
  for (std::size_t i = 0; i < caps.size(); ++i) {
    if (caps[i] == ' ') {
      if (word == 0) {
        return false;  // a leading space, or two in a row
      }
      word = 0;
    } else if (!id_char(caps[i]) || ++word > GRACEUI_ID_MAX) {
      return false;
    }
  }
  return caps.empty() || word != 0;  // no trailing space
}

bool valid_notice_text(std::string_view text) noexcept {
  return !text.empty() && text.size() <= GRACEUI_NOTICE_TEXT_MAX && printable_text(text, true);
}

std::size_t utf8_tail_start(std::string_view text, std::size_t room) noexcept {
  if (text.size() <= room) {
    return 0;
  }
  std::size_t start = text.size() - room;
  while (start < text.size() && (static_cast<unsigned char>(text[start]) & 0xC0u) == 0x80u) {
    ++start;  // a continuation byte: the character it belongs to began before the cut
  }
  return start;
}

bool names_a_path(std::string_view text) noexcept {
  const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
  const auto has = [&](std::string_view part) {
    for (std::size_t at = 0; at + part.size() <= text.size(); ++at) {
      std::size_t i = 0;
      while (i < part.size() && lower(text[at + i]) == part[i]) {
        ++i;
      }
      if (i == part.size()) {
        return true;
      }
    }
    return false;
  };
  for (std::size_t at = 0; at + 2 < text.size(); ++at) {
    const char c = lower(text[at]);
    if (c >= 'a' && c <= 'z' && text[at + 1] == ':' && (text[at + 2] == '\\' || text[at + 2] == '/')) {
      return true;  // a drive
    }
  }
  // A share, a Windows home, and the homes and mount points of Linux, macOS and a Steam Deck (its SD card under
  // /run/media/), the user's own as ~/ too (D291, after the review of 2026-11-29).
  for (const std::string_view part : {std::string_view("\\\\"), std::string_view("\\users\\"),
                                      std::string_view("/users/"), std::string_view("/home/"),
                                      std::string_view("/root/"), std::string_view("/run/media/"),
                                      std::string_view("/media/"), std::string_view("/mnt/"),
                                      std::string_view("/var/home/"), std::string_view("~/")}) {
    if (has(part)) {
      return true;
    }
  }
  return false;
}

bool names_something_personal(std::string_view text) noexcept {
  return names_an_ipv4(text) || names_an_ipv6(text) || names_an_email(text) || names_a_steam_id(text) ||
         names_a_key(text);
}

}  // namespace grace::abi
