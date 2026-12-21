// desktop.h: GraceUI's desktop in the host (G46, proposal 0019): the mods' windows inside GraceUI's area, over the
// menu, as one input holder, the menu's. grace-desktop's model holds the windows, their order, the focus and the drags;
// this file gives it the session: the mods' calls (create_window, open_window, hide_panel, set_panel_bounds, a
// disconnect), GraceUI's thread's wake (the input routed to the menu or to a window's mod, the windows' panels placed,
// their events mailed, their frames drawn, their places kept), and the present thread's snapshot, which it reads
// without waiting.
//
// Threads: the model and the places sit under one SpinLock, which the mods' threads and GraceUI's thread take for a
// moment each; the present thread never takes it (invariant 10): it reads the newest snapshot GraceUI's thread
// published and the frames' lists it tessellated, each a triple buffer.
#pragma once

#include <cstdint>
#include <string_view>

#include "grace/abi/drawlist.h"
#include "grace/abi/panels.h"
#include "grace/desktop/desktop.h"
#include "grace/input/holder.h"
#include "grace/tokens.h"
#include "grace/view/page_view.h"
#include "grace/view/text.h"
#include "graceui.h"

namespace grace::host::desk {

// ---- Mods' threads, through ABI 1.16 (surfaces.cpp). `owner` is the mod's number, `token` its connection's handle.

// A window made on panel `spec.id` (made with Panels' window mark), closed. False when the desktop holds as many
// windows as it takes.
bool add(std::uint16_t owner, GraceUiConsumer token, std::string_view mod_id,
         const grace::desktop::WindowSpec& spec) noexcept;
// open_window granted for the desktop's holder `generation`: the window opens in front with the focus, or comes there.
void open(std::uint16_t owner, std::uint64_t panel, std::uint32_t generation) noexcept;
// hide_panel on a window: it closes, and its mod is told why (the mod).
void close(std::uint16_t owner, std::uint64_t panel) noexcept;
// set_panel_bounds on a window: its size, and its first place within GraceUI's area. False if it is not one.
bool set_bounds(std::uint16_t owner, std::uint64_t panel, const grace::abi::PanelDesc& desc) noexcept;
// The mod disconnected, or is disconnecting: its windows go, untold.
void forget(std::uint16_t owner) noexcept;

// ---- GraceUI's own thread (menu.cpp).

struct Wake {
  bool open = false;               // the menu's holder holds input: the desktop is open
  std::uint32_t generation = 0;    // ... that holder's
  bool away = false;               // let go at an Alt+Tab, kept for the focus's return (G40)
  grace::input::Closed closed = grace::input::Closed::none;  // why it closed, while it is not open
  grace::desktop::Layout layout = grace::desktop::Layout::full;  // ui.menu.layout
  const grace::view::Fonts* fonts = nullptr;
  const grace::tokens::Palette* palette = nullptr;
  bool redraw = false;             // the theme or the faces changed: every frame is drawn again
};
// Each wake, before the menu's input is taken: the desktop follows the holder and the display (its size and the menu's
// effective scale, as the swap chain and GraceUI's settings give them, display.h), its events go to the
// mods, its windows' panels are placed and its frames drawn, and the snapshot is published. True if the menu's place
// changed, so that the menu lays itself out again.
// An exception (no room, a file) leaves the desktop's lock free and is the menu's to catch, which it turns off (D378).
bool serve(const Wake& wake);
// The menu's place on the display: the windowed area's content, or the whole display.
grace::desktop::Rect menu_rect() noexcept;

// The desktop's input, on GraceUI's thread, in the order it came. A pointer's event goes to the window under it or
// holding it (its mod's mail, in its content's pixels), to the menu (the answer, in the menu's own pixels), or to the
// desktop itself (a title bar, a grip, a close button).
struct ToMenu {
  bool menu = false;
  grace::view::Pointer pointer{};
};
ToMenu pointer(const grace::view::Pointer& in) noexcept;
// A key or a character while a window has the focus: to its mod; Escape closes it unless it takes Escape. A release goes
// to the window that saw the press, focused or not, and a repeat only to it (D378). False if it is no window's, and the
// input is then dropped.
bool key(std::uint32_t vk, bool down, bool repeat, std::uint32_t modifiers) noexcept;
bool character(char32_t code_point) noexcept;
// The pad's buttons while a window has the focus: each press to its mod; each release to the window that saw its press,
// whatever has the focus by then (D378).
void pad(std::uint32_t user, std::uint16_t buttons, std::uint16_t before) noexcept;
// View with RB or LB: the next or the previous window, the menu among them (§4.1).
void cycle(int step) noexcept;
// View with the left stick: the focused window moves, or the windowed area when the menu has the focus.
void nudge(float stick_x, float stick_y, float ms) noexcept;
// GraceUI › Menu's Reset window positions: every remembered place forgotten, the open windows put back where they
// first opened.
void reset_places() noexcept;

// Any thread, lock-free: whether a window has the keyboard and the pad now, for the window procedure's and the present
// thread's routing; and how many windows are open.
bool window_focused() noexcept;
// The mod whose window has it, or 0: whose caret counts (set_caret, D378).
std::uint32_t focused_owner() noexcept;
std::uint32_t open_count() noexcept;

// ---- The present thread (draw.cpp).

struct Drawn {
  std::uint32_t panel_slot = 0;  // its panel's slot in the session's Panels
  std::uint64_t panel = 0;
  float x = 0;  // its content, in the display's pixels
  float y = 0;
  float w = 0;
  float h = 0;
  std::uint32_t chrome = 0;  // its frame's list: chrome(chrome)
};
struct Snapshot {
  std::uint32_t generation = 0;  // the holder it is for; 0, no desktop
  bool windowed = false;         // the area's own frame is drawn: chrome(kAreaChrome)
  std::uint32_t count = 0;
  Drawn windows[grace::desktop::kMaxWindows];  // back to front
};
inline constexpr std::uint32_t kAreaChrome = static_cast<std::uint32_t>(grace::desktop::kMaxWindows);
// The newest snapshot; it stays the reader's until its next call. One reader: the present thread.
const Snapshot& snapshot() noexcept;
// A window's frame's lists (title bar, close button, border, grip), or the windowed area's; null until first drawn.
grace::abi::DrawListBuffers* chrome(std::uint32_t index) noexcept;

#if defined(GRACEUI_TEST_EXPORTS)
struct TestView {
  std::uint32_t open;      // windows open
  std::uint32_t focused;   // 1 while a window has the focus
  std::uint64_t focus;     // its panel id
  std::uint32_t layout;    // 0 full, 1 windowed
  float area[4];           // the area's content: x, y, w, h
  std::uint32_t places;    // places remembered
  std::uint64_t front;     // the front window's panel id, 0 for none
};
void test_view(TestView& out) noexcept;
// Where window `panel` is drawn: its frame and its content (x, y, w, h each); false if it is not open.
bool test_window(std::uint64_t panel, float (&out)[8]) noexcept;
#endif

}  // namespace grace::host::desk
