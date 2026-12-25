// downloads.cpp: a given file's name (D464). See downloads.h.
#include "grace/serve/downloads.h"

#include <algorithm>
#include <array>

#include "ascii.h"

namespace grace::serve {
namespace {

// A name Windows keeps for a device, in any case, whatever follows a '.' or spaces before one.
bool device_name(std::string_view name) noexcept {
  std::string_view stem = name.substr(0, name.find('.'));
  while (!stem.empty() && stem.back() == ' ') {
    stem.remove_suffix(1);
  }
  constexpr std::array<std::string_view, 4> kNames = {"con", "prn", "aux", "nul"};
  if (std::any_of(kNames.begin(), kNames.end(), [&](std::string_view n) { return detail::iequals(stem, n); })) {
    return true;
  }
  return stem.size() == 4 && (detail::iequals(stem.substr(0, 3), "com") || detail::iequals(stem.substr(0, 3), "lpt")) &&
         detail::is_digit(stem[3]);
}

}  // namespace

bool file_name_ok(std::string_view name) noexcept {
  if (name.empty() || name.size() > kMaxFileName ||
      !(detail::is_alpha(name.front()) || detail::is_digit(name.front())) || device_name(name)) {
    return false;
  }
  for (const char c : name) {
    if (!detail::is_alpha(c) && !detail::is_digit(c) && std::string_view(" ._-").find(c) == std::string_view::npos) {
      return false;
    }
  }
  constexpr std::array<std::string_view, 5> kKinds = {".7z", ".zip", ".txt", ".json", ".toml"};
  return std::any_of(kKinds.begin(), kKinds.end(), [&](std::string_view kind) { return name.ends_with(kind); });
}

}  // namespace grace::serve
