// grace-host's entry points for graceui.dll's exports and ABI 1's table (src/graceui/abi*.cpp). Everything here is
// noexcept: no exception leaves grace-host through them (D110). The DLL's abi files copy a mod's structs and strings
// out of its memory before they call in (D73, D110): nothing here takes a pointer from a mod.
#pragma once

#include <cstdint>
#include <span>
#include <string_view>

#include "grace/abi/consumers.h"
#include "grace/abi/drawlist.h"
#include "grace/abi/panels.h"
#include "grace/abi/present.h"
#include "grace/desktop/desktop.h"
#include "graceui.h"

#if defined(GRACEUI_TEST_EXPORTS)
#include "graceui_test.h"
#endif

namespace grace::host {

// What this copy of graceui.dll is in the process (D72, D135): the one that holds the per-process mutex, whose table is
// served whatever its host's state; another copy, idle; or none, if the mutex could not be made.
enum class Copy : std::uint32_t { none = 0, active = 1, idle = 2 };

// The first call in this copy takes the per-process mutex and, if this copy is the first to take it, runs the anti-cheat
// check, pins the DLL and starts the init thread (D71, D72, D133); a call that comes while the first is still running
// waits for it, so every caller gets the same answer. The active copy names every other copy loaded in the process in
// one notice each (invariant 18), at each request; an idle copy tells the active one of itself at its first.
Copy request_start() noexcept;

// GraceUI_ServeOnly (D408): GRACEUI_OK, GRACEUI_TOO_LATE after a first request, or GRACEUI_REFUSED in the game.
GraceUiStatus serve_only() noexcept;

namespace abi1 {

bool has_cap(std::string_view name) noexcept;
grace::abi::ConnectResult connect(const grace::abi::ConnectRequest& request) noexcept;
GraceUiStatus disconnect(GraceUiConsumer consumer) noexcept;

// One of a mod's calls into a slot, for its whole length (the ABI table holds one in every slot but connect, disconnect
// and has_cap): counted while its mod is connected, so that the mod's disconnect on another thread waits for it before
// its clean-up (the ABI review, GraceUI 0.2.108). A call from a handle that names nobody is not counted.
class Call {
 public:
  explicit Call(GraceUiConsumer consumer) noexcept;
  ~Call();
  Call(const Call&) = delete;
  Call& operator=(const Call&) = delete;

