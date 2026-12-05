// SPDX-License-Identifier: MIT
// manifest_fuzz.cpp: graceui.toml's two readers under libFuzzer (D335, D348): the server's, for the web files it
// serves, and the host's, for the files outside web/ it checks before it loads one. Whatever the bytes, the two accept
// or refuse together (one rule for every name, D348); a refused list leaves nothing and says why in a fixed text that
// repeats none of the list; every web file is one the server serves, within its caps; and every other file's name
// stays inside GraceUI's folder.
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include "grace/serve/files.h"

namespace {

void require(bool ok) {
  if (!ok) {
    std::abort();
  }
}

// A name that stays in the folder: no empty, "." or ".." segment, no drive, no back slash, no leading slash.
bool inside(std::string_view name) {
  if (name.empty() || name.front() == '/' || name.find('\\') != std::string_view::npos ||
      name.find(':') != std::string_view::npos) {
    return false;
  }
  std::size_t start = 0;
  while (start <= name.size()) {
    const std::size_t end = name.find('/', start);
    const std::size_t stop = end == std::string_view::npos ? name.size() : end;
    const std::string_view segment = name.substr(start, stop - start);
    if (segment.empty() || segment == "." || segment == "..") {
      return false;
    }
    if (end == std::string_view::npos) {
      break;
    }
    start = end + 1;
  }
  return true;
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  const std::string bytes(data, data + size);  // copied: no cast outside D110's files
  std::vector<grace::serve::ListedFile> web;
  std::vector<grace::serve::ListedFile> others;
  std::string why_web;
  std::string why_others;
  const bool served = grace::serve::parse_manifest(bytes, web, why_web);
  const bool checked = grace::serve::parse_manifest_files(bytes, others, why_others);
  require(served == checked);
  if (!served) {
    require(web.empty() && others.empty());
    require(!why_web.empty() && why_web == why_others);
    require(why_web.size() < 160);  // a fixed text, a line's number at most
    return 0;
  }
  require(why_web.empty() && why_others.empty());
  require(bytes.size() <= grace::serve::kMaxManifest);
  require(web.size() + others.size() <= grace::serve::kMaxListedFiles);
  std::uint64_t total = 0;
  for (const grace::serve::ListedFile& file : web) {
    require(grace::serve::valid_web_name(file.name) && inside(file.name));
    require(!grace::serve::content_type_of(file.name).empty());
    require(file.size <= grace::serve::kMaxWebFile);
    total += file.size;
  }
  require(total <= grace::serve::kMaxWebTotal);
  for (const grace::serve::ListedFile& file : others) {
    require(!file.name.starts_with("web/"));
    require(grace::serve::valid_web_name(file.name) && inside(file.name));
  }
  return 0;
}
