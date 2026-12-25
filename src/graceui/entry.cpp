// SPDX-License-Identifier: MIT
// entry.cpp: where the loader enters graceui.dll (D470): the C++ runtime's own entry, but for the process's end.
//
// As a process ends, Windows stops every other thread where it stands, then tells each DLL. DllMain does nothing then
// (D71), but the runtime behind it closes the files it holds, and one that a stopped thread was just opening is half
// made: the runtime takes that for a fault and ends the game as if it had crashed (0xC0000409). Nothing of GraceUI's
// waits for the runtime at the end: no object of it has a destructor to run then (gu_dll_module's rule), the log is
// written line by line with WriteFile, and each other file is closed where it is written. The process's memory and
// handles go with it.
#include <windows.h>

// The runtime's documented entry: it sets the runtime up, then calls DllMain.
#if defined(__MINGW32__)
extern "C" BOOL WINAPI DllMainCRTStartup(HINSTANCE module, DWORD reason, LPVOID reserved);
#else
extern "C" BOOL WINAPI _DllMainCRTStartup(HINSTANCE module, DWORD reason, LPVOID reserved);
#endif

// Named by the linker's option in CMakeLists.txt. At a detach `reserved` is not null when the process ends, and null
// when the DLL alone is unloaded: the runtime then does its part.
extern "C" BOOL WINAPI grace_dll_entry(HINSTANCE module, DWORD reason, LPVOID reserved) {
  if (reason == DLL_PROCESS_DETACH && reserved != nullptr) {
    return TRUE;
  }
#if defined(__MINGW32__)
  return DllMainCRTStartup(module, reason, reserved);
#else
  return _DllMainCRTStartup(module, reason, reserved);
#endif
}
