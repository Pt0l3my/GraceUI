// hooks_lead.cpp: where a function's code leads, and which DLLs stand near the frame (hooks_lead.h).
//
// SAFETY: code addresses are taken as numbers and read only where VirtualQuery has just found them readable, as MinHook
// itself reads the code it patches; a module's handle is its base address; and a module's version is read from its own
// resources, within the size the loader gives for them. Nothing here writes.
#include "hooks_lead.h"

#define PSAPI_VERSION 2  // EnumProcessModules as kernel32's K32EnumProcessModules: no psapi.dll
#include <psapi.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <string_view>
#include <vector>

#include "log.h"

namespace grace::host::lead {
namespace {

static_assert(sizeof(void*) == 8, "the jumps followed are x64's");

// Whether `size` bytes from `at` are committed and readable now, across regions if need be (D240).
bool readable(std::uintptr_t at, std::size_t size) noexcept {
  constexpr DWORD kReadable = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ |
                              PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
  while (size > 0) {
    MEMORY_BASIC_INFORMATION info{};
    // SAFETY: VirtualQuery takes any address and only describes the region that holds it.
    if (VirtualQuery(reinterpret_cast<const void*>(at), &info, sizeof info) != sizeof info ||
        info.State != MEM_COMMIT || (info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0 ||
        (info.Protect & kReadable) == 0) {
      return false;
    }
    // SAFETY: the region's base as a number, for the arithmetic of its end only.
    const std::uintptr_t end = reinterpret_cast<std::uintptr_t>(info.BaseAddress) + info.RegionSize;
    const std::size_t here = end - at < size ? end - at : size;
    at += here;
    size -= here;
  }
  return true;
}

template <typename T>
T read_at(std::uintptr_t at) noexcept {
  T value{};
  // SAFETY: `at` was found readable for these bytes just before; code is read as MinHook itself reads it.
  std::memcpy(&value, reinterpret_cast<const void*>(at), sizeof value);
  return value;
}

HMODULE handle_of(std::uintptr_t at) noexcept {
  HMODULE module = nullptr;
  // SAFETY: GetModuleHandleExW's FROM_ADDRESS form takes the address in its name argument's type, and only finds the
  // module by it.
  if (at == 0 || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                     reinterpret_cast<LPCWSTR>(at), &module)) {
    return nullptr;
  }
  return module;
}

constexpr DWORD kPathUnits = 1024;

const wchar_t* base_name(const wchar_t* path) noexcept {
  const wchar_t* name = path;
  for (const wchar_t* p = path; *p != L'\0'; ++p) {
    name = *p == L'\\' || *p == L'/' ? p + 1 : name;
  }
  return name;
}

bool same_text(const wchar_t* a, int a_units, const wchar_t* b, int b_units) noexcept {
  return CompareStringOrdinal(a, a_units, b, b_units, TRUE) == CSTR_EQUAL;
}

// Whether the file `path` lies in `folder` or below it; `folder` ends without a slash.
bool below(const wchar_t* path, const wchar_t* folder) noexcept {
  const int length = static_cast<int>(std::wcslen(folder));
  return length > 0 && static_cast<int>(std::wcslen(path)) > length && (path[length] == L'\\' || path[length] == L'/') &&
         same_text(path, length, folder, length);
}

bool path_of(HMODULE module, wchar_t (&path)[kPathUnits]) noexcept {
  const DWORD length = GetModuleFileNameW(module, path, kPathUnits);
  return length != 0 && length < kPathUnits;
}

// The module an address lies in, kept loaded for as long as this lives; none if nothing is loaded there.
class Held {
 public:
  explicit Held(LPCWSTR address) noexcept {
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, address, &module_)) {
      module_ = nullptr;
    }
  }
  ~Held() {
    if (module_ != nullptr) {
      FreeLibrary(module_);
    }
  }
  Held(const Held&) = delete;
  Held& operator=(const Held&) = delete;
  HMODULE module() const noexcept { return module_; }

 private:
  HMODULE module_ = nullptr;
};

