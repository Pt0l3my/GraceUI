// abi.cpp: grace-host's entry points for graceui.dll's exports (D110): the host's start (D71, D72, D133), the guard
// against a second copy and the naming of one (invariant 18, D135), and, in a test build, what the test exports read
// and set.
//
// SAFETY: the raw pointers from callers here are the test exports' output buffers, each written within the capacity
// the caller gives. The casts give GetModuleHandleExW an address to find a module by (a function of this module, or a
// module's own base address, which is its handle), and turn GetProcAddress's answer into the export's own type; each
// module is held by a reference of ours while its export is looked up and called, so it cannot be unloaded meanwhile.
#include "grace/host/host.h"

#include <windows.h>

#ifndef PSAPI_VERSION
#define PSAPI_VERSION 2  // EnumProcessModules as kernel32's K32EnumProcessModules: no psapi.dll
#endif
#include <psapi.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstddef>
#include <cstring>
#include <cwchar>
#include <iterator>
#include <string_view>
#include <vector>

#include "anticheat.h"
#include "desktop.h"
#include "display.h"
#include "steam.h"
#include "counters.h"
#include "draw.h"
#include "draw_alloc.h"
#include "draw_atlas.h"
#include "grace/abi/spin.h"
#include "grace/abi/text.h"
#include "hooks.h"
#include "hooks_input.h"
#include "input.h"
#include "lists.h"
#include "log.h"
#include "menu.h"
#include "session.h"
#include "spaces.h"
#include "standing.h"
#include "state.h"

namespace grace::host {
namespace {

// The first request's guard: 0 never asked, 1 the first request is running, 2 it is done.
constinit std::atomic<int> g_asked{0};
constinit std::atomic<Copy> g_copy{Copy::none};

// How long a request made while the first is still running waits for it (EST, L9): a caller that holds the loader lock
// (a mod asking from its DllMain, which D70 forbids) would otherwise spin for ever while the first request waits for
// that lock in GetModuleHandleExW, and the game would hang at start. Past it the request answers null, as a request
// that cannot be served does; the mod may ask again.
constexpr ULONGLONG kFirstRequestWaitMs = 2000;
constinit std::atomic<bool> g_wait_logged{false};

#if defined(GRACEUI_TEST_EXPORTS)
constinit std::atomic<std::uint32_t> g_test_first_delay{0};  // the first request takes this much longer (L9's check)
#endif

// Pins graceui.dll: from now on FreeLibrary never unloads it (D107, §2.9), so the init thread and the detours always
// have their code.
bool pin_this_module() noexcept {
  HMODULE module = nullptr;
  // SAFETY: the address of a function in this module, read by GetModuleHandleExW only to find the module.
  return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                            reinterpret_cast<LPCWSTR>(&pin_this_module), &module) != FALSE;
}

HMODULE this_module() noexcept {
  HMODULE module = nullptr;
  // SAFETY: as above; no reference is taken.
  GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                     reinterpret_cast<LPCWSTR>(&this_module), &module);
  return module;
}

Copy first_request() noexcept {
#if defined(GRACEUI_TEST_EXPORTS)
  if (const std::uint32_t delay = g_test_first_delay.load(std::memory_order_relaxed); delay != 0) {
    Sleep(delay);
  }
#endif
  // D72: one per process, named after it. A copy that finds the mutex already made idles from its first call.
  wchar_t name[64];
  std::swprintf(name, sizeof name / sizeof name[0], L"Local\\GraceUI.Host.%lu",
                static_cast<unsigned long>(GetCurrentProcessId()));
  const HANDLE mutex = CreateMutexW(nullptr, FALSE, name);
  const DWORD error = GetLastError();
  if (mutex == nullptr) {
    state::host.store(HostState::failed, std::memory_order_release);
    log_line("the single-instance mutex could not be made (error %lu): this copy serves no table",
             static_cast<unsigned long>(error));
    return Copy::none;
  }
  if (error == ERROR_ALREADY_EXISTS) {
    CloseHandle(mutex);
    state::host.store(HostState::idle_copy, std::memory_order_release);
    log_line("another copy of GraceUI is active in this process: this copy stays idle (D72)");
    return Copy::idle;
  }
  // The mutex's handle stays open for the life of the process: it is never closed.
  log_line("GraceUI %u.%u.%u starting (ABI 1.%u, a preview)", GRACEUI_BUILD_MAJOR, GRACEUI_BUILD_MINOR,
           GRACEUI_BUILD_PATCH, GRACEUI_ABI1_MINOR);
#if defined(GRACEUI_TEST_EXPORTS)
  draw_alloc::begin_guard();  // D235: its period read, and the handler that ends a run on a breach added
#endif
  // The panels, the textures and faces, and the providers' claims, made here before any table is returned, so that the
  // present thread never makes them (invariant 10).
  try {
    session::allocate();
  } catch (...) {
    state::host.store(HostState::failed, std::memory_order_release);
    log_line("GraceUI's stores could not be made: the host stays idle");
    return Copy::active;
  }
  // D88, D133: the anti-cheat check, before any table is returned and before anything is hooked.
  if (const anticheat::Clause clause = anticheat::check(); clause != anticheat::Clause::none) {
    session::enter_notice_only(clause);
  }
  if (!pin_this_module()) {
    state::host.store(HostState::failed, std::memory_order_release);
    log_line("graceui.dll could not pin itself: the host stays idle");
    return Copy::active;  // its table is served: connect answers inactive (the host failed)
  }
  state::host.store(HostState::started, std::memory_order_release);
  if (!hooks::prepare_wake()) {
    log_line("GraceUI's own thread's wake-up could not be made: it looks for work every 50 ms instead");
  }
  const HANDLE thread = CreateThread(nullptr, 0, &hooks::init_thread_main, nullptr, 0, nullptr);
  if (thread == nullptr) {
    state::host.store(HostState::failed, std::memory_order_release);
    log_line("the init thread could not start: the host stays idle");
    return Copy::active;
  }
  state::init_threads_started.fetch_add(1, std::memory_order_relaxed);
  CloseHandle(thread);
  log_line("GraceUI %u.%u.%u started", GRACEUI_BUILD_MAJOR, GRACEUI_BUILD_MINOR, GRACEUI_BUILD_PATCH);
  return Copy::active;
}

