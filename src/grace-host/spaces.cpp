// spaces.cpp: the spaces in the host, and the browser view's server (spaces.h; D169, D161).
#include "spaces.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "anticheat.h"
#include "desktop.h"
#include "display.h"
#include "draw.h"
#include "draw_atlas.h"
#include "draw_capture.h"
#include "folder.h"
#include "grace/abi/spin.h"
#include "grace/abi/text.h"
#include "grace/serve/server.h"
#include "grace/spaces/devices.h"
#include "grace/spaces/own_space.h"
#include "grace/spaces/registry.h"
#include "hooks.h"
#include "input.h"
#include "log.h"
#include "menu.h"
#include "session.h"
#include "state.h"
#include "steam.h"
#include "taps.h"
#include "wake.h"

namespace grace::host::spaces {
namespace {

// GraceUI's own thread's: made at its first serve(), never destroyed (GraceUI never unloads).
constinit std::atomic<grace::spaces::OwnSpace*> g_own{nullptr};  // published once, by GraceUI's own thread
constinit bool g_own_failed = false;
constinit grace::serve::Server* g_server = nullptr;
constinit std::atomic<bool> g_start_failed{false};
// A port another program holds (D403): tried again while a space wants the browser view, every 5 s for two minutes and
// every 30 s after, and said in game only once it has been held for 15 s, for a dashboard that closes as the game
// starts lets it go in less.
constexpr std::int64_t kPortAgainMs = 5000;
constexpr std::int64_t kPortLaterMs = 30000;
constexpr std::int64_t kPortSoonForMs = 120000;
constexpr std::int64_t kPortSaidAfterMs = 15000;
constinit std::atomic<bool> g_port_held{false};
constinit std::int64_t g_port_held_since_ms = 0;  // GraceUI's thread
constinit std::int64_t g_port_next_ms = 0;        // GraceUI's thread
constinit bool g_port_said = false;               // GraceUI's thread
constinit std::int64_t g_port_asked = 0;          // the setting's port when it was last tried; GraceUI's thread
constinit std::uint64_t g_kept_revision = 1;  // the own space's revision last written to user\settings.json (GraceUI's thread)
constinit std::uint64_t g_kept_quiet = 1;     // the quiet mods' revision last written there (D181)
constinit std::uint64_t g_kept_taps = 1;      // the mods that may answer the game's lists, likewise (D530)
constinit std::uint64_t g_kept_pictures = 1;  // the mods with pictures off: the revision last written there (D369),
                                              // from the switch's first, so that no file is written unasked
constinit std::uint64_t g_kept_bindings = 0;  // the kept hotkey bindings' revision last written there (D208)
constinit bool g_menu_key_applied = false;    // GraceUI's thread: hotkeys.menu applied once, at the start
// A write that failed (D413): asked again each second for ten tries, then at a later wake, 30 s apart.
constinit std::atomic<bool> g_keep_again{false};
constinit int g_keep_tries = 0;             // GraceUI's thread
constinit std::int64_t g_keep_next_ms = 0;  // GraceUI's thread
constexpr int kKeepTries = 10;
constexpr int kKeepSaidAt = 3;  // the log's word, once a try or two has not helped
// G6 (D289): a first run (no settings file) asks whether this is a Steam Deck, at each wake until Steam answers, and on
// one sets the Menu size to 1.35. 0 nothing to ask, 1 asking, 2 answered; a test's GraceUI_Test_SetSteamModule asks again
// (its own thread, hence atomic).
constinit std::atomic<int> g_deck_check{0};
constinit std::atomic<bool> g_first_run{false};
constinit std::atomic<std::int64_t> g_deck_since_ms{0};
constexpr std::int64_t kDeckWaitMs = 120000;  // Steam not started in two minutes: the environment's word alone
constinit std::atomic<bool> g_running{false};
constinit std::atomic<std::uint32_t> g_port{0};
// What browser_view answers (D408): written by GraceUI's thread at each wake.
constinit std::atomic<std::uint32_t> g_tabs{0};
constinit std::atomic<std::int64_t> g_tab_left_ms{0};  // when the last one left, 0 while none has
// stop_serving (D408).
constexpr DWORD kStopWaitMs = 5000;
constinit std::atomic<bool> g_stop_asked{false};
constinit std::atomic<bool> g_stopped{false};
constinit std::atomic<HANDLE> g_stopped_event{nullptr};  // never closed
constinit std::atomic<DWORD> g_thread{0};                // GraceUI's own thread
// What user\settings.json held when this process last read or wrote it (D408): another may write it meanwhile.
struct KnownFile {
  std::string text;
  protocol::Json file;  // the whole of it
  protocol::Json values = protocol::Json::object();
  std::vector<std::string> quiet;
  std::vector<std::string> pictures;
  std::vector<std::string> taps;
  std::vector<std::string> talk;
  std::vector<std::string> goods;
};
constinit KnownFile* g_file = nullptr;  // GraceUI's thread; never destroyed
constinit bool g_no_game_yet = false;  // no game has run with this folder: its first still asks about a Deck (G6)
// An anti-cheat found after the first request (§7.2 item 1, D81): the server is closed for the rest of the session.
constinit std::atomic<bool> g_closed{false};
constinit std::int64_t g_next_recheck_ms = 0;  // GraceUI's thread: the next module re-check, while the server runs
constexpr std::int64_t kRecheckMs = 60'000;
constinit std::atomic<std::uint32_t> g_test_recheck_ms{0};

// Other devices at home (G9, §7.2 item 16): GraceUI's thread alone; made at first use, never destroyed.
struct Pairing {
  bool active = false;  // the sheet is open
  bool paired = false;
  bool ended = false;
  std::string why;
  std::string code;
  std::chrono::steady_clock::time_point expires{};
  std::vector<std::string> addresses;
  std::string paired_name;
};
constinit Pairing* g_pairing = nullptr;
constinit std::vector<grace::spaces::PairedDeviceRecord>* g_devices = nullptr;
constinit int g_lan_applied = -1;  // dashboard.lan as last given to the server; -1 before the first
constinit bool g_devices_keep_failed = false;
#if defined(GRACEUI_TEST_EXPORTS)
// The test build's: the code the sheet shows, and the addresses the network listener takes in a test (127.0.0.2).
constinit grace::abi::SpinLock g_test_pairing_lock;
constinit std::array<char, 8> g_test_code{};
constinit std::array<std::array<std::uint8_t, 4>, 4> g_test_addresses{};
constinit std::uint32_t g_test_address_count = 0;

void test_code(std::string_view code) noexcept {
  g_test_pairing_lock.lock();
  g_test_code.fill('\0');
  std::copy_n(code.begin(), std::min(code.size(), g_test_code.size() - 1), g_test_code.begin());
  g_test_pairing_lock.unlock();
}
#endif

Pairing& pairing() {
  if (g_pairing == nullptr) {
    g_pairing = new Pairing();
  }
  return *g_pairing;
}

std::vector<grace::spaces::PairedDeviceRecord>& devices() {
  if (g_devices == nullptr) {
    g_devices = new std::vector<grace::spaces::PairedDeviceRecord>();
  }
  return *g_devices;
}

std::int64_t steady_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

std::int64_t recheck_interval_ms() {
  const std::uint32_t test = g_test_recheck_ms.load(std::memory_order_relaxed);
  return test != 0 ? static_cast<std::int64_t>(test) : kRecheckMs;
}

void server_log(grace::serve::LogLevel, std::string_view line) {
  log_line("browser view: %.*s", static_cast<int>(line.size()), line.data());
}

bool wanted(const grace::spaces::OwnSpace& own) {
  // With no game (D408) the player has started a program for these pages: the switch is about the game's.
  const protocol::Json& enabled = own.store().held("dashboard.enabled");
  return !session::notice_only() && !g_closed.load(std::memory_order_acquire) && registry().wants_browser() &&
         (state::serve_only() || (enabled.is_boolean() && enabled.get<bool>()));
}

#if defined(GRACEUI_TEST_EXPORTS)
// A test build's port (D234): GRACEUI_TEST_PORT names one (1024 to 65535), or "free" asks the system for one, so that
// two test runs on one machine need not share the settings' port. GraceUI's settings file is never changed by it.
enum class TestPort { none, fixed, free };

TestPort test_port(std::uint16_t& port) noexcept {
  wchar_t text[16] = {};
  const DWORD length = GetEnvironmentVariableW(L"GRACEUI_TEST_PORT", text, 16);
  if (length == 0 || length >= 16) {
    return TestPort::none;
  }
  if (std::wcscmp(text, L"free") == 0) {
    return TestPort::free;
  }
  wchar_t* end = nullptr;
  const unsigned long value = std::wcstoul(text, &end, 10);
  if (end == text || *end != L'\0' || value < grace::serve::kLowestPort || value > 65535) {
    log_line("GRACEUI_TEST_PORT is neither free nor a port from 1024 to 65535: the settings' port is used");
    return TestPort::none;
  }
  port = static_cast<std::uint16_t>(value);
  return TestPort::fixed;
}
#endif

std::int64_t port_setting(const grace::spaces::OwnSpace& own) {
  const protocol::Json& port = own.store().held("dashboard.port");
  return port.is_number_integer() ? port.get<std::int64_t>() : 8642;
}

// A port that is held: when it is tried next, and what the player is told, once.
void wait_for_port(std::uint16_t port, std::string_view why) {
  const std::int64_t now = steady_ms();
  if (!g_port_held.exchange(true, std::memory_order_relaxed)) {
    g_port_held_since_ms = now;
    log_line("the browser view could not start: %.*s; it is tried again every few seconds",
             static_cast<int>(why.size()), why.data());
  }
  const std::int64_t held_for = now - g_port_held_since_ms;
  g_port_next_ms = now + (held_for < kPortSoonForMs ? kPortAgainMs : kPortLaterMs);
  if (held_for >= kPortSaidAfterMs && !g_port_said) {
    g_port_said = true;
    session::own_notice(session::kOwnKeyPort, GRACEUI_TONE_WARNING,
                        "The browser view waits for port %u: another program holds it. It opens once that lets go, or "
                        "choose another port in GraceUI \u203A Browser view.",
                        static_cast<unsigned>(port));
  }
}

void start(const grace::spaces::OwnSpace& own) {
  std::wstring folder;
  if (!atlas::own_folder(folder)) {
    g_start_failed.store(true, std::memory_order_relaxed);
    log_line("the browser view cannot start: GraceUI's own folder could not be named");
    return;
  }
  g_port_asked = port_setting(own);
  grace::serve::ServerConfig config;
  config.port = static_cast<std::uint16_t>(g_port_asked);
  config.graceui_version = version_text();
  config.folder = std::filesystem::path(folder);
  config.log = &server_log;
  config.again = g_port_held.load(std::memory_order_relaxed);
  config.paired_wake = [] { hooks::wake(); };  // the sheet shows the device paired, and the file keeps it (G9)
  // A mod's pictures for this PC's pages (D370): read on the server's worker, none while the player has them off.
  config.pictures = [](std::string_view space, std::string_view key, std::string& out) {
    return capture::read_picture(space, key, out);
  };
#if defined(GRACEUI_TEST_EXPORTS)
  g_test_pairing_lock.lock();
  config.network_addresses.assign(g_test_addresses.begin(), g_test_addresses.begin() + g_test_address_count);
  g_test_pairing_lock.unlock();
#endif
  int tries = 1;
#if defined(GRACEUI_TEST_EXPORTS)
  std::uint16_t chosen = 0;
  const TestPort asked = test_port(chosen);
  if (asked == TestPort::fixed) {
    config.port = chosen;
  } else if (asked == TestPort::free) {
    tries = 5;  // another program may take the port between the system's answer and the bind: ask again
  }
#endif
  grace::serve::StartResult result = grace::serve::StartResult::port_taken;
  for (int attempt = 0; attempt < tries; ++attempt) {
#if defined(GRACEUI_TEST_EXPORTS)
    if (asked == TestPort::free) {
      if (!grace::serve::free_loopback_port(chosen)) {
        log_line("GRACEUI_TEST_PORT is free, but the system gave no port");
        break;
      }
      config.port = chosen;
    }
#endif
    result = g_server->start(config);
    if (result != grace::serve::StartResult::port_taken) {
      break;
    }
  }
#if defined(GRACEUI_TEST_EXPORTS)
  if (asked != TestPort::none && result == grace::serve::StartResult::ok) {
    log_line("a test build's port, as GRACEUI_TEST_PORT asks: %u (the settings unchanged)",
             static_cast<unsigned>(config.port));
  }
#endif
  const std::string_view why = grace::serve::to_string(result);
  if (result == grace::serve::StartResult::port_taken || result == grace::serve::StartResult::port_reserved) {
    wait_for_port(config.port, why);  // Windows may name a port held for one program alone either way
    return;
  }
  const bool held = g_port_held.exchange(false, std::memory_order_relaxed);
  if (result != grace::serve::StartResult::ok) {
    g_start_failed.store(true, std::memory_order_relaxed);  // not tried again this session: waiting mends none of these
    log_line("the browser view could not start: %.*s", static_cast<int>(why.size()), why.data());
    session::own_notice(0, GRACEUI_TONE_WARNING, "The browser view could not start on port %u: see the log.",
                        static_cast<unsigned>(config.port));
    return;
  }
  if (held) {
    log_line("the browser view's port was let go after %lld ms",
             static_cast<long long>(steady_ms() - g_port_held_since_ms));
    if (g_port_said) {
      session::own_notice(session::kOwnKeyPort, GRACEUI_TONE_NORMAL, "The browser view is served now, on port %u.",
                          static_cast<unsigned>(config.port));
    }
    g_port_said = false;
  }
  g_port.store(config.port, std::memory_order_relaxed);
  g_running.store(true, std::memory_order_release);
  g_next_recheck_ms = steady_ms() + recheck_interval_ms();
  log_line("the browser view is served on loopback, port %u", static_cast<unsigned>(config.port));
}

}  // namespace

std::string version_text() {
  return std::to_string(GRACEUI_BUILD_MAJOR) + "." + std::to_string(GRACEUI_BUILD_MINOR) + "." +
         std::to_string(GRACEUI_BUILD_PATCH);
}

std::string increment_text() {
  return std::to_string(GRACEUI_BUILD_MAJOR) + "." + std::to_string(GRACEUI_BUILD_MINOR);
}

grace::spaces::Registry& registry() noexcept {
  static grace::spaces::Registry* const made = [] {
    auto* made = new grace::spaces::Registry([](std::string_view line) {
      log_line("%.*s", static_cast<int>(line.size()), line.data());
    });
    made->set_game_wake([] { hooks::wake(); });  // the menu's: a space came or went, a state or a result came back
    made->set_owner_wake(&wake::signal_consumer);  // a mod's: a view's watch, unwatch or command for its poll (D212)
    return made;
  }();
  return *made;
}

namespace {

// GraceUI's settings kept between sessions (D84, D179): Game\GraceUI\user\settings.json, beside graceui.dll, outside
// any release. Read and written on GraceUI's own thread only; a line of the log says what happened, never a value.
constexpr std::uintmax_t kSettingsFileMax = 64 * 1024;

bool settings_path(std::filesystem::path& out) {
  std::wstring folder;
  if (!atlas::own_folder(folder)) {
    return false;
  }
  out = std::filesystem::path(folder) / L"user" / L"settings.json";
  return true;
}

// A mod that connected before GraceUI's thread read its settings registered its hotkeys with their defaults: the kept
// bindings now go over them (D208), each kept one's key and chord freed first so that one given up is free for another.
void apply_kept_to_registered() {
  static grace::input::Listed listed[grace::input::kMaxHotkeys];  // GraceUI's thread alone
  const std::size_t count = input::hotkeys().list(listed, grace::input::kMaxHotkeys);
  grace::input::Chosen chosen[grace::input::kMaxHotkeys];
  bool kept[grace::input::kMaxHotkeys] = {};
  grace::input::Taken other;
  for (std::size_t i = 0; i < count; ++i) {
    grace::abi::ConsumerInfo info;
    kept[i] = session::consumers().info_of(listed[i].owner, info) &&
              input::kept_bindings().find(info.id, listed[i].action(), chosen[i]);
    if (kept[i]) {
      input::hotkeys().rebind_key(listed[i].id, grace::input::kNoKey, 0, input::menu_key(), false, other);
      input::hotkeys().rebind_chord(listed[i].id, 0, false, other);
    }
  }
  for (std::size_t i = 0; i < count; ++i) {
    if (kept[i]) {
      input::hotkeys().rebind_key(listed[i].id, chosen[i].key, chosen[i].modifiers, input::menu_key(), false, other);
      input::hotkeys().rebind_chord(listed[i].id, chosen[i].chord, false, other);
    }
  }
  wake::signal_owners(input::hotkeys().changed_owners());
}

// A first run, whose Menu size a Steam Deck sets (G6, D289); with no game (D408), left for the game's own first.
void first_run() {
  if (state::serve_only()) {
    g_no_game_yet = true;
    return;
  }
  g_first_run.store(true, std::memory_order_relaxed);
  g_deck_since_ms.store(steady_ms(), std::memory_order_relaxed);
  g_deck_check.store(1, std::memory_order_release);
}

// The ids a settings file lists under `name`, those a connect would take.
std::vector<std::string> ids_in(const protocol::Json& file, const char* name) {
  std::vector<std::string> ids;
  if (const auto found = file.find(name); found != file.end() && found->is_array()) {
    for (const protocol::Json& id : *found) {
      if (id.is_string() && grace::abi::valid_id(id.get_ref<const std::string&>())) {
        ids.push_back(id.get<std::string>());
      }
    }
  }
  return ids;
}

// What the file holds, known: its text and the parts another process may change (D408).
void know_file(std::string text, protocol::Json file) {
  if (g_file == nullptr) {
    g_file = new KnownFile();
  }
  g_file->values = file.contains("values") && file["values"].is_object() ? file["values"] : protocol::Json::object();
  g_file->quiet = ids_in(file, "quiet_mods");
  g_file->pictures = ids_in(file, "pictures_off");
  g_file->taps = ids_in(file, "taps_allowed");
  g_file->talk = ids_in(file, "talk_allowed");
  g_file->goods = ids_in(file, "goods_allowed");
  g_file->file = std::move(file);
  g_file->text = std::move(text);
}

// A member of the file that is true; any other value, a player's hand in it perhaps, is none (D413).
bool flagged(const protocol::Json& file, const char* name) {
  const auto found = file.find(name);
  return found != file.end() && found->is_boolean() && found->get<bool>();
}

// One process at a time reads, merges and replaces the settings file (D413): the game's and the closed dashboard's. Waited
// for a moment and gone without after it, for no other program may hold GraceUI's thread with it.
class FileTurn {
 public:
  FileTurn() noexcept : mutex_(CreateMutexW(nullptr, FALSE, L"Local\\GraceUI.Settings")) {
    const DWORD got = mutex_ != nullptr ? WaitForSingleObject(mutex_, 250) : WAIT_FAILED;
    held_ = got == WAIT_OBJECT_0 || got == WAIT_ABANDONED;
  }
  ~FileTurn() {
    if (held_) {
      ReleaseMutex(mutex_);
    }
    if (mutex_ != nullptr) {
      CloseHandle(mutex_);
    }
  }
  FileTurn(const FileTurn&) = delete;
  FileTurn& operator=(const FileTurn&) = delete;