// Windows' own, for a Direct3D function: a file of the system's folder, or the Direct3D 12 runtime's core DLL.
bool windows_own(std::uintptr_t module) noexcept {
  wchar_t path[kPathUnits];
  // SAFETY: a module's handle is its base address, which module_of answered as a number.
  if (module == 0 || !path_of(reinterpret_cast<HMODULE>(module), path)) {
    return false;
  }
  if (same_text(base_name(path), -1, L"D3D12Core.dll", -1)) {
    return true;
  }
  wchar_t system[kPathUnits];
  const UINT length = GetSystemDirectoryW(system, kPathUnits);
  return length != 0 && length < kPathUnits && below(path, system);
}

// ---- The DLLs named in the log.

// By the start of the name: what draws or stands near a frame, reads input, or commonly brings such a thing.
constexpr const wchar_t* kNear[] = {
    L"dxgi.dll", L"d3d12.dll", L"d3d12core.dll", L"d3d11.dll", L"dinput8.dll", L"xinput", L"opengl32.dll",
    // upscalers, frame generation, injectors of effects
    L"erss", L"reshade", L"sl.", L"nvngx", L"libxess", L"libxell", L"amd_fidelityfx", L"ffx_", L"optiscaler", L"dlssg",
    L"dlss-enabler", L"specialk", L"dxvk", L"vulkan-1.dll",
    // overlays
    L"gameoverlayrenderer", L"rtsshooks", L"discordhook", L"eosovh", L"nvspcap", L"graphics-hook", L"fraps", L"overlay",
    // loaders, and the DLLs a loader is named after when it is not Windows' own
    L"modengine", L"lazyloader", L"dwmapi.dll", L"winmm.dll", L"version.dll", L"winhttp.dll"};

bool near_a_frame(const wchar_t* name) noexcept {
  const int length = static_cast<int>(std::wcslen(name));
  for (const wchar_t* start : kNear) {
    const int units = static_cast<int>(std::wcslen(start));
    if (length >= units && same_text(name, units, start, units)) {
      return true;
    }
  }
  return false;
}

// Only worth a line where it is not Windows' own: every process has these.
bool common(const wchar_t* name) noexcept {
  for (const wchar_t* one : {L"dwmapi.dll", L"winmm.dll", L"version.dll", L"winhttp.dll", L"opengl32.dll"}) {
    if (same_text(name, -1, one, -1)) {
      return true;
    }
  }
  return false;
}

// "6.8.0 build 2155", from the module's own version resource; "" if it has none. Never four numbers in a row, which
// the log would take for an address (D348).
void version_of(HMODULE module, char (&out)[48]) noexcept {
  out[0] = '\0';
  const HRSRC found = FindResourceW(module, MAKEINTRESOURCEW(VS_VERSION_INFO), MAKEINTRESOURCEW(16));
  const HGLOBAL loaded = found != nullptr ? LoadResource(module, found) : nullptr;
  const void* data = loaded != nullptr ? LockResource(loaded) : nullptr;
  const DWORD size = found != nullptr ? SizeofResource(module, found) : 0;
  if (data == nullptr || size < sizeof(VS_FIXEDFILEINFO)) {
    return;
  }
  // VS_VERSIONINFO: its header's three words and its key, then, on a 4-byte boundary, the fixed part with its mark.
  const auto* bytes = static_cast<const unsigned char*>(data);
  for (DWORD at = 0; at + sizeof(VS_FIXEDFILEINFO) <= size && at < 256; at += 4) {
    VS_FIXEDFILEINFO info;
    std::memcpy(&info, bytes + at, sizeof info);
    if (info.dwSignature == 0xFEEF04BDu) {
      std::snprintf(out, sizeof out, " %u.%u.%u build %u", HIWORD(info.dwFileVersionMS), LOWORD(info.dwFileVersionMS),
                    HIWORD(info.dwFileVersionLS), LOWORD(info.dwFileVersionLS));
      return;
    }
  }
}

}  // namespace