// ---- Other copies in the process (D72, D135).

// The loaded modules other than this one that export GraceUI_RequestApi: each with a reference of ours, which the
// caller gives back with FreeLibrary.
std::vector<HMODULE> other_copies() {
  std::vector<HMODULE> modules(512);
  DWORD needed = 0;
  const HANDLE process = GetCurrentProcess();
  for (;;) {
    const DWORD bytes = static_cast<DWORD>(modules.size() * sizeof(HMODULE));
    if (!EnumProcessModules(process, modules.data(), bytes, &needed)) {
      return {};
    }
    if (needed <= bytes) {
      modules.resize(needed / sizeof(HMODULE));
      break;
    }
    modules.resize(needed / sizeof(HMODULE) + 64);
  }
  const HMODULE self = this_module();
  std::vector<HMODULE> copies;
  for (const HMODULE module : modules) {
    HMODULE held = nullptr;
    // SAFETY: a module's handle is its base address, an address inside it; the reference keeps it loaded until the
    // caller's FreeLibrary. A module unloaded since the list was made is not found, and is skipped.
    if (module == self || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                                              reinterpret_cast<LPCWSTR>(module), &held)) {
      continue;
    }
    if (held != self && GetProcAddress(held, "GraceUI_RequestApi") != nullptr) {
      copies.push_back(held);
    } else {
      FreeLibrary(held);
    }
  }
  return copies;
}

// A copy's name relative to the game's folder (the folder of the process's executable), in UTF-8; outside it, its file
// name and the words "outside the game's folder". Never a whole path (PV5).
bool relative_name(HMODULE module, char* out, int capacity) {
  constexpr DWORD kUnits = 32768;
  std::vector<wchar_t> path(kUnits);
  std::vector<wchar_t> program(kUnits);
  const DWORD path_length = GetModuleFileNameW(module, path.data(), kUnits);
  const DWORD program_length = GetModuleFileNameW(nullptr, program.data(), kUnits);
  if (path_length == 0 || path_length >= kUnits || program_length == 0 || program_length >= kUnits) {
    return false;
  }
  int folder = static_cast<int>(program_length);
  while (folder > 0 && program[folder - 1] != L'\\' && program[folder - 1] != L'/') {
    --folder;
  }
  const wchar_t* name = path.data();
  int name_length = static_cast<int>(path_length);
  const char* outside = "";
  if (folder > 0 && name_length > folder &&
      CompareStringOrdinal(path.data(), folder, program.data(), folder, TRUE) == CSTR_EQUAL) {
    name += folder;
    name_length -= folder;
  } else {
    int start = name_length;
    while (start > 0 && path[start - 1] != L'\\' && path[start - 1] != L'/') {
      --start;
    }
    name += start;
    name_length -= start;
    outside = " (outside the game's folder)";
  }
  // In UTF-8, whole if it fits; otherwise its end, from a character's start, after "..." (L12): a copy deep in a mod
  // manager's folders is named all the same, by the part that tells most, its folder and file.
  const int needed = WideCharToMultiByte(CP_UTF8, 0, name, name_length, nullptr, 0, nullptr, nullptr);
  if (needed <= 0 || capacity <= 64 + 4) {
    return false;
  }
  std::vector<char> utf8(static_cast<std::size_t>(needed));
  if (WideCharToMultiByte(CP_UTF8, 0, name, name_length, utf8.data(), needed, nullptr, nullptr) != needed) {
    return false;
  }
  const std::size_t room = static_cast<std::size_t>(capacity) - 64 - 4;  // the words after it, and "..." before it
  const std::string_view whole(utf8.data(), utf8.size());
  const std::size_t start = grace::abi::utf8_tail_start(whole, room);
  std::snprintf(out, static_cast<std::size_t>(capacity), "%s%.*s%s", start != 0 ? "..." : "",
                static_cast<int>(whole.size() - start), whole.data() + start, outside);
  return true;
}

// Whether a copy's relative name is GraceUI's own, GraceUI\graceui.dll in the game's folder (D72, D83), in any case.
bool own_copy(std::string_view relative) noexcept {
  constexpr std::string_view kOwn = "graceui\\graceui.dll";
  if (relative.size() != kOwn.size()) {
    return false;
  }
  for (std::size_t i = 0; i < kOwn.size(); ++i) {
    char c = relative[i];
    c = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c == '/' ? '\\' : c;
    if (c != kOwn[i]) {
      return false;
    }
  }
  return true;
}

constexpr int kNamedCopies = 8;
constinit HMODULE g_named[kNamedCopies] = {};
constinit std::atomic<std::uint32_t> g_named_count{0};
constinit grace::abi::SpinLock g_naming;

// The active copy: names, once each, every other copy loaded in the process, in one notice and one log line.
void name_other_copies() noexcept {
  try {
    const grace::abi::SpinGuard guard(g_naming);
    for (const HMODULE copy : other_copies()) {
      std::uint32_t count = g_named_count.load(std::memory_order_relaxed);
      bool named = false;
      for (std::uint32_t i = 0; i < count; ++i) {
        named = named || g_named[i] == copy;
      }
      char name[400];
      if (!named && count < kNamedCopies && relative_name(copy, name, sizeof name)) {
        g_named[count] = copy;
        g_named_count.store(count + 1, std::memory_order_release);
        // GraceUI's own copy idles when another was asked first (D244): the notice then names the copy in use, which
        // is the one to remove, rather than calling GraceUI's own the stray one.
        char own[400];
        if (own_copy(name) && relative_name(this_module(), own, sizeof own) && !own_copy(own)) {
          log_line("GraceUI's own copy (%s) is loaded and idle; another copy, asked first, is in use: %s", name, own);
          session::own_notice(0, GRACEUI_TONE_WARNING,
                              "GraceUI's own copy is idle: another copy was started first and is in use, %s. Remove "
                              "that copy to use GraceUI's own.",
                              own);
        } else {
          log_line("a second copy of GraceUI is loaded, and idle: %s", name);
          session::own_notice(0, GRACEUI_TONE_WARNING,
                              "A second copy of GraceUI was loaded from another folder and is idle: %s", name);
        }
      }
      FreeLibrary(copy);
    }
  } catch (...) {
    log_line("looking for other copies of GraceUI failed (an exception)");
  }
}

