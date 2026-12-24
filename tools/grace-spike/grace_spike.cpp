// SPDX-License-Identifier: MIT
// grace_spike.cpp: grace-spike.dll, GraceUI's observer for the in-game spikes S0-E and S4 (D175), of our own, in the
// test tree only and never released. EldenNet's launcher loads it beside a test build of graceui.dll in a spike run
// and names the run's folder in ELDENNET_SPIKE_DIR; with that unset it does nothing at all.
//
//   - It finds GraceUI without loading it (by name, as it is looked for every 50 ms for up to ten minutes): GraceUI may
//     come first (the launcher's --also) or after EldenNet, which loads it itself (graceui-sys's LOAD).
//   - It connects as a mod (notices, panels, input, hotkeys), shows one banner, and on F9 opens a typing test: a panel
//     that takes the keyboard and the pad for 60 s, then gives them back; the mouse stays the game's, as with
//     EldenNet's chat box (its O113), so that the owner's checks match it. From GraceUI 0.2.1 it asks for its
//     holder's events (D176) and feeds them to its own Dear ImGui (graceui::imgui::feed), whose field shows what is
//     typed, on screen only; the report counts what the panel received, beside what GraceUI's own Dear ImGui counted.
//   - From GraceUI 0.2.129 (G46), on F8 it opens a window test: a resizable window in GraceUI's desktop, drawn by a
//     second headless Dear ImGui context over the typing test's atlas, with a button. The player moves it, resizes it,
//     presses its button (the mouse, or the pad's pointer) and closes it; at its close the report counts what it saw:
//     its moves and resizes, its focus, the presses it received, why it closed, whether it stayed inside GraceUI's
//     area, and what reached the game while it was open.
//   - Every 5 s it reads the test build's counters and writes one line of its report, graceui-spike.jsonl in that
//     folder: JSON Lines, kind "graceui_spike", schema 1, in a closed vocabulary (numbers, fixed words and our own
//     labels; no path, no name, nothing typed), each line stamped with QueryPerformanceCounter in milliseconds, the
//     clock of EldenNet's recordings and the launcher's Marks. tools/grace-spike/report.py reads it.
//
// Nothing in DllMain but starting its thread (D70). It reads the game's memory never, and calls no game code.
#define PSAPI_VERSION 2  // GetProcessMemoryInfo as kernel32's K32 function
#include <windows.h>
#include <psapi.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <atomic>
#include <cstddef>
#include <cwchar>
#include <string_view>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <string>
#include <vector>

#include "grace_spike.h"
#include "graceui_imgui.hpp"
#include "graceui_sys.hpp"
#include "graceui_test.h"
#include "imgui.h"

namespace {

// ---- The clock and the report.

std::int64_t now_ms() {
  LARGE_INTEGER count{};
  LARGE_INTEGER frequency{};
  QueryPerformanceCounter(&count);
  QueryPerformanceFrequency(&frequency);
  return frequency.QuadPart > 0 ? count.QuadPart / (frequency.QuadPart / 1000) : 0;
}

// One line of the report. Its keys and its words are this file's own, from fixed lists: nothing from outside is ever
// written into it but numbers.
class Line {
 public:
  explicit Line(const char* kind) {
    text_ = "{\"report\":\"graceui_spike\",\"schema\":1,\"t\":" + std::to_string(now_ms()) + ",\"k\":\"" + kind + "\"";
  }
  Line& num(const char* key, std::uint64_t value) {
    text_ += std::string(",\"") + key + "\":" + std::to_string(value);
    return *this;
  }
  Line& word(const char* key, const char* value) {
    text_ += std::string(",\"") + key + "\":\"" + value + "\"";
    return *this;
  }
  Line& nums(const char* key, std::initializer_list<std::uint64_t> values) {
    text_ += std::string(",\"") + key + "\":[";
    bool first = true;
    for (const std::uint64_t value : values) {
      text_ += (first ? "" : ",") + std::to_string(value);
      first = false;
    }
    text_ += "]";
    return *this;
  }
  std::string text() const { return text_ + "}\n"; }

