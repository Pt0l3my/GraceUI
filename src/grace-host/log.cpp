// log.cpp: GraceUI's in-memory log (log.h).
#include "log.h"

#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>

#include "draw_atlas.h"
#include "grace/abi/text.h"
#include "hooks.h"
#include "state.h"

namespace grace::host {
namespace {

constexpr std::uint32_t kLines = 64;
constexpr char kPrefix[] = "GraceUI: ";

struct Line {
  // 0 while empty or being written; otherwise the line's number plus one, stored once its text is complete.
  std::atomic<std::uint64_t> number;
  std::uint64_t at;  // when it was written: a FILETIME of the PC's own clock and zone
  LogText text;
};

constinit Line g_lines[kLines]{};
constinit std::atomic<std::uint64_t> g_next{0};
constinit std::uint64_t g_drained = 0;  // GraceUI's own thread's: the next line to pass to the debugger

// The log file (D84, D282): Game\GraceUI\user\graceui.log, beside settings.json, the last session's kept as
// graceui-previous.log. GraceUI's own thread alone opens and writes it, in log_drain.
constexpr std::uint64_t kLogFileMax = 1024 * 1024;  // bytes of a session's file, after which it says so and stops (EST)
enum class FileState : std::uint8_t { unopened, open, off };
constinit FileState g_file_state = FileState::unopened;
HANDLE g_file = INVALID_HANDLE_VALUE;
constinit std::uint64_t g_file_bytes = 0;

void to_debugger_alone(const char* why) noexcept {
  char line[128];
  std::snprintf(line, sizeof line, "%sthe log file %s: lines go to the debugger alone\n", kPrefix, why);
  OutputDebugStringA(line);
}

void to_file(std::string_view text, std::uint64_t at) noexcept;

std::uint64_t local_now() noexcept {
  SYSTEMTIME now{};
  GetLocalTime(&now);
  FILETIME file{};
  return SystemTimeToFileTime(&now, &file) ? static_cast<std::uint64_t>(file.dwHighDateTime) << 32 | file.dwLowDateTime
                                           : 0;
}

// Opens the session's file at the first drain, the last session's moved aside; off for the session if it cannot.
void open_file() noexcept {
  g_file_state = FileState::off;
  try {
    std::wstring folder;
    if (!atlas::own_folder(folder)) {
      to_debugger_alone("has no folder");
      return;
    }
    const std::filesystem::path user = std::filesystem::path(folder) / L"user";
    std::error_code error;
    std::filesystem::create_directories(user, error);
    // With no game (D408) files of their own, so that the last session's log stays as the game left it.
    const bool alone = state::serve_only();
    const std::filesystem::path path = user / (alone ? L"graceui-dashboard.log" : L"graceui.log");
    const std::filesystem::path previous = user / (alone ? L"graceui-dashboard-previous.log" : L"graceui-previous.log");
    // The last session's, for a report about it (a session that fell): kept once, the one before it replaced. Never
    // lost: if it cannot be moved aside (the previous file held open by an editor that shares no deletion), this
    // session's lines follow it in the same file, after a line that says so.
    bool moved = MoveFileExW(path.c_str(), previous.c_str(), MOVEFILE_REPLACE_EXISTING) != 0 ||
                 GetLastError() == ERROR_FILE_NOT_FOUND;
    if (!moved) {
      DeleteFileW(previous.c_str());
      moved = MoveFileExW(path.c_str(), previous.c_str(), MOVEFILE_REPLACE_EXISTING) != 0 ||
              GetLastError() == ERROR_FILE_NOT_FOUND;
    }
    g_file = CreateFileW(path.c_str(), moved ? GENERIC_WRITE : FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_DELETE,
                         nullptr, moved ? CREATE_ALWAYS : OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (g_file == INVALID_HANDLE_VALUE) {
      to_debugger_alone("could not be opened");
      return;
    }
    g_file_state = FileState::open;
    if (!moved) {
      LARGE_INTEGER size{};
      g_file_bytes = GetFileSizeEx(g_file, &size) ? static_cast<std::uint64_t>(size.QuadPart) : 0;
      char line[128];
      std::snprintf(line, sizeof line, "%sthe last session's log could not be moved aside: this session's follows it\n",
                    kPrefix);
      to_file(line, local_now());
    }
  } catch (...) {
    to_debugger_alone("could not be opened");
  }
}

// One line to the file, as the debugger has it but for when it was written before it, "[2026-12-25 19:46:37.174] ", so
// that it reads beside EldenNet's log and another mod's (D457, D465): a line that seems to name a place on the player's machine, or an
// address, a SteamID or a key (D348), is left out, and said to be (PV3); the file's bound reached, it says so once and
// takes no more.
void to_file(std::string_view text, std::uint64_t at) noexcept {
  if (g_file_state == FileState::unopened) {
    open_file();
  }
  if (g_file_state != FileState::open) {
    return;
  }
  char scrubbed[96];
  if (grace::abi::names_a_path(text)) {
    std::snprintf(scrubbed, sizeof scrubbed, "%sa line that named a place on this PC was left out\n", kPrefix);
    text = scrubbed;
  } else if (grace::abi::names_something_personal(text)) {
    std::snprintf(scrubbed, sizeof scrubbed, "%sa line that named an address, a SteamID or a key was left out\n",
                  kPrefix);
    text = scrubbed;
  }
  char full[96];
  constexpr std::size_t kTime = 26;  // "[2026-12-25 19:46:37.174] "
  char line[kLogLineBytes + kTime + 1];
  if (g_file_bytes + text.size() + kTime > kLogFileMax) {
    std::snprintf(full, sizeof full, "%sthe log file is full: later lines go to the debugger alone\n", kPrefix);
    text = full;
    g_file_state = FileState::off;
  }
  const int length = std::snprintf(line, sizeof line, "[%s] %.*s", log_time_text(at, true).data(),
                                   static_cast<int>(text.size()), text.data());
  if (length <= 0 || static_cast<std::size_t>(length) >= sizeof line) {
    return;  // no line is this long: kLogLineBytes and the time fit
  }
  DWORD written = 0;
  if (!WriteFile(g_file, line, static_cast<DWORD>(length), &written, nullptr)) {
    g_file_state = FileState::off;  // a disk full or gone: the debugger alone from now on
    return;
  }
  g_file_bytes += written;
}

}  // namespace

LogTimeText log_time_text(std::uint64_t at, bool milliseconds) noexcept {
  const FILETIME file{static_cast<DWORD>(at), static_cast<DWORD>(at >> 32)};
  SYSTEMTIME when{};
  FileTimeToSystemTime(&file, &when);  // both local: no zone is applied
  LogTimeText out{};
  const int length = std::snprintf(out.data(), out.size(), "%04u-%02u-%02u %02u:%02u:%02u", when.wYear % 10000u,
                                   when.wMonth % 100u, when.wDay % 100u, when.wHour % 100u, when.wMinute % 100u,
                                   when.wSecond % 100u);
  if (milliseconds && length > 0) {
    std::snprintf(out.data() + length, out.size() - static_cast<std::size_t>(length), ".%03u",
                  when.wMilliseconds % 1000u);
  }
  return out;
}

void log_line(const char* format, ...) noexcept {
  LogText text{};
  constexpr std::size_t prefix = sizeof kPrefix - 1;
  static_assert(prefix + kLogTextBytes + 1 == kLogLineBytes, "the text's room is the line's after the prefix");
  std::memcpy(text.data(), kPrefix, prefix);
  va_list args;
  va_start(args, format);
  const int written = std::vsnprintf(text.data() + prefix, kLogTextBytes, format, args);
  va_end(args);
  if (written < 0) {
    return;
  }
  if (static_cast<std::size_t>(written) >= kLogTextBytes) {
    // Cut: a character the cut split is left out whole (D352).
    const std::size_t end = prefix + kLogTextBytes - 1;
    const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(text[i]); };
    std::size_t lead = end;
    while (lead > prefix && (byte(lead - 1) & 0xC0u) == 0x80u) {
      --lead;
    }
    if (lead > prefix) {
      const unsigned char first = byte(lead - 1);
      const std::size_t need = first >= 0xF0u ? 4 : first >= 0xE0u ? 3 : first >= 0xC0u ? 2 : 1;
      if (end - (lead - 1) < need) {
        text[lead - 1] = '\0';
      }
    }
  }
  const std::uint64_t number = g_next.fetch_add(1, std::memory_order_relaxed);
  Line& line = g_lines[number % kLines];
  line.number.store(0, std::memory_order_relaxed);
  std::atomic_thread_fence(std::memory_order_release);
  line.at = local_now();
  line.text = text;
  line.number.store(number + 1, std::memory_order_release);
  hooks::wake();  // GraceUI's own thread passes it to the debugger (log_drain)
}

void log_drain() noexcept {
  const std::uint64_t next = g_next.load(std::memory_order_acquire);
  std::uint64_t from = g_drained;
  if (next > kLines && from < next - kLines) {
    char skipped[64];
    std::snprintf(skipped, sizeof skipped, "%s%llu lines were not passed to the debugger\n", kPrefix,
                  static_cast<unsigned long long>(next - kLines - from));
    OutputDebugStringA(skipped);
    to_file(skipped, local_now());
    from = next - kLines;
  }
  for (; from < next; ++from) {
    const Line& line = g_lines[from % kLines];
    if (line.number.load(std::memory_order_acquire) != from + 1) {
      break;  // still being written: the next wake-up passes it on
    }
    LogText text = line.text;
    const std::uint64_t at = line.at;
    std::atomic_thread_fence(std::memory_order_acquire);
    if (line.number.load(std::memory_order_relaxed) != from + 1) {
      continue;  // rewritten while it was copied: lost to the ring
    }
    text.back() = '\0';
    const std::size_t length = std::strlen(text.data());
    if (length + 1 < text.size()) {
      text[length] = '\n';
      text[length + 1] = '\0';
    }
    OutputDebugStringA(text.data());
    to_file(std::string_view(text.data(), std::strlen(text.data())), at);
  }
  g_drained = from;
}

bool log_copy_line(std::uint32_t index, LogText& out) noexcept {
  const std::uint64_t next = g_next.load(std::memory_order_acquire);
  const std::uint64_t oldest = next > kLines ? next - kLines : 0;
  return log_copy_number(oldest + index, out);
}

std::uint64_t log_count() noexcept { return g_next.load(std::memory_order_acquire); }

std::uint64_t log_oldest() noexcept {
  const std::uint64_t next = g_next.load(std::memory_order_acquire);
  return next > kLines ? next - kLines : 0;
}

std::string_view log_prefix() noexcept { return std::string_view(kPrefix, sizeof kPrefix - 1); }

bool log_copy_number(std::uint64_t number, LogText& out, std::uint64_t* at) noexcept {
  const std::uint64_t next = g_next.load(std::memory_order_acquire);
  if (number >= next || (next > kLines && number < next - kLines)) {
    return false;
  }
  const Line& line = g_lines[number % kLines];
  if (line.number.load(std::memory_order_acquire) != number + 1) {
    return false;
  }
  out = line.text;
  const std::uint64_t written = line.at;
  std::atomic_thread_fence(std::memory_order_acquire);
  if (line.number.load(std::memory_order_relaxed) != number + 1) {
    return false;  // rewritten while we copied it
  }
  out.back() = '\0';
  if (at != nullptr) {
    *at = written;
  }
  return true;
}

}  // namespace grace::host