// An idle copy, once its first request is done: it asks every other copy for ABI 1's table, so that the active one,
// which answers, hears of this copy and names it at once (a copy answers a request with null from its first, and its
// own first request is over before it asks, so no two copies wait on each other).
void tell_active_copy() noexcept {
  try {
    for (const HMODULE copy : other_copies()) {
      // SAFETY: the export of that name has graceui.h's type in every copy of GraceUI.
      const auto request = reinterpret_cast<GraceUiRequestApiFn>(
          reinterpret_cast<void (*)()>(GetProcAddress(copy, "GraceUI_RequestApi")));
      if (request != nullptr) {
        (void)request(GRACEUI_ABI_MAJOR);
      }
      FreeLibrary(copy);
    }
  } catch (...) {
    log_line("an idle copy could not tell the active one of itself (an exception)");
  }
}

}  // namespace

GraceUiStatus serve_only() noexcept {
  // This process's program by its file's name alone: whatever started it, the game's is never one that only serves.
  // Started by its short name, as ELDENR~1.EXE, it still says that name, so the file's own is asked for (D413); a program
  // whose name stays short is not served.
  wchar_t asked[1024];
  wchar_t path[1024];
  const DWORD named = GetModuleFileNameW(nullptr, asked, 1024);
  DWORD length = named != 0 && named < 1024 ? GetLongPathNameW(asked, path, 1024) : 0;
  const bool full = length != 0 && length < 1024;
  if (!full) {
    std::copy(asked, asked + std::min<DWORD>(named, 1023) + 1, path);
    length = named;
  }
  char16_t name[64];
  std::size_t count = 0;
  for (DWORD i = 0; i < length && length < 1024; ++i) {
    if (path[i] == L'\\' || path[i] == L'/') {
      count = 0;
    } else if (count < 64) {
      name[count++] = static_cast<char16_t>(path[i]);
    }
  }
  const bool shortened = !full && std::u16string_view(name, count).find(u'~') != std::u16string_view::npos;
  if (count == 0 || shortened || grace::abi::game_program(std::u16string_view(name, count))) {
    log_line("GraceUI_ServeOnly was refused: %s",
             count == 0 || shortened ? "this program could not be named" : "this is the game's own process");
    return GRACEUI_REFUSED;
  }
  if (!state::purpose.serve_only()) {
    log_line("GraceUI_ServeOnly came after the first request: too late");
    return GRACEUI_TOO_LATE;
  }
  return GRACEUI_OK;
}

Copy request_start() noexcept {
  int expected = 0;
  if (!g_asked.compare_exchange_strong(expected, 1, std::memory_order_acq_rel)) {
    // The first request may still be running on another thread: wait for it (a mod's thread; never DllMain, D70),
    // for a bounded time.
    const ULONGLONG since = GetTickCount64();
    while (g_asked.load(std::memory_order_acquire) != 2) {
      if (GetTickCount64() - since > kFirstRequestWaitMs) {
        if (!g_wait_logged.exchange(true, std::memory_order_relaxed)) {
          log_line("a request came while the first was still running and was answered null after 2 s (is a mod "
                   "asking from its DllMain?)");
        }
        return Copy::none;
      }
      SwitchToThread();
    }
    const Copy copy = g_copy.load(std::memory_order_acquire);
    if (copy == Copy::active) {
      name_other_copies();
    }
    return copy;
  }
  state::purpose.requested();
  const Copy copy = first_request();
  g_copy.store(copy, std::memory_order_release);
  g_asked.store(2, std::memory_order_release);
  if (copy == Copy::active) {
    name_other_copies();
  } else if (copy == Copy::idle) {
    tell_active_copy();
  }
  return copy;
}

#if defined(GRACEUI_TEST_EXPORTS)

void test_set_panel(bool on) noexcept { state::test_panel.store(on, std::memory_order_relaxed); }

void test_set_first_request_delay(std::uint32_t ms) noexcept {
  g_test_first_delay.store(ms, std::memory_order_relaxed);
}

void test_turn_off_render() noexcept { draw::test_turn_off(); }

void test_set_atlas_limit(std::uint32_t side) noexcept { atlas::test_set_limit(side); }

void test_fill_menu(GraceUiTestMenu& out) noexcept {
  menu::TestView view;
  menu::test_view(view);
  out.open = view.open;
  out.generation = view.generation;
  out.inputs = view.inputs;
  out.lists = view.lists;
  out.frames = view.frames;
  out.refusals = view.refusals;
  out.layout_us = view.layout_us;
  out.vertices = view.vertices;
  out.indices = view.indices;
  out.commands = view.commands;
  out.off = view.off;
  out.scale = view.scale;
  out.faces = view.faces;
  out.baked_scale = view.baked_scale;
  std::memcpy(out.page, view.page, sizeof out.page);
  std::memcpy(out.focused, view.focused, sizeof out.focused);
  out.focus_shown = view.focus_shown;
  if (out.size >= offsetof(GraceUiTestMenu, footer) + sizeof out.footer) {  // D242's fields, for a caller that knows them
    out.pad_mode = view.pad_mode;
    out.hints_shown = view.hints_shown;
    std::memcpy(out.footer, view.footer, sizeof out.footer);
  }
  if (out.size >= offsetof(GraceUiTestMenu, plain_baked) + sizeof out.plain_baked) {  // D267's
    out.plain_text = view.plain_text;
    out.plain_baked = view.plain_baked;
  }
  if (out.size >= offsetof(GraceUiTestMenu, alpha_milli) + sizeof out.alpha_milli) {  // D271's
    out.fade_in_frames = view.fade_in_frames;
    out.fade_out_frames = view.fade_out_frames;
    out.alpha_milli = view.alpha_milli;
  }
  if (out.size >= offsetof(GraceUiTestMenu, body_fade_frames) + sizeof out.body_fade_frames) {  // D272's
    out.body_fade_frames = view.body_fade_frames;
  }
  if (out.size >= offsetof(GraceUiTestMenu, sprites_drawn) + sizeof out.sprites_drawn) {  // D313's
    out.map_sprites = view.map_sprites;
    out.sprites_drawn = view.sprites_drawn;
  }
  if (out.size >= offsetof(GraceUiTestMenu, tints) + sizeof out.tints) {  // D325's
    out.reveal_fade_frames = view.reveal_fade_frames;
    out.tint_fade_frames = view.tint_fade_frames;
    out.tints = view.tints;
  }
  if (out.size >= offsetof(GraceUiTestMenu, picture_cells) + sizeof out.picture_cells) {  // D371's
    out.picture_faces = view.picture_faces;
    out.picture_cells = view.picture_cells;
  }
}

