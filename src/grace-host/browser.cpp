// browser.cpp: the browser view opened in the player's browser (browser.h, D492). SAFETY: this file turns
// GetProcAddress's answers into the types of two of Windows's functions, ShellExecuteW and CoInitializeEx, as Windows
// documents them; it is one of the files D110 allows for it (tools/check_safety.py). The two DLLs are taken from
// Windows's own folder at the first press, and stay: the game's start loads nothing more for it (D170).
#include "browser.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <iterator>

#include "graceui.h"
#include "log.h"
#include "session.h"
#include "spaces.h"

namespace grace::host::browser {
namespace {

using ShellExecute = HINSTANCE(WINAPI*)(HWND, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, INT);
using Initialise = HRESULT(WINAPI*)(LPVOID, DWORD);

constexpr DWORD kApartment = 0x2 | 0x4;       // COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE, as Windows asks for
constexpr INT_PTR kShellExecuteFailed = 32;   // ShellExecuteW's answer is above it when it went

constinit std::atomic<bool> g_opening{false};

// A function of one of Windows's own DLLs, or null; as an address without a type, which its caller gives it.
void* windows_own(const wchar_t* dll, const char* name) noexcept {
  const HMODULE module = LoadLibraryExW(dll, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  // SAFETY: GetProcAddress's answer is a function's address in this process, as an address is on Windows; never called
  // as it is.
  return module != nullptr ? reinterpret_cast<void*>(GetProcAddress(module, name)) : nullptr;
}

DWORD WINAPI open_main(LPVOID) noexcept {
  GraceUiBrowserView served{};
  spaces::browser_view(served);
  INT_PTR answer = 0;
  if (served.port != 0 && served.port <= 65535) {
    wchar_t address[40] = {};
    swprintf(address, std::size(address), L"http://127.0.0.1:%u/", static_cast<unsigned>(served.port));
    // SAFETY: CoInitializeEx and ShellExecuteW have these types in every Windows; a null address is not called.
    const auto initialise = reinterpret_cast<Initialise>(windows_own(L"ole32.dll", "CoInitializeEx"));
    // SAFETY: as above.
    const auto execute = reinterpret_cast<ShellExecute>(windows_own(L"shell32.dll", "ShellExecuteW"));
    if (initialise != nullptr) {
      initialise(nullptr, kApartment);  // for a handler that is a COM object; this thread ends with it
    }
    if (execute != nullptr) {
      // SAFETY: ShellExecuteW's answer is a number in a handle's type, never a handle.
      answer = reinterpret_cast<INT_PTR>(execute(nullptr, L"open", address, nullptr, nullptr, SW_SHOWNORMAL));
    }
  }
  if (answer > kShellExecuteFailed) {
    log_line("the browser view was opened in the player's browser, from the menu (D492)");
  } else {
    log_line("Windows did not open the browser view in a browser (%lld), asked from the menu (D492)",
             static_cast<long long>(answer));
    session::own_notice_text(session::kOwnKeyBrowser, GRACEUI_TONE_WARNING, session::kOwnNoticeMs,
                             "Windows could not open your browser. Press the blurred address beside Open in browser to "
                             "read it, and type it into your browser.");
  }
  g_opening.store(false, std::memory_order_release);
  return 0;
}

}  // namespace

void open() noexcept {
  if (g_opening.exchange(true, std::memory_order_acq_rel)) {
    return;
  }
  session::own_notice_withdraw(session::kOwnKeyBrowser);
  const HANDLE thread = CreateThread(nullptr, 0, &open_main, nullptr, 0, nullptr);
  if (thread == nullptr) {
    g_opening.store(false, std::memory_order_release);
    log_line("the browser view was not opened: no thread could be made for it (D492)");
    return;
  }
  CloseHandle(thread);
}

}  // namespace grace::host::browser