 private:
  std::string text_;
};

class Report {
 public:
  bool open(const std::wstring& folder) {
    CreateDirectoryW(folder.c_str(), nullptr);  // the launcher makes it; an existing one is fine
    const std::wstring path = folder + L"\\" + GRACE_SPIKE_FILE;
    file_ = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                        nullptr);
    return file_ != INVALID_HANDLE_VALUE;
  }
  HANDLE handle() const { return file_; }
  // Written at once, unbuffered: a crash loses at most the line being written.
  void write(const Line& line) const {
    const std::string text = line.text();
    DWORD written = 0;
    WriteFile(file_, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
  }

 private:
  HANDLE file_ = INVALID_HANDLE_VALUE;
};

// ---- The fault recorder (D231): what was running when the process fell.
//
// A vectored exception handler, first in the process's list, that records an access violation, an illegal or privileged
// instruction, an in-page error, a division by zero or the heap's corruption and never handles one: it answers EXCEPTION_CONTINUE_SEARCH
// whatever it found, so the process goes on, or falls, as it would have. For each it writes the code, the access, whether
// the target was the null page, GraceUI's frame step (D230), and the faulting thread's frames as a module and an offset:
// the instruction first, then, where there is no unwind data for it (the pointer at 0, a leaf, code made at run time),
// the return address at the top of the stack, which names the call that went there, then up to a dozen unwound. In the
// report each module is a fixed word of this file's (the report's rule holds); in graceui-faults.txt beside it, its file
// name. Each site (the instruction and the frame above it) is written once, and at most 64 lines a run, so a game's own
// routine first-chance faults cannot flood either file.
//
// The handler runs on the faulting thread, which may hold any lock (the heap's, the loader's): it allocates nothing,
// takes no lock and calls no function that might, reading only the module table the observer's thread keeps and writing
// with WriteFile from buffers on its stack. A fault inside it is not recorded again.

enum class ModuleKind : std::uint8_t {
  graceui, grace_spike, grace_standin, eldennet, game, dxgi, d3d12, d3d12core, dinput, xinput, user32, ntdll, kernel,
  system, other,
};

const char* module_word(ModuleKind kind) {
  switch (kind) {
    case ModuleKind::graceui: return "graceui";
    case ModuleKind::grace_spike: return "grace_spike";
    case ModuleKind::grace_standin: return "grace_standin";
    case ModuleKind::eldennet: return "eldennet";
    case ModuleKind::game: return "game";
    case ModuleKind::dxgi: return "dxgi";
    case ModuleKind::d3d12: return "d3d12";
    case ModuleKind::d3d12core: return "d3d12core";
    case ModuleKind::dinput: return "dinput";
    case ModuleKind::xinput: return "xinput";
    case ModuleKind::user32: return "user32";
    case ModuleKind::ntdll: return "ntdll";
    case ModuleKind::kernel: return "kernel";
    case ModuleKind::system: return "system";
    case ModuleKind::other: return "other";
  }
  return "other";
}

struct ModuleSpan {
  std::uintptr_t base;
  std::uintptr_t end;
  ModuleKind kind;
  char name[48];  // the file's name, printable ASCII, for graceui-faults.txt alone
};

constexpr std::uint32_t kModules = 512;
struct ModuleTable {
  std::uint32_t count;
  ModuleSpan spans[kModules];
};

// Two tables: the observer's thread fills the one the handler is not told of, then names it.
ModuleTable g_module_tables[2];
std::atomic<int> g_module_table{-1};

ModuleKind kind_of(const wchar_t* name, bool in_system, bool is_exe) {
  wchar_t lower[64] = {};
  for (int i = 0; i < 63 && name[i] != 0; ++i) {
    lower[i] = name[i] >= L'A' && name[i] <= L'Z' ? static_cast<wchar_t>(name[i] - L'A' + L'a') : name[i];
  }
  const std::wstring_view n(lower);
  if (is_exe) {
    return ModuleKind::game;
  }
  if (n == L"graceui.dll") {
    return ModuleKind::graceui;
  }
  if (n == L"grace-spike.dll") {
    return ModuleKind::grace_spike;
  }
  if (n == L"grace-standin.dll") {
    return ModuleKind::grace_standin;
  }
  if (n == L"eldennet.dll") {
    return ModuleKind::eldennet;
  }
  if (n == L"dxgi.dll") {
    return ModuleKind::dxgi;
  }
  if (n == L"d3d12.dll") {
    return ModuleKind::d3d12;
  }
  if (n == L"d3d12core.dll") {
    return ModuleKind::d3d12core;
  }
  if (n == L"dinput8.dll") {
    return ModuleKind::dinput;
  }
  if (n.substr(0, 6) == L"xinput") {
    return ModuleKind::xinput;
  }
  if (n == L"user32.dll" || n == L"win32u.dll") {
    return ModuleKind::user32;
  }
  if (n == L"ntdll.dll") {
    return ModuleKind::ntdll;
  }
  if (n == L"kernel32.dll" || n == L"kernelbase.dll") {
    return ModuleKind::kernel;
  }
  return in_system ? ModuleKind::system : ModuleKind::other;
}

// The observer's thread only: the process's modules now, for the handler.
void refresh_modules() {
  const int current = g_module_table.load(std::memory_order_acquire);
  ModuleTable& table = g_module_tables[current == 0 ? 1 : 0];
  HMODULE modules[kModules] = {};
  DWORD needed = 0;
  if (!EnumProcessModules(GetCurrentProcess(), modules, sizeof modules, &needed)) {
    return;
  }
  wchar_t system[MAX_PATH] = {};
  const UINT system_length = GetSystemDirectoryW(system, MAX_PATH);
  const HMODULE exe = GetModuleHandleW(nullptr);
  const std::uint32_t count = std::min<std::uint32_t>(needed / sizeof(HMODULE), kModules);
  std::uint32_t kept = 0;
  for (std::uint32_t i = 0; i < count; ++i) {
    MODULEINFO info{};
    wchar_t path[MAX_PATH] = {};
    wchar_t name[64] = {};
    if (!GetModuleInformation(GetCurrentProcess(), modules[i], &info, sizeof info) ||
        GetModuleFileNameW(modules[i], path, MAX_PATH) == 0) {
      continue;
    }
    const wchar_t* slash = std::wcsrchr(path, L'\\');
    const wchar_t* base = slash != nullptr ? slash + 1 : path;
    for (int c = 0; c < 63 && base[c] != 0; ++c) {
      name[c] = base[c];
    }
    const bool in_system = system_length > 0 && _wcsnicmp(path, system, system_length) == 0;
    ModuleSpan& span = table.spans[kept++];
    // SAFETY: an address, kept as a number; the handler compares numbers and never reads through it.
    span.base = reinterpret_cast<std::uintptr_t>(info.lpBaseOfDll);
    span.end = span.base + info.SizeOfImage;
    span.kind = kind_of(name, in_system, modules[i] == exe);
    for (int c = 0; c < 47; ++c) {
      const wchar_t w = name[c];
      span.name[c] = w == 0 ? '\0' : (w >= 0x20 && w < 0x7F ? static_cast<char>(w) : '?');
      if (w == 0) {
        break;
      }
    }
    span.name[47] = '\0';
  }
  table.count = kept;
  g_module_table.store(current == 0 ? 1 : 0, std::memory_order_release);
}

const ModuleSpan* module_at(std::uintptr_t address) {
  const int current = g_module_table.load(std::memory_order_acquire);
  if (current < 0) {
    return nullptr;
  }
  const ModuleTable& table = g_module_tables[current];
  for (std::uint32_t i = 0; i < table.count && i < kModules; ++i) {
    if (address >= table.spans[i].base && address < table.spans[i].end) {
      return &table.spans[i];
    }
  }
  return nullptr;
}

// A line built on the stack, never past its end.
struct Text {
  char data[1536];
  std::size_t length = 0;
  void put(const char* text) {
    for (; *text != 0 && length + 1 < sizeof data; ++text) {
      data[length++] = *text;
    }
  }
  void number(std::uint64_t value) {
    char digits[24];
    int n = 0;
    do {
      digits[n++] = static_cast<char>('0' + value % 10);
      value /= 10;
    } while (value != 0 && n < 24);
    while (n > 0 && length + 1 < sizeof data) {
      data[length++] = digits[--n];
    }
  }
  void hex(std::uint64_t value) {
    put("0x");
    char digits[20];
    int n = 0;
    do {
      digits[n++] = "0123456789abcdef"[value & 15];
      value >>= 4;
    } while (value != 0 && n < 20);
    while (n > 0 && length + 1 < sizeof data) {
      data[length++] = digits[--n];
    }
  }
};

HANDLE g_fault_report = INVALID_HANDLE_VALUE;  // the report's handle, for the handler's lines
HANDLE g_fault_text = INVALID_HANDLE_VALUE;    // graceui-faults.txt
using FrameStepFn = std::uint32_t (*)();
std::atomic<FrameStepFn> g_fault_frame_step{nullptr};
using HeapGuardFn = std::uint32_t (*)(GraceUiTestHeapGuard*);
std::atomic<HeapGuardFn> g_fault_heap_guard{nullptr};  // since 0.2.32 (D235); it never waits, so the handler may call it
std::atomic<bool> g_fault_busy{false};
std::atomic<std::uint32_t> g_fault_lines{0};
constexpr std::uint32_t kFaultLines = 64;
std::uintptr_t g_fault_sites[kFaultLines][2] = {};

void write_text(HANDLE file, const Text& text) {
  if (file != INVALID_HANDLE_VALUE) {
    DWORD written = 0;
    WriteFile(file, text.data, static_cast<DWORD>(text.length), &written, nullptr);
  }
}

#if defined(_M_X64) || defined(__x86_64__)
constexpr int kFrames = 13;

// The faulting thread's frames, from a copy of its context: the instruction, then each caller, as far as the stack is
// the thread's own and at most kFrames.
int frames_of(const CONTEXT& faulting, std::uintptr_t (&frames)[kFrames]) {
  CONTEXT context = faulting;
  ULONG_PTR low = 0;
  ULONG_PTR high = 0;
  GetCurrentThreadStackLimits(&low, &high);  // the thread's own stack, from its information block
  int count = 0;
  frames[count++] = static_cast<std::uintptr_t>(context.Rip);
  while (count < kFrames) {
    if (context.Rsp < low || context.Rsp + 8 > high) {
      break;  // not this thread's stack: nothing more is read
    }
    DWORD64 image = 0;
    PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(context.Rip, &image, nullptr);
    if (function == nullptr) {
      // No unwind data (the pointer at 0, a leaf, code made at run time): the return address is at the stack's top.
      // SAFETY: Rsp lies within this thread's stack, checked above, and 8 bytes fit below its base.
      context.Rip = *reinterpret_cast<const DWORD64*>(context.Rsp);
      context.Rsp += 8;
    } else {
      PVOID handler_data = nullptr;
      DWORD64 establisher = 0;
      RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, context.Rip, function, &context, &handler_data, &establisher,
                       nullptr);
    }
    if (context.Rip == 0) {
      break;
    }
    frames[count++] = static_cast<std::uintptr_t>(context.Rip);
  }
  return count;
}
#endif

// STATUS_HEAP_CORRUPTION, which the heap raises when a check fails (spikes.4's quits, D231): its frames name the
// free or allocation that found it. ntstatus.h, which names it, is not included beside windows.h.
constexpr DWORD kHeapCorruption = 0xC0000374;

// An address as the report names it (the module's kind and an offset) and as graceui-faults.txt does (its file name).
void put_site(Text& line, Text& text, std::uintptr_t address) {
  const ModuleSpan* span = module_at(address);
  if (address < 0x10000) {
    line.put("null+");
    line.hex(address);
    text.put("the null page+");
    text.hex(address);
  } else if (span == nullptr) {
    line.put("unknown");
    text.put("no module (");
    text.hex(address);
    text.put(")");
  } else {
    line.put(module_word(span->kind));
    line.put("+");
    line.hex(address - span->base);
    text.put(span->name);
    text.put("+");
    text.hex(address - span->base);
  }
}

const char* breach_word(std::uint32_t breach) {
  switch (breach) {
    case 1: return "before_start";
    case 2: return "past_end";
    case 3: return "after_free";
    case 4: return "freed_twice";
    case 5: return "not_ours";
    default: return "none";
  }
}

const char* breach_text(std::uint32_t breach) {
  switch (breach) {
    case 1: return "written before its start";
    case 2: return "written past its end";
    case 3: return "written after its free";
    case 4: return "freed twice";
    case 5: return "not a block of the guard's";
    default: return "none";
  }
}

LONG CALLBACK on_fault(EXCEPTION_POINTERS* pointers) {
  const DWORD code = pointers->ExceptionRecord->ExceptionCode;
  if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_ILLEGAL_INSTRUCTION &&
      code != EXCEPTION_PRIV_INSTRUCTION && code != EXCEPTION_IN_PAGE_ERROR && code != EXCEPTION_INT_DIVIDE_BY_ZERO &&
      code != kHeapCorruption && code != GRACEUI_TEST_HEAP_GUARD_BREACH) {
    return EXCEPTION_CONTINUE_SEARCH;
  }
  if (g_fault_lines.load(std::memory_order_relaxed) >= kFaultLines || g_fault_busy.exchange(true)) {
    return EXCEPTION_CONTINUE_SEARCH;  // full, or another fault is being written (perhaps this one's own)
  }