void test_fill_server(GraceUiTestServer& out) noexcept {
  spaces::TestView view{};
  spaces::test_view(view);
  out.running = view.running;
  out.port = view.port;
  out.spaces = view.spaces;
  out.pending = view.pending;
  out.failed = view.failed;
}

void test_fill_heap_guard(GraceUiTestHeapGuard& out) noexcept { draw_alloc::fill_heap_guard(out); }

std::uint32_t test_heap_guard_probe(std::uint32_t kind, std::uint32_t raise) noexcept {
  return draw_alloc::heap_guard_probe(kind, raise);
}

std::uint32_t test_heap_guard_held(std::uint64_t after, GraceUiTestHeapFound* out, std::uint32_t capacity) noexcept {
  return draw_alloc::heap_guard_held(after, out, capacity);
}

std::uint32_t test_copy_setting(const char* key, char* out, std::uint32_t capacity) noexcept {
  return menu::test_setting(key, out, capacity);
}

void test_set_recheck_ms(std::uint32_t ms) noexcept { spaces::test_set_recheck_ms(ms); }

std::uint32_t test_pairing_code(char* out, std::uint32_t capacity) noexcept {
  return spaces::test_pairing_code(out, capacity);
}

void test_set_network_addresses(const std::uint8_t* addresses, std::uint32_t count) noexcept {
  spaces::test_set_network_addresses(addresses, count);
}

std::uint32_t test_menu_shows(const char* text) noexcept { return menu::test_shows(text) ? 1 : 0; }
std::uint32_t test_menu_page(const char* space, const char* page) noexcept {
  return menu::test_page_present(space, page);
}

std::uint32_t test_init_step() noexcept { return state::init_step.load(std::memory_order_acquire); }

std::uint32_t test_frame_step() noexcept { return state::frame_step.load(std::memory_order_acquire); }

std::uint64_t test_log_count() noexcept { return log_count(); }

std::uint32_t test_menu_bounds(const char* name, float* out) noexcept {
  float values[8] = {};
  if (out == nullptr || !menu::test_bounds(name, values)) {
    return 0;
  }
  std::copy(std::begin(values), std::end(values), out);
  return 1;
}

void test_fill_desktop(GraceUiTestDesktop& out) noexcept {
  desk::TestView view;
  desk::test_view(view);
  out.open = view.open;
  out.focused = view.focused;
  out.layout = view.layout;
  out.focus = view.focus;
  out.front = view.front;
  std::copy(std::begin(view.area), std::end(view.area), std::begin(out.area));
  out.places = view.places;
}

std::uint32_t test_window(std::uint64_t panel, float* out) noexcept {
  float values[8] = {};
  if (out == nullptr || !desk::test_window(panel, values)) {
    return 0;
  }
  std::copy(std::begin(values), std::end(values), out);
  return 1;
}

void test_fill_standing(std::uint64_t panel, GraceUiTestStanding& out) noexcept {
  const auto index = static_cast<std::uint32_t>((panel & 0xFFu) - 1);
  standing::TestView view;
  if (standing::test_view(index, panel, view)) {
    out.stands = view.stands;
    out.visible = view.visible;
    out.alpha = view.alpha;
    out.angle = view.angle;
    out.drawn_at = view.drawn_at;
    out.letters = view.letters;
    std::copy(std::begin(view.corners), std::end(view.corners), std::begin(out.corners));
    out.width = view.width;
    out.height = view.height;
  }
  lists::TestView list;
  if (lists::test_view(index, panel, list)) {
    out.list = list.list;
    out.held = list.held;
    out.width = list.width;
    out.height = list.height;
    out.scroll = list.scroll;
    out.layouts = list.layouts;
    std::copy(std::begin(list.focused), std::end(list.focused), std::begin(out.focused));
    std::copy(std::begin(list.under), std::end(list.under), std::begin(out.under));
  }
}

std::uint32_t test_list_box(std::uint64_t panel, const char* id, float* out) noexcept {
  const auto index = static_cast<std::uint32_t>((panel & 0xFFu) - 1);
  float box[4] = {};
  if (out == nullptr || !lists::test_box(index, panel, id, box)) {
    return 0;
  }
  std::copy(std::begin(box), std::end(box), out);
  const float x = box[0] + box[2] / 2;
  const float y = box[1] + box[3] / 2;
  if (standing::stands(index, panel)) {
    return standing::to_display(index, panel, x, y, out[4], out[5]) ? 1 : 0;
  }
  grace::abi::PanelView view;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  input::buffer_size(width, height);
  if (!session::panels().view(index, view) || view.id != panel) {
    return 0;
  }
  const grace::abi::Rect rect = grace::abi::place(view.desc, static_cast<float>(width), static_cast<float>(height));
  out[4] = rect.x0 + x;
  out[5] = rect.y0 + y;
  return 1;
}

std::uint32_t test_copy_topic(const char* topic, char* out, std::uint32_t capacity) noexcept {
  return spaces::test_topic(topic, out, capacity);
}

std::uint64_t test_panel_published(std::uint64_t panel) noexcept {
  grace::abi::Panels& panels = session::panels();
  for (std::uint32_t i = 0; i < grace::abi::kMaxPanels; ++i) {
    grace::abi::PanelView view;
    if (panels.view(i, view) && view.id == panel) {
      return panels.lists(i).published();
    }
  }
  return 0;
}

