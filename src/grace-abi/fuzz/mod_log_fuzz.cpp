// SPDX-License-Identifier: MIT
// mod_log_fuzz.cpp: the log slot's line (D323) under libFuzzer. The first byte picks the level (any value, so unknown
// ones too), the second the room (0 to 255 bytes, GraceUI's own being 160), and the rest is the mod's text, so that
// every cut, control character and broken sequence is tried. Whatever comes in, a made line is NUL-terminated within
// its room, is UTF-8, holds no control character, starts with the id and its level's word, and is only refused for a
// reason the rules name.
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include "grace/abi/mod_log.h"
#include "grace/abi/text.h"

namespace {

void require(bool ok) {
  if (!ok) {
    std::abort();
  }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  if (size < 2) {
    return 0;
  }
  const std::uint32_t level = data[0] % 5;  // the three levels and two that are not
  const std::size_t room = data[1];
  const std::string bytes(data + 2, data + size);  // the text, copied: no cast outside D110's files
  const std::string_view text(bytes);
  constexpr std::string_view id = "fuzz-mod";
  std::vector<char> out(room + 1, '\x7F');  // one byte past the room, never written
  std::size_t length = 12345;
  const grace::abi::ModLogCheck check =
      grace::abi::mod_log_line(id, level, text, room == 0 ? nullptr : out.data(), room, length);
  require(out[room] == '\x7F');
  if (check != grace::abi::ModLogCheck::ok || room == 0) {
    require(length == 0);
    require(room == 0 || out[0] == '\0');
    if (check == grace::abi::ModLogCheck::level) {
      require(level > GRACEUI_LOG_ERROR);
    }
    if (check == grace::abi::ModLogCheck::text) {
      require(text.empty() || text.size() > grace::abi::kModLogTextMax || !grace::abi::valid_utf8(text));
    }
    return 0;
  }
  require(level <= GRACEUI_LOG_ERROR);
  require(length < room);
  require(out[length] == '\0');
  const std::string_view line(out.data(), length);
  require(grace::abi::valid_utf8(line));
  for (const char c : line) {
    const auto b = static_cast<unsigned char>(c);
    require(b >= 0x20 && b != 0x7F);
  }
  std::size_t at = 0;
  char32_t point = 0;
  while (at < line.size()) {
    require(grace::abi::next_code_point(line, at, point));
    require(!(point >= 0x80 && point < 0xA0));  // no C1 control either
  }
  // The id and its word come first where the room holds them.
  const std::string_view prefix = level == GRACEUI_LOG_INFO      ? "fuzz-mod info: "
                                  : level == GRACEUI_LOG_WARNING ? "fuzz-mod warning: "
                                                                 : "fuzz-mod error: ";
  if (room > prefix.size()) {
    require(line.starts_with(prefix));
  }
  return 0;
}
