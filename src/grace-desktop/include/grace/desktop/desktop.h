// SPDX-License-Identifier: MIT
// desktop.h: the GraceUI desktop (G46, proposal 0019), pure: GraceUI's area, full screen or windowed, and mods' windows
// inside it, in order, one of them or the menu focused; where a point falls (a title bar, a close button, a grip, a
// window's content, the menu); dragging and resizing within the area; a pad's cycle and its virtual pointer. No Win32
// and no Dear ImGui (D124): grace-host owns one Desktop on GraceUI's own thread, feeds it the player's input and
// draws what it says. Fixed room, so nothing is allocated once a window is added. Every size is in the display's
// pixels; `scale` is the menu's (D180).
#ifndef GRACE_DESKTOP_DESKTOP_H
#define GRACE_DESKTOP_DESKTOP_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace grace::desktop {

struct Rect {
  float x = 0;
  float y = 0;
  float w = 0;
  float h = 0;
  float right() const noexcept { return x + w; }
  float bottom() const noexcept { return y + h; }
  bool contains(float px, float py) const noexcept { return px >= x && py >= y && px < x + w && py < y + h; }
};

// The frame GraceUI draws, at a scale: a window's title bar above its content, its border, its close button at the
// title bar's right and its grip in its bottom-right corner; the windowed area's own title bar and grip.
struct Chrome {
  float title = 30;
  float border = 1;
  float grip = 16;
  float area_title = 34;
  float area_grip = 18;
  float area_min_w = 900;
  float area_min_h = 560;
  static Chrome at(float scale) noexcept;
};

enum class Layout : std::uint8_t { full, windowed };

// The anchors of graceui.h (GRACEUI_ANCHOR_TOP_LEFT 0 to GRACEUI_ANCHOR_BOTTOM_RIGHT 8): a column (0 left, 1 centre,
// 2 right) and a row (0 top, 1 middle, 2 bottom), as a panel's (D76).
inline constexpr std::uint32_t kAnchors = 9;

inline constexpr std::size_t kMaxWindows = 64;  // the session's panels (GRACEUI_PANELS_MAX)
inline constexpr std::size_t kKeyBytes = 64;
inline constexpr std::size_t kTitleBytes = 64;

// A window as its mod made it: its client area's first size and place within GraceUI's area, its least and greatest
// sizes, and whether the player may resize it and whether it takes Escape itself.
struct WindowSpec {
  std::uint32_t owner = 0;  // the mod's slot (D74)
  std::uint64_t id = 0;     // its panel id
  std::string_view key;     // its name for its remembered place: 1 to 64 bytes of a-z 0-9 . _ -
  std::string_view title;   // at most 64 bytes of UTF-8, empty for the mod's name
  float width = 0;          // the client area, at the mod's content scale
  float height = 0;
  float min_w = 0;  // 0: the client area's first size is its least
  float min_h = 0;
  float max_w = 0;  // 0: no greatest but the area
  float max_h = 0;
  std::uint32_t anchor = 4;  // its first place within GraceUI's area, centred unless it says
  float x = 0;
  float y = 0;
  bool resizable = false;
  bool takes_escape = false;
};

// Whether a key is a window's name GraceUI keeps (and a place file may hold).
bool valid_key(std::string_view key) noexcept;

// What a point of the display falls on, front to back.
enum class Part : std::uint8_t {
  none,        // outside GraceUI's area (windowed): the game, which the desktop keeps from the mouse
  menu,        // the menu's ground
  area_title,  // the windowed area's title bar
  area_grip,   // its grip
  title,       // a window's title bar
  close,       // its close button
  grip,        // its grip (a resizable window's)
  border,      // its border
  client,      // its content
};

struct Hit {
  Part part = Part::none;
  std::size_t window = 0;  // the window's slot, for a window's parts
  float x = 0;             // in the window's content, for Part::client
  float y = 0;
};

// Why a window closed (GRACEUI_EVENT_WINDOW's why, ABI 1.16).
enum class Why : std::uint8_t { close_button = 1, escape, desktop_closed, danger, mod };

// What the host hears, in order: what it tells the window's mod, and when to keep places.
struct Event {
  enum class Kind : std::uint8_t { opened, closed, focused, unfocused, resized, moved } kind = Kind::opened;
  std::uint32_t owner = 0;
  std::uint64_t id = 0;
  Why why = Why::mod;  // with closed
  float width = 0;     // with resized: the client area's new size
  float height = 0;
};

// Where an input goes once the desktop has looked at it.
struct Route {
  enum class To : std::uint8_t { nothing, menu, window } to = To::nothing;
  std::size_t window = 0;
  std::uint32_t owner = 0;
  std::uint64_t id = 0;
  float x = 0;  // in the window's content, for a pointer
  float y = 0;
};

