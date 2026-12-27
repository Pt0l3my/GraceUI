// desktop.cpp: GraceUI's desktop in the host (desktop.h; G46, proposal 0019).
//
// The model (grace-desktop) and the remembered places sit in one State under g_lock. A mod's thread takes the lock for
// its own call (a window made, opened, closed or moved by the mod, or its mod gone); GraceUI's own thread takes it each
// wake, and for each input it routes. What the lock guards is copied out under it, and the slower work (the panels'
// lock, the mail, the file) is done after it is let go, so that no other lock is ever taken inside it. The present
// thread never takes it: GraceUI's thread publishes a snapshot of the open windows and tessellates each window's frame
// into a triple buffer of its own, and the present thread takes the newest of each without waiting (invariant 10).
#include "desktop.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>

#include "display.h"
#include "draw_atlas.h"
#include "grace/abi/consumers.h"
#include "grace/abi/spin.h"
#include "grace/desktop/places.h"
#include "grace/desktop/presses.h"
#include "grace/draw/tessellate.h"
#include "grace/input/holder_mail.h"
#include "grace/view/display.h"
#include "hooks.h"
#include "input.h"
#include "log.h"
#include "session.h"

namespace grace::host::desk {
namespace {

using grace::desktop::Desktop;
using grace::desktop::Event;
using grace::desktop::Layout;
using grace::desktop::Presses;
using grace::desktop::Rect;
using grace::desktop::Route;
using grace::desktop::Why;
using grace::desktop::kMaxWindows;

constexpr std::uintmax_t kPlacesFileMax = grace::desktop::kMaxPlacesFile;

struct Mod {
  GraceUiConsumer token = 0;
  std::array<char, grace::desktop::kModIdBytes> id{};
  std::size_t id_length = 0;
  std::string_view name() const noexcept { return {id.data(), id_length}; }
};

// A window's panel as GraceUI's thread last placed it.
struct Placed {
  bool shown = false;
  GraceUiConsumer token = 0;
  std::uint64_t panel = 0;
  Rect client{};
};

struct State {
  Desktop desktop;
  grace::desktop::Places places;
  std::array<Mod, grace::abi::kMaxConsumers + 1> mods{};  // by the mod's number
  std::uint32_t generation = 0;  // the holder whose desktop the open windows are in; 0 while it is closed
  bool kept_away = false;        // closed at an Alt+Tab: its windows kept for the focus's return (G40)
  bool dirty = true;             // a frame to draw again, or a panel to place
  bool places_read = false;
  bool places_dirty = false;
  Presses presses;         // the keys and pad buttons down, by the window that saw each press (D378)
  bool over_menu = false;  // the pointer's last move went to the menu
  Rect menu{};             // the menu's place: the area's content
  float width = 0;
  float height = 0;
  float scale = 1;
  // GraceUI's thread's own, outside the lock's use: the panels as last placed, by the desktop's slot.
  std::array<Placed, kMaxWindows> placed{};
};

constinit grace::abi::SpinLock g_lock;

// The desktop's lock, let go of at the end of its scope too, whatever ends it (D378).
class Held {
 public:
  Held() noexcept { g_lock.lock(); }
  ~Held() { release(); }
  Held(const Held&) = delete;
  Held& operator=(const Held&) = delete;
  void release() noexcept {
    if (held_) {
      held_ = false;
      g_lock.unlock();
    }
  }

 private:
  bool held_ = true;
};

State& state() {
  static State* const s = new State();  // never freed: GraceUI never unloads
  return *s;
}

constinit std::atomic<bool> g_window_focus{false};
constinit std::atomic<std::uint32_t> g_focus_owner{0};
constinit std::atomic<std::uint32_t> g_open{0};

// The present thread's snapshot: a triple buffer, as a draw list's (drawlist.h).
class Snapshots {
 public:
  Snapshot& back() noexcept { return buffers_[back_]; }  // GraceUI's thread
  void publish() noexcept { back_ = middle_.exchange(back_ | kFresh, std::memory_order_acq_rel) & ~kFresh; }
  const Snapshot& read() noexcept {  // the present thread
    if ((middle_.load(std::memory_order_relaxed) & kFresh) != 0) {
      front_ = middle_.exchange(front_, std::memory_order_acq_rel) & ~kFresh;
    }
    return buffers_[front_];
  }

