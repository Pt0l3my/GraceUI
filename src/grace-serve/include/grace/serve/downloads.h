// downloads.h: the server's file route (D464), its pure part: the name of a file a space's answer gives the page to
// save. No allocation, no clocks: unit-tested on Linux.
//
//   GET /file, with the file's one-use ticket in the Grace-File-Ticket field
//
// A space answers a download command with a file's name and bytes; the result GraceUI sends the page that asked names a
// ticket, and the page fetches the bytes with it once and hands them to the browser to save. The space never names a
// path, and the server never opens one.
#pragma once

#include <cstddef>
#include <string_view>

namespace grace::serve {

inline constexpr std::string_view kFileRoute = "/file";
inline constexpr std::string_view kFileTicketField = "grace-file-ticket";
inline constexpr std::size_t kMaxFileName = 80;  // the protocol's file_name_max
inline constexpr std::size_t kMaxDownloads = 4;  // files waiting to be fetched at once: one a session, and two spare

// Whether `name` is one a file may be saved under: 1 to 80 letters, digits, spaces, '.', '_' and '-', the first a letter
// or a digit, ending in .7z, .zip, .txt, .json or .toml: an archive or plain text, never a program or a page; and not a
// name Windows keeps for a device before its first '.'.
bool file_name_ok(std::string_view name) noexcept;

}  // namespace grace::serve