void test_fill_state(GraceUiTestState& out) noexcept {
  out.host = static_cast<std::uint32_t>(state::host.load(std::memory_order_acquire));
  out.init_threads_started = state::init_threads_started.load(std::memory_order_relaxed);
  out.hook_install_runs = state::hook_install_runs.load(std::memory_order_relaxed);
  out.hooks_installed = state::hooks_installed.load(std::memory_order_relaxed);
  out.bound = state::bound.load(std::memory_order_relaxed) ? 1u : 0u;
  out.binds = state::binds.load(std::memory_order_relaxed);
  out.queue_method = static_cast<std::uint32_t>(state::queue_method.load(std::memory_order_relaxed));
  out.direct_queues_seen = state::direct_queues_seen.load(std::memory_order_relaxed);
  out.renderer_ready = state::renderer_ready.load(std::memory_order_relaxed) ? 1u : 0u;
  out.atlas_ready = state::atlas_ready.load(std::memory_order_relaxed) ? 1u : 0u;
  out.atlas_width = state::atlas_width.load(std::memory_order_relaxed);
  out.atlas_height = state::atlas_height.load(std::memory_order_relaxed);
  out.render_off = state::render_off.load(std::memory_order_relaxed) ? 1u : 0u;
  out.resizes = state::resizes.load(std::memory_order_relaxed);
  out.passed_through = state::passed_through.load(std::memory_order_relaxed);
  out.presents = state::presents.load(std::memory_order_relaxed);
  out.frames_drawn = state::frames_drawn.load(std::memory_order_relaxed);
  out.frames_skipped_busy = state::frames_skipped_busy.load(std::memory_order_relaxed);
  out.allocations = counters::allocations.load(std::memory_order_relaxed);
  out.frees = counters::frees.load(std::memory_order_relaxed);
  out.notice_only = session::notice_only() ? 1u : 0u;
  out.anti_cheat = static_cast<std::uint32_t>(session::anti_cheat());
  out.consumers = session::consumers().count();
  out.notices = session::notices().live(input::now_ms());
  out.copies_named = g_named_count.load(std::memory_order_acquire);
  out.panels = session::panels().count();
  out.panels_shown = session::panels().visible();
  out.lists_submitted = state::lists_submitted.load(std::memory_order_relaxed);
  out.lists_refused = state::lists_refused.load(std::memory_order_relaxed);
  out.panel_frames = state::panel_frames.load(std::memory_order_relaxed);
  out.textures = session::registry().textures();
  out.textures_ready = session::registry().textures_ready();
  out.texture_uploads = state::texture_uploads.load(std::memory_order_relaxed);
  out.textures_uploaded = state::textures_uploaded.load(std::memory_order_relaxed);
  out.map_uploads = state::map_uploads.load(std::memory_order_relaxed);
  out.maps_drawn = draw::maps_drawn();
  const draw::HdrState hdr = draw::hdr_state();
  out.hdr_path = static_cast<std::uint32_t>(hdr.path);
  out.display_space = static_cast<std::uint32_t>(hdr.display);
  out.paper_white_nits = static_cast<std::uint32_t>(std::lround(hdr.paper_white));
  out.hdr_composites = state::hdr_composites.load(std::memory_order_relaxed);
  out.buffer_format = draw::buffer_format_now();
  const display::Snapshot shown = display::read();  // the back buffer's size, for U4's budget (D338)
  out.buffer_width = shown.width;
  out.buffer_height = shown.height;
  // Asked of Steam until it answers, then kept (it never waits: "not yet" while a mod's call is in Steam).
  static constinit std::atomic<std::uint32_t> deck_answer{GRACEUI_TEST_DECK_UNKNOWN};
  if (deck_answer.load(std::memory_order_relaxed) == static_cast<std::uint32_t>(GRACEUI_TEST_DECK_UNKNOWN)) {
    const steam::Deck deck = steam::on_steam_deck();
    deck_answer.store(static_cast<std::uint32_t>(deck == steam::Deck::not_yet ? GRACEUI_TEST_DECK_UNKNOWN
                                                 : deck == steam::Deck::no    ? GRACEUI_TEST_DECK_NO
                                                                              : GRACEUI_TEST_DECK_YES),
                      std::memory_order_relaxed);
  }
  out.steam_deck = deck_answer.load(std::memory_order_relaxed);
  out.menu_openings = counters::menu_openings.load(std::memory_order_relaxed);  // D342
  out.menu_opening_max_us = (counters::menu_opening_max_ns.load(std::memory_order_relaxed) + 500u) / 1000u;
  out.picture_uploads = state::picture_uploads.load(std::memory_order_relaxed);
  out.pictures_drawn = draw::map_drawable(draw::kPictureSlot) != 0 ? 1u : 0u;
  out.panel_picture_uploads = state::panel_picture_uploads.load(std::memory_order_relaxed);
  out.sheet_uploads = state::sheet_uploads.load(std::memory_order_relaxed);
  for (std::uint32_t slot = draw::kSheetSlot; slot < draw::kTextureSlots; ++slot) {
    out.sheets_drawn += draw::map_drawable(slot) != 0 ? 1u : 0u;
  }
  for (std::uint32_t slot = draw::kPanelSlot; slot < draw::kSheetSlot; ++slot) {
    out.panel_pictures_drawn += draw::map_drawable(slot) != 0 ? 1u : 0u;
  }
  out.faces = session::registry().faces();
  out.faces_baked = atlas::faces_baked();
  out.atlas_generation = atlas::generation();
  out.notice_face_grace = atlas::notice_face_is_grace() ? 1u : 0u;
  out.world_flags = session::world().combined();
  out.providers = session::world().providers();
  out.present_prologue = hooks::present_prologue();
  out.present_calls = state::present_calls.load(std::memory_order_relaxed);
  out.present_drawn = state::present_drawn.load(std::memory_order_relaxed);
  out.present_refused = state::present_refused.load(std::memory_order_relaxed);
  out.present_hooks = session::present().count();
  out.present_suspended = state::present_suspended.load(std::memory_order_relaxed);
}

void test_reset_counters() noexcept {
  counters::allocations.store(0, std::memory_order_relaxed);
  counters::frees.store(0, std::memory_order_relaxed);
  counters::cost_count.store(0, std::memory_order_release);
  counters::menu_cost_count.store(0, std::memory_order_release);
  counters::panel_cost_count.store(0, std::memory_order_release);
  counters::menu_openings.store(0, std::memory_order_relaxed);
  counters::menu_opening_max_ns.store(0, std::memory_order_relaxed);
  counters::reset_asked.fetch_add(1, std::memory_order_release);  // the present thread clears them again (D352)
  for (std::atomic<std::uint64_t>& count : counters::input_cost_count) {
    count.store(0, std::memory_order_release);
  }
  counters::char_count.store(0, std::memory_order_release);
}

