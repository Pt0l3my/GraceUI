// hooks_dxgi.cpp: DXGI's own functions under other mods' layers (hooks_dxgi.h).
//
// A mod that puts its own function in a vtable's entry leaves no trace of the one it took there, but dxgi.dll's file
// has it still: the entry as the linker wrote it, for the address the file prefers. So an entry that no longer leads
// into dxgi.dll is read from the file, which must be the one loaded (its time stamp and size), and taken only where it
// names code of that same file. Nothing of the file is written, mapped as code or run.
//
// SAFETY: COM interface pointers are GraceUI's own, released here, or the caller's, alive for the call; addresses are
// taken as numbers, to compare or to find the module they lie in; and a module's headers and vtables are read in the
// image the loader mapped, which stays loaded (dxgi.dll, whose factory the game holds).
#include "hooks_dxgi.h"

#include <windows.h>

#include <d3d12.h>
#include <dxgi1_4.h>

#include <cstddef>
#include <cstring>

namespace grace::host::dxgi {
namespace {

constexpr DWORD kPathUnits = 1024;

HMODULE module_at(std::uintptr_t at) noexcept {
  HMODULE module = nullptr;
  // SAFETY: GetModuleHandleExW's FROM_ADDRESS form takes the address in its name argument's type, and only finds the
  // module by it.
  if (at == 0 || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                     reinterpret_cast<LPCWSTR>(at), &module)) {
    return nullptr;
  }
  return module;
}

// The DXGI of this process: Windows' own dxgi.dll, by its place, for a mod may bring another of that name beside the game
// which stands before it; or that other, where Windows' own is not loaded and it does the whole work. Null if neither is.
HMODULE dxgi_module() noexcept {
  constexpr wchar_t kName[] = L"\\dxgi.dll";
  wchar_t path[kPathUnits];
  const UINT length = GetSystemDirectoryW(path, kPathUnits);
  if (length == 0 || length + sizeof kName / sizeof kName[0] > kPathUnits) {
    return nullptr;
  }
  std::memcpy(path + length, kName, sizeof kName);
  const HMODULE windows = GetModuleHandleW(path);
  return windows != nullptr ? windows : GetModuleHandleW(L"dxgi.dll");
}

// A file open for reading, closed with it.
class File {
 public:
  explicit File(const wchar_t* path) noexcept
      : handle_(CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)) {}
  ~File() {
    if (handle_ != INVALID_HANDLE_VALUE) {
      CloseHandle(handle_);
    }
  }
  File(const File&) = delete;
  File& operator=(const File&) = delete;

  // Whether `size` bytes from `offset` were all read into `out`.
  bool read(std::uint64_t offset, void* out, DWORD size) const noexcept {
    LARGE_INTEGER to{};
    to.QuadPart = static_cast<LONGLONG>(offset);
    DWORD got = 0;
    return handle_ != INVALID_HANDLE_VALUE && SetFilePointerEx(handle_, to, nullptr, FILE_BEGIN) != 0 &&
           ReadFile(handle_, out, size, &got, nullptr) != 0 && got == size;
  }

 private:
  HANDLE handle_;
};

// A 64-bit image's headers, from `read(offset, out, size)`: its file's, or as the loader mapped them.
template <typename Read>
bool read_headers(const Read& read, IMAGE_NT_HEADERS64& headers, std::uint64_t& sections) noexcept {
  IMAGE_DOS_HEADER dos{};
  if (!read(0, &dos, sizeof dos) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew <= 0 || dos.e_lfanew > 4096) {
    return false;
  }
  const auto at = static_cast<std::uint64_t>(dos.e_lfanew);
  if (!read(at, &headers, sizeof headers) || headers.Signature != IMAGE_NT_SIGNATURE ||
      headers.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
    return false;
  }
  sections = at + offsetof(IMAGE_NT_HEADERS64, OptionalHeader) + headers.FileHeader.SizeOfOptionalHeader;
  return true;
}