 private:
  HANDLE mutex_;
  bool held_ = false;
};

// What a look at the file found: none there, one that could not be read now, one that is not GraceUI's settings, or ours.
enum class Read { none, unreadable, foreign, ours };

// The file as it is now. Open only while its bytes are read, and for sharing with its replacement, so that a reader never
// keeps another process from putting its own in place (D413).
Read read_once(const std::filesystem::path& path, std::string& text, protocol::Json& file) {
  text.clear();
  const HANDLE in = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (in == INVALID_HANDLE_VALUE) {
    const DWORD error = GetLastError();
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? Read::none : Read::unreadable;
  }
  LARGE_INTEGER size{};
  bool whole = GetFileSizeEx(in, &size) != FALSE;
  const bool large = whole && static_cast<std::uint64_t>(size.QuadPart) > kSettingsFileMax;
  if (whole && !large) {
    text.resize(static_cast<std::size_t>(size.QuadPart));
    DWORD had = 0;
    whole = ReadFile(in, text.data(), static_cast<DWORD>(text.size()), &had, nullptr) != FALSE && had == text.size();
  }
  CloseHandle(in);
  if (!whole) {
    return Read::unreadable;
  }
  file = large ? protocol::Json() : protocol::Json::parse(text, nullptr, false);
  return !file.is_discarded() && file.is_object() && file.contains("values") ? Read::ours : Read::foreign;
}

// The same, asked again for a moment while it cannot be read: a virus scanner or another program may have it open.
Read read_file(const std::filesystem::path& path, std::string& text, protocol::Json& file) {
  Read read = read_once(path, text, file);
  for (int asked = 1; asked < 5 && read == Read::unreadable; ++asked) {
    Sleep(20);
    read = read_once(path, text, file);
  }
  return read;
}

// The new file in the old one's place in one step, asked again for a moment while something has the old one open.
bool replace_file(const std::filesystem::path& partial, const std::filesystem::path& path) {
  for (int asked = 0; asked < 5; ++asked) {
    if (asked != 0) {
      Sleep(20);
    }
    if (MoveFileExW(partial.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE) {
      return true;
    }
    if (const DWORD error = GetLastError(); error != ERROR_ACCESS_DENIED && error != ERROR_SHARING_VIOLATION) {
      return false;
    }
  }
  return false;
}

// What another process wrote there since (D408): the game while a dashboard of the closed game still served, or the
// other way round. Each setting and each mod's switch it changed is taken, unless it was changed here too. What the look
// found: `ours` if another wrote it, whatever was taken, and `none` if it is as it was or not there. GraceUI's thread.
Read take_written(grace::spaces::OwnSpace& own, const std::filesystem::path& path) {
  std::string text;
  protocol::Json file;
  const Read read = read_file(path, text, file);
  if (read != Read::ours || (g_file != nullptr && text == g_file->text)) {
    return read == Read::ours ? Read::none : read;
  }
  const KnownFile none;
  const KnownFile& base = g_file != nullptr ? *g_file : none;
  std::size_t taken = own.take_saved(base.values, file["values"]);
  for (const auto& [id, on] : grace::spaces::id_changes(base.quiet, session::quiet().ids(), ids_in(file, "quiet_mods"))) {
    taken += session::quiet().set(id, on) ? 1 : 0;
  }
  for (const auto& [id, on] : grace::spaces::id_changes(base.pictures, capture::off_ids(), ids_in(file, "pictures_off"))) {
    taken += capture::set_off(id, on) ? 1 : 0;
  }
  for (const auto& [id, on] : grace::spaces::id_changes(base.talk, taps::granted_ids(taps::Grant::talk),
                                                        ids_in(file, "talk_allowed"))) {
    taken += taps::set_granted(taps::Grant::talk, id, on) ? 1 : 0;
  }
  for (const auto& [id, on] : grace::spaces::id_changes(base.goods, taps::granted_ids(taps::Grant::goods),
                                                        ids_in(file, "goods_allowed"))) {
    taken += taps::set_granted(taps::Grant::goods, id, on) ? 1 : 0;
  }
  for (const auto& [id, on] : grace::spaces::id_changes(base.taps, taps::granted_ids(taps::Grant::lists),
                                                        ids_in(file, "taps_allowed"))) {
    taken += taps::set_granted(taps::Grant::lists, id, on) ? 1 : 0;
  }
  know_file(std::move(text), std::move(file));
  if (taken != 0) {
    log_line("GraceUI's settings: %u taken from what another GraceUI wrote meanwhile", static_cast<unsigned>(taken));
  }
  return Read::ours;
}

// The settings file as this process would write it.
protocol::Json own_file(const grace::spaces::OwnSpace& own) {
  protocol::Json file = {{"graceui_settings", 1}, {"values", own.saved_settings()}};
  // With no game (D408): that none has run yet is so until the file says otherwise, for the game takes it out (D413).
  if (state::serve_only() && (g_file != nullptr ? flagged(g_file->file, "no_game_yet") : g_no_game_yet)) {
    file["no_game_yet"] = true;
  }
  if (const std::vector<std::string> quiet = session::quiet().ids(); !quiet.empty()) {
    file["quiet_mods"] = quiet;  // the mods whose notices the player quieted (D181)
  }
  if (const std::vector<std::string> off = capture::off_ids(); !off.empty()) {
    file["pictures_off"] = off;  // the mods whose pictures the player turned off (D369)
  }
  if (const std::vector<std::string> on = taps::granted_ids(taps::Grant::talk); !on.empty()) {
    file["talk_allowed"] = on;  // ... and to begin a talk (D542)
  }
  if (const std::vector<std::string> on = taps::granted_ids(taps::Grant::goods); !on.empty()) {
    file["goods_allowed"] = on;  // ... and to buy and sell by the player's own press (D556)
  }
  if (const std::vector<std::string> on = taps::granted_ids(taps::Grant::lists); !on.empty()) {
    file["taps_allowed"] = on;  // the mods the player allowed to answer the game's own lists (D530)
  }
  // The player's hotkey bindings (D208): ids and key names only. The game's alone to change, so without one they are what
  // the file last held, whoever wrote it (D413).
  if (state::serve_only()) {
    if (g_file != nullptr && g_file->file.contains("hotkey_bindings")) {
      file["hotkey_bindings"] = g_file->file["hotkey_bindings"];
    }
    return file;
  }
  static grace::input::KeptBindings::Entry kept[grace::input::kKeptBindings];  // GraceUI's thread alone
  if (const std::size_t count = input::kept_bindings().all(kept, grace::input::kKeptBindings); count != 0) {
    protocol::Json bindings = protocol::Json::array();
    for (std::size_t i = 0; i < count; ++i) {
      bindings.push_back({{"mod", std::string(kept[i].mod_id())},
                          {"action", std::string(kept[i].action_id())},
                          {"key", grace::input::key_text(kept[i].chosen.key, kept[i].chosen.modifiers)},
                          {"chord", kept[i].chosen.chord}});
    }
    file["hotkey_bindings"] = std::move(bindings);
  }
  return file;
}

void restore_saved(grace::spaces::OwnSpace& own) {
  std::filesystem::path path;
  std::string text;
  protocol::Json file;
  const Read read = settings_path(path) ? read_file(path, text, file) : Read::none;
  if (read == Read::none) {
    first_run();  // none yet: the defaults
    return;
  }
  if (read != Read::ours) {
    log_line("GraceUI's settings were not read: the file %s; the defaults stand",
             read == Read::unreadable ? "could not be opened" : "is not GraceUI's settings, or too large");
    return;
  }
  know_file(std::move(text), file);
  if (flagged(file, "no_game_yet")) {
    first_run();  // written with the game closed, before its first run here
  }
  const grace::pages::SettingsStore::Restored back = own.restore_settings(file["values"]);
  log_line("GraceUI's settings: %u kept from an earlier session, %u left out", static_cast<unsigned>(back.taken),
           static_cast<unsigned>(back.left_out));
  // The mods whose notices the player quieted (D181): ids only, each as connect would take it.
  if (const auto found = file.find("quiet_mods"); found != file.end() && found->is_array()) {
    std::vector<std::string> ids;
    for (const protocol::Json& id : *found) {
      if (id.is_string() && ids.size() < grace::abi::kQuietMods) {
        ids.push_back(id.get<std::string>());
      }
    }
    const std::size_t taken = session::quiet().restore(ids);
    log_line("GraceUI's settings: %u mods' notices kept quiet", static_cast<unsigned>(taken));
  }
  g_kept_quiet = session::quiet().ids_revision();
  // The mods whose pictures the player turned off (D369): ids only, each as connect would take it.
  if (const auto found = file.find("pictures_off"); found != file.end() && found->is_array()) {
    std::vector<std::string> ids;
    for (const protocol::Json& id : *found) {
      if (id.is_string() && grace::abi::valid_id(id.get_ref<const std::string&>())) {
        ids.push_back(id.get<std::string>());
      }
    }
    const std::size_t taken = capture::restore_off(ids);
    log_line("GraceUI's settings: %u mods' pictures kept off", static_cast<unsigned>(taken));
  }
  g_kept_pictures = capture::off_revision();
  // The mods the player allowed to answer the game's own lists (D530).
  taps::restore_granted(taps::Grant::talk, ids_in(file, "talk_allowed"));
  taps::restore_granted(taps::Grant::goods, ids_in(file, "goods_allowed"));
  if (const std::size_t taken = taps::restore_granted(taps::Grant::lists, ids_in(file, "taps_allowed")); taken != 0) {
    log_line("GraceUI's settings: %u mods may answer the game's lists", static_cast<unsigned>(taken));
  }
  g_kept_taps = taps::allowed_revision();
  // The player's hotkey bindings (D208): ids, key names and chords only, each checked as the Hotkeys page would.
  if (const auto found = file.find("hotkey_bindings"); found != file.end() && found->is_array()) {
    std::size_t taken = 0;
    for (const protocol::Json& entry : *found) {
      if (!entry.is_object() || !entry.contains("mod") || !entry["mod"].is_string() || !entry.contains("action") ||
          !entry["action"].is_string() || !entry.contains("key") || !entry["key"].is_string()) {
        continue;
      }
      grace::input::Chosen chosen;
      const std::string& key = entry["key"].get_ref<const std::string&>();
      const std::uint32_t chord = entry.contains("chord") && entry["chord"].is_number_unsigned()
                                      ? entry["chord"].get<std::uint32_t>() : 0u;
      if (!grace::input::key_from_text(key, chosen.key, chosen.modifiers) || grace::input::reserved_key(chosen.key) ||
          (chord != 0 && !grace::input::valid_chord(chord))) {
        continue;
      }
      chosen.chord = chord;
      taken += input::kept_bindings().keep(entry["mod"].get_ref<const std::string&>(),
                                           entry["action"].get_ref<const std::string&>(), chosen) ? 1 : 0;
    }
    log_line("GraceUI's settings: %u hotkey bindings kept", static_cast<unsigned>(taken));
    apply_kept_to_registered();
  }
  g_kept_bindings = input::kept_bindings().revision();
}

// The paired devices (G9, §7.2 item 16): Game\GraceUI\user\devices.toml, a file of their own, never a settings file, so
// that Copy settings, the bug report and recordings never carry it. Its hashes, names and dates only; never logged.
bool devices_path(std::filesystem::path& out) {
  std::wstring folder;
  if (!atlas::own_folder(folder)) {
    return false;
  }
  out = std::filesystem::path(folder) / L"user" / L"devices.toml";
  return true;
}

void restore_devices() {
  std::filesystem::path path;
  std::error_code error;
  if (!devices_path(path) || !std::filesystem::is_regular_file(path, error)) {
    return;  // none paired yet
  }
  const std::uintmax_t size = std::filesystem::file_size(path, error);
  if (error || size > kSettingsFileMax) {
    log_line("the paired devices were not read: the file is %s; no device is paired", error ? "unreadable" : "too large");
    return;
  }
  std::ifstream in(path, std::ios::binary);
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  grace::spaces::DevicesRead read = grace::spaces::read_devices(text);
  if (!read.ok) {
    log_line("the paired devices were not read: the file is not GraceUI's; no device is paired");
    return;
  }
  devices() = std::move(read.devices);
  log_line("paired devices: %u kept from an earlier session, %u left out", static_cast<unsigned>(devices().size()),
           static_cast<unsigned>(read.left_out));
}

void keep_devices() noexcept {
  try {
    std::filesystem::path path;
    if (!devices_path(path)) {
      throw std::runtime_error("no folder");
    }
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    std::filesystem::path partial = path;
    partial += L".partial";
    {
      std::ofstream out(partial, std::ios::binary | std::ios::trunc);
      out << grace::spaces::write_devices(devices());
      if (!out.flush()) {
        throw std::runtime_error("not written");
      }
    }
    // Whole or not at all, as the settings file (D179).
    if (MoveFileExW(partial.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) == FALSE) {
      throw std::runtime_error("not replaced");
    }
    g_devices_keep_failed = false;
  } catch (...) {
    if (!g_devices_keep_failed) {
      log_line("the paired devices could not be kept for the next session (GraceUI's user folder is not writable)");
    }
    g_devices_keep_failed = true;
  }
}

bool lan_on(const grace::spaces::OwnSpace& own) {
  const protocol::Json& lan = own.store().held("dashboard.lan");
  return !state::serve_only() && lan.is_boolean() && lan.get<bool>();  // with no game, this PC alone (G29, D408)
}

// The PC's local date, as a device's "paired" (YYYY-MM-DD).
std::string today() {
  SYSTEMTIME now{};
  GetLocalTime(&now);
  char text[16] = {};
  std::snprintf(text, sizeof text, "%04u-%02u-%02u", static_cast<unsigned>(now.wYear), static_cast<unsigned>(now.wMonth),
                static_cast<unsigned>(now.wDay));
  return text;
}

// The devices the server paired since GraceUI's thread last looked: kept, and shown on the sheet that paired them.
void take_paired_devices() {
  if (g_server == nullptr) {
    return;
  }
  bool any = false;
  for (grace::serve::PairedDevice& fresh : g_server->take_paired()) {
    grace::spaces::PairedDeviceRecord device;
    device.id = fresh.id;
    device.name = fresh.name;
    device.paired = today();
    device.hash = fresh.hash;
    if (devices().size() >= grace::serve::kMaxDevices || !grace::serve::valid_device_id(device.id) ||
        !grace::serve::valid_device_name(device.name)) {
      continue;  // never: the server refuses a seventeenth, and names and ids it did not check
    }
    devices().push_back(std::move(device));
    any = true;
    log_line("a device was paired with the browser view (%u paired)", static_cast<unsigned>(devices().size()));
    if (g_pairing != nullptr && g_pairing->active) {
      g_pairing->paired = true;
      g_pairing->paired_name = fresh.name;
    }
  }
  if (any) {
    keep_devices();
    g_server->set_devices(grace::spaces::device_keys(devices()));
  }
}

// What a mod's caps say it uses, in the Mods page's words; a name GraceUI does not know is left out.
std::string uses_words(std::string_view caps) {
  static constexpr std::pair<std::string_view, std::string_view> kWords[] = {
      {GRACEUI_CAP_PAGES, "pages"},         {GRACEUI_CAP_NOTICES, "notices"},
      {GRACEUI_CAP_PANELS, "panels"},       {GRACEUI_CAP_TEXTURES, "textures"},
      {GRACEUI_CAP_FACES, "faces"},         {GRACEUI_CAP_INPUT, "input"},
      {GRACEUI_CAP_HOLDER_EVENTS, "input events"}, {GRACEUI_CAP_HOTKEYS, "hotkeys"},
      {GRACEUI_CAP_WORLD_STATE, "world state"},    {GRACEUI_CAP_DISPLAY, "the display"},
      {GRACEUI_CAP_PAD_CHORDS, "pad chords"},      {GRACEUI_CAP_HOTKEY_BINDINGS, "hotkey bindings"},
      {GRACEUI_CAP_WAKE, "a wait handle"},         {GRACEUI_CAP_HOTKEY_BY, "what pressed a hotkey"},
      {GRACEUI_CAP_PLAIN_TEXT, "Plain text"},      {GRACEUI_CAP_LIST_TAPS, "the game's lists"},
      {GRACEUI_CAP_TAP_GOODS, "buying and selling"},
  };
  std::string out;
  for (const auto& [cap, word] : kWords) {
    bool named = false;
    for (std::size_t at = 0; at < caps.size();) {
      const std::size_t end = std::min(caps.find(' ', at), caps.size());
      named = named || caps.substr(at, end - at) == cap;
      at = end + 1;
    }
    if (named) {
      out += out.empty() ? std::string(word) : ", " + std::string(word);
    }
  }
  if (out.empty()) {
    return "Nothing named";
  }
  if (out[0] >= 'a' && out[0] <= 'z') {
    out[0] = static_cast<char>(out[0] - 'a' + 'A');  // "Plain text" is a capital already (D268)
  }
  return out;
}

// The Mods page's topics (D181): the mods connected now, with their notices' switch, and the quiet mods' kept notices.
// Built on GraceUI's thread at every wake and published only when they change.
protocol::Json mods_body() {
  protocol::Json rows = protocol::Json::array();
  grace::abi::ConsumerInfo info;
  for (std::uint32_t i = 0; session::consumers().info(i, info); ++i) {
    rows.push_back({{"id", info.id},
                    {"mod", info.name},
                    {"version", std::to_string(GRACEUI_VERSION_MAJOR(info.version)) + "." +
                                    std::to_string(GRACEUI_VERSION_MINOR(info.version)) + "." +
                                    std::to_string(GRACEUI_VERSION_PATCH(info.version))},
                    {"uses", uses_words(info.caps)},
                    {"notices", session::quiet().quiet(info.id) ? "Quiet" : "Shown"}});
  }
  return {{"columns",
           {{{"id", "mod"}, {"label", "Mod"}},
            {{"id", "version"}, {"label", "Version"}, {"numeric", true}},
            {{"id", "uses"}, {"label", "Uses"}},
            {{"id", "notices"},
             {"label", "Notices"},
             {"switch", {{"command", "mods.notices"}, {"key", "id"}, {"on", "Shown"}, {"off", "Quiet"}}}}}},
          {"rows", std::move(rows)}};
}

// The Mods page's Pictures (D369): each connected mod that has asked for a capture this session, or whose pictures the
// player turned off, with what it keeps in GraceUI's store (its pictures' count and size), how many it read as bytes
// this session (D373) and its switch. No key, no picture and no path: what a mod captured shows on its own pages alone.
protocol::Json pictures_body() {
  protocol::Json rows = protocol::Json::array();
  grace::abi::ConsumerInfo info;
  for (std::uint32_t i = 0; session::consumers().info(i, info); ++i) {
    const bool off = capture::off(info.id);
    if (!off && !capture::asked(info.id)) {
      continue;
    }
    std::uint64_t count = 0;
    std::uint64_t bytes = 0;
    capture::kept(info.id, count, bytes);
    char kept[48];
    std::snprintf(kept, sizeof kept, "%llu · %.1f MiB", static_cast<unsigned long long>(count),
                  static_cast<double>(bytes) / (1024.0 * 1024.0));
    // The pictures it took as bytes this session (D373): handed to the mod itself, to send where its own settings say.
    rows.push_back({{"id", info.id},
                    {"mod", info.name},
                    {"kept", kept},
                    {"read", std::to_string(capture::bytes_read(info.id))},
                    {"pictures", off ? "Off" : "On"}});
  }
  return {{"columns",
           {{{"id", "mod"}, {"label", "Mod"}},
            {{"id", "kept"}, {"label", "Kept"}, {"numeric", true}},
            {{"id", "read"}, {"label", "Read by the mod"}, {"numeric", true}},
            {{"id", "pictures"},
             {"label", "Pictures"},
             {"switch", {{"command", "mods.pictures"}, {"key", "id"}, {"on", "On"}, {"off", "Off"}}}}}},
          {"rows", std::move(rows)}};
}

// The Mods page's Answers (D530): each connected mod that would answer the game's own lists for the player, with its
// switch, off until the player turns it on.
protocol::Json taps_body() {
  protocol::Json rows = protocol::Json::array();
  grace::abi::ConsumerInfo info;
  for (std::uint32_t i = 0; session::consumers().info(i, info); ++i) {
    if (taps::listed(info.owner, info.id, info.caps)) {
      rows.push_back({{"id", info.id},
                      {"mod", info.name},
                      {"keys", taps::wants_talk(info.caps) ? "Up, down, choose, Talk" : "Up, down, choose"},
                      {"taps", taps::allowed(info.id, info.caps) ? "Allowed" : "Off"}});
    }
  }
  return {{"columns",
           {{{"id", "mod"}, {"label", "Mod"}},
            {{"id", "keys"}, {"label", "Presses"}},
            {{"id", "taps"},
             {"label", "Answers the game's lists"},
             {"switch", {{"command", "mods.taps"}, {"key", "id"}, {"on", "Allowed"}, {"off", "Off"}}}}}},
          {"rows", std::move(rows)}};
}

// ... and its Buying and selling (D556): each connected mod that names "tap-goods", with a switch of its own, off likewise.
protocol::Json goods_body() {
  protocol::Json rows = protocol::Json::array();
  grace::abi::ConsumerInfo info;
  for (std::uint32_t i = 0; session::consumers().info(i, info); ++i) {
    if (taps::goods_listed(info.id, info.caps)) {
      rows.push_back({{"id", info.id},
                      {"mod", info.name},
                      {"keys", "The arrows, the kinds, choose, back"},
                      {"goods", taps::goods_allowed(info.id) ? "Allowed" : "Off"}});
    }
  }
  return {{"columns",
           {{{"id", "mod"}, {"label", "Mod"}},
            {{"id", "keys"}, {"label", "Presses"}},
            {{"id", "goods"},
             {"label", "Buys and sells"},
             {"switch", {{"command", "mods.goods"}, {"key", "id"}, {"on", "Allowed"}, {"off", "Off"}}}}}},
          {"rows", std::move(rows)}};
}

// The Hotkeys page's list (D206): the menu's key, then every mod's hotkeys with their defaults, and for each default
// another took first, whose it is. Built on GraceUI's thread at every wake, published only when it changes.
protocol::Json hotkeys_body() {
  static grace::input::Listed listed[grace::input::kMaxHotkeys];  // GraceUI's thread alone; kept off its stack
  const std::size_t count = input::hotkeys().list(listed, grace::input::kMaxHotkeys);
  const auto mod_name = [](std::uint16_t owner) {
    grace::abi::ConsumerInfo info;
    return session::consumers().info_of(owner, info) ? std::string(info.name) : std::string("A mod that has gone");
  };
  const grace::input::Key menu = input::menu_key();
  // Whose a default is: the hotkey that has it bound, or the menu's.
  const auto key_holder = [&](const grace::input::Listed& one) -> std::string {
    if (one.key == menu) {
      return "the menu";
    }
    for (std::size_t i = 0; i < count; ++i) {
      if (listed[i].key_bound && listed[i].key == one.key && listed[i].modifiers == one.modifiers) {
        return mod_name(listed[i].owner);
      }
    }
    return "another hotkey";
  };
  const auto chord_holder = [&](const grace::input::Listed& one) -> std::string {
    for (std::size_t i = 0; i < count; ++i) {
      if (listed[i].chord_bound && listed[i].chord == one.chord) {
        return mod_name(listed[i].owner);
      }
    }
    return "another hotkey";
  };
  protocol::Json rows = protocol::Json::array();
  rows.push_back({{"mod", "GraceUI"},
                  {"action", "Open the menu"},
                  {"key", grace::input::key_text(menu, 0)},
                  {"chord", "No pad chord"},
                  {"state", "Bound"}});
  for (std::size_t i = 0; i < count; ++i) {
    const grace::input::Listed& one = listed[i];
    const bool has_key = one.key != grace::input::kNoKey;
    const bool has_chord = one.chord != 0;
    const std::string key = has_key ? grace::input::key_text(one.key, one.modifiers) : "No key";
    const bool key_lost = has_key && !one.key_bound;
    const bool chord_lost = has_chord && !one.chord_bound;
    std::string state;
    if (!has_key && !has_chord) {
      state = "Unbound: no key or pad chord";
    } else if (!key_lost && !chord_lost) {
      state = "Bound";
    } else {
      // A default another took first; with both named and one lost, the other still fires it.
      const std::string key_words = one.key == menu ? key + " opens the menu" : key_holder(one) + " took " + key + " first";
      const std::string chord_words = chord_holder(one) + " took its chord first";
      if (key_lost && chord_lost) {
        state = "Unbound: " + key_words + "; " + chord_words;
      } else if (key_lost) {
        state = (has_chord ? "Key unbound: " : "Unbound: ") + key_words;
      } else {
        state = (has_key ? "Chord unbound: " : "Unbound: ") + chord_words;
      }
    }
    if (one.paused && (has_key || has_chord)) {
      // Paused by its mod (ABI 1.11, D280): neither fires nor keeps its key or chord, whatever else is said of them.
      state = state == "Bound" ? std::string("Paused by its mod for now") : "Paused by its mod for now; " + state;
    }
    grace::abi::ConsumerInfo info;
    const std::string row_id = session::consumers().info_of(one.owner, info)
                                   ? std::string(info.id) + "/" + std::string(one.action()) : std::string();
    rows.push_back({{"id", row_id},
                    {"mod", mod_name(one.owner)},
                    {"action", one.name().empty() ? std::string(one.action()) : std::string(one.name())},
                    {"key", key},
                    {"chord", has_chord ? grace::input::chord_text(one.chord) : std::string("No pad chord")},
                    {"state", std::move(state)}});
  }
  return {{"columns",
           {{{"id", "mod"}, {"label", "Mod"}},
            {{"id", "action"}, {"label", "Action"}},
            {{"id", "key"}, {"label", "Key"}},
            {{"id", "chord"}, {"label", "Pad chord"}},
            {{"id", "state"}, {"label", "State"}}}},
          {"rows", std::move(rows)}};
}

protocol::Json notices_body() {
  protocol::Json rows = protocol::Json::array();
  for (const grace::abi::QuietNotices::Kept& kept : session::quiet().kept()) {
    rows.push_back({{"mod", kept.name}, {"text", kept.text}});
  }
  return {{"columns", {{{"id", "mod"}, {"label", "Mod"}}, {{"id", "text"}, {"label", "Notice"}}}},
          {"rows", std::move(rows)}};
}

#if defined(GRACEUI_TEST_EXPORTS)
// What GraceUI_Test_GetTopic reads: a copy of each topic's text, under a lock, since a test reads while GraceUI's thread
// may be replacing the body. Made at its first use, never destroyed.
constinit grace::abi::SpinLock g_test_topics_lock;
std::map<std::string, std::string, std::less<>>& test_topics() {
  static auto* const made = new std::map<std::string, std::string, std::less<>>();
  return *made;
}
#endif

// About and the Browser view's status (D184): what GraceUI is, and where and whether the browser view is served.
protocol::Json item(const char* label, std::string value) { return {{"label", label}, {"value", std::move(value)}}; }

protocol::Json about_body() {
  return {{"items",
           {item("Version", "GraceUI " + version_text()),
            item("Interface", "ABI 1." + std::to_string(GRACEUI_ABI1_MINOR) + ", protocol " +
                                  std::string(protocol::kProtocolVersion)),
            item("Licence", "MIT"), item("Built on", "Dear ImGui and MinHook in game; Preact in the browser"),
            item("Type", "Cinzel, EB Garamond, Noto Sans and Noto Sans Mono, under the SIL Open Font Licence")}}};
}

// Whether GraceUI shows in the game, and how it takes the game's picture (D472): what graceui.log says, in a player's
// words. Where the menu can't be shown, the browser is the one place left to say so.
void add_overlay_checks(protocol::Json& checks) {
  const auto add = [&checks](const char* label, const char* state, const char* detail) {
    checks.push_back({{"label", label}, {"state", state}, {"detail", detail}});
  };
  constexpr const char* kInGame = "The menu in the game";
  const HostState host = state::host.load(std::memory_order_acquire);
  if (state::render_off.load(std::memory_order_acquire)) {
    add(kInGame, "fail",
        "GraceUI stopped drawing after a fault, so neither its menu nor other mods' panels show until the game is started "
        "again. These pages work as before, and the Log page says why.");
    return;
  }
  if (host == HostState::failed) {
    add(kInGame, "fail",
        "GraceUI could not join the game's picture this time, so neither its menu nor other mods' panels show. These "
        "pages work as before, and the Log page says why.");
    return;
  }
  const hooks::NoPicture missing = hooks::no_picture();
  if (missing == hooks::NoPicture::hidden) {
    add(kInGame, "fail",
        "Another mod shows the game's picture in a way GraceUI cannot follow, so neither its menu nor other mods' panels "
        "show. These pages work as before.");
    return;
  }
  if (missing == hooks::NoPicture::not_seen) {
    add(kInGame, "warn",
        "The game's picture was set up before GraceUI could see it. The menu shows once the game sets it up again, as "
        "a change of its screen mode does. These pages work as before.");
    return;
  }
  if (!state::bound.load(std::memory_order_relaxed) ||
      state::queue_method.load(std::memory_order_relaxed) == QueueMethod::none) {
    add(kInGame, "wait", "Waiting for the game's picture.");
    return;
  }
  switch (atlas::menu_lack()) {
    case atlas::MenuLack::none:
      add(kInGame, "pass", "It shows over the game's picture.");
      break;
    case atlas::MenuLack::files:
      add(kInGame, "fail",
          "GraceUI's fonts are missing or damaged, so its menu cannot open. Other mods' panels and notices show, in a plain "
          "face. Close the game and copy GraceUI's whole folder into the game's folder again.");
      break;
    case atlas::MenuLack::room:
      add(kInGame, "fail",
          "The menu's letters found no room, so it cannot open until the game is started again. A smaller Menu size may "
          "help. Other mods' panels and notices show.");
      break;
  }

  constexpr const char* kColours = "The menu's colours";
  const draw::HdrState hdr = draw::hdr_state();
  const bool drawn_in_hdr = draw::hdr_now();
  switch (menu::hdr_setting()) {
    case grace::view::HdrSetting::on:
      add(kColours, "pass", drawn_in_hdr ? "They are in HDR, as HDR is set to On on the Menu page."
                                         : "They are in SDR, as the game's picture is, although HDR is set to On on the "
                                           "Menu page.");
      return;
    case grace::view::HdrSetting::off:
      add(kColours, "pass", "They are in SDR, as HDR is set to Off on the Menu page.");
      return;
    case grace::view::HdrSetting::automatic:
      break;
  }
  if (hdr.game == grace::view::GameSpace::unknown && hdr.path == grace::view::HdrPath::hdr10) {
    add(kColours, "warn",
        "GraceUI could not hear whether the game's picture is in HDR, and goes by the display, which is. If the menu "
        "looks faded, set HDR to Off on the Menu page.");
    return;
  }
  add(kColours, "pass", drawn_in_hdr ? "The game's picture is in HDR, and so are they."
                                     : "The game's picture is in SDR, and so are they.");
}

// GraceUI › Compatibility (§2.9, D335): its folder's check against graceui.toml, then each connected mod, the GraceUI
// it asks for and the ABI it was built against. A mod built against a later ABI minor runs with what this one has,
// its calls checked by size (D74): a warning, not a failure.
protocol::Json compatibility_body() {
  const auto version_words = [](std::uint32_t packed) {
    return std::to_string(GRACEUI_VERSION_MAJOR(packed)) + "." + std::to_string(GRACEUI_VERSION_MINOR(packed)) + "." +
           std::to_string(GRACEUI_VERSION_PATCH(packed));
  };
  const folder::Outcome own = folder::outcome();
  protocol::Json checks = protocol::Json::array();
  checks.push_back({{"label", "GraceUI's folder"}, {"state", own.state}, {"detail", own.detail}});
  if (!state::serve_only()) {
    add_overlay_checks(checks);
  }
  grace::abi::ConsumerInfo info;
  for (std::uint32_t i = 0; session::consumers().info(i, info); ++i) {
    const bool later = info.abi_minor > GRACEUI_ABI1_MINOR;
    std::string detail = "Built against ABI 1." + std::to_string(info.abi_minor) + (info.floor != 0
                             ? "; asks for GraceUI " + version_words(info.floor) + " or later"
                             : std::string()) +
                         ". This is GraceUI " + version_text() + " with ABI 1." + std::to_string(GRACEUI_ABI1_MINOR) +
                         (later ? ": it runs without what the later ABI adds." : ".");
    checks.push_back({{"label", info.name}, {"state", later ? "warn" : "pass"}, {"detail", std::move(detail)}});
  }
  return {{"checks", std::move(checks)}};
}

protocol::Json dashboard_body(const grace::spaces::OwnSpace& own) {
  const protocol::Json& enabled = own.store().held("dashboard.enabled");
  std::string address;
  if (g_running.load(std::memory_order_acquire)) {
    address = "http://127.0.0.1:" + std::to_string(g_port.load(std::memory_order_relaxed)) + "/";
  } else if (session::notice_only() || g_closed.load(std::memory_order_acquire)) {
    address = "Closed for this session: an anti-cheat was found";
  } else if (!state::serve_only() && (!enabled.is_boolean() || !enabled.get<bool>())) {
    address = "Off: the browser view is switched off";
  } else if (g_start_failed.load(std::memory_order_relaxed)) {
    address = "Not served: it could not start (the log says why)";
  } else if (g_port_held.load(std::memory_order_relaxed)) {
    address = "Waiting: another program holds port " + std::to_string(port_setting(own));
  } else {
    address = "Not served: no mod's pages ask for the browser view";
  }
  const bool running = g_server != nullptr && g_running.load(std::memory_order_acquire);
  const std::size_t open = running ? g_server->stats().websockets : 0;
  // Other devices (G9): never the PC's own network address, which only the pairing sheet shows, in game (PV3).
  std::string other;
  if (!lan_on(own)) {
    other = "Off";
  } else if (!running) {
    other = "On, once the browser view is served";
  } else if (g_server->network_addresses().empty()) {
    other = "On, but this PC has no home network address to listen on";
  } else {
    other = "On: served on this PC's home network too";
  }
  protocol::Json items = {item("Address", std::move(address)), item("Browsers connected", std::to_string(open))};
  if (state::serve_only()) {
    return {{"items", std::move(items)}};  // other devices are the game's (D408)
  }
  items.push_back(item("Other devices", std::move(other)));
  if (lan_on(own) || !devices().empty()) {
    const std::size_t connected = running ? g_server->connected_devices().size() : 0;
    items.push_back(item("Devices connected", std::to_string(connected) + " of " + std::to_string(devices().size()) +
                                                   " paired"));
  }
  return {{"items", std::move(items)}};
}

// The devices paired (G9): each listed, whether Other devices is on or off, with its Forget (the table's row action).
protocol::Json devices_body() {
  const std::vector<std::string> connected = g_server != nullptr && g_running.load(std::memory_order_acquire)
                                                 ? g_server->connected_devices()
                                                 : std::vector<std::string>();
  protocol::Json rows = protocol::Json::array();
  for (const grace::spaces::PairedDeviceRecord& device : devices()) {
    const bool now = std::find(connected.begin(), connected.end(), device.id) != connected.end();
    rows.push_back({{"id", device.id},
                    {"name", device.name},
                    {"paired", device.paired},
                    {"state", now ? "Connected" : "Not connected"}});
  }
  return {{"columns",
           {{{"id", "name"}, {"label", "Device"}},
            {{"id", "paired"}, {"label", "Paired"}},
            {{"id", "state"}, {"label", "Now"}}}},
          {"rows", std::move(rows)}};
}

// GraceUI's log to its Log page (D328): the lines written since the last wake, oldest first, as rows of graceui.log,
// each with the date and time it was written (D465); "GraceUI: " left off, and a line that seems to name a place on this PC said to be left
// out, as the file has it (PV3). Lines the ring overwrote first are skipped; one still being written waits for the next
// wake.
constinit std::uint64_t g_log_fed = 0;

void refresh_log(grace::spaces::OwnSpace& own) {
  const std::uint64_t count = log_count();
  g_log_fed = std::max(g_log_fed, log_oldest());
  if (g_log_fed >= count) {
    return;
  }
  std::vector<protocol::Json> rows;
  for (; g_log_fed < count; ++g_log_fed) {
    LogText text{};
    std::uint64_t at = 0;
    if (!log_copy_number(g_log_fed, text, &at)) {
      break;
    }
    text.back() = '\0';
    std::string_view line(text.data());
    if (line.starts_with(log_prefix())) {
      line.remove_prefix(log_prefix().size());
    }
    // Left out as the log file leaves it out (D282, D348).
    const char* left_out = grace::abi::names_a_path(line) ? "a line that named a place on this PC was left out"
                           : grace::abi::names_something_personal(line)
                               ? "a line that named an address, a SteamID or a key was left out"
                               : nullptr;
    rows.push_back({{"time", log_time_text(at, false).data()},
                    {"line", left_out != nullptr ? std::string(left_out) : std::string(line)}});
  }
  own.append_rows("graceui.log", std::move(rows));
#if defined(GRACEUI_TEST_EXPORTS)
  if (const protocol::Json* body = own.state_of("graceui.log"); body != nullptr) {
    std::string copy = body->dump();
    g_test_topics_lock.lock();
    test_topics()["graceui.log"] = std::move(copy);
    g_test_topics_lock.unlock();
  }
#endif
}

void refresh_topics(grace::spaces::OwnSpace& own) {
  for (const auto& [topic, body] : {std::pair<const char*, protocol::Json>{"graceui.mods", mods_body()},
                                    std::pair<const char*, protocol::Json>{"graceui.notices", notices_body()},
                                    std::pair<const char*, protocol::Json>{"graceui.pictures", pictures_body()},
                                    std::pair<const char*, protocol::Json>{"graceui.taps", taps_body()},
                                    std::pair<const char*, protocol::Json>{"graceui.goods", goods_body()},
                                    std::pair<const char*, protocol::Json>{"graceui.hotkeys", hotkeys_body()},
                                    std::pair<const char*, protocol::Json>{"graceui.about", about_body()},
                                    std::pair<const char*, protocol::Json>{"graceui.compatibility",
                                                                           compatibility_body()},
                                    std::pair<const char*, protocol::Json>{"graceui.dashboard", dashboard_body(own)},
                                    std::pair<const char*, protocol::Json>{"graceui.devices", devices_body()}}) {
    const protocol::Json* now = own.state_of(topic);
    if (now == nullptr || *now != body) {
#if defined(GRACEUI_TEST_EXPORTS)
      std::string text = body.dump();
      g_test_topics_lock.lock();
      test_topics()[topic] = std::move(text);
      g_test_topics_lock.unlock();
#endif
      own.set_state(topic, body);
    }
  }
}

// mods.pictures, from either view (D369): {"id": a connected mod's id, "on": whether it may take pictures and they
// show}. Off, its captures are told GRACEUI_CAPTURE_OFF and its pictures are not shown, though kept.
grace::pages::Outcome mods_pictures(const protocol::Cmd& command) {
  grace::pages::Outcome out;
  const protocol::Json& args = command.args;
  if (!args.is_object() || !args.contains("id") || !args["id"].is_string() || !args.contains("on") ||
      !args["on"].is_boolean()) {
    out.error = protocol::ErrorCode::bad_message;
    return out;
  }
  const std::string& id = args["id"].get_ref<const std::string&>();
  bool connected = false;
  grace::abi::ConsumerInfo info;
  for (std::uint32_t i = 0; !connected && session::consumers().info(i, info); ++i) {
    connected = id == info.id;
  }
  if (!connected) {
    out.error = protocol::ErrorCode::invalid_value;
    out.detail = "That mod is not connected now.";
    return out;
  }
  const bool off = !args["on"].get<bool>();
  if (!capture::set_off(id, off)) {
    out.error = protocol::ErrorCode::invalid_value;
    out.detail = "Too many mods have their pictures off already.";
    return out;
  }
  log_line("%s's pictures are %s", info.id, off ? "off: its captures are refused and its pictures not shown" : "on");
  if (grace::spaces::OwnSpace* own = g_own.load(std::memory_order_acquire); own != nullptr) {
    refresh_topics(*own);
  }
  keep_own_settings();
  out.ok = true;
  return out;
}

// mods.goods, from either view on this PC (D556): the same for buying and selling by the player's own press. Off, its asks
// are answered GRACEUI_TAP_NOT_ALLOWED, and what an earlier press went for is over.
grace::pages::Outcome mods_goods(const protocol::Cmd& command) {
  grace::pages::Outcome out;
  const protocol::Json& args = command.args;
  if (!args.is_object() || !args.contains("id") || !args["id"].is_string() || !args.contains("on") ||
      !args["on"].is_boolean()) {
    out.error = protocol::ErrorCode::bad_message;
    return out;
  }
  const std::string& id = args["id"].get_ref<const std::string&>();
  grace::abi::ConsumerInfo info;
  bool connected = false;
  for (std::uint32_t i = 0; !connected && session::consumers().info(i, info); ++i) {
    connected = id == info.id;
  }
  const bool on = args["on"].get<bool>();
  if (!connected || (on && !taps::wants_goods(info.caps))) {
    out.error = protocol::ErrorCode::invalid_value;
    out.detail = connected ? "That mod does not buy or sell." : "That mod is not connected now.";
    return out;
  }
  if (!taps::set_granted(taps::Grant::goods, id, on)) {
    out.error = protocol::ErrorCode::invalid_value;
    out.detail = "Too many mods are allowed already.";
    return out;
  }
  if (on) {
    session::own_notice_withdraw(session::kOwnKeyGoods);  // what it asked for is done
  } else {
    taps::goods_off(info.owner);
    taps::stop();
  }
  log_line("%s %s buy and sell for the player, at their press of its button", info.id, on ? "may" : "may not");
  if (grace::spaces::OwnSpace* own = g_own.load(std::memory_order_acquire); own != nullptr) {
    refresh_topics(*own);
  }
  keep_own_settings();
  out.ok = true;
  return out;
}

// mods.taps, from either view on this PC (D530): {"id": a connected mod's id, "on": whether it may answer the game's own
// lists for the player}. Off, its asks are answered GRACEUI_TAP_NOT_ALLOWED, and a tap of its under way ends.
grace::pages::Outcome mods_taps(const protocol::Cmd& command) {
  grace::pages::Outcome out;
  const protocol::Json& args = command.args;
  if (!args.is_object() || !args.contains("id") || !args["id"].is_string() || !args.contains("on") ||
      !args["on"].is_boolean()) {
    out.error = protocol::ErrorCode::bad_message;
    return out;
  }
  const std::string& id = args["id"].get_ref<const std::string&>();
  bool connected = false;
  grace::abi::ConsumerInfo info;
  for (std::uint32_t i = 0; !connected && session::consumers().info(i, info); ++i) {
    connected = id == info.id;
  }
  if (!connected) {
    out.error = protocol::ErrorCode::invalid_value;
    out.detail = "That mod is not connected now.";
    return out;
  }
  const bool on = args["on"].get<bool>();
  if (!taps::set_allowed(id, info.caps, on)) {
    out.error = protocol::ErrorCode::invalid_value;
    out.detail = "Too many mods are allowed already.";
    return out;
  }
  if (on) {
    session::own_notice_withdraw(session::kOwnKeyTaps);  // what it asked for is done
  } else {
    taps::stop();
  }
  log_line("%s %s answer the game's lists for the player", info.id, on ? "may" : "may not");
  if (grace::spaces::OwnSpace* own = g_own.load(std::memory_order_acquire); own != nullptr) {
    refresh_topics(*own);
  }
  keep_own_settings();
  out.ok = true;
  return out;
}

// mods.notices, from either view (D181): {"id": a connected mod's id, "on": whether its notices show}.
grace::pages::Outcome mods_notices(const protocol::Cmd& command) {
  grace::pages::Outcome out;
  if (command.name != "mods.notices") {
    out.error = protocol::ErrorCode::unknown_command;
    out.detail = "Not available in this version.";
    return out;
  }
  const protocol::Json& args = command.args;
  if (!args.is_object() || !args.contains("id") || !args["id"].is_string() || !args.contains("on") ||
      !args["on"].is_boolean()) {
    out.error = protocol::ErrorCode::bad_message;
    return out;
  }
  const std::string& id = args["id"].get_ref<const std::string&>();
  std::uint32_t owner = 0;
  grace::abi::ConsumerInfo info;
  for (std::uint32_t i = 0; owner == 0 && session::consumers().info(i, info); ++i) {
    owner = id == info.id ? info.owner : 0;
  }
  if (owner == 0) {
    out.error = protocol::ErrorCode::invalid_value;
    out.detail = "That mod is not connected now.";
    return out;
  }
  const bool quiet = !args["on"].get<bool>();
  if (!session::quiet().set(id, quiet)) {
    out.error = protocol::ErrorCode::invalid_value;
    out.detail = "Too many mods are quiet already.";
    return out;
  }
  if (quiet) {
    session::notices().withdraw_owner(owner, input::now_ms());  // what it shows now goes too
  }
  log_line("%s's notices are %s", info.id, quiet ? "quiet: kept on the Mods page" : "shown again");
  if (grace::spaces::OwnSpace* own = g_own.load(std::memory_order_acquire); own != nullptr) {
    refresh_topics(*own);
  }
  keep_own_settings();
  out.ok = true;
  return out;
}

// ---- The Hotkeys page's changes (G37, D208).

// A hotkey by its row's id, "‹mod id›/‹action›": false if no connected mod has it now.
bool hotkey_of_row(std::string_view row, grace::input::Listed& out, std::string& mod_id) {
  const std::size_t slash = row.find('/');
  if (slash == std::string_view::npos || slash == 0 || slash + 1 >= row.size()) {
    return false;
  }
  const std::string_view mod = row.substr(0, slash);
  const std::string_view action = row.substr(slash + 1);
  grace::abi::ConsumerInfo info;
  std::uint32_t owner = 0;
  for (std::uint32_t i = 0; owner == 0 && session::consumers().info(i, info); ++i) {
    owner = mod == info.id ? info.owner : 0;
  }
  if (owner == 0) {
    return false;
  }
  static grace::input::Listed listed[grace::input::kMaxHotkeys];  // GraceUI's thread alone
  const std::size_t count = input::hotkeys().list(listed, grace::input::kMaxHotkeys);
  for (std::size_t i = 0; i < count; ++i) {
    if (listed[i].owner == owner && listed[i].action() == action) {
      out = listed[i];
      mod_id = std::string(mod);
      return true;
    }
  }
  return false;
}

// A hotkey's binding as it stands now, kept for the next session under its mod's and action's ids.
void keep_binding(std::uint32_t id) {
  grace::input::Listed now;
  grace::abi::ConsumerInfo info;
  if (input::hotkeys().find(id, now) && session::consumers().info_of(now.owner, info)) {
    input::kept_bindings().keep(info.id, now.action(), grace::input::Chosen{now.key, now.modifiers, now.chord});
  }
}

// "Tide Charts's Show the tide table": whose a hotkey is, in words.
std::string whose(std::uint32_t id) {
  grace::input::Listed one;
  grace::abi::ConsumerInfo info;
  if (!input::hotkeys().find(id, one) || !session::consumers().info_of(one.owner, info)) {
    return "another hotkey";
  }
  return std::string(info.name) + "'s " + std::string(one.name().empty() ? one.action() : one.name());
}

grace::pages::Outcome refusal(protocol::ErrorCode code, std::string words) {
  grace::pages::Outcome out;
  out.error = code;
  out.detail = std::move(words);
  return out;
}

// hotkeys.key, hotkeys.chord, hotkeys.reset and hotkeys.reset_all, from either view (D208): {"id": a row's id,
// "value": a key's name ("" for none) or a chord (0 for none), "confirm": true to move one another hotkey has}.
grace::pages::Outcome hotkeys_command(const protocol::Cmd& command) {
  const protocol::Json& args = command.args;
  if (command.name == "hotkeys.reset_all") {
    static grace::input::Listed listed[grace::input::kMaxHotkeys];
    const std::size_t count = input::hotkeys().list(listed, grace::input::kMaxHotkeys);
    for (std::size_t i = 0; i < count; ++i) {
      input::hotkeys().reset(listed[i].id, input::menu_key());
    }
    input::kept_bindings().forget_all();
    log_line("every hotkey is back to its mod's own keys");
    grace::pages::Outcome out;
    out.ok = true;
    return out;
  }
  if (!args.is_object() || !args.contains("id") || !args["id"].is_string()) {
    return refusal(protocol::ErrorCode::bad_message, "");
  }
  grace::input::Listed hotkey;
  std::string mod_id;
  if (!hotkey_of_row(args["id"].get_ref<const std::string&>(), hotkey, mod_id)) {
    return refusal(protocol::ErrorCode::invalid_value, "That mod is not connected now.");
  }
  const bool move = args.contains("confirm") && args["confirm"].is_boolean() && args["confirm"].get<bool>();
  grace::input::Taken other;
  grace::input::Rebound done = grace::input::Rebound::gone;
  if (command.name == "hotkeys.reset") {
    done = input::hotkeys().reset(hotkey.id, input::menu_key());
    if (done == grace::input::Rebound::done) {
      input::kept_bindings().forget(mod_id, hotkey.action());
    }
  } else if (command.name == "hotkeys.key") {
    grace::input::Key key = grace::input::kNoKey;
    std::uint8_t modifiers = 0;
    if (!args.contains("value") || !args["value"].is_string() ||
        !grace::input::key_from_text(args["value"].get_ref<const std::string&>(), key, modifiers)) {
      return refusal(protocol::ErrorCode::invalid_value, "Not a key GraceUI knows.");
    }
    done = input::hotkeys().rebind_key(hotkey.id, key, modifiers, input::menu_key(), move, other);
    if (done == grace::input::Rebound::taken) {
      const std::string name = grace::input::key_text(key, modifiers);
      if (other.menu) {
        return refusal(protocol::ErrorCode::invalid_value,
                       name + " opens the menu: give the menu another key first, or choose another here.");
      }
      return refusal(protocol::ErrorCode::confirm_required,
                     name + " is " + whose(other.id) + ". Use it here, and leave that one with no key?");
    }
  } else if (command.name == "hotkeys.chord") {
    if (!args.contains("value") || !args["value"].is_number_unsigned()) {
      return refusal(protocol::ErrorCode::invalid_value, "Not a pad chord.");
    }
    const auto chord = args["value"].get<std::uint64_t>();
    if (chord > 0xFFFFFFFFull) {
      return refusal(protocol::ErrorCode::invalid_value, "Not a pad chord.");
    }
    done = input::hotkeys().rebind_chord(hotkey.id, static_cast<std::uint32_t>(chord), move, other);
    if (done == grace::input::Rebound::taken) {
      return refusal(protocol::ErrorCode::confirm_required,
                     grace::input::chord_text(static_cast<std::uint32_t>(chord)) + " is " + whose(other.id) +
                         ". Use it here, and leave that one with no pad chord?");
    }
  } else {
    return refusal(protocol::ErrorCode::unknown_command, "Not available in this version.");
  }
  if (done == grace::input::Rebound::invalid) {
    return refusal(protocol::ErrorCode::invalid_value,
                   command.name == "hotkeys.chord"
                       ? "A pad chord is two different buttons: not a trigger or a stick."
                       : "Escape, Alt+F4, and the Ctrl, Shift, Alt and Windows keys alone cannot be a hotkey.");
  }
  if (done == grace::input::Rebound::gone) {
    return refusal(protocol::ErrorCode::invalid_value, "That hotkey has gone.");
  }
  if (command.name != "hotkeys.reset") {
    keep_binding(hotkey.id);
  }
  if (other.id != 0) {
    keep_binding(other.id);  // the one that lost it stays without it, whichever mod registers first next time
  }
  grace::input::Listed now;
  input::hotkeys().find(hotkey.id, now);
  log_line("%s's hotkey %.*s: key %s, pad chord %s", mod_id.c_str(), static_cast<int>(now.action().size()),
           now.action().data(), now.key == grace::input::kNoKey ? "none" : grace::input::key_text(now.key, now.modifiers).c_str(),
           now.chord == 0 ? "none" : grace::input::chord_text(now.chord).c_str());
  grace::pages::Outcome out;
  out.ok = true;
  return out;
}

// dashboard.forget_device, in game or from this PC's browser (never a device's: sensitive, §7.2 item 16): {"id": a
// paired device's id}. Revoked at once: the server closes its connections, and the file forgets it.
grace::pages::Outcome forget_device(const protocol::Cmd& command) {
  const protocol::Json& args = command.args;
  if (!args.is_object() || !args.contains("id") || !args["id"].is_string() ||
      !grace::serve::valid_device_id(args["id"].get_ref<const std::string&>())) {
    return refusal(protocol::ErrorCode::invalid_value, "Not a device GraceUI knows.");
  }
  const std::string& id = args["id"].get_ref<const std::string&>();
  std::vector<grace::spaces::PairedDeviceRecord>& list = devices();
  const auto found = std::find_if(list.begin(), list.end(), [&](const auto& d) { return d.id == id; });
  if (found == list.end()) {
    return refusal(protocol::ErrorCode::invalid_value, "That device is not paired: it may have been forgotten already.");
  }
  list.erase(found);
  keep_devices();
  if (g_server != nullptr) {
    g_server->set_devices(grace::spaces::device_keys(list));
  }
  log_line("a device was forgotten (%u paired)", static_cast<unsigned>(list.size()));
  grace::pages::Outcome out;
  out.ok = true;
  return out;
}

// desktop.reset_places, from either view (G46, proposal 0019 §6): every window's remembered place forgotten, and the
// open ones, with the windowed menu, put back where they first opened.
grace::pages::Outcome reset_places() {
  desk::reset_places();
  hooks::wake();  // GraceUI's thread places them and keeps the file
  grace::pages::Outcome out;
  out.ok = true;
  return out;
}

// GraceUI's own commands past its settings (invariant 3): one entry point each.
grace::pages::Outcome own_command(const protocol::Cmd& command) {
  grace::pages::Outcome out =
      command.name.rfind("hotkeys.", 0) == 0   ? hotkeys_command(command)
      : command.name == "dashboard.forget_device" ? forget_device(command)
      : command.name == "desktop.reset_places"    ? reset_places()
      : command.name == "mods.pictures"           ? mods_pictures(command)
      : command.name == "mods.taps"               ? mods_taps(command)
      : command.name == "mods.goods"              ? mods_goods(command)
      : command.name == "dashboard.pair"
          // The menu answers it in game; a browser never shows a code (D66).
          ? refusal(protocol::ErrorCode::not_now,
                    "Only in game: choose Pair a device on GraceUI's Browser view page there, where the code is shown.")
          : mods_notices(command);
  if (out.ok) {
    wake::signal_owners(input::hotkeys().changed_owners());  // their mods' polls have the change (D210, D212)
    if (grace::spaces::OwnSpace* own = g_own.load(std::memory_order_acquire); own != nullptr) {
      refresh_topics(*own);
    }
    keep_own_settings();
  }
  return out;
}

// hotkeys.menu's own rules past a key name's (D208): one key alone, never Escape or a modifier.
std::optional<grace::pages::Outcome> check_setting(const protocol::Cmd& command) {
  const protocol::Json& args = command.args;
  if (!args.is_object() || args.value("key", std::string()) != "hotkeys.menu" || !args.contains("value") ||
      !args["value"].is_string()) {
    return std::nullopt;
  }
  grace::input::Key key = grace::input::kNoKey;
  std::uint8_t modifiers = 0;
  if (!grace::input::key_from_text(args["value"].get_ref<const std::string&>(), key, modifiers)) {
    return refusal(protocol::ErrorCode::invalid_value, "Not a key GraceUI knows.");
  }
  if (modifiers != 0) {
    return refusal(protocol::ErrorCode::invalid_value, "The menu's key takes no Ctrl, Shift or Alt.");
  }
  if (key == grace::input::kNoKey || grace::input::reserved_key(key)) {
    return refusal(protocol::ErrorCode::invalid_value, "Escape and the Ctrl, Shift, Alt and Windows keys cannot open the menu.");
  }
  return std::nullopt;
}

void apply_menu_key(const grace::spaces::OwnSpace& own);

}  // namespace

// hotkeys.menu as the player set it, applied (D208): a mod's hotkey on the new key loses it, kept so once the player
// moved it; at the start it is only applied.
void publish_menu_key(const grace::spaces::OwnSpace& own) noexcept {
  try {
    apply_menu_key(own);
  } catch (...) {
    log_line("the menu's key could not be applied; it stays as it was");
  }
}

namespace {

void apply_menu_key(const grace::spaces::OwnSpace& own) {
  const protocol::Json& value = own.store().held("hotkeys.menu");
  grace::input::Key key = grace::input::kNoKey;
  std::uint8_t modifiers = 0;
  if (!value.is_string() || !grace::input::key_from_text(value.get_ref<const std::string&>(), key, modifiers) ||
      modifiers != 0 || key == grace::input::kNoKey || grace::input::reserved_key(key)) {
    key = grace::input::kF5;  // a value the check never let through (an edited file): the default
  }
  if (key == input::menu_key() && g_menu_key_applied) {
    return;
  }
  input::set_menu_key(key);
  std::uint32_t lost[grace::input::kMaxHotkeys];
  const std::size_t count = input::hotkeys().menu_key_moved(key, lost, grace::input::kMaxHotkeys);
  for (std::size_t i = 0; i < count && g_menu_key_applied; ++i) {
    keep_binding(lost[i]);
  }
  wake::signal_owners(input::hotkeys().changed_owners());
  if (g_menu_key_applied || key != grace::input::kF5) {
    log_line("the menu's key is %s", grace::input::key_text(key, 0).c_str());
  }
  g_menu_key_applied = true;
}

}  // namespace

void publish_ui_scale(const grace::spaces::OwnSpace& own) noexcept {
  const protocol::Json& value = own.store().held("ui.scale");
  const protocol::Setting* setting = own.store().find("ui.scale");
  const double default_value = setting != nullptr && setting->default_.is_number() ? setting->default_.get<double>() : 1.0;
  // ui.scale, its default and Plain text together, one display event for a change of any of them (D180, D268).
  display::set_settings(static_cast<float>(value.is_number() ? value.get<double>() : default_value),
                        static_cast<float>(default_value), own.store().held("ui.menu.plain_text") == true);
}

namespace {

// G6 (D289): on a first run, until it is answered, whether this is a Steam Deck; on one, ui.scale 1.35, as if the player
// had chosen it in the menu (the same command, so the views, the mods' display event and the settings file follow),
// unless the player chose a Menu size first.
void check_deck(grace::spaces::OwnSpace& own) {
  if (g_deck_check.load(std::memory_order_acquire) != 1) {
    return;
  }
  if (own.saved_settings().contains("ui.scale")) {
    g_deck_check.store(2, std::memory_order_release);
    log_line("GraceUI's settings: a first run whose Menu size the player chose: no Steam Deck check");
    return;
  }
  steam::Deck deck = steam::on_steam_deck();
  if (deck == steam::Deck::not_yet) {
    if (steady_ms() - g_deck_since_ms.load(std::memory_order_relaxed) < kDeckWaitMs) {
      return;  // Steam not started yet, or busy: the next wake asks again
    }
    deck = steam::deck_variable() ? steam::Deck::variable : steam::Deck::no;
  }
  g_deck_check.store(2, std::memory_order_release);
  if (deck == steam::Deck::no) {
    log_line("GraceUI's settings: a first run, not on a Steam Deck: the Menu size is the default");
    return;
  }
  protocol::Cmd command;
  command.space = "graceui";
  command.name = "settings.set";
  command.args = protocol::Json::object({{"key", "ui.scale"}, {"value", 1.35}});
  const grace::pages::Outcome out = own.apply(command);
  log_line(out.ok ? "GraceUI's settings: a first run on a Steam Deck (%s), so the Menu size starts at 1.35 (G6)"
                  : "GraceUI's settings: a first run on a Steam Deck (%s), but the Menu size could not be set",
           deck == steam::Deck::steam ? "Steam says so" : "Steam's SteamDeck variable says so");
}

}  // namespace

namespace {

// The settings written if they changed since, or if the last write failed and its next try is due, `now` for any try.
void keep(bool now) noexcept {
  grace::spaces::OwnSpace* own = g_own.load(std::memory_order_acquire);
  const bool again = g_keep_again.load(std::memory_order_relaxed);
  if (own == nullptr || (again ? !now && steady_ms() < g_keep_next_ms
                               : own->revision() == g_kept_revision && session::quiet().ids_revision() == g_kept_quiet &&
                                     input::kept_bindings().revision() == g_kept_bindings &&
                                     capture::off_revision() == g_kept_pictures &&
                                     taps::allowed_revision() == g_kept_taps)) {
    return;
  }
  try {
    std::filesystem::path path;
    if (!settings_path(path)) {
      throw std::runtime_error("no folder");
    }
    const FileTurn turn;
    if (take_written(*own, path) == Read::unreadable) {  // nothing another process wrote is lost under this (D408)
      throw std::runtime_error("not read");              // unread it might be: later
    }
    g_kept_revision = own->revision();
    g_kept_quiet = session::quiet().ids_revision();
    g_kept_pictures = capture::off_revision();
    g_kept_taps = taps::allowed_revision();
    g_kept_bindings = input::kept_bindings().revision();
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    std::filesystem::path partial = path;
    partial += state::serve_only() ? L".dashboard.partial" : L".partial";  // each process its own
    protocol::Json file = own_file(*own);
    std::string text = file.dump(2) + '\n';
    {
      std::ofstream out(partial, std::ios::binary | std::ios::trunc);
      out << text;
      if (!out.flush()) {
        throw std::runtime_error("not written");
      }
    }
    if (!replace_file(partial, path)) {  // whole or not at all
      throw std::runtime_error("not replaced");
    }
    know_file(std::move(text), std::move(file));
    if (g_keep_tries >= kKeepSaidAt) {
      log_line("GraceUI's settings are kept again");
    }
    g_keep_tries = 0;
    g_keep_again.store(false, std::memory_order_relaxed);
  } catch (...) {
    // Asked again (D413): what was changed is still to be kept, though nothing more is changed.
    if (++g_keep_tries == kKeepSaidAt) {
      log_line("GraceUI's settings could not be kept (its user folder is not writable, or a program has the file open); "
               "they are tried again");
    }
    g_keep_next_ms = steady_ms() + (g_keep_tries <= kKeepTries ? 1000 : 30000);
    g_keep_again.store(true, std::memory_order_relaxed);
  }
}

}  // namespace

void keep_own_settings() noexcept { keep(false); }

grace::spaces::OwnSpace* own() noexcept {
  if (g_own.load(std::memory_order_acquire) == nullptr && !g_own_failed) {
    try {
      auto* own = new grace::spaces::OwnSpace();
      std::string why;
      const bool loaded = own->load(why);
      if (loaded && state::serve_only()) {
        own->without_game();
      }
      if (!loaded) {
        g_own_failed = true;
        log_line("GraceUI's own space does not load: %s", why.c_str());
        delete own;
        return nullptr;
      }
      restore_saved(*own);  // before any view or bake reads the store
      restore_devices();
      publish_ui_scale(*own);
      g_own.store(own, std::memory_order_release);
    } catch (...) {
      g_own_failed = true;
      log_line("GraceUI's own space does not load (an exception)");
    }
  }
  return g_own.load(std::memory_order_acquire);
}

grace::spaces::OwnSpace* loaded_own() noexcept { return g_own.load(std::memory_order_acquire); }

namespace {

// What browser_view answers, as the server has it now (D408).
void count_tabs() noexcept {
  std::uint32_t tabs = 0;
  std::int64_t left = 0;
  if (g_server != nullptr && g_running.load(std::memory_order_relaxed)) {
    const grace::serve::ServerStats stats = g_server->stats();
    tabs = static_cast<std::uint32_t>(stats.tabs);
    left = stats.tab_left_ms;
  } else if (g_tabs.load(std::memory_order_relaxed) != 0) {
    left = steady_ms();  // the server stopped, and every tab with it
  }
  if (left != 0) {
    g_tab_left_ms.store(left, std::memory_order_relaxed);
  }
  g_tabs.store(tabs, std::memory_order_release);
}

// stop_serving's work (D408), on GraceUI's thread: what waits is written, the views are told, the port is free.
void finish() noexcept {
  if (g_stopped.load(std::memory_order_relaxed)) {
    return;
  }
  keep(true);
  for (int i = 0; i < 2 && g_keep_again.load(std::memory_order_relaxed); ++i) {
    keep(true);  // the last chance: nothing is written after this
  }
  if (g_server != nullptr) {
    g_server->stop();
  }
  g_running.store(false, std::memory_order_release);
  g_port_held.store(false, std::memory_order_relaxed);
  g_port.store(0, std::memory_order_relaxed);
  count_tabs();
  state::host.store(HostState::stopped, std::memory_order_release);
  log_line("GraceUI has stopped: the browser view is closed, and nothing more is written");
  g_stopped.store(true, std::memory_order_release);
}

}  // namespace

bool stopped() noexcept { return g_stopped.load(std::memory_order_acquire); }

void tell_stopped() noexcept {
  if (const HANDLE event = g_stopped_event.load(std::memory_order_acquire); event != nullptr) {
    SetEvent(event);
  }
}

GraceUiStatus stop() noexcept {
  if (!state::serve_only() || GetCurrentThreadId() == g_thread.load(std::memory_order_acquire)) {
    return GRACEUI_REFUSED;
  }
  HANDLE event = g_stopped_event.load(std::memory_order_acquire);
  if (event == nullptr) {
    HANDLE made = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (made == nullptr) {
      return GRACEUI_FAULT;
    }
    if (g_stopped_event.compare_exchange_strong(event, made, std::memory_order_acq_rel)) {
      event = made;
    } else {
      CloseHandle(made);  // another mod's call made it first
    }
  }
  g_stop_asked.store(true, std::memory_order_release);  // after the event is there to be set
  hooks::wake();
  return WaitForSingleObject(event, kStopWaitMs) == WAIT_OBJECT_0 ? GRACEUI_OK : GRACEUI_FAULT;
}

void browser_view(GraceUiBrowserView& out) noexcept {
  out.port = g_running.load(std::memory_order_acquire) ? g_port.load(std::memory_order_relaxed) : 0;
  out.tabs = g_tabs.load(std::memory_order_acquire);
  out.serve_only = state::serve_only() ? 1 : 0;
  const std::int64_t left = g_tab_left_ms.load(std::memory_order_relaxed);
  const std::int64_t since = steady_ms() - left;
  out.idle_ms = out.tabs != 0 ? 0 : left == 0 ? GRACEUI_NO_TAB_YET : static_cast<std::uint64_t>(since > 0 ? since : 0);
}

void serve() noexcept {
  try {
    g_thread.store(GetCurrentThreadId(), std::memory_order_release);
    grace::spaces::OwnSpace* own_space = own();
    if (g_stop_asked.load(std::memory_order_acquire)) {
      finish();
      return;
    }
    if (own_space == nullptr) {
      return;
    }
    if (g_server == nullptr) {
      g_server = new grace::serve::Server();
      registry().attach(*g_server);
      own_space->attach(*g_server, version_text(),
                        grace::spaces::OwnSpace::Hooks{[] { disconnect_browsers(); }, &own_command, &check_setting},
                        [] { hooks::wake(); });
      g_server->set_devices(grace::spaces::device_keys(devices()));  // kept by the server across starts and stops
    }
    if (g_port_held.load(std::memory_order_relaxed) && port_setting(*own_space) != g_port_asked) {
      g_port_held.store(false, std::memory_order_relaxed);  // another port chosen: tried at once, its own wait (D405)
      g_port_said = false;
    }
    const auto due = [&] {
      return wanted(*own_space) && !g_server->running() && !g_start_failed.load(std::memory_order_relaxed) &&
             (!g_port_held.load(std::memory_order_relaxed) || steady_ms() >= g_port_next_ms);
    };
    // GraceUI's own module re-check, before the server starts, for that may be long after the first request (D405), and
    // every 60 s while it runs (§7.2 item 1): an anti-cheat loaded since closes it for the session, and so does a list
    // Windows will not give (D401).
    if (due() || (g_server->running() && steady_ms() >= g_next_recheck_ms)) {
      g_next_recheck_ms = steady_ms() + recheck_interval_ms();
      if (const anticheat::Clause clause = anticheat::module_check(); clause != anticheat::Clause::none) {
        close_for_anti_cheat(clause == anticheat::Clause::module
                                 ? "GraceUI's module re-check found an anti-cheat"
                                 : "GraceUI's module re-check could not rule out an anti-cheat");
      }
    }
    const bool want = wanted(*own_space);
    if (!want) {
      g_port_held.store(false, std::memory_order_relaxed);  // nothing is waited for; asked again, it starts afresh
      g_port_said = false;
    }
    if (due()) {
      start(*own_space);
      std::filesystem::path path;
      if (g_running.load(std::memory_order_relaxed) && settings_path(path)) {
        // The address is this process's now, so whatever held it has written its last (D408): taken, and written anew
        // below where it does not hold what this process has.
        const Read read = take_written(*own_space, path);
        if (read == Read::unreadable || (read == Read::ours && own_file(*own_space) != g_file->file)) {
          g_keep_again.store(true, std::memory_order_relaxed);
          g_keep_next_ms = 0;
        } else if (read == Read::ours) {
          g_kept_revision = own_space->revision();
          g_kept_quiet = session::quiet().ids_revision();
          g_kept_pictures = capture::off_revision();
          g_kept_taps = taps::allowed_revision();
          g_kept_bindings = input::kept_bindings().revision();
        }
      }
    } else if (!want && g_server->running()) {
      g_server->stop();
      g_running.store(false, std::memory_order_release);
      g_port.store(0, std::memory_order_relaxed);
      log_line("the browser view is stopped: no socket is open");
    }
    // Other devices (G9): dashboard.lan to the server, which listens on the home network while it runs; and the devices
    // it paired since the last wake, kept.
    const bool lan = lan_on(*own_space);
    if (lan != (g_lan_applied == 1)) {
      g_server->set_network(lan);
      log_line("other devices at home: %s", lan ? "on" : "off");
    }
    g_lan_applied = lan ? 1 : 0;
    take_paired_devices();
    count_tabs();
    refresh_topics(*own_space);  // the Mods page: a mod came or went, or a quiet one posted (D181)
    refresh_log(*own_space);     // the Log page's new lines (D328)
    own_space->serve();
    registry().expire(std::chrono::steady_clock::now());
    if (!state::serve_only()) {
      check_deck(*own_space);  // a first run on a Steam Deck: its Menu size (G6, D289)
    }
    // A change from a browser while the menu is closed: the mods hear of it, and the next session keeps it (D179).
    publish_ui_scale(*own_space);
    publish_menu_key(*own_space);  // hotkeys.menu, live since D208
    keep_own_settings();
  } catch (...) {
    log_line("the spaces' service failed (an exception): the browser view may lag until the next wake");
  }
}

bool wants_timer() noexcept {
  // While the server runs (its commands' deadlines, D169), while its port is held (the next try, D403), and while the
  // in-game map's tiles wait (theirs, D302).
  // A write of the settings that failed is asked again each second at first (D413).
  return g_running.load(std::memory_order_acquire) || g_port_held.load(std::memory_order_relaxed) ||
         (g_keep_again.load(std::memory_order_relaxed) && g_keep_tries <= kKeepTries) ||
         registry().game_tiles_waiting() > 0;
}

void close_for_anti_cheat(const char* source) noexcept {
  if (!g_closed.exchange(true, std::memory_order_acq_rel)) {
    log_line("%s: the browser view is closed for the rest of the session", source);
    hooks::wake();  // GraceUI's thread stops the server at once
  }
}

void disconnect_browsers() noexcept {
  if (g_server != nullptr && g_running.load(std::memory_order_acquire)) {
    g_server->renew_session();
  }
}

PairingStart start_pairing() noexcept {
  PairingStart out;
  try {
    grace::spaces::OwnSpace* own = g_own.load(std::memory_order_acquire);
    if (own == nullptr || !lan_on(*own)) {
      out.words = "Turn on Other devices on your home network first.";
      return out;
    }
    if (g_server == nullptr || !g_running.load(std::memory_order_acquire)) {
      out.words = "The browser view is not served now: its address above says why.";
      return out;
    }
    const std::vector<std::string> addresses = g_server->network_addresses();
    if (addresses.empty()) {
      out.words = "This PC has no home network address to listen on: is it connected to your router?";
      return out;
    }
    if (devices().size() >= grace::serve::kMaxDevices) {
      out.words = "Sixteen devices are paired already: forget one first.";
      return out;
    }
    const std::string code = g_server->start_pairing();
    if (code.size() != grace::serve::kCodeDigits) {
      out.words = "No code could be made just now: try again.";
      return out;
    }
    Pairing& p = pairing();
    p = Pairing{};
    p.active = true;
    p.code = code;
    p.expires = std::chrono::steady_clock::now() + grace::serve::kCodeLife;
    const std::string port = std::to_string(g_port.load(std::memory_order_relaxed));
    for (const std::string& address : addresses) {
      p.addresses.push_back("http://" + address + ":" + port + "/");
    }
    log_line("Pair a device: a code is shown in game");  // never the code, nor the address (PV3, PV5)
#if defined(GRACEUI_TEST_EXPORTS)
    test_code(code);
#endif
    out.ok = true;
  } catch (...) {
    out.words = "Not possible right now.";
  }
  return out;
}

void cancel_pairing() noexcept {
  if (g_pairing == nullptr || !g_pairing->active) {
    return;
  }
  if (!g_pairing->paired && g_server != nullptr) {
    g_server->cancel_pairing();  // the code is void at once (D113)
  }
#if defined(GRACEUI_TEST_EXPORTS)
  test_code({});
#endif
  try {
    *g_pairing = Pairing{};
  } catch (...) {
    g_pairing->active = false;
  }
}

PairingView pairing_view() noexcept {
  PairingView view;
  try {
    if (g_pairing == nullptr || !g_pairing->active) {
      return view;
    }
    Pairing& p = *g_pairing;
    if (!p.paired && !p.ended) {
      const grace::spaces::OwnSpace* own = g_own.load(std::memory_order_acquire);
      const bool running = g_server != nullptr && g_running.load(std::memory_order_acquire);
      if (own == nullptr || !lan_on(*own)) {
        p.ended = true;
        p.why = "Other devices was switched off, so the code is void.";
      } else if (!running) {
        p.ended = true;
        p.why = "The browser view stopped, so the code is void.";
      } else if (g_server->pairing_code() != p.code) {
        take_paired_devices();  // used: by a device that just paired, or worn out
        if (!p.paired) {
          p.ended = true;
          p.why = "The code ran out, or was entered wrongly five times.";
        }
      }
      if (p.ended && g_server != nullptr) {
        g_server->cancel_pairing();
      }
#if defined(GRACEUI_TEST_EXPORTS)
      if (p.ended || p.paired) {
        test_code({});
      }
#endif
    }
    if (p.paired) {
      view.state = PairingView::State::paired;
      view.paired_name = p.paired_name;
    } else if (p.ended) {
      view.state = PairingView::State::ended;
      view.why = p.why;
    } else {
      view.state = PairingView::State::showing;
      view.code = p.code;
      const auto left = std::chrono::ceil<std::chrono::seconds>(p.expires - std::chrono::steady_clock::now()).count();
      view.seconds = static_cast<std::uint32_t>(std::max<long long>(0, left));
      view.addresses = p.addresses;
    }
  } catch (...) {
    view = PairingView{};
  }
  return view;
}

#if defined(GRACEUI_TEST_EXPORTS)
void test_view(TestView& out) noexcept {
  out.running = g_running.load(std::memory_order_acquire) ? 1 : 0;
  out.port = g_port.load(std::memory_order_relaxed);
  out.spaces = static_cast<std::uint32_t>(registry().count());
  out.pending = static_cast<std::uint32_t>(registry().pending());
  out.failed = g_start_failed.load(std::memory_order_relaxed) ? 1 : 0;
}

void test_set_recheck_ms(std::uint32_t ms) noexcept { g_test_recheck_ms.store(ms, std::memory_order_relaxed); }

void test_ask_deck_again() noexcept {
  if (g_first_run.load(std::memory_order_relaxed)) {
    g_deck_since_ms.store(steady_ms(), std::memory_order_relaxed);
    g_deck_check.store(1, std::memory_order_release);
    hooks::wake();
  }
}

std::uint32_t test_pairing_code(char* out, std::uint32_t capacity) noexcept {
  if (out == nullptr || capacity == 0) {
    return 0;
  }
  g_test_pairing_lock.lock();
  const std::array<char, 8> code = g_test_code;
  g_test_pairing_lock.unlock();
  const std::size_t length = std::strlen(code.data());
  if (length == 0 || length + 1 > capacity) {
    return 0;
  }
  std::memcpy(out, code.data(), length + 1);
  return static_cast<std::uint32_t>(length);
}

void test_set_network_addresses(const std::uint8_t* addresses, std::uint32_t count) noexcept {
  g_test_pairing_lock.lock();
  g_test_address_count = addresses == nullptr ? 0 : std::min<std::uint32_t>(count, 4);
  for (std::uint32_t i = 0; i < g_test_address_count; ++i) {
    std::copy_n(addresses + 4 * i, 4, g_test_addresses[i].begin());
  }
  g_test_pairing_lock.unlock();
}

std::uint32_t test_topic(const char* topic, char* out, std::uint32_t capacity) noexcept {
  // Read on the caller's thread while GraceUI's thread may be writing: a test reads it only once GraceUI is idle.
  if (topic == nullptr || out == nullptr || capacity == 0) {
    return 0;
  }
  try {
    std::string text;
    g_test_topics_lock.lock();
    const auto found = test_topics().find(std::string_view(topic));
    const bool known = found != test_topics().end();
    if (known) {
      text = found->second;
    }
    g_test_topics_lock.unlock();
    if (!known || text.size() + 1 > capacity) {
      return 0;
    }
    std::memcpy(out, text.c_str(), text.size() + 1);
    return static_cast<std::uint32_t>(text.size());
  } catch (...) {
    return 0;
  }
}
#endif

}  // namespace grace::host::spaces