namespace {

// The newest of a ring of frame costs, oldest first: as many as the caller has room for.
std::uint32_t copy_costs(const std::atomic<std::uint64_t>& counted, const std::atomic<std::uint32_t>* total,
                         const std::atomic<std::uint32_t>* submit, GraceUiTestFrameCost* out,
                         std::uint32_t capacity) noexcept {
  const std::uint64_t count = counted.load(std::memory_order_acquire);
  const std::uint64_t kept = count < counters::kCostSamples ? count : counters::kCostSamples;
  const std::uint64_t wanted = kept < capacity ? kept : capacity;
  for (std::uint64_t i = 0; i < wanted; ++i) {
    const std::uint64_t slot = (count - wanted + i) % counters::kCostSamples;
    // SAFETY: i < wanted <= capacity, the caller's count of elements at `out`; slot < kCostSamples, each ring's size.
    out[i].total_ns = total[slot].load(std::memory_order_relaxed);
    out[i].submit_ns = submit[slot].load(std::memory_order_relaxed);
  }
  return static_cast<std::uint32_t>(wanted);
}

}  // namespace

std::uint32_t test_copy_frame_costs(GraceUiTestFrameCost* out, std::uint32_t capacity) noexcept {
  return copy_costs(counters::cost_count, counters::costs_total_ns, counters::costs_submit_ns, out, capacity);
}

// Of the frames test_copy_frame_costs gives, in its order, the part spent resetting and recording the command list.
std::uint32_t test_copy_record_costs(std::uint32_t* out, std::uint32_t capacity) noexcept {
  const std::uint64_t count = counters::cost_count.load(std::memory_order_acquire);
  const std::uint64_t kept = count < counters::kCostSamples ? count : counters::kCostSamples;
  const std::uint64_t wanted = kept < capacity ? kept : capacity;
  for (std::uint64_t i = 0; i < wanted; ++i) {
    // SAFETY: i < wanted <= capacity, the caller's count of numbers at `out`; the ring is kCostSamples long.
    out[i] = counters::costs_record_ns[(count - wanted + i) % counters::kCostSamples].load(std::memory_order_relaxed);
  }
  return static_cast<std::uint32_t>(wanted);
}

std::uint32_t test_copy_menu_frame_costs(GraceUiTestFrameCost* out, std::uint32_t capacity) noexcept {
  return copy_costs(counters::menu_cost_count, counters::menu_costs_total_ns, counters::menu_costs_submit_ns, out,
                    capacity);
}

std::uint32_t test_copy_panel_frame_costs(GraceUiTestFrameCost* out, std::uint32_t capacity) noexcept {
  return copy_costs(counters::panel_cost_count, counters::panel_costs_total_ns, counters::panel_costs_submit_ns, out,
                    capacity);
}

namespace {

std::uint32_t copy_out(const LogText& line, char* out, std::uint32_t capacity) noexcept {
  std::uint32_t length = 0;
  while (length + 1 < capacity && length < line.size() && line[length] != '\0') {
    // SAFETY: length + 1 < capacity, the caller's size of `out`, which leaves room for the terminating NUL.
    out[length] = line[length];
    ++length;
  }
  out[length] = '\0';
  return length;
}

}  // namespace

std::uint32_t test_copy_log_line(std::uint32_t index, char* out, std::uint32_t capacity) noexcept {
  LogText line{};
  return capacity != 0 && log_copy_line(index, line) ? copy_out(line, out, capacity) : 0;
}

std::uint32_t test_copy_log_number(std::uint64_t number, char* out, std::uint32_t capacity) noexcept {
  LogText line{};
  return capacity != 0 && log_copy_number(number, line) ? copy_out(line, out, capacity) : 0;
}

namespace {

std::uint32_t copy_text(const char* text, char* out, std::uint32_t capacity, std::uint32_t length) noexcept {
  std::uint32_t i = 0;
  for (; text != nullptr && i + 1 < capacity && text[i] != '\0'; ++i) {
    // SAFETY: i + 1 < capacity, the caller's size of `out`, which leaves room for the terminating NUL.
    out[length + i] = text[i];
  }
  return i;
}

// Copies at most `length` bytes of `text`, stopping at a NUL, into `out`, NUL-terminated.
template <std::size_t N>
void copy_into(char (&out)[N], const char* text, std::size_t length) noexcept {
  std::size_t i = 0;
  for (; i + 1 < N && i < length && text[i] != '\0'; ++i) {
    out[i] = text[i];
  }
  out[i] = '\0';
}

}  // namespace

std::uint32_t test_copy_hook_name(std::uint32_t index, char* out, std::uint32_t capacity) noexcept {
  const char* name = nullptr;
  const char* module = nullptr;
  if (capacity == 0 || !hooks::installed_hook(index, name, module)) {
    return 0;
  }
  std::uint32_t length = copy_text(name, out, capacity, 0);
  if (module != nullptr) {
    length += copy_text(" in ", out, capacity - length, length);
    length += copy_text(module, out, capacity - length, length);
  }
  // SAFETY: copy_text left room for the NUL within `capacity`.
  out[length] = '\0';
  return length;
}

bool test_fill_hook_lead(std::uint32_t index, GraceUiTestHookLead& out) noexcept {
  bool here = false;
  std::uint32_t jumps = 0;
  std::uintptr_t base = 0;
  char module[GRACEUI_TEST_MODULE_NAME_MAX + 1] = {};
  if (!hooks::hook_lead(index, here, jumps, base, module, sizeof module)) {
    return false;
  }
  out.leads_here = here ? 1 : 0;
  out.jumps = jumps;
  out.reserved = 0;
  out.module_base = base;
  std::memcpy(out.module, module, sizeof module);
  return true;
}

void test_request_input(std::uint32_t owner, std::uint32_t kind, std::uint32_t wants, GraceUiTestAnswer& out) noexcept {
  const grace::input::Request answer = input::request(static_cast<std::uint16_t>(owner),
                                                      static_cast<grace::input::Kind>(kind <= 3 ? kind : 0),
                                                      static_cast<std::uint8_t>(wants & grace::input::want_all));
  out.answer = static_cast<std::uint32_t>(answer.answer);
  out.why = static_cast<std::uint32_t>(answer.why);
  out.owner = answer.holder.owner;
  out.kind = static_cast<std::uint32_t>(answer.holder.kind);
  out.generation = answer.holder.generation;
}

