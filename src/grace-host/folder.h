// SPDX-License-Identifier: MIT
// folder.h: GraceUI's own files checked against graceui.toml at start (§2.9's table, D335): what GraceUI neither loads
// nor serves, and the line GraceUI › Compatibility shows for its folder.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace grace::host::folder {

// Checks every file graceui.toml lists outside web/ (graceui.dll, the fonts, the licence and notices) by size and
// SHA-256 (grace::serve::check_folder), once, on the init thread before GraceUI's fonts are read. Where files fail,
// or the list cannot be read, one log line and one of GraceUI's own notices name what failed by its name in the
// folder, never a path (PV5). A folder with no graceui.toml (a build's; a release always carries one) is not checked,
// with a log line and no notice.
void check() noexcept;

// Whether the file of that name in GraceUI's folder ("fonts/Cinzel-Bold.ttf"; a backslash reads as '/') failed its
// check: GraceUI does not load it, and leaves it out as a missing one is left out.
bool failed(std::string_view name) noexcept;

// The check's outcome, for GraceUI › Compatibility: "pass", "warn" (no list to check by) or "fail", and its words.
struct Outcome {
  std::string state;
  std::string detail;
};
Outcome outcome() noexcept;

// GraceUI's own notice for files that failed, the names joined: three at most, then how many more (tests).
std::string notice_words(const std::vector<std::string>& failed);

}  // namespace grace::host::folder
