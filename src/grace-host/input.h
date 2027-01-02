// input.h: the input half of the host (D69, D77, D125). grace-input holds the rules (pure, tested on Linux); this is
// their Win32 and Dear ImGui side: the one holder and its capture, which the window procedure's filter and the input
// detours (hooks_input.cpp) feed and consult, and which the render path (draw.cpp) hands to Dear ImGui on the present
// thread. Nothing here waits or allocates once warm (invariant 10); every function is noexcept.
#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "grace/input/devices.h"
#include "grace/input/holder.h"
#include "grace/input/holder_mail.h"
#include "grace/input/hotkeys.h"
#include "grace/input/kept_bindings.h"
#include "grace/input/chords.h"
#include "grace/input/messages.h"
#include "grace/input/mouse_words.h"

namespace grace::host::input {

// ---- The rules, one each in the process.
grace::input::Capture& capture() noexcept;
grace::input::KeyboardLedger& keyboard() noexcept;
grace::input::MouseLedger& mouse() noexcept;
grace::input::PadLedger& pads() noexcept;
grace::input::MessageRules& messages() noexcept;  // the game's window thread only

std::int64_t now_ms() noexcept;  // the rules' clock: GetTickCount64

// The menu key (§5.1): F5 until GraceUI's own settings can rebind it (D115). Always masked from the game.
grace::input::Key menu_key() noexcept;
// The player moved it (hotkeys.menu, D208): the window procedure and DirectInput's view use the new key at once.
void set_menu_key(grace::input::Key key) noexcept;
// The player's hotkey bindings, kept between sessions and applied at each registration (G37, D208).
grace::input::KeptBindings& kept_bindings() noexcept;
grace::input::Hotkeys& hotkeys() noexcept;  // the mods' hotkeys (D155)
// The page keys (ABI 1.13, D306): each one's hotkey id, its mod's space and the page of it that it opens. A mod's
// thread adds one; GraceUI's thread reads them, a hotkey no longer there left out (and forgotten).
struct PageKey {
  std::uint32_t id = 0;
  std::string space;
  std::string page;
};
void add_page_key(std::uint32_t id, std::string_view space, std::string_view page);
std::vector<PageKey> page_keys();
std::uint64_t page_keys_revision() noexcept;  // moves at each one added
grace::input::PadChords& chords() noexcept;  // their pad chords, in XInput's reads (D204)
// Whether chords stand aside now: a holder has input, or request_input would answer not_now (D204).
grace::input::Aside chord_aside() noexcept;
// What DirectInput's readers hide from the game besides a holder's capture: the menu key, and a hotkey's press until its
// release. The keys bound with no modifier are hidden too, from a press the game did not see begin (hotkeys().bare(),
// as KeyboardLedger's `fresh`, D280).
grace::input::KeyBits hidden_keys() noexcept;

// ---- What the window procedure hands the holder, in order: pushed on the window's thread, popped on the present thread.
struct HolderEvent {
  enum class Type : std::uint8_t { none = 0, key = 1, character = 2, mouse_move = 3, mouse_button = 4, wheel = 5 };
  Type type = Type::none;
  std::uint8_t key = 0;   // a key's DIK code (grace::input::Key); a mouse button's index
  std::uint8_t down = 0;
  std::uint8_t extra = 0;        // a key's: its modifiers (GRACEUI_MOD_*) in the low bits, kExtraRepeat for a repeat
  std::uint32_t generation = 0;  // the holder it is for
  std::uint32_t vk = 0;          // a key's virtual key
  std::int32_t a = 0;            // a character's code point; x in client pixels; the vertical wheel's delta
  std::int32_t b = 0;            // y in client pixels; the horizontal wheel's delta
};
inline constexpr std::uint8_t kExtraRepeat = 0x80;
// Pushed for GraceUI's own Dear ImGui (its cursor, and its own holders) and, while the holder asked for them, posted to
// its mod as well (D176).
void push_event(HolderEvent event) noexcept;

// ---- A holder's events for its mod (D176): made once by session::allocate, before any mod has a table; null before.
void make_holder_mail();
grace::input::HolderMail* holder_mail() noexcept;
// Its events enabled for the holder `generation` (HolderMail::enable, after the grant): if another thread ended that
// holder in between, its close routine found nothing to end, so its end is posted here, once.
void holder_mail_enabled(std::uint32_t generation) noexcept;
// The back buffer's size as the input half last saw it (0 before the first frame).
void buffer_size(std::uint32_t& width, std::uint32_t& height) noexcept;
// A mod's caret for the IME, in the back buffer's pixels: it counts only while `owner` holds input. Height 0 clears it.
void set_mod_caret(std::uint16_t owner, std::int32_t x, std::int32_t y, std::int32_t height) noexcept;

// ---- The game's window, filtered once at install (hooks_input.cpp).
void set_window(HWND window, bool unicode) noexcept;
HWND window() noexcept;
bool window_filtered() noexcept;
bool window_unicode() noexcept;
void set_client_size(std::int32_t width, std::int32_t height) noexcept;
void window_moved() noexcept;
// GraceUI's own thread, at each wake: the cursor confined to the window while a holder that takes the mouse holds, and
// its earlier confinement put back once none does (§5.2). The one place it changes (G46 §3.5, D352's P2).
void follow_cursor() noexcept;  // WM_SIZE or WM_MOVE: the cursor's confinement follows the window

// ---- The game's own cursor while a holder has the mouse (D442): GraceUI draws the pointer, so the game's goes. The
// system's is taken off the window (WM_SETCURSOR), and one the game leaves free, as on its title screen, is put aside at
// the client area's far corner, so that one the game draws at its position leaves the screen too; both are given back as
// they were, the cursor where the pointer stood. One the game keeps at its centre is its camera's, and is left to it.
// The window's thread, at WM_SETCURSOR over the client area: true if it is a holder's, and the system's cursor is off.
bool take_system_cursor() noexcept;
std::uint32_t cursor_message() noexcept;  // GraceUI's own message to the game's window, never the game's to see
void follow_system_cursor() noexcept;     // the window's thread, at that message: the cursor off, or given back
void cursor_moved(std::int32_t x, std::int32_t y) noexcept;  // the window's thread, at WM_MOUSEMOVE, in client pixels
std::uint32_t cursor_wait_ms() noexcept;  // how soon GraceUI's thread should look at it again; 0 for no look
bool cursor_aside() noexcept;             // it is at the corner now
bool system_cursor_off() noexcept;

// ---- The pointer by the mouse's own motion while a holder has the mouse (D232). A game that turns its camera by the
// mouse puts the system cursor back at its centre (SetCursorPos, ClipCursor) whatever holds input, so the cursor's
// position, which WM_MOUSEMOVE reports, is pulled back too. While raw input or DirectInput gives the mouse's relative
// motion, GraceUI moves its own pointer by it, within the client area, and leaves the system cursor to the game.
enum class MotionSource : std::uint8_t { raw_input, direct_input };

// ---- The menu across the game's loss of focus (G40). At an Alt+Tab the menu lets go of input as any holder does
// (capture released, every key forgotten), but it is kept open, away: its page, row, confirmation, field and sheet
// as they were. When the game's window has the focus again it asks for input again; granted, it goes on where it was
// (the keys held then do nothing until released, invariant 8); refused, or if danger or loading came meanwhile
// (invariant 9), it closes as any close would.
void set_menu_away(std::uint32_t generation) noexcept;  // the window's thread, at the focus's loss, before its close
bool menu_away() noexcept;
void close_away(const char* why) noexcept;  // it closes while away, as any close would: danger, a load, a fault
// The menu as it is drawn (G49, D441): the generation of its holder, or, while it is away, of the one the focus's loss
// ended, whose list and windows stay on the screen; 0 while it is closed. Any thread.
std::uint32_t menu_shown() noexcept;
// The window's thread: the game's window lost the focus, or has it again. Behind another application no holder is
// granted, a mod's request answered not now (D378).
void set_in_front(bool in_front) noexcept;
void focus_back() noexcept;      // the window's thread, in front again: the next frames ask again, if it was away
void focus_gone() noexcept;      // the window's thread, at any loss of the focus: a return not yet taken is off
// Any thread (the window's for raw input, the game's reading thread for DirectInput), while a holder has the mouse:
// motion of the mouse, in counts. Raw input is preferred where both come, so that nothing counts twice.
void relative_motion(MotionSource source, std::int32_t dx, std::int32_t dy) noexcept;
// Whether the mouse's motion drives the pointer: from the first motion a holder of the mouse is given until it ends, or
// until an absolute device (a tablet, a remote desktop) reports through raw input (D232, D236). WM_MOUSEMOVE's position
// is then left out: a game that keeps its cursor at its centre sends it at the centre, moving or still.
bool pointer_by_motion() noexcept;
// The window's thread: raw input from an absolute device, whose position WM_MOUSEMOVE reports; the pointer follows it.
void absolute_motion() noexcept;
// The wheel and the buttons while a holder has the mouse, heard twice (D496): Windows sends the window's messages for them
// to whatever window lies under the system's cursor, so that one kept on top takes them from the game's; the mouse's own
// word comes to the program in front all the same. The window's thread, for raw input: RAWMOUSE's usButtonFlags and
// usButtonData. The reading thread, for DirectInput: its buttons and its wheel's travel, before they are blanked.
void raw_mouse(std::uint16_t flags, std::int16_t travel) noexcept;
// `device`: which of the process's DirectInput mice was read. They all say the same, so one alone is listened to (D534).
void direct_mouse(const void* device, const std::uint8_t (&buttons)[8], std::int32_t travel) noexcept;
// The window's thread, for a message the holder is to have: what of it the mouse's own word has not given it already.
grace::input::MouseWord window_mouse(grace::input::MouseWord word) noexcept;
// The code page an ANSI window's characters are read in: its keyboard layout's (WM_INPUTLANGCHANGE), unless a test set one.
void set_keyboard_code_page(std::uint32_t code_page) noexcept;
std::uint32_t code_page() noexcept;
// Where the holder's text caret is, in client pixels, for the IME's composition window; false if no holder reported one.
bool caret_in_client(std::int32_t& x, std::int32_t& y, std::int32_t& height) noexcept;
// A rectangle in the back buffer's pixels in the window's client pixels, as the caret's is mapped (Steam's floating
// keyboard beside a field, D275); unchanged before the sizes are known.
void buffer_to_client(std::int32_t& x, std::int32_t& y, std::int32_t& w, std::int32_t& h) noexcept;

// ---- The holder's side (S10.4.b's ABI; GraceUI 0.1 reaches it through test exports). Any thread.
// With `start` (ABI 1.19, D374): where the holder's pointer starts, in the back buffer's pixels, instead of where the
// system cursor is.
struct PointerStart {
  float x = 0.0f;
  float y = 0.0f;
};
grace::input::Request request(std::uint16_t owner, grace::input::Kind kind, std::uint8_t wants,
                              const PointerStart* start = nullptr) noexcept;
// The camera turned while a mod's holder has the mouse (GRACEUI_INPUT_LOOK, D540): whether its holder `generation` lets
// the player do so. From the right button's press to its release the game then gets the mouse's movement and nothing
// else of it, the pointer is hidden and stays where it was, and the mod hears GRACEUI_EVENT_LOOK at each end.
void let_look(std::uint32_t generation, bool may) noexcept;
bool release(std::uint16_t owner) noexcept;
// open_page (D375): `owner`'s holder hands its input to the menu in one step (Capture::hand_to_menu), its mod told
// GRACEUI_CLOSED_OPEN_PAGE; with nothing of its own to hand over, the menu's request. Answers as request() does.
grace::input::Request hand_to_menu(std::uint16_t owner,
                                   grace::input::Closed way = grace::input::Closed::open_page) noexcept;
// The menu asks for the input because the player pressed its key or a page's: as request() for the menu, and a panel that
// holds the mouse alone gives way to it in the same step (D550).
grace::input::Request request_menu() noexcept;
// What `owner`'s holder takes, changed while it holds (set_input_wants, D374): the holder as it is now, its phase none
// if `owner` holds nothing or `wants` is not a set of devices. The mouse dropped frees the cursor and hides the
// pointer; taken back, the pointer shows where it was hidden.
grace::input::Holder set_wants(std::uint16_t owner, std::uint8_t wants) noexcept;
// The shape of `owner`'s holder's pointer (set_pointer_shape, D374), GRACEUI_POINTER_*: kept only while it holds the
// mouse; each holder starts with the arrow. pointer_shape() answers holder `generation`'s.
bool set_pointer_shape(std::uint16_t owner, std::uint32_t shape) noexcept;
// The arrow again: the hold has gone to another of its mod's panels, whose pointer starts as any holder's does.
void forget_pointer_shape() noexcept;
bool cursor_confined() noexcept;  // whether GraceUI confines the cursor now (a holder of the mouse, G46 §3.5)
std::uint32_t pointer_shape(std::uint32_t generation) noexcept;
// The providers' claims changed (D78): the session's World holds them, combined, and was written first. Danger or
// loading ends the holder (invariant 9); request() reads the claims afresh, before and after its grant.
void world_changed() noexcept;
// Whether a provider (or the test build) claims danger or a load now (D78): the menu's fade out ends at once (D271).
bool danger_or_loading() noexcept;
// The one close routine for holder `generation` only (a later holder is left alone), with `why`; answers whether it
// ended one.
bool close_holder(grace::input::Closed why, std::uint32_t generation) noexcept;
void set_caret(std::int32_t x, std::int32_t y, std::int32_t height) noexcept;  // in back-buffer pixels

// ---- The close routine's Win32 side, after any close: the cursor's confinement put back, one log line.
// With `why` given, the mod hears that reason whatever close came after (open_page's handover, D375).
void closed(const grace::input::Holder& holder, grace::input::Closed why = grace::input::Closed::none) noexcept;
// The player's exit and the watchdog: called on every message, input read and frame.
void tick() noexcept;
// A fault in the input half: input is off for the session (every detour and the filter pass through) and any holder ends.
void fault(const char* why) noexcept;
// Input off for the session from the start, before any hook exists: the anti-cheat's notice-only mode (D88), in which
// capture is never on and every detour and the filter are pure pass-through, the menu key included.
void turn_off(const char* why) noexcept;
bool off() noexcept;
void note_menu_key(grace::input::MenuKey what) noexcept;  // "‹Mod› has the controls", or the menu opens (D167)

// Whether a tap for the game's own list may be given now (D530): GraceUI draws, the game's window is in front, input is
// on, and no provider claims danger or a load. A game menu is no hindrance: the list is one.
bool tap_now() noexcept;

// ---- The present thread (draw.cpp).
bool wants_frames() noexcept;  // a holder has input: its frames run, its cursor drawn
void rendered() noexcept;      // the overlay drew, or had nothing to draw: the watchdog's heartbeat
void reserve_imgui_queues() noexcept;  // at warm-up, so that a holder's input allocates nothing during play
// Just before Dear ImGui's NewFrame: the holder's input, the pad included, in back-buffer pixels; or nothing.
void before_imgui_frame(std::uint32_t width, std::uint32_t height) noexcept;
void after_new_frame() noexcept;  // test builds: what Dear ImGui received

#if defined(GRACEUI_TEST_EXPORTS)
void test_set_world(std::uint32_t flags) noexcept;  // a test build's own claims (GRACEUI_WORLD_*), or-ed with the mods'
void test_set_code_page(std::uint32_t code_page) noexcept;  // 0: the keyboard layout's again
std::uint32_t test_events_dropped() noexcept;
#endif

}  // namespace grace::host::input
