// menu.cpp: the in-game menu (menu.h; §5.1, D79, D115, D167).
//
// Three threads touch it, and none waits for another: the window procedure pushes keys and the present thread the pad's
// new presses, each into a ring of its own (one producer each); GraceUI's own thread, woken by either, pops them, runs
// the page view and GraceUI's settings store, lays the page out and tessellates it into the back list of a draw list's
// triple buffer, and publishes it; the present thread takes the newest list for the holder of its generation. The
// holder itself is grace-input's (D77): the menu asks for input as any holder does, and the one close routine ends it,
// whoever ends it; the menu's own thread learns of a close at its next wake.
#include "menu.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <map>
#include <set>
#include <span>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>

#include "browser.h"
#include "depth_read.h"
#include "desktop.h"
#include "draw.h"
#include "draw_atlas.h"
#include "draw_capture.h"
#include "grace/abi/drawlist.h"
#include "grace/abi/spin.h"
#include "grace/abi/registry.h"
#include "grace/draw/tessellate.h"
#include "grace/input/devices.h"
#include "grace/input/queue.h"
#include "grace/pictures/image.h"
#include "grace/pages/settings_store.h"
#include "grace/spaces/own_space.h"
#include "grace/spaces/registry.h"
#include "grace/tokens.h"
#include "grace/view/map_image.h"
#include "grace/view/page_view.h"
#include "hooks.h"
#include "hooks_depth.h"
#include "input.h"
#include "log.h"
#include "session.h"
#include "spaces.h"
#include "steam.h"

