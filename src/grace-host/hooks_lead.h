// Where a function's code leads (D86, D240, D457): the module its entry lies in, the jumps laid over it by whoever
// hooked it, and the module they end in. It decides whether another mod stands in D3D12CreateDevice, answers the test
// exports' question about GraceUI's own hooks, and puts both in the log, with the graphics and input DLLs loaded, so
// that a start that ends badly says who was there. GraceUI's own thread's, but for what a detour hands it to say.
#pragma once

#include <windows.h>

#include <cstdint>

namespace grace::host::lead {

inline constexpr std::uint32_t kNameBytes = 64;

// Whether a function's first bytes hold a jump: another hook's, most likely (D86).
bool starts_with_jump(const void* target) noexcept;

// Follows the jumps at a function's entry, at most four, of the forms starts_with_jump knows but the push and ret, and
// answers where they end; `through` says whether the chain reached `detour` (0 for none; a detour behind a linker's
// thunk counts).
std::uintptr_t follow(std::uintptr_t at, std::uintptr_t detour, std::uint32_t& jumps, bool& through) noexcept;

// The module that holds `at`, answered as its base address, with its base name, UTF-8, in `out`; 0 and "" if no module
// does (memory of no image, or none at all).
std::uintptr_t module_of(std::uintptr_t at, char* out, std::uint32_t capacity) noexcept;

struct Lead {
  std::uintptr_t entry = 0;
  std::uintptr_t end = 0;
  std::uint32_t jumps = 0;
  bool open = false;  // it still starts with a jump where the following stopped
  std::uintptr_t from = 0;  // the entry's module, 0 if none
  std::uintptr_t into = 0;  // the end's, 0 if none
  char from_name[kNameBytes] = {};
  char into_name[kNameBytes] = {};
};
Lead of(const void* function) noexcept;

// Whether code that is not Windows' own answers a Direct3D function: its entry or its end lies outside the system's
// folder (a mod's d3d12.dll beside the game, a hook into a mod's DLL, or into memory of no module). D3D12Core.dll, the
// runtime's own, may lie anywhere: a game brings its own (the Agility SDK).
bool another_stands_in(const Lead& lead) noexcept;

// One log line: "`what` is dxgi.dll+0x1a10, 1 jump, to a.dll+0x20".
void tell(const char* what, const Lead& lead) noexcept;

// One log line a module: the loaded DLLs that take part in a frame or in input, or that mods commonly bring for it,
// each by its base name, its version, and whether it is Windows' own, in the game's folder or elsewhere.
void tell_modules() noexcept;

}  // namespace grace::host::lead