#if defined(_M_X64) || defined(__x86_64__)
  std::uintptr_t frames[kFrames] = {};
  const int count = frames_of(*pointers->ContextRecord, frames);
  const std::uintptr_t caller = count > 1 ? frames[1] : 0;
  bool seen = false;
  const std::uint32_t lines = g_fault_lines.load(std::memory_order_relaxed);
  for (std::uint32_t i = 0; i < lines; ++i) {
    seen = seen || (g_fault_sites[i][0] == frames[0] && g_fault_sites[i][1] == caller);
  }
  if (!seen) {
    g_fault_sites[lines][0] = frames[0];
    g_fault_sites[lines][1] = caller;
    g_fault_lines.store(lines + 1, std::memory_order_relaxed);
    const EXCEPTION_RECORD& record = *pointers->ExceptionRecord;
    const bool has_access = code == EXCEPTION_ACCESS_VIOLATION || code == EXCEPTION_IN_PAGE_ERROR;
    const ULONG_PTR access = has_access && record.NumberParameters >= 2 ? record.ExceptionInformation[0] : 99;
    const ULONG_PTR target = has_access && record.NumberParameters >= 2 ? record.ExceptionInformation[1] : 0;
    const char* access_word = access == 0 ? "read" : access == 1 ? "write" : access == 8 ? "execute" : "none";
    const FrameStepFn step_of = g_fault_frame_step.load(std::memory_order_acquire);
    const std::uint32_t step = step_of != nullptr ? step_of() : 0;
    Text line;
    line.put("{\"report\":\"graceui_spike\",\"schema\":1,\"t\":");
    line.number(static_cast<std::uint64_t>(now_ms()));
    line.put(",\"k\":\"fault\",\"code\":");
    line.number(code);
    line.put(",\"access\":\"");
    line.put(access_word);
    line.put("\",\"null_target\":");
    line.number(has_access && target < 0x10000 ? 1 : 0);
    line.put(",\"frame_step\":");
    line.number(step);
    line.put(",\"thread\":");
    line.number(GetCurrentThreadId());
    line.put(",\"at\":[");
    Text text;
    text.put("t=");
    text.number(static_cast<std::uint64_t>(now_ms()));
    text.put(" fault ");
    text.hex(code);
    text.put(" ");
    text.put(access_word);
    if (has_access) {
      text.put(target < 0x10000 ? " of the null page" : " elsewhere");
    }
    text.put(", frame_step ");
    text.number(step);
    text.put(", thread ");
    text.number(GetCurrentThreadId());
    text.put("\n");
    for (int i = 0; i < count; ++i) {
      line.put(i == 0 ? "\"" : ",\"");
      text.put("  at ");
      put_site(line, text, frames[i]);
      line.put("\"");
      text.put("\n");
    }
    line.put("]");
    // D235: the heap guard's breach, its block and the code that made it (the frames above found it).
    const HeapGuardFn guard_of = g_fault_heap_guard.load(std::memory_order_acquire);
    GraceUiTestHeapGuard guard{};
    guard.size = sizeof guard;
    if (code == GRACEUI_TEST_HEAP_GUARD_BREACH && guard_of != nullptr && guard_of(&guard) != 0 &&
        guard.breach.breach != 0) {
      line.put(",\"heap_guard\":{\"breach\":\"");
      line.put(breach_word(guard.breach.breach));
      line.put("\",\"size\":");
      line.number(guard.breach.size);
      line.put(",\"block\":");
      line.number(guard.breach.serial);
      line.put(",\"made_at\":[");
      text.put("  heap guard: a block ");
      text.put(breach_text(guard.breach.breach));
      text.put(", ");
      text.number(guard.breach.size);
      text.put(" bytes (block ");
      text.number(guard.breach.serial);
      text.put(")\n");
      bool first = true;
      for (const std::uint64_t maker : guard.breach.maker) {
        if (maker == 0) {
          continue;
        }
        line.put(first ? "\"" : ",\"");
        text.put("  made at ");
        put_site(line, text, static_cast<std::uintptr_t>(maker));
        line.put("\"");
        text.put("\n");
        first = false;
      }
      line.put("]}");
    }
    line.put("}\n");
    write_text(g_fault_report, line);
    write_text(g_fault_text, text);
  }
#endif
  g_fault_busy.store(false);
  return EXCEPTION_CONTINUE_SEARCH;
}

// The observer's thread, once: graceui-faults.txt opened, the modules read, the handler first in the process's list.
void start_fault_recorder(const std::wstring& folder, HANDLE report) {
  const std::wstring path = folder + L"\\" + GRACE_SPIKE_FAULT_FILE;
  g_fault_text = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
  g_fault_report = report;
  if (g_fault_text != INVALID_HANDLE_VALUE) {
    const char header[] =
        "# Faults seen by grace-spike.dll (recorded, never handled): each with the faulting thread's frames, as a "
        "module's file name and an offset\n";
    DWORD written = 0;
    WriteFile(g_fault_text, header, sizeof header - 1, &written, nullptr);
  }
  refresh_modules();
  AddVectoredExceptionHandler(1, &on_fault);
}

// ---- The fixed words.

const char* spike_word(const std::wstring& folder) {
  // The launcher's folder is "<word>-<run number>": the word alone, from the last part, if it is one we know.
  const std::size_t slash = folder.find_last_of(L"\\/");
  const std::wstring last = slash == std::wstring::npos ? folder : folder.substr(slash + 1);
  const std::wstring word = last.substr(0, last.find_last_of(L'-'));
  return word == L"s0e" ? "s0e" : word == L"s0e_alone" ? "s0e_alone" : word == L"s4" ? "s4" : "unknown";
}

const char* host_word(std::uint32_t host) {
  switch (host) {
    case GRACEUI_TEST_HOST_NOT_ASKED: return "not_asked";
    case GRACEUI_TEST_HOST_STARTED: return "started";
    case GRACEUI_TEST_HOST_HOOKED: return "hooked";
    case GRACEUI_TEST_HOST_FAILED: return "failed";
    case GRACEUI_TEST_HOST_IDLE_COPY: return "idle_copy";
    default: return "unknown";
  }
}

const char* queue_word(std::uint32_t method) {
  switch (method) {
    case GRACEUI_TEST_QUEUE_NONE: return "none";
    case GRACEUI_TEST_QUEUE_SWAP_CHAIN: return "swap_chain";
    case GRACEUI_TEST_QUEUE_RESIZE1: return "resize1";
    case GRACEUI_TEST_QUEUE_PRESENT: return "present";
    case GRACEUI_TEST_QUEUE_ONLY_DIRECT: return "only_direct";
    case GRACEUI_TEST_QUEUE_MADE: return "made";
    default: return "unknown";
  }
}

// The HDR path GraceUI draws by, and the display's colour space (D321, D322).
const char* hdr_word(std::uint32_t path) {
  switch (path) {
    case GRACEUI_TEST_HDR_DIRECT: return "direct";
    case GRACEUI_TEST_HDR_SCRGB: return "scrgb";
    case GRACEUI_TEST_HDR_HDR10: return "hdr10";
    default: return "unknown";
  }
}

const char* display_word(std::uint32_t space) {
  switch (space) {
    case GRACEUI_TEST_DISPLAY_SDR: return "sdr";
    case GRACEUI_TEST_DISPLAY_HDR10: return "hdr10";
    default: return "unknown";
  }
}

const char* holder_word(std::uint32_t kind) {
  switch (kind) {
    case 0: return "none";
    case GRACEUI_TEST_KIND_MENU: return "menu";
    case GRACEUI_TEST_KIND_PANEL: return "panel";
    case GRACEUI_TEST_KIND_MODAL: return "modal";
    default: return "unknown";
  }
}

const char* close_word(std::uint32_t reason) {
  switch (reason) {
    case GRACEUI_TEST_CLOSED_NONE: return "none";
    case GRACEUI_TEST_CLOSED_RELEASED: return "released";
    case GRACEUI_TEST_CLOSED_MENU_KEY: return "menu_key";
    case GRACEUI_TEST_CLOSED_DANGER: return "danger";
    case GRACEUI_TEST_CLOSED_LOADING: return "loading";
    case GRACEUI_TEST_CLOSED_FOCUS_LOST: return "focus_lost";
    case GRACEUI_TEST_CLOSED_NO_RENDER: return "no_render";
    case GRACEUI_TEST_CLOSED_FAULT: return "fault";
    case GRACEUI_TEST_CLOSED_PLAYER: return "player";
    default: return "unknown";
  }
}

const char* prologue_word(std::uint32_t prologue) {
  return prologue == GRACEUI_TEST_PROLOGUE_PLAIN  ? "plain"
         : prologue == GRACEUI_TEST_PROLOGUE_JUMP ? "jump"
                                                  : "unknown";
}

