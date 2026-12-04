// SPDX-License-Identifier: MIT
// folder.cpp: GraceUI's own files checked against graceui.toml at start (folder.h, §2.9's table, D335).
#include "folder.h"

#include <filesystem>

#include <graceui.h>

#include "draw_atlas.h"
#include "grace/abi/spin.h"
#include "grace/serve/files.h"
#include "log.h"
#include "session.h"

namespace grace::host::folder {
namespace {

// Made once by the init thread, before the fonts are read, and never freed; read by it and by GraceUI's thread after.
constinit grace::abi::SpinLock g_lock;
constinit grace::serve::FolderCheck* g_check = nullptr;

std::string as_list_name(std::string_view name) {
  std::string out(name);
  for (char& c : out) {
    c = c == '\\' ? '/' : c;
  }
  return out;
}

}  // namespace

std::string notice_words(const std::vector<std::string>& failed) {
  std::string names;
  const std::size_t shown = failed.size() > 3 ? 2 : failed.size();
  for (std::size_t i = 0; i < shown; ++i) {
    names += (i == 0 ? "" : i + 1 == shown && failed.size() <= 3 ? " and " : ", ") + failed[i];
  }
  if (failed.size() > 3) {
    names += " and " + std::to_string(failed.size() - shown) + " more";
  }
  return "GraceUI's folder is damaged or half-copied: " + names + (failed.size() == 1 ? " does" : " do") +
         " not match its graceui.toml, so GraceUI does not use " + (failed.size() == 1 ? "it" : "them") +
         ". Install GraceUI again.";
}

void check() noexcept {
  try {
    std::wstring own;
    if (!atlas::own_folder(own)) {
      log_line("GraceUI's own folder could not be named: its files are not checked against graceui.toml");
      return;
    }
    grace::serve::FolderCheck result = grace::serve::check_folder(std::filesystem::path(own));
    switch (result.state) {
      case grace::serve::FolderCheck::State::no_list:
        log_line("no graceui.toml beside graceui.dll (a build's folder): GraceUI's files are not checked (D335)");
        break;
      case grace::serve::FolderCheck::State::unreadable:
        log_line("%s: GraceUI's files are not checked, and its web files are not served (D335)", result.why.c_str());
        session::own_notice(0, GRACEUI_TONE_WARNING,
                            "GraceUI's folder is damaged or half-copied: its graceui.toml cannot be read. Install "
                            "GraceUI again.");
        break;
      case grace::serve::FolderCheck::State::checked:
        if (result.failed.empty()) {
          log_line("GraceUI's folder: the %u files graceui.toml lists outside web/ match it",
                   static_cast<unsigned>(result.checked_files));
        } else {
          for (const std::string& name : result.failed) {
            log_line("%s does not match graceui.toml (missing, or of another size or hash): GraceUI does not use it "
                     "(D335)",
                     name.c_str());
          }
          const std::string words = notice_words(result.failed);
          session::own_notice_text(0, GRACEUI_TONE_WARNING, session::kOwnNoticeMs, words);
        }
        break;
    }
    auto* kept = new grace::serve::FolderCheck(std::move(result));
    const grace::abi::SpinGuard guard(g_lock);
    g_check = kept;
  } catch (...) {
    log_line("GraceUI's files could not be checked against graceui.toml (an exception)");
  }
}

bool failed(std::string_view name) noexcept {
  try {
    const std::string wanted = as_list_name(name);
    const grace::abi::SpinGuard guard(g_lock);
    if (g_check == nullptr) {
      return false;
    }
    for (const std::string& one : g_check->failed) {
      if (one == wanted) {
        return true;
      }
    }
  } catch (...) {
  }
  return false;
}

Outcome outcome() noexcept {
  try {
    const grace::abi::SpinGuard guard(g_lock);
    if (g_check == nullptr) {
      return {"wait", "Not checked yet."};
    }
    switch (g_check->state) {
      case grace::serve::FolderCheck::State::no_list:
        return {"warn", "This folder has no graceui.toml, as a build's has none: its files are not checked."};
      case grace::serve::FolderCheck::State::unreadable:
        return {"fail", "Its graceui.toml cannot be read, so nothing in it is checked and no web file is served. "
                        "Install GraceUI again."};
      case grace::serve::FolderCheck::State::checked:
        break;
    }
    if (g_check->failed.empty()) {
      return {"pass", "Every file its list names is present and unchanged."};
    }
    return {"fail", notice_words(g_check->failed)};
  } catch (...) {
    return {"wait", "Not checked yet."};
  }
}

}  // namespace grace::host::folder