bool starts_with_jump(const void* target) noexcept {
  // SAFETY: the first 13 bytes of a function's code in a loaded module, read as MinHook itself reads them.
  const auto* b = static_cast<const std::uint8_t*>(target);
  return b[0] == 0xE9 || b[0] == 0xEB ||                                              // jmp rel32, jmp rel8
         (b[0] == 0xFF && b[1] == 0x25) ||                                           // jmp [rip+disp32]
         (b[0] == 0x48 && b[1] == 0xB8 && b[10] == 0xFF && b[11] == 0xE0) ||         // mov rax, imm64; jmp rax
         (b[0] == 0x49 && b[1] == 0xBB && b[10] == 0x41 && b[11] == 0xFF && b[12] == 0xE3) ||  // mov r11; jmp r11
         (b[0] == 0x68 && b[5] == 0xC3);                                             // push imm32; ret
}

std::uintptr_t follow(std::uintptr_t at, std::uintptr_t detour, std::uint32_t& jumps, bool& through) noexcept {
  jumps = 0;
  through = detour != 0 && at == detour;
  for (int step = 0; step < 4 && !through && readable(at, 13); ++step) {
    const auto b0 = read_at<std::uint8_t>(at);
    const auto b1 = read_at<std::uint8_t>(at + 1);
    std::uintptr_t next = 0;
    if (b0 == 0xE9) {  // jmp rel32
      next = at + 5 + static_cast<std::uintptr_t>(static_cast<std::intptr_t>(read_at<std::int32_t>(at + 1)));
    } else if (b0 == 0xEB) {  // jmp rel8: MinHook's short jump to the five bytes above a function too short to patch
      next = at + 2 + static_cast<std::uintptr_t>(static_cast<std::intptr_t>(static_cast<std::int8_t>(b1)));
    } else if (b0 == 0xFF && b1 == 0x25) {  // jmp [rip+disp32]: MinHook's relay, an import's thunk
      const std::uintptr_t slot =
          at + 6 + static_cast<std::uintptr_t>(static_cast<std::intptr_t>(read_at<std::int32_t>(at + 2)));
      if (!readable(slot, 8)) {
        break;
      }
      next = read_at<std::uintptr_t>(slot);
    } else if ((b0 == 0x48 && b1 == 0xB8 && read_at<std::uint8_t>(at + 10) == 0xFF &&
                read_at<std::uint8_t>(at + 11) == 0xE0) ||  // mov rax, imm64; jmp rax
               (b0 == 0x49 && b1 == 0xBB && read_at<std::uint8_t>(at + 10) == 0x41 &&
                read_at<std::uint8_t>(at + 11) == 0xFF && read_at<std::uint8_t>(at + 12) == 0xE3)) {  // mov r11
      next = read_at<std::uintptr_t>(at + 2);
    } else {
      break;
    }
    at = next;
    ++jumps;
    through = detour != 0 && at == detour;
  }
  return at;
}

std::uintptr_t module_of(std::uintptr_t at, char* out, std::uint32_t capacity) noexcept {
  out[0] = '\0';
  const HMODULE module = handle_of(at);
  // SAFETY: a module's handle is its base address; answered as a number, for a test to compare with its own handle.
  const auto base = reinterpret_cast<std::uintptr_t>(module);
  wchar_t path[kPathUnits];
  if (module == nullptr || !path_of(module, path)) {
    return base;
  }
  if (WideCharToMultiByte(CP_UTF8, 0, base_name(path), -1, out, static_cast<int>(capacity), nullptr, nullptr) <= 0) {
    out[0] = '\0';  // too long for `capacity`: no name rather than part of one
  }
  return base;
}