const char* connect_word(GraceUiStatus status) {
  switch (status) {
    case GRACEUI_OK: return "ok";
    case GRACEUI_TOO_OLD: return "too_old";
    case GRACEUI_DUPLICATE_ID: return "duplicate_id";
    case GRACEUI_INACTIVE: return "inactive";
    default: return "refused";
  }
}

const char* present(const wchar_t* module) { return GetModuleHandleW(module) != nullptr ? "present" : "absent"; }

std::uint32_t environment_ms(const wchar_t* name, std::uint32_t fallback, std::uint32_t low, std::uint32_t high) {
  wchar_t text[16] = {};
  const DWORD length = GetEnvironmentVariableW(name, text, 16);
  if (length == 0 || length >= 16) {
    return fallback;
  }
  const unsigned long value = std::wcstoul(text, nullptr, 10);
  return value < low ? low : value > high ? high : static_cast<std::uint32_t>(value);
}

// ---- The test build's counters, read from the GraceUI found.

template <class Fn>
Fn export_of(HMODULE module, const char* name) {
  const FARPROC found = module != nullptr ? GetProcAddress(module, name) : nullptr;
  // SAFETY: graceui_test.h gives the export of that name this type; void (*)(void) is the one type every compiler lets
  // a function pointer pass through.
  return found != nullptr ? reinterpret_cast<Fn>(reinterpret_cast<void (*)(void)>(found)) : nullptr;
}

struct Counters {
  using GetState = std::uint32_t (*)(GraceUiTestState*);
  using GetInput = std::uint32_t (*)(GraceUiTestInput*);
  using GetMenu = std::uint32_t (*)(GraceUiTestMenu*);
  using GetCosts = std::uint32_t (*)(GraceUiTestFrameCost*, std::uint32_t);
  using GetSetting = std::uint32_t (*)(const char*, char*, std::uint32_t);
  using GetStep = std::uint32_t (*)();
  using GetCount = std::uint64_t (*)();
  using GetNumbered = std::uint32_t (*)(std::uint64_t, char*, std::uint32_t);
  GetState state = nullptr;
  GetStep init_step = nullptr;  // since 0.2.24 (D220); absent from an older test build, and then left out
  GetStep frame_step = nullptr;      // since 0.2.27 (D230), as init_step
  GetCount log_count = nullptr;      // since 0.2.27 (D230): GraceUI's log, copied beside the report
  GetNumbered log_number = nullptr;
  using GetHeapGuard = std::uint32_t (*)(GraceUiTestHeapGuard*);
  GetHeapGuard heap_guard = nullptr;  // since 0.2.32 (D235): the heap guard's counts and breach, as init_step
  GetInput input = nullptr;
  GetMenu menu = nullptr;
  GetCosts costs = nullptr;
  GetCosts menu_costs = nullptr;  // since 0.2.117 (D338): the frames that drew the menu, as init_step
  GetCosts panel_costs = nullptr;  // since 0.2.119 (D340): the frames that drew a panel with the menu not drawn
  GetSetting setting = nullptr;
  using GetDesktop = std::uint32_t (*)(GraceUiTestDesktop*);
  using GetWindow = std::uint32_t (*)(std::uint64_t, float*);
  GetDesktop desktop = nullptr;  // since 0.2.129 (G46): the desktop and where a window is drawn, as init_step
  GetWindow window = nullptr;

  bool bind(HMODULE module) {
    state = export_of<GetState>(module, "GraceUI_Test_GetState");
    input = export_of<GetInput>(module, "GraceUI_Test_GetInput");
    menu = export_of<GetMenu>(module, "GraceUI_Test_GetMenu");
    costs = export_of<GetCosts>(module, "GraceUI_Test_GetFrameCosts");
    menu_costs = export_of<GetCosts>(module, "GraceUI_Test_GetMenuFrameCosts");
    panel_costs = export_of<GetCosts>(module, "GraceUI_Test_GetPanelFrameCosts");
    setting = export_of<GetSetting>(module, "GraceUI_Test_GetSetting");
    init_step = export_of<GetStep>(module, "GraceUI_Test_InitStep");
    frame_step = export_of<GetStep>(module, "GraceUI_Test_FrameStep");
    log_count = export_of<GetCount>(module, "GraceUI_Test_LogCount");
    log_number = export_of<GetNumbered>(module, "GraceUI_Test_GetLogNumber");
    heap_guard = export_of<GetHeapGuard>(module, "GraceUI_Test_GetHeapGuard");
    desktop = export_of<GetDesktop>(module, "GraceUI_Test_GetDesktop");
    window = export_of<GetWindow>(module, "GraceUI_Test_GetWindow");
    return state != nullptr && input != nullptr && menu != nullptr && costs != nullptr && setting != nullptr;
  }
  GraceUiTestState read_state() const {
    GraceUiTestState out{};
    out.size = sizeof out;
    state(&out);
    return out;
  }
  GraceUiTestInput read_input() const {
    GraceUiTestInput out{};
    out.size = sizeof out;
    input(&out);
    return out;
  }
  GraceUiTestMenu read_menu() const {
    GraceUiTestMenu out{};
    out.size = sizeof out;
    menu(&out);
    return out;
  }
  GraceUiTestDesktop read_desktop() const {
    GraceUiTestDesktop out{};
    out.size = sizeof out;
    if (desktop != nullptr) {
      desktop(&out);
    }
    return out;
  }
  std::uint32_t ui_scale_x100() const {
    char text[32] = {};
    if (setting("ui.scale", text, sizeof text) == 0) {
      return 0;
    }
    return static_cast<std::uint32_t>(std::strtod(text, nullptr) * 100.0 + 0.5);
  }
};

struct CostSummary {
  std::uint64_t frames = 0;
  std::uint64_t own_p50_us = 0;
  std::uint64_t own_p99_us = 0;
  std::uint64_t detour_p99_us = 0;
};

std::uint64_t percentile_us(std::vector<std::uint32_t>& ns, unsigned percent) {
  if (ns.empty()) {
    return 0;
  }
  std::sort(ns.begin(), ns.end());
  const std::size_t at = std::min(ns.size() - 1, ns.size() * percent / 100);
  return ns[at] / 1000;
}

// The newest frames' cost (up to 600): GraceUI's own work (the detour less the runtime's submission) and the whole; of
// every frame, or of those that drew the menu (D338).
CostSummary costs_of(Counters::GetCosts read) {
  std::array<GraceUiTestFrameCost, 600> samples{};
  const std::uint32_t got = read != nullptr ? read(samples.data(), static_cast<std::uint32_t>(samples.size())) : 0;
  std::vector<std::uint32_t> own;
  std::vector<std::uint32_t> whole;
  for (std::uint32_t i = 0; i < got; ++i) {
    whole.push_back(samples[i].total_ns);
    own.push_back(samples[i].total_ns > samples[i].submit_ns ? samples[i].total_ns - samples[i].submit_ns : 0);
  }
  CostSummary out;
  out.frames = got;
  out.own_p50_us = percentile_us(own, 50);
  out.own_p99_us = percentile_us(own, 99);
  out.detour_p99_us = percentile_us(whole, 99);
  return out;
}

using StandInCount = LONG64 (*)();
using StandInState = LONG (*)();

const char* standin_word(std::uint64_t& presents) {
  const HMODULE standin = GetModuleHandleW(GRACE_STANDIN_FILE);
  if (standin == nullptr) {
    return "absent";
  }
  const auto count = export_of<StandInCount>(standin, "GraceStandIn_Presents");
  const auto patched = export_of<StandInState>(standin, "GraceStandIn_Patched");
  if (count == nullptr || patched == nullptr) {
    return "unknown";
  }
  presents = static_cast<std::uint64_t>(count());
  const LONG state = patched();
  return state == 1 ? "patched" : state == 2 ? "failed" : "waiting";
}

// GraceUI's own log lines (D230), copied as they come into a text file beside the report, never into it: the report
// holds numbers and this file's own words alone, and the log is GraceUI's text (its own words, numbers and mods' ids;
// never a path or a name, PV3), which the player can read before passing it on. Each line: the report's clock, the
// line's number in GraceUI's log, and its text, any byte outside printable ASCII written as '?'.
class LogCopy {
 public:
  bool open(const std::wstring& folder) {
    const std::wstring path = folder + L"\\" + GRACE_SPIKE_LOG_FILE;
    file_ = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                        nullptr);
    if (file_ == INVALID_HANDLE_VALUE) {
      return false;
    }
    put("# GraceUI's own log, copied by grace-spike.dll: t (the report's clock, ms), n (the line's number), the line\n");
    return true;
  }
  void copy(const Counters& counters) {
    if (file_ == INVALID_HANDLE_VALUE || counters.log_count == nullptr || counters.log_number == nullptr) {
      return;
    }
    const std::uint64_t count = counters.log_count();
    for (; next_ < count; ++next_) {
      char text[200] = {};
      const std::uint32_t length = counters.log_number(next_, text, sizeof text);
      std::string line = "t=" + std::to_string(now_ms()) + " n=" + std::to_string(next_) + " ";
      if (length == 0) {
        line += "(overwritten before it was copied)";
      }
      for (std::uint32_t i = 0; i < length && i < sizeof text; ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        line += c >= 0x20 && c < 0x7F ? static_cast<char>(c) : '?';
      }
      put(line + "\n");
    }
  }

 private:
  void put(const std::string& text) const {
    DWORD written = 0;
    WriteFile(file_, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
  }
  HANDLE file_ = INVALID_HANDLE_VALUE;
  std::uint64_t next_ = 0;
};

