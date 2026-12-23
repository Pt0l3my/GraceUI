// anticheat.cpp: the anti-cheat check's Win32 side (anticheat.h): the process's modules by EnumProcessModules and their
// file names, and the parent's image name from a Toolhelp snapshot of the processes. Nothing is opened in another
// process, and nothing is written. The matching is grace-abi's (pure, tested on Linux).
#include "anticheat.h"

#include <windows.h>

#ifndef PSAPI_VERSION
#define PSAPI_VERSION 2  // EnumProcessModules and GetModuleBaseNameW as kernel32's K32 functions: no psapi.dll
#endif
#include <psapi.h>
#include <tlhelp32.h>

#include <atomic>
#include <string_view>
#include <vector>

#include "grace/abi/anticheat.h"
#include "log.h"

namespace grace::host::anticheat {
namespace {

constexpr std::size_t kNameUnits = MAX_PATH;

// A file name as UTF-16 units of our own: Windows' wchar_t is UTF-16, copied unit by unit (no cast of the buffer).
struct Name {
  char16_t units[kNameUnits] = {};
  std::size_t length = 0;

  void assign(const wchar_t* text, std::size_t count) noexcept {
    length = 0;
    for (; length < count && length < kNameUnits && text[length] != L'\0'; ++length) {
      units[length] = static_cast<char16_t>(text[length]);
    }
  }
  std::u16string_view view() const noexcept { return {units, length}; }
};

#if defined(GRACEUI_TEST_EXPORTS)
// The test build's names, written before the first request and read in it.
constinit Name g_test_prefix{};
constinit Name g_test_parent{};
constinit std::atomic<bool> g_test_names{false};
constinit std::atomic<std::uint32_t> g_test_refusals{0};
#endif

enum class Found : std::uint8_t { no, yes, unknown };

bool ask_again(const auto& ask) {
  return grace::abi::answered(ask, [](unsigned ms) { Sleep(ms); });
}

// The process's modules, into `modules`; false when Windows refuses the list, as it can while one is being loaded.
bool list_modules(HANDLE process, std::vector<HMODULE>& modules) {
#if defined(GRACEUI_TEST_EXPORTS)
  if (const std::uint32_t left = g_test_refusals.load(std::memory_order_acquire); left != 0) {
    g_test_refusals.store(left - 1, std::memory_order_release);
    SetLastError(ERROR_PARTIAL_COPY);
    return false;
  }
#endif
  modules.resize(512);
  for (;;) {
    const DWORD bytes = static_cast<DWORD>(modules.size() * sizeof(HMODULE));
    DWORD needed = 0;
    if (!EnumProcessModules(process, modules.data(), bytes, &needed)) {
      return false;
    }
    if (needed <= bytes) {
      modules.resize(needed / sizeof(HMODULE));
      return !modules.empty();  // a process has its own image at least: an empty list is no answer
    }
    modules.resize(needed / sizeof(HMODULE) + 64);  // more were loaded meanwhile: room for them, and look again
  }
}

// A module's file name: from the process's list of them, else from its path.
bool module_name(HANDLE process, HMODULE module, Name& name) noexcept {
  wchar_t buffer[kNameUnits];
  if (const DWORD length = GetModuleBaseNameW(process, module, buffer, kNameUnits); length != 0) {
    name.assign(buffer, length);
    return true;
  }
  const DWORD length = GetModuleFileNameW(module, buffer, kNameUnits);
  if (length == 0 || length >= kNameUnits) {
    return false;  // no path, or one cut short, whose end is not the name
  }
  std::size_t from = 0;
  for (std::size_t i = 0; i < length; ++i) {
    from = buffer[i] == L'\\' || buffer[i] == L'/' ? i + 1 : from;
  }
  name.assign(buffer + from, length - from);
  return name.length != 0;
}

std::u16string_view module_prefix() noexcept {
#if defined(GRACEUI_TEST_EXPORTS)
  if (g_test_names.load(std::memory_order_acquire) && g_test_prefix.length != 0) {
    return g_test_prefix.view();
  }
#endif
  return grace::abi::kAntiCheatModulePrefix;
}

std::u16string_view parent_name() noexcept {
#if defined(GRACEUI_TEST_EXPORTS)
  if (g_test_names.load(std::memory_order_acquire) && g_test_parent.length != 0) {
    return g_test_parent.view();
  }
#endif
  return grace::abi::kAntiCheatParent;
}

Found module_clause() {
  const HANDLE process = GetCurrentProcess();
  std::vector<HMODULE> modules;
  DWORD error = 0;
  bool listed = false;
  bool hit = false;
  // Every module named, or the list asked for again: one may be unloaded between the two, and one that stays nameless
  // can't be told from an anti-cheat's (D405).
  const bool told = ask_again([&] {
    listed = list_modules(process, modules);
    error = listed ? 0 : GetLastError();
    bool named = listed;
    for (std::size_t i = 0; listed && i < modules.size() && !hit; ++i) {
      Name name;
      if (module_name(process, modules[i], name)) {
        hit = grace::abi::anti_cheat_module(name.view(), module_prefix());
      } else {
        error = GetLastError();
        named = false;
      }
    }
    return hit || named;
  });
  if (!told) {
    log_line(listed ? "the anti-cheat check could not name one of the process's modules (error %lu)"
                    : "the anti-cheat check could not list the process's modules (error %lu)",
             static_cast<unsigned long>(error));
    return Found::unknown;
  }
  return hit ? Found::yes : Found::no;
}

// One entry of a snapshot of the processes, by its number; `whole` is false when Windows stopped before the end.
bool find_process(HANDLE snapshot, DWORD id, PROCESSENTRY32W& entry, bool& whole) noexcept {
  entry = {};
  entry.dwSize = sizeof entry;
  whole = true;
  for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry)) {
    if (entry.th32ProcessID == id) {
      return true;
    }
  }
  whole = GetLastError() == ERROR_NO_MORE_FILES;
  return false;
}