Lead of(const void* function) noexcept {
  Lead lead;
  // SAFETY: the function's address as a number, for its modules and the jumps at its entry.
  lead.entry = reinterpret_cast<std::uintptr_t>(function);
  if (lead.entry == 0) {
    return lead;
  }
  bool through = false;
  lead.end = follow(lead.entry, 0, lead.jumps, through);
  // SAFETY: read only where it is readable; the end of the jumps followed is a function's code.
  lead.open = readable(lead.end, 13) && starts_with_jump(reinterpret_cast<const void*>(lead.end));
  lead.from = module_of(lead.entry, lead.from_name, kNameBytes);
  lead.into = module_of(lead.end, lead.into_name, kNameBytes);
  return lead;
}

bool another_stands_in(const Lead& lead) noexcept {
  return lead.entry == 0 || lead.open || !windows_own(lead.from) || !windows_own(lead.into);
}

void tell(const char* what, const Lead& lead) noexcept {
  const auto place = [](const char* name, std::uintptr_t base, std::uintptr_t at, char (&out)[kNameBytes + 24]) {
    if (base == 0) {
      std::snprintf(out, sizeof out, "memory of no DLL");
    } else {
      std::snprintf(out, sizeof out, "%s+0x%llx", name[0] != '\0' ? name : "a DLL",
                    static_cast<unsigned long long>(at - base));
    }
  };
  char from[kNameBytes + 24];
  char into[kNameBytes + 24];
  place(lead.from_name, lead.from, lead.entry, from);
  if (lead.jumps == 0) {
    log_line("%s is %s%s", what, from, lead.open ? ", a jump GraceUI does not read" : "");
    return;
  }
  place(lead.into_name, lead.into, lead.end, into);
  log_line("%s is %s, %u jump%s, to %s%s", what, from, lead.jumps, lead.jumps == 1 ? "" : "s", into,
           lead.open ? " and on" : "");
}

void tell_modules() noexcept {
  try {
    const HANDLE process = GetCurrentProcess();
    std::vector<HMODULE> modules(512);
    DWORD needed = 0;
    const DWORD bytes = static_cast<DWORD>(modules.size() * sizeof(HMODULE));
    // Refused for a moment while another thread loads a DLL, as at a busy start: asked again, a few times.
    for (int tries = 1; !EnumProcessModules(process, modules.data(), bytes, &needed); ++tries) {
      if (tries == 5) {
        log_line("the loaded DLLs could not be listed (error %lu)", static_cast<unsigned long>(GetLastError()));
        return;
      }
      Sleep(20);
    }
    modules.resize(std::min<std::size_t>(modules.size(), needed / sizeof(HMODULE)));
    wchar_t windows[kPathUnits] = {};
    if (GetWindowsDirectoryW(windows, kPathUnits) >= kPathUnits) {
      windows[0] = L'\0';
    }
    wchar_t game[kPathUnits] = {};
    if (path_of(nullptr, game)) {
      wchar_t* const name = game + (base_name(game) - game);
      if (name > game) {
        name[-1] = L'\0';
      }
    }
    int told = 0;
    for (const HMODULE listed : modules) {
      // Held while it is read: another thread may unload it at any moment of a start, its version's page with it (D475).
      // SAFETY: a module's handle is its base address, taken as one inside it; never read through here.
      const Held held(reinterpret_cast<LPCWSTR>(listed));
      const HMODULE module = held.module();
      wchar_t path[kPathUnits];
      if (module == nullptr || !path_of(module, path)) {
        continue;  // unloaded since
      }
      const wchar_t* const name = base_name(path);
      const bool in_windows = below(path, windows);
      if (!near_a_frame(name) || (in_windows && common(name))) {
        continue;
      }
      if (++told > 40) {
        log_line("more graphics and input DLLs are loaded than are named here");
        return;
      }
      char narrow[kNameBytes];
      if (WideCharToMultiByte(CP_UTF8, 0, name, -1, narrow, kNameBytes, nullptr, nullptr) <= 0) {
        continue;
      }
      char version[48];
      version_of(module, version);
      log_line("loaded: %s%s, %s", narrow, version,
               in_windows ? "Windows' own" : below(path, game) ? "in the game's folder" : "elsewhere");
    }
  } catch (...) {
    log_line("the loaded DLLs could not be listed");
  }
}

}  // namespace grace::host::lead
