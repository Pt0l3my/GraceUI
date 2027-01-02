// input.cpp: the input half's shared state and its present-thread side (input.h). The rules are grace-input's; the
// window procedure's filter and the input detours that feed them are hooks_input.cpp's.
#include "input.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <utility>

#include "counters.h"
#include "desktop.h"
#include "grace/abi/spin.h"
#include "grace/abi/world.h"
#include "grace/input/cursor.h"
#include "grace/input/queue.h"
#include "hooks.h"
#include "imgui.h"
#include "imgui_internal.h"  // ImGuiContext's input queues: emptied between holders and reserved at warm-up
#include "lists.h"
#include "log.h"
#include "menu.h"
#include "session.h"
#include "state.h"
#include "steam.h"
#include "taps.h"
#include "wake.h"

// Dear ImGui's Win32 backend maps a key message to an ImGuiKey with this function, which it leaves non-static for
// others to use; GraceUI calls it on the present thread with the virtual key and the scan code the message carried.
ImGuiKey ImGui_ImplWin32_KeyEventToImGuiKey(WPARAM wParam, LPARAM lParam);

namespace grace::host::input {
namespace {

using grace::input::Holder;
using grace::input::Kind;
using grace::input::Phase;

constinit grace::input::Capture g_capture;
constinit grace::input::KeyboardLedger g_keyboard;
constinit grace::input::MouseLedger g_mouse;
constinit grace::input::PadLedger g_pads;
constinit grace::input::Hotkeys g_hotkeys;
constinit grace::input::PadChords g_chords;
constinit grace::input::KeptBindings g_kept_bindings;
constinit grace::input::MessageRules g_messages{g_capture, g_keyboard, g_mouse, &g_hotkeys};
constinit grace::input::SpscRing<HolderEvent, 256> g_events;

// The game's window and what the filter learns of it.
constinit std::atomic<HWND> g_window{nullptr};
constinit std::atomic<bool> g_filtered{false};
constinit std::atomic<bool> g_unicode{true};
constinit std::atomic<std::int32_t> g_client_width{0};
constinit std::atomic<std::int32_t> g_client_height{0};
constinit std::atomic<std::uint32_t> g_keyboard_code_page{0};
constinit std::atomic<std::uint32_t> g_forced_code_page{0};

// The back buffer's size, as the render path last drew it (for the caret's place in client pixels).
constinit std::atomic<std::uint32_t> g_buffer_width{0};
constinit std::atomic<std::uint32_t> g_buffer_height{0};

// The holder's caret, in back-buffer pixels: height 0 while none is reported.
constinit std::atomic<std::int32_t> g_caret_x{0};
constinit std::atomic<std::int32_t> g_caret_y{0};
constinit std::atomic<std::int32_t> g_caret_height{0};
constinit std::atomic<std::uint16_t> g_caret_owner{0};  // the mod whose caret it is (D176); 0: GraceUI's own or a test's
constinit std::atomic<grace::input::HolderMail*> g_mail{nullptr};
constinit std::atomic<float> g_pointer_x{0.0f};  // the pointer's last position, in the back buffer's pixels (D176)
constinit std::atomic<float> g_pointer_y{0.0f};

// The mouse's motion while a holder has it (D232): counts gathered by source on the threads that see them, taken by the
// present thread once a frame; when each source last gave some; and the pointer they move, in client pixels (the
// present thread's alone; -1 until a holder's start or a position places it).
constinit std::atomic<std::int32_t> g_motion_raw_x{0};
constinit std::atomic<std::int32_t> g_motion_raw_y{0};
constinit std::atomic<std::int32_t> g_motion_dinput_x{0};
constinit std::atomic<std::int32_t> g_motion_dinput_y{0};
constinit std::atomic<std::int64_t> g_motion_raw_at{-1000000};
constinit std::atomic<std::int64_t> g_motion_dinput_at{-1000000};
constexpr std::int64_t kMotionLiveMs = 1000;  // which source to read: raw input's, if it came within this, else DirectInput's
// The holder whose pointer the mouse's motion drives (D236): set by its first motion and kept for as long as it holds,
// since a game that recentres its cursor sends WM_MOUSEMOVE at its centre whenever it sets it, still or not; 0 for none.
constinit std::atomic<std::uint32_t> g_motion_holder{0};

constinit std::atomic<bool> g_in_front{true};   // the game's window has the focus, as its own messages say (D378)
constinit std::atomic<std::uint32_t> g_menu_away_of{0};  // the menu's generation that was let go so
constinit std::atomic<bool> g_menu_away{false};        // G40: let go at the focus's loss, kept for its return
constinit std::atomic<std::int64_t> g_menu_return{0};  // when the focus came back while away; 0 while it has not
constexpr std::int64_t kMenuReturnMs = 5000;           // the frames the menu waits for to take input again (EST)
float g_motion_x = -1.0f;
float g_motion_y = -1.0f;

// The world-state providers' claims (D78) are read where they are kept, the session's World, whose combined word is
// written under its lock: never a copy, so that the last provider to report decides, whatever order their threads run
// in (D143). A test build's own claims are or-ed in.
#if defined(GRACEUI_TEST_EXPORTS)
constinit std::atomic<std::uint32_t> g_test_world{0};
#endif

constinit std::atomic<bool> g_off{false};
constinit std::atomic<std::uint32_t> g_last_granted{0};

// The cursor's confinement before a holder took the mouse (§5.2), put back once no holder takes it. GraceUI's own
// thread alone confines and frees it (follow_cursor, G46 §3.5), in the order the holders came and went, so that two
// holders' grants and closes on two threads never interleave their confinements (D352's P2).
constinit std::atomic<bool> g_clipped{false};
constinit std::atomic<bool> g_reclip{false};  // the window moved or resized while the cursor was confined
constinit std::atomic<std::int32_t> g_saved_clip[4]{};
// The cursor where a grant found it, in client pixels, read by the thread that asked for input (the window's thread at
// the menu key, a mod's own thread for its request), so that the holder's first frame starts its pointer there with no
// call into the system on the present thread (D343: under Wine and Proton each such call is a round trip to the
// server, up to a millisecond). Packed: the holder's generation in the high 32 bits, then x and y, 16 bits each.
constinit std::atomic<std::uint64_t> g_grant_cursor{0};
// The shape a mod's holder asked for its pointer (D374): its generation above, GRACEUI_POINTER_* below.
constinit std::atomic<std::uint64_t> g_pointer_shape{0};
// The holder that named where its pointer starts (D374), and whether this game has given the mouse's motion at all.
constinit std::atomic<std::uint32_t> g_start_holder{0};
constinit std::atomic<bool> g_motion_seen{false};

// The game's cursor put aside (D442). GraceUI's own thread alone puts it there and brings it back (follow_cursor); the
// window's thread, which sees it move, puts it back in its place and says what it met.
constexpr LONG kAsideSide = 8;   // the pixels each way it may move in, at a corner of the client area
constexpr LONG kAsidePlace = 2;  // its place there, from the edges: a pixel or two of one the game draws
constexpr std::uint32_t kHeldLookMs = 1000;  // once its cursor is judged: whether the game still draws at all
constexpr LONG kAsideNear = 1;   // still its place: a scaled display's rounding (a cursor set there may land beside it)
enum class AsideEnd : std::uint8_t { none, no_motion, absolute };
constinit std::atomic<bool> g_aside{false};
constinit std::atomic<std::uint64_t> g_aside_at{0};          // its place, screen pixels: x above, y below
constinit std::atomic<std::uint64_t> g_aside_client{0};      // the same in client pixels
constinit std::atomic<std::uint64_t> g_aside_origin{0};      // the client area's own place then, for the way back
constinit std::atomic<AsideEnd> g_aside_end{AsideEnd::none};  // asked for by the window's thread
constinit std::atomic<std::uint64_t> g_pointer_client{0};    // the pointer as the present thread last moved it, client pixels
constinit std::atomic<std::uint32_t> g_cursor_wait{0};
constinit std::atomic<bool> g_system_cursor_off{false};
struct CursorLook {  // GraceUI's thread's alone
  std::uint32_t generation = 0;
  bool left = false;  // judged the game's to keep, for this holder
  bool loose = false;  // let go while the game draws nothing
  std::int64_t since = 0;
  std::int64_t next = 0;
  int doubt = 0;  // looks left to tell a game that sets its cursor from a mouse whose motion no longer comes
  grace::input::FreeCursor judged;
};
constinit CursorLook g_look{};
constinit grace::input::MotionWatch g_motion_watch{};  // the window's thread's alone
// The mouse's counts since GraceUI's thread last looked, and its own moves of the cursor, whose echo is no hand's.
constinit std::atomic<std::int32_t> g_look_x{0};
constinit std::atomic<std::int32_t> g_look_y{0};
constinit grace::abi::SpinLock g_echo_lock;
constinit grace::input::CursorEcho g_echo{};
// The wheel and the buttons as the game's window and the mouse itself give them (D496): the window's thread, the thread
// that reads DirectInput and the present thread, one at a time, for the holder of g_words_holder.
constinit grace::abi::SpinLock g_words_lock;
constinit grace::input::MouseWords g_words{};
constinit std::uint32_t g_words_holder = 0;
constinit std::uint8_t g_words_down = 0;           // the buttons as DirectInput last had them
constinit const void* g_words_device = nullptr;    // the DirectInput mouse listened to, and when it was last read
constinit std::int64_t g_words_read_at = 0;
constexpr std::int64_t kDeviceSilentMs = 1000;     // not read for so long: another is listened to
constinit std::atomic<bool> g_words_raw{false};    // raw input has given the mouse's word: DirectInput's is the same one
enum class Lost : std::uint8_t { none, wheel, button };
constinit std::atomic<Lost> g_words_lost{Lost::none};  // a word given for want of its message: GraceUI's thread looks where
constinit std::atomic<bool> g_words_unheard{false};    // one such had no message at all: the log's line, once a run
constinit std::atomic<bool> g_words_told{false};

constexpr std::uint64_t packed(LONG x, LONG y) noexcept {
  return (std::uint64_t{static_cast<std::uint32_t>(x)} << 32) | static_cast<std::uint32_t>(y);
}
constexpr POINT unpacked(std::uint64_t at) noexcept {
  return POINT{static_cast<LONG>(static_cast<std::uint32_t>(at >> 32)), static_cast<LONG>(static_cast<std::uint32_t>(at))};
}

// The present thread's: what it last fed Dear ImGui, and the holder's modifier keys as Dear ImGui last heard them (one
// bit each: left and right Shift, Ctrl, Alt and the Windows keys, in that order).
struct Fed {
  std::uint32_t generation;
  bool active;
  std::uint8_t modifiers;
  bool cursor_pending;  // a holder of the mouse whose start the grant's noted cursor has not given yet (D343)
};
constinit Fed g_fed{};

constexpr int kEventsPerFrame = 64;    // the holder's events handed to Dear ImGui in one frame at most
constexpr int kImGuiQueueLimit = 128;  // ... while Dear ImGui's own queue holds fewer than this (it keeps what it
                                       // defers, one change of a key or button per frame, D107)
constexpr int kImGuiReserve = 256;     // its queues' room, reserved at warm-up: the two limits above stay within it

const char* kind_name(Kind kind) noexcept {
  switch (kind) {
    case Kind::menu: return "the menu";
    case Kind::panel: return "a panel";
    case Kind::modal: return "a modal";
    case Kind::none: break;
  }
  return "nobody";
}

const char* closed_name(grace::input::Closed why) noexcept {
  using grace::input::Closed;
  switch (why) {
    case Closed::released: return "released";
    case Closed::menu_key: return "the menu key";
    case Closed::danger: return "danger";
    case Closed::loading: return "loading";
    case Closed::focus_lost: return "focus lost";
    case Closed::no_render: return "2 s without a frame";
    case Closed::fault: return "a fault";
    case Closed::player: return "the player's exit";
    case Closed::page_key: return "a page key";
    case Closed::open_page: return "its mod opened GraceUI's menu on a page";
    case Closed::none: break;
  }
  return "none";
}

// Confines the cursor to the window's client area while a holder has the mouse (§5.2), keeping the clip it replaces.
// Answers whether it confined it.
bool confine_cursor(bool first) noexcept {
  const HWND target = g_window.load(std::memory_order_acquire);
  RECT client{};
  if (target == nullptr || !GetClientRect(target, &client)) {
    return false;
  }
  POINT corners[2] = {{client.left, client.top}, {client.right, client.bottom}};
  if (!ClientToScreen(target, &corners[0]) || !ClientToScreen(target, &corners[1])) {
    return false;
  }
  if (first) {
    RECT saved{};
    if (!GetClipCursor(&saved)) {
      return false;
    }
    g_saved_clip[0].store(saved.left, std::memory_order_relaxed);
    g_saved_clip[1].store(saved.top, std::memory_order_relaxed);
    g_saved_clip[2].store(saved.right, std::memory_order_relaxed);
    g_saved_clip[3].store(saved.bottom, std::memory_order_relaxed);
  }
  const RECT clip{corners[0].x, corners[0].y, corners[1].x, corners[1].y};
  ClipCursor(&clip);
  if (first) {
    g_clipped.store(true, std::memory_order_seq_cst);
  }
  return true;
}

// The grant's note (D343): where holder `generation`'s pointer starts, in client pixels. An older holder's note never
// replaces a newer one's (two threads may each note a grant of their own, D346).
void store_grant_note(std::uint32_t generation, POINT cursor) noexcept {
  const auto bits = [](LONG value) {
    return std::uint64_t{static_cast<std::uint16_t>(static_cast<std::int16_t>(std::clamp<LONG>(value, -32768, 32767)))};
  };
  const std::uint64_t note = (std::uint64_t{generation} << 32) | (bits(cursor.x) << 16) | bits(cursor.y);
  std::uint64_t seen = g_grant_cursor.load(std::memory_order_relaxed);
  // Generations count up and wrap, so newer is a positive difference.
  while (static_cast<std::int32_t>(static_cast<std::uint32_t>(seen >> 32) - generation) <= 0 &&
         !g_grant_cursor.compare_exchange_weak(seen, note, std::memory_order_release, std::memory_order_relaxed)) {
  }
}

// Notes where the cursor is for the holder just granted (D343), after its confinement: a confined cursor is noted
// inside the client area, where the clip leaves it. A cursor that cannot be read leaves the note as it was.
void note_grant_cursor(std::uint32_t generation, bool confined) noexcept {
  const HWND target = g_window.load(std::memory_order_acquire);
  POINT cursor{};
  if (g_aside.load(std::memory_order_acquire)) {
    store_grant_note(generation, unpacked(g_pointer_client.load(std::memory_order_relaxed)));
    return;  // still put aside for the holder before it (D442): the pointer goes on from where that one's stood
  }
  if (target == nullptr || !GetCursorPos(&cursor) || !ScreenToClient(target, &cursor)) {
    return;
  }
  RECT client{};
  if (confined && GetClientRect(target, &client) && client.right > 0 && client.bottom > 0) {
    cursor.x = std::clamp<LONG>(cursor.x, 0, client.right - 1);
    cursor.y = std::clamp<LONG>(cursor.y, 0, client.bottom - 1);
  }
  store_grant_note(generation, cursor);
}

// The holder named where its pointer starts (D374), in back-buffer pixels: noted in client pixels, within the client
// area, and the system cursor put there too while the game's window is in front, so that a game that leaves its cursor
// free shows the pointer from the same place.
void note_grant_point(std::uint32_t generation, float x, float y) noexcept {
  const HWND target = g_window.load(std::memory_order_acquire);
  const std::uint32_t buffer_width = g_buffer_width.load(std::memory_order_relaxed);
  const std::uint32_t buffer_height = g_buffer_height.load(std::memory_order_relaxed);
  const std::int32_t client_width = g_client_width.load(std::memory_order_relaxed);
  const std::int32_t client_height = g_client_height.load(std::memory_order_relaxed);
  const auto to_client = [](float value, std::uint32_t buffer, std::int32_t client) {
    const float scaled = buffer > 0 && client > 0 ? value * static_cast<float>(client) / static_cast<float>(buffer)
                                                  : value;
    return static_cast<LONG>(std::lround(std::clamp(scaled, 0.0f, static_cast<float>(std::max(client, 1) - 1))));
  };
  POINT point{to_client(x, buffer_width, client_width), to_client(y, buffer_height, client_height)};
  store_grant_note(generation, point);
  if (target != nullptr && GetForegroundWindow() == target && !g_aside.load(std::memory_order_acquire) &&
      ClientToScreen(target, &point)) {
    SetCursorPos(point.x, point.y);
  }
}

// Whether the player is in the game's window: behind another program's the cursor is not GraceUI's to move or confine,
// whatever the game has yet to hear of it (a game that hangs hears nothing).
bool player_here(HWND target) noexcept {
  return target != nullptr && GetForegroundWindow() == GetAncestor(target, GA_ROOT);
}

void restore_cursor() noexcept {
  if (!g_clipped.exchange(false, std::memory_order_acq_rel)) {
    return;
  }
  const HWND target = g_window.load(std::memory_order_acquire);
  if (!player_here(target)) {
    // The system gives a confinement up as another window comes to the front, and the game's own is for its return:
    // only what may still stand of GraceUI's is taken off.
    RECT now{};
    RECT client{};
    POINT origin{};
    if (GetClipCursor(&now) && target != nullptr && GetClientRect(target, &client) && ClientToScreen(target, &origin) &&
        now.left >= origin.x && now.top >= origin.y && now.right <= origin.x + client.right &&
        now.bottom <= origin.y + client.bottom) {
      ClipCursor(nullptr);
    }
    return;
  }
  const RECT saved{g_saved_clip[0].load(std::memory_order_relaxed), g_saved_clip[1].load(std::memory_order_relaxed),
                   g_saved_clip[2].load(std::memory_order_relaxed), g_saved_clip[3].load(std::memory_order_relaxed)};
  ClipCursor(&saved);
}

bool ready() noexcept {
  const std::int64_t last = g_capture.last_render();
  return g_filtered.load(std::memory_order_acquire) && !g_off.load(std::memory_order_acquire) &&
         state::bound.load(std::memory_order_relaxed) && state::renderer_ready.load(std::memory_order_relaxed) &&
         state::atlas_ready.load(std::memory_order_relaxed) && !state::render_off.load(std::memory_order_relaxed) &&
         last != 0 && now_ms() - last <= grace::input::kNoRenderMs;
}

std::uint32_t world_flags() noexcept {
  std::uint32_t flags = session::world().combined();
#if defined(GRACEUI_TEST_EXPORTS)
  flags |= g_test_world.load(std::memory_order_acquire);
#endif
  return flags;
}

// The holder's conditions as they are now (grace::input::ReadConditions): read before a grant and again after it, and
// by every writer's settle() (D129, D143).
grace::input::Conditions read_conditions(const void*) noexcept {
  const std::uint32_t flags = world_flags();
  grace::input::Conditions conditions;
  conditions.ready = ready() && g_in_front.load(std::memory_order_acquire);  // nothing is granted behind another app
  conditions.danger = (flags & GRACEUI_WORLD_DANGER) != 0;
  conditions.loading = (flags & GRACEUI_WORLD_LOADING) != 0;
  conditions.game_menu = (flags & GRACEUI_WORLD_GAME_MENU) != 0;
  conditions.off = g_off.load(std::memory_order_acquire) || state::render_off.load(std::memory_order_acquire);
  return conditions;
}

// ---- Feeding Dear ImGui (present thread).

// Dear ImGui forgets the last holder's input: its own queue emptied (keeping its room), every key and button released.
void forget_input(ImGuiIO& io) noexcept {
  ImGui::GetCurrentContext()->InputEventsQueue.resize(0);
  io.ClearInputKeys();
  io.ClearInputMouse();
  g_fed = Fed{};
}

ImGuiKey imgui_key(const HolderEvent& event) noexcept {
  switch (event.key) {
    case 0x2A: return ImGuiKey_LeftShift;
    case 0x36: return ImGuiKey_RightShift;
    case 0x1D: return ImGuiKey_LeftCtrl;
    case 0x9D: return ImGuiKey_RightCtrl;
    case 0x38: return ImGuiKey_LeftAlt;
    case 0xB8: return ImGuiKey_RightAlt;
    case 0xDB: return ImGuiKey_LeftSuper;
    case 0xDC: return ImGuiKey_RightSuper;
    default: break;
  }
  const LPARAM lparam = (LPARAM{event.key & 0x7F} << 16) | ((event.key & 0x80) != 0 ? LPARAM{1} << 24 : 0);
  return ImGui_ImplWin32_KeyEventToImGuiKey(static_cast<WPARAM>(event.vk), lparam);
}

// A modifier's state as Dear ImGui must hear it (ImGuiMod_*), from the left and right keys the holder saw: GetKeyState
// would answer for the present thread, which need not be the window's.
void feed_modifier(ImGuiIO& io, ImGuiKey key, bool down) noexcept {
  unsigned bit = 0;
  ImGuiKey mod = ImGuiKey_None;
  switch (key) {
    case ImGuiKey_LeftShift: bit = 0; mod = ImGuiMod_Shift; break;
    case ImGuiKey_RightShift: bit = 1; mod = ImGuiMod_Shift; break;
    case ImGuiKey_LeftCtrl: bit = 2; mod = ImGuiMod_Ctrl; break;
    case ImGuiKey_RightCtrl: bit = 3; mod = ImGuiMod_Ctrl; break;
    case ImGuiKey_LeftAlt: bit = 4; mod = ImGuiMod_Alt; break;
    case ImGuiKey_RightAlt: bit = 5; mod = ImGuiMod_Alt; break;
    case ImGuiKey_LeftSuper: bit = 6; mod = ImGuiMod_Super; break;
    case ImGuiKey_RightSuper: bit = 7; mod = ImGuiMod_Super; break;
    default: return;
  }
  const unsigned modifiers = down ? g_fed.modifiers | (1u << bit) : g_fed.modifiers & ~(1u << bit);
  g_fed.modifiers = static_cast<std::uint8_t>(modifiers);
  io.AddKeyEvent(mod, (modifiers & (3u << (bit & ~1u))) != 0);
}

float scaled(std::int32_t value, std::uint32_t buffer, std::int32_t client) noexcept {
  return client > 0 ? static_cast<float>(value) * static_cast<float>(buffer) / static_cast<float>(client)
                    : static_cast<float>(value);
}

void feed(ImGuiIO& io, const HolderEvent& event, std::uint32_t width, std::uint32_t height) noexcept {
  switch (event.type) {
    case HolderEvent::Type::key: {
      const ImGuiKey key = imgui_key(event);
      if (key == ImGuiKey_None) {
        return;
      }
      feed_modifier(io, key, event.down != 0);
      io.AddKeyEvent(key, event.down != 0);
      return;
    }
    case HolderEvent::Type::character:
      io.AddInputCharacter(static_cast<unsigned int>(event.a));
      return;
    case HolderEvent::Type::mouse_move:
      io.AddMousePosEvent(scaled(event.a, width, g_client_width.load(std::memory_order_relaxed)),
                          scaled(event.b, height, g_client_height.load(std::memory_order_relaxed)));
      return;
    case HolderEvent::Type::mouse_button:
      if (event.key < ImGuiMouseButton_COUNT) {
        io.AddMouseButtonEvent(event.key, event.down != 0);
      }
      return;
    case HolderEvent::Type::wheel:
      io.AddMouseWheelEvent(-static_cast<float>(event.b) / 120.0f, static_cast<float>(event.a) / 120.0f);
      return;
    case HolderEvent::Type::none: return;
  }
}

// The menu's own mouse (§5.5): the menu holder's events, in the pixels Dear ImGui is fed (the Grace pointer's), to
// GraceUI's thread. Its last position, for a button or the wheel, which carry none: the present thread's.
constinit float g_menu_x = -1.0f;
constinit float g_menu_y = -1.0f;

bool menu_holds(const Holder& holder) noexcept { return holder.kind == Kind::menu && holder.owner == 0; }

void to_menu(const HolderEvent& event, std::uint32_t width, std::uint32_t height) noexcept {
  switch (event.type) {
    case HolderEvent::Type::mouse_move:
      g_menu_x = scaled(event.a, width, g_client_width.load(std::memory_order_relaxed));
      g_menu_y = scaled(event.b, height, g_client_height.load(std::memory_order_relaxed));
      menu::pointer(0, g_menu_x, g_menu_y, 0.0f, event.generation);
      return;
    case HolderEvent::Type::mouse_button:
      // The left button; the right, which turns a map (D305) and moves a graph (D362); the wheel held, which moves
      // either (D509). The others do nothing in the menu.
      if (event.key <= 2 && g_menu_x >= 0.0f) {
        menu::pointer(event.down != 0 ? 1 : 2, g_menu_x, g_menu_y, 0.0f, event.generation,
                      static_cast<std::uint8_t>(event.key));
      }
      return;
    case HolderEvent::Type::wheel:
      if (event.a != 0 && g_menu_x >= 0.0f) {
        menu::pointer(3, g_menu_x, g_menu_y, static_cast<float>(event.a) / 120.0f, event.generation);
      }
      return;
    case HolderEvent::Type::key:
    case HolderEvent::Type::character:
    case HolderEvent::Type::none:
      return;
  }
}

// The holder's pad, as XInput's detour last saw it with the opening press held back, into Dear ImGui's pad keys (its
// Win32 backend's own gamepad code is compiled out, §5.4).
void feed_pad(ImGuiIO& io, std::uint32_t generation) noexcept {
  grace::input::HolderPad view;
  if (!g_pads.holder_view(generation, view)) {
    io.BackendFlags &= ~ImGuiBackendFlags_HasGamepad;
    return;
  }
  io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
  const grace::input::Pad& pad = view.pad;
  const auto button = [&](ImGuiKey key, std::uint16_t mask) { io.AddKeyEvent(key, (pad.buttons & mask) != 0); };
  const auto analog = [&](ImGuiKey key, float value, float rest, float full) {
    float amount = (value - rest) / (full - rest);
    amount = amount < 0.0f ? 0.0f : amount > 1.0f ? 1.0f : amount;
    io.AddKeyAnalogEvent(key, amount > 0.10f, amount);
  };
  button(ImGuiKey_GamepadStart, 0x0010);
  button(ImGuiKey_GamepadBack, 0x0020);
  button(ImGuiKey_GamepadFaceLeft, 0x4000);   // X
  button(ImGuiKey_GamepadFaceRight, 0x2000);  // B
  button(ImGuiKey_GamepadFaceUp, 0x8000);     // Y
  button(ImGuiKey_GamepadFaceDown, 0x1000);   // A
  button(ImGuiKey_GamepadDpadLeft, 0x0004);
  button(ImGuiKey_GamepadDpadRight, 0x0008);
  button(ImGuiKey_GamepadDpadUp, 0x0001);
  button(ImGuiKey_GamepadDpadDown, 0x0002);
  button(ImGuiKey_GamepadL1, 0x0100);
  button(ImGuiKey_GamepadR1, 0x0200);
  button(ImGuiKey_GamepadL3, 0x0040);
  button(ImGuiKey_GamepadR3, 0x0080);
  const float threshold = grace::input::kTriggerThreshold;
  analog(ImGuiKey_GamepadL2, pad.left_trigger, threshold, 255.0f);
  analog(ImGuiKey_GamepadR2, pad.right_trigger, threshold, 255.0f);
  const float left = grace::input::kLeftStickDeadzone;
  const float right = grace::input::kRightStickDeadzone;
  analog(ImGuiKey_GamepadLStickLeft, pad.left_x, -left, -32768.0f);
  analog(ImGuiKey_GamepadLStickRight, pad.left_x, left, 32767.0f);
  analog(ImGuiKey_GamepadLStickUp, pad.left_y, left, 32767.0f);
  analog(ImGuiKey_GamepadLStickDown, pad.left_y, -left, -32768.0f);
  analog(ImGuiKey_GamepadRStickLeft, pad.right_x, -right, -32768.0f);
  analog(ImGuiKey_GamepadRStickRight, pad.right_x, right, 32767.0f);
  analog(ImGuiKey_GamepadRStickUp, pad.right_y, right, 32767.0f);
  analog(ImGuiKey_GamepadRStickDown, pad.right_y, -right, -32768.0f);
}

}  // namespace

grace::input::Capture& capture() noexcept { return g_capture; }
grace::input::KeyboardLedger& keyboard() noexcept { return g_keyboard; }
grace::input::MouseLedger& mouse() noexcept { return g_mouse; }
grace::input::PadLedger& pads() noexcept { return g_pads; }
grace::input::MessageRules& messages() noexcept { return g_messages; }
grace::input::Hotkeys& hotkeys() noexcept { return g_hotkeys; }

namespace {

constinit grace::abi::SpinLock g_page_keys_lock;
constinit std::vector<PageKey>* g_page_keys = nullptr;  // made at the first page key, never freed (process exit)
constinit std::atomic<std::uint64_t> g_page_keys_revision{0};

}  // namespace

void add_page_key(std::uint32_t id, std::string_view space, std::string_view page) {
  PageKey key{id, std::string(space), std::string(page)};
  g_page_keys_lock.lock();
  try {
    if (g_page_keys == nullptr) {
      g_page_keys = new std::vector<PageKey>();
    }
    g_page_keys->push_back(std::move(key));
  } catch (...) {
    g_page_keys_lock.unlock();
    throw;
  }
  g_page_keys_lock.unlock();
  g_page_keys_revision.fetch_add(1, std::memory_order_acq_rel);
}

std::vector<PageKey> page_keys() {
  std::vector<PageKey> out;
  g_page_keys_lock.lock();
  try {
    if (g_page_keys != nullptr) {
      std::erase_if(*g_page_keys, [](const PageKey& key) { return !g_hotkeys.page_key(key.id); });
      out = *g_page_keys;
    }
  } catch (...) {
    g_page_keys_lock.unlock();
    throw;
  }
  g_page_keys_lock.unlock();
  return out;
}

std::uint64_t page_keys_revision() noexcept { return g_page_keys_revision.load(std::memory_order_acquire); }
grace::input::PadChords& chords() noexcept { return g_chords; }

grace::input::Aside chord_aside() noexcept {
  if (const Holder now = g_capture.holder();
      (now.holds() && !now.mouse_alone()) || g_capture.withheld(grace::input::want_pad)) {
    return grace::input::Aside::holder;
  }
  // Exactly when request_input would answer not_now (D204, proposal 0005 §3), or in the notice-only mode.
  const grace::input::Conditions now = read_conditions(nullptr);
  if (!now.ready || now.off || now.danger || now.loading || now.game_menu || session::notice_only()) {
    return grace::input::Aside::not_now;
  }
  return grace::input::Aside::none;
}

grace::input::KeyBits hidden_keys() noexcept {
  // A hotkey's press under way, and the menu's key; a key bound with no modifier is hidden from a fresh press alone, as
  // KeyboardLedger's `fresh` (D280).
  grace::input::KeyBits hidden = g_hotkeys.held();
  hidden.set(menu_key());
  return hidden;
}

std::int64_t now_ms() noexcept { return static_cast<std::int64_t>(GetTickCount64()); }

grace::input::Key menu_key() noexcept { return g_messages.menu_key(); }

void set_menu_key(grace::input::Key key) noexcept { g_messages.set_menu_key(key); }

grace::input::KeptBindings& kept_bindings() noexcept { return g_kept_bindings; }

namespace {

// The holder's event as its mod gets it (D176): a pointer's position in the back buffer's pixels, the wheel in notches.
grace::input::Mail mail_of(const HolderEvent& event) noexcept {
  grace::input::Mail mail;
  mail.generation = event.generation;
  mail.x = g_pointer_x.load(std::memory_order_relaxed);
  mail.y = g_pointer_y.load(std::memory_order_relaxed);
  switch (event.type) {
    case HolderEvent::Type::key:
      mail.kind = grace::input::MailKind::key;
      mail.key = event.vk;
      mail.place = event.key;
      mail.modifiers = event.extra & 0x7u;
      mail.pressed = event.down;
      mail.repeat = (event.extra & kExtraRepeat) != 0 ? 1 : 0;
      break;
    case HolderEvent::Type::character:
      mail.kind = grace::input::MailKind::character;
      mail.code_point = static_cast<std::uint32_t>(event.a);
      break;
    case HolderEvent::Type::mouse_move: {
      const float x = scaled(event.a, g_buffer_width.load(std::memory_order_relaxed),
                             g_client_width.load(std::memory_order_relaxed));
      const float y = scaled(event.b, g_buffer_height.load(std::memory_order_relaxed),
                             g_client_height.load(std::memory_order_relaxed));
      g_pointer_x.store(x, std::memory_order_relaxed);
      g_pointer_y.store(y, std::memory_order_relaxed);
      mail.kind = grace::input::MailKind::pointer;
      mail.x = x;
      mail.y = y;
      break;
    }
    case HolderEvent::Type::mouse_button:
      mail.kind = grace::input::MailKind::pointer;
      mail.button_event = 1;
      mail.button = event.key;
      mail.pressed = event.down;
      break;
    case HolderEvent::Type::wheel:
      mail.kind = grace::input::MailKind::pointer;
      mail.wheel_y = static_cast<float>(event.a) / WHEEL_DELTA;
      mail.wheel_x = static_cast<float>(event.b) / WHEEL_DELTA;
      break;
    case HolderEvent::Type::none: break;
  }
  return mail;
}

}  // namespace

void relative_motion(MotionSource source, std::int32_t dx, std::int32_t dy) noexcept {
  if (dx == 0 && dy == 0) {
    return;
  }
  g_motion_seen.store(true, std::memory_order_relaxed);  // this game gives the mouse's motion (D374)
  const Holder holder = g_capture.holder();
  if (holder.phase != Phase::active || !holder.takes(grace::input::want_mouse)) {
    return;  // the game's motion: GraceUI counts the mouse's only while a holder has it
  }
  const std::int64_t now = now_ms();
  g_echo_lock.lock();
  const bool echo = g_echo.heard(dx, dy, now);
  g_echo_lock.unlock();
  if (echo) {
    return;  // GraceUI's own move of the cursor (D442)
  }
  // The camera's while the player turns it (D540): the pointer stays where it is. It has come all the same, so that the
  // cursor stays put aside (D442) and its place is not taken for the pointer's afterwards (D546).
  const bool camera = g_capture.looking();
  g_motion_holder.store(holder.generation, std::memory_order_relaxed);
  if (source == MotionSource::raw_input || now - g_motion_raw_at.load(std::memory_order_relaxed) >= kMotionLiveMs) {
    g_look_x.fetch_add(dx, std::memory_order_relaxed);
    g_look_y.fetch_add(dy, std::memory_order_relaxed);
  }
  if (source == MotionSource::raw_input) {
    g_motion_raw_x.fetch_add(camera ? 0 : dx, std::memory_order_relaxed);
    g_motion_raw_y.fetch_add(camera ? 0 : dy, std::memory_order_relaxed);
    g_motion_raw_at.store(now, std::memory_order_relaxed);
  } else if (now - g_motion_raw_at.load(std::memory_order_relaxed) >= kMotionLiveMs) {
    g_motion_dinput_x.fetch_add(camera ? 0 : dx, std::memory_order_relaxed);
    g_motion_dinput_y.fetch_add(camera ? 0 : dy, std::memory_order_relaxed);
    g_motion_dinput_at.store(now, std::memory_order_relaxed);
  }
}

namespace {

// Under g_words_lock: the ledger is this holder's, begun empty with it.
void words_for(const Holder& holder) noexcept {
  if (g_words_holder != holder.generation) {
    g_words_holder = holder.generation;
    g_words.forget();
  }
}

bool mouse_holder(const Holder& holder) noexcept {
  return holder.phase == Phase::active && holder.takes(grace::input::want_mouse);
}

// The mouse's own buttons are the hand's; Windows' messages name them as the player has set them (left-handed).
unsigned named_button(unsigned button) noexcept {
  return button < 2 && GetSystemMetrics(SM_SWAPBUTTON) != 0 ? 1 - button : button;
}

}  // namespace

void raw_mouse(std::uint16_t flags, std::int16_t travel) noexcept {
  g_words_raw.store(true, std::memory_order_relaxed);
  if (flags == 0) {
    return;
  }
  const Holder holder = g_capture.holder();
  if (!mouse_holder(holder)) {
    return;
  }
  using grace::input::MouseWord;
  const std::int64_t now = now_ms();
  MouseWord words[2 * MouseWord::kButtons + 2];
  std::size_t count = 0;
  for (unsigned i = 0; i < MouseWord::kButtons; ++i) {  // RI_MOUSE_LEFT_BUTTON_DOWN, _UP, then each button's pair
    if ((flags & (1u << (2 * i))) != 0) {
      words[count++] = MouseWord{MouseWord::down(named_button(i)), 1};
    }
    if ((flags & (2u << (2 * i))) != 0) {
      words[count++] = MouseWord{MouseWord::up(named_button(i)), 1};
    }
  }
  if ((flags & (RI_MOUSE_WHEEL | RI_MOUSE_HWHEEL)) != 0 && travel != 0) {
    words[count++] = MouseWord{(flags & RI_MOUSE_WHEEL) != 0 ? MouseWord::kWheel : MouseWord::kSideWheel, travel};
  }
  g_words_lock.lock();
  words_for(holder);
  for (std::size_t i = 0; i < count; ++i) {
    g_words.mouse(words[i], now);
  }
  g_words_lock.unlock();
}

void direct_mouse(const void* device, const std::uint8_t (&buttons)[8], std::int32_t travel) noexcept {
  if (g_words_raw.load(std::memory_order_relaxed)) {
    return;  // raw input tells the same
  }
  using grace::input::MouseWord;
  std::uint8_t down = 0;
  for (unsigned i = 0; i < MouseWord::kButtons; ++i) {
    down = static_cast<std::uint8_t>(down | ((buttons[i] & 0x80u) != 0 ? 1u << i : 0u));
  }
  const Holder holder = g_capture.holder();
  const std::int64_t now = now_ms();
  g_words_lock.lock();
  if (device != g_words_device && g_words_device != nullptr && now - g_words_read_at < kDeviceSilentMs) {
    g_words_lock.unlock();
    return;  // another mod's mouse beside the game's: each notch would count twice
  }
  const bool same = g_words_holder == holder.generation && device == g_words_device;
  g_words_device = device;
  g_words_read_at = now;
  const std::uint8_t changed = same ? static_cast<std::uint8_t>(down ^ g_words_down) : std::uint8_t{0};
  g_words_down = down;  // a new holder's first read says only what is held already
  if (mouse_holder(holder)) {
    words_for(holder);
    for (unsigned i = 0; changed != 0 && i < MouseWord::kButtons; ++i) {
      if ((changed & (1u << i)) != 0) {
        const unsigned button = named_button(i);
        g_words.mouse(MouseWord{(down & (1u << i)) != 0 ? MouseWord::down(button) : MouseWord::up(button), 1}, now);
      }
    }
    if (travel != 0) {
      g_words.mouse(MouseWord{MouseWord::kWheel, travel}, now);
    }
  }
  g_words_lock.unlock();
}

grace::input::MouseWord window_mouse(grace::input::MouseWord word) noexcept {
  const Holder holder = g_capture.holder();
  if (!mouse_holder(holder)) {
    return word;
  }
  g_words_lock.lock();
  words_for(holder);
  const grace::input::MouseWord rest = g_words.window(word, now_ms());
  g_words_lock.unlock();
  return rest;
}

bool pointer_by_motion() noexcept {
  if (g_aside.load(std::memory_order_acquire)) {
    return true;  // the cursor is at its corner, and says nothing of where the player points (D442)
  }
  const Holder holder = g_capture.holder();
  if (holder.generation == 0) {
    return false;
  }
  // A holder that named its pointer's start (D374) follows the motion from its grant, in a game that gives motion:
  // the window's positions are where the game keeps its cursor (its centre), which would take the pointer from there.
  return g_motion_holder.load(std::memory_order_relaxed) == holder.generation ||
         (g_start_holder.load(std::memory_order_relaxed) == holder.generation &&
          g_motion_seen.load(std::memory_order_relaxed));
}

void absolute_motion() noexcept {
  if (g_aside.load(std::memory_order_acquire)) {
    g_aside_end.store(AsideEnd::absolute, std::memory_order_release);  // its position is the pointer's: back with it (D442)
    hooks::wake();
  }
  g_motion_holder.store(0, std::memory_order_relaxed);
  g_start_holder.store(0, std::memory_order_relaxed);
}

namespace {

// The turning of the camera began or ended: its mod, or the list GraceUI draws for it, is told.
void tell_look(std::uint32_t generation, bool begun) noexcept {
  hooks::wake();  // a list under the pointer, whosever, lets go of it, or has it again (D558)
  grace::input::HolderMail* mail = g_mail.load(std::memory_order_acquire);
  if (mail == nullptr || !mail->active(generation)) {
    return;
  }
  grace::input::Mail told;
  told.kind = grace::input::MailKind::look;
  told.generation = generation;
  told.pressed = begun ? 1 : 0;
  mail->post(told);
}

// Whether `event` is the camera's rather than the holder's (GRACEUI_INPUT_LOOK, D540): the right button always, where
// the holder lets it; and while it is down, the pointer's moves, the wheel and the other buttons' presses. A release
// goes through: its press may have come before.
bool look_took(const HolderEvent& event) noexcept {
  if (event.type == HolderEvent::Type::mouse_button && event.key == GRACEUI_BUTTON_RIGHT &&
      g_capture.may_look(event.generation)) {
    if (g_capture.look(event.generation, event.down != 0)) {
      tell_look(event.generation, event.down != 0);
    }
    return true;
  }
  return g_capture.looking() &&
         (event.type == HolderEvent::Type::mouse_move || event.type == HolderEvent::Type::wheel ||
          (event.type == HolderEvent::Type::mouse_button && event.down != 0));
}

// Whether `event` is the pointer's on another list of the holder's mod, which has it there (D549). Every road the mouse
// comes by asks this: the window's messages, its own motion (D232) and the words another window took (D496).
bool beside_took(const HolderEvent& event) noexcept {
  return lists::any_pointed() &&
         (event.type == HolderEvent::Type::mouse_move || event.type == HolderEvent::Type::wheel ||
          event.type == HolderEvent::Type::mouse_button) &&
         lists::pointer_took(mail_of(event));
}

}  // namespace

void let_look(std::uint32_t generation, bool may) noexcept {
  g_capture.let_look(generation, may);
  if (!may && g_capture.look(generation, false)) {
    tell_look(generation, false);
  }
}

void push_event(HolderEvent event) noexcept {
  if (look_took(event)) {
    return;
  }
  if (beside_took(event)) {
    return;
  }
  if (!g_events.push(event) && g_events.dropped() == 1) {
    log_line("the holder's input came faster than its frames: some was dropped");
  }
  grace::input::HolderMail* mail = g_mail.load(std::memory_order_acquire);
  if (mail != nullptr && mail->active(event.generation)) {
    const grace::input::Mail posted = mail_of(event);
    if (posted.kind != grace::input::MailKind::none) {
      mail->post(posted);
    }
  }
}

// Its mod's poll has a holder's event (D212); or GraceUI's own thread, for a panel whose list it draws (D520).
void notify_mail(std::uint16_t owner) noexcept {
  if (owner == lists::kOwner) {
    hooks::wake();
  } else {
    wake::signal(owner);
  }
}

void make_holder_mail() {
  if (g_mail.load(std::memory_order_acquire) == nullptr) {
    auto* mail = new grace::input::HolderMail();  // never freed: GraceUI never unloads
    mail->set_notify(&notify_mail);
    g_mail.store(mail, std::memory_order_release);
  }
}

grace::input::HolderMail* holder_mail() noexcept { return g_mail.load(std::memory_order_acquire); }

void holder_mail_enabled(std::uint32_t generation) noexcept {
  // The enable above, the holder below; closed() pairs with it (its close, then its end): one of the two sees the other.
  std::atomic_thread_fence(std::memory_order_seq_cst);
  const Holder now = g_capture.holder();
  if (now.holds() && now.generation == generation) {
    return;  // still holding: its close routine posts its end
  }
  if (grace::input::HolderMail* mail = g_mail.load(std::memory_order_acquire); mail != nullptr) {
    const grace::input::LastClose last = g_capture.last_close();
    const auto why = last.holder.generation == generation ? last.why : grace::input::Closed::released;
    mail->end(generation, static_cast<std::uint32_t>(why));  // once: end() takes the holder only if it is still active
  }
}

void buffer_size(std::uint32_t& width, std::uint32_t& height) noexcept {
  width = g_buffer_width.load(std::memory_order_relaxed);
  height = g_buffer_height.load(std::memory_order_relaxed);
}

void set_mod_caret(std::uint16_t owner, std::int32_t x, std::int32_t y, std::int32_t height) noexcept {
  g_caret_height.store(0, std::memory_order_relaxed);  // never half of one caret and half of another
  g_caret_owner.store(owner, std::memory_order_relaxed);
  g_caret_x.store(x, std::memory_order_relaxed);
  g_caret_y.store(y, std::memory_order_relaxed);
  g_caret_height.store(height, std::memory_order_relaxed);
}

void set_window(HWND target, bool unicode) noexcept {
  const HWND before = g_window.exchange(target, std::memory_order_acq_rel);
  if (before != nullptr && before != target) {
    // The filter moved to the bound swap chain's window (M2): a holder's input came from the other one.
    closed(g_capture.close(grace::input::Closed::focus_lost, now_ms()));
    set_in_front(true);  // its own messages say otherwise from now
    log_line("the window procedure's filter moved to the bound swap chain's window");
  }
  RECT client{};
  if (GetClientRect(target, &client)) {
    set_client_size(client.right - client.left, client.bottom - client.top);
  }
  g_unicode.store(unicode, std::memory_order_relaxed);
  g_filtered.store(true, std::memory_order_release);
  log_line("the game's window procedure is filtered (%s window)", unicode ? "a Unicode" : "an ANSI");
}

HWND window() noexcept { return g_window.load(std::memory_order_acquire); }
bool window_filtered() noexcept { return g_filtered.load(std::memory_order_acquire); }
bool window_unicode() noexcept { return g_unicode.load(std::memory_order_relaxed); }

void set_client_size(std::int32_t width, std::int32_t height) noexcept {
  g_client_width.store(width, std::memory_order_relaxed);
  g_client_height.store(height, std::memory_order_relaxed);
}

void window_moved() noexcept {
  if (g_clipped.load(std::memory_order_acquire) && g_capture.holder().takes(grace::input::want_mouse)) {
    g_reclip.store(true, std::memory_order_release);
    hooks::wake();  // GraceUI's thread confines it to the window's new place
  }
}

namespace {

bool holds_mouse() noexcept {
  const Holder now = g_capture.holder();
  return now.phase == Phase::active && now.takes(grace::input::want_mouse);
}

// The window's thread takes the system's cursor off the window, or gives it back: SetCursor counts on it alone.
void ask_window_thread() noexcept {
  const HWND target = g_window.load(std::memory_order_acquire);
  if (const std::uint32_t message = cursor_message(); target != nullptr && message != 0) {
    PostMessageW(target, message, 0, 0);
  }
}

// A place for the cursor in a corner of what is seen of the client area on its monitor, the far one first: one where a
// press reaches the game's window, not another over it (D442).
bool free_corner(HWND target, RECT& seen, POINT& place) noexcept {
  RECT client{};
  POINT origin{};
  MONITORINFO monitor{};
  monitor.cbSize = sizeof monitor;
  if (!GetClientRect(target, &client) || !ClientToScreen(target, &origin) ||
      !GetMonitorInfoW(MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST), &monitor)) {
    return false;
  }
  const RECT area{origin.x, origin.y, origin.x + client.right, origin.y + client.bottom};
  if (!IntersectRect(&seen, &area, &monitor.rcMonitor) || seen.right - seen.left < 8 * kAsideSide ||
      seen.bottom - seen.top < 8 * kAsideSide) {
    return false;
  }
  const LONG left = seen.left + kAsidePlace;
  const LONG right = seen.right - kAsidePlace;
  const LONG top = seen.top + kAsidePlace;
  const LONG bottom = seen.bottom - kAsidePlace;
  const HWND root = GetAncestor(target, GA_ROOT);
  for (const POINT corner : {POINT{right, bottom}, POINT{left, bottom}, POINT{right, top}, POINT{left, top}}) {
    if (const HWND on = WindowFromPoint(corner); on != nullptr && GetAncestor(on, GA_ROOT) == root) {
      place = corner;
      return true;
    }
  }
  return false;
}

// The cursor to a free corner of the client area, kept within a few pixels there (D442). False, and nothing done, if
// there is none, the system refuses, or the player is in another program.
bool put_aside() noexcept {
  const HWND target = g_window.load(std::memory_order_acquire);
  RECT seen{};
  POINT place{};
  POINT origin{};
  POINT at{};
  if (!player_here(target) || !free_corner(target, seen, place) || !ClientToScreen(target, &origin) ||
      !GetCursorPos(&at)) {
    return false;
  }
  const bool before = g_aside.load(std::memory_order_relaxed);
  const std::uint64_t was[3] = {g_aside_at.load(std::memory_order_relaxed), g_aside_client.load(std::memory_order_relaxed),
                                g_aside_origin.load(std::memory_order_relaxed)};
  g_aside_client.store(packed(place.x - origin.x, place.y - origin.y), std::memory_order_relaxed);
  g_aside_origin.store(packed(origin.x, origin.y), std::memory_order_relaxed);
  g_aside_at.store(packed(place.x, place.y), std::memory_order_relaxed);
  g_aside.store(true, std::memory_order_release);  // before it moves: the move is not the pointer's
  g_echo_lock.lock();
  g_echo.moved(place.x - at.x, place.y - at.y, now_ms());
  g_echo_lock.unlock();
  RECT clip{};
  clip.left = std::clamp(place.x - kAsideSide / 2, seen.left, seen.right - kAsideSide);
  clip.top = std::clamp(place.y - kAsideSide / 2, seen.top, seen.bottom - kAsideSide);
  clip.right = clip.left + kAsideSide;
  clip.bottom = clip.top + kAsideSide;
  if (ClipCursor(&clip) && SetCursorPos(place.x, place.y) && GetCursorPos(&at) &&
      std::abs(at.x - place.x) <= kAsideSide && std::abs(at.y - place.y) <= kAsideSide) {
    return true;
  }
  g_aside_at.store(was[0], std::memory_order_relaxed);
  g_aside_client.store(was[1], std::memory_order_relaxed);
  g_aside_origin.store(was[2], std::memory_order_relaxed);
  g_aside.store(before, std::memory_order_release);
  confine_cursor(false);
  return false;
}

// Where the pointer stands, on the screen, for a cursor that comes back; only one still at its corner is moved, so that
// a player already elsewhere keeps their mouse.
void bring_back() noexcept {
  if (!g_aside.load(std::memory_order_acquire)) {
    return;
  }
  const POINT place = unpacked(g_aside_at.load(std::memory_order_relaxed));
  const POINT origin = unpacked(g_aside_origin.load(std::memory_order_relaxed));
  const POINT pointer = unpacked(g_pointer_client.load(std::memory_order_relaxed));
  if (POINT at{}; GetCursorPos(&at) && std::abs(at.x - place.x) <= kAsideSide && std::abs(at.y - place.y) <= kAsideSide) {
    SetCursorPos(origin.x + pointer.x, origin.y + pointer.y);  // by where the window was: it may be minimised by now
  }
  g_aside.store(false, std::memory_order_release);
}

// The cursor to a corner that is free now, or back to the pointer if there is none.
void put_aside_again() noexcept {
  if (!put_aside()) {
    confine_cursor(false);
    bring_back();
  }
}

// The pointer follows the cursor's position from now on, for this holder.
void follow_position(const char* why) noexcept {
  g_look.left = true;
  g_cursor_wait.store(kHeldLookMs, std::memory_order_relaxed);
  absolute_motion();
  g_motion_seen.store(false, std::memory_order_relaxed);
  log_line("the pointer follows the game's cursor: %s", why);
}

// One look at the cursor for the holder that has the mouse, when it is due.
void look_at_cursor(const Holder& holder, bool moved_window) noexcept {
  const std::int64_t now = now_ms();
  if (g_look.generation != holder.generation) {
    const bool kept = g_look.generation != 0 && g_aside.load(std::memory_order_relaxed);  // handed on, still put aside
    g_look = CursorLook{};
    g_look.generation = holder.generation;
    g_look.since = now;
    if (kept) {
      g_motion_holder.store(holder.generation, std::memory_order_relaxed);
    }
  }
  const HWND target = g_window.load(std::memory_order_acquire);
  if (!player_here(target)) {
    // Another program is in front, and the game has not heard of it yet: nothing of the player's cursor is touched.
    if (moved_window) {
      g_reclip.store(true, std::memory_order_release);
    }
    g_look.next = now + grace::input::kCursorSlowMs;
    g_cursor_wait.store(static_cast<std::uint32_t>(grace::input::kCursorSlowMs), std::memory_order_relaxed);
    return;
  }
  if (const std::int64_t drawn = g_capture.last_render(); now - drawn > grace::input::kNoRenderMs) {
    // A game that hangs, or loads long: its menu can't be used, and the player's mouse is theirs until it draws again.
    if (!g_look.loose) {
      g_look.loose = true;
      ClipCursor(nullptr);
      bring_back();
    }
    g_look.next = now + grace::input::kCursorSlowMs;
    g_cursor_wait.store(static_cast<std::uint32_t>(grace::input::kCursorSlowMs), std::memory_order_relaxed);
    return;
  }
  if (g_look.loose) {
    g_look.loose = false;
    confine_cursor(false);
  }
  const AsideEnd end = g_aside_end.exchange(AsideEnd::none, std::memory_order_acq_rel);
  const bool aside = g_aside.load(std::memory_order_relaxed);
  if (aside && end == AsideEnd::none && moved_window) {
    put_aside_again();  // the window has moved: its corner with it
    return;
  }
  if (aside && end != AsideEnd::none) {
    confine_cursor(false);
    bring_back();
    if (end == AsideEnd::absolute) {
      follow_position("a tablet's or a remote desktop's");
      return;
    }
    g_look.doubt = 4;  // it moved with no motion for it: set by the game, or the motion no longer comes?
    g_look.next = now + grace::input::kCursorLookMs;
    g_cursor_wait.store(static_cast<std::uint32_t>(grace::input::kCursorLookMs), std::memory_order_relaxed);
    return;
  }
  if (g_look.left || now < g_look.next) {
    return;
  }
  if (aside) {
    // Its confinement is the system's to give up (another program's, the game's own), and a window may come over its
    // corner, where a press would be that window's: put aside again then.
    RECT clip{};
    const POINT place = unpacked(g_aside_at.load(std::memory_order_relaxed));
    const HWND on = WindowFromPoint(place);
    if ((GetClipCursor(&clip) && (clip.right - clip.left > 2 * kAsideSide || !PtInRect(&clip, place))) ||
        on == nullptr || GetAncestor(on, GA_ROOT) != GetAncestor(target, GA_ROOT)) {
      put_aside_again();
    }
    g_look.next = now + grace::input::kCursorSlowMs;
    g_cursor_wait.store(static_cast<std::uint32_t>(grace::input::kCursorSlowMs), std::memory_order_relaxed);
    return;
  }
  POINT at{};
  RECT client{};
  const std::int32_t dx = g_look_x.exchange(0, std::memory_order_relaxed);
  const std::int32_t dy = g_look_y.exchange(0, std::memory_order_relaxed);
  const bool seen = target != nullptr && GetCursorPos(&at) && ScreenToClient(target, &at) && GetClientRect(target, &client);
  if (seen && g_look.doubt > 0) {
    if (std::abs(at.x - client.right / 2) <= 2 && std::abs(at.y - client.bottom / 2) <= 2) {
      g_look.left = true;  // its camera's
      g_cursor_wait.store(kHeldLookMs, std::memory_order_relaxed);
      log_line("the game keeps its cursor at its centre: it is left there");
      return;
    }
    if (--g_look.doubt == 0) {
      follow_position("the mouse's motion no longer comes");
      return;
    }
  } else if (seen && g_look.judged.look(at.x, at.y, client.right, client.bottom, dx, dy) &&
             g_motion_seen.load(std::memory_order_relaxed) && put_aside()) {
    g_motion_holder.store(holder.generation, std::memory_order_relaxed);  // from now on the motion alone moves the pointer
    static std::atomic<bool> told{false};
    if (!told.exchange(true, std::memory_order_relaxed)) {
      log_line("the game leaves its cursor free: it is put aside while GraceUI has the mouse");
    }
  }
  const std::int64_t wait = now - g_look.since < grace::input::kCursorSoonMs ? grace::input::kCursorLookMs
                                                                              : grace::input::kCursorSlowMs;
  g_look.next = now + wait;
  g_cursor_wait.store(static_cast<std::uint32_t>(wait), std::memory_order_relaxed);
}

// Where the system's cursor was as a turn or a press did not come to the game's window (D496): what lies under it, by its
// kind and its place in the game's window, never by its name or its program's. GraceUI's thread's alone.
struct UnderCursor {
  Lost lost = Lost::none;
  bool known = false;   // the game's window and the cursor's place in it
  bool other = false;   // another window is there
  bool program = false;  // ... of another program
  bool top = false;     // ... kept on top
  RECT box{};           // ... and its place, from the client area's corner
  POINT at{};
  RECT client{};
};
constinit UnderCursor g_under{};

void look_under_cursor(Lost lost) noexcept {
  g_under = UnderCursor{};
  g_under.lost = lost;
  const HWND target = g_window.load(std::memory_order_acquire);
  POINT at{};
  POINT origin{};
  if (target == nullptr || !GetCursorPos(&at) || !ClientToScreen(target, &origin) ||
      !GetClientRect(target, &g_under.client)) {
    return;
  }
  g_under.known = true;
  g_under.at = POINT{at.x - origin.x, at.y - origin.y};
  const HWND under = WindowFromPoint(at);
  const HWND root = under != nullptr ? GetAncestor(under, GA_ROOT) : nullptr;
  if (root == nullptr || root == GetAncestor(target, GA_ROOT)) {
    return;
  }
  DWORD theirs = 0;
  DWORD ours = 0;
  GetWindowThreadProcessId(root, &theirs);
  GetWindowThreadProcessId(target, &ours);
  g_under.other = true;
  g_under.program = theirs != ours;
  g_under.top = (GetWindowLongPtrW(root, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
  if (GetWindowRect(root, &g_under.box)) {
    OffsetRect(&g_under.box, -origin.x, -origin.y);
  }
}

// Once a run, in graceui.log: a turn or a press whose message never came. Each line within its room (kLogTextBytes).
void tell_unheard_words() noexcept {
  if (g_words_told.load(std::memory_order_relaxed)) {
    return;
  }
  if (const Lost lost = g_words_lost.exchange(Lost::none, std::memory_order_acq_rel); lost != Lost::none) {
    look_under_cursor(lost);
  }
  if (!g_words_unheard.load(std::memory_order_acquire) || g_under.lost == Lost::none) {
    return;
  }
  g_words_told.store(true, std::memory_order_relaxed);
  const UnderCursor& was = g_under;
  const char* const what = was.lost == Lost::wheel ? "a turn of the wheel" : "a press";
  if (!was.known) {
    log_line("%s did not reach the game's window: heard from the mouse itself", what);
  } else if (!was.other) {
    log_line("%s did not reach the game's window under the cursor at %ld,%ld of %ldx%ld: heard from the mouse itself",
             what, was.at.x, was.at.y, was.client.right, was.client.bottom);
  } else {
    log_line("the game's mouse goes to %s window, %ldx%ld at %ld,%ld%s; the cursor at %ld,%ld of %ldx%ld: heard all the "
             "same",
             was.program ? "another program's" : "its other", was.box.right - was.box.left,
             was.box.bottom - was.box.top, was.box.left, was.box.top, was.top ? ", on top" : "", was.at.x, was.at.y,
             was.client.right, was.client.bottom);
  }
}

}  // namespace

void follow_cursor() noexcept {
  tell_unheard_words();
  const Holder now = g_capture.holder();
  const bool wanted = now.phase == Phase::active && now.takes(grace::input::want_mouse);
  const bool clipped = g_clipped.load(std::memory_order_acquire);
  bool moved = false;
  if (wanted && !clipped) {
    if (confine_cursor(true)) {
      ask_window_thread();
    }
    g_reclip.store(false, std::memory_order_relaxed);
  } else if (wanted && g_reclip.exchange(false, std::memory_order_acq_rel)) {
    moved = true;
    if (!g_aside.load(std::memory_order_acquire) && player_here(g_window.load(std::memory_order_acquire))) {
      confine_cursor(false);
    }
  } else if (!wanted && clipped) {
    restore_cursor();
    bring_back();  // once it is free to move
    ask_window_thread();
    g_look = CursorLook{};
    g_cursor_wait.store(0, std::memory_order_relaxed);
  } else if (!wanted && g_system_cursor_off.load(std::memory_order_acquire)) {
    ask_window_thread();  // taken for a holder gone before it was confined for it: given back all the same
  }
  if (wanted) {
    look_at_cursor(now, moved);
  }
}

std::uint32_t cursor_message() noexcept {
  static const std::uint32_t message = RegisterWindowMessageW(L"GraceUI.cursor");
  return message;
}

std::uint32_t cursor_wait_ms() noexcept { return g_cursor_wait.load(std::memory_order_relaxed); }

bool cursor_aside() noexcept { return g_aside.load(std::memory_order_acquire); }

bool system_cursor_off() noexcept { return g_system_cursor_off.load(std::memory_order_acquire); }

namespace {
constinit HCURSOR g_game_cursor = nullptr;  // the window's thread's alone: the system's cursor as the game had it
}

bool take_system_cursor() noexcept {
  if (!holds_mouse()) {
    return false;
  }
  const HCURSOR was = SetCursor(nullptr);
  if (!g_system_cursor_off.exchange(true, std::memory_order_acq_rel) || was != nullptr) {
    g_game_cursor = was;  // as the holder found it, or as the game has set it since
  }
  return true;
}

void follow_system_cursor() noexcept {
  if (take_system_cursor()) {
    static std::atomic<bool> told{false};
    if (!told.exchange(true, std::memory_order_relaxed)) {
      log_line("the system's cursor over the game: %s, off while GraceUI has the mouse",
               g_game_cursor != nullptr ? "one of the game's" : "none");
    }
  } else if (g_system_cursor_off.exchange(false, std::memory_order_acq_rel) && GetCursor() == nullptr) {
    SetCursor(g_game_cursor);
  }
}

void cursor_moved(std::int32_t x, std::int32_t y) noexcept {
  if (!g_aside.load(std::memory_order_acquire) || !holds_mouse()) {
    return;
  }
  const POINT place = unpacked(g_aside_client.load(std::memory_order_relaxed));
  if (std::abs(x - place.x) <= kAsideNear && std::abs(y - place.y) <= kAsideNear) {
    return;
  }
  const std::int64_t motion = std::max(g_motion_raw_at.load(std::memory_order_relaxed),
                                       g_motion_dinput_at.load(std::memory_order_relaxed));
  if (!g_motion_watch.moved(now_ms(), motion)) {
    g_motion_watch.forget();
    g_aside_end.store(AsideEnd::no_motion, std::memory_order_release);
    hooks::wake();
  } else {
    const POINT screen = unpacked(g_aside_at.load(std::memory_order_relaxed));
    SetCursorPos(screen.x, screen.y);
  }
}

void set_keyboard_code_page(std::uint32_t code_page) noexcept {
  g_keyboard_code_page.store(code_page, std::memory_order_relaxed);
}

std::uint32_t code_page() noexcept {
  const std::uint32_t forced = g_forced_code_page.load(std::memory_order_relaxed);
  return forced != 0 ? forced : g_keyboard_code_page.load(std::memory_order_relaxed);
}

bool caret_in_client(std::int32_t& x, std::int32_t& y, std::int32_t& height) noexcept {
  const std::int32_t caret_height = g_caret_height.load(std::memory_order_relaxed);
  const std::uint16_t caret_owner = g_caret_owner.load(std::memory_order_relaxed);
  const std::uint32_t window_owner = desk::focused_owner();
  if (caret_height <= 0 || (window_owner != 0 ? caret_owner != window_owner
                                              : caret_owner != 0 && g_capture.holder().owner != caret_owner)) {
    return false;  // none, or not that of what has the keyboard: a focused window's mod (G46), or the holder (D176)
  }
  const auto to_client = [](std::int32_t value, std::uint32_t buffer, std::int32_t client) {
    return buffer > 0 && client > 0 ? static_cast<std::int32_t>(static_cast<std::int64_t>(value) * client / buffer)
                                     : value;
  };
  const std::uint32_t buffer_width = g_buffer_width.load(std::memory_order_relaxed);
  const std::uint32_t buffer_height = g_buffer_height.load(std::memory_order_relaxed);
  const std::int32_t client_width = g_client_width.load(std::memory_order_relaxed);
  const std::int32_t client_height = g_client_height.load(std::memory_order_relaxed);
  x = to_client(g_caret_x.load(std::memory_order_relaxed), buffer_width, client_width);
  y = to_client(g_caret_y.load(std::memory_order_relaxed), buffer_height, client_height);
  height = to_client(caret_height, buffer_height, client_height);
  return true;
}

void buffer_to_client(std::int32_t& x, std::int32_t& y, std::int32_t& w, std::int32_t& h) noexcept {
  const auto to_client = [](std::int32_t value, std::uint32_t buffer, std::int32_t client) {
    return buffer > 0 && client > 0 ? static_cast<std::int32_t>(static_cast<std::int64_t>(value) * client / buffer)
                                     : value;
  };
  const std::uint32_t buffer_width = g_buffer_width.load(std::memory_order_relaxed);
  const std::uint32_t buffer_height = g_buffer_height.load(std::memory_order_relaxed);
  const std::int32_t client_width = g_client_width.load(std::memory_order_relaxed);
  const std::int32_t client_height = g_client_height.load(std::memory_order_relaxed);
  x = to_client(x, buffer_width, client_width);
  w = to_client(w, buffer_width, client_width);
  y = to_client(y, buffer_height, client_height);
  h = to_client(h, buffer_height, client_height);
}

namespace {

// A grant's Win32 side, once per holder: one log line, and the cursor for a holder of the mouse.
void note_granted(const Holder& holder, const PointerStart* start) noexcept;

}  // namespace

grace::input::Request request(std::uint16_t owner, Kind kind, std::uint8_t wants, const PointerStart* start) noexcept {
  const grace::input::Request answer = g_capture.request(owner, kind, wants, &read_conditions, nullptr, now_ms());
  if (answer.answer == grace::input::Answer::not_now) {
    closed(answer.holder);  // a holder granted, then ended at once by a claim made meanwhile (invariant 9)
    return answer;
  }
  if (answer.answer == grace::input::Answer::granted) {
    note_granted(answer.holder, start);
  }
  return answer;
}

grace::input::Request request_menu() noexcept {
  const Holder now = g_capture.holder();
  return now.mouse_alone() ? hand_to_menu(now.owner, grace::input::Closed::menu_key)
                           : request(0, Kind::menu, grace::input::want_all, nullptr);
}

grace::input::Request hand_to_menu(std::uint16_t owner, grace::input::Closed way) noexcept {
  const grace::input::Capture::Handover handed = g_capture.hand_to_menu(owner, &read_conditions, nullptr, now_ms(), way);
  if (handed.ended.holds()) {
    closed(handed.ended, handed.why);  // its mod hears why, after its other events (D176)
  }
  if (handed.request.answer == grace::input::Answer::not_now) {
    closed(handed.request.holder);  // the menu granted, then ended at once by a claim made meanwhile (invariant 9)
  } else if (handed.request.answer == grace::input::Answer::granted) {
    note_granted(handed.request.holder, nullptr);
  }
  return handed.request;
}

namespace {

void note_granted(const Holder& holder, const PointerStart* start) noexcept {
  if (g_last_granted.exchange(holder.generation, std::memory_order_acq_rel) != holder.generation) {
    log_line("%s holds input", kind_name(holder.kind));
    if ((holder.wants & grace::input::want_mouse) != 0) {
      hooks::wake();  // GraceUI's thread confines the cursor (follow_cursor, G46 §3.5)
      // Here, on the asking thread, not in the holder's first frame (D343, D346): inside the client area, where the
      // confinement that follows leaves it; or where the holder asked it to start (D374).
      if (start != nullptr) {
        g_start_holder.store(holder.generation, std::memory_order_relaxed);
        note_grant_point(holder.generation, start->x, start->y);
      } else {
        note_grant_cursor(holder.generation, true);
      }
    }
  }
}

}  // namespace

Holder set_wants(std::uint16_t owner, std::uint8_t wants) noexcept {
  const Holder before = g_capture.holder();
  const Holder now = g_capture.set_wants(owner, wants, now_ms());
  if (!now.holds() || now.generation != before.generation) {
    return now;
  }
  const bool had = before.takes(grace::input::want_mouse);
  const bool has = now.takes(grace::input::want_mouse);
  if (had && !has && g_capture.look(now.generation, false)) {
    tell_look(now.generation, false);  // the mouse is the game's altogether now
  }
  if (has && !had) {
    // Taken back: the pointer goes on from where it was hidden, and motion from before the drop is the game's.
    for (std::atomic<std::int32_t>* counts : {&g_motion_raw_x, &g_motion_raw_y, &g_motion_dinput_x, &g_motion_dinput_y}) {
      counts->store(0, std::memory_order_relaxed);
    }
  }
  if (has != had) {
    hooks::wake();  // GraceUI's thread confines or frees the cursor (follow_cursor, G46 §3.5)
  }
  return now;
}

bool set_pointer_shape(std::uint16_t owner, std::uint32_t shape) noexcept {
  const Holder holder = g_capture.holder();
  if (holder.phase != Phase::active || holder.owner != owner || !holder.takes(grace::input::want_mouse)) {
    return false;  // only the holder's, while it holds the mouse (as the caret is the holder's, D176)
  }
  g_pointer_shape.store((std::uint64_t{holder.generation} << 32) | shape, std::memory_order_relaxed);
  return true;
}

void forget_pointer_shape() noexcept { g_pointer_shape.store(0, std::memory_order_relaxed); }

bool cursor_confined() noexcept { return g_clipped.load(std::memory_order_acquire); }

std::uint32_t pointer_shape(std::uint32_t generation) noexcept {
  const std::uint64_t word = g_pointer_shape.load(std::memory_order_relaxed);
  return static_cast<std::uint32_t>(word >> 32) == generation ? static_cast<std::uint32_t>(word) : GRACEUI_POINTER_ARROW;
}

bool release(std::uint16_t owner) noexcept {
  const Holder before = g_capture.holder();
  if (before.owner != owner || !g_capture.release(owner, now_ms())) {
    return false;
  }
  closed(before);
  return true;
}

// The menu is away no longer: it closes as any close would (G40), GraceUI's thread woken to do its part.
void close_away(const char* why) noexcept {
  g_menu_return.store(0, std::memory_order_relaxed);
  if (g_menu_away.exchange(false, std::memory_order_acq_rel)) {
    log_line("the menu closes while away: %s", why);
    hooks::wake();
  }
}

void world_changed() noexcept {  // invariant 9
  closed(g_capture.settle(&read_conditions, nullptr, now_ms()));
  if (danger_or_loading()) {
    taps::stop();  // a tap for the game's list, and the player's input held back for one (D530)
    close_away("danger or loading");  // it is drawn all the same while the player is elsewhere (G49)
  }
}

bool danger_or_loading() noexcept { return (world_flags() & (GRACEUI_WORLD_DANGER | GRACEUI_WORLD_LOADING)) != 0; }

bool close_holder(grace::input::Closed why, std::uint32_t generation) noexcept {
  const Holder ended = g_capture.close(why, now_ms(), generation);
  closed(ended);
  return ended.holds();
}

void set_caret(std::int32_t x, std::int32_t y, std::int32_t height) noexcept {
  g_caret_owner.store(0, std::memory_order_relaxed);
  g_caret_x.store(x, std::memory_order_relaxed);
  g_caret_y.store(y, std::memory_order_relaxed);
  g_caret_height.store(height, std::memory_order_relaxed);
}

void closed(const Holder& holder, grace::input::Closed known) noexcept {
  if (!holder.holds()) {
    return;  // nobody was closed here
  }
  hooks::wake();  // GraceUI's thread frees the cursor (follow_cursor, G46 §3.5)
  grace::input::LastClose last = g_capture.last_close();
  if (known != grace::input::Closed::none) {
    last.holder = holder;  // the reason the caller knows, whatever close came after it
    last.why = known;
  }
  log_line("%s no longer holds input: %s", kind_name(holder.kind),
           last.holder.generation == holder.generation ? closed_name(last.why) : "closed");
  // The menu's part of the close routine runs on GraceUI's thread, woken above: it stops watching mods' topics, its
  // desktop's windows close (G46), and a Steam keyboard opened for the holder closes there (D276).
  if (grace::input::HolderMail* mail = g_mail.load(std::memory_order_acquire); mail != nullptr) {
    // Its mod hears why, after its other events (D176): the reason recorded for this holder, else released.
    const auto why = last.holder.generation == holder.generation ? last.why : grace::input::Closed::released;
    mail->end(holder.generation, static_cast<std::uint32_t>(why));
  }
  if (holder.owner != 0 && g_caret_owner.load(std::memory_order_relaxed) == holder.owner) {
    g_caret_height.store(0, std::memory_order_relaxed);  // a mod's caret ends with its holder
  }
}

void tick() noexcept {
  const std::int64_t now = now_ms();
  closed(g_capture.tick(now));
  taps::tick(now);
  if (!g_menu_away.load(std::memory_order_acquire)) {
    return;
  }
  if (const Holder held = g_capture.holder(); held.kind == Kind::menu && held.owner == 0 && held.phase == Phase::active &&
                                              held.generation != g_menu_away_of.load(std::memory_order_relaxed)) {
    g_menu_return.store(0, std::memory_order_relaxed);
    g_menu_away.store(false, std::memory_order_release);  // opened anew by its key meanwhile: away no longer
    hooks::wake();
    return;
  }
  // Danger or loading while the menu is away closes it as it would have closed it there (invariant 9, G40).
  if ((world_flags() & (GRACEUI_WORLD_DANGER | GRACEUI_WORLD_LOADING)) != 0) {
    close_away("danger or loading");
    return;
  }
  // The focus is back: the menu takes input again once GraceUI draws, as any holder is granted it (a game may draw
  // nothing while in the background, so the return waits for its frames, at most kMenuReturnMs).
  const std::int64_t back = g_menu_return.load(std::memory_order_relaxed);
  if (back == 0) {
    return;
  }
  const grace::input::Request again = request_menu();  // it was there before a panel that took the mouse since (D550)
  if (again.answer == grace::input::Answer::granted) {
    g_menu_return.store(0, std::memory_order_relaxed);
    if (g_menu_away.exchange(false, std::memory_order_acq_rel)) {
      log_line("the game has the focus again: the menu takes input again where it was");
      hooks::wake();  // the menu's thread goes on where it was
    }
  } else if (again.answer == grace::input::Answer::refused) {
    close_away("another holder has input");
  } else if (again.why != grace::input::NotNow::not_ready || now - back >= kMenuReturnMs) {
    close_away(again.why == grace::input::NotNow::game_menu ? "a game menu is open" : "GraceUI is not drawing");
  }
}

void set_in_front(bool in_front) noexcept {
  g_in_front.store(in_front, std::memory_order_release);
  if (!in_front) {
    taps::stop();
  }
}

bool tap_now() noexcept {
  const grace::input::Conditions now = read_conditions(nullptr);
  return now.ready && !now.off && !now.danger && !now.loading && !session::notice_only();
}

void set_menu_away(std::uint32_t generation) noexcept {
  g_menu_return.store(0, std::memory_order_relaxed);
  g_menu_away_of.store(generation, std::memory_order_relaxed);
  g_menu_away.store(true, std::memory_order_release);
}

bool menu_away() noexcept { return g_menu_away.load(std::memory_order_acquire); }

std::uint32_t menu_shown() noexcept {
  const Holder holder = g_capture.holder();
  if (holder.kind == Kind::menu && holder.owner == 0 && holder.phase == Phase::active) {
    return holder.generation;
  }
  if (!menu_away()) {
    return 0;
  }
  const grace::input::LastClose last = g_capture.last_close();
  return last.why == grace::input::Closed::focus_lost && last.holder.kind == Kind::menu && last.holder.owner == 0
             ? last.holder.generation
             : 0;
}

void focus_back() noexcept {
  if (g_menu_away.load(std::memory_order_acquire)) {
    g_menu_return.store(std::max<std::int64_t>(now_ms(), 1), std::memory_order_relaxed);  // the next frames ask
  }
}

void focus_gone() noexcept { g_menu_return.store(0, std::memory_order_relaxed); }  // gone again before the return

void fault(const char* why) noexcept {
  if (!g_off.exchange(true, std::memory_order_acq_rel)) {
    log_line("input is off for this session: %s", why);
  }
  closed(g_capture.settle(&read_conditions, nullptr, now_ms()));  // off: any holder ends (fault)
  taps::stop();
  close_away("GraceUI's input is off");
}

void turn_off(const char* why) noexcept {
  if (!g_off.exchange(true, std::memory_order_acq_rel)) {
    log_line("input is off for this session: %s", why);
  }
  closed(g_capture.settle(&read_conditions, nullptr, now_ms()));
  taps::stop();
  close_away("GraceUI's input is off");
}

bool off() noexcept { return g_off.load(std::memory_order_acquire); }

void note_menu_key(grace::input::MenuKey what) noexcept {
  switch (what) {
    case grace::input::MenuKey::notice: {
      const Holder holder = g_capture.holder();
      log_line("%s has the controls: press the menu key again within 2 s to take them back", kind_name(holder.kind));
      session::controls_notice(holder.kind == Kind::menu ? 0u : holder.owner);
      return;
    }
    case grace::input::MenuKey::open_menu:
      menu::open_requested();  // the menu (D167); the key is masked from the game whatever it answers (§5.1)
      return;
    default: return;
  }
}

bool wants_frames() noexcept { return g_capture.holder().phase == Phase::active; }

void rendered() noexcept { g_capture.rendered(now_ms()); }


void reserve_imgui_queues() noexcept {
  ImGuiContext& context = *ImGui::GetCurrentContext();
  context.InputEventsQueue.reserve(kImGuiReserve);
  context.InputEventsTrail.reserve(kImGuiReserve);
  ImGui::GetIO().InputQueueCharacters.reserve(kImGuiReserve);
}

namespace {

// The pad's pointer (G46, proposal 0019 §4.2): with ui.pad.virtual_mouse on, while the desktop (the menu's holder)
// holds input, the left stick moves the Grace pointer as the mouse's own motion does (D232), A is its left button, X
// its right, and the right stick its wheel. View held is the desktop's own chords' (menu.cpp): the pointer stays still.
// The present thread's alone.
struct PadPointer {
  std::uint32_t generation = 0;
  std::uint16_t buttons = 0;
  std::int64_t at_ms = 0;
  float wheel = 0.0f;  // notches not yet given
};
constinit PadPointer g_pad_pointer{};

constexpr float kPadPointerSpeed = 1400.0f;  // pixels a second at 1080 lines, the stick held fully over (EST)
constexpr float kPadWheelSpeed = 12.0f;      // notches a second, the right stick held fully over (EST)

// A stick's travel past its dead zone, squared for a fine start, signed: -1 to 1.
float stick_travel(std::int16_t value) noexcept {
  const float v = std::clamp(static_cast<float>(value) / 32767.0f, -1.0f, 1.0f);
  const float a = std::fabs(v);
  if (a <= 0.25f) {
    return 0.0f;
  }
  const float t = (a - 0.25f) / 0.75f;
  return std::copysign(t * t, v);
}

void pad_pointer(ImGuiIO& io, const Holder& holder, std::uint32_t width, std::uint32_t height) noexcept {
  grace::input::HolderPad view;
  if (!g_pads.holder_view(holder.generation, view)) {
    return;
  }
  const grace::input::Pad& pad = view.pad;
  const std::int64_t now = now_ms();
  PadPointer& p = g_pad_pointer;
  if (p.generation != holder.generation) {
    p = PadPointer{holder.generation, pad.buttons, now, 0.0f};  // what is held at the opening does nothing (§5.2)
    return;
  }
  const float seconds = static_cast<float>(std::clamp<std::int64_t>(now - p.at_ms, 0, 100)) / 1000.0f;
  p.at_ms = now;
  const std::uint16_t before = p.buttons;
  p.buttons = pad.buttons;
  if ((pad.buttons & 0x0020u) != 0) {  // View
    return;  // View held: the desktop's chords
  }
  const std::int32_t client_width = g_client_width.load(std::memory_order_relaxed);
  const std::int32_t client_height = g_client_height.load(std::memory_order_relaxed);
  if (client_width <= 0 || client_height <= 0) {
    return;
  }
  const float speed = kPadPointerSpeed * static_cast<float>(client_height) / 1080.0f * seconds;
  const float dx = stick_travel(pad.left_x) * speed;
  const float dy = -stick_travel(pad.left_y) * speed;  // the stick's up is the display's up
  const auto give = [&](const HolderEvent& event) {
    feed(io, event, width, height);
    to_menu(event, width, height);
  };
  if (dx != 0.0f || dy != 0.0f) {
    g_fed.cursor_pending = false;
    g_motion_x = std::clamp(g_motion_x + dx, 0.0f, static_cast<float>(client_width - 1));
    g_motion_y = std::clamp(g_motion_y + dy, 0.0f, static_cast<float>(client_height - 1));
    g_pointer_client.store(packed(static_cast<LONG>(g_motion_x), static_cast<LONG>(g_motion_y)), std::memory_order_relaxed);
    HolderEvent motion;
    motion.type = HolderEvent::Type::mouse_move;
    motion.a = static_cast<std::int32_t>(g_motion_x);
    motion.b = static_cast<std::int32_t>(g_motion_y);
    motion.generation = holder.generation;
    give(motion);
  }
  constexpr std::uint16_t kButtons[2] = {0x1000, 0x4000};  // A the left button, X the right
  for (std::uint8_t button = 0; button < 2; ++button) {
    const std::uint16_t mask = kButtons[button];
    if (((pad.buttons ^ before) & mask) != 0) {
      HolderEvent click;
      click.type = HolderEvent::Type::mouse_button;
      click.key = button;
      click.down = (pad.buttons & mask) != 0 ? 1 : 0;
      click.generation = holder.generation;
      give(click);
    }
  }
  p.wheel += stick_travel(pad.right_y) * kPadWheelSpeed * seconds;  // up: away from the player, as a wheel's notch
  if (std::fabs(p.wheel) >= 1.0f) {
    const float notches = std::trunc(p.wheel);
    p.wheel -= notches;
    HolderEvent wheel;
    wheel.type = HolderEvent::Type::wheel;
    wheel.a = static_cast<std::int32_t>(notches * WHEEL_DELTA);
    wheel.generation = holder.generation;
    give(wheel);
  }
}

}  // namespace

void before_imgui_frame(std::uint32_t width, std::uint32_t height) noexcept {
  g_buffer_width.store(width, std::memory_order_relaxed);
  g_buffer_height.store(height, std::memory_order_relaxed);
  ImGuiIO& io = ImGui::GetIO();
  const Holder holder = g_capture.holder();
  const bool active = holder.phase == Phase::active;
  if (holder.generation != g_fed.generation || active != g_fed.active) {
    forget_input(io);  // a new holder, or the end of one: key-ups for everything Dear ImGui saw held (§5.1)
    g_fed.generation = holder.generation;
    g_fed.active = active;
    g_menu_x = -1.0f;  // a new holder: where the pointer is, the menu learns from its first move
    g_menu_y = -1.0f;
    // The motion pointer starts where the cursor is, or at the client area's centre (D232); counts from before are
    // the game's, never the new holder's.
    g_motion_x = static_cast<float>(g_client_width.load(std::memory_order_relaxed)) / 2.0f;
    g_motion_y = static_cast<float>(g_client_height.load(std::memory_order_relaxed)) / 2.0f;
    for (std::atomic<std::int32_t>* counts : {&g_motion_raw_x, &g_motion_raw_y, &g_motion_dinput_x, &g_motion_dinput_y}) {
      counts->store(0, std::memory_order_relaxed);
    }
    g_fed.cursor_pending = active && holder.takes(grace::input::want_mouse);
  }
  // Where the grant found the cursor (D343): read on the thread that asked, never here. The asking thread notes it just
  // after the grant, so the holder's first frame may come before it: it is taken in the first frame that finds it,
  // unless the player has moved the mouse meanwhile.
  if (g_fed.cursor_pending && active) {
    const std::uint64_t at_grant = g_grant_cursor.load(std::memory_order_acquire);
    if (holder.generation != 0 && static_cast<std::uint32_t>(at_grant >> 32) == holder.generation) {
      g_fed.cursor_pending = false;
      POINT cursor{};
      cursor.x = static_cast<std::int16_t>(static_cast<std::uint16_t>((at_grant >> 16) & 0xFFFFu));
      cursor.y = static_cast<std::int16_t>(static_cast<std::uint16_t>(at_grant & 0xFFFFu));
      g_motion_x = static_cast<float>(cursor.x);
      g_motion_y = static_cast<float>(cursor.y);
      g_pointer_client.store(packed(cursor.x, cursor.y), std::memory_order_relaxed);
      io.AddMousePosEvent(scaled(cursor.x, width, g_client_width.load(std::memory_order_relaxed)),
                          scaled(cursor.y, height, g_client_height.load(std::memory_order_relaxed)));
      HolderEvent at;
      at.type = HolderEvent::Type::mouse_move;
      at.a = cursor.x;
      at.b = cursor.y;
      at.generation = holder.generation;
      if (menu_holds(holder)) {
        to_menu(at, width, height);
      } else {
        // A click before any move is where the pointer is drawn. A panel with the mouse alone is told of it as of a move,
        // so that what lies under it is lit at once (D550); others hear of the first move, as ever.
        const grace::input::Mail told = mail_of(at);
        (void)beside_took(at);
        if (grace::input::HolderMail* mail = g_mail.load(std::memory_order_acquire);
            holder.mouse_alone() && mail != nullptr && mail->active(holder.generation)) {
          mail->post(told);
        }
      }
    }
  }
  // The holder's pointer: the Grace pointer (D178), hidden while the player turns the camera (D540).
  io.MouseDrawCursor = active && holder.takes(grace::input::want_mouse) && !g_capture.looking();
  HolderEvent event;
  if (!active) {
    for (int i = 0; i < 256 && g_events.pop(event); ++i) {
    }
    return;
  }
  // Consecutive mouse moves are one: only the last position counts, and Dear ImGui takes one change of a key or button
  // a frame, so a player's moves must not crowd out their keys.
  const ImGuiContext& context = *ImGui::GetCurrentContext();
  HolderEvent move;
  bool moved = false;
  for (int fed = 0; fed < kEventsPerFrame && context.InputEventsQueue.Size < kImGuiQueueLimit && g_events.pop(event);) {
    if (event.generation != holder.generation) {
      continue;
    }
    if (event.type == HolderEvent::Type::mouse_move) {
      move = event;
      moved = true;
      g_fed.cursor_pending = false;  // the window's position is newer than the grant's (D343)
      g_motion_x = static_cast<float>(event.a);  // a position the window gave: the motion pointer goes on from it (D232)
      g_motion_y = static_cast<float>(event.b);
      g_pointer_client.store(packed(event.a, event.b), std::memory_order_relaxed);
      continue;
    }
    if (moved) {
      feed(io, move, width, height);
      if (menu_holds(holder)) {
        to_menu(move, width, height);
      }
      moved = false;
    }
    feed(io, event, width, height);
    if (menu_holds(holder)) {
      to_menu(event, width, height);
    }
    ++fed;
  }
  if (moved) {
    feed(io, move, width, height);
    if (menu_holds(holder)) {
      to_menu(move, width, height);
    }
  }
  // The mouse's own motion (D232), once a frame: raw input's where it came lately, else DirectInput's.
  if (holder.takes(grace::input::want_mouse)) {
    const bool raw = now_ms() - g_motion_raw_at.load(std::memory_order_relaxed) < kMotionLiveMs;
    std::atomic<std::int32_t>& source_x = raw ? g_motion_raw_x : g_motion_dinput_x;
    std::atomic<std::int32_t>& source_y = raw ? g_motion_raw_y : g_motion_dinput_y;
    const std::int32_t dx = source_x.exchange(0, std::memory_order_relaxed);
    const std::int32_t dy = source_y.exchange(0, std::memory_order_relaxed);
    if (raw) {
      g_motion_dinput_x.store(0, std::memory_order_relaxed);  // what DirectInput gave meanwhile is the same motion
      g_motion_dinput_y.store(0, std::memory_order_relaxed);
    }
    const std::int32_t client_width = g_client_width.load(std::memory_order_relaxed);
    const std::int32_t client_height = g_client_height.load(std::memory_order_relaxed);
    if ((dx != 0 || dy != 0) && client_width > 0 && client_height > 0) {
      g_fed.cursor_pending = false;  // the mouse moved before the grant's position came (D343)
      g_motion_x = std::clamp(g_motion_x + static_cast<float>(dx), 0.0f, static_cast<float>(client_width - 1));
      g_motion_y = std::clamp(g_motion_y + static_cast<float>(dy), 0.0f, static_cast<float>(client_height - 1));
      g_pointer_client.store(packed(static_cast<LONG>(g_motion_x), static_cast<LONG>(g_motion_y)),
                             std::memory_order_relaxed);
      HolderEvent motion;
      motion.type = HolderEvent::Type::mouse_move;
      motion.a = static_cast<std::int32_t>(g_motion_x);
      motion.b = static_cast<std::int32_t>(g_motion_y);
      motion.generation = holder.generation;
      feed(io, motion, width, height);
      if (menu_holds(holder)) {
        to_menu(motion, width, height);
      }
      (void)beside_took(motion);  // a move is the holder's too, always
      grace::input::HolderMail* mail = g_mail.load(std::memory_order_acquire);
      if (mail != nullptr && mail->active(motion.generation)) {
        mail->post(mail_of(motion));  // a mod's holder learns its pointer's place as from a window's move (D176)
      }
    }
  }
  // The wheel and the buttons whose messages another window took (D496), at the pointer's place: after its motion.
  if (holder.takes(grace::input::want_mouse)) {
    for (int i = 0; i < 16; ++i) {
      grace::input::MouseWord word;
      g_words_lock.lock();
      const bool lost = g_words_holder == holder.generation && g_words.missing(now_ms(), word);
      const bool unheard = g_words_holder == holder.generation && g_words.unheard() != 0;
      g_words_lock.unlock();
      if (unheard && !g_words_told.load(std::memory_order_relaxed) &&
          !g_words_unheard.exchange(true, std::memory_order_acq_rel)) {
        hooks::wake();  // and tells
      }
      if (!lost) {
        break;
      }
      if (!g_words_told.load(std::memory_order_relaxed)) {
        g_words_lost.store(word.wheel() ? Lost::wheel : Lost::button, std::memory_order_release);
        hooks::wake();  // GraceUI's thread looks where the cursor is
      }
      HolderEvent heard;
      heard.type = word.wheel() ? HolderEvent::Type::wheel : HolderEvent::Type::mouse_button;
      heard.key = word.wheel() ? std::uint8_t{0} : static_cast<std::uint8_t>(word.button());
      heard.down = word.pressed() ? 1 : 0;
      heard.a = word.what == grace::input::MouseWord::kWheel ? word.amount : 0;
      heard.b = word.what == grace::input::MouseWord::kSideWheel ? word.amount : 0;
      heard.generation = holder.generation;
      if (look_took(heard) || beside_took(heard)) {
        continue;
      }
      feed(io, heard, width, height);
      if (menu_holds(holder)) {
        to_menu(heard, width, height);
      }
      grace::input::HolderMail* mail = g_mail.load(std::memory_order_acquire);
      if (mail != nullptr && mail->active(heard.generation)) {
        if (const grace::input::Mail posted = mail_of(heard); posted.kind != grace::input::MailKind::none) {
          mail->post(posted);
        }
      }
#if defined(GRACEUI_TEST_EXPORTS)
      counters::mouse_words_given.fetch_add(1, std::memory_order_relaxed);
#endif
    }
  }
  if (menu_holds(holder) && menu::virtual_mouse()) {
    pad_pointer(io, holder, width, height);  // the pad's pointer over the desktop (G46)
  } else {
    g_pad_pointer.generation = 0;
  }
  if (holder.takes(grace::input::want_pad)) {
    feed_pad(io, holder.generation);
  }
#if defined(GRACEUI_TEST_EXPORTS)
  counters::frames_fed.fetch_add(1, std::memory_order_relaxed);
#endif
}

void after_new_frame() noexcept {
#if defined(GRACEUI_TEST_EXPORTS)
  const ImGuiIO& io = ImGui::GetIO();
  for (const ImWchar character : io.InputQueueCharacters) {
    counters::record_char(static_cast<std::uint32_t>(character));
  }
  std::uint32_t down = 0;
  for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END; ++key) {
    if (!ImGui::IsMouseKey(static_cast<ImGuiKey>(key)) && io.KeysData[key - ImGuiKey_NamedKey_BEGIN].Down) {
      ++down;
    }
  }
  counters::imgui_keys_down.store(down, std::memory_order_relaxed);
  counters::imgui_mouse_x.store(static_cast<std::int32_t>(io.MousePos.x), std::memory_order_relaxed);
  counters::imgui_mouse_y.store(static_cast<std::int32_t>(io.MousePos.y), std::memory_order_relaxed);
  counters::imgui_draws_cursor.store(io.MouseDrawCursor ? 1u : 0u, std::memory_order_relaxed);
#endif
}

#if defined(GRACEUI_TEST_EXPORTS)
void test_set_world(std::uint32_t flags) noexcept {
  g_test_world.store(flags & grace::abi::kWorldFlags, std::memory_order_release);
  world_changed();
}
void test_set_code_page(std::uint32_t code_page) noexcept {
  g_forced_code_page.store(code_page, std::memory_order_relaxed);
}
std::uint32_t test_events_dropped() noexcept { return g_events.dropped(); }
#endif

}  // namespace grace::host::input