// Where a window opens, when the player left it somewhere (places.h): its content's top-left relative to GraceUI's
// area's content, and its size.
struct Placed {
  bool given = false;
  float x = 0;
  float y = 0;
  float w = 0;
  float h = 0;
};

class Desktop {
 public:
  // The display, the menu's scale and the layout; then the windowed area's place (clamped: at least its least size, at
  // most the display, its title bar wholly on the display). In full screen the area is the display.
  void set_display(float width, float height, float scale) noexcept;
  void set_layout(Layout layout) noexcept;
  void set_area(Rect area) noexcept;
  Layout layout() const noexcept { return layout_; }
  // GraceUI's area, and the part of it windows and the menu live in (below the windowed area's title bar).
  Rect area() const noexcept;
  Rect area_content() const noexcept;
  // The windowed area's first place: 80 % of the display each way, centred.
  Rect first_area() const noexcept;
  const Chrome& chrome() const noexcept { return chrome_; }

  // Windows: added closed; false when the room is full, the slot is taken or the spec is not valid.
  bool add(const WindowSpec& spec) noexcept;
  void remove(std::uint32_t owner, std::uint64_t id) noexcept;
  void remove_owner(std::uint32_t owner) noexcept;
  // Opens a window at the front, focused: at `place` if given (content's top-left relative to the area's content, and
  // its size), else where its spec puts it. False for an unknown window.
  using Placed = ::grace::desktop::Placed;
  bool open(std::uint32_t owner, std::uint64_t id, Placed place = {}) noexcept;
  void close(std::uint32_t owner, std::uint64_t id, Why why) noexcept;
  void close_all(Why why) noexcept;
  // Moves or resizes a window within the area, as the mod's set_panel_bounds asks: its content's size, and its frame's
  // place by an anchor and offsets within the area's content, as its first place. A closed window opens there.
  bool set_bounds(std::uint32_t owner, std::uint64_t id, std::uint32_t anchor, float x, float y, float w,
                  float h) noexcept;

  std::size_t open_count() const noexcept { return order_count_; }
  bool is_open(std::uint32_t owner, std::uint64_t id) const noexcept;
  // The open windows, back to front: their slots.
  std::size_t order(std::size_t i) const noexcept { return order_[i]; }
  // A window's content and its frame (title bar and border with it), in the display's pixels.
  Rect client(std::size_t slot) const noexcept;
  Rect frame(std::size_t slot) const noexcept;
  Rect close_box(std::size_t slot) const noexcept;
  Rect grip_box(std::size_t slot) const noexcept;
  std::string_view title(std::size_t slot) const noexcept;
  std::string_view key(std::size_t slot) const noexcept;
  std::uint32_t owner(std::size_t slot) const noexcept { return windows_[slot].owner; }
  std::uint64_t id(std::size_t slot) const noexcept { return windows_[slot].id; }
  bool resizable(std::size_t slot) const noexcept { return windows_[slot].resizable; }
  // Whether slot `slot` (below kMaxWindows) holds a window, and whether it is open: the host's walk over them all.
  bool used(std::size_t slot) const noexcept { return windows_[slot].used; }
  bool open_at(std::size_t slot) const noexcept { return windows_[slot].used && windows_[slot].open; }
  // The window's slot, kMaxWindows if it has none.
  std::size_t slot_of(std::uint32_t owner, std::uint64_t id) const noexcept { return find(owner, id); }
  bool takes_escape(std::size_t slot) const noexcept { return windows_[slot].takes_escape; }
  // GraceUI › Menu's Reset window positions (proposal 0019 §6): every open window back at its mod's first place and
  // size (resized when that is another size), and the windowed area at its first; each one's moved event follows, for
  // the host to keep.
  void reset_places() noexcept;
  // The windowed area's title bar and grip.
  Rect area_title_box() const noexcept;
  Rect area_grip_box() const noexcept;

  // The focus: the menu, or one open window, which is then the front one.
  bool menu_focused() const noexcept { return focus_ == kMenu; }
  bool focused(std::size_t& slot) const noexcept;

  Hit hit(float px, float py) const noexcept;
  // The pointer (the mouse, or the pad's virtual pointer). A press brings the window under it to the front and focuses
  // it (the menu, on its ground); on a title bar or the windowed area's title bar it starts a drag, on a grip a resize,
  // on a close button a close that its release completes over it; on a window's content, or on the menu's ground, it is
  // that one's, which holds the pointer, and every other button pressed meanwhile, until the last of them is let go
  // (D378). A move drags or resizes, else goes to what holds the pointer or lies under it; a release goes where its
  // press went, or nowhere; the wheel goes to what lies under it.
  Route press(float px, float py, std::uint32_t button) noexcept;
  Route move(float px, float py) noexcept;
  Route release(float px, float py, std::uint32_t button) noexcept;
  Route wheel(float px, float py) const noexcept;
  bool dragging() const noexcept { return drag_ != Drag::none; }
  // The releases no message will bring (an Alt+Tab): the next one a window is owed, at the pointer's last place, or
  // false; then every drag ended, a moved window's place kept, and the menu's hold let go.
  bool next_owed(Route& out, std::uint32_t& button) noexcept;
  void let_go() noexcept;