namespace grace::host::menu {
namespace {

using grace::input::Kind;
using grace::input::Phase;
using grace::view::Key;

// The menu is the holder of kind menu that GraceUI itself asked for (owner 0); a test's holder of that kind is not.
constexpr bool ours(const grace::input::Holder& holder) noexcept {
  return holder.kind == Kind::menu && holder.owner == 0 && holder.phase == Phase::active;
}

struct MenuInput {
  Key key = Key::down;
  std::uint8_t shift = 0;
  std::uint32_t generation = 0;  // the holder it is for
  grace::input::Key captured = grace::input::kNoKey;  // while a capture waits (D209): the key pressed, whole
  std::uint8_t modifiers = 0;                         // and its Ctrl, Shift and Alt (GRACEUI_MOD_*)
  // While a field edits (G38 (a)): one of its keys (an EditKey, plus 1), a character typed, or the clipboard's text,
  // which waits in g_paste.
  std::uint8_t edit = 0;
  char32_t character = 0;
  bool paste = false;
  bool pad = false;  // the present thread's, from the pad: the key hints follow it (D242)
  bool repeat = false;  // a held key's or direction's repeat (D270)
  // The desktop's (G46): not the menu's own input but a window's or the desktop's, routed on GraceUI's thread.
  enum class Window : std::uint8_t { none, key, character, pad, cycle, nudge };
  Window window = Window::none;
  std::uint32_t vk = 0;          // key: its virtual key, down or up
  bool down = false;
  std::uint16_t buttons = 0;     // pad: the buttons now and before, of pad `user`
  std::uint16_t before = 0;
  std::uint8_t user = 0;
  std::int8_t step = 0;          // cycle: +1 the next, -1 the previous
  float stick_x = 0.0f;          // nudge: the left stick, -1 to 1 each way (y down), held for `ms`
  float stick_y = 0.0f;
  float ms = 0.0f;
};

// Whether the menu's view waits for a key to capture (D209): set on GraceUI's thread after each input, read by the
// window procedure's key_down.
constinit std::atomic<bool> g_awaiting_key{false};
constinit std::atomic<bool> g_placing{false};  // something is moved on the screen (D506): a held direction repeats sooner
// Whether one of its fields edits (G38 (a)), likewise: its keys then go to the field, and characters to the menu.
constinit std::atomic<bool> g_editing{false};
// The window procedure's thread alone (key_down, then character, in message order): whether the key last pressed went
// down while a field edited, and whether it was Space taken as the menu's own press (D270).
bool g_pressed_in_field = false;
bool g_pressed_space = false;
constinit std::atomic<bool> g_timer{false};  // Live updates holds bodies Every 5 s (D252): wake once a second
constinit std::atomic<std::int64_t> g_due{0};  // and the open page's next deadline, sooner (D274): 0, none
// The clipboard's text for a paste, read on the window procedure's thread at Ctrl+V and taken on GraceUI's.
constinit grace::abi::SpinLock g_paste_lock;
constinit std::string* g_paste = nullptr;  // made at the first paste, never freed

constinit grace::input::SpscRing<MenuInput, 64> g_keys;  // the window procedure's
constinit grace::input::SpscRing<MenuInput, 64> g_pad;   // the present thread's

// The mouse's events for the menu (§5.5), the present thread's: a move a frame at most, in the display's pixels.
struct MenuPointer {
  grace::view::Pointer pointer{};
  std::uint32_t generation = 0;  // the holder it is for
};
constinit grace::input::SpscRing<MenuPointer, 64> g_pointer;
// A page key's press the menu opens on, for GraceUI's thread (D306).
constinit std::atomic<std::uint32_t> g_page_key{0};
// open_page's page (D375): a mod's page asked for menu holder `generation`, taken by GraceUI's thread.
struct PageTarget {
  std::uint32_t generation = 0;
  std::string space;
  std::string page;
};
constinit grace::abi::SpinLock g_target_lock;
PageTarget* g_target = nullptr;  // under g_target_lock, made at the first open_page
constinit std::atomic<bool> g_target_waiting{false};
constinit std::atomic<grace::abi::DrawListBuffers*> g_lists{nullptr};  // made by GraceUI's thread, never freed
constinit std::atomic<bool> g_off{false};
constinit std::atomic<std::uint32_t> g_width{0};
constinit std::atomic<std::uint32_t> g_height{0};
constinit std::atomic<bool> g_clear_theme{false};  // ui.menu.theme is Grace Clear: the pointer's colours (G31)
// ui.hdr (a HdrSetting) and ui.paper_white_nits, for the present thread's HDR path (D321).
constinit std::atomic<std::uint8_t> g_hdr{0};
constinit std::atomic<float> g_paper_white{grace::view::kPaperWhiteDefault};
constinit std::atomic<float> g_ui_scale{0.0f};  // ui.scale as the store holds it, for the next bake's scale; 0 unread
constinit std::atomic<int> g_plain_text{-1};     // ui.menu.plain_text as the store holds it (D267): 1, 0, or -1 unread
constinit std::atomic<bool> g_reduce_motion{false};  // ui.menu.reduce_motion as the store holds it: no fades (D271)
constinit std::atomic<bool> g_virtual_mouse{false};  // ui.pad.virtual_mouse: the pad moves a pointer (G46, §4.2)
// The present thread's fades, for the test build (D271): frames drawn fading in, and fading out after a close; the
// last frame's alpha, in thousandths.
constinit std::atomic<std::uint32_t> g_fade_in_frames{0};
constinit std::atomic<std::uint32_t> g_fade_out_frames{0};
constinit std::atomic<std::uint32_t> g_alpha_milli{0};
constinit std::atomic<std::uint32_t> g_body_fade_frames{0};  // frames drawn while a page's body faded in (D272)

// The test exports' view (and nothing else reads it).
constinit std::atomic<std::uint64_t> g_published{0};
constinit std::atomic<std::uint64_t> g_frames{0};
constinit std::atomic<std::uint32_t> g_inputs{0};
constinit std::atomic<std::uint32_t> g_refusals{0};
constinit std::atomic<std::uint32_t> g_layout_us{0};
constinit std::atomic<std::uint32_t> g_vertices{0};
constinit std::atomic<std::uint32_t> g_sprites_drawn{0};  // the last list's items drawn from the atlas's sprites (D313)
constinit std::atomic<std::uint32_t> g_reveal_fade_frames{0};  // frames drawn while something just opened faded in
constinit std::atomic<std::uint32_t> g_tint_fade_frames{0};    // and while a new row's tint faded out (D325)
constinit std::atomic<std::uint32_t> g_tints{0};               // the last list's new rows' tints
constinit std::atomic<std::uint32_t> g_picture_faces{0};  // the last list's faces and rows' pictures (D371)
constinit std::atomic<std::uint32_t> g_picture_cells{0};  // the pictures the batch the view holds has
constinit std::atomic<std::uint32_t> g_indices{0};
constinit std::atomic<std::uint32_t> g_commands{0};
constinit std::atomic<float> g_scale{0.0f};

// The present thread's: the pad's buttons as last seen for the holder, so that only a new press counts, and the press
// that was held when the menu opened does nothing until it is released (§5.2).
struct PadSeen {
  std::uint32_t generation;
  std::uint16_t buttons;
  bool left_trigger;
  bool right_trigger;
  std::uint8_t directions;        // up 1, down 2, left 4, right 8: the d-pad's, or the left stick past half its travel
  std::int8_t scroll = 0;         // the right stick held up (1) or down (-1) past half its travel (D242)
  std::int64_t scroll_next = 0;   // when its next step is due (GetTickCount64)
  std::uint8_t repeat = 0;        // the direction that repeats while held, the last pressed (D270); 0, none
  std::int64_t repeat_next = 0;   // when its next repeat is due
  bool view_chorded = false;      // View, held, took part in a desktop chord: its release hides no hints (G46)
  bool nudging = false;           // ... and its left stick moves a window: at its rest the place is kept (D378)
  std::int64_t at_ms = 0;         // this look's time, for the nudge's steps
};
constinit PadSeen g_pad_seen{};
constexpr std::uint16_t kPadView = 0x0020;
constexpr std::uint16_t kPadLb = 0x0100;
constexpr std::uint16_t kPadRb = 0x0200;

constexpr float kStickPress = 16384.0f;  // half the left stick's travel: a press of the d-pad (EST)
constexpr float kStickFull = 29490.0f;   // nine tenths of a stick's travel: a stick's faster steps (EST)
// A held direction's repeat (D270): the first after 400 ms, then one every 80 ms, 40 with the left stick past nine
// tenths of its travel (EST: near a held arrow key's, under Windows' default delay; slower, as a pad's is).
constexpr std::int64_t kRepeatDelayMs = 400;
constexpr std::int64_t kRepeatEveryMs = 80;
constexpr std::int64_t kRepeatFastMs = 40;
constexpr std::int64_t kRepeatPlacingMs = 33;  // while something is moved on the screen, by how long it is held (D506)
constexpr std::int64_t kLandWithinMs = 2000;  // a flow lands on an opening only this soon after it (D278)

// A space the menu shows (D79, D171): GraceUI's own, or a mod's that asked for the game's view.
struct SpaceView {
  std::string id;
  std::string name;
  bool own = false;
  grace::view::PageView view;
  std::vector<grace::view::RailLink> categories;  // its categories, as links to their first pages
  std::uint64_t settings_rev = 0;                 // its settings topic's, as the menu last took it
  grace::protocol::Json values = grace::protocol::Json::object();  // its values, as its settings state last gave them
  bool watching = false;                          // the menu watches its settings topic (while it is open on it)
  // Its open page's component topics the menu draws (D184), watched while the page is open, and their last rev.
  std::map<std::string, std::uint64_t, std::less<>> topics;
  bool finding = false;         // the topic of its own things is watched: the search is open (D508)
  std::uint64_t finds_rev = 0;  // ... and its last rev taken
};

// The in-game map (D301, D302): a map's texture, composed from its space's tiles on this thread, one map at a time, its
// tiles asked as a view's are; handed to the draw path, which uploads it in the textures' batch (G26's counter there).
struct MapWork {
  std::string space;
  std::string map;
  std::uint32_t slot = 0;             // its texture slot in the draw path
  std::int64_t shown_ms = 0;          // when the menu last showed it: the least recently shown gives its slot up first
  std::uint32_t serial = 0;           // the offer drawn, or on its way
  bool offered = false;               // handed to the draw path, not yet drawable
  std::uint32_t rev_offered = 0;
  std::uint32_t width = 0;            // the offer's size
  std::uint32_t height = 0;
  std::shared_ptr<const grace::view::ReliefField> relief_offered;  // the land the offer is drawn on (D305)
  bool drawn = false;                 // rev_drawn's texture is drawable
  std::uint32_t rev_drawn = 0;
  std::uint32_t drawn_width = 0;
  std::uint32_t drawn_height = 0;
  std::shared_ptr<const grace::view::ReliefField> relief_drawn;
  bool failed = false;                // its plan failed at failed_rev: shown in the browser view only
  std::uint32_t failed_rev = 0;
  bool composing = false;
  bool stale = false;                 // the space called stale_rev no longer current: not composed again until it moves
  std::uint32_t stale_rev = 0;
  grace::view::MapImage image;
  std::size_t next_want = 0;                   // the next of image.wants() to ask
  std::map<std::uint64_t, std::size_t> asked;  // a ticket: its want
  std::vector<std::uint8_t> pixels;            // composed, waiting for its slot to take it
  grace::view::PageView::MapPicture told = grace::view::PageView::MapPicture::unavailable;  // the view's, last set
  std::uint64_t told_texture = ~std::uint64_t{0};
  std::uint32_t told_rev = 0;
  std::shared_ptr<const grace::view::ReliefField> told_relief;
};

// A graph's pictures in game (G47, proposal 0021 §3.5, D371): when a page whose graph names pictures opens, the
// thumbnails of the newest 210 it names are composed on this thread into one texture of 2048 by 1024 pixels and handed
// to the draw path's picture slot, which uploads it in the textures' batch (G47's counter there); composed again only
// at a later opening after one of their stamps moved. One graph's batch at a time, as one slot holds.
struct PictureWork {
  std::string space;                  // whose graph: its mod's id, which names its pictures' store
  std::string graph;
  std::string topic;                  // the topic its body was read from (a scope's member, D365)
  std::vector<std::string> keys;      // composed, a cell each in order
  std::vector<std::uint64_t> stamps;  // each key's stamp when composed
  std::vector<bool> present;          // whether its thumbnail was read into its cell
  std::vector<std::uint8_t> pixels;   // composed, waiting for the slot to take it
  std::uint32_t serial = 0;           // the offer drawn, or on its way
  bool offered = false;               // handed to the draw path, not yet drawable
  bool drawn = false;                 // the batch of `serial` is drawable
  bool told = false;                  // the view holds its cells
  bool wanted = false;                // the open page wanted it at the last serve: seen again, it is no new opening
};

// GraceUI's thread's: the spaces' page views, GraceUI's settings and what was laid out last.
struct State {
  bool loaded = false;
  bool open = false;
  std::uint32_t generation = 0;
  std::uint32_t closed = 0;  // the holder a key of the menu's has ended: what was pressed after it is nobody's (D557)
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::uint64_t serial = 0;
  std::string shown_page;          // the space and page the last list showed ("space\npage")
  std::uint64_t page_serial = 0;   // counted up at each change of them: the present thread fades the body in (D272)
  double ui_scale = 1.0;
  grace::desktop::Layout layout = grace::desktop::Layout::full;  // ui.menu.layout (G46)
  grace::desktop::Rect place{};  // the menu's place on the display as last laid out: the desktop's area's content
  bool plain = false;  // ui.menu.plain_text: the serif and display roles in Noto Sans (§3.4, D267)
  bool clear = false;  // ui.menu.theme is Grace Clear
  bool compact = true;  // ui.menu.table_rows is compact: every space's tables (D290)
  bool plain_graphs = false;  // ui.menu.graphs is plain: every space's graphs (D362)
  grace::view::Backdrop backdrop = grace::view::Backdrop::automatic;  // ui.menu.backdrop (D26)
  bool hdr = false;  // the present thread composites in HDR (D321), as the last layout saw it
  std::vector<std::unique_ptr<SpaceView>> spaces;  // the mods' first, in the order they registered, GraceUI's last
  std::size_t active = 0;                          // the space whose page is open
  std::string last_content;                        // the mod's space last open: its wordmark heads GraceUI's rail
  std::uint64_t spaces_rev = 0;                    // the registry's, as the menu last took it
  bool ever_opened = false;
  std::uint32_t next_command = 1;
  std::map<std::uint64_t, std::pair<std::string, std::string>> commands;  // a ticket: its space and its key
  std::map<std::uint64_t, std::string> senders;  // a ticket: the button that sent it, which shows its answer (D501)
  std::map<std::uint64_t, std::string> command_names;  // a ticket: its command's name, for a slow one's sender (D216)
  std::set<std::uint64_t> captures;  // the tickets the capture's modal sent: their answers go back to it (D209)
  std::uint64_t window_ticket = 0;   // the last of them: an older one's window is gone, whatever is open now (D528)
  bool pairing = false;                 // Pair a device's sheet is open (G9)
  // A flow that asks to be shown (D278): landed on once a session, at an opening the player has not moved in yet,
  // within kLandWithinMs of it.
  bool landed = false;
  bool moved = true;
  // The page keys (D306), armed as their pages come and go: the revisions last armed for.
  std::uint64_t page_keys_seen = ~std::uint64_t{0};
  std::uint64_t page_spaces_seen = ~std::uint64_t{0};
  std::int64_t opened_ms = 0;
  bool away = false;                    // let go of input at an Alt+Tab, kept and drawn for the focus's return (G49)
  bool focus_shown = false;             // the focus ring drawn: after a key or the pad, until the mouse (G42)
  bool focus_drawn = false;             // the last published layout's, under g_view_lock (the tests')
  bool pad_mode = false;                // the key hints as the pad's: the last device used (D242)
  const grace::view::PageView* edit_view = nullptr;  // the view, and its edit, the keyboard last followed (D275)
  std::uint64_t edit_seen = 0;                       // by the view's edit_serial; 0, none
  const grace::view::PageView* pad_view = nullptr;   // the last edit a pad's press began, likewise
  std::uint64_t pad_edit = 0;
  bool keyboard_wanted = false;         // the edit seen began from a pad: Steam's floating keyboard, once laid out
  bool keyboard_asked = false;          // asked for that edit: closed when the field is let go
  bool pad_keyboard = false;            // Steam's keyboard can be shown: a pad's A types a slider's value (D326)
  bool hints_shown = true;              // the key hints drawn: View on a pad turns them off and on (D242)
  bool pad_drawn = false;               // the last published layout's, under g_view_lock (the tests')
  bool hints_drawn = true;
  std::string footer;                   // its footer's words
  grace::view::PageView::Sheet sheet;   // as last shown
  std::uint64_t revision = 0;  // GraceUI's own space's, as the menu last took it
  std::uint64_t followed = ~std::uint64_t{0};  // and as the present thread's settings last followed it (D273)
  std::uint64_t states = 0;    // its other topics', as the menu last took them (D181)
  grace::view::DisplayList list;
  std::vector<std::unique_ptr<MapWork>> maps;  // the in-game maps' textures (D301)
  // The maps the open page shows, "<space>\x01<map>", each since when (ms): told to their space by its seen command
  // when they stop showing (D310).
  std::map<std::string, std::int64_t> maps_shown;
  std::uint32_t map_serial = 0;
  PictureWork pictures;  // a graph's pictures' batch (G47, D371)
  std::uint32_t picture_serial = 0;
  std::string page;  // as the test exports read it, under its lock
  std::string focused;
#if defined(GRACEUI_TEST_EXPORTS)
  std::vector<std::pair<std::string, grace::view::PageView::Bounds>> bounds;  // the last layout's, under the same lock
  std::string shown;  // the last layout's words, one text after another, under the same lock
  // Each space's pages at the last layout, "<space>\n<page>", as present (true) or absent (D269), under the same lock.
  std::map<std::string, bool, std::less<>> pages_present;
#endif
};
constinit State* g_state = nullptr;
constinit grace::abi::SpinLock g_view_lock;  // the test exports' copy of page and focused

std::int64_t qpc() noexcept {
  LARGE_INTEGER now{};
  QueryPerformanceCounter(&now);
  return now.QuadPart;
}

std::uint32_t micros_since(std::int64_t start) noexcept {
  LARGE_INTEGER frequency{};
  QueryPerformanceFrequency(&frequency);
  return frequency.QuadPart > 0 ? static_cast<std::uint32_t>((qpc() - start) * 1000000 / frequency.QuadPart) : 0;
}

// GraceUI's own space (D115), shared with the browser's views through one settings store (D169).
grace::spaces::OwnSpace& own_space() {
  grace::spaces::OwnSpace* own = spaces::own();
  if (own == nullptr) {
    throw std::runtime_error("GraceUI's own space does not load");
  }
  return *own;
}

grace::view::PageView& active_view(State& m) { return m.spaces[m.active]->view; }
SpaceView& own_view(State& m) { return *m.spaces.back(); }

// Whether the menu is drawn: open, or away and kept on the screen (G49).
bool on_screen(const State& m) noexcept { return m.open || m.away; }

// A space's categories as links to their first pages, in the increment the space runs (D173, D245): a category with
// no page present is left out, as the space's own rail leaves it out, and each links to its first page present.
std::vector<grace::view::RailLink> category_links(const grace::protocol::SpacePages& pages,
                                                  const grace::view::PageView& view) {
  std::vector<grace::view::RailLink> links;
  for (const grace::protocol::Category& category : pages.categories) {
    for (const std::string& page : category.pages) {
      if (view.present(page)) {
        grace::view::RailLink link{category.name, pages.space, page, true, category.foot.value_or(false)};
        link.icon = category.icon;  // drawn beside its name, as its own space's rail draws it (D277)
        links.push_back(std::move(link));
        break;
      }
    }
  }
  return links;
}

void link_search(State& m);

void load(State& m) {
  grace::spaces::OwnSpace& own = own_space();
  auto view = std::make_unique<SpaceView>();
  view->id = own.pages().space;
  view->name = own.pages().name;
  view->own = true;
  std::string why;
  if (!view->view.load(own.pages(), own.settings(), why)) {
    throw std::runtime_error("GraceUI's own space does not load");
  }
  view->view.set_increment(spaces::increment_text());  // its later pages absent (§4.2.2, D173)
  view->view.set_answers(true);                        // run() and take_topics() say how each command was answered (D501)
  view->categories = category_links(own.pages(), view->view);
  if (!view->view.open("graceui.menu")) {
    throw std::runtime_error("GraceUI's own space has no Menu page");
  }
  m.spaces.push_back(std::move(view));
  m.active = 0;
  m.loaded = true;
  link_search(m);
}

// The rails around each space (D79): a mod's space with GraceUI's at its foot, and from two mods' spaces a switcher;
// GraceUI's own under the wordmark and the categories of the mod's space last open, those of its foot at the foot
// (D248).
void update_rails(State& m) {
  std::vector<SpaceView*> content;
  for (auto& space : m.spaces) {
    if (!space->own) {
      content.push_back(space.get());
    }
  }
  const std::size_t n = content.size();
  for (std::size_t i = 0; i < n; ++i) {
    grace::view::RailContext context;
    context.foot = own_view(m).categories;
    if (n >= 2) {
      const SpaceView& previous = *content[(i + n - 1) % n];
      const SpaceView& next = *content[(i + 1) % n];
      context.switcher = content[i]->name + ", " + std::to_string(i + 1) + " of " + std::to_string(n);
      context.previous = grace::view::RailLink{previous.name, previous.id, previous.categories.empty()
                                                                              ? std::string()
                                                                              : previous.categories[0].page, true};
      context.next = grace::view::RailLink{next.name, next.id, next.categories.empty() ? std::string()
                                                                                       : next.categories[0].page, true};
    }
    content[i]->view.set_rail(std::move(context));
  }
  grace::view::RailContext own_context;
  if (n != 0) {
    const SpaceView* last = content[0];
    for (SpaceView* space : content) {
      if (space->id == m.last_content) {
        last = space;
      }
    }
    own_context.title = last->name;
    for (const grace::view::RailLink& link : last->categories) {  // its foot's at GraceUI's foot too (D248)
      (link.foot ? own_context.foot : own_context.head).push_back(link);
    }
  }
  own_view(m).view.set_rail(std::move(own_context));
}

// The open page's component topics (D184): watched while the page is open and the menu watches its space, one watch a
// topic, given up when the page or the space changes or the menu closes. True if any watch changed.
bool watch_topics(State& m) {
  SpaceView& space = *m.spaces[m.active];
  if (space.own) {
    return false;
  }
  std::vector<std::string> wanted;
  if (space.watching) {
    wanted = space.view.component_topics();
  }
  bool changed = false;
  for (auto it = space.topics.begin(); it != space.topics.end();) {
    if (std::find(wanted.begin(), wanted.end(), it->first) == wanted.end()) {
      spaces::registry().game_watch(space.id, it->first, false);
      it = space.topics.erase(it);
      changed = true;
    } else {
      ++it;
    }
  }
  for (const std::string& topic : wanted) {
    if (space.topics.emplace(topic, 0).second) {
      spaces::registry().game_watch(space.id, topic, true);
      changed = true;
    }
  }
  return changed;
}

void watch(State& m, bool on) {
  SpaceView& space = *m.spaces[m.active];
  if (space.own || space.watching == on) {
    return;
  }
  spaces::registry().game_watch(space.id, "settings", on);
  space.watching = on;
  if (on) {
    space.settings_rev = 0;  // the newest state again, whatever came before
  }
  watch_topics(m);  // its open page's components with it
}

// Search across spaces (D219): each space's view finds every other space's settings too, linked anew whenever the
// spaces change, so that no view keeps a link to one that has gone.
void link_search(State& m) {
  for (std::size_t i = 0; i < m.spaces.size(); ++i) {
    std::vector<grace::view::PageView::SearchOther> others;
    for (std::size_t j = 0; j < m.spaces.size(); ++j) {
      if (j != i) {
        others.push_back({m.spaces[j]->id, m.spaces[j]->name, &m.spaces[j]->view});
      }
    }
    m.spaces[i]->view.set_search_others(std::move(others));
  }
}

// The spaces that asked for the game's view, as the registry has them now: a new one gets a page view, open on its
// first page; one that has gone is dropped, and if it was open, GraceUI's own is (D171).
bool sync_spaces(State& m) {
  const std::uint64_t revision = spaces::registry().spaces_revision();
  if (revision == m.spaces_rev) {
    return false;
  }
  m.spaces_rev = revision;
  const std::string active_id = m.spaces[m.active]->id;
  std::vector<std::unique_ptr<SpaceView>> next;
  for (const auto& listed : spaces::registry().game_spaces()) {
    std::unique_ptr<SpaceView> kept;
    for (auto& space : m.spaces) {
      if (space != nullptr && !space->own && space->id == listed.id) {
        kept = std::move(space);
      }
    }
    if (kept == nullptr) {
      kept = std::make_unique<SpaceView>();
      kept->id = listed.id;
      kept->name = listed.name;
      std::string why;
      if (kept->view.load(*listed.pages, *listed.settings, why)) {
        kept->view.set_increment(listed.increment);  // its later pages absent (§4.2.2, D173)
        kept->view.set_answers(true);                // (D501)
      }
      kept->categories = category_links(*listed.pages, kept->view);
      const std::string page = kept->categories.empty() ? std::string() : kept->categories[0].page;
      if (!why.empty() || !kept->view.open(page)) {
        log_line("the menu cannot show %s's space: %s", listed.id.c_str(), why.c_str());
        continue;
      }
    }
    next.push_back(std::move(kept));
  }
  next.push_back(std::move(m.spaces.back()));  // GraceUI's own, at the foot
  m.spaces = std::move(next);
  m.active = m.spaces.size() - 1;
  for (std::size_t i = 0; i < m.spaces.size(); ++i) {
    if (m.spaces[i]->id == active_id) {
      m.active = i;
    }
  }
  link_search(m);
  update_rails(m);
  return true;
}

void end_placed(State& m);  // below, with run()

// Opens `page` of the space `id`. From a link on another space's rail, focus stays on the rail: on the switcher if it
// was the switcher, else on the page's entry, as opening a category leaves it.
enum class From : std::uint8_t { open, link, switcher };
void activate(State& m, const std::string& id, const std::string& page, From from) {
  for (std::size_t i = 0; i < m.spaces.size(); ++i) {
    if (m.spaces[i]->id != id) {
      continue;
    }
    if (i != m.active) {
      end_placed(m);  // what the space it leaves was moving on the screen stays there (D506)
    }
    watch(m, false);
    m.active = i;
    m.spaces[i]->view.stop_repeats();  // a key held before the switch does nothing in the space it lands in (D270)
    if (!page.empty()) {
      m.spaces[i]->view.open(page);
    }
    if (!m.spaces[i]->own) {
      m.last_content = id;
    }
    update_rails(m);
    if (from != From::open) {
      m.spaces[i]->view.focus_rail(from == From::switcher);
    }
    if (on_screen(m)) {
      watch(m, true);
    }
    return;
  }
}

// A refusal in words, as §6.7's table gives them and the browser view writes them (refusalWords), when the space gave
// none of its own.
const char* refusal_words(grace::protocol::ErrorCode code) noexcept {
  using grace::protocol::ErrorCode;
  switch (code) {
    case ErrorCode::unknown_topic:
    case ErrorCode::unknown_command:
    case ErrorCode::unknown_key: return "Not available in this version.";
    case ErrorCode::invalid_value: return "That value is not allowed here.";
    case ErrorCode::locked: return "Locked in this version.";
    case ErrorCode::not_now: return "Not possible right now.";
    case ErrorCode::busy: return "Busy just now: try again in a moment.";
    case ErrorCode::confirm_required: return "This needs a confirmation first.";
    case ErrorCode::rate_limited: return "Too many changes at once: try again in a moment.";
    case ErrorCode::conflict: return "Changed elsewhere since you opened it.";
    case ErrorCode::unauthorised:
    case ErrorCode::version:
    case ErrorCode::bad_message:
    case ErrorCode::internal: break;
  }
  return "Something went wrong; the log has the details.";
}

// The things of the spaces' own the search finds (D508): each space's topic watched while the search is open, whichever
// space the menu shows, and forgotten as it closes. True if something came for the open search.
bool serve_finds(State& m) {
  const bool wanted = on_screen(m) && active_view(m).searching();
  bool changed = false;
  for (const auto& space : m.spaces) {
    const std::string* topic = space->own ? nullptr : space->view.finds_topic();
    if (topic == nullptr) {
      continue;
    }
    if (wanted != space->finding) {
      space->finding = wanted;
      space->finds_rev = 0;
      spaces::registry().game_watch(space->id, *topic, wanted);
      if (!wanted) {
        space->view.forget_finds();
      }
    }
    grace::protocol::Json body;
    std::uint64_t rev = 0;
    if (wanted && spaces::registry().game_state(space->id, *topic, space->finds_rev, body, rev)) {
      space->finds_rev = rev;
      space->view.set_finds(body);
      changed = true;
    }
  }
  if (changed) {
    active_view(m).search_again();
  }
  return changed;
}

// What the menu watches came back: the open mod's space's settings (its values, what its inherit tri-states resolve
// to), and the results of the menu's commands to mods' spaces (a refusal under its row, as GraceUI's own are).
bool take_from_spaces(State& m) {
  bool changed = false;
  SpaceView& space = *m.spaces[m.active];
  grace::protocol::Json body;
  std::uint64_t rev = 0;
  if (!space.own && space.watching &&
      spaces::registry().game_state(space.id, "settings", space.settings_rev, body, rev)) {
    space.settings_rev = rev;
    if (body.is_object() && body.contains("values") && body["values"].is_object()) {
      space.values = body["values"];
      space.view.set_values(space.values);
      // A page shown with a switch comes and goes with it (D258): GraceUI's rail's links to the space's categories,
      // and the switcher's, are worked out again with the values (D269's review).
      space.categories = category_links(space.view.space_pages(), space.view);
      update_rails(m);
    }
    if (body.is_object() && body.contains("changed") && body["changed"].is_array()) {
      std::vector<std::string> keys;  // the rows the space says are changed (D198)
      for (const grace::protocol::Json& key : body["changed"]) {
        if (key.is_string()) {
          keys.push_back(key.get<std::string>());
        }
      }
      space.view.set_changed(keys);
    }
    if (body.is_object() && body.contains("inherited") && body["inherited"].is_array()) {
      std::vector<grace::protocol::InheritedValue> inherited;
      for (const grace::protocol::Json& item : body["inherited"]) {
        grace::protocol::InheritedValue value;
        grace::protocol::DecodeError error;
        if (decode(item, value, "", error)) {
          inherited.push_back(std::move(value));
        }
      }
      space.view.set_inherited(inherited);
    }
    changed = true;
  }
  for (auto& [topic, seen] : space.topics) {  // its open page's components (D184)
    if (!space.own && spaces::registry().game_state(space.id, topic, seen, body, rev)) {
      seen = rev;
      space.view.set_topic(topic, body);
      changed = true;
    }
  }
  for (const auto& result : spaces::registry().take_game_results()) {
    const auto it = m.commands.find(result.ticket);
    if (it == m.commands.end()) {
      continue;
    }
    if (const auto asked = m.senders.find(result.ticket); asked != m.senders.end()) {
      using Answer = grace::view::PageView::Answer;
      const auto& error = result.result.error;
      for (auto& view : m.spaces) {
        if (view->id == it->second.first) {  // the button that sent it says so for a moment (D501)
          view->view.answered(asked->second, !error.has_value()                                       ? Answer::taken
                                             : *error == grace::protocol::ErrorCode::confirm_required ? Answer::unsaid
                                                                                                      : Answer::refused);
        }
      }
      m.senders.erase(asked);
    }
    if (const auto named = m.command_names.find(result.ticket); named != m.command_names.end()) {
      for (auto& view : m.spaces) {
        if (view->id == it->second.first) {
          view->view.finished(named->second);  // a slow command's control takes presses again (D216)
        }
      }
      m.command_names.erase(named);
    }
    if (m.captures.erase(result.ticket) != 0) {
      for (auto& view : m.spaces) {
        if (view->id == it->second.first) {
          const bool refused = result.result.error.has_value();
          std::string words = refused ? refusal_words(*result.result.error) : std::string();
          if (refused && result.result.detail.has_value() && !result.result.detail->empty()) {
            words = *result.result.detail;
          }
          const bool asks = refused && *result.result.error == grace::protocol::ErrorCode::confirm_required;
          const bool told = result.ticket == m.window_ticket && view->view.capture_answered(!refused, asks, words);
          if (refused && !told && !asks) {
            view->view.refused(it->second.second, words);  // its window was left by Escape meanwhile (D528)
          }
        }
      }
      m.commands.erase(it);
      changed = true;
      continue;
    }
    if (it->second.second.rfind("page:", 0) == 0) {
      // A page of rows (D254): its answer, rows and all, goes back to the list or table that asked, which drops it if
      // it has asked again since.
      for (auto& view : m.spaces) {
        if (view->id == it->second.first) {
          grace::protocol::Result answer = result.result;
          if (answer.error.has_value() && (!answer.detail.has_value() || answer.detail->empty())) {
            answer.detail = refusal_words(*answer.error);  // the view's own words where the space gave none
          }
          view->view.page_answer(it->second.second, answer);
        }
      }
      m.commands.erase(it);
      changed = true;
      continue;
    }
    if (it->second.second.rfind("editor:", 0) == 0) {
      // An editor's command (D217): its answer, body and all, goes to the element that sent it, whatever is open.
      if (result.result.error.has_value()) {
        g_refusals.fetch_add(1, std::memory_order_relaxed);
      }
      for (auto& view : m.spaces) {
        if (view->id == it->second.first) {
          grace::protocol::Result answer = result.result;
          const bool messages = answer.body.has_value() && answer.body->is_object() && answer.body->contains("messages");
          if (answer.error.has_value() && (!answer.detail.has_value() || answer.detail->empty()) && !messages) {
            answer.detail = refusal_words(*answer.error);  // the view's own words where the space gave none
          }
          view->view.editor_answer(it->second.second, answer);
        }
      }
      m.commands.erase(it);
      changed = true;
      continue;
    }
    if (result.result.error.has_value()) {
      g_refusals.fetch_add(1, std::memory_order_relaxed);
      std::string detail = refusal_words(*result.result.error);
      if (result.result.detail.has_value() && !result.result.detail->empty()) {
        detail = *result.result.detail;  // the space's own words (protocol 1.1)
      }
      for (auto& view : m.spaces) {
        if (view->id == it->second.first && !it->second.second.empty()) {
          const std::string& key = it->second.second;
          view->view.refused(key, detail);
          view->view.restore(key, view->values.contains(key) ? view->values[key] : grace::protocol::Json());
        }
      }
    } else {
      for (auto& view : m.spaces) {
        if (view->id == it->second.first && !it->second.second.empty()) {
          // A form the space took: its fields empty (D195); a report's Save: the space's words under it (D263).
          view->view.accepted(it->second.second, result.result.detail.value_or(std::string()));
        }
      }
    }
    m.commands.erase(it);
    changed = true;
  }
  return changed;
}

// GraceUI's own settings that the present thread and the test build read (the scale, the theme, Plain text, Reduce
// motion), as the store holds them now, whether the menu is open or not (D273): read at GraceUI's thread's first wake
// and after every change, a browser's while the menu is closed among them, as the mods hear of them.
// ui.hdr and ui.paper_white_nits, for the present thread (D321).
void follow_screen(const grace::pages::SettingsStore& store) {
  const grace::protocol::Json& hdr = store.held("ui.hdr");
  const grace::view::HdrSetting setting = hdr == "on"    ? grace::view::HdrSetting::on
                                          : hdr == "off" ? grace::view::HdrSetting::off
                                                         : grace::view::HdrSetting::automatic;
  g_hdr.store(static_cast<std::uint8_t>(setting), std::memory_order_relaxed);
  const grace::protocol::Json& white = store.held("ui.paper_white_nits");
  g_paper_white.store(grace::view::clamp_paper_white(white.is_number() ? white.get<float>()
                                                                       : grace::view::kPaperWhiteDefault),
                      std::memory_order_relaxed);
}

grace::view::Backdrop backdrop_of(const grace::pages::SettingsStore& store) {
  const grace::protocol::Json& backdrop = store.held("ui.menu.backdrop");
  return backdrop == "dim"      ? grace::view::Backdrop::dim
         : backdrop == "opaque" ? grace::view::Backdrop::opaque
                                : grace::view::Backdrop::automatic;
}

void follow_settings(State& m) {
  try {
    const std::uint64_t revision = own_space().revision();
    if (revision == m.followed) {
      return;
    }
    const grace::pages::SettingsStore& store = own_space().store();
    const grace::protocol::Json& scale = store.held("ui.scale");
    g_ui_scale.store(scale.is_number() ? static_cast<float>(scale.get<double>()) : 1.0f, std::memory_order_relaxed);
    g_clear_theme.store(store.held("ui.menu.theme") == "clear", std::memory_order_relaxed);
    g_plain_text.store(store.held("ui.menu.plain_text") == true ? 1 : 0, std::memory_order_relaxed);
    g_reduce_motion.store(store.held("ui.menu.reduce_motion") == true, std::memory_order_relaxed);
    g_virtual_mouse.store(store.held("ui.pad.virtual_mouse") == true, std::memory_order_relaxed);
    follow_screen(store);
    const bool reads_depth = store.held("ui.trial.depth_read") == true;  // D560
    hooks_depth::want(reads_depth || store.held("ui.trial.depth") == true);  // D552: what it reads, it hears of first
    depth_read::want(reads_depth);
    m.backdrop = backdrop_of(store);
    m.layout = store.held("ui.menu.layout") == "windowed" ? grace::desktop::Layout::windowed
                                                          : grace::desktop::Layout::full;  // G46
    m.followed = revision;
  } catch (...) {
    // GraceUI's own space not loaded yet: followed at a later wake
  }
}

// What a changed setting does at once (its effect "now"): the scale, the theme. The rest are kept for their users.
void take_effects(State& m) {
  const grace::pages::SettingsStore& store = own_space().store();
  const grace::protocol::Json& scale = store.held("ui.scale");
  m.ui_scale = scale.is_number() ? scale.get<double>() : 1.0;
  g_ui_scale.store(static_cast<float>(m.ui_scale), std::memory_order_relaxed);
  m.clear = store.held("ui.menu.theme") == "clear";
  g_clear_theme.store(m.clear, std::memory_order_relaxed);
  m.plain = store.held("ui.menu.plain_text") == true;
  g_plain_text.store(m.plain ? 1 : 0, std::memory_order_relaxed);
  g_reduce_motion.store(store.held("ui.menu.reduce_motion") == true, std::memory_order_relaxed);
  g_virtual_mouse.store(store.held("ui.pad.virtual_mouse") == true, std::memory_order_relaxed);
  m.layout = store.held("ui.menu.layout") == "windowed" ? grace::desktop::Layout::windowed
                                                        : grace::desktop::Layout::full;  // the desktop's area (G46)
  m.compact = store.held("ui.menu.table_rows") != "comfortable";
  m.plain_graphs = store.held("ui.menu.graphs") == "plain";
  follow_screen(store);
  m.backdrop = backdrop_of(store);
  own_view(m).view.set_values(store.values());
  m.revision = own_space().revision();
  spaces::publish_ui_scale(own_space());  // the mods hear of a new ui.scale (D180)
  spaces::publish_menu_key(own_space());  // a new menu key works at once (D208)
  spaces::keep_own_settings();  // for the next session (D179): only after a change
}

// GraceUI's own topics other than its settings (the Mods page's, D181), as its space last published them, to the menu's
// view of it. True if any changed.
bool take_topics(State& m) {
  const grace::spaces::OwnSpace& own = own_space();
  if (m.states == own.states_revision()) {
    return false;
  }
  m.states = own.states_revision();
  for (const grace::protocol::TopicInfo& topic : own.pages().topics) {
    if (const grace::protocol::Json* body = own.state_of(topic.id); body != nullptr) {
      own_view(m).view.set_topic(topic.id, *body);
    }
  }
  return true;
}

std::string key_of(const grace::protocol::Cmd& command) {
  const grace::protocol::Json& args = command.args;
  for (const char* field : {"key", "target"}) {
    if (args.is_object() && args.contains(field) && args[field].is_string()) {
      return args[field].get<std::string>();
    }
  }
  return {};
}

// Pair a device's sheet (G9, §7.2 item 16): the code and where to enter it, then the device paired, or why it ended.
// The code and the address are shown here alone, in game: never on a page, in a topic or in the log (D66, PV3).
grace::view::PageView::Sheet pairing_sheet(const spaces::PairingView& view) {
  grace::view::PageView::Sheet sheet;
  switch (view.state) {
    case spaces::PairingView::State::showing: {
      sheet.title = "Pair a device";
      sheet.figure = view.code.size() == 6 ? view.code.substr(0, 3) + " " + view.code.substr(3) : view.code;
      sheet.lines.push_back(view.addresses.size() == 1
                                ? "On the phone or computer, open this address in its browser:"
                                : "On the phone or computer, open one of these addresses in its browser:");
      for (const std::string& address : view.addresses) {
        sheet.lines.push_back(address);
      }
      char left[16] = {};
      std::snprintf(left, sizeof left, "%u:%02u", view.seconds / 60, view.seconds % 60);
      sheet.lines.push_back("Enter this code there, with a name for the device. It works once, for " + std::string(left) +
                            " more, while this stays open.");
      break;
    }
    case spaces::PairingView::State::paired:
      sheet.title = "Paired";
      sheet.lines.push_back(view.paired_name + " is paired, and opens the browser view from now on.");
      sheet.lines.push_back("It is listed under Other devices, where Forget revokes it.");
      break;
    case spaces::PairingView::State::ended:
      sheet.title = "The code has ended";
      sheet.lines.push_back(view.why);
      sheet.lines.push_back("Close this, and choose Pair a device again for a new code.");
      break;
    case spaces::PairingView::State::none:
      break;
  }
  return sheet;
}

// The sheet as it should be now: shown again when its words changed (each second, while the code shows). True if so.
bool refresh_pairing(State& m) {
  if (!m.pairing) {
    return false;
  }
  if (!own_view(m).view.sheet_open()) {
    m.pairing = false;  // closed by the view itself: the code goes with it
    spaces::cancel_pairing();
    return true;
  }
  grace::view::PageView::Sheet sheet = pairing_sheet(spaces::pairing_view());
  if (sheet == m.sheet) {
    return false;
  }
  m.sheet = sheet;
  own_view(m).view.show_sheet(std::move(sheet));
  return true;
}

void end_pairing(State& m) {
  if (m.pairing) {
    spaces::cancel_pairing();  // void at once (D113)
    own_view(m).view.close_sheet();
    m.pairing = false;
    m.sheet = {};
  }
}

// A command from the page view: GraceUI's own space answers it here, at its one entry point (invariant 3); a mod's
// space's goes to the mod, as a view's command does, and its result comes back to the menu (D171).
void run_command(State& m, const grace::protocol::Cmd& command, const std::string& sender) {
  if (command.name == "menu.close") {
    input::close_holder(grace::input::Closed::released, m.generation);
    return;
  }
  SpaceView& space = *m.spaces[m.active];
  if (!space.own) {
    grace::protocol::Cmd sent = command;
    sent.space = space.id;
    sent.id = m.next_command++;
    // Where its answer's words go: the row of a table's switch or row action that sent it (D181, D192), else the
    // setting it names. A form's, a section's and the header's go with their page: another may use their names (D438).
    const std::string focused = space.view.acting();  // a window's command is its opener's, wherever the focus is by now
    const auto here = [&](std::string_view id) { return grace::view::PageView::of_page(id, space.view.page()); };
    // A setting's change goes by the setting whatever has the focus: two are moved on the screen from one action (D506),
    // and their last values go out once the focus is back on the page (D535).
    const bool setting = sent.name == "settings.set" || sent.name == "settings.reset";
    const std::string where = setting                                    ? key_of(command)
                              : focused.rfind("cell:", 0) == 0           ? focused.substr(5)
                              : focused.rfind("row:", 0) == 0            ? focused.substr(4)
                              : focused.rfind("section-action:", 0) == 0 ? here(focused.substr(15))
                              : focused.rfind("submit:", 0) == 0         ? here(focused.substr(7))  // a form's (D195)
                              : focused.rfind("secret:", 0) == 0         ? focused.substr(7)  // a row secret's (D194)
                              : focused.rfind("editor:", 0) == 0         ? focused  // an editor's, whole (D217)
                              : focused.rfind("share:", 0) == 0          ? focused.substr(6)  // a report's Save (D263)
                              : focused.rfind("flow:", 0) == 0           ? focused  // a flow's button, whole (D278)
                              : focused.rfind("action:", 0) == 0         ? here(focused)  // a header's (D278)
                                                                         : key_of(command);
    std::uint64_t ticket = 0;
    const bool capture = space.view.capture_open();
    const std::string name = sent.name;
    if (spaces::registry().game_command(space.id, std::move(sent), ticket)) {
      m.commands[ticket] = {space.id, where};
      m.command_names[ticket] = name;
      if (!sender.empty()) {
        m.senders[ticket] = sender;  // its button says how it was answered (D501)
      }
      if (capture) {
        m.captures.insert(ticket);
        m.window_ticket = ticket;
      } else if (setting) {
        space.view.change_sent(where);  // its row shows the player's choice until the mod's answer (D440)
      }
    } else {
      g_refusals.fetch_add(1, std::memory_order_relaxed);
      space.view.finished(name);  // never sent: nothing to wait for
      space.view.answered(sender, grace::view::PageView::Answer::refused);
      if (capture) {
        space.view.capture_answered(false, false, "Not now: the space has too many commands waiting.");
      } else if (where.rfind("editor:", 0) == 0) {
        grace::protocol::Result busy;
        busy.error = grace::protocol::ErrorCode::busy;
        busy.detail = "Not now: the space has too many commands waiting.";
        space.view.editor_answer(where, busy);
      } else {
        space.view.refused(where, "Not now: the space has too many commands waiting.");
        space.view.restore(where, space.values.contains(where) ? space.values[where] : grace::protocol::Json());
      }
    }
    return;
  }
  if (own_view(m).view.capture_open()) {
    // The capture's command (D209): its answer goes back to the modal, which asks before a move.
    const grace::pages::Outcome outcome = own_space().apply(command);
    if (!outcome.ok) {
      g_refusals.fetch_add(1, std::memory_order_relaxed);
    }
    own_view(m).view.capture_answered(
        outcome.ok, !outcome.ok && outcome.error == grace::protocol::ErrorCode::confirm_required,
        outcome.ok ? std::string_view() : std::string_view(outcome.detail));
    if (command.name == "settings.set") {
      take_effects(m);
    }
    take_topics(m);
    return;
  }
  if (command.name == "settings.set" || command.name == "settings.reset") {
    const grace::pages::Outcome outcome = own_space().apply(command);  // the browser's views see it too
    if (!outcome.ok) {
      g_refusals.fetch_add(1, std::memory_order_relaxed);
      own_view(m).view.refused(key_of(command), outcome.detail);
    }
    take_effects(m);
    return;
  }
  if (command.name == "dashboard.disconnect") {
    spaces::disconnect_browsers();  // a new session cookie; every browser must load the page again (§7.2 item 17)
    log_line("the menu's Disconnect: every browser's session ended");
    return;
  }
  if (command.name == "dashboard.pair") {
    // Pair a device (G9): its code on a sheet over the menu, valid while the sheet stays open (D113).
    const spaces::PairingStart start = spaces::start_pairing();
    if (!start.ok) {
      g_refusals.fetch_add(1, std::memory_order_relaxed);
      const std::string focused = own_view(m).view.focused();
      own_view(m).view.refused(
          grace::view::PageView::of_page(focused.rfind("section-action:", 0) == 0 ? focused.substr(15) : focused,
                                         own_view(m).view.page()),
          start.words);
      return;
    }
    m.pairing = true;
    m.sheet = pairing_sheet(spaces::pairing_view());
    own_view(m).view.show_sheet(m.sheet);  // open before refresh_pairing looks, which takes a closed sheet as ended
    return;
  }
  // Its other commands (a Mods page switch, D181) go to the one entry point the browser's views use too.
  const grace::pages::Outcome outcome = own_space().apply(command);
  if (!outcome.ok) {
    g_refusals.fetch_add(1, std::memory_order_relaxed);
    const std::string focused = own_view(m).view.focused();
    own_view(m).view.refused(focused.rfind("cell:", 0) == 0 ? focused.substr(5) : key_of(command),
                             outcome.detail.empty() ? "Not possible right now." : outcome.detail);
  }
  take_topics(m);
}

// The same, and the button that sent it told how GraceUI's own space answered it, here and now (D501). A mod's answer
// comes later, to take_topics().
void run(State& m, const grace::protocol::Cmd& command, const std::string& sender) {
  const bool own = m.spaces[m.active]->own;
  const std::uint32_t refused_before = g_refusals.load(std::memory_order_relaxed);
  run_command(m, command, sender);
  if (own && !sender.empty()) {
    own_view(m).view.answered(sender, g_refusals.load(std::memory_order_relaxed) == refused_before
                                          ? grace::view::PageView::Answer::taken
                                          : grace::view::PageView::Answer::refused);
  }
}

// What is moved on the screen (D506): each change it has for its space now, sent as any setting's is. True if any was.
bool send_placed(State& m) {
  bool any = false;
  for (grace::protocol::Cmd change; active_view(m).take_place(change);) {
    run(m, change, std::string());
    any = true;
  }
  return any;
}

// The end of it by anything but the player's own keys: it stays where it is, and its space hears its last.
void end_placed(State& m) {
  active_view(m).end_placing(true);
  send_placed(m);
}

// What a key, a button or the mouse did in the page view.
void act(State& m, const grace::view::Action& action) {
  const bool on_switcher = active_view(m).focused() == "rail:switcher";
  switch (action.kind) {
    case grace::view::Action::Kind::command:
      run(m, action.command, active_view(m).take_sender());
      break;
    case grace::view::Action::Kind::close:
      m.closed = m.generation;  // Esc from anywhere, or B on the rail (§5.3): nothing pressed since reaches the page
      input::close_holder(grace::input::Closed::released, m.generation);
      break;
    case grace::view::Action::Kind::open_browser:
      browser::open();  // the top bar's button (D492)
      break;
    case grace::view::Action::Kind::sheet_closed:
      end_pairing(m);  // its Close: the code is void (G9)
      break;
    case grace::view::Action::Kind::switch_space:
      activate(m, action.space, action.page, on_switcher ? From::switcher : From::link);  // another space (D79, D171)
      if (!action.key.empty() && m.spaces[m.active]->id == action.space) {
        m.spaces[m.active]->view.reveal(action.key);  // a search hit's row, on its home page (D219)
      } else if (!action.row.empty() && m.spaces[m.active]->id == action.space) {
        m.spaces[m.active]->view.open_row(action.page, action.row);  // a thing of the space's own (D508)
      }
      break;
    case grace::view::Action::Kind::opened_page:
    case grace::view::Action::Kind::none:
      break;
  }
}

// Ctrl+C or Ctrl+X in a field (G38 (a)): its text on the clipboard, as Unicode, from GraceUI's own thread. The game's
// window is the clipboard's owner, so that the clipboard takes the text (a null owner would refuse it).
void put_on_clipboard(const std::string& utf8) noexcept {
  const int units = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
  if (units <= 0 || !OpenClipboard(input::window())) {
    return;
  }
  EmptyClipboard();
  if (HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, (static_cast<SIZE_T>(units) + 1) * sizeof(wchar_t)); memory != nullptr) {
    if (auto* text = static_cast<wchar_t*>(GlobalLock(memory)); text != nullptr) {
      MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), text, units);
      text[units] = L'\0';
      GlobalUnlock(memory);
      if (SetClipboardData(CF_UNICODETEXT, memory) == nullptr) {
        GlobalFree(memory);  // the clipboard did not take it
      }
    } else {
      GlobalFree(memory);
    }
  }
  CloseClipboard();
}

