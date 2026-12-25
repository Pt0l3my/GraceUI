// The init thread (hooks.cpp), which grace-host's abi.cpp starts once (D71).
#pragma once

#include <windows.h>

#include <cstdint>

#include "grace/view/hdr.h"

struct IDXGISwapChain3;

namespace grace::host::hooks {

// Waits for the game's window, reads the hook targets and installs the hooks, once; then stays for the session as
// GraceUI's own thread (D120 as amended), asleep until woken for what no game thread should wait on: baking the shared
// atlas (draw.h), moving the window filter to the bound swap chain's window, and passing the log to the debugger.
DWORD WINAPI init_thread_main(LPVOID unused) noexcept;

// GraceUI's own thread's wake-up: made by the first request before the thread starts (answers whether it was made;
// without it the thread looks every 50 ms), and set by any thread, which never waits for it.
bool prepare_wake() noexcept;
void wake() noexcept;

// Whether another mod stands in D3D12CreateDevice, so that GraceUI's hooks come from a swap chain made for the game
// (G50, D457) and its objects need a device of its present queue's own layer (D460).
bool beside_mod() noexcept;

// Beside such a mod, why nothing of GraceUI's can show yet (D472): no swap chain of the game's was made in half a minute,
// or only another mod's stand-in was, with none of DXGI's own under it. For GraceUI › Compatibility.
enum class NoPicture : std::uint32_t { none, not_seen, hidden };
NoPicture no_picture() noexcept;

// How the game says the picture on `chain` is encoded (G51, D463), and whether it has said so of any since the last look.
// Present thread; never in a frame but after such a call.
grace::view::GameSpace game_space(IDXGISwapChain3* chain) noexcept;
bool take_game_space_said() noexcept;

// Whether Present and Present1 still lead to GraceUI's detours, as installed: false once a hook put on either after
// GraceUI's leads to it (it runs first, and may draw into the frame), or before they are installed (D369).
bool present_leads_here() noexcept;

#if defined(GRACEUI_TEST_EXPORTS)
// Installed hook `index`, in install order: its name in D102's published list, and the DLL it was found in where that
// is one of several (XInput's); false past the last.
bool installed_hook(std::uint32_t index, const char*& name, const char*& module) noexcept;
// Present's first bytes as GraceUI found them at install (GRACEUI_TEST_PROLOGUE_*; D86, D175).
std::uint32_t present_prologue() noexcept;
// Where installed hook `index` leads now (D240): whether its entry still reaches this copy's detour (the window
// procedure's: its filter), the jumps followed from the entry, and the module it leads into, as its handle in `base`
// (0 for none) and its base name, UTF-8, in `module` ("" for none); false past the last.
bool hook_lead(std::uint32_t index, bool& here, std::uint32_t& jumps, std::uintptr_t& base, char* module,
               std::uint32_t capacity) noexcept;
#endif

}  // namespace grace::host::hooks
