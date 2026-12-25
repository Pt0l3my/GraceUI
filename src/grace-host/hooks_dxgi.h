// DXGI's own functions and objects, under whatever other mods laid over them (D459). A frame generator hands the game
// a stand-in for its swap chain and shows its frames on another, made below it; whoever makes it, and on whichever
// queue, a swap chain on a window comes of the two functions of dxgi.dll's own factory. So beside such a mod GraceUI
// hooks those two there, not only where the mod's own callers go. GraceUI's own thread's, but for stands_before() and
// dxgis_own(), which the factory's detours ask inside a call.
#pragma once

#include <cstdint>

#include "hooks_vtable.h"

struct IUnknown;

namespace grace::host::dxgi {

struct FactoryFunctions {
  grace_host_fn called[GRACE_HOST_FACTORY_HOOKS] = {};  // where a factory's callers go: DXGI's own, or a mod's
  grace_host_fn own[GRACE_HOST_FACTORY_HOOKS] = {};     // dxgi.dll's own, both or neither
  const char* own_from = "";                            // how these were found, for the log
};

// The factory's two functions, from a short-lived factory, which needs no device. False: none could be made.
bool read_factory(FactoryFunctions& out) noexcept;

// Whether `object` is DXGI's own, not another mod's before it: its class's table lies in dxgi.dll, Windows' own or, where
// that is not loaded, the one that takes its place.
bool dxgis_own(IUnknown* object) noexcept;

}  // namespace grace::host::dxgi