// The desktop's input (G46): a focused window's key, character or pad, or the pad's cycle and nudge. The desktop routes
// it (desktop.h); what it draws differently is published after the wake's input.
void take_window(const MenuInput& in) {
  using Window = MenuInput::Window;
  switch (in.window) {
    case Window::key: desk::key(in.vk, in.down, in.repeat, in.modifiers); break;
    case Window::character: desk::character(in.character); break;
    case Window::pad: desk::pad(in.user, in.buttons, in.before); break;
    case Window::cycle: desk::cycle(in.step); break;
    case Window::nudge: desk::nudge(in.stick_x, in.stick_y, in.ms); break;
    case Window::none: break;
  }
}

void take(State& m, const MenuInput& in, bool& dirty) {
  if (in.generation != m.generation || in.generation == m.closed) {
    return;  // pressed for an earlier holder, or after the Esc that ended this one
  }
  if (in.window != MenuInput::Window::none) {
    take_window(in);
    return;
  }
  m.moved = true;  // the player acts: no flow lands on them now (D278)
  grace::view::PageView& view = active_view(m);
  if (in.character != 0 && !view.editing() && in.character != U'/') {
    return;  // a menu key's own character (Q, E, Enter): nothing to type it into, nothing to lay out again
  }
  const std::uint64_t edits_before = view.edit_serial();
  grace::view::Action action;
  if (in.captured != grace::input::kNoKey) {
    action = view.captured(grace::input::key_text(in.captured, in.modifiers));
  } else if (in.character != 0) {
    action = view.typed(in.character);
  } else if (in.paste) {
    std::string text;
    g_paste_lock.lock();
    if (g_paste != nullptr) {
      text.swap(*g_paste);
    }
    g_paste_lock.unlock();
    action = view.pasted(text);
  } else if (in.edit != 0) {
    action = view.edit(grace::view::PageView::EditInput{static_cast<grace::view::PageView::EditKey>(in.edit - 1),
                                                         (in.modifiers & 2u) != 0, (in.modifiers & 1u) != 0});
  } else {
    action = view.input(grace::view::Input{in.key, in.shift != 0, in.pad, in.repeat});
  }
  if (action.kind != grace::view::Action::Kind::close) {
    m.focus_shown = true;  // a key or the pad: the ring shows where they act (G42), not as the menu goes
  }
  // The last device used and the key hints' View toggle are the menu's, whichever space's view is drawn (D242).
  m.pad_mode = in.pad && in.captured == grace::input::kNoKey && in.character == 0 && !in.paste && in.edit == 0;
  m.hints_shown = view.hints_shown();
  g_inputs.fetch_add(1, std::memory_order_relaxed);
  dirty = true;
  act(m, action);
  if (std::string copied; active_view(m).take_clipboard(copied)) {
    put_on_clipboard(copied);
  }
  if (in.pad && view.editing() && view.edit_serial() != edits_before) {
    m.pad_view = &view;  // this press, the pad's, began the edit: Steam's floating keyboard for it (D275)
    m.pad_edit = view.edit_serial();
  }
  g_awaiting_key.store(active_view(m).awaiting_key(), std::memory_order_release);
  g_editing.store(active_view(m).editing(), std::memory_order_release);
}

