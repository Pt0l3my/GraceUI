// pictures.h: the server's picture route (D370, proposal 0021 §3.4), its pure part: the route's path parsed and
// checked, before anything is read. No allocation, no clocks: unit-tested and fuzzed on Linux.
//
//   GET /api/picture/<space>/<key>
//
// <space> is 1 to 64 of a-z, 0-9, '.', '_' and '-', never "." or "..", and not a name Windows keeps for a device before
// its first '.'; <key> is a picture key (grace-pictures' valid_key, D369): the same characters, 1 to 64, and not a
// device's name before its first '.'. Nothing else: no escapes, no empty segment, no trailing slash, and no query (the
// route refuses one). The picture is the JPEG GraceUI keeps for the space's mod under the key; the browser draws it
// small where a node or a row's step shows it, so there is no route for a thumbnail.
#pragma once

#include <cstddef>
#include <string_view>

namespace grace::serve {

inline constexpr std::string_view kPictureRoutePrefix = "/api/picture/";

// A picture's bytes at most (EST: a JPEG of 512 pixels a side at quality 85 is some 40 to 200 KiB), and the pictures
// the worker may be asked for at once, so that a page of many pictured nodes queues rather than piles up (EST: half of
// the loopback listener's 16 HTTP connections).
inline constexpr std::size_t kMaxPictureBytes = std::size_t{1} << 20;
inline constexpr std::size_t kMaxPictureReads = 8;

// A parsed request: views into the path it came from.
struct PicturePath {
  std::string_view space;
  std::string_view key;
};

// Whether `key` is a picture key: 1 to 64 of a-z, 0-9, '.', '_' and '-', not a device's name before its first '.'.
bool picture_key(std::string_view key) noexcept;

// Whether `path` is the picture route's, and its parts if so.
bool parse_picture_path(std::string_view path, PicturePath& out) noexcept;

}  // namespace grace::serve
