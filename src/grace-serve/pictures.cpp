// pictures.cpp: the picture route's path (D370). See pictures.h.
#include "grace/serve/pictures.h"

#include <array>

namespace grace::serve {

namespace {

bool name_chars(std::string_view s) noexcept {
  if (s.empty() || s.size() > 64) {
    return false;
  }
  for (const char ch : s) {
    if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '.' || ch == '_' || ch == '-')) {
      return false;
    }
  }
  return true;
}

// A name Windows keeps for a device, whatever follows a '.': a folder or a file "nul.jpg" would be the device.
bool device_name(std::string_view name) noexcept {
  const std::string_view stem = name.substr(0, name.find('.'));
  constexpr std::array<std::string_view, 4> kNames = {"con", "prn", "aux", "nul"};
  for (const std::string_view n : kNames) {
    if (stem == n) {
      return true;
    }
  }
  return stem.size() == 4 && (stem.substr(0, 3) == "com" || stem.substr(0, 3) == "lpt") && stem[3] >= '0' &&
         stem[3] <= '9';
}

}  // namespace

bool picture_key(std::string_view key) noexcept {
  return name_chars(key) && key != "." && key != ".." && !device_name(key);
}

bool parse_picture_path(std::string_view path, PicturePath& out) noexcept {
  if (!path.starts_with(kPictureRoutePrefix)) {
    return false;
  }
  const std::string_view rest = path.substr(kPictureRoutePrefix.size());
  const std::size_t slash = rest.find('/');
  if (slash == std::string_view::npos) {
    return false;
  }
  const std::string_view space = rest.substr(0, slash);
  const std::string_view key = rest.substr(slash + 1);
  if (!name_chars(space) || space == "." || space == ".." || device_name(space) || !picture_key(key)) {
    return false;  // a key holds no '/', so a second slash is refused here too
  }
  out.space = space;
  out.key = key;
  return true;
}

}  // namespace grace::serve