// The open page laid out into m.list, as the menu's own state has it: what publish() draws, and what a press given again
// is tested on (D481).
grace::view::Viewport lay_out(State& m, const grace::view::Fonts& fonts) {
  const float scale = static_cast<float>(m.height) / 1080.0f * static_cast<float>(m.ui_scale);  // §3.13
  active_view(m).set_focus_shown(m.focus_shown);  // the menu's, whichever space's view is drawn (G42)
  active_view(m).set_pad_mode(m.pad_mode);        // likewise the last device used, and View's toggle (D242)
  active_view(m).set_compact_rows(m.compact);     // and Table rows, GraceUI's for every space's tables (D290)
  active_view(m).set_close_key(grace::input::key_name(input::menu_key()));  // as the player set it (D406)
  active_view(m).set_plain_graphs(m.plain_graphs);  // and Graphs, full or plain (D362)
  GraceUiBrowserView served{};
  spaces::browser_view(served);  // Open in browser and its address (D492), while it is served
  active_view(m).set_browser(served.port != 0 ? "127.0.0.1:" + std::to_string(served.port) : std::string());
  grace::view::HdrChoice drawn;
  drawn.hdr = m.hdr;  // and the backdrop: opaque in HDR on auto (D26, D321)
  active_view(m).set_opaque_backdrop(grace::view::opaque_backdrop(m.backdrop, drawn));
  active_view(m).set_hints_shown(m.hints_shown);
  active_view(m).set_reduce_motion(g_reduce_motion.load(std::memory_order_relaxed));  // no new rows' tint (D325)
  if (m.spaces[m.active]->id + "\n" + std::string(active_view(m).page()) != m.shown_page) {
    active_view(m).forget_feeds();  // another page or space: what its live feeds hold is not new (D325)
  }
  active_view(m).set_pad_keyboard(m.pad_keyboard);  // a pad's A types a slider's value where Steam can (D326)
  // The menu lays out in the desktop's area (G46): the windowed area's content, or the whole display.
  grace::desktop::Rect place = desk::menu_rect();
  if (place.w < 1.0f || place.h < 1.0f) {
    place = grace::desktop::Rect{0.0f, 0.0f, static_cast<float>(m.width), static_cast<float>(m.height)};
  }
  m.place = place;
  const grace::view::Viewport viewport{place.w, place.h, scale};
  active_view(m).layout(viewport, fonts, m.list);
  return viewport;
}

void take_pointer(State& m, const MenuPointer& routed, bool& dirty) {
  if (routed.generation != m.generation) {
    return;  // for an earlier holder
  }
  // The desktop first (G46): a window's, its frame's, or the menu's, in the menu's own pixels.
  const desk::ToMenu to = desk::pointer(routed.pointer);
  using PointerKind = grace::view::Pointer::Kind;
  if (!to.menu || ((to.pointer.kind == PointerKind::press || to.pointer.kind == PointerKind::release) &&
                   to.pointer.button > grace::view::kButtonWheel)) {
    return;  // not the menu's, or a button the menu has no use for
  }
  MenuPointer in = routed;
  in.pointer = to.pointer;
  if (in.pointer.kind != grace::view::Pointer::Kind::leave) {
    m.focus_shown = false;  // the mouse: the ring goes, the focus stays (G42)
    m.pad_mode = false;     // and the key hints are the keyboard's (D242)
  }
  if (in.pointer.kind != grace::view::Pointer::Kind::leave && in.pointer.kind != grace::view::Pointer::Kind::move) {
    m.moved = true;  // a press or the wheel: no flow lands on them now (D278)
  }
  const grace::view::Action action = active_view(m).pointer(in.pointer);
  if (in.pointer.kind != grace::view::Pointer::Kind::move) {
    g_inputs.fetch_add(1, std::memory_order_relaxed);
  }
  dirty = true;  // a move changes what is hovered
  grace::view::PageView* const pressed = &active_view(m);
  act(m, action);
  // A press that ended an edit with its command (D481): once more, on the page without the edited field, and let go at
  // once, for its release may have come by now.
  const grace::view::Fonts* const fonts = atlas::menu_fonts(m.plain);
  if (pressed->press_left() && m.open && &active_view(m) == pressed && fonts != nullptr && m.width != 0 &&
      m.height != 0) {
    lay_out(m, *fonts);
    if (grace::view::Pointer again; pressed->take_press(again)) {
      act(m, pressed->pointer(again));
      active_view(m).pointer(grace::view::Pointer{grace::view::Pointer::Kind::release, again.x, again.y, 0});
    }
  }
  if (std::string copied; active_view(m).take_clipboard(copied)) {
    put_on_clipboard(copied);  // a click on a report's Copy (D263), on the click itself, as a key's press is
  }
}

// Steam's floating keyboard (§5.6, D275): an edit begun by a pad's press (take_input records which, input by input)
// opens it once, beside the field's box as this layout drew it, one line: every field of GraceUI's ends at Enter, a
// prose well's too. Another edit, the field let go, or the menu closed or gone away closes it; an edit that outlives
// an Alt+Tab does not open it again on the return, so that a keyboard that took the window's focus could never open
// and close it in turn. GraceUI's own thread, before the list is published: Steam's call may take a while, and the
// present thread never waits.
void keyboard_let_go(State& m) {
  if (m.keyboard_asked) {
    steam::dismiss_owner(steam::kMenu);
  }
  m.keyboard_wanted = false;
  m.keyboard_asked = false;
}

// True if the edit was dropped (a slider's typed entry with no keyboard after all, D326): the page is laid out again.
bool follow_keyboard(State& m) {
  const grace::view::PageView& view = active_view(m);
  if (!view.editing()) {
    keyboard_let_go(m);
    m.edit_view = nullptr;
    m.edit_seen = 0;
    return false;
  }
  if (&view != m.edit_view || view.edit_serial() != m.edit_seen) {
    keyboard_let_go(m);  // another edit: the last one's keyboard goes, and this one's is its own
    m.edit_view = &view;
    m.edit_seen = view.edit_serial();
    m.keyboard_wanted = m.pad_view == m.edit_view && m.pad_edit == m.edit_seen;
  }
  const grace::view::Rect box = view.edit_box();
  if (!m.keyboard_wanted || box.w <= 0 || box.h <= 0) {
    return false;
  }
  m.keyboard_wanted = false;
  m.keyboard_asked = true;
  auto x = static_cast<std::int32_t>(box.x + m.place.x);  // the view's pixels are the desktop's area's (G46)
  auto y = static_cast<std::int32_t>(box.y + m.place.y);
  auto w = static_cast<std::int32_t>(box.w);
  auto h = static_cast<std::int32_t>(box.h);
  input::buffer_to_client(x, y, w, h);
  // A slider's typed entry in Steam's numeric mode (D326); every other field one line.
  const bool number = view.edit_number();
  const steam::Outcome shown = steam::show_keyboard(
      steam::kMenu, m.generation, number ? steam::KeyboardMode::numeric : steam::KeyboardMode::single_line, x, y, w, h);
  if (shown == steam::Outcome::unavailable && number) {
    // Steam declined after all: a pad cannot type the number, so its entry goes as Escape drops it, and a pad's A opens
    // none again this session (D326). A text field stays, as D275 has it: the keyboard may type into it.
    m.pad_keyboard = false;
    active_view(m).set_pad_keyboard(false);
    active_view(m).edit(grace::view::PageView::EditInput{grace::view::PageView::EditKey::escape});
    return true;
  }
  return false;
}

void publish(State& m) {
  const grace::view::Fonts* fonts = atlas::menu_fonts(m.plain);  // Plain text's table while it is on (D267)
  grace::abi::DrawListBuffers* lists = g_lists.load(std::memory_order_acquire);
  if (fonts == nullptr || lists == nullptr || m.width == 0 || m.height == 0) {
    return;
  }
  const std::int64_t started = qpc();
  const grace::view::Viewport viewport = lay_out(m, *fonts);
  const float scale = viewport.scale;
  const grace::desktop::Rect place = m.place;
  if (follow_keyboard(m)) {  // the field's box as just laid out, before the list is published (D275)
    active_view(m).layout(viewport, *fonts, m.list);  // ... or the entry dropped, with no keyboard for it (D326)
    follow_keyboard(m);
    g_editing.store(m.open && active_view(m).editing(), std::memory_order_release);  // a dropped entry takes no key
  }
  grace::draw::Atlas atlas{grace::abi::kAtlasTexture, 0.0f, 0.0f};
  atlas::white_pixel(atlas.white_u, atlas.white_v);
  const grace::tokens::Palette& palette = m.clear ? grace::tokens::kClear.colour : grace::tokens::kGrace.colour;
  lists->writer_lock().lock();
  grace::abi::DrawListData& out = lists->back();
  const grace::draw::Stats stats = grace::draw::tessellate(m.list, palette, atlas, out, place.x, place.y);
  out.serial = ++m.serial;
  out.panel_generation = m.generation;  // drawn only for this holder
  if (std::string page = m.spaces[m.active]->id + "\n" + std::string(active_view(m).page()); page != m.shown_page) {
    m.shown_page = std::move(page);
    ++m.page_serial;  // another page, or another space's: its body fades in (§3.10, D272)
  }
  out.page_serial = m.page_serial;
  out.atlas_generation = atlas::generation();
  out.placed_x = 0.0f;
  out.placed_y = 0.0f;
  lists->publish();
  lists->writer_lock().unlock();
  g_published.fetch_add(1, std::memory_order_relaxed);
  g_layout_us.store(micros_since(started), std::memory_order_relaxed);
  g_vertices.store(stats.vertices, std::memory_order_relaxed);
  g_tints.store(m.list.tint_count, std::memory_order_relaxed);
  g_picture_faces.store(static_cast<std::uint32_t>(active_view(m).graph_faces_drawn()), std::memory_order_relaxed);
  g_sprites_drawn.store(static_cast<std::uint32_t>(std::count_if(
                            m.list.items.begin(), m.list.items.end(),
                            [](const grace::view::Item& item) { return item.shape == grace::view::Shape::sprite; })),
                        std::memory_order_relaxed);
  g_indices.store(stats.indices, std::memory_order_relaxed);
  g_commands.store(stats.commands, std::memory_order_relaxed);
  g_scale.store(scale, std::memory_order_relaxed);
#if defined(GRACEUI_TEST_EXPORTS)
  std::vector<std::pair<std::string, grace::view::PageView::Bounds>> bounds = active_view(m).all_bounds();
  std::string shown = m.list.text;
  std::map<std::string, bool, std::less<>> pages_present;
  for (const auto& space : m.spaces) {
    for (const std::string& id : space->view.page_ids()) {
      pages_present[space->id + "\n" + id] = space->view.present(id);
    }
  }
#endif
  // The IME's composition window at the edited field's caret, in the back buffer's pixels (§5.6, D57); none otherwise.
  // While a window has the focus the caret is its mod's to give (set_caret, D378).
  if (!m.open || desk::window_focused()) {
    // kept as it is; away, none (G49)
  } else if (const grace::view::Rect caret = active_view(m).caret(); caret.w > 0) {
    input::set_caret(static_cast<std::int32_t>(caret.x + place.x), static_cast<std::int32_t>(caret.y + place.y),
                     static_cast<std::int32_t>(caret.h));
  } else {
    input::set_caret(0, 0, 0);
  }
  g_view_lock.lock();
  m.page.assign(active_view(m).page());
  m.focused = active_view(m).focused();
  m.focus_drawn = m.focus_shown;
  m.pad_drawn = m.pad_mode;
  m.hints_drawn = m.hints_shown;
  m.footer.assign(active_view(m).footer());
#if defined(GRACEUI_TEST_EXPORTS)
  m.bounds.swap(bounds);
  m.shown.swap(shown);
  m.pages_present.swap(pages_present);
#endif
  g_view_lock.unlock();
}

void drain() noexcept {
  MenuInput in;
  while (g_keys.pop(in)) {
  }
  while (g_pad.pop(in)) {
  }
  MenuPointer pointer;
  while (g_pointer.pop(pointer)) {
  }
}