void write_state(const Report& report, const Counters& counters) {
  const GraceUiTestState s = counters.read_state();
  const GraceUiTestInput in = counters.read_input();
  const GraceUiTestMenu menu = counters.read_menu();
  const CostSummary cost = costs_of(counters.costs);
  const CostSummary menu_cost = costs_of(counters.menu_costs);
  const CostSummary panel_cost = costs_of(counters.panel_costs);
  std::uint64_t standin_presents = 0;
  const char* standin = standin_word(standin_presents);
  DWORD handles = 0;
  GetProcessHandleCount(GetCurrentProcess(), &handles);
  PROCESS_MEMORY_COUNTERS_EX memory{};
  memory.cb = sizeof memory;
  // SAFETY: PROCESS_MEMORY_COUNTERS_EX begins with PROCESS_MEMORY_COUNTERS, and cb says which it is.
  GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof memory);
  Line line("state");
  line.word("host", host_word(s.host))
      .num("install_runs", s.hook_install_runs)
      .num("init_step", counters.init_step != nullptr ? counters.init_step() : 0)
      .num("frame_step", counters.frame_step != nullptr ? counters.frame_step() : 0)
      .num("init_threads", s.init_threads_started)
      .num("hooks", s.hooks_installed)
      .num("dinput_hooks", in.dinput_hooks)
      .num("xinput_hooks", in.xinput_hooks)
      .num("window_filter", in.window_filter)
      .num("bound", s.bound)
      .num("binds", s.binds)
      .word("queue", queue_word(s.queue_method))
      .num("presents", s.presents)
      .num("frames_drawn", s.frames_drawn)
      .num("frames_skipped", s.frames_skipped_busy)
      .num("render_off", s.render_off)
      .num("input_off", in.input_off)
      .num("allocations", s.allocations)
      .num("frees", s.frees)
      .num("consumers", s.consumers)
      .num("notices", s.notices)
      .num("panels_shown", s.panels_shown)
      .num("lists_submitted", s.lists_submitted)
      .num("lists_refused", s.lists_refused)
      .num("textures", s.textures)
      .num("texture_uploads", s.texture_uploads)
      .nums("atlas", {s.atlas_width, s.atlas_height})
      .num("atlas_generation", s.atlas_generation)
      .num("resizes", s.resizes)
      // D322: the back buffer's DXGI_FORMAT, the display's colour space and the path GraceUI draws by, so that a run
      // with the game's HDR option off and on says which the game uses.
      .num("buffer_format", s.buffer_format)
      .word("display", display_word(s.display_space))
      .word("hdr", hdr_word(s.hdr_path))
      .num("paper_white", s.paper_white_nits)
      .num("hdr_composites", s.hdr_composites)
      .num("passed_through", s.passed_through)
      .word("prologue", prologue_word(s.present_prologue))
      .word("holder", holder_word(in.holder_kind))
      .num("closes", in.closes)
      .word("last_close", close_word(in.last_close_reason))
      .nums("passed", {in.passed_presses, in.passed_releases, in.passed_characters, in.passed_mouse, in.passed_raw})
      .nums("masked_held", {in.masked_keyboard_held, in.masked_mouse_held, in.masked_pad_held})
      .nums("masked_free", {in.masked_keyboard_free, in.masked_mouse_free, in.masked_pad_free})
      .num("chars_seen", in.chars_seen)
      // D238: the game's window now (foreground, active, focus) and its focus messages (gained, lost, the app on, off);
      // the presses that reached the game with no holder (DirectInput keys, buttons; window keys, buttons).
      .nums("window_focus", {in.foreground, in.active, in.has_focus, in.focus_gained, in.focus_lost, in.app_active,
                             in.app_inactive})
      .nums("free_downs", {in.free_dinput_keys, in.free_dinput_buttons, in.free_window_keys, in.free_window_buttons})
      // D339: each holder kind's closes by way out, GRACEUI_TEST_CLOSED_*'s order from released (1) to page_key (9).
      .nums("menu_closes", {in.menu_closes[1], in.menu_closes[2], in.menu_closes[3], in.menu_closes[4],
                            in.menu_closes[5], in.menu_closes[6], in.menu_closes[7], in.menu_closes[8],
                            in.menu_closes[9]})
      .nums("panel_closes", {in.panel_closes[1], in.panel_closes[2], in.panel_closes[3], in.panel_closes[4],
                             in.panel_closes[5], in.panel_closes[6], in.panel_closes[7], in.panel_closes[8],
                             in.panel_closes[9]})
      // D239: the input detours' longest calls (us: window, DirectInput, XInput) and their calls over 2 ms and 8 ms;
      // the longest gaps between a thread's DirectInput reads (ms: keyboard, mouse) and those over 100 ms; the guard's
      // longest time inside a detour (us).
      .nums("stall_max_us", {in.window_max_us, in.dinput_max_us, in.xinput_max_us})
      .nums("stalls_over", {in.window_over_2ms, in.dinput_over_2ms, in.xinput_over_2ms, in.window_over_8ms,
                            in.dinput_over_8ms, in.xinput_over_8ms})
      .nums("poll_gaps", {in.keyboard_gap_max_ms, in.mouse_gap_max_ms, in.keyboard_gaps_over_100ms,
                          in.mouse_gaps_over_100ms})
      .num("guard_in_detour_us", in.guard_in_detour_max_us)
      .num("menu_open", menu.open)
      .num("menu_scale_x100", static_cast<std::uint64_t>(menu.scale * 100.0f + 0.5f))
      .num("ui_scale_x100", counters.ui_scale_x100())
      .word("eldennet", present(L"eldennet.dll"))
      .word("standin", standin)
      .num("standin_presents", standin_presents)
      .num("handles", handles)
      .num("private_kb", memory.PrivateUsage / 1024)
      .num("cost_frames", cost.frames)
      .num("own_p50_us", cost.own_p50_us)
      .num("own_p99_us", cost.own_p99_us)
      .num("detour_p99_us", cost.detour_p99_us);
  if (counters.menu_costs != nullptr) {
    // D338: U4's menu-open budget, over the newest frames that drew the menu, with the back buffer's size and whether
    // Steam says this is a Steam Deck, whose budget is its own.
    line.num("menu_cost_frames", menu_cost.frames)
        .num("menu_own_p50_us", menu_cost.own_p50_us)
        .num("menu_own_p99_us", menu_cost.own_p99_us)
        .nums("buffer_size", {s.buffer_width, s.buffer_height})
        .word("steam_deck", s.steam_deck == GRACEUI_TEST_DECK_YES  ? "yes"
                            : s.steam_deck == GRACEUI_TEST_DECK_NO ? "no"
                                                                   : "unknown");
  }
  if (counters.panel_costs != nullptr) {
    // D340: U4's menu-closed budget, all panels together, over the newest frames that drew a mod's panel (EldenNet's
    // F11 view, the typing test) with the menu not drawn.
    line.num("panel_cost_frames", panel_cost.frames)
        .num("panel_own_p50_us", panel_cost.own_p50_us)
        .num("panel_own_p99_us", panel_cost.own_p99_us);
  }
  // D342: §8's first frames after F5: how many times the menu opened, and GraceUI's own work at its worst over the
  // first five frames of each. A test build before 0.2.121 fills a shorter state and leaves them 0, and gives back the
  // size this one asked with (D320), so the reader tells the two apart by the header's version (D346).
  line.num("menu_openings", s.menu_openings).num("menu_opening_max_us", s.menu_opening_max_us);
  if (counters.heap_guard != nullptr) {
    GraceUiTestHeapGuard guard{};
    guard.size = sizeof guard;
    if (counters.heap_guard(&guard) != 0) {
      // D235: live blocks and bytes, kept after their free, damaged, whole checks and breaches (0s when not read).
      line.nums("heap", {guard.live_blocks, guard.live_bytes, guard.quarantined_blocks, guard.damaged_blocks,
                         guard.checks, guard.breaches})
          .nums("heap_check_us", {guard.check_last_us, guard.check_max_us})  // D239
          .num("heap_read", guard.stats_read)
          .word("heap_breach", breach_word(guard.breach.breach));
    }
  }
  report.write(line);
}