Found parent_clause() {
  DWORD error = 0;
  bool hit = false;
  const bool told = ask_again([&] {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
      error = GetLastError();
      return false;
    }
    // This process is in every whole snapshot: one without it is no answer (D405).
    PROCESSENTRY32W entry{};
    bool whole = true;
    bool answered = find_process(snapshot, GetCurrentProcessId(), entry, whole);
    const DWORD parent = answered ? entry.th32ParentProcessID : 0;
    if (answered && parent != 0) {
      // A parent that has exited is not in the snapshot: the clause is skipped (EldenNet ARCH §5.3). Its number may
      // have been reused by now, which can only err towards a hit.
      if (find_process(snapshot, parent, entry, whole)) {
        Name name;
        name.assign(entry.szExeFile, kNameUnits);
        hit = grace::abi::anti_cheat_parent(name.view(), parent_name());
      } else {
        answered = whole;
      }
    }
    error = answered ? 0 : GetLastError();
    CloseHandle(snapshot);
    return answered;
  });
  if (!told) {
    log_line("the anti-cheat check could not see the parent process (error %lu)", static_cast<unsigned long>(error));
    return Found::unknown;
  }
  return hit ? Found::yes : Found::no;
}

}  // namespace

Clause check() noexcept {
  try {
    // A hit by either clause is said as one; what neither could tell is a hit all the same (D401).
    const Found module = module_clause();
    if (module == Found::yes) {
      return Clause::module;
    }
    const Found parent = parent_clause();
    if (parent == Found::yes) {
      return Clause::parent;
    }
    return module == Found::unknown || parent == Found::unknown ? Clause::unknown : Clause::none;
  } catch (...) {
    log_line("the anti-cheat check failed (an exception)");
    return Clause::unknown;
  }
}

Clause module_check() noexcept {
  try {
    const Found module = module_clause();
    return module == Found::yes ? Clause::module : module == Found::unknown ? Clause::unknown : Clause::none;
  } catch (...) {
    log_line("the anti-cheat check failed (an exception)");
    return Clause::unknown;
  }
}

#if defined(GRACEUI_TEST_EXPORTS)
void set_names(const wchar_t* module_prefix_text, const wchar_t* parent) noexcept {
  if (module_prefix_text != nullptr) {
    g_test_prefix.assign(module_prefix_text, kNameUnits);
  }
  if (parent != nullptr) {
    g_test_parent.assign(parent, kNameUnits);
  }
  g_test_names.store(true, std::memory_order_release);
}

void refuse_lists(std::uint32_t times) noexcept { g_test_refusals.store(times, std::memory_order_release); }
#endif

}  // namespace grace::host::anticheat