// The menu's part of the close routine (§5.1), whatever closed it: changes stay and the page is kept; a confirmation
// is cancelled and a field's edit ends (its text kept, G38 (2)); Pair a device's code is void (G9, D113).
// The seen command (D310): a map the open page showed and shows no longer (another page or space, or the menu closing,
// `closing`) is told to its space with {map, shown_ms}, if its page data names one; the space clears its new things as
// it judges. Its answer is no one's.
void seen_maps(State& m, std::int64_t now, bool closing) {
  std::set<std::string> showing;
  if (!closing && on_screen(m) && !m.spaces.empty() && !m.spaces[m.active]->own) {
    const SpaceView& space = *m.spaces[m.active];
    for (const grace::view::PageView::MapWant& want : space.view.map_wants()) {
      showing.insert(space.id + '\x01' + want.map);
    }
  }
  for (auto it = m.maps_shown.begin(); it != m.maps_shown.end();) {
    if (showing.count(it->first) != 0) {
      ++it;
      continue;
    }
    const std::size_t cut = it->first.find('\x01');
    const std::string space_id = it->first.substr(0, cut);
    const std::string map_id = it->first.substr(cut + 1);
    for (const auto& view : m.spaces) {
      if (view->id != space_id || view->own || !view->view.space_pages().maps) {
        continue;
      }
      for (const grace::protocol::MapInfo& info : *view->view.space_pages().maps) {
        if (info.id == map_id && info.seen_command) {
          grace::protocol::Cmd cmd;
          cmd.space = space_id;
          cmd.id = m.next_command++;
          cmd.name = *info.seen_command;
          cmd.args = grace::protocol::Json::object(
              {{"map", map_id}, {"shown_ms", std::max<std::int64_t>(0, now - it->second)}});
          std::uint64_t ticket = 0;
          spaces::registry().game_command(space_id, std::move(cmd), ticket);
        }
      }
    }
    it = m.maps_shown.erase(it);
  }
  for (const std::string& key : showing) {
    m.maps_shown.emplace(key, now);
  }
}

void close_view(State& m) {
  seen_maps(m, input::now_ms(), true);  // the maps it showed are seen (D310)
  end_pairing(m);
  active_view(m).cancel_confirmation();
}

// The menu goes from the screen: closed, or its return from an Alt+Tab refused or cut short (G40, G49).
void stop_showing(State& m) {
  end_placed(m);  // what was being moved on the screen stays where it is (D506, invariant 7)
  for (const auto& space : m.spaces) {
    space->view.hide_address();  // the browser view's address blurs as the menu closes, not at an Alt+Tab (D492)
  }
  watch(m, false);            // a mod builds nothing the menu no longer shows
  m.pictures.wanted = false;  // its next showing of a graph is an opening (G47, D371)
  close_view(m);
  serve_finds(m);  // the search closed with it: no space's things are watched (D508)
}

// Rows read a page at a time (D254): what the open page asks of its space, sent as the view's own commands are, each
// answer going back by where it was asked from. True if anything was asked.
bool send_page_requests(State& m) {
  SpaceView& space = *m.spaces[m.active];
  if (space.own || !on_screen(m)) {
    return false;
  }
  bool any = false;
  for (grace::view::PageView::PageRequest& request : space.view.take_page_requests()) {
    any = true;
    grace::protocol::Cmd sent = std::move(request.command);
    sent.space = space.id;
    sent.id = m.next_command++;
    std::uint64_t ticket = 0;
    if (spaces::registry().game_command(space.id, std::move(sent), ticket)) {
      m.commands[ticket] = {space.id, request.where};
    } else {
      g_refusals.fetch_add(1, std::memory_order_relaxed);
      grace::protocol::Result busy;
      busy.error = grace::protocol::ErrorCode::busy;
      busy.detail = "Not now: the space has too many commands waiting.";
      space.view.page_answer(request.where, busy);
    }
  }
  return any;
}

// A graph's pictures (G47, D371): the batch handed over once the slot is free, told to the view once drawable; the open
// page's graph's composed at its opening (the page shown again, its scope another, the menu opened again) when its
// pictures or their stamps are not the batch's. Answers whether the view changed.
bool serve_pictures(State& m) {
  namespace pic = grace::pictures;
  PictureWork& w = m.pictures;
  bool changed = false;
  const auto view_of = [&](std::string_view id) -> grace::view::PageView* {
    for (const auto& v : m.spaces) {
      if (v->id == id) {
        return &v->view;
      }
    }
    return nullptr;
  };
  const auto untell = [&] {
    if (w.told) {
      if (grace::view::PageView* view = view_of(w.space); view != nullptr) {
        view->set_graph_pictures(w.graph, {});
        changed = true;
      }
      w.told = false;
      g_picture_cells.store(0, std::memory_order_relaxed);
    }
  };
  if (!w.space.empty() && view_of(w.space) == nullptr) {
    w.told = false;  // its space has gone, and its view with it
    g_picture_cells.store(0, std::memory_order_relaxed);
    w.space.clear();
    w.graph.clear();
    w.keys.clear();
    w.wanted = false;
  }
  const std::uint32_t drawable = draw::map_drawable(draw::kPictureSlot);
  if (w.offered && drawable == w.serial) {
    w.offered = false;
    w.drawn = true;
  } else if (w.drawn && !w.offered && drawable != w.serial) {
    w.drawn = false;  // it went with the device: composed again at its next opening
    untell();
  }
  if (!w.pixels.empty() &&
      draw::offer_map(draw::kPictureSlot, w.pixels, pic::kBatchWidth, pic::kBatchHeight, w.serial)) {
    w.offered = true;
  }
  SpaceView* space = on_screen(m) && !m.spaces.empty() ? m.spaces[m.active].get() : nullptr;
  std::vector<grace::view::PageView::GraphPictureWant> wants;
  if (space != nullptr && !space->own) {
    wants = space->view.graph_picture_wants();
  }
  if (wants.empty() || capture::off(space->id)) {
    if (!wants.empty() && w.space == space->id) {
      untell();  // the player turned the mod's pictures off: its nodes keep their bodies (§3.6)
    }
    w.wanted = false;  // nothing of it on the open page: its next showing is an opening
    return changed;
  }
  const grace::view::PageView::GraphPictureWant& want = wants.front();  // one batch, the page's first graph's
  const bool same = w.space == space->id && w.graph == want.graph && w.topic == want.topic;
  if (!w.wanted || !same) {
    // An opening: composed again only if the pictures named, or one of their stamps, are not the batch's (G47).
    std::vector<std::uint64_t> stamps = capture::stamps(space->id, want.keys);
    const bool kept = same && w.keys == want.keys && w.stamps == stamps && (w.drawn || w.offered || !w.pixels.empty());
    if (!kept) {
      untell();
      w.space = space->id;
      w.graph = want.graph;
      w.topic = want.topic;
      w.keys = want.keys;
      w.stamps = std::move(stamps);
      w.present.assign(w.keys.size(), false);
      w.drawn = false;
      w.pixels.clear();
      std::vector<std::uint8_t> batch = pic::empty_batch();
      bool any = false;
      for (std::size_t i = 0; i < w.keys.size() && i < pic::kBatchCells; ++i) {
        pic::Image thumb;
        if (w.stamps[i] != 0 && capture::read_thumb(w.space, w.keys[i], thumb) && pic::put_cell(batch, i, thumb)) {
          w.present[i] = true;
          any = true;
        }
      }
      if (any) {
        if (++m.picture_serial == 0) {
          ++m.picture_serial;  // 0 is no batch drawn
        }
        w.serial = m.picture_serial;
        w.pixels = std::move(batch);
        w.offered = false;
        if (draw::offer_map(draw::kPictureSlot, w.pixels, pic::kBatchWidth, pic::kBatchHeight, w.serial)) {
          w.offered = true;
        }
      }
    }
  }
  w.wanted = true;
  if (w.drawn && !w.told) {
    grace::view::PageView::GraphPictures pictures;
    pictures.texture = draw::kMapTextureBase + draw::kPictureSlot;
    for (std::size_t i = 0; i < w.keys.size(); ++i) {
      if (i < w.present.size() && w.present[i]) {
        const pic::CellUv uv = pic::cell_uv(i);
        pictures.cells[w.keys[i]] = grace::view::Rect{uv.u, uv.v, uv.w, uv.h};
      }
    }
    g_picture_cells.store(static_cast<std::uint32_t>(pictures.cells.size()), std::memory_order_relaxed);
    space->view.set_graph_pictures(w.graph, std::move(pictures));
    w.told = true;
    changed = true;
  }
  return changed;
}

// The in-game map's textures (D301, D302): the space's answers put in, the drawn ones told to the view, and the open
// page's maps composed when the texture drawn is not of the revision published. Answers whether the view changed.
bool serve_maps(State& m, std::int64_t now) {
  using grace::view::MapTileWant;
  using Picture = grace::view::PageView::MapPicture;
  draw::reclaim_maps();
  bool changed = false;
  for (const auto& tile : spaces::registry().take_game_tiles()) {
    for (const auto& w : m.maps) {
      const auto it = w->asked.find(tile.ticket);
      if (it == w->asked.end()) {
        continue;
      }
      const MapTileWant want = w->image.wants()[it->second];
      w->asked.erase(it);
      if (tile.status == grace::serve::TileStatus::stale) {
        w->composing = false;  // the revision moved on: composed afresh once its topic says so (D302)
        w->stale = true;
        w->stale_rev = w->image.rev();
        w->asked.clear();
      } else if (w->composing) {
        w->image.put(want, tile.status == grace::serve::TileStatus::bytes ? std::span<const std::uint8_t>(tile.bytes)
                                                                          : std::span<const std::uint8_t>());
      }
      break;
    }
  }
  // A space gone takes its maps with it.
  std::erase_if(m.maps, [&](const std::unique_ptr<MapWork>& w) {
    return std::none_of(m.spaces.begin(), m.spaces.end(), [&](const auto& v) { return v->id == w->space; });
  });
  for (const auto& w : m.maps) {
    const std::uint32_t drawable = draw::map_drawable(w->slot);
    if (w->offered && drawable == w->serial) {
      w->offered = false;
      w->drawn = true;
      w->rev_drawn = w->rev_offered;
      w->drawn_width = w->width;
      w->drawn_height = w->height;
      w->relief_drawn = w->relief_offered;
    } else if (w->drawn && !w->offered && drawable != w->serial) {
      w->drawn = false;  // it went with the device: composed again at its next showing
    }
    if (!w->pixels.empty() && draw::offer_map(w->slot, w->pixels, w->width, w->height, w->serial)) {
      w->offered = true;
    }
  }
  if (!on_screen(m) || m.spaces.empty()) {
    return changed;
  }
  SpaceView& space = *m.spaces[m.active];
  if (space.own) {
    return changed;
  }
  bool busy = std::any_of(m.maps.begin(), m.maps.end(), [](const auto& w) { return w->composing; });
  for (const grace::view::PageView::MapWant& want : space.view.map_wants()) {
    MapWork* work = nullptr;
    for (const auto& w : m.maps) {
      if (w->space == space.id && w->map == want.map) {
        work = w.get();
      }
    }
    if (work == nullptr) {
      // A slot of its own: a free one, or the least recently shown map's that is not being composed or copied.
      std::uint32_t slot = draw::kMapTextures;
      for (std::uint32_t s = 0; s < draw::kMapTextures && slot == draw::kMapTextures; ++s) {
        if (std::none_of(m.maps.begin(), m.maps.end(), [&](const auto& w) { return w->slot == s; })) {
          slot = s;
        }
      }
      if (slot == draw::kMapTextures) {
        auto oldest = m.maps.end();
        for (auto it = m.maps.begin(); it != m.maps.end(); ++it) {
          if (!(*it)->composing && !(*it)->offered && (*it)->pixels.empty() && (*it)->shown_ms < now &&
              (oldest == m.maps.end() || (*it)->shown_ms < (*oldest)->shown_ms)) {
            oldest = it;
          }
        }
        if (oldest != m.maps.end()) {
          slot = (*oldest)->slot;
          m.maps.erase(oldest);
        }
      }
      if (slot == draw::kMapTextures) {
        // Over the budget (D301).
        space.view.set_map_texture(want.map, {Picture::unavailable, 0, 0, 0, want.rev, nullptr});
        changed = true;
        continue;
      }
      auto made = std::make_unique<MapWork>();
      made->space = space.id;
      made->map = want.map;
      made->slot = slot;
      work = made.get();
      m.maps.push_back(std::move(made));
    }
    work->shown_ms = now;
    const bool current = work->drawn && work->rev_drawn == want.rev;
    const bool failed = work->failed && work->failed_rev == want.rev;
    if (!current && !failed && !(work->offered && work->rev_offered == want.rev) && work->pixels.empty() &&
        !(work->composing && work->image.rev() == want.rev) && !(work->stale && work->stale_rev == want.rev) &&
        (!busy || work->composing)) {
      const grace::protocol::MapInfo* info = nullptr;
      if (space.view.space_pages().maps) {
        for (const grace::protocol::MapInfo& candidate : *space.view.space_pages().maps) {
          if (candidate.id == want.map) {
            info = &candidate;
          }
        }
      }
      if (info == nullptr || !work->image.plan(*info, want.rev)) {
        work->failed = true;
        work->failed_rev = want.rev;
        work->composing = false;
      } else {
        work->composing = true;
        work->next_want = 0;
        work->asked.clear();
        busy = true;  // one map composed at a time: another on the page waits its turn (the map review)
      }
    }
    // Drawn: the texture of the revision published, or the one before it while the new one is composed (the space
    // showed all of it; the new revision only adds); else drawing, or the browser's if its plan failed.
    grace::view::PageView::MapTexture shown{Picture::drawing, 0, 0, 0, want.rev, nullptr};
    if (work->drawn && work->rev_drawn <= want.rev && !(work->failed && work->failed_rev == want.rev)) {
      shown = {Picture::ready, draw::kMapTextureBase + work->slot, work->drawn_width, work->drawn_height,
               work->rev_drawn, work->relief_drawn};
    } else if (work->failed && work->failed_rev == want.rev) {
      shown = {Picture::unavailable, 0, 0, 0, want.rev, nullptr};
    }
    if (shown.picture != work->told || shown.texture != work->told_texture || shown.rev != work->told_rev ||
        shown.relief != work->told_relief) {
      space.view.set_map_texture(want.map, shown);
      work->told = shown.picture;
      work->told_texture = shown.texture;
      work->told_rev = shown.rev;
      work->told_relief = shown.relief;
      changed = true;
    }
  }
  // The one being composed: its tiles asked, eight at a time, and once all have come, composed and offered.
  for (const auto& w : m.maps) {
    if (!w->composing) {
      continue;
    }
    const std::vector<MapTileWant>& wants = w->image.wants();
    while (w->asked.size() < grace::serve::kMaxTileRequests && w->next_want < wants.size()) {
      const MapTileWant& t = wants[w->next_want];
      grace::serve::TileKey key;
      key.map = w->map;
      key.kind = t.height ? grace::serve::TileKind::height : grace::serve::TileKind::image;
      key.rev = w->image.rev();
      key.level = t.level;
      key.x = t.x;
      key.y = t.y;
      std::uint64_t ticket = 0;
      const grace::spaces::Registry::TileAsked asked = spaces::registry().game_tile(w->space, key, ticket);
      if (asked == grace::spaces::Registry::TileAsked::busy) {
        break;  // 8 of the space's wait, an earlier revision's among them: asked again once one has come
      }
      if (asked == grace::spaces::Registry::TileAsked::asked) {
        w->asked[ticket] = w->next_want;
      } else {
        w->image.put(t, {});  // not to be asked (outside what the map declared): none
      }
      ++w->next_want;
    }
    if (w->image.complete()) {
      const grace::tokens::Palette& palette = m.clear ? grace::tokens::kClear.colour : grace::tokens::kGrace.colour;
      const std::uint32_t rev = w->image.rev();
      w->width = w->image.width();
      w->height = w->image.height();
      w->image.compose(grace::view::map_colours(palette), w->pixels);
      w->relief_offered = w->image.relief();
      w->composing = false;
      w->serial = ++m.map_serial;
      w->rev_offered = rev;
      log_line("the map %s composed at %ux%u for revision %u (G26)", w->map.c_str(), w->width, w->height, rev);
      if (draw::offer_map(w->slot, w->pixels, w->width, w->height, w->serial)) {
        w->offered = true;
      }
    }
  }
  return changed;
}

// The page keys armed whose page is among their space's for the game's view now, and the rest not (D306), from the
// spaces' registry, which has every mod's page data from its registration on, the menu opened yet or not. Only when a
// page key or a space came or went. A page absent from the view itself (a later increment, a setting's page off) is
// found at the press, which opens the menu on the space as it is.
void arm_page_keys(State& m) {
  const std::uint64_t keys = input::page_keys_revision();
  const std::uint64_t spaces_now = spaces::registry().spaces_revision();
  if (keys == m.page_keys_seen && spaces_now == m.page_spaces_seen) {
    return;
  }
  m.page_keys_seen = keys;
  m.page_spaces_seen = spaces_now;
  const std::vector<input::PageKey> page_keys = input::page_keys();
  if (page_keys.empty()) {
    return;
  }
  const std::vector<grace::spaces::Registry::GameSpace> spaces_for_game = spaces::registry().game_spaces();
  for (const input::PageKey& key : page_keys) {
    bool there = false;
    for (const grace::spaces::Registry::GameSpace& space : spaces_for_game) {
      if (space.id != key.space || !space.pages) {
        continue;
      }
      for (const grace::protocol::Page& page : space.pages->pages) {
        there = there || (page.id == key.page && !page.browser_only.value_or(false));
      }
    }
    input::hotkeys().set_armed(key.id, there);
  }
}

// The page key whose page the menu shows now, or 0 (D306): its next press closes the menu and reaches the game.
std::uint32_t shown_page_key(State& m) {
  if (!m.open || m.spaces.empty() || m.spaces[m.active]->own) {
    return 0;
  }
  const SpaceView& space = *m.spaces[m.active];
  const std::string_view page = space.view.page();
  for (const input::PageKey& key : input::page_keys()) {
    if (key.space == space.id && key.page == page) {
      return key.id;
    }
  }
  return 0;
}