// ---- The typing test's panel: a few lines drawn by its own headless Dear ImGui (no backend, invariant 16).

// The field's text: on screen only, never in the report; emptied at each test's start.
char g_typed[256] = {};

// `fed`, if given, gains the characters its Dear ImGui took at this frame (what feed gave it, D176).
void build(graceui::imgui::DrawList& list, std::uint32_t seconds_left, std::uint32_t characters, bool field,
           bool focus_field, std::uint32_t* fed = nullptr) {
  constexpr float kWidth = GRACE_SPIKE_WIDTH;
  constexpr float kHeight = GRACE_SPIKE_HEIGHT;
  ImGuiIO& io = ImGui::GetIO();
  io.DisplaySize = ImVec2(kWidth, kHeight);
  io.DeltaTime = 1.0f / 30.0f;
  ImGui::NewFrame();
  if (fed != nullptr) {
    *fed += static_cast<std::uint32_t>(io.InputQueueCharacters.Size);
  }
  ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
  ImGui::SetNextWindowSize(ImVec2(kWidth, kHeight));
  ImGui::Begin("grace-spike", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                   (field ? 0 : ImGuiWindowFlags_NoInputs));
  ImGui::TextUnformatted("Typing test: type anything, W, A, S and D among it.");
  ImGui::TextUnformatted("The Tarnished should not move. Hold Esc for a second to stop early.");
  ImGui::Separator();
  ImGui::Text("Seconds left: %u", seconds_left);
  ImGui::Text("Characters counted: %u", characters);
  if (field) {
    if (focus_field) {
      ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputText("##typed", g_typed, sizeof g_typed);
  }
  ImGui::End();
  ImGui::Render();
  list.build(*ImGui::GetDrawData(), kWidth, kHeight);
}

struct Typing {
  bool on = false;
  bool events = false;  // it asked for its holder's events (GraceUI 0.2.1, D176)
  bool focus = false;   // its field takes the keyboard focus at the next frame
  std::int64_t started = 0;
  GraceUiTestInput base{};
  std::uint32_t received[4] = {};  // what its panel received: characters, keys, pointer events, pad events
  std::uint32_t dropped = 0;
  std::uint32_t ended = 0;  // INPUT_ENDED's why; 0 before it came
  std::uint32_t imgui_chars = 0;  // the characters its Dear ImGui took from what feed gave it
};

// One event of its holder's, fed to its Dear ImGui and counted.
void take(Typing& typing, const GraceUiEvent& event) {
  if (!graceui::imgui::feed(ImGui::GetIO(), event)) {
    return;
  }
  typing.dropped += event.dropped;
  switch (event.kind) {
    case GRACEUI_EVENT_CHARACTER: ++typing.received[0]; break;
    case GRACEUI_EVENT_KEY: ++typing.received[1]; break;
    case GRACEUI_EVENT_POINTER: ++typing.received[2]; break;
    case GRACEUI_EVENT_PAD: ++typing.received[3]; break;
    case GRACEUI_EVENT_INPUT_ENDED: typing.ended = event.why; break;
    default: break;
  }
}

std::uint32_t delta(std::uint32_t now, std::uint32_t base) { return now >= base ? now - base : 0; }

void write_typing(const Report& report, const Counters& counters, const Typing& typing, std::uint32_t target_ms) {
  const GraceUiTestInput in = counters.read_input();
  const GraceUiTestInput& b = typing.base;
  Line line("typing");
  line.num("started", static_cast<std::uint64_t>(typing.started))
      .num("held_ms", static_cast<std::uint64_t>(now_ms() - typing.started))
      .num("target_ms", target_ms)
      .num("chars", delta(in.chars_seen, b.chars_seen))
      .word("end", in.holder_kind == GRACEUI_TEST_KIND_PANEL ? "held" : close_word(in.last_close_reason))
      .nums("passed", {delta(in.passed_presses, b.passed_presses), delta(in.passed_releases, b.passed_releases),
                       delta(in.passed_characters, b.passed_characters), delta(in.passed_mouse, b.passed_mouse),
                       delta(in.passed_raw, b.passed_raw)})
      .nums("masked_held", {delta(in.masked_keyboard_held, b.masked_keyboard_held),
                            delta(in.masked_mouse_held, b.masked_mouse_held),
                            delta(in.masked_pad_held, b.masked_pad_held)});
  if (typing.events) {
    line.nums("received", {typing.received[0], typing.received[1], typing.received[2], typing.received[3]})
        .num("dropped", typing.dropped)
        .num("imgui_chars", typing.imgui_chars)
        .word("end_event", typing.ended == 0 ? "none" : close_word(typing.ended));
  }
  report.write(line);
}

// ---- The window test (G46): a window in GraceUI's desktop, its content drawn by a second headless Dear ImGui context
// over the typing test's atlas. What it counts covers one opening, from the grant to its close.

struct WindowTest {
  std::uint64_t panel = 0;
  ImGuiContext* context = nullptr;
  graceui::imgui::DrawList list;
  bool open = false;
  float width = GRACE_SPIKE_WINDOW_WIDTH;  // its content's size, as GraceUI last told it
  float height = GRACE_SPIKE_WINDOW_HEIGHT;
  std::int64_t opened = 0;
  GraceUiTestInput base{};
  std::uint32_t layout = 0;    // the desktop's at the opening: 0 full screen, 1 windowed
  bool windowed_seen = false;  // the windowed layout at any look while it was open
  float at_x = -1.0f;          // its content's place at the last look
  float at_y = -1.0f;
  std::uint32_t moves = 0;      // looks at which its place had changed
  std::uint32_t outside = 0;    // looks at which its frame was not wholly inside GraceUI's area
  std::uint32_t resizes = 0;    // GRACEUI_WINDOW_RESIZED
  std::uint32_t focused = 0;    // GRACEUI_WINDOW_FOCUSED
  std::uint32_t unfocused = 0;  // GRACEUI_WINDOW_UNFOCUSED
  std::uint32_t presses = 0;    // pointer presses in its content: the mouse's, or the pad pointer's A
  std::uint32_t keys = 0;       // key presses while it had the focus
  std::uint32_t pads = 0;       // the pad's button presses while it had the focus
  std::uint32_t clicks = 0;     // its button's clicks, as its Dear ImGui saw them
  std::uint32_t why = 0;        // GRACEUI_WINDOW_CLOSED's why; 0 before it came
};

// Its counts begun afresh at an opening; its panel, context, list and size kept.
void begin_window(WindowTest& w, const Counters& counters) {
  const GraceUiTestDesktop desk = counters.read_desktop();
  w.open = true;
  w.opened = now_ms();
  w.base = counters.read_input();
  w.layout = desk.layout;
  w.windowed_seen = desk.layout == 1;
  w.at_x = -1.0f;
  w.at_y = -1.0f;
  w.moves = w.outside = w.resizes = w.focused = w.unfocused = 0;
  w.presses = w.keys = w.pads = w.clicks = w.why = 0;
}

// One frame of its content, in its content's pixels: the button first, at Dear ImGui's padding (grace_spike.h).
void build_window(WindowTest& w) {
  ImGuiContext* const before = ImGui::GetCurrentContext();
  ImGui::SetCurrentContext(w.context);
  ImGuiIO& io = ImGui::GetIO();
  io.DisplaySize = ImVec2(w.width, w.height);
  io.DeltaTime = 1.0f / 30.0f;
  ImGui::NewFrame();
  ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
  ImGui::SetNextWindowSize(ImVec2(w.width, w.height));
  ImGui::Begin("grace-spike-window", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
  if (ImGui::Button("Press me")) {
    ++w.clicks;
  }
  ImGui::SameLine();
  ImGui::Text("Presses counted: %u", w.clicks);
  ImGui::Separator();
  ImGui::TextWrapped("Window test: drag the title bar to move this window, and its bottom-right corner to resize it. "
                     "Press the button, then close the window with its X or Escape.");
  ImGui::TextWrapped("With a pad: View with RB or LB moves the focus between the menu and this window. With Pad "
                     "pointer on (GraceUI > Menu), the left stick moves the pointer and A presses.");
  ImGui::Text("Size: %.0f x %.0f", w.width, w.height);
  ImGui::End();
  ImGui::Render();
  w.list.build(*ImGui::GetDrawData(), w.width, w.height);
  ImGui::SetCurrentContext(before);
}

// One of its events: counted, and fed to its own Dear ImGui.
void take_window(WindowTest& w, const GraceUiEvent& event) {
  switch (event.kind) {
    case GRACEUI_EVENT_WINDOW:
      switch (event.window_event) {
        case GRACEUI_WINDOW_OPENED:
        case GRACEUI_WINDOW_RESIZED:
          w.resizes += event.window_event == GRACEUI_WINDOW_RESIZED ? 1u : 0u;
          w.width = event.window_width;
          w.height = event.window_height;
          break;
        case GRACEUI_WINDOW_FOCUSED: ++w.focused; break;
        case GRACEUI_WINDOW_UNFOCUSED: ++w.unfocused; break;
        case GRACEUI_WINDOW_CLOSED: w.why = event.window_why; break;
        default: break;
      }
      break;
    case GRACEUI_EVENT_POINTER: w.presses += event.button_event != 0 && event.pressed != 0 ? 1u : 0u; break;
    case GRACEUI_EVENT_KEY: w.keys += event.pressed != 0 && event.repeat == 0 ? 1u : 0u; break;
    case GRACEUI_EVENT_PAD: w.pads += event.pressed != 0 ? 1u : 0u; break;
    default: break;
  }
  ImGuiContext* const before = ImGui::GetCurrentContext();
  ImGui::SetCurrentContext(w.context);
  graceui::imgui::feed(ImGui::GetIO(), event);
  ImGui::SetCurrentContext(before);
}

// Where it is drawn now, against GraceUI's area: a move counted when its place changed since the last look.
void look_at_window(WindowTest& w, const Counters& counters) {
  float at[8] = {};
  if (counters.window == nullptr || counters.window(w.panel, at) == 0) {
    return;
  }
  const GraceUiTestDesktop desk = counters.read_desktop();
  w.windowed_seen = w.windowed_seen || desk.layout == 1;
  const bool inside = at[0] >= desk.area[0] - 1.0f && at[1] >= desk.area[1] - 1.0f &&
                      at[0] + at[2] <= desk.area[0] + desk.area[2] + 1.0f &&
                      at[1] + at[3] <= desk.area[1] + desk.area[3] + 1.0f;
  w.outside += inside ? 0u : 1u;
  if (w.at_x >= 0.0f && (std::fabs(at[4] - w.at_x) >= 0.5f || std::fabs(at[5] - w.at_y) >= 0.5f)) {
    ++w.moves;
  }
  w.at_x = at[4];
  w.at_y = at[5];
}

const char* window_why_word(std::uint32_t why) {
  switch (why) {
    case GRACEUI_WINDOW_BY_CLOSE_BUTTON: return "close_button";
    case GRACEUI_WINDOW_BY_ESCAPE: return "escape";
    case GRACEUI_WINDOW_BY_DESKTOP: return "desktop";
    case GRACEUI_WINDOW_BY_DANGER: return "danger";
    case GRACEUI_WINDOW_BY_MOD: return "mod";
    default: return "none";
  }
}

void write_window(const Report& report, const Counters& counters, const WindowTest& w) {
  const GraceUiTestInput in = counters.read_input();
  const GraceUiTestInput& b = w.base;
  Line line("window");
  line.num("held_ms", static_cast<std::uint64_t>(now_ms() - w.opened))
      .word("layout", w.layout == 1 ? "windowed" : "full")
      .word("windowed_seen", w.windowed_seen ? "yes" : "no")
      .word("end", window_why_word(w.why))
      .num("moves", w.moves)
      .num("resizes", w.resizes)
      .nums("size", {static_cast<std::uint64_t>(w.width + 0.5f), static_cast<std::uint64_t>(w.height + 0.5f)})
      .num("outside", w.outside)
      .nums("focus", {w.focused, w.unfocused})
      .nums("received", {w.presses, w.keys, w.pads})
      .num("clicks", w.clicks)
      .nums("passed", {delta(in.passed_presses, b.passed_presses), delta(in.passed_releases, b.passed_releases),
                       delta(in.passed_characters, b.passed_characters), delta(in.passed_mouse, b.passed_mouse),
                       delta(in.passed_raw, b.passed_raw)})
      .num("places", counters.read_desktop().places);
  report.write(line);
}

DWORD WINAPI spike_worker(LPVOID) {
  wchar_t folder[MAX_PATH] = {};
  const DWORD length = GetEnvironmentVariableW(GRACE_SPIKE_DIR_VARIABLE, folder, MAX_PATH);
  if (length == 0 || length >= MAX_PATH) {
    return 0;  // not a spike run: nothing at all
  }
  Report report;
  if (!report.open(folder)) {
    return 0;
  }
  start_fault_recorder(folder, report.handle());  // D231
  const std::uint32_t typing_ms = environment_ms(L"GRACE_SPIKE_TYPING_MS", GRACE_SPIKE_TYPING_MS, 1000, 600000);
  const std::uint32_t state_ms = environment_ms(L"GRACE_SPIKE_STATE_MS", GRACE_SPIKE_STATE_MS, 200, 60000);

  // GraceUI, found without loading it: by name, every 50 ms, for up to ten minutes.
  HMODULE graceui = nullptr;
  for (int i = 0; i < 12000 && (graceui = GetModuleHandleW(L"graceui.dll")) == nullptr; ++i) {
    Sleep(50);
    if (i % 20 == 19) {
      refresh_modules();  // once a second while it waits (D231)
    }
  }
  refresh_modules();
  const char* eldennet_at_find = present(L"eldennet.dll");
  GraceUiSysFound found{};
  found.size = sizeof found;
  const graceui::Api api = graceui != nullptr ? graceui::Api::find(0, 10000, &found) : graceui::Api();
  Counters counters;
  graceui::Mod mod;
  mod.id = GRACE_SPIKE_ID;
  mod.name = GRACE_SPIKE_NAME;
  mod.version = GRACEUI_VERSION_PACK(1, 0, 0);
  mod.floor = GRACEUI_VERSION_PACK(0, 2, 0);
  mod.caps = "notices panels input hotkeys holder-events windows";
  GraceUiConnectAnswer answer{};
  const GraceUiStatus connected = api ? api.connect(mod, answer) : GRACEUI_REFUSED;
  const bool test_build = api && counters.bind(found.module);
  if (test_build) {
    g_fault_frame_step.store(counters.frame_step, std::memory_order_release);  // D231
    g_fault_heap_guard.store(counters.heap_guard, std::memory_order_release);  // D235
  }
  std::uint64_t standin_presents = 0;
  Line header("header");
  header.word("spike", spike_word(folder))
      .nums("graceui", {GRACEUI_VERSION_MAJOR(found.version), GRACEUI_VERSION_MINOR(found.version),
                        GRACEUI_VERSION_PATCH(found.version)})
      .num("abi_minor", answer.abi_minor)
      .word("found", !api ? "absent" : found.how == GRACEUI_SYS_BY_NAME ? "by_name" : "by_scan")
      .word("build", test_build ? "test" : "release")
      .word("eldennet_at_find", eldennet_at_find)
      .word("steam_overlay", GetModuleHandleW(L"GameOverlayRenderer64.dll") != nullptr ? "loaded" : "absent")
      .word("standin", standin_word(standin_presents))
      .word("connect", api ? connect_word(connected) : "absent")
      .word("windows", api && api.has_cap(GRACEUI_CAP_WINDOWS) ? "yes" : "no")
      .num("typing_ms", typing_ms)
      .num("state_ms", state_ms);
  report.write(header);
  if (!api || !test_build) {
    return 0;  // nothing to read: the report says why
  }
  const bool drawing = connected == GRACEUI_OK;
  const GraceUiConsumer me = answer.consumer;

  // The typing test: its hotkey, its panel and its Dear ImGui, made in its registration window.
  std::uint32_t hotkey = 0;
  std::uint64_t panel = 0;
  graceui::imgui::DrawList list;
  bool can_type = false;
  // The window test (G46): its hotkey, its window, and its own Dear ImGui over the typing test's atlas.
  const bool windows = drawing && api.has_cap(GRACEUI_CAP_WINDOWS);
  std::uint32_t window_hotkey = 0;
  WindowTest window_test;
  bool can_window = false;
  if (drawing) {
    api.notice(me, windows ? GRACE_SPIKE_BANNER_WINDOWS : GRACE_SPIKE_BANNER, GRACEUI_TONE_NORMAL,
               GRACE_SPIKE_BANNER_KEY, 0);
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    graceui::imgui::prepare(io);
    io.Fonts->AddFontDefaultBitmap();
    if (windows) {
      ImGuiContext* const typing_context = ImGui::GetCurrentContext();
      window_test.context = ImGui::CreateContext(io.Fonts);  // the typing test's atlas, registered once below
      ImGui::SetCurrentContext(window_test.context);
      graceui::imgui::prepare(ImGui::GetIO());
      ImGui::SetCurrentContext(typing_context);
    }
    GraceUiPanelDesc desc{};
    desc.size = sizeof desc;
    desc.layer = GRACEUI_LAYER_PANEL;
    desc.anchor = GRACEUI_ANCHOR_CENTRE;
    desc.flags = GRACEUI_PANEL_TAKES_INPUT;
    desc.width = GRACE_SPIKE_WIDTH;
    desc.height = GRACE_SPIKE_HEIGHT;
    const GraceUiStatus bound = api.register_hotkey(me, GRACE_SPIKE_ACTION, "Open the typing test", GRACE_SPIKE_KEY,
                                                    0, hotkey);
    const bool atlas = graceui::imgui::register_atlas(api, me, io) != 0;
    can_type = atlas && api.create_panel(me, desc, panel) == GRACEUI_OK &&
               (bound == GRACEUI_OK || bound == GRACEUI_UNBOUND);
    report.write(Line("typing_ready").word("hotkey", bound == GRACEUI_OK        ? "bound"
                                                     : bound == GRACEUI_UNBOUND ? "unbound"
                                                                                : "refused")
                                     .word("panel", can_type ? "made" : "refused"));
    if (windows) {
      const GraceUiStatus window_bound = api.register_hotkey(me, GRACE_SPIKE_WINDOW_ACTION, "Open the window test",
                                                             GRACE_SPIKE_WINDOW_KEY, 0, window_hotkey);
      GraceUiWindowDesc window_desc{};
      window_desc.size = sizeof window_desc;
      window_desc.flags = GRACEUI_WINDOW_RESIZABLE;
      window_desc.title = GRACE_SPIKE_WINDOW_TITLE;
      window_desc.title_length = sizeof GRACE_SPIKE_WINDOW_TITLE - 1;
      window_desc.key = GRACE_SPIKE_WINDOW_KEYNAME;
      window_desc.key_length = sizeof GRACE_SPIKE_WINDOW_KEYNAME - 1;
      window_desc.width = GRACE_SPIKE_WINDOW_WIDTH;
      window_desc.height = GRACE_SPIKE_WINDOW_HEIGHT;
      window_desc.min_width = 320;
      window_desc.min_height = 180;
      window_desc.anchor = GRACEUI_ANCHOR_CENTRE;
      const bool made = atlas && api.create_window(me, window_desc, window_test.panel) == GRACEUI_OK;
      if (made) {
        build_window(window_test);  // its first list before it can open, so that it never shows empty
        api.submit(me, window_test.panel, window_test.list.view());
      }
      can_window = made && (window_bound == GRACEUI_OK || window_bound == GRACEUI_UNBOUND);
      report.write(Line("window_ready").word("hotkey", window_bound == GRACEUI_OK        ? "bound"
                                                       : window_bound == GRACEUI_UNBOUND ? "unbound"
                                                                                         : "refused")
                                       .word("window", made ? "made" : "refused"));
    }
  }

  LogCopy log_copy;
  log_copy.open(folder);
  Typing typing;
  std::int64_t next_state = now_ms();
  std::uint32_t last_step = 0;  // GraceUI's frame step as last written (D230)
  std::uint32_t last_format = 0;  // and the back buffer's format and GraceUI's HDR path (D322)
  std::uint32_t last_path = 0;
  std::int64_t modules_read = now_ms();
  for (;;) {
    GraceUiEvent event{};
    while (drawing && api.poll(me, event) == GRACEUI_OK && event.kind != GRACEUI_EVENT_NONE) {
      if (event.panel_id != 0 && event.panel_id == window_test.panel) {
        take_window(window_test, event);  // the window's own: never the typing test's
        if (event.kind == GRACEUI_EVENT_WINDOW && event.window_event == GRACEUI_WINDOW_CLOSED && window_test.open) {
          write_window(report, counters, window_test);
          window_test.open = false;
        }
        continue;
      }
      if (event.kind == GRACEUI_EVENT_HOTKEY && event.hotkey_id == window_hotkey && can_window) {
        // Opened in front with the focus, the desktop with it; already open, brought there. Counted from its opening.
        GraceUiInputAnswer opened{};
        api.open_window(me, window_test.panel, opened);
        if (opened.answer == GRACEUI_INPUT_GRANTED && !window_test.open) {
          begin_window(window_test, counters);
        } else if (opened.answer != GRACEUI_INPUT_GRANTED) {
          report.write(Line("window_refused").word("answer", opened.answer == GRACEUI_INPUT_REFUSED ? "refused"
                                                                                                   : "not_now"));
        }
        continue;
      }
      if (typing.on) {
        take(typing, event);
      }
      if (event.kind == GRACEUI_EVENT_HOTKEY && event.hotkey_id == hotkey && can_type && !typing.on) {
        const bool events = api.has_cap(GRACEUI_CAP_HOLDER_EVENTS);
        g_typed[0] = '\0';
        build(list, typing_ms / 1000, 0, events, false);
        api.submit(me, panel, list.view());
        api.show_panel(me, panel);
        GraceUiInputRequest request{};
        request.size = sizeof request;
        request.kind = GRACEUI_HOLDER_PANEL;
        request.wants = GRACEUI_WANT_KEYBOARD | GRACEUI_WANT_PAD;  // the mouse stays the game's, as the chat box's
        request.panel = panel;
        request.flags = events ? GRACEUI_INPUT_EVENTS : 0u;
        GraceUiInputAnswer granted{};
        granted.size = sizeof granted;
        api.request_input(me, request, granted);
        if (granted.answer == GRACEUI_INPUT_GRANTED) {
          typing = Typing{};
          typing.on = true;
          typing.events = events;
          typing.focus = events;
          typing.started = now_ms();
          typing.base = counters.read_input();
        } else {
          api.hide_panel(me, panel);
          report.write(Line("typing_refused").word("answer", granted.answer == GRACEUI_INPUT_REFUSED ? "refused"
                                                                                                    : "not_now"));
        }
      }
    }
    if (typing.on) {
      const GraceUiTestInput in = counters.read_input();
      const std::int64_t held = now_ms() - typing.started;
      const bool still_ours = in.holder_kind == GRACEUI_TEST_KIND_PANEL;
      if (!still_ours || held >= static_cast<std::int64_t>(typing_ms)) {
        if (still_ours) {
          api.release_input(me);  // its time is up: given back through the one close routine
          Sleep(50);
        }
        // Its end comes last, after what it has not yet taken (discarded): taken here, for the report.
        for (int waited = 0; typing.events && typing.ended == 0 && waited < 500; waited += 10) {
          GraceUiEvent rest{};
          while (api.poll(me, rest) == GRACEUI_OK && rest.kind != GRACEUI_EVENT_NONE) {
            take(typing, rest);
          }
          if (typing.ended == 0) {
            Sleep(10);
          }
        }
        write_typing(report, counters, typing, typing_ms);
        api.hide_panel(me, panel);
        typing.on = false;
      } else {
        const std::uint32_t left = static_cast<std::uint32_t>((static_cast<std::int64_t>(typing_ms) - held) / 1000);
        build(list, left, delta(in.chars_seen, typing.base.chars_seen), typing.events, typing.focus,
              &typing.imgui_chars);
        typing.focus = false;
        if (!list.empty()) {
          api.submit(me, panel, list.view());
        }
      }
    }
    if (window_test.open) {
      look_at_window(window_test, counters);
      build_window(window_test);
      if (!window_test.list.empty()) {
        api.submit(me, window_test.panel, window_test.list.view());
      }
    }
    log_copy.copy(counters);
    if (now_ms() - modules_read >= 500) {
      refresh_modules();  // the table the fault recorder reads, twice a second (D231)
      modules_read = now_ms();
    }
    // A state line at each of GraceUI's first-frame steps as well as on the clock (D230): a game that falls in them
    // leaves the last step it reached, within this loop's 50 ms. Likewise at each new back buffer format or HDR path
    // (D322): the game's HDR option switched shows at once.
    const std::uint32_t step = counters.frame_step != nullptr ? counters.frame_step() : 0;
    const GraceUiTestState buffers = counters.read_state();
    if (now_ms() >= next_state || step != last_step || buffers.buffer_format != last_format ||
        buffers.hdr_path != last_path) {
      write_state(report, counters);
      last_step = step;
      last_format = buffers.buffer_format;
      last_path = buffers.hdr_path;
      next_state = now_ms() + state_ms;
    }
    Sleep(typing.on || window_test.open ? 33 : 50);  // while a test is open, a frame of its own about 30 times a second
  }
}

}  // namespace

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID) {
  if (reason == DLL_PROCESS_ATTACH) {
    DisableThreadLibraryCalls(module);
    const HANDLE thread = CreateThread(nullptr, 0, &spike_worker, nullptr, 0, nullptr);  // runs once the loader is done
    if (thread != nullptr) {
      CloseHandle(thread);
    }
  }
  return TRUE;
}
