// The in-game menu (menu.cpp; §5.1, D79, D115, D167): GraceUI's own space drawn by the host as the input holder of kind
// menu. The menu key opens it; the window procedure hands it keys, and the present thread the pad's buttons, each as
// one of grace-view's inputs; GraceUI's own thread runs the page view and the space's settings store (its one entry
// point, invariant 3), lays the page out and tessellates it, and publishes the list; the present thread lends the
// newest list to Dear ImGui's renderer in GraceUI's own layer, so that the present thread allocates nothing and never
// waits for the layout (invariant 10).
#pragma once

#include "grace/input/keys.h"
#include "grace/view/hdr.h"

#include <cstdint>
#include <string_view>

namespace grace::abi {
struct DrawListData;
}

namespace grace::host::menu {

// The effective scale the menu's faces are baked at (§3.13): (height / 1080) times ui.scale.
float bake_scale(std::uint32_t height) noexcept;
// Whether the bake adds Plain text's faces (D267): ui.menu.plain_text as GraceUI's own store holds it, the last
// session's if it kept one (D179), else its default.
bool bake_plain() noexcept;
// Whether GraceUI's theme is Grace Clear (ui.menu.theme), for what the present thread draws in it: the pointer.
bool clear_theme() noexcept;
// ui.hdr and ui.paper_white_nits as GraceUI's store holds them, for the present thread's HDR path (D321): auto and 203
// until the store is read.
grace::view::HdrSetting hdr_setting() noexcept;
float paper_white_nits() noexcept;

// The window procedure, on a fresh press of the menu key with no holder: asks for input as the menu; granted, GraceUI's
// thread lays out the first frame; not now, one of GraceUI's notices says why (§5.1).
void open_requested() noexcept;
// The window procedure, for a page key's fresh press (ABI 1.13, D306): the menu opens on its page, or goes to it if
// already open, and true; false where it cannot open (danger, loading, a game menu, another holder, GraceUI's menu off
// or not ready), and the press is then the game's. Never a notice: the game's own map opens instead.
bool page_key_pressed(std::uint32_t id) noexcept;
// A mod's open_page (ABI 1.20, D375), once the menu holds input as holder `generation`: GraceUI's thread opens it on
// the page of `space`, or moves the open menu there. A later holder takes no earlier holder's page.
void open_page_target(std::string_view space, std::string_view page, std::uint32_t generation) noexcept;

// The window procedure, for a key that went down (or repeated) while the menu holds input: true if it is one of the
// menu's keys (§5.3), which goes to GraceUI's thread. `shift` and `ctrl` held; `repeat`, the key was already down
// (a repeat moves along or steps a number only, D270).
bool key_down(std::uint32_t vk, grace::input::Key code, bool shift, bool ctrl, bool alt, bool repeat) noexcept;

// The window procedure, for a character typed (a surrogate pair joined, an ANSI window's bytes decoded) while the menu
// holds input: to the edited field, or `/` to open search (G38 (a), §4.3); dropped otherwise.
// `repeat`: a held key's auto-repeat, which types only into the field its key went down in (D270).
void character(char32_t code_point, bool repeat = false) noexcept;

// The window procedure, while a window of the desktop's has the focus (G46): a key, down or up, with the Ctrl, Shift
// and Alt held at a press (GRACEUI_MOD_*), or a character, to GraceUI's thread for the window's mod. True: taken.
bool window_key(std::uint32_t vk, bool down, bool repeat, std::uint8_t modifiers) noexcept;
bool window_character(char32_t code_point) noexcept;
// Any thread, lock-free: whether one of the menu's own fields is being edited (G38), or a key being chosen (D209).
bool editing() noexcept;
bool awaiting_key() noexcept;

// The present thread, for the menu holder's mouse (§5.5): a move (0), a button's press (1) or release (2), the left's
// (`button` 0) or the right's (1, which only turns a map, D305), the wheel (3, in notches, positive away from the
// player) or the pointer gone (4), at `x`, `y` in the display's pixels as Dear ImGui has them, so that a press lands
// where the Grace pointer is drawn; to GraceUI's thread as the page view's input.
void pointer(std::uint8_t kind, float x, float y, float wheel, std::uint32_t generation,
             std::uint8_t button = 0) noexcept;

// The present thread, each frame: the menu's newest list for the holder of this generation if the menu holds input and
// has published one for it, with the alpha of its fade in (§3.10, D271); after a close by the player, its last list
// while it fades out; else none. Also turns the pad's new presses into the menu's inputs, and notes the display's size,
// which a change of makes GraceUI's thread lay the page out again.
struct Frame {
  grace::abi::DrawListData* list = nullptr;  // null: nothing of the menu's drawn this frame
  float alpha = 1.0f;                        // its fade (§3.10): below 1 while it fades in or out
  bool closing = false;                      // it fades out after a close by the player, holding no input
  float body_alpha = 1.0f;                   // its page body's own, below 1 while a new page fades in (D272)
  float reveal_alpha = 1.0f;                 // what has just opened's own, below 1 for its 100 ms (D325)
  std::int64_t tint_ms = 0;                  // the host's milliseconds now, for the new rows' tints (D325)
  bool tinting = false;                      // a tint of the list's is past its hold, fading out
};
Frame frame(std::uint32_t width, std::uint32_t height) noexcept;
// The present thread: whether the menu's list was drawn in its last frame, open or fading out (D271), so that the next
// frame is built and sees the menu close, and draws its fade out.
bool drawing() noexcept;
// ... and the generation of the holder whose list it was, 0 for none: a new one is a new opening, even one made while
// the last fades out (D342, D346).
std::uint32_t drawing_generation() noexcept;
// The present thread, for the test build: a frame was drawn with a page's body fading in (D272).
void body_faded() noexcept;
// ... with something just opened fading in, or a live feed's new rows' tint fading out (D325).
void reveal_faded() noexcept;
void tint_faded() noexcept;

// GraceUI's own thread, when woken.
void serve() noexcept;
// Whether the menu wants GraceUI's thread to wake once a second by itself: Live updates' Every 5 s holds bodies (D252).
bool wants_timer() noexcept;
// How long GraceUI's thread may then sleep, in ms: until the open page's next deadline (a confirmation's wait, D274;
// a report's "Copied", D263), 1 to 1000; 1000 with none.
std::uint32_t timer_wait_ms() noexcept;
// Whether GraceUI's menu holds input now (any thread; lock-free): what an on_present callback is told (D259).
bool open_now() noexcept;
// Whether the menu could open now as far as it is concerned: not turned off by a fault, and its faces baked. A window's
// open_window asks it before the desktop's holder is asked for (G46).
bool ready() noexcept;
// ui.pad.virtual_mouse as GraceUI's store holds it (G46, §4.2): the pad's left stick moves the Grace pointer over the
// desktop, A is its left button and X its right, and the right stick its wheel (any thread).
bool virtual_mouse() noexcept;

#if defined(GRACEUI_TEST_EXPORTS)
struct TestView {
  std::uint32_t open;  // 1 while the menu holds input
  std::uint32_t generation;
  std::uint64_t lists;          // lists published
  std::uint64_t frames;         // frames that drew the menu's list
  std::uint32_t inputs;         // inputs the page view took
  std::uint32_t refusals;       // commands its settings store refused
  std::uint32_t layout_us;      // the last layout and tessellation, on GraceUI's thread
  std::uint32_t vertices;
  std::uint32_t indices;
  std::uint32_t commands;
  std::uint32_t off;            // 1 once a fault turned the menu off for the session
  float scale;                  // the effective scale of the last layout
  std::uint32_t faces;          // the menu's faces in the atlas
  float baked_scale;            // the effective scale they were baked at (0 if left out)
  char page[64];
  char focused[96];
  std::uint32_t focus_shown;    // 1 while the focus ring is drawn (G42)
  std::uint32_t pad_mode;       // 1 while the key hints are the pad's (D242)
  std::uint32_t hints_shown;    // 1 while they are drawn
  char footer[160];             // the footer's words as drawn
  std::uint32_t plain_text;     // 1 while the menu draws its serif and display roles in Noto Sans (D267)
  std::uint32_t plain_baked;    // 1 if Plain text's own faces were baked at warm-up
  std::uint32_t fade_in_frames;   // frames the present thread drew while the menu faded in (D271)
  std::uint32_t fade_out_frames;  // and while it faded out after a close by the player
  std::uint32_t alpha_milli;      // the last frame's alpha, in thousandths (the body's times the menu's)
  std::uint32_t body_fade_frames;  // frames drawn while a page's body faded in (D272)
  std::uint32_t map_sprites;       // 1 if the map's marks were baked into the atlas (D313)
  std::uint32_t sprites_drawn;     // items of the last list drawn from them
  std::uint32_t reveal_fade_frames;  // frames drawn while something just opened faded in (D325)
  std::uint32_t tint_fade_frames;    // and while a live feed's new rows' tint faded out
  std::uint32_t tints;               // tints in the last list published
  std::uint32_t picture_faces;       // faces and rows' pictures the last list drew from the picture batch (D371)
  std::uint32_t picture_cells;       // pictures the batch drawn now holds for the open page's graph
};
void test_view(TestView& out) noexcept;
// A setting of GraceUI's own space as JSON text (a secret's as its status); answers its length, 0 for none.
std::uint32_t test_setting(const char* key, char* out, std::uint32_t capacity) noexcept;
// Where the menu's last layout drew an element, named as grace-view's focused() names it: its row and its control
// (x, y, width, height each, in the display's pixels); false if it was not drawn.
bool test_bounds(const char* name, float (&out)[8]) noexcept;
// Whether the menu's last layout draws `text` (within one of its texts).
bool test_shows(const char* text) noexcept;
// Whether the menu's last layout had a space's page present (1: in its rail and Related, its settings in search, the one
// rule of PageView::present), absent (0), or no such space or page (2), D269.
std::uint32_t test_page_present(const char* space, const char* page) noexcept;
#endif

}  // namespace grace::host::menu