 private:
  static constexpr std::uint32_t kFresh = 4;
  Snapshot buffers_[3];
  std::uint32_t back_ = 0;
  std::atomic<std::uint32_t> middle_{1};
  std::uint32_t front_ = 2;
};

constinit Snapshots g_snapshots{};
constinit std::atomic<grace::abi::DrawListBuffers*> g_chrome[kMaxWindows + 1] = {};

grace::abi::DrawListBuffers& chrome_buffers(std::size_t index) {
  grace::abi::DrawListBuffers* buffers = g_chrome[index].load(std::memory_order_acquire);
  if (buffers == nullptr) {
    buffers = new grace::abi::DrawListBuffers();  // GraceUI's thread alone makes them; never freed
    g_chrome[index].store(buffers, std::memory_order_release);
  }
  return *buffers;
}

Why why_of(grace::input::Closed closed) noexcept {
  return closed == grace::input::Closed::danger ? Why::danger : Why::desktop_closed;
}

std::uint32_t window_event_of(Event::Kind kind) noexcept {
  switch (kind) {
    case Event::Kind::opened: return GRACEUI_WINDOW_OPENED;
    case Event::Kind::closed: return GRACEUI_WINDOW_CLOSED;
    case Event::Kind::focused: return GRACEUI_WINDOW_FOCUSED;
    case Event::Kind::unfocused: return GRACEUI_WINDOW_UNFOCUSED;
    case Event::Kind::resized: return GRACEUI_WINDOW_RESIZED;
    case Event::Kind::moved: break;
  }
  return 0;
}

// The display as the swap chain gives it, known from its binding, before the menu or any frame has drawn: a window
// opened by a mod's thread at once is placed in the area as it is (§2.2). Under the lock.
void follow_display(State& s) noexcept {
  const display::Snapshot now = display::read();
  const float width = static_cast<float>(now.width);
  const float height = static_cast<float>(now.height);
  const float scale = now.scale > 0.0f ? now.scale : 1.0f;
  if (width >= 1.0f && height >= 1.0f && (width != s.width || height != s.height || scale != s.scale)) {
    s.width = width;
    s.height = height;
    s.scale = scale;
    s.desktop.set_display(width, height, scale);
    s.dirty = true;
  }
}

// The open desktop's holder changed under the lock: windows of an earlier one close first (it closed while GraceUI's
// thread had not yet seen it), told why.
void follow_generation(State& s, std::uint32_t generation, Why why) noexcept {
  if (s.generation != generation && s.kept_away && s.desktop.open_count() > 0) {
    // Back from an Alt+Tab, whichever thread sees it first: the windows as they were (G40, D378).
    s.generation = generation;
    s.kept_away = false;
    s.dirty = true;
  } else if (s.generation != generation) {
    if (s.desktop.open_count() > 0) {
      s.desktop.close_all(why);
    }
    s.generation = generation;
    s.kept_away = false;
    s.dirty = true;
  }
}

void publish_focus(const State& s) noexcept {
  std::size_t slot = kMaxWindows;
  g_focus_owner.store(s.desktop.focused(slot) ? s.desktop.owner(slot) : 0, std::memory_order_release);
  g_window_focus.store(!s.desktop.menu_focused() && s.desktop.open_count() > 0, std::memory_order_release);
  g_open.store(static_cast<std::uint32_t>(s.desktop.open_count()), std::memory_order_release);
}

// ---- Mail to a window's mod, posted after the lock is let go.

struct Post {
  std::uint16_t owner = 0;
  GraceUiConsumer token = 0;
  grace::input::Mail mail;
};

void post(const Post& p) noexcept {
  if (p.token == 0) {
    return;
  }
  if (grace::input::HolderMail* mail = input::holder_mail(); mail != nullptr) {
    mail->post_window(p.owner, p.token, p.mail);
  }
}

Post window_mail(const State& s, std::uint32_t owner, std::uint64_t panel) noexcept {
  Post p;
  p.owner = static_cast<std::uint16_t>(owner);
  p.token = owner < s.mods.size() ? s.mods[owner].token : 0;
  p.mail.panel = panel;
  p.mail.generation = s.generation;
  return p;
}

// ---- The places file: Game\GraceUI\user\windows.toml (§6). GraceUI's thread alone reads and writes it.

bool places_path(std::filesystem::path& out) {
  std::wstring folder;
  if (!atlas::own_folder(folder)) {
    return false;
  }
  out = std::filesystem::path(folder) / L"user" / L"windows.toml";
  return true;
}

std::string read_places() {
  std::filesystem::path path;
  std::error_code error;
  if (!places_path(path) || !std::filesystem::is_regular_file(path, error)) {
    return {};
  }
  const std::uintmax_t size = std::filesystem::file_size(path, error);
  if (error || size > kPlacesFileMax) {
    log_line("the windows' remembered places were not read: their file is larger than GraceUI keeps");
    return {};
  }
  std::ifstream in(path, std::ios::binary);
  std::ostringstream text;
  text << in.rdbuf();
  return text.str();
}

constinit bool g_places_failed = false;  // GraceUI's thread's: its failure logged once

void write_places(const std::string& text) noexcept {
  try {
    std::filesystem::path path;
    if (!places_path(path)) {
      throw std::runtime_error("no folder");
    }
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    std::filesystem::path partial = path;
    partial += L".partial";
    {
      std::ofstream out(partial, std::ios::binary | std::ios::trunc);
      out << text;
      if (!out.flush()) {
        throw std::runtime_error("not written");
      }
    }
    if (MoveFileExW(partial.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) == FALSE) {
      throw std::runtime_error("not replaced");
    }
    g_places_failed = false;
  } catch (...) {
    if (!g_places_failed) {
      log_line("the windows' places could not be kept for the next session (GraceUI's user folder is not writable)");
    }
    g_places_failed = true;
  }
}

// ---- The frames GraceUI draws (§2.2): GraceUI's thread, in the menu's theme and faces.

constexpr float kTitlePad = 10.0f;  // the title's inset from the frame's left, at scale 1

void segment(grace::view::DisplayList& list, float x0, float y0, float x1, float y1, float width,
             grace::tokens::Colour colour) {
  grace::view::Item item;
  item.shape = grace::view::Shape::segment;
  item.colour = colour;
  // A segment runs between two corners of its rectangle: top-left to bottom-right facing down, bottom-left to top-right
  // facing up.
  const bool down = (x1 - x0) * (y1 - y0) >= 0;
  item.facing = down ? grace::view::Facing::down : grace::view::Facing::up;
  item.rect = grace::view::Rect{std::min(x0, x1), std::min(y0, y1), std::fabs(x1 - x0), std::fabs(y1 - y0)};
  item.width = width;
  list.items.push_back(item);
}

void fill(grace::view::DisplayList& list, const Rect& r, grace::tokens::Colour colour, float radius = 0) {
  grace::view::Item item;
  item.shape = grace::view::Shape::fill;
  item.colour = colour;
  item.rect = grace::view::Rect{r.x, r.y, r.w, r.h};
  item.radius = radius;
  list.items.push_back(item);
}

void stroke(grace::view::DisplayList& list, const Rect& r, grace::tokens::Colour colour, float width) {
  grace::view::Item item;
  item.shape = grace::view::Shape::stroke;
  item.colour = colour;
  item.rect = grace::view::Rect{r.x, r.y, r.w, r.h};
  item.width = width;
  list.items.push_back(item);
}

void grip_marks(grace::view::DisplayList& list, const Rect& g, float s) {
  const float w = std::max(1.0f, std::round(1.5f * s));
  const float inset = std::round(3 * s);
  for (int i = 1; i <= 2; ++i) {
    const float k = static_cast<float>(i) * (g.w - 2 * inset) / 2;
    segment(list, g.right() - inset - k, g.bottom() - inset, g.right() - inset, g.bottom() - inset - k, w,
            grace::tokens::Colour::ink_faint);
  }
}

void begin(grace::view::DisplayList& list, float width, float height, std::uint32_t generation) {
  list.clear();
  list.clips.assign(1, grace::view::Rect{0, 0, width, height});
  list.generation = generation;
}

// One window's frame: the client's ground, the title bar and its title, the close button, the border and the grip.
void draw_window(grace::view::DisplayList& list, const Desktop& d, std::size_t slot, bool focused, float scale,
                 const grace::view::Fonts& fonts) {
  using grace::tokens::Colour;
  const grace::desktop::Chrome& c = d.chrome();
  const Rect frame = d.frame(slot);
  const Rect client = d.client(slot);
  const Rect title{frame.x, frame.y, frame.w, c.title + c.border};
  fill(list, client, Colour::ground_1);
  fill(list, title, focused ? Colour::ground_3 : Colour::ground_2);
  const Rect close = d.close_box(slot);
  const float mark = std::round(close.w * 0.3f);
  const float cx = close.x + close.w / 2;
  const float cy = close.y + close.h / 2;
  const float w = std::max(1.0f, std::round(1.5f * scale));
  const Colour ink = focused ? Colour::ink_hi : Colour::ink_mute;
  segment(list, cx - mark / 2, cy - mark / 2, cx + mark / 2, cy + mark / 2, w, ink);
  segment(list, cx - mark / 2, cy + mark / 2, cx + mark / 2, cy - mark / 2, w, ink);
  const float pad = std::round(kTitlePad * scale);
  const float line = grace::view::line_height(grace::tokens::TypeRole::ui, scale);
  const float room = std::max(0.0f, close.x - frame.x - 2 * pad);
  if (room > 0) {
    grace::view::place_text(list, fonts, grace::tokens::TypeRole::ui, scale, d.title(slot), frame.x + pad,
                            frame.y + c.border + std::round((c.title - line) / 2), room, ink, 255, 0);
  }
  stroke(list, frame, focused ? Colour::gold : Colour::rule_strong, c.border);
  if (d.resizable(slot)) {
    grip_marks(list, d.grip_box(slot), scale);
  }
}

// The windowed area's frame: its title bar ("GraceUI"), border and grip, around the menu.
void draw_area(grace::view::DisplayList& list, const Desktop& d, bool focused, float scale,
               const grace::view::Fonts& fonts) {
  using grace::tokens::Colour;
  const Rect area = d.area();
  const Rect title = d.area_title_box();
  fill(list, title, focused ? Colour::ground_3 : Colour::ground_2);
  const float pad = std::round(kTitlePad * scale);
  const float line = grace::view::line_height(grace::tokens::TypeRole::ui, scale);
  grace::view::place_text(list, fonts, grace::tokens::TypeRole::ui, scale, "GraceUI", title.x + pad,
                          title.y + std::round((title.h - line) / 2), std::max(0.0f, title.w - 2 * pad),
                          focused ? Colour::ink_hi : Colour::ink_mute, 255, 0);
  stroke(list, area, focused ? Colour::gold : Colour::rule_strong, d.chrome().border);
  grip_marks(list, d.area_grip_box(), scale);
}

void tessellate_into(std::size_t index, const grace::view::DisplayList& list, const grace::tokens::Palette& palette,
                     std::uint32_t generation) {
  grace::draw::Atlas atlas{grace::abi::kAtlasTexture, 0.0f, 0.0f};
  atlas::white_pixel(atlas.white_u, atlas.white_v);
  grace::abi::DrawListBuffers& buffers = chrome_buffers(index);
  buffers.writer_lock().lock();
  grace::abi::DrawListData& out = buffers.back();
  grace::draw::tessellate(list, palette, atlas, out);
  out.panel_generation = generation;
  out.atlas_generation = atlas::generation();
  out.placed_x = 0.0f;
  out.placed_y = 0.0f;
  buffers.publish();
  buffers.writer_lock().unlock();
}

// ---- GraceUI's thread's wake, in parts.

struct PanelWork {
  std::size_t count = 0;
  struct Item {
    GraceUiConsumer token = 0;
    std::uint64_t panel = 0;
    bool show = false;
    bool place = false;
    Rect client{};
  };
  std::array<Item, 2 * kMaxWindows> items{};  // a slot's last panel hidden and its new one shown, at the most
};

constexpr std::size_t kPostsPerWake = 512;

}  // namespace

// ---- Mods' threads.

bool add(std::uint16_t owner, GraceUiConsumer token, std::string_view mod_id,
         const grace::desktop::WindowSpec& spec) noexcept {
  State& s = state();
  g_lock.lock();
  const bool added = owner < s.mods.size() && s.desktop.add(spec);
  if (added) {
    Mod& mod = s.mods[owner];
    mod.token = token;
    mod.id_length = std::min(mod_id.size(), mod.id.size());
    std::memcpy(mod.id.data(), mod_id.data(), mod.id_length);
  }
  g_lock.unlock();
  if (added) {
    if (grace::input::HolderMail* mail = input::holder_mail(); mail != nullptr) {
      mail->open_box(owner, token);  // its windows' events reach its poll from now, whatever holder is active
    }
  }
  return added;
}

void open(std::uint16_t owner, std::uint64_t panel, std::uint32_t generation) noexcept {
  State& s = state();
  g_lock.lock();
  follow_generation(s, generation, Why::desktop_closed);
  follow_display(s);
  grace::desktop::Placed placed;
  const std::size_t slot = s.desktop.slot_of(owner, panel);
  if (slot < kMaxWindows && !s.desktop.is_open(owner, panel) && owner < s.mods.size()) {
    grace::desktop::Place place;
    if (s.places.find(s.mods[owner].name(), s.desktop.key(slot), place)) {
      placed = grace::desktop::placed_from(place, s.desktop.area_content(), s.scale);
    }
  }
  s.desktop.open(owner, panel, placed);
  s.dirty = true;
  publish_focus(s);
  g_lock.unlock();
  hooks::wake();
}

void close(std::uint16_t owner, std::uint64_t panel) noexcept {
  State& s = state();
  g_lock.lock();
  s.desktop.close(owner, panel, Why::mod);
  s.dirty = true;
  publish_focus(s);
  g_lock.unlock();
  hooks::wake();
}

bool set_bounds(std::uint16_t owner, std::uint64_t panel, const grace::abi::PanelDesc& desc) noexcept {
  State& s = state();
  g_lock.lock();
  const bool done = s.desktop.set_bounds(owner, panel, desc.anchor, desc.x, desc.y, desc.width, desc.height);
  s.dirty = s.dirty || done;
  g_lock.unlock();
  if (done) {
    hooks::wake();
  }
  return done;
}

void forget(std::uint16_t owner) noexcept {
  State& s = state();
  g_lock.lock();
  s.desktop.remove_owner(owner);
  if (owner < s.mods.size()) {
    s.mods[owner] = Mod{};  // its closed events, still in the model's ring, now go nowhere
  }
  s.dirty = true;
  publish_focus(s);
  g_lock.unlock();
  hooks::wake();
}

// ---- GraceUI's thread.

namespace {

// What the windows are owed when no message will come for it (an Alt+Tab, D378): the releases of the keys, pad buttons
// and mouse buttons they saw pressed; and every drag let go. Under the lock; false once there is nothing more.
bool next_owed(State& s, Post& p) noexcept {
  for (std::size_t code = s.presses.next(0); code < Presses::kCodes; code = s.presses.next(code + 1)) {
    const Presses::Window window = s.presses.up(code);
    if (!s.desktop.is_open(window.owner, window.id)) {
      continue;
    }
    p = window_mail(s, window.owner, window.id);
    if (code < Presses::kKeys) {
      p.mail.kind = grace::input::MailKind::key;
      p.mail.key = static_cast<std::uint32_t>(code);
    } else {
      p.mail.kind = grace::input::MailKind::pad;
      p.mail.button = 1u << ((code - Presses::kKeys) % 16);
      p.mail.pad = static_cast<std::uint32_t>((code - Presses::kKeys) / 16);
    }
    return true;
  }
  Route route;
  std::uint32_t button = 0;
  if (s.desktop.next_owed(route, button)) {
    p = window_mail(s, route.owner, route.id);
    p.mail.kind = grace::input::MailKind::pointer;
    p.mail.x = route.x;
    p.mail.y = route.y;
    p.mail.button_event = 1;
    p.mail.button = button;
    return true;
  }
  s.desktop.let_go();
  return false;
}

}  // namespace

bool serve(const Wake& wake) {
  State& s = state();
  if (!s.places_read) {
    s.places_read = true;  // once a session, before the first window can open on this thread's watch
    const std::string text = read_places();
    const Held held;
    if (!text.empty() && !s.places.parse(text)) {
      s.places.clear();
    }
  }
  // GraceUI's thread alone; made once and never freed, their room kept from wake to wake.
  static grace::view::DisplayList& list = *new grace::view::DisplayList();
  static std::array<Post, kPostsPerWake>& posts = *new std::array<Post, kPostsPerWake>();
  std::size_t post_count = 0;
  PanelWork work;
  std::string places_text;
  bool menu_moved = false;
  Held held;
  // The holder: open, closed at an Alt+Tab (kept), or closed.
  if (wake.open) {
    follow_generation(s, wake.generation, Why::desktop_closed);
  } else if (wake.away && s.generation != 0) {
    if (!s.kept_away) {
      while (post_count < posts.size() && next_owed(s, posts[post_count])) {
        ++post_count;
      }
    }
    s.kept_away = true;
  } else if (s.generation != 0 || s.kept_away) {
    if (s.desktop.open_count() > 0) {
      s.desktop.close_all(why_of(wake.closed));
    }
    s.generation = 0;
    s.kept_away = false;
    s.presses.clear();  // their windows have closed, and were told
    s.desktop.let_go();
    s.over_menu = false;
    s.dirty = true;
  }
  // The display and the layout.
  const Rect menu_before = s.menu;
  follow_display(s);
  if (s.width >= 1.0f && wake.layout != s.desktop.layout()) {  // once the display is known: its place is a part of it (D507)
    if (wake.layout == Layout::windowed) {
      if (grace::desktop::Place area; s.places.area(area)) {
        s.desktop.set_area(grace::desktop::area_from(area, s.width, s.height, s.scale));
      }
    }
    s.desktop.set_layout(wake.layout);
    s.dirty = true;
  }
  s.menu = s.desktop.area_content();
  menu_moved = s.menu.x != menu_before.x || s.menu.y != menu_before.y || s.menu.w != menu_before.w ||
               s.menu.h != menu_before.h;
  // The model's events: to the mods, and the places they leave.
  Event event;
  while (s.desktop.next_event(event)) {
    s.dirty = true;
    if (event.kind == Event::Kind::moved) {
      if (event.owner == 0) {
        if (s.desktop.layout() == Layout::windowed) {
          s.places.set_area(grace::desktop::area_place_of(s.desktop.area(), s.width, s.height, s.scale));
          s.places_dirty = true;
        }
      } else if (const std::size_t slot = s.desktop.slot_of(event.owner, event.id);
                 slot < kMaxWindows && event.owner < s.mods.size() && s.mods[event.owner].id_length != 0) {
        if (s.places.set(s.mods[event.owner].name(), s.desktop.key(slot),
                         grace::desktop::place_of(s.desktop.area_content(), s.desktop.client(slot), s.scale))) {
          s.places_dirty = true;
        }
      }
      continue;
    }
    if (post_count < posts.size()) {
      Post& p = posts[post_count++];
      p = window_mail(s, event.owner, event.id);
      p.mail.kind = grace::input::MailKind::window;
      p.mail.window_event = window_event_of(event.kind);
      p.mail.window_why = event.kind == Event::Kind::closed ? static_cast<std::uint32_t>(event.why) : 0u;
      p.mail.width = event.width;
      p.mail.height = event.height;
      if (event.kind == Event::Kind::opened) {
        const std::size_t slot = s.desktop.slot_of(event.owner, event.id);
        if (slot < kMaxWindows) {
          const Rect client = s.desktop.client(slot);
          p.mail.width = client.w;
          p.mail.height = client.h;
        }
      }
    }
  }
  if (s.places_dirty) {
    s.places_dirty = false;
    places_text = s.places.write();
  }
  // The windows' panels: shown where the model puts them while their desktop is drawn, as it is while the menu is away
  // (G49), hidden otherwise.
  const bool drawn = s.generation != 0 && (!s.kept_away || wake.away);
  for (std::size_t slot = 0; slot < kMaxWindows; ++slot) {
    Placed& was = s.placed[slot];
    const bool used = s.desktop.used(slot);
    const std::uint32_t owner = used ? s.desktop.owner(slot) : 0;
    const GraceUiConsumer token = used && owner < s.mods.size() ? s.mods[owner].token : 0;
    const std::uint64_t panel = used ? s.desktop.id(slot) : 0;
    const bool show = used && drawn && s.desktop.open_at(slot) && token != 0;
    const Rect client = show ? s.desktop.client(slot) : Rect{};
    if (was.panel != panel || was.token != token) {
      if (was.shown && was.token != 0) {  // the slot held another window: the last one's panel is hidden
        work.items[work.count++] = PanelWork::Item{was.token, was.panel, false, false, {}};
      }
      was = Placed{false, token, panel, {}};
    }
    if (panel == 0 || token == 0) {
      continue;
    }
    const bool moved = show && (client.x != was.client.x || client.y != was.client.y || client.w != was.client.w ||
                                client.h != was.client.h);
    if (show != was.shown || moved) {
      if (work.count < work.items.size()) {
        work.items[work.count++] = PanelWork::Item{token, panel, show, moved, client};
      }
      was.shown = show;
      if (show) {
        was.client = client;
      }
    }
  }
  publish_focus(s);
  // The frames and the snapshot, when anything they show changed.
  const bool draw = s.dirty || wake.redraw;
  s.dirty = false;
  if (draw) {
    Snapshot& snap = g_snapshots.back();
    snap.generation = drawn ? s.generation : 0;
    snap.windowed = drawn && s.desktop.layout() == Layout::windowed;
    snap.count = 0;
    if (drawn && wake.fonts != nullptr && wake.palette != nullptr) {
      std::size_t focused_slot = kMaxWindows;
      s.desktop.focused(focused_slot);
      for (std::size_t i = 0; i < s.desktop.open_count(); ++i) {
        const std::size_t slot = s.desktop.order(i);
        const std::uint32_t owner = s.desktop.owner(slot);
        if (owner >= s.mods.size() || s.mods[owner].token == 0) {
          continue;
        }
        begin(list, s.width, s.height, wake.fonts->generation);
        draw_window(list, s.desktop, slot, slot == focused_slot, s.scale, *wake.fonts);
        tessellate_into(slot, list, *wake.palette, s.generation);
        const Rect client = s.desktop.client(slot);
        const std::uint64_t panel = s.desktop.id(slot);
        Drawn& d = snap.windows[snap.count++];
        d.panel_slot = static_cast<std::uint32_t>((panel & 0xFFu) - 1u);
        d.panel = panel;
        d.x = client.x;
        d.y = client.y;
        d.w = client.w;
        d.h = client.h;
        d.chrome = static_cast<std::uint32_t>(slot);
      }
      if (snap.windowed) {
        begin(list, s.width, s.height, wake.fonts->generation);
        draw_area(list, s.desktop, s.desktop.menu_focused(), s.scale, *wake.fonts);
        tessellate_into(kAreaChrome, list, *wake.palette, s.generation);
      }
    }
    g_snapshots.publish();
  }
  held.release();
  // Outside the lock: the panels (their own lock), the mail, the file.
  grace::abi::Panels& panels = session::panels();
  for (std::size_t i = 0; i < work.count; ++i) {
    const PanelWork::Item& item = work.items[i];
    if (item.place) {
      grace::abi::PanelDesc desc;
      desc.layer = GRACEUI_LAYER_PANEL;
      desc.anchor = GRACEUI_ANCHOR_TOP_LEFT;
      desc.flags = GRACEUI_PANEL_TAKES_INPUT;
      desc.x = item.client.x;
      desc.y = item.client.y;
      desc.width = std::max(1.0f, item.client.w);
      desc.height = std::max(1.0f, item.client.h);
      panels.set_bounds(item.token, item.panel, desc, true);
    }
    panels.set_visible(item.token, item.panel, item.show);
  }
  for (std::size_t i = 0; i < post_count; ++i) {
    post(posts[i]);
  }
  if (!places_text.empty()) {
    write_places(places_text);
  }
  return menu_moved;
}

Rect menu_rect() noexcept {
  State& s = state();
  g_lock.lock();
  const Rect r = s.menu;
  g_lock.unlock();
  return r;
}

ToMenu pointer(const grace::view::Pointer& in) noexcept {
  using Kind = grace::view::Pointer::Kind;
  State& s = state();
  ToMenu out;
  Post p;
  bool send = false;
  g_lock.lock();
  const Rect m = s.menu;
  const auto to_menu = [&](Kind kind) {
    out.menu = true;
    out.pointer = in;
    out.pointer.kind = kind;
    out.pointer.x = in.x - m.x;
    out.pointer.y = in.y - m.y;
  };
  const auto to_window = [&](const Route& route) {
    p = window_mail(s, route.owner, route.id);
    p.mail.kind = grace::input::MailKind::pointer;
    p.mail.x = route.x;
    p.mail.y = route.y;
    send = true;
  };
  if (s.generation == 0 || s.kept_away) {
    // No desktop drawn: the menu alone, as before windows.
    if (in.kind != Kind::leave) {
      to_menu(in.kind);
    } else {
      to_menu(Kind::leave);
    }
    g_lock.unlock();
    return out;
  }
  switch (in.kind) {
    case Kind::move: {
      const bool dragging = s.desktop.dragging();
      const Route route = s.desktop.move(in.x, in.y);
      if (dragging) {
        s.dirty = true;  // a window or the area moves with the pointer
      }
      if (route.to == Route::To::menu) {
        to_menu(Kind::move);
        s.over_menu = true;
      } else {
        if (s.over_menu) {
          to_menu(Kind::leave);  // off the menu's ground: nothing of it is hovered now
          s.over_menu = false;
        }
        if (route.to == Route::To::window) {
          to_window(route);
        }
      }
      break;
    }
    case Kind::press: {
      const Route route = s.desktop.press(in.x, in.y, in.button);
      s.dirty = true;
      if (route.to == Route::To::menu) {
        to_menu(Kind::press);
        s.over_menu = true;
      } else if (route.to == Route::To::window) {
        to_window(route);
        p.mail.button_event = 1;
        p.mail.button = in.button;
        p.mail.pressed = 1;
      }
      break;
    }
    case Kind::release: {
      const Route route = s.desktop.release(in.x, in.y, in.button);
      s.dirty = true;
      if (route.to == Route::To::menu) {
        to_menu(Kind::release);
      } else if (route.to == Route::To::window) {
        to_window(route);
        p.mail.button_event = 1;
        p.mail.button = in.button;
        p.mail.pressed = 0;
      }
      break;
    }
    case Kind::wheel: {
      const Route route = s.desktop.wheel(in.x, in.y);
      if (route.to == Route::To::menu) {
        to_menu(Kind::wheel);
      } else if (route.to == Route::To::window) {
        to_window(route);
        p.mail.wheel_y = in.wheel;
      }
      break;
    }
    case Kind::leave:
      to_menu(Kind::leave);
      s.over_menu = false;
      break;
  }
  publish_focus(s);
  g_lock.unlock();
  if (send) {
    post(p);
  }
  return out;
}

bool key(std::uint32_t vk, bool down, bool repeat, std::uint32_t modifiers) noexcept {
  State& s = state();
  Post p;
  bool send = false;
  g_lock.lock();
  std::size_t slot = kMaxWindows;
  if (s.generation == 0 || s.kept_away || (down && !s.desktop.focused(slot))) {
    g_lock.unlock();
    return false;
  }
  Presses::Window to;
  if (!down) {
    to = s.presses.up(vk);  // the window that saw the press, focused or not; none, and nobody hears of it (D378)
  } else if (vk == VK_ESCAPE && !s.desktop.takes_escape(slot)) {
    if (!repeat) {
      s.desktop.escape();  // the focused window closes, told why; the focus goes to the window behind it, or the menu
      s.dirty = true;
      publish_focus(s);
    }
  } else {
    to = Presses::Window{s.desktop.owner(slot), s.desktop.id(slot)};
    if (!repeat) {
      s.presses.down(vk, to);
    } else if (!s.presses.held_by(vk, to)) {
      to = {};  // held since before this window had the focus
    }
  }
  if (to.id != 0 && s.desktop.is_open(to.owner, to.id)) {
    p = window_mail(s, to.owner, to.id);
    p.mail.kind = grace::input::MailKind::key;
    p.mail.key = vk;
    p.mail.pressed = down ? 1 : 0;
    p.mail.repeat = repeat ? 1 : 0;
    p.mail.modifiers = modifiers & 0x7u;
    send = true;
  }
  g_lock.unlock();
  if (send) {
    post(p);
  } else {
    hooks::wake();
  }
  return true;
}

bool character(char32_t code_point) noexcept {
  State& s = state();
  g_lock.lock();
  std::size_t slot = kMaxWindows;
  if (s.generation == 0 || s.kept_away || !s.desktop.focused(slot)) {
    g_lock.unlock();
    return false;
  }
  Post p = window_mail(s, s.desktop.owner(slot), s.desktop.id(slot));
  g_lock.unlock();
  p.mail.kind = grace::input::MailKind::character;
  p.mail.code_point = static_cast<std::uint32_t>(code_point);
  post(p);
  return true;
}

void pad(std::uint32_t user, std::uint16_t buttons, std::uint16_t before) noexcept {
  State& s = state();
  std::array<Post, 16> sent;
  std::size_t count = 0;
  g_lock.lock();
  if (s.generation != 0 && !s.kept_away) {
    std::size_t slot = kMaxWindows;
    const bool focused = s.desktop.focused(slot);
    const auto changed = static_cast<std::uint16_t>(buttons ^ before);
    for (std::uint32_t bit = 0; bit < 16; ++bit) {
      const auto mask = static_cast<std::uint16_t>(1u << bit);
      if ((changed & mask) == 0 || mask == 0x0020) {
        continue;  // View is the desktop's own: its chords, and the hints alone (§4.1)
      }
      const bool pressed = (buttons & mask) != 0;
      const std::size_t code = Presses::pad_code(user, bit);
      Presses::Window to;
      if (!pressed) {
        to = s.presses.up(code);  // the window that saw the press, focused or not (D378)
      } else if (focused) {
        to = Presses::Window{s.desktop.owner(slot), s.desktop.id(slot)};
        s.presses.down(code, to);
      }
      if (to.id == 0 || !s.desktop.is_open(to.owner, to.id)) {
        continue;
      }
      Post& p = sent[count++];
      p = window_mail(s, to.owner, to.id);
      p.mail.kind = grace::input::MailKind::pad;
      p.mail.button = mask;
      p.mail.pressed = pressed ? 1 : 0;
      p.mail.pad = user;
    }
  }
  g_lock.unlock();
  for (std::size_t i = 0; i < count; ++i) {
    post(sent[i]);
  }
}

void cycle(int step) noexcept {
  State& s = state();
  g_lock.lock();
  if (s.generation != 0 && !s.kept_away) {
    s.desktop.cycle(step);
    s.dirty = true;
    publish_focus(s);
  }
  g_lock.unlock();
}

void nudge(float stick_x, float stick_y, float ms) noexcept {
  State& s = state();
  g_lock.lock();
  if (s.generation != 0 && !s.kept_away) {
    s.desktop.nudge(stick_x, stick_y, ms);
    s.dirty = true;
  }
  g_lock.unlock();
}

void reset_places() noexcept {
  State& s = state();
  g_lock.lock();
  s.places.clear();
  s.desktop.reset_places();  // their moved events keep where they are now, which is where they first opened
  s.places_dirty = true;
  s.dirty = true;
  g_lock.unlock();
  log_line("the windows' remembered places were reset");
}

bool window_focused() noexcept { return g_window_focus.load(std::memory_order_acquire); }
std::uint32_t focused_owner() noexcept { return g_focus_owner.load(std::memory_order_acquire); }

std::uint32_t open_count() noexcept { return g_open.load(std::memory_order_acquire); }

// ---- The present thread.

const Snapshot& snapshot() noexcept { return g_snapshots.read(); }

grace::abi::DrawListBuffers* chrome(std::uint32_t index) noexcept {
  return index <= kAreaChrome ? g_chrome[index].load(std::memory_order_acquire) : nullptr;
}

#if defined(GRACEUI_TEST_EXPORTS)
void test_view(TestView& out) noexcept {
  out = TestView{};
  State& s = state();
  g_lock.lock();
  out.open = static_cast<std::uint32_t>(s.desktop.open_count());
  std::size_t slot = kMaxWindows;
  out.focused = s.desktop.focused(slot) ? 1u : 0u;
  out.focus = out.focused != 0 ? s.desktop.id(slot) : 0;
  out.layout = s.desktop.layout() == Layout::windowed ? 1u : 0u;
  out.area[0] = s.menu.x;
  out.area[1] = s.menu.y;
  out.area[2] = s.menu.w;
  out.area[3] = s.menu.h;
  out.places = static_cast<std::uint32_t>(s.places.size());
  out.front = s.desktop.open_count() > 0 ? s.desktop.id(s.desktop.order(s.desktop.open_count() - 1)) : 0;
  g_lock.unlock();
}

bool test_window(std::uint64_t panel, float (&out)[8]) noexcept {
  State& s = state();
  g_lock.lock();
  bool found = false;
  for (std::size_t i = 0; i < s.desktop.open_count(); ++i) {
    const std::size_t slot = s.desktop.order(i);
    if (s.desktop.id(slot) == panel) {
      const Rect f = s.desktop.frame(slot);
      const Rect c = s.desktop.client(slot);
      const float values[8] = {f.x, f.y, f.w, f.h, c.x, c.y, c.w, c.h};
      std::copy(std::begin(values), std::end(values), std::begin(out));
      found = true;
      break;
    }
  }
  g_lock.unlock();
  return found;
}
#endif

}  // namespace grace::host::desk