// A page key's press (D306): the menu on its page, focus on the page's first map once it is there (as a flow lands,
// D278), the ring shown, as a key was pressed. A page the view cannot open leaves the menu on the space as it is.
// The menu on a mod's page, at a page key's press or its mod's open_page: false if the page is not there now, the menu
// then showing the space as it is.
bool open_on(State& m, std::string_view space_id, std::string_view page) {
  activate(m, std::string(space_id), std::string(page), From::open);
  SpaceView& space = *m.spaces[m.active];
  if (space.id != space_id || space.view.page() != page) {
    return false;
  }
  space.view.focus_map_on_open();
  m.moved = true;  // the player chose this page: no flow lands on them now (D278)
  return true;
}

bool open_page_key(State& m, std::uint32_t id) {
  for (const input::PageKey& key : input::page_keys()) {
    if (key.id != id) {
      continue;
    }
    if (!open_on(m, key.space, key.page)) {
      log_line("a page key's page is not there now: the menu shows the space as it is");
      return true;
    }
    m.focus_shown = true;  // a key's press: its ring shown (G42)
    log_line("the menu opened on a page by its page key (D306)");
    return true;
  }
  return false;
}

// open_page's page (D375), for the menu holder it was asked for: a click's, so no ring until a key is used (G42).
bool open_target(State& m, const grace::input::Holder& holder) {
  if (!g_target_waiting.exchange(false, std::memory_order_acq_rel)) {
    return false;
  }
  PageTarget target;
  g_target_lock.lock();
  if (g_target != nullptr) {
    target = std::move(*g_target);
    *g_target = PageTarget{};
  }
  g_target_lock.unlock();
  if (target.generation == 0 || target.generation != holder.generation || !ours(holder)) {
    return false;  // asked for a menu that no longer holds input
  }
  if (!open_on(m, target.space, target.page)) {
    log_line("an open_page's page is not there now: the menu shows the space as it is");
  } else {
    log_line("the menu opened on a page at its mod's open_page (D375)");
  }
  return true;
}

// The desktop's wake (G46): it follows the holder, the display and the menu's look, places its windows and mails their
// events. True if the menu's place changed.
bool serve_desktop(const State& m, const grace::input::Holder& holder) {
  desk::Wake wake;
  wake.open = ours(holder);
  wake.generation = holder.generation;
  wake.away = !wake.open && input::menu_away();
  wake.closed = input::capture().last_close().why;
  // While something is moved on the screen the menu has the whole display, and no frame of its own is drawn (D506).
  wake.layout = m.loaded && m.spaces[m.active]->view.placing() ? grace::desktop::Layout::full : m.layout;
  wake.fonts = atlas::menu_fonts(m.plain);
  wake.palette = m.clear ? &grace::tokens::kClear.colour : &grace::tokens::kGrace.colour;
  return desk::serve(wake);
}

void serve_menu() {
  if (g_lists.load(std::memory_order_acquire) == nullptr) {
    g_lists.store(new grace::abi::DrawListBuffers(), std::memory_order_release);
  }
  if (g_state == nullptr) {
    g_state = new State();
  }
  State& m = *g_state;
  follow_settings(m);  // open or not: the test build's and the present thread's reads follow a browser's change (D273)
  const grace::input::Holder holder = input::capture().holder();
  if (m.loaded) {
    sync_spaces(m);  // a mod's space came or went, open or not
  }
  arm_page_keys(m);  // a page key's page came or went, open or not (D306)
  const bool desk_moved = serve_desktop(m, holder);  // the desktop's windows, open or not (G46)
  bool let_go = false;  // away from this wake on: drawn once more without its hover and its field's caret
  if (!ours(holder)) {
    g_page_key.store(0, std::memory_order_release);   // a page key's opening that did not last is not kept for the next
    input::messages().set_shown_page_key(0);         // and no page key closes a menu that is not open
    const bool away = input::menu_away();  // G40: let go at an Alt+Tab, kept for the focus's return
    if (m.open) {
      m.open = false;
      m.away = away;
      let_go = away;
      g_editing.store(false, std::memory_order_release);  // no key reaches a field while nothing holds input
      g_timer.store(false, std::memory_order_release);    // and nothing is applied on time while it is closed
      g_due.store(0, std::memory_order_release);
      input::set_caret(0, 0, 0);
      keyboard_let_go(m);  // Steam's floating keyboard closes with the menu (D275)
      active_view(m).pointer(grace::view::Pointer{grace::view::Pointer::Kind::leave, 0, 0, 0});  // no hover, no drag
      if (!away) {
        stop_showing(m);
      }
    } else if (m.away && !away) {
      m.away = false;  // the return was refused, or danger or loading came while away: the close it was spared
      stop_showing(m);
    }
    drain();
    if (!m.away) {
      return;
    }
    // Away, it stays on the screen as it is (G49): its settings, topics and size are followed below, and nothing is taken.
  }
  if (!m.loaded) {
    load(m);
    take_effects(m);
    sync_spaces(m);
  }
  bool dirty = desk_moved || let_go;
  // The time, for Live updates' Every 5 s (D252): given before this wake's topics, which a view may then hold.
  const std::int64_t now = input::now_ms();
  for (const auto& space : m.spaces) {
    if (space->view.tick(now) && space.get() == m.spaces[m.active].get()) {
      dirty = true;
    }
  }
  if (m.revision != own_space().revision()) {
    take_effects(m);  // a browser changed a setting: the menu shows it, and its scale and theme follow (D169)
    dirty = true;
  }
  if (take_topics(m)) {
    dirty = true;  // a mod came or went, or a switch turned (D181)
  }
  if (ours(holder) && (!m.open || m.generation != holder.generation)) {
    m.open = true;
    m.generation = holder.generation;
    if (!m.ever_opened && m.spaces.size() > 1) {
      activate(m, m.spaces[0]->id, std::string(), From::open);  // the first open: the first mod's space, its first page
    }
    m.ever_opened = true;
    if (!m.away) {
      active_view(m).cancel_confirmation();
      m.focus_shown = false;  // a fresh open: no ring until a key or the pad is used (G42)
      m.moved = false;        // and a flow that asks may still land on it (D278)
      m.opened_ms = now;
      active_view(m).forget_feeds();  // and the rows its live feeds hold are not new (D325)
      m.pad_keyboard = steam::keyboard_possible();  // whether a pad can type a slider's value (D326)
    }
    m.away = false;  // back from an Alt+Tab: the page, row, confirmation, field and sheet as they were (G40)
    watch(m, true);
    dirty = true;
  }
  if (const std::uint32_t key = g_page_key.exchange(0, std::memory_order_acq_rel); key != 0 && open_page_key(m, key)) {
    dirty = true;  // a page key's press: its page (D306)
  }
  if (m.open && open_target(m, holder)) {
    dirty = true;  // a mod's open_page: its page (D375)
  }
  if (take_from_spaces(m)) {
    dirty = true;
  }
  if (refresh_pairing(m)) {
    dirty = true;  // the code's time, or a device paired (G9)
  }
  MenuInput in;
  for (int i = 0; i < 64 && g_keys.pop(in); ++i) {
    take(m, in, dirty);
  }
  for (int i = 0; i < 64 && g_pad.pop(in); ++i) {
    take(m, in, dirty);
  }
  MenuPointer pointer;
  for (int i = 0; i < 64 && g_pointer.pop(pointer); ++i) {
    take_pointer(m, pointer, dirty);
  }
  if (send_placed(m)) {  // what is moved on the screen, at its own pace (D506)
    dirty = true;
  }
  if (serve_desktop(m, holder)) {  // what the input changed of the desktop: drawn, placed and told now
    dirty = true;
  }
  if (!m.landed && !m.moved && now - m.opened_ms <= kLandWithinMs) {
    // A flow whose state says start (D278): this opening lands on it, once a session, before the page's topics are
    // watched below, so that the step's own come in this wake. GraceUI never opens the menu for it (invariant 17); the
    // space invites the player with a notice of its own. Only the space the menu shows: its flows are the ones watched.
    if (const std::string flow = active_view(m).flow_to_land(); !flow.empty()) {
      m.landed = true;
      if (active_view(m).page() != flow && active_view(m).open(flow)) {
        log_line("the menu opened on a flow its space asks to show, once this session");
        dirty = true;
      }
    }
  }
  input::messages().set_shown_page_key(shown_page_key(m));  // its page shown: the page key's next press closes (D306)
  // The page or the space changed: what its components need (D184). What is here already may want more in the same wake,
  // as a scope's list, its row's member and the tab that is there with it do one after the other (D431, D432).
  for (int i = 0; i < 5 && watch_topics(m); ++i) {
    take_from_spaces(m);
    dirty = true;
  }
  if (serve_finds(m)) {  // the spaces' own things, while the search is open (D508)
    dirty = true;
  }
  if (send_page_requests(m)) {  // rows read a page at a time: "Loading…" until they come (D254)
    dirty = true;
  }
  if (serve_maps(m, now)) {  // the in-game map: its texture composed, then drawn (D301)
    dirty = true;
  }
  if (serve_pictures(m)) {  // a graph's pictures: their batch composed at the page's opening, then drawn (D371)
    dirty = true;
  }
  seen_maps(m, now, false);  // a map no longer shown is told to its space (D310)
  const std::uint32_t width = g_width.load(std::memory_order_relaxed);
  const std::uint32_t height = g_height.load(std::memory_order_relaxed);
  if (width != m.width || height != m.height) {
    m.width = width;
    m.height = height;
    dirty = true;
  }
  if (const bool hdr = draw::hdr_now(); hdr != m.hdr) {  // drawn in HDR now, or no longer: the backdrop (D26, D321)
    m.hdr = hdr;
    dirty = true;
  }
  // A mod's answer may have closed the capture, or the menu closed with it open (D209).
  g_awaiting_key.store(m.open && active_view(m).awaiting_key(), std::memory_order_release);
  g_editing.store(m.open && active_view(m).editing(), std::memory_order_release);
  g_placing.store(m.open && active_view(m).placing(), std::memory_order_relaxed);
  if (dirty) {
    publish(m);
  }
  // Every 5 s holding bodies: GraceUI's thread wakes once a second to apply them on time (D252). Read after the
  // layout, which is when a live feed's new rows are first drawn, their tints' end with them (D325).
  g_timer.store((active_view(m).holding() &&
                 active_view(m).live_mode() == grace::view::PageView::LiveMode::every_5s) ||
                    active_view(m).timed(),  // a report's "Copied", ended on time (D263)
                std::memory_order_release);
  g_due.store(active_view(m).next_due(), std::memory_order_release);  // a confirmation's wait (D274)
}

void push_pad(Key key, std::uint32_t generation, bool& any, bool repeat = false) noexcept {
  MenuInput in;
  in.key = key;
  in.generation = generation;
  in.pad = true;
  in.repeat = repeat;
  any = g_pad.push(in) || any;
}

void push_window(MenuInput in, std::uint32_t generation, bool& any) noexcept {
  in.generation = generation;
  in.pad = true;
  any = g_pad.push(in) || any;
}

// The present thread: the holder's pad, its new presses as the menu's inputs (§5.4); and the desktop's (G46, §4.1):
// View held with RB or LB cycles the menu and the windows, View held with the left stick moves the focused window (or
// the windowed area), View alone hides the hints when it is let go; a focused window's mod gets the pad's buttons.
void pad_inputs(std::uint32_t generation) noexcept {
  grace::input::HolderPad view;
  if (!input::pads().holder_view(generation, view)) {
    return;
  }
  const grace::input::Pad& pad = view.pad;
  // The pad's pointer (G46, §4.2): the left stick, A, X and the right stick are the pointer's (input.cpp); the d-pad
  // still moves the focus.
  const bool pointer = g_virtual_mouse.load(std::memory_order_relaxed);
  // The four directions: the d-pad's, and the left stick's past half its travel, as the d-pad (§5.4).
  const auto directions = static_cast<std::uint8_t>(
      (pad.buttons & 0x000F) |
      (pointer ? 0 : (pad.left_y > kStickPress ? 1 : 0) | (pad.left_y < -kStickPress ? 2 : 0) |
                         (pad.left_x < -kStickPress ? 4 : 0) | (pad.left_x > kStickPress ? 8 : 0)));
  PadSeen now{generation, pad.buttons, pad.left_trigger > grace::input::kTriggerThreshold,
              pad.right_trigger > grace::input::kTriggerThreshold, directions};
  // The right stick scrolls the page (§5.4, D242): a step when it is pushed, then, held, one every 90 ms after 250 (45 ms
  // past nine tenths of its travel), as a key repeats.
  now.scroll = static_cast<std::int8_t>(pointer               ? 0
                                        : pad.right_y > kStickPress  ? 1
                                        : pad.right_y < -kStickPress ? -1
                                                                     : 0);
  const PadSeen before = g_pad_seen;
  const bool first = before.generation != generation;
  const std::int64_t at = input::now_ms();
  bool scroll = false;
  if (!first && now.scroll != 0) {
    const bool fast = pad.right_y > kStickFull || pad.right_y < -kStickFull;
    if (now.scroll != before.scroll) {
      scroll = true;
      now.scroll_next = at + 250;
    } else if (at >= before.scroll_next) {
      scroll = true;
      now.scroll_next = at + (fast ? 45 : 90);
    } else {
      now.scroll_next = before.scroll_next;
    }
  }
  // A held direction (D270): a step when it is pressed, then, held, its repeats, as a held arrow key's: the first after
  // 400 ms, then one every 80 ms (40 with the left stick past nine tenths of its travel). Only the last one pressed
  // repeats, and only while it is held; the menu's view lets a repeat only move along or step a number.
  const auto pressed_directions = static_cast<std::uint8_t>(now.directions & ~before.directions);
  std::uint8_t repeat = 0;
  if (!first && pressed_directions != 0) {
    for (std::uint8_t bit = 8; bit != 0; bit = static_cast<std::uint8_t>(bit >> 1)) {
      if ((pressed_directions & bit) != 0) {
        now.repeat = bit;  // of several pressed at once, the first in up, down, left, right's order
      }
    }
    now.repeat_next = at + kRepeatDelayMs;
  } else if (!first && before.repeat != 0 && (now.directions & before.repeat) != 0) {
    now.repeat = before.repeat;
    now.repeat_next = before.repeat_next;
    if (at >= before.repeat_next) {
      const bool fast = (before.repeat == 1 && pad.left_y > kStickFull) ||
                        (before.repeat == 2 && pad.left_y < -kStickFull) ||
                        (before.repeat == 4 && pad.left_x < -kStickFull) ||
                        (before.repeat == 8 && pad.left_x > kStickFull);
      repeat = before.repeat;
      now.repeat_next = at + (g_placing.load(std::memory_order_relaxed) ? kRepeatPlacingMs
                              : fast                                    ? kRepeatFastMs
                                                                        : kRepeatEveryMs);
    }
  }
  // The desktop's View chords (G46, §4.1): RB or LB pressed while View is held cycles; the left stick past its dead
  // zone while View is held moves. View let go with neither hides or shows the hints (D242), as its press did before.
  const bool view_held = (now.buttons & kPadView) != 0;
  const bool view_was = (before.buttons & kPadView) != 0;
  now.view_chorded = view_held && view_was && before.view_chorded;
  now.at_ms = at;
  int cycle_step = 0;
  float nudge_x = 0.0f;
  float nudge_y = 0.0f;
  if (view_held && !first) {
    const auto chord_pressed = static_cast<std::uint16_t>(now.buttons & ~before.buttons);
    cycle_step = (chord_pressed & kPadRb) != 0 ? 1 : (chord_pressed & kPadLb) != 0 ? -1 : 0;
    nudge_x = std::clamp(static_cast<float>(pad.left_x) / 32767.0f, -1.0f, 1.0f);
    nudge_y = std::clamp(-static_cast<float>(pad.left_y) / 32767.0f, -1.0f, 1.0f);  // the display's y runs down
    if (std::fabs(nudge_x) <= 0.25f && std::fabs(nudge_y) <= 0.25f) {
      nudge_x = nudge_y = 0.0f;
    }
    if (cycle_step != 0 || nudge_x != 0.0f || nudge_y != 0.0f) {
      now.view_chorded = true;
    }
  }
  now.nudging = nudge_x != 0.0f || nudge_y != 0.0f;
  g_pad_seen = now;
  if (first) {
    return;  // the first look for this holder: what is held now does nothing until it is released
  }
  const std::uint16_t pressed = static_cast<std::uint16_t>(now.buttons & ~before.buttons);
  struct Map {
    std::uint16_t mask;
    Key key;
  };
  static constexpr Key kDirections[] = {Key::up, Key::down, Key::left, Key::right};
  static constexpr Map kButtons[] = {
      {0x1000, Key::activate},     {0x2000, Key::back},    {0x0100, Key::previous_tab},
      {0x0200, Key::next_tab},     {0x4000, Key::reset},   {0x8000, Key::search},   // Y (D242)
      {0x0010, Key::quick},         // Start: the space's Quick switches (D252); like B, it never reaches the game
      {0x0080, Key::find},          // the right stick's press: a moving map's items (D312)
  };
  bool any = false;
  // A window has the focus: the pad's buttons are its mod's (§4.1), each change as it comes; A and X are the pad
  // pointer's buttons while it is on. A release goes to the window that saw the press, so it is told of whatever has
  // the focus or is chorded by now (D378).
  const std::uint16_t mine = pointer ? static_cast<std::uint16_t>(~0x5000u) : static_cast<std::uint16_t>(0xFFFFu);
  const bool to_window = desk::window_focused() && !view_held && !view_was;
  const auto let_go = static_cast<std::uint16_t>(before.buttons & ~now.buttons & mine);
  if (!to_window && let_go != 0 && desk::open_count() != 0) {
    MenuInput in;
    in.window = MenuInput::Window::pad;
    in.before = let_go;
    in.user = view.index;
    push_window(in, generation, any);
  }
  if (view_held || view_was) {
    if (cycle_step != 0) {
      MenuInput in;
      in.window = MenuInput::Window::cycle;
      in.step = static_cast<std::int8_t>(cycle_step);
      push_window(in, generation, any);
    }
    if (now.nudging || before.nudging) {
      MenuInput in;
      in.window = MenuInput::Window::nudge;
      in.stick_x = nudge_x;
      in.stick_y = nudge_y;
      in.ms = static_cast<float>(std::clamp<std::int64_t>(at - before.at_ms, 0, 100));
      push_window(in, generation, any);
    }
    if (!view_held && !before.view_chorded) {
      push_pad(Key::toggle_hints, generation, any);  // View alone: the key hints off and on (D242)
    }
    if (any) {
      hooks::wake();
    }
    return;  // while View is held, the pad is the desktop's chords' alone
  }
  if (to_window) {
    if ((now.buttons & mine) != (before.buttons & mine)) {
      MenuInput in;
      in.window = MenuInput::Window::pad;
      in.buttons = static_cast<std::uint16_t>(now.buttons & mine);
      in.before = static_cast<std::uint16_t>(before.buttons & mine);
      in.user = view.index;
      push_window(in, generation, any);
    }
    if (any) {
      hooks::wake();
    }
    return;
  }
  for (std::size_t i = 0; i < 4; ++i) {
    if ((pressed_directions & (1u << i)) != 0) {
      push_pad(kDirections[i], generation, any);
    }
  }
  for (const Map& map : kButtons) {
    if ((pressed & map.mask) != 0 && !(pointer && (map.mask & 0x5000) != 0)) {  // A and X: the pointer's, if on
      push_pad(map.key, generation, any);
    }
  }
  if (now.left_trigger && !before.left_trigger) {
    push_pad(Key::previous_page, generation, any);
  }
  if (now.right_trigger && !before.right_trigger) {
    push_pad(Key::next_page, generation, any);
  }
  if (repeat != 0) {
    push_pad(kDirections[repeat == 1 ? 0 : repeat == 2 ? 1 : repeat == 4 ? 2 : 3], generation, any, true);
  }
  if (scroll) {
    push_pad(now.scroll > 0 ? Key::scroll_up : Key::scroll_down, generation, any);
  }
  if (any) {
    hooks::wake();
  }
}

}  // namespace