bool test_release_input(std::uint32_t owner) noexcept { return input::release(static_cast<std::uint16_t>(owner)); }

void test_set_world(std::uint32_t flags) noexcept {
  static_assert(GRACEUI_TEST_WORLD_DANGER == GRACEUI_WORLD_DANGER && GRACEUI_TEST_WORLD_LOADING == GRACEUI_WORLD_LOADING &&
                GRACEUI_TEST_WORLD_GAME_MENU == GRACEUI_WORLD_GAME_MENU);
  input::test_set_world(flags);
}

void test_set_caret(std::int32_t x, std::int32_t y, std::int32_t height) noexcept { input::set_caret(x, y, height); }

void test_set_code_page(std::uint32_t code_page) noexcept { input::test_set_code_page(code_page); }

void test_pad(std::uint32_t user, std::uint16_t buttons) noexcept { hooks_input::test_pad(user, buttons); }
void test_pad_state(std::uint32_t user, std::uint16_t buttons, std::uint8_t left_trigger, std::uint8_t right_trigger,
                    std::int16_t left_x, std::int16_t left_y, std::int16_t right_x, std::int16_t right_y) noexcept {
  hooks_input::test_pad_state(user, buttons, left_trigger, right_trigger, left_x, left_y, right_x, right_y);
}
std::uint16_t test_pad_read(std::uint32_t user, std::uint16_t buttons, std::uint32_t& packet) noexcept {
  return hooks_input::test_pad_read(user, buttons, packet);
}

void test_fill_input(GraceUiTestInput& out) noexcept {
  const grace::input::Holder holder = input::capture().holder();
  const grace::input::LastClose last = input::capture().last_close();
  out.holder_owner = holder.holds() ? holder.owner : 0;
  out.holder_kind = holder.holds() ? static_cast<std::uint32_t>(holder.kind) : 0;
  out.holder_wants = holder.holds() ? holder.wants : 0;
  out.generation = holder.generation;
  out.last_closed_owner = last.holder.owner;
  out.last_closed_kind = static_cast<std::uint32_t>(last.holder.kind);
  out.last_close_reason = static_cast<std::uint32_t>(last.why);
  out.closes = static_cast<std::uint32_t>(input::capture().closes());
  for (std::uint32_t way = 0; way < 10; ++way) {  // D339: the close matrix as the game's run has walked it
    const auto why = static_cast<grace::input::Closed>(way);
    out.menu_closes[way] = input::capture().closes_by(grace::input::Kind::menu, why);
    out.panel_closes[way] = input::capture().closes_by(grace::input::Kind::panel, why);
    out.modal_closes[way] = input::capture().closes_by(grace::input::Kind::modal, why);
  }
  out.notices = input::capture().notices();
  out.window_filter = input::window_filtered() ? 1u : 0u;
  out.window_unicode = input::window_unicode() ? 1u : 0u;
  out.render_hooks = state::render_hooks.load(std::memory_order_relaxed);
  out.dinput_hooks = state::dinput_hooks.load(std::memory_order_relaxed);
  out.xinput_hooks = state::xinput_hooks.load(std::memory_order_relaxed);
  out.input_off = input::off() ? 1u : 0u;
  out.events_dropped = input::test_events_dropped();
  out.chars_seen = counters::char_count.load(std::memory_order_acquire);
  out.imgui_keys_down = counters::imgui_keys_down.load(std::memory_order_relaxed);
  out.imgui_draws_cursor = counters::imgui_draws_cursor.load(std::memory_order_relaxed);
  out.pointer_shape = counters::pointer_shape.load(std::memory_order_relaxed);  // D374
  out.cursor_confined = input::cursor_confined() ? 1u : 0u;
  out.cursor_off = input::system_cursor_off() ? 1u : 0u;
  out.cursor_aside = input::cursor_aside() ? 1u : 0u;
  out.mouse_words_given = counters::mouse_words_given.load(std::memory_order_relaxed);
  out.imgui_mouse_x = counters::imgui_mouse_x.load(std::memory_order_relaxed);
  out.imgui_mouse_y = counters::imgui_mouse_y.load(std::memory_order_relaxed);
  out.frames_fed = counters::frames_fed.load(std::memory_order_relaxed);
  // SAFETY: a window handle is a value, given to the harness as a number to compare with its own windows'.
  out.window = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(input::window()));
  out.windows_filtered = static_cast<std::uint32_t>(hooks_input::windows_filtered());
  out.factory_hooks = state::factory_hooks.load(std::memory_order_relaxed);
  const auto passed = [](counters::Passed kind) { return counters::passed_held[kind].load(std::memory_order_relaxed); };
  out.passed_presses = passed(counters::press);
  out.passed_releases = passed(counters::release);
  out.passed_characters = passed(counters::character);
  out.passed_mouse = passed(counters::mouse);
  out.passed_raw = passed(counters::raw);
  out.masked_keyboard_held = counters::masked_held[counters::dinput_keyboard].load(std::memory_order_relaxed);
  out.masked_mouse_held = counters::masked_held[counters::dinput_mouse].load(std::memory_order_relaxed);
  out.masked_pad_held = counters::masked_held[counters::xinput].load(std::memory_order_relaxed);
  out.masked_keyboard_free = counters::masked_after[counters::dinput_keyboard].load(std::memory_order_relaxed);
  out.masked_mouse_free = counters::masked_after[counters::dinput_mouse].load(std::memory_order_relaxed);
  out.masked_pad_free = counters::masked_after[counters::xinput].load(std::memory_order_relaxed);
  // D238: the window's place now, read from the system (its thread's focus and activation), and the counts.
  const HWND window = input::window();
  if (window != nullptr) {
    out.foreground = GetForegroundWindow() == window ? 1u : 0u;
    GUITHREADINFO gui{};
    gui.cbSize = sizeof gui;
    if (GetGUIThreadInfo(GetWindowThreadProcessId(window, nullptr), &gui)) {
      out.has_focus = gui.hwndFocus != nullptr && (gui.hwndFocus == window || IsChild(window, gui.hwndFocus)) ? 1u : 0u;
      out.active = gui.hwndActive == window ? 1u : 0u;
    }
  }
  const auto focus = [](counters::Focus kind) { return counters::focus_events[kind].load(std::memory_order_relaxed); };
  out.focus_gained = focus(counters::focus_gained);
  out.focus_lost = focus(counters::focus_lost);
  out.app_active = focus(counters::app_active);
  out.app_inactive = focus(counters::app_inactive);
  const auto downs = [](counters::FreeDown kind) { return counters::free_downs[kind].load(std::memory_order_relaxed); };
  out.free_dinput_keys = downs(counters::dinput_key);
  out.free_dinput_buttons = downs(counters::dinput_button);
  out.free_window_keys = downs(counters::window_key);
  out.free_window_buttons = downs(counters::window_button);
  // D239: the input detours' longest calls, and DirectInput's longest gaps between a thread's reads.
  const auto us = [](std::uint64_t ns) { return static_cast<std::uint32_t>(std::min<std::uint64_t>(ns / 1000, 0xFFFFFFFFu)); };
  out.window_max_us = us(counters::input_cost_max_ns[0].load(std::memory_order_relaxed));
  out.dinput_max_us = us(counters::input_cost_max_ns[1].load(std::memory_order_relaxed));
  out.xinput_max_us = us(counters::input_cost_max_ns[2].load(std::memory_order_relaxed));
  out.window_over_2ms = counters::input_over_2ms[0].load(std::memory_order_relaxed);
  out.dinput_over_2ms = counters::input_over_2ms[1].load(std::memory_order_relaxed);
  out.xinput_over_2ms = counters::input_over_2ms[2].load(std::memory_order_relaxed);
  out.window_over_8ms = counters::input_over_8ms[0].load(std::memory_order_relaxed);
  out.dinput_over_8ms = counters::input_over_8ms[1].load(std::memory_order_relaxed);
  out.xinput_over_8ms = counters::input_over_8ms[2].load(std::memory_order_relaxed);
  const auto ms = [](std::uint64_t us_value) {
    return static_cast<std::uint32_t>(std::min<std::uint64_t>(us_value / 1000, 0xFFFFFFFFu));
  };
  out.keyboard_gap_max_ms = ms(counters::poll_gap_max_us[counters::poll_keyboard].load(std::memory_order_relaxed));
  out.mouse_gap_max_ms = ms(counters::poll_gap_max_us[counters::poll_mouse].load(std::memory_order_relaxed));
  out.keyboard_gaps_over_100ms = counters::poll_gaps_over_100ms[counters::poll_keyboard].load(std::memory_order_relaxed);
  out.mouse_gaps_over_100ms = counters::poll_gaps_over_100ms[counters::poll_mouse].load(std::memory_order_relaxed);
  out.guard_in_detour_max_us = us(counters::guard_in_detour_max_ns.load(std::memory_order_relaxed));
}