 private:
  GraceUiConsumer counted_ = 0;
};
GraceUiStatus notice(GraceUiConsumer consumer, std::uint32_t tone, std::uint32_t key, std::uint32_t duration_ms,
                     std::string_view text) noexcept;
// One line of a mod's in GraceUI's log (ABI 1.14, D323): its id and level before its text, within its budget.
GraceUiStatus log(GraceUiConsumer consumer, std::uint32_t level, std::string_view text) noexcept;
// What a slot answers that this GraceUI does not provide yet: not connected, inactive, or not yet.
GraceUiStatus not_yet(GraceUiConsumer consumer) noexcept;

// ---- S10.4.c's slots (surfaces.cpp). Each answers not_connected for a handle that names no mod, then inactive while
// the session is (the notice-only mode included), before anything else. The DLL's abi files copy what a mod hands in;
// where the copy must go straight into GraceUI's store (pixels, a font, a draw list), they pass a function of theirs
// that makes it, called once GraceUI has made room, with the context they give.

// A texture of `width` x `height` RGBA8 pixels; `copy` writes its rows, packed, into the `width * height * 4` bytes it
// is given.
using CopyPixels = void (*)(const void* context, unsigned char* out);
GraceUiStatus register_texture(GraceUiConsumer consumer, std::uint32_t width, std::uint32_t height, CopyPixels copy,
                               const void* context, std::uint64_t& id) noexcept;

// A face of `pixel_height`: `copy` writes its font file (`data_length` bytes) and its ranges (`range_count` pairs, none
// for GraceUI's default) into what it is given.
using CopyFace = void (*)(const void* context, unsigned char* data, std::uint32_t* ranges);
GraceUiStatus register_face(GraceUiConsumer consumer, float pixel_height, std::uint32_t flags,
                            std::uint64_t data_length, std::uint64_t range_count, CopyFace copy, const void* context,
                            std::uint32_t& id) noexcept;

GraceUiStatus glyph_table(GraceUiConsumer consumer, std::uint32_t face_id, GraceUiGlyphTable& out) noexcept;

GraceUiStatus create_panel(GraceUiConsumer consumer, const grace::abi::PanelDesc& desc, std::uint64_t& id) noexcept;
// The mod's panel moved or resized in place (ABI 1.15, D350): its layer and flags as at create_panel.
GraceUiStatus set_panel_bounds(GraceUiConsumer consumer, std::uint64_t panel,
                               const grace::abi::PanelDesc& desc) noexcept;
GraceUiStatus show_panel(GraceUiConsumer consumer, std::uint64_t panel, bool visible) noexcept;
// A window of the mod's, made closed (ABI 1.16, G46): its spec as the mod gave it, its title and key read during the
// call; and opened in GraceUI's desktop, answered at once as request_input is.
GraceUiStatus create_window(GraceUiConsumer consumer, const grace::desktop::WindowSpec& spec,
                            std::uint64_t& id) noexcept;
GraceUiStatus open_window(GraceUiConsumer consumer, std::uint64_t panel, GraceUiInputAnswer& out) noexcept;
// A capture of the game's frame (ABI 1.17, D369): the request as the mod gave it, its key read during the call; and the
// mod's pictures under a prefix forgotten.
GraceUiStatus capture(GraceUiConsumer consumer, const GraceUiCaptureRequest& request, std::uint64_t& ticket) noexcept;
GraceUiStatus forget_pictures(GraceUiConsumer consumer, const char* prefix, std::uint64_t length) noexcept;
// One of the mod's kept pictures in its texture slot (ABI 1.23, D434): an empty key shows none; `side` 0 for its own.
// ABI 1.27 (G54): a panel stood in the game's world, or with a null `place` lifted from it (D519); and a list for GraceUI
// to draw on one, or with `take_away` none (D520).
GraceUiStatus set_panel_place(GraceUiConsumer consumer, std::uint64_t panel, const GraceUiPlace* place) noexcept;
GraceUiStatus set_panel_list(GraceUiConsumer consumer, std::uint64_t panel, std::string_view json,
                             bool take_away) noexcept;
// ABI 1.28 (D524, G55): the sheet of pictures of the mod's lists, or with null none; its pixels read during the call.
GraceUiStatus set_list_pictures(GraceUiConsumer consumer, const GraceUiPictureSheet* sheet) noexcept;
// ABI 1.29 (D530, G56): one tap of one key for the game's own list, `key` a virtual key; and the player's input held
// back for the choice. Both answered at once in `out`. `where` (ABI 1.33, D556): GRACEUI_TAP_ON_*.
GraceUiStatus tap_list(GraceUiConsumer consumer, std::uint32_t action, std::uint32_t key, std::uint32_t where,
                       GraceUiTapAnswer& out) noexcept;
GraceUiStatus hold_back_player(GraceUiConsumer consumer, GraceUiTapAnswer& out) noexcept;
// The list of the mod's that the pointer reaches beside its holder (ABI 1.31, D549).
GraceUiStatus set_pointer_list(GraceUiConsumer consumer, std::uint64_t panel) noexcept;
GraceUiStatus show_picture(GraceUiConsumer consumer, std::string_view key, std::uint32_t side,
                           std::uint64_t& texture) noexcept;
// A bytes capture's JPEG into the mod's buffer (ABI 1.18, D373): `length` its size whatever the answer.
GraceUiStatus take_capture(GraceUiConsumer consumer, std::uint64_t ticket, std::uint8_t* buffer, std::uint64_t capacity,
                           std::uint64_t& length) noexcept;

// A draw list's counts as the mod gives them, checked against the bounds before anything is copied.
struct ListShape {
  std::uint32_t vertex_count = 0;
  std::uint32_t index_count = 0;
  std::uint32_t command_count = 0;
  std::uint32_t command_size = 0;  // the mod's stride
  std::uint32_t atlas_generation = 0;
  bool arrays = false;             // every array a count names is there (not null)
};
// `copy` fills the vectors, already sized to the shape's counts, with the mod's vertices, indices and commands.
using CopyList = void (*)(const void* context, grace::abi::DrawListData& out);
GraceUiStatus submit(GraceUiConsumer consumer, std::uint64_t panel, const ListShape& shape, CopyList copy,
                     const void* context) noexcept;

// `flags`: GRACEUI_INPUT_EVENTS (ABI 1.1, D176) and GRACEUI_INPUT_POINTER_AT (ABI 1.19, D374), or 0; another flag is
// refused, and so is the pointer's start from a request smaller than 1.19's (`start_sized` false). `pointer_x` and
// `pointer_y` are its start, in the panel's own pixels.
GraceUiStatus request_input(GraceUiConsumer consumer, std::uint32_t kind, std::uint32_t wants, std::uint64_t panel,
                            std::uint32_t flags, GraceUiInputAnswer& out, bool start_sized = false,
                            float pointer_x = 0.0f, float pointer_y = 0.0f) noexcept;
GraceUiStatus release_input(GraceUiConsumer consumer) noexcept;
// What the mod's holder takes, changed while it holds (ABI 1.19, D374): OK, also when it holds nothing; REFUSED for
// wants that are 0 or name another device.
GraceUiStatus set_input_wants(GraceUiConsumer consumer, std::uint32_t wants) noexcept;
// The shape of its holder's pointer (ABI 1.19, D374): OK, ignored but for its holder of the mouse; REFUSED for a
// shape GraceUI does not draw.
GraceUiStatus set_pointer_shape(GraceUiConsumer consumer, std::uint32_t shape) noexcept;
// GraceUI's menu opened on a page of the mod's own space (ABI 1.20, D375), the mod's holder handing its input over:
// OK with the answer, as request_input's; REFUSED for a page that is not one of its pages in game, or a mod built
// before 1.20.
GraceUiStatus open_page(GraceUiConsumer consumer, std::string_view page, GraceUiInputAnswer& out) noexcept;
GraceUiStatus set_world_state(GraceUiConsumer consumer, std::uint32_t flags) noexcept;
// The browser view's state (ABI 1.22, D408), its size left as the caller's; and its end in a process that is not the
// game, which waits for GraceUI's thread, 5 s at most.
GraceUiStatus browser_view(GraceUiConsumer consumer, GraceUiBrowserView& out) noexcept;
GraceUiStatus stop_serving(GraceUiConsumer consumer) noexcept;
// A hotkey (D155): `key` a virtual key, the strings already copied; `id` set with GRACEUI_OK. With `opens`, a page
// key (ABI 1.13, D306): its press opens the menu on that page of the mod's space.
GraceUiStatus register_hotkey(GraceUiConsumer consumer, std::uint32_t key, std::uint32_t modifiers,
                              std::uint32_t pad_chord, std::string_view action, std::string_view name,
                              std::string_view opens, std::uint32_t& id) noexcept;
// One of the mod's hotkeys as the player has bound it (ABI 1.4, D210): GRACEUI_OK, or _REFUSED for an id not the mod's.
GraceUiStatus describe_hotkey(GraceUiConsumer consumer, std::uint32_t id, GraceUiHotkeyBinding& out) noexcept;
// One of the mod's own hotkeys paused or resumed (ABI 1.11, D280): GRACEUI_OK, or _REFUSED for an id not the mod's.
GraceUiStatus set_hotkey_enabled(GraceUiConsumer consumer, std::uint32_t id, bool enabled) noexcept;
// The mod's wait handle (ABI 1.5, D212): GRACEUI_OK with a handle of its own in `event`, or _FAULT.
GraceUiStatus wake_event(GraceUiConsumer consumer, void*& event) noexcept;
// A panel's on_present callback set, replaced or cleared (ABI 1.8, D259): `hook`'s callback null clears it.
GraceUiStatus set_on_present(GraceUiConsumer consumer, std::uint64_t panel,
                             const grace::abi::PresentHookDesc& hook) noexcept;
// Whether this thread is inside an on_present callback now (D259): every slot but has_cap then answers REFUSED, and
// refused_in_callback() says so in GraceUI's log, once for the session.
bool in_present_callback() noexcept;
GraceUiStatus refused_in_callback(const char* slot) noexcept;
// The mod's next event (D155, D169, D176): with `holder` (the mod's event is ABI 1.1's), its holder's events first;
// then hotkey presses; then, with `protocol` (the mod's event is large enough), its space's events, written into
// out.frame (the mod's buffer, out.frame_capacity bytes); `out` is GraceUI's own, zeroed by the caller but for those
// two. GRACEUI_FULL with out.frame_length the size needed when the buffer is too small. With `files` (the mod's event is
// ABI 1.6's, D226), a file command's file goes into out.file (out.file_capacity bytes) beside its frame, and FULL sets
// out.file_length to its size too; without it, GraceUI answers a file command not_now and the mod never sees it. With
// `windows` (the mod's event is ABI 1.16's, G46), its windows' events come with its holder's; without it, none does.
// With `pictures` (ABI 1.17's, D369), its captures' ends come too; with `shown` (ABI 1.23's, D434), how its
// show_picture went; with `lists` (ABI 1.27's, D520), what was chosen in its lists.
GraceUiStatus poll(GraceUiConsumer consumer, GraceUiEvent& out, bool protocol, bool holder, bool display,
                   bool files, bool windows = false, bool pictures = false, bool shown = false,
                   bool lists = false) noexcept;
// connect's display fields (ABI 1.2, D180): ui.scale, its default and the back buffer's size as they stand.
void display_at_connect(GraceUiConnectAnswer& out) noexcept;
// The caret of the mod's field in its panel (D176), for the IME.
GraceUiStatus set_caret(GraceUiConsumer consumer, std::uint64_t panel, float x, float y, float height) noexcept;
// Steam's floating keyboard beside the holder's field in its panel (ABI 1.10, D276); `open` false closes it.
GraceUiStatus pad_keyboard(GraceUiConsumer consumer, bool open, std::uint32_t mode, std::uint64_t panel, float x,
                           float y, float width, float height) noexcept;
// The mod's space (D169): its JSON already copied or seen whole within the call.
GraceUiStatus register_pages(GraceUiConsumer consumer, std::uint32_t views, std::uint32_t version,
                             std::string_view pages, std::string_view settings, std::string_view increment) noexcept;
GraceUiStatus publish(GraceUiConsumer consumer, std::string_view frame) noexcept;
GraceUiStatus answer(GraceUiConsumer consumer, std::uint64_t reply, std::string_view frame) noexcept;
// answer, with the file the page that asked saves (ABI 1.24, D464): the bytes the mod's, copied before it returns.
GraceUiStatus answer_file(GraceUiConsumer consumer, std::uint64_t reply, std::string_view frame, std::string_view name,
                          std::span<const std::uint8_t> bytes) noexcept;
// A tile's answer (ABI 1.12, D298): `status` a GRACEUI_TILE_*, the bytes the mod's, copied before it returns.
GraceUiStatus answer_tile(GraceUiConsumer consumer, std::uint64_t reply, std::uint32_t status,
                          std::span<const std::uint8_t> bytes) noexcept;
// A mod disconnected: its panels, textures, claims and input go with it.
void forget(GraceUiConsumer consumer, std::uint32_t owner) noexcept;
// A connect refused before it reached the rules (a string longer than its bound, a struct below its first size): its log
// line, as the rules' own refusals have theirs, up to a bound in a session.
void connect_refused(std::uint32_t reason) noexcept;
// A refused call or a caught exception: one log line, the first time for each slot.
void refused(const char* slot, const char* why) noexcept;
void fault(const char* slot) noexcept;

}  // namespace abi1

#if defined(GRACEUI_TEST_EXPORTS)
void test_set_panel(bool on) noexcept;
void test_fill_state(GraceUiTestState& out) noexcept;
void test_reset_counters() noexcept;
std::uint32_t test_copy_frame_costs(GraceUiTestFrameCost* out, std::uint32_t capacity) noexcept;
// The same, of the frames that drew the menu (D338).
std::uint32_t test_copy_menu_frame_costs(GraceUiTestFrameCost* out, std::uint32_t capacity) noexcept;
std::uint32_t test_copy_panel_frame_costs(GraceUiTestFrameCost* out, std::uint32_t capacity) noexcept;  // D340
std::uint32_t test_copy_record_costs(std::uint32_t* out, std::uint32_t capacity) noexcept;  // D524
std::uint32_t test_copy_log_line(std::uint32_t index, char* out, std::uint32_t capacity) noexcept;
std::uint32_t test_copy_log_number(std::uint64_t number, char* out, std::uint32_t capacity) noexcept;  // D230
std::uint64_t test_log_count() noexcept;                                                              // D230
std::uint32_t test_copy_hook_name(std::uint32_t index, char* out, std::uint32_t capacity) noexcept;
void test_request_input(std::uint32_t owner, std::uint32_t kind, std::uint32_t wants, GraceUiTestAnswer& out) noexcept;
bool test_release_input(std::uint32_t owner) noexcept;
void test_set_world(std::uint32_t flags) noexcept;
void test_set_caret(std::int32_t x, std::int32_t y, std::int32_t height) noexcept;
void test_set_code_page(std::uint32_t code_page) noexcept;
void test_pad(std::uint32_t user, std::uint16_t buttons) noexcept;
void test_pad_state(std::uint32_t user, std::uint16_t buttons, std::uint8_t left_trigger, std::uint8_t right_trigger,
                    std::int16_t left_x, std::int16_t left_y, std::int16_t right_x, std::int16_t right_y) noexcept;
std::uint16_t test_pad_read(std::uint32_t user, std::uint16_t buttons, std::uint32_t& packet) noexcept;
void test_fill_input(GraceUiTestInput& out) noexcept;
std::uint32_t test_copy_chars(std::uint32_t* out, std::uint32_t capacity) noexcept;
std::uint32_t test_copy_input_costs(std::uint32_t kind, std::uint32_t* out, std::uint32_t capacity) noexcept;
void test_set_anti_cheat_names(const wchar_t* module_prefix, const wchar_t* parent) noexcept;
void test_refuse_module_lists(std::uint32_t times) noexcept;
void test_set_steam_module(const wchar_t* name) noexcept;
bool test_copy_notice(std::uint32_t index, GraceUiTestNotice& out) noexcept;
void test_clear_notices() noexcept;
bool test_copy_consumer(std::uint32_t index, GraceUiTestConsumer& out) noexcept;
void test_set_first_request_delay(std::uint32_t ms) noexcept;
void test_turn_off_render() noexcept;
void test_set_atlas_limit(std::uint32_t side) noexcept;
std::uint64_t test_panel_published(std::uint64_t panel) noexcept;
void test_fill_menu(GraceUiTestMenu& out) noexcept;
std::uint32_t test_copy_setting(const char* key, char* out, std::uint32_t capacity) noexcept;
std::uint32_t test_copy_topic(const char* topic, char* out, std::uint32_t capacity) noexcept;
std::uint32_t test_menu_bounds(const char* name, float* out) noexcept;
void test_fill_desktop(GraceUiTestDesktop& out) noexcept;           // GraceUI's desktop (G46)
std::uint32_t test_window(std::uint64_t panel, float* out) noexcept;  // a window's frame and content
void test_fill_standing(std::uint64_t panel, GraceUiTestStanding& out) noexcept;  // ABI 1.27's panels (G54)
std::uint32_t test_list_box(std::uint64_t panel, const char* id, float* out) noexcept;
std::uint32_t test_menu_shows(const char* text) noexcept;
std::uint32_t test_menu_page(const char* space, const char* page) noexcept;  // D269: 1 present, 0 absent, 2 none
void test_set_recheck_ms(std::uint32_t ms) noexcept;
std::uint32_t test_pairing_code(char* out, std::uint32_t capacity) noexcept;
void test_set_network_addresses(const std::uint8_t* addresses, std::uint32_t count) noexcept;
std::uint32_t test_init_step() noexcept;
std::uint32_t test_frame_step() noexcept;  // D230
void test_fill_server(GraceUiTestServer& out) noexcept;
void test_fill_heap_guard(GraceUiTestHeapGuard& out) noexcept;                // D235
std::uint32_t test_heap_guard_probe(std::uint32_t kind, std::uint32_t raise) noexcept;
std::uint32_t test_heap_guard_held(std::uint64_t after, GraceUiTestHeapFound* out, std::uint32_t capacity) noexcept;
bool test_fill_hook_lead(std::uint32_t index, GraceUiTestHookLead& out) noexcept;     // D240
#endif

}  // namespace grace::host