namespace {

// ui.scale as GraceUI's own store holds it, the last session's if it kept one (D179), else its default: the scale of a
// bake before the menu has read its settings (GraceUI's thread, which reads them too). 1 if the space does not load.
float stored_ui_scale() noexcept {
  try {
    const grace::protocol::Json& scale = own_space().store().held("ui.scale");
    if (scale.is_number()) {
      return static_cast<float>(scale.get<double>());
    }
  } catch (...) {
  }
  return 1.0f;
}

}  // namespace

bool clear_theme() noexcept { return g_clear_theme.load(std::memory_order_relaxed); }

grace::view::HdrSetting hdr_setting() noexcept {
  return static_cast<grace::view::HdrSetting>(g_hdr.load(std::memory_order_relaxed));
}

float paper_white_nits() noexcept { return g_paper_white.load(std::memory_order_relaxed); }

bool bake_plain() noexcept {
  const int read = g_plain_text.load(std::memory_order_relaxed);
  if (read >= 0) {
    return read == 1;
  }
  try {
    return own_space().store().held("ui.menu.plain_text") == true;
  } catch (...) {
    return false;
  }
}

float bake_scale(std::uint32_t height) noexcept {
  float ui_scale = g_ui_scale.load(std::memory_order_relaxed);
  if (ui_scale <= 0.0f) {
    ui_scale = stored_ui_scale();
  }
  const float scale = (height > 0 ? static_cast<float>(height) : 1080.0f) / 1080.0f * ui_scale;
  return scale < 0.5f ? 0.5f : scale > 4.0f ? 4.0f : scale;
}

namespace {

// Why the menu did not open, in the log too, so that a log sent tells of a press that did nothing (D484): the first few
// of a session, and never twice the same in a row.
void tell_refusal(const char* why) noexcept {
  static constinit std::atomic<const char*> last{nullptr};
  static constinit std::atomic<int> told{0};
  if (last.exchange(why, std::memory_order_relaxed) != why && told.fetch_add(1, std::memory_order_relaxed) < 20) {
    log_line("the menu was asked for and did not open: %s", why);
  }
}

}  // namespace

void open_requested() noexcept {
  if (g_off.load(std::memory_order_acquire)) {
    session::own_notice_text(session::kOwnKeyMenu, GRACEUI_TONE_WARNING, session::kOwnNoticeMs,
                             "GraceUI's menu is off for this session after a fault.");
    tell_refusal("it is off after a fault");
    return;
  }
  if (atlas::menu_fonts() == nullptr) {
    switch (atlas::menu_lack()) {
      case atlas::MenuLack::none:  // the atlas is not baked yet
        session::own_notice_text(session::kOwnKeyMenu, GRACEUI_TONE_NORMAL, session::kOwnNoticeMs,
                                 "Not now: GraceUI's menu is not ready yet.");
        tell_refusal("its faces are not baked yet");
        return;
      case atlas::MenuLack::files:
        session::own_notice_text(session::kOwnKeyMenu, GRACEUI_TONE_WARNING, session::kOwnNoticeMs,
                                 "GraceUI's menu cannot open: its fonts are missing. Close the game and copy GraceUI's "
                                 "whole folder into the game's folder again.");
        tell_refusal("its fonts are missing or damaged");
        return;
      case atlas::MenuLack::room:
        session::own_notice_text(session::kOwnKeyMenu, GRACEUI_TONE_WARNING, session::kOwnNoticeMs,
                                 "GraceUI's menu cannot open until the game is started again: its letters found no room. "
                                 "A smaller Menu size may help.");
        tell_refusal("its faces found no room in the atlas");
        return;
    }
    return;
  }
  const grace::input::Request request = input::request_menu();
  if (request.answer == grace::input::Answer::granted) {
    session::own_notice_withdraw(session::kOwnKeyMenu);  // why it did not open a moment ago is no longer true (D490)
    hooks::wake();
    return;
  }
  if (request.answer == grace::input::Answer::not_now) {
    using grace::input::NotNow;
    const char* why = request.why == NotNow::danger      ? "Not now: you are in danger."
                      : request.why == NotNow::loading   ? "Not now: the game is loading."
                      : request.why == NotNow::game_menu ? "Not now: a game menu is open."
                                                         : "Not now: GraceUI is not drawing yet.";
    session::own_notice_text(session::kOwnKeyMenu, GRACEUI_TONE_NORMAL, session::kOwnNoticeMs, why);
    tell_refusal(why);
  }
}

void open_page_target(std::string_view space, std::string_view page, std::uint32_t generation) noexcept {
  try {
    PageTarget target{generation, std::string(space), std::string(page)};
    g_target_lock.lock();
    if (g_target == nullptr) {
      g_target = new (std::nothrow) PageTarget();
    }
    if (g_target != nullptr) {
      *g_target = std::move(target);
    }
    g_target_lock.unlock();
  } catch (...) {
    return;  // no room for the page's id: the menu opens on the page it last showed
  }
  g_target_waiting.store(true, std::memory_order_release);
  hooks::wake();
}

bool page_key_pressed(std::uint32_t id) noexcept {
  if (g_off.load(std::memory_order_acquire) || atlas::menu_fonts() == nullptr) {
    return false;
  }
  const grace::input::Holder holder = input::capture().holder();
  if (holder.kind != Kind::menu || holder.phase != grace::input::Phase::active) {
    if (input::request_menu().answer != grace::input::Answer::granted) {
      return false;
    }
  }
  g_page_key.store(id, std::memory_order_release);
  hooks::wake();
  return true;
}

void pointer(std::uint8_t kind, float x, float y, float wheel, std::uint32_t generation, std::uint8_t button) noexcept {
  MenuPointer in;
  in.pointer = grace::view::Pointer{static_cast<grace::view::Pointer::Kind>(kind), x, y, wheel, button};
  in.generation = generation;
  if (g_pointer.push(in)) {
    hooks::wake();
  }
}

bool window_key(std::uint32_t vk, bool down, bool repeat, std::uint8_t modifiers) noexcept {
  MenuInput in;
  in.window = MenuInput::Window::key;
  in.generation = input::capture().holder().generation;
  in.vk = vk;
  in.down = down;
  in.repeat = repeat;
  in.modifiers = modifiers;
  if (g_keys.push(in)) {
    hooks::wake();
  }
  return true;
}

bool editing() noexcept { return g_editing.load(std::memory_order_acquire); }
bool awaiting_key() noexcept { return g_awaiting_key.load(std::memory_order_acquire); }

bool window_character(char32_t code_point) noexcept {
  MenuInput in;
  in.window = MenuInput::Window::character;
  in.generation = input::capture().holder().generation;
  in.character = code_point;
  if (g_keys.push(in)) {
    hooks::wake();
  }
  return true;
}

namespace {

// Ctrl+V in a field (G38 (a)): the clipboard's Unicode text, as UTF-8, at most 16 KiB, read on the window procedure's
// thread and handed to GraceUI's. False if it holds none.
bool read_clipboard() noexcept {
  if (!IsClipboardFormatAvailable(CF_UNICODETEXT) || !OpenClipboard(input::window())) {
    return false;
  }
  bool any = false;
  if (HANDLE data = GetClipboardData(CF_UNICODETEXT); data != nullptr) {
    if (const auto* text = static_cast<const wchar_t*>(GlobalLock(data)); text != nullptr) {
      const SIZE_T units = GlobalSize(data) / sizeof(wchar_t);
      int length = 0;
      while (static_cast<SIZE_T>(length) < units && length < 16384 && text[length] != L'\0') {
        ++length;
      }
      const int bytes = WideCharToMultiByte(CP_UTF8, 0, text, length, nullptr, 0, nullptr, nullptr);
      if (bytes > 0) {
        try {
          std::string utf8(static_cast<std::size_t>(bytes), '\0');
          WideCharToMultiByte(CP_UTF8, 0, text, length, utf8.data(), bytes, nullptr, nullptr);
          g_paste_lock.lock();
          if (g_paste == nullptr) {
            g_paste = new std::string();
          }
          g_paste->swap(utf8);
          g_paste_lock.unlock();
          any = true;
        } catch (...) {
          // no room for it: no paste
        }
      }
      GlobalUnlock(data);
    }
  }
  CloseClipboard();
  return any;
}

// A key while a field edits (G38 (a)): its editing keys go to GraceUI's thread; every other key is the field's, and
// types through the characters the window procedure takes.
bool edit_key(std::uint32_t vk, bool shift, bool ctrl) noexcept {
  using EditKey = grace::view::PageView::EditKey;
  EditKey key{};
  switch (vk) {
    case VK_LEFT: key = EditKey::left; break;
    case VK_RIGHT: key = EditKey::right; break;
    case VK_UP: key = EditKey::up; break;
    case VK_DOWN: key = EditKey::down; break;
    case VK_HOME: key = EditKey::home; break;
    case VK_END: key = EditKey::end; break;
    case VK_BACK: key = EditKey::backspace; break;
    case VK_DELETE: key = EditKey::erase; break;
    case VK_RETURN: key = EditKey::enter; break;
    case VK_ESCAPE: key = EditKey::leave; break;  // the keyboard's: a pad's B leaves the field and no more (D557)
    case VK_TAB: key = EditKey::tab; break;
    case 'A':
      if (!ctrl) {
        return true;
      }
      key = EditKey::select_all;
      break;
    case 'C':
      if (!ctrl) {
        return true;
      }
      key = EditKey::copy;
      break;
    case 'X':
      if (!ctrl) {
        return true;
      }
      key = EditKey::cut;
      break;
    case 'V': {
      if (!ctrl) {
        return true;
      }
      MenuInput in;
      in.generation = input::capture().holder().generation;
      in.paste = true;
      if (read_clipboard() && g_keys.push(in)) {
        hooks::wake();
      }
      return true;
    }
    default:
      return true;  // the field's: its character comes as WM_CHAR
  }
  MenuInput in;
  in.generation = input::capture().holder().generation;
  in.edit = static_cast<std::uint8_t>(static_cast<std::uint8_t>(key) + 1);
  in.modifiers = static_cast<std::uint8_t>((ctrl ? 1u : 0u) | (shift ? 2u : 0u));
  if (g_keys.push(in)) {
    hooks::wake();
  }
  return true;
}

}  // namespace

void character(char32_t code_point, bool repeat) noexcept {
  // While a capture waits, a character is none of the menu's. Otherwise it goes in order with the keys, even before
  // GraceUI's thread has seen the Enter that starts an edit, and that thread drops what no field wants (only `/` opens
  // search, §4.3).
  if (g_awaiting_key.load(std::memory_order_acquire)) {
    return;
  }
  // A held key (D270): Space taken as the menu's own press types no space into the field it opens, nor do its
  // repeats; and a key pressed outside a field types none of its repeats into one (a held `/` opens search once).
  if ((g_pressed_space && code_point == U' ') || (repeat && !g_pressed_in_field)) {
    return;
  }
  MenuInput in;
  in.generation = input::capture().holder().generation;
  in.character = code_point;
  if (g_keys.push(in)) {
    hooks::wake();
  }
}

bool key_down(std::uint32_t vk, grace::input::Key code, bool shift, bool ctrl, bool alt, bool repeat) noexcept {
  if (!repeat) {
    g_pressed_in_field = g_editing.load(std::memory_order_acquire) && !g_awaiting_key.load(std::memory_order_acquire);
    g_pressed_space = false;
  }
  if (g_editing.load(std::memory_order_acquire) && !g_awaiting_key.load(std::memory_order_acquire)) {
    if (repeat && (vk == VK_RETURN || vk == VK_ESCAPE || vk == VK_TAB)) {
      return true;  // a field is kept, left or finished by a fresh press: the held Enter that opened it does not (D270)
    }
    return edit_key(vk, shift, ctrl);  // the caret's keys, Backspace and Delete repeat as in any field
  }
  if (g_awaiting_key.load(std::memory_order_acquire) && vk != VK_ESCAPE) {
    if (repeat) {
      return true;  // a capture takes a fresh press, never the held Enter's repeat that opened it (D270)
    }
    // A capture waits (D209): the key itself, with its modifiers; a modifier alone waits on, and Escape cancels below.
    if (code == grace::input::kNoKey || vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || vk == VK_LSHIFT ||
        vk == VK_RSHIFT || vk == VK_LCONTROL || vk == VK_RCONTROL || vk == VK_LMENU || vk == VK_RMENU ||
        vk == VK_LWIN || vk == VK_RWIN) {
      return true;
    }
    MenuInput in;
    in.generation = input::capture().holder().generation;
    in.captured = code;
    in.modifiers = static_cast<std::uint8_t>((ctrl ? 1u : 0u) | (shift ? 2u : 0u) | (alt ? 4u : 0u));
    if (g_keys.push(in)) {
      hooks::wake();
    }
    return true;
  }
  Key key{};
  switch (vk) {
    case VK_UP: key = Key::up; break;
    case VK_DOWN: key = Key::down; break;
    case VK_LEFT: key = Key::left; break;
    case VK_RIGHT: key = Key::right; break;
    // Tab moves no focus in the menu (G41): the arrows, Enter and Backspace do. Inside a field it finishes the entry (its
    // edit keys, above); otherwise it does nothing here, and never reaches the game while the menu holds the keyboard.
    case VK_RETURN: key = Key::activate; break;
    case VK_SPACE:
      key = Key::activate;
      g_pressed_space = !ctrl;  // its character is the press's own, never typed (D270)
      break;
    case VK_ESCAPE: key = Key::leave; break;  // the menu closes at once (D557)
    case VK_BACK: key = Key::back; break;      // a level up: what lies open, the page, the rail
    case 'Q': key = Key::previous_tab; break;
    case 'E': key = Key::next_tab; break;
    case VK_PRIOR: key = Key::previous_page; break;
    case VK_NEXT: key = Key::next_page; break;
    case 'R': key = Key::reset; break;
    case 'F':
      // Ctrl+F searches (§4.3; `/` comes as its character); F alone walks a moving map's items (D312).
      key = ctrl ? Key::search : Key::find;
      break;
    default: return false;
  }
  if (ctrl && key != Key::search) {
    return false;
  }
  const std::uint32_t generation = input::capture().holder().generation;
  MenuInput in{key, static_cast<std::uint8_t>(shift ? 1 : 0), generation};
  in.repeat = repeat;  // the view lets a repeat only move along or step a number (D270)
  if (g_keys.push(in)) {
    hooks::wake();
  }
  return true;
}