// The function whose address stood at `entry`, a place in `module`'s image, when its file was linked; null if the file
// cannot say, or names no code of its own there.
grace_host_fn linked_function(HMODULE module, const grace_host_fn* entry) noexcept {
  wchar_t path[kPathUnits];
  const DWORD length = GetModuleFileNameW(module, path, kPathUnits);
  if (length == 0 || length >= kPathUnits) {
    return nullptr;
  }
  // SAFETY: a module's handle is its base address, where the loader mapped its headers.
  const auto base = reinterpret_cast<std::uintptr_t>(module);
  const auto loaded = [&](std::uint64_t offset, void* out, DWORD size) {
    std::memcpy(out, reinterpret_cast<const void*>(base + offset), size);
    return true;
  };
  const File file(path);
  const auto on_disk = [&](std::uint64_t offset, void* out, DWORD size) { return file.read(offset, out, size); };
  IMAGE_NT_HEADERS64 mapped{};
  IMAGE_NT_HEADERS64 headers{};
  std::uint64_t sections = 0;
  std::uint64_t mapped_sections = 0;
  if (!read_headers(loaded, mapped, mapped_sections) || !read_headers(on_disk, headers, sections) ||
      headers.FileHeader.TimeDateStamp != mapped.FileHeader.TimeDateStamp ||
      headers.OptionalHeader.SizeOfImage != mapped.OptionalHeader.SizeOfImage) {
    return nullptr;  // another build of the file than the one loaded
  }
  // SAFETY: the entry's address as a number, for its place in the image.
  const std::uint64_t place = reinterpret_cast<std::uintptr_t>(entry) - base;
  std::uint64_t function = 0;
  bool found = false;
  IMAGE_SECTION_HEADER section{};
  for (WORD i = 0; i < headers.FileHeader.NumberOfSections && !found; ++i) {
    if (!file.read(sections + i * sizeof section, &section, sizeof section)) {
      return nullptr;
    }
    if (place >= section.VirtualAddress && place + sizeof function <= section.VirtualAddress + std::uint64_t{section.SizeOfRawData}) {
      found = file.read(section.PointerToRawData + (place - section.VirtualAddress), &function, sizeof function);
    }
  }
  if (!found || function < headers.OptionalHeader.ImageBase) {
    return nullptr;
  }
  function -= headers.OptionalHeader.ImageBase;
  for (WORD i = 0; i < headers.FileHeader.NumberOfSections; ++i) {
    if (!file.read(sections + i * sizeof section, &section, sizeof section)) {
      return nullptr;
    }
    if ((section.Characteristics & IMAGE_SCN_MEM_EXECUTE) != 0 && function >= section.VirtualAddress &&
        function < section.VirtualAddress + std::uint64_t{section.Misc.VirtualSize}) {
      // SAFETY: a function of the module's, by its own file: stored for MinHook, never called through this type.
      return reinterpret_cast<grace_host_fn>(base + static_cast<std::uintptr_t>(function));
    }
  }
  return nullptr;
}

// DXGI's own two functions, if `factory` is its own object: an entry another mod wrote over, from the file.
bool own_functions(void* factory, HMODULE dxgi, FactoryFunctions& out, const char* plain, const char* from_file) noexcept {
  if (factory == nullptr || dxgi == nullptr || !dxgis_own(static_cast<IUnknown*>(factory))) {
    return false;
  }
  const grace_host_fn* entries[GRACE_HOST_FACTORY_HOOKS] = {};
  grace_host_factory_entries(factory, entries);
  grace_host_fn own[GRACE_HOST_FACTORY_HOOKS] = {};
  bool replaced = false;
  for (int i = 0; i < GRACE_HOST_FACTORY_HOOKS; ++i) {
    own[i] = *entries[i];
    // SAFETY: the function's address as a number, to find its module.
    if (module_at(reinterpret_cast<std::uintptr_t>(own[i])) != dxgi) {
      own[i] = linked_function(dxgi, entries[i]);
      replaced = true;
    }
    if (own[i] == nullptr || (i > 0 && own[i] == own[i - 1])) {
      return false;
    }
  }
  std::memcpy(out.own, own, sizeof own);
  out.own_from = replaced ? from_file : plain;
  return true;
}

}  // namespace

bool dxgis_own(IUnknown* object) noexcept {
  // SAFETY: a COM object starts with its vtable's address, read as a number to find the module it lies in.
  const HMODULE module = module_at(*reinterpret_cast<const std::uintptr_t*>(object));
  return module != nullptr && module == dxgi_module();
}

bool same_device(ID3D12Device* one, ID3D12Device* other) noexcept {
  if (one == other) {
    return true;
  }
  // SAFETY: a COM object starts with its vtable's address: read as a number, to compare.
  if (*reinterpret_cast<const std::uintptr_t*>(one) == *reinterpret_cast<const std::uintptr_t*>(other)) {
    return false;
  }
  const LUID a = one->GetAdapterLuid();
  const LUID b = other->GetAdapterLuid();
  return a.LowPart == b.LowPart && a.HighPart == b.HighPart;
}

bool read_factory(FactoryFunctions& out) noexcept {
  out = {};
  void* const factory = grace_host_make_factory();
  if (factory == nullptr) {
    return false;
  }
  const grace_host_fn* entries[GRACE_HOST_FACTORY_HOOKS] = {};
  grace_host_factory_entries(factory, entries);
  for (int i = 0; i < GRACE_HOST_FACTORY_HOOKS; ++i) {
    out.called[i] = *entries[i];
  }
  const HMODULE dxgi = dxgi_module();
  if (!own_functions(factory, dxgi, out, "the factory's own", "from dxgi.dll's file")) {
    // Another mod's factory, before DXGI's: the one it stands before, if it says so, or else the one that DXGI's
    // adapters, which it hands out as they are, name as their parent.
    unsigned layers = 0;
    auto* const under = static_cast<IUnknown*>(grace_host_under(factory, &layers));
    IDXGIFactory2* told = nullptr;
    const bool tells = layers != 0 && SUCCEEDED(under->QueryInterface(IID_PPV_ARGS(&told)));
    under->Release();
    const bool found = tells && own_functions(told, dxgi, out, "the factory under it", "that factory's, from dxgi.dll's file");
    if (told != nullptr) {
      told->Release();
    }
    if (!found) {
      auto* const parent = static_cast<IDXGIFactory2*>(grace_host_adapters_factory(factory));
      own_functions(parent, dxgi, out, "its adapters' factory", "its adapters' factory, from dxgi.dll's file");
      if (parent != nullptr) {
        parent->Release();
      }
    }
  }
  static_cast<IUnknown*>(factory)->Release();
  return true;
}

}  // namespace grace::host::dxgi