std::uint32_t test_copy_chars(std::uint32_t* out, std::uint32_t capacity) noexcept {
  const std::uint32_t count = counters::char_count.load(std::memory_order_acquire);
  const std::uint32_t wanted = count < capacity ? count : capacity;
  for (std::uint32_t i = 0; i < wanted; ++i) {
    // SAFETY: i < wanted <= capacity, the caller's count of elements at `out`.
    out[i] = counters::chars[i].load(std::memory_order_relaxed);
  }
  return wanted;
}

std::uint32_t test_copy_input_costs(std::uint32_t kind, std::uint32_t* out, std::uint32_t capacity) noexcept {
  if (kind >= counters::kInputCostKinds) {
    return 0;
  }
  const std::uint64_t count = counters::input_cost_count[kind].load(std::memory_order_acquire);
  const std::uint64_t kept = count < counters::kCostSamples ? count : counters::kCostSamples;
  const std::uint64_t wanted = kept < capacity ? kept : capacity;
  for (std::uint64_t i = 0; i < wanted; ++i) {
    // SAFETY: i < wanted <= capacity, the caller's count of elements at `out`.
    out[i] = counters::input_costs_ns[kind][(count - wanted + i) % counters::kCostSamples].load(
        std::memory_order_relaxed);
  }
  return static_cast<std::uint32_t>(wanted);
}

void test_set_anti_cheat_names(const wchar_t* module_prefix, const wchar_t* parent) noexcept {
  anticheat::set_names(module_prefix, parent);
}

void test_refuse_module_lists(std::uint32_t times) noexcept { anticheat::refuse_lists(times); }

void test_set_steam_module(const wchar_t* name) noexcept {
  steam::set_module_name(name);
  spaces::test_ask_deck_again();  // a first run asks the stand-in whether it is a Steam Deck (D289)
}

bool test_copy_notice(std::uint32_t index, GraceUiTestNotice& out) noexcept {
  grace::abi::Notice notice;
  if (!session::notices().copy(index, notice, input::now_ms())) {
    return false;
  }
  out.owner = notice.owner;
  out.key = notice.key;
  out.tone = notice.tone;
  out.timed = notice.expires_ms != 0 || notice.waits_ms != 0 ? 1u : 0u;
  char filled[session::kNoticeFilledBytes];
  const std::string_view words = session::notice_words(notice.view(), filled);  // as it is drawn (D393)
  copy_into(out.text, words.data(), words.size());
  out.text_length = static_cast<std::uint32_t>(std::min(words.size(), sizeof out.text - 1));
  return true;
}

void test_clear_notices() noexcept { session::notices().clear(input::now_ms()); }

bool test_copy_consumer(std::uint32_t index, GraceUiTestConsumer& out) noexcept {
  grace::abi::ConsumerInfo info;
  if (!session::consumers().info(index, info)) {
    return false;
  }
  out.owner = info.owner;
  out.version = info.version;
  out.floor = info.floor;
  out.abi_minor = info.abi_minor;
  copy_into(out.id, info.id, sizeof info.id);
  copy_into(out.name, info.name, sizeof info.name);
  copy_into(out.caps, info.caps, sizeof info.caps);
  return true;
}

#endif  // GRACEUI_TEST_EXPORTS

}  // namespace grace::host