namespace {

// The present thread's: the menu's fade (§3.10, D271), for the holder whose list it draws. Its alpha goes from `from`
// at `start_us` to `to` over `length_us`, in a straight line; 0 long, it is at `to`.
struct Fade {
  std::uint32_t generation = 0;
  bool drawn = false;  // a list of this holder's is drawn, or fading out
  float from = 0.0f;
  float to = 0.0f;
  std::int64_t start_us = 0;
  std::int64_t length_us = 0;
};
constinit Fade g_fade{};
constexpr std::int64_t kFadeInUs = 120'000;   // open (§3.10)
// The present thread's: the page body's fade in at a change of page (§3.10, D272), for the holder whose list it draws.
struct BodyFade {
  std::uint32_t generation = 0;
  std::uint64_t page_serial = 0;  // the page whose body is drawn
  std::int64_t start_us = 0;
  bool running = false;
};
constinit BodyFade g_body{};
constexpr std::int64_t kBodyFadeUs = 120'000;  // the page change's (§3.10)
// The present thread's: what has just opened fading in (§3.10, D325), for the holder whose list it draws.
struct RevealFade {
  std::uint32_t generation = 0;
  std::uint64_t serial = 0;  // the opening whose fade is drawn
  std::int64_t start_us = 0;
  bool running = false;
};
constinit RevealFade g_reveal{};
constexpr std::int64_t kRevealFadeUs = static_cast<std::int64_t>(grace::tokens::dur::reveal.ms) * 1000;
constexpr std::int64_t kFadeOutUs = 200'000;  // close by the player: F5, Esc or B on the top level, the close button

constinit std::int64_t g_qpc_frequency = 0;  // the present thread's, read at its first fade (no static's guard)

std::int64_t now_us() noexcept {
  if (g_qpc_frequency == 0) {
    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    g_qpc_frequency = frequency.QuadPart > 0 ? static_cast<std::int64_t>(frequency.QuadPart) : 1;
  }
  LARGE_INTEGER now;
  QueryPerformanceCounter(&now);
  return static_cast<std::int64_t>(static_cast<long double>(now.QuadPart) * 1'000'000.0L /
                                   static_cast<long double>(g_qpc_frequency));
}

float alpha_of(const Fade& fade, std::int64_t now) noexcept {
  if (fade.length_us <= 0 || now >= fade.start_us + fade.length_us) {
    return fade.to;
  }
  const float t = static_cast<float>(now - fade.start_us) / static_cast<float>(fade.length_us);
  return fade.from + (fade.to - fade.from) * std::clamp(t, 0.0f, 1.0f);
}

// The page body's alpha now (D272): below 1 for 120 ms after a change of page, else 1.
float body_alpha(std::int64_t now) noexcept {
  if (!g_body.running) {
    return 1.0f;
  }
  const std::int64_t since = now - g_body.start_us;
  if (since >= kBodyFadeUs) {
    g_body.running = false;
    return 1.0f;
  }
  return static_cast<float>(std::max<std::int64_t>(since, 0)) / static_cast<float>(kBodyFadeUs);
}

// What has just opened's alpha now (D325): below 1 for 100 ms after an opening, else 1.
float reveal_alpha(std::int64_t now) noexcept {
  if (!g_reveal.running) {
    return 1.0f;
  }
  const std::int64_t since = now - g_reveal.start_us;
  if (since >= kRevealFadeUs) {
    g_reveal.running = false;
    return 1.0f;
  }
  return static_cast<float>(std::max<std::int64_t>(since, 0)) / static_cast<float>(kRevealFadeUs);
}

// Whether a tint of `data`'s is past its hold at `ms`, so drawn below its whole (D325).
bool tinting(const grace::abi::DrawListData& data, std::int64_t ms) noexcept {
  for (std::uint32_t t = 0; t < std::min<std::uint32_t>(data.tint_count, grace::abi::DrawListData::kTints); ++t) {
    if (data.tints[t].end > data.tints[t].first && grace::view::tint_alpha(ms - data.tints[t].born_ms) < 1.0f) {
      return true;
    }
  }
  return false;
}

// The last drawn frame's alpha for the test build, in thousandths: at least 1 while anything is drawn, 0 only once
// nothing is.
void store_alpha(float alpha) noexcept {
  g_alpha_milli.store(std::max<std::uint32_t>(static_cast<std::uint32_t>(alpha * 1000.0f), 1u),
                      std::memory_order_relaxed);
}

// The list of the holder g_fade is for, at the fade's alpha now; nothing, and the fade over, once it has faded out or
// its list is gone. `out`: drawn fading out, counted as such. `closing`: its holder's close, its desktop gone with it.
Frame faded(grace::abi::DrawListBuffers* lists, std::int64_t now, bool out, bool closing = true) noexcept {
  const float alpha = alpha_of(g_fade, now);
  if (lists != nullptr && alpha > 0.0f) {
    grace::abi::DrawListData& data = lists->read();
    if (data.serial != 0 && data.panel_generation == g_fade.generation && !data.commands.empty()) {
      if (out) {
        g_fade_out_frames.fetch_add(1, std::memory_order_relaxed);
      }
      // A page's body still fading in goes on from where it is (D272), under the close's fade.
      const float body = g_body.generation == g_fade.generation ? body_alpha(now) : 1.0f;
      const float reveal = g_reveal.generation == g_fade.generation ? reveal_alpha(now) : 1.0f;
      const std::int64_t ms = input::now_ms();
      store_alpha(alpha * body);
      return {&data, alpha, closing, body, reveal, ms, tinting(data, ms)};
    }
  }
  g_fade.drawn = false;
  g_alpha_milli.store(0, std::memory_order_relaxed);
  return {};
}

}  // namespace

Frame frame(std::uint32_t width, std::uint32_t height) noexcept {
  if (g_width.load(std::memory_order_relaxed) != width || g_height.load(std::memory_order_relaxed) != height) {
    g_width.store(width, std::memory_order_relaxed);
    g_height.store(height, std::memory_order_relaxed);
    hooks::wake();  // the menu lays itself out again for the new size, if it is open
  }
  const std::int64_t now = now_us();
  const grace::input::Holder holder = input::capture().holder();
  const std::uint32_t shown = ours(holder) ? holder.generation : input::menu_shown();  // away, it stays drawn (G49)
  grace::abi::DrawListBuffers* lists = g_lists.load(std::memory_order_acquire);
  if (!ours(holder)) {
    g_pad_seen.generation = 0;
  }
  if (shown == 0) {
    if (g_fade.drawn && g_fade.to > 0.0f) {
      if (holder.phase == grace::input::Phase::closing && holder.generation == g_fade.generation) {
        return faded(lists, now, false);  // its close is under way, its record not yet written: decided next frame
      }
      // Just closed. Input went back to the game with the close (invariant 7); what is drawn fades over 200 ms if the
      // player closed it, from where it is, and goes at once on danger, a load, a fault, focus lost or the player's exit.
      const grace::input::LastClose last = input::capture().last_close();
      const float alpha = alpha_of(g_fade, now);
      const bool still = g_reduce_motion.load(std::memory_order_relaxed);  // Reduce motion: no fades (§3.10)
      if (!still && alpha > 0.0f && last.holder.generation == g_fade.generation &&
          (last.why == grace::input::Closed::released || last.why == grace::input::Closed::menu_key)) {
        g_fade.from = alpha;
        g_fade.to = 0.0f;
        g_fade.start_us = now;
        g_fade.length_us = static_cast<std::int64_t>(static_cast<float>(kFadeOutUs) * alpha);
      } else {
        g_fade.drawn = false;
        g_alpha_milli.store(0, std::memory_order_relaxed);
      }
    }
    if (g_fade.drawn && input::danger_or_loading()) {
      g_fade.drawn = false;  // danger or a load cuts a fade out short (invariant 9, §5.1)
      g_alpha_milli.store(0, std::memory_order_relaxed);
    }
    return g_fade.drawn ? faded(lists, now, true) : Frame{};
  }
  if (ours(holder)) {
    pad_inputs(holder.generation);
  }
  if (lists == nullptr) {
    return {};
  }
  grace::abi::DrawListData& data = lists->read();
  if (data.serial == 0 || data.panel_generation != shown || data.commands.empty()) {
    // The first list for this holder is still being laid out; the last one goes on meanwhile, whole where it stood
    // across an Alt+Tab (G49), its desktop's windows with it, or fading out still, so that neither blinks.
    const bool out = g_fade.to == 0.0f;
    return g_fade.drawn && g_fade.generation != shown ? faded(lists, now, out, out) : Frame{};
  }
  if (!g_fade.drawn || g_fade.generation != shown || g_fade.to < 1.0f) {
    // Its first list drawn: a fade in over 120 ms, from what still shows of a list fading out, or at once.
    const bool still = g_reduce_motion.load(std::memory_order_relaxed);  // read after its list: Reduce motion's own
    const float from = g_fade.drawn ? alpha_of(g_fade, now) : 0.0f;
    g_fade.generation = shown;
    g_fade.drawn = true;
    g_fade.from = still ? 1.0f : from;
    g_fade.to = 1.0f;
    g_fade.start_us = now;
    g_fade.length_us = still ? 0 : static_cast<std::int64_t>(static_cast<float>(kFadeInUs) * (1.0f - from));
  }
  const float alpha = alpha_of(g_fade, now);
  // The page's body (D272): another page than the last list's fades in over 120 ms, the rail, the top bar and the key
  // hints staying still; the open's own fade covers its first page.
  if (g_body.generation != shown) {
    g_body = BodyFade{shown, data.page_serial, now, false};
  } else if (data.page_serial != g_body.page_serial) {
    g_body.page_serial = data.page_serial;
    g_body.start_us = now;
    g_body.running = !g_reduce_motion.load(std::memory_order_relaxed);
  }
  const float body = body_alpha(now);
  // What has just opened (D325): a section's body, a drawer, the Quick switches menu or a modal fades in over 100 ms;
  // the list that first shows a new opening's serial starts it, and Reduce motion draws it whole at once.
  if (g_reveal.generation != shown) {
    g_reveal = RevealFade{shown, data.reveal_serial, now, false};
  } else if (data.reveal_serial != g_reveal.serial) {
    g_reveal.serial = data.reveal_serial;
    g_reveal.start_us = now;
    g_reveal.running = !g_reduce_motion.load(std::memory_order_relaxed) && data.reveal_end > data.reveal_first;
  }
  const float reveal = reveal_alpha(now);
  const std::int64_t ms = input::now_ms();
  g_frames.fetch_add(1, std::memory_order_relaxed);
  if (alpha < 1.0f) {
    g_fade_in_frames.fetch_add(1, std::memory_order_relaxed);
  }
  store_alpha(alpha * body);
  return {&data, alpha, false, body, reveal, ms, tinting(data, ms)};
}

bool drawing() noexcept { return g_fade.drawn; }

std::uint32_t drawing_generation() noexcept { return g_fade.drawn ? g_fade.generation : 0; }

void body_faded() noexcept { g_body_fade_frames.fetch_add(1, std::memory_order_relaxed); }

void reveal_faded() noexcept { g_reveal_fade_frames.fetch_add(1, std::memory_order_relaxed); }

void tint_faded() noexcept { g_tint_fade_frames.fetch_add(1, std::memory_order_relaxed); }

bool wants_timer() noexcept { return g_timer.load(std::memory_order_acquire); }

std::uint32_t timer_wait_ms() noexcept {
  const std::int64_t due = g_due.load(std::memory_order_acquire);
  if (due == 0) {
    return 1000;
  }
  return static_cast<std::uint32_t>(std::clamp<std::int64_t>(due - input::now_ms(), 1, 1000));
}

bool open_now() noexcept { return ours(input::capture().holder()); }

bool ready() noexcept { return !g_off.load(std::memory_order_acquire) && atlas::menu_fonts() != nullptr; }

bool virtual_mouse() noexcept { return g_virtual_mouse.load(std::memory_order_relaxed); }

void serve() noexcept {
  if (g_off.load(std::memory_order_acquire)) {
    drain();
    return;
  }
  try {
    serve_menu();
  } catch (...) {
    g_off.store(true, std::memory_order_release);
    steam::dismiss_owner(steam::kMenu);  // Steam's floating keyboard closes with the menu, a fault too (D275)
    log_line("the menu is off for this session: an exception in its layout or its commands");
    const grace::input::Holder holder = input::capture().holder();
    if (ours(holder)) {
      input::close_holder(grace::input::Closed::fault, holder.generation);  // §5.1: a fault in the menu
    }
    input::close_away("a fault in the menu");
  }
}

#if defined(GRACEUI_TEST_EXPORTS)
void test_view(TestView& out) noexcept {
  out = TestView{};
  const grace::input::Holder holder = input::capture().holder();
  out.open = ours(holder) ? 1 : 0;
  out.generation = out.open != 0 ? holder.generation : 0;
  out.lists = g_published.load(std::memory_order_relaxed);
  out.frames = g_frames.load(std::memory_order_relaxed);
  out.inputs = g_inputs.load(std::memory_order_relaxed);
  out.refusals = g_refusals.load(std::memory_order_relaxed);
  out.layout_us = g_layout_us.load(std::memory_order_relaxed);
  out.vertices = g_vertices.load(std::memory_order_relaxed);
  out.indices = g_indices.load(std::memory_order_relaxed);
  out.commands = g_commands.load(std::memory_order_relaxed);
  out.off = g_off.load(std::memory_order_relaxed) ? 1 : 0;
  out.scale = g_scale.load(std::memory_order_relaxed);
  out.faces = atlas::menu_fonts() != nullptr ? static_cast<std::uint32_t>(grace::tokens::kTypeCount) : 0;
  out.baked_scale = atlas::menu_scale();
  out.plain_text = g_plain_text.load(std::memory_order_relaxed) == 1 ? 1 : 0;
  out.plain_baked = atlas::plain_baked() ? 1 : 0;
  out.fade_in_frames = g_fade_in_frames.load(std::memory_order_relaxed);
  out.fade_out_frames = g_fade_out_frames.load(std::memory_order_relaxed);
  out.alpha_milli = g_alpha_milli.load(std::memory_order_relaxed);
  out.body_fade_frames = g_body_fade_frames.load(std::memory_order_relaxed);
  const grace::view::Fonts* fonts = atlas::menu_fonts();
  out.map_sprites = fonts != nullptr && fonts->map_sprites != nullptr ? 1 : 0;
  out.sprites_drawn = g_sprites_drawn.load(std::memory_order_relaxed);
  out.reveal_fade_frames = g_reveal_fade_frames.load(std::memory_order_relaxed);
  out.tint_fade_frames = g_tint_fade_frames.load(std::memory_order_relaxed);
  out.tints = g_tints.load(std::memory_order_relaxed);
  out.picture_faces = g_picture_faces.load(std::memory_order_relaxed);
  out.picture_cells = g_picture_cells.load(std::memory_order_relaxed);
  g_view_lock.lock();
  if (g_state != nullptr) {
    std::snprintf(out.page, sizeof out.page, "%s", g_state->page.c_str());
    std::snprintf(out.focused, sizeof out.focused, "%s", g_state->focused.c_str());
    out.focus_shown = g_state->focus_drawn ? 1 : 0;
    out.pad_mode = g_state->pad_drawn ? 1 : 0;
    out.hints_shown = g_state->hints_drawn ? 1 : 0;
    std::snprintf(out.footer, sizeof out.footer, "%s", g_state->footer.c_str());
  }
  g_view_lock.unlock();
}

bool test_shows(const char* text) noexcept {
  if (text == nullptr || *text == '\0') {
    return false;
  }
  g_view_lock.lock();
  const bool found = g_state != nullptr && g_state->shown.find(text) != std::string::npos;
  g_view_lock.unlock();
  return found;
}

std::uint32_t test_page_present(const char* space, const char* page) noexcept {
  if (space == nullptr || page == nullptr) {
    return 2;
  }
  try {
    const std::string key = std::string(space) + "\n" + page;
    g_view_lock.lock();
    std::uint32_t out = 2;
    if (g_state != nullptr) {
      if (const auto found = g_state->pages_present.find(key); found != g_state->pages_present.end()) {
        out = found->second ? 1u : 0u;
      }
    }
    g_view_lock.unlock();
    return out;
  } catch (...) {
    return 2;
  }
}

bool test_bounds(const char* name, float (&out)[8]) noexcept {
  if (name == nullptr) {
    return false;
  }
  bool found = false;
  g_view_lock.lock();
  if (g_state != nullptr) {
    for (const auto& [named, b] : g_state->bounds) {
      if (!found && named == name) {
        const float dx = g_state->place.x;  // in the display's pixels: the menu's place added (G46)
        const float dy = g_state->place.y;
        const float values[8] = {b.row.x + dx,     b.row.y + dy, b.row.w,     b.row.h,
                                 b.control.x + dx, b.control.y + dy, b.control.w, b.control.h};
        std::copy(std::begin(values), std::end(values), std::begin(out));
        found = true;
      }
    }
  }
  g_view_lock.unlock();
  return found;
}

std::uint32_t test_setting(const char* key, char* out, std::uint32_t capacity) noexcept {
  // Read on the caller's thread while GraceUI's thread may be writing: a test reads it only once GraceUI is idle.
  if (key == nullptr || out == nullptr || capacity == 0) {
    return 0;
  }
  try {
    grace::spaces::OwnSpace* own = spaces::loaded_own();
    if (own == nullptr) {
      return 0;
    }
    const grace::protocol::Json values = own->store().values();
    if (!values.contains(key)) {
      return 0;
    }
    const std::string text = values[key].dump();
    const int written = std::snprintf(out, capacity, "%s", text.c_str());
    return written < 0 ? 0 : static_cast<std::uint32_t>(written);
  } catch (...) {
    return 0;
  }
}
#endif

}  // namespace grace::host::menu