  // The keyboard and the pad go to what has the focus. Escape closes the focused window unless it takes Escape (then
  // it is the window's); on the menu it is the menu's.
  Route keys() const noexcept;
  Route escape() noexcept;
  // The pad's cycle: the menu, then the open windows in the order they opened; `step` +1 or -1.
  void cycle(int step) noexcept;
  // The pad moves the focused window, or the windowed area when the menu has the focus: a stick's x and y (-1 to 1)
  // for `ms` milliseconds, past its dead zone. Its place is kept once the stick is back at rest (a call with it there),
  // not at each step of the way (D378).
  void nudge(float stick_x, float stick_y, float ms) noexcept;
  // The pad's virtual pointer (ui.pad.virtual_mouse): moved by the left stick, kept within the area; it starts at the
  // area's centre.
  void steer(float stick_x, float stick_y, float ms) noexcept;
  float pointer_x() const noexcept { return pointer_x_; }
  float pointer_y() const noexcept { return pointer_y_; }

  // What happened since the last call, in order; false once there is nothing more.
  bool next_event(Event& out) noexcept;

 private:
  static constexpr std::size_t kMenu = kMaxWindows;  // focus_ on the menu
  static constexpr std::size_t kNobody = kMaxWindows + 1;
  struct Window {
    bool used = false;
    bool open = false;
    std::uint32_t owner = 0;
    std::uint64_t id = 0;
    std::array<char, kKeyBytes> key{};
    std::uint8_t key_length = 0;
    std::array<char, kTitleBytes> title{};
    std::uint8_t title_length = 0;
    float x = 0;  // the content's top-left relative to the area's content
    float y = 0;
    float w = 0;
    float h = 0;
    float first_w = 0;
    float first_h = 0;
    float min_w = 0;
    float min_h = 0;
    float max_w = 0;
    float max_h = 0;
    std::uint32_t anchor = 4;
    float first_x = 0;
    float first_y = 0;
    bool resizable = false;
    bool takes_escape = false;
    std::uint64_t opened = 0;  // when it opened, for the pad's cycle
  };
  enum class Drag : std::uint8_t { none, window, resize, area, area_resize, close, client };

  std::size_t find(std::uint32_t owner, std::uint64_t id) const noexcept;
  void raise(std::size_t slot) noexcept;
  void focus(std::size_t target) noexcept;
  void unlink(std::size_t slot) noexcept;
  void clamp(Window& w) noexcept;
  // Clamps an open window and tells its mod if its content's size is not what it was.
  void settle(Window& w, float old_w, float old_h) noexcept;
  void place_first(Window& w) noexcept;
  void clamp_area() noexcept;
  void emit(Event::Kind kind, const Window& w, Why why = Why::mod) noexcept;
  Route to_window(std::size_t slot, float px, float py) const noexcept;
  Route under(float px, float py) const noexcept;
  Route to_menu(float px, float py) const noexcept;
  void nudge_rests() noexcept;

  float display_w_ = 0;
  float display_h_ = 0;
  float scale_ = 1;
  Chrome chrome_{};
  Layout layout_ = Layout::full;
  Rect area_{};
  bool area_set_ = false;
  std::array<Window, kMaxWindows> windows_{};
  std::array<std::size_t, kMaxWindows> order_{};  // open windows, back to front
  std::size_t order_count_ = 0;
  std::size_t focus_ = kMenu;
  std::uint64_t opened_ = 0;
  Drag drag_ = Drag::none;
  std::size_t drag_slot_ = 0;
  float drag_dx_ = 0;  // the press's offset in what it moves, or the size it started from
  float drag_dy_ = 0;
  float drag_px_ = 0;  // where the press was
  float drag_py_ = 0;
  std::uint8_t held_ = 0;       // the buttons down in the window that holds the pointer (Drag::client), by bit
  std::uint8_t menu_held_ = 0;  // ... and on the menu's ground, which then holds it
  std::size_t nudged_ = kNobody;  // what a nudge moves until the stick rests: a window, or kMenu for the area
  float pointer_x_ = 0;
  float pointer_y_ = 0;
  bool pointer_placed_ = false;
  static constexpr std::size_t kEvents = 256;
  std::array<Event, kEvents> events_{};
  std::size_t event_head_ = 0;
  std::size_t event_count_ = 0;
};

}  // namespace grace::desktop

#endif  // GRACE_DESKTOP_DESKTOP_H
