/* SPDX-License-Identifier: MIT */
/*
 * graceui_mock.h: a mock of GraceUI's ABI 1 in C, for a mod's own unit tests (D85, D285). It is a GraceUiApi1 table
 * whose slots answer as GraceUI's do for what a test needs, record every call, and give poll the events a test queues,
 * so that a mod's logic (its connect, its page frames, its commands' answers, its hotkeys and notices) is tested on
 * any system, without the game, a window or graceui.dll. Pure C99, the standard library alone; build graceui_mock.c
 * into the test, never into the mod.
 *
 * A mod that keeps graceui_sys_find in the thread it starts, and hands the table to the rest of its code, tests that
 * code by handing it graceui_mock_api() instead:
 *
 *     graceui_mock_reset();
 *     my_mod_start(graceui_mock_api());                     the mod connects and registers its space
 *     reply = graceui_mock_push_frame(1, GRACEUI_EVENT_COMMAND, "{\"v\":1,\"t\":\"cmd\",...}");
 *     my_mod_poll_once();                                   the mod polls and answers
 *     assert(strstr(graceui_mock_answer_to(reply), "\"ok\":true") != NULL);
 *
 * What it does not do, which GraceUI and its harness test: it draws nothing and runs no present thread (set_on_present
 * keeps the callback for graceui_mock_present); it parses no JSON, so page data and frames are recorded as given, and
 * the page tool's lint checks a space's page data (tools/pages/build.py); it checks a draw list's shape against
 * GraceUI's bounds, not its contents; it keeps no clock, so a notice never times out and the notices never fill; it has
 * no wake event and no Hotkeys page. It is one mock in the process, for one test at a time: call it from one thread.
 */
#ifndef GRACEUI_MOCK_H
#define GRACEUI_MOCK_H

#include <stddef.h>

#include "graceui.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Each slot of ABI 1's table, in its order (GraceUiMockCall.slot). */
#define GRACEUI_MOCK_HAS_CAP 1u
#define GRACEUI_MOCK_CONNECT 2u
#define GRACEUI_MOCK_DISCONNECT 3u
#define GRACEUI_MOCK_REGISTER_PAGES 4u
#define GRACEUI_MOCK_PUBLISH 5u
#define GRACEUI_MOCK_POLL 6u
#define GRACEUI_MOCK_ANSWER 7u
#define GRACEUI_MOCK_REGISTER_TEXTURE 8u
#define GRACEUI_MOCK_REGISTER_FACE 9u
#define GRACEUI_MOCK_GLYPH_TABLE 10u
#define GRACEUI_MOCK_CREATE_PANEL 11u
#define GRACEUI_MOCK_SUBMIT 12u
#define GRACEUI_MOCK_SHOW_PANEL 13u
#define GRACEUI_MOCK_HIDE_PANEL 14u
#define GRACEUI_MOCK_REQUEST_INPUT 15u
#define GRACEUI_MOCK_RELEASE_INPUT 16u
#define GRACEUI_MOCK_REGISTER_HOTKEY 17u
#define GRACEUI_MOCK_NOTICE 18u
#define GRACEUI_MOCK_SET_WORLD_STATE 19u
#define GRACEUI_MOCK_LOG 20u
#define GRACEUI_MOCK_SET_CARET 21u          /* ABI 1.1 */
#define GRACEUI_MOCK_DESCRIBE_HOTKEY 22u    /* ABI 1.4 */
#define GRACEUI_MOCK_WAKE_EVENT 23u         /* ABI 1.5 */
#define GRACEUI_MOCK_SET_ON_PRESENT 24u     /* ABI 1.8 */
#define GRACEUI_MOCK_PAD_KEYBOARD 25u       /* ABI 1.10 */
#define GRACEUI_MOCK_SET_HOTKEY_ENABLED 26u /* ABI 1.11 */
#define GRACEUI_MOCK_ANSWER_TILE 27u        /* ABI 1.12 */
#define GRACEUI_MOCK_SET_PANEL_BOUNDS 28u   /* ABI 1.15 */
#define GRACEUI_MOCK_CREATE_WINDOW 29u      /* ABI 1.16 */
#define GRACEUI_MOCK_OPEN_WINDOW 30u        /* ABI 1.16 */
#define GRACEUI_MOCK_CAPTURE 31u            /* ABI 1.17 */
#define GRACEUI_MOCK_FORGET_PICTURES 32u    /* ABI 1.17 */
#define GRACEUI_MOCK_TAKE_CAPTURE 33u       /* ABI 1.18 */
#define GRACEUI_MOCK_SET_INPUT_WANTS 34u    /* ABI 1.19 */
#define GRACEUI_MOCK_SET_POINTER_SHAPE 35u  /* ABI 1.19 */
#define GRACEUI_MOCK_OPEN_PAGE 36u          /* ABI 1.20 */
#define GRACEUI_MOCK_BROWSER_VIEW 37u       /* ABI 1.22 */
#define GRACEUI_MOCK_STOP_SERVING 38u       /* ABI 1.22 */
#define GRACEUI_MOCK_SHOW_PICTURE 39u       /* ABI 1.23 */
#define GRACEUI_MOCK_ANSWER_FILE 40u        /* ABI 1.24 */
#define GRACEUI_MOCK_SET_PANEL_PLACE 41u    /* ABI 1.27 */
#define GRACEUI_MOCK_SET_PANEL_LIST 42u     /* ABI 1.27 */
#define GRACEUI_MOCK_SET_LIST_PICTURES 43u  /* ABI 1.28 */
#define GRACEUI_MOCK_TAP_LIST 44u           /* ABI 1.29 */
#define GRACEUI_MOCK_HOLD_BACK_PLAYER 45u   /* ABI 1.29 */
#define GRACEUI_MOCK_SET_POINTER_LIST 46u   /* ABI 1.31 */
#define GRACEUI_MOCK_SLOTS 47u

/* The GraceUI version it answers until graceui_mock_set_version or _set_minor: GRACEUI_MOCK_VERSION if the build defines
 * it (GraceUI's own build defines it as its version, for the library and its users alike), or else the GraceUI that
 * brought this header's GRACEUI_ABI1_MINOR. */

/* One call to the table, as the mock recorded it. */
typedef struct GraceUiMockCall {
  uint32_t slot;            /* GRACEUI_MOCK_* */
  GraceUiStatus status;     /* what the slot answered */
  GraceUiConsumer consumer; /* the handle the call named; connect's: the one it gave (0 if none) */
  uint64_t id;              /* the panel, texture, face or hotkey the call named or was given; answer's reply; notice's
                               key; log's level; set_world_state's flags; poll's event kind (0 for none) */
  uint64_t value;           /* submit: the list's vertex count; notice: its tone; register_hotkey: its key;
                               set_hotkey_enabled: enabled; request_input: its flags; connect: the mod's ABI minor */
  const char* text;         /* a copy of what the call carried, NUL-terminated ("" for nothing): connect's id, a
                               frame (publish, answer, register_pages' page data), a notice's or a log line's text, a
                               hotkey's action, a face's name */
  uint64_t text_length;
} GraceUiMockCall;

/* ---- The mock. */

/* A fresh mock: every call, connection, event and setting forgotten, its settings as each says below. */
void graceui_mock_reset(void);

/* Its table, as graceui_sys_find gives GraceUI's: valid until the process ends. */
const GraceUiApi1* graceui_mock_api(void);

/* GraceUI's version, as the table and connect answer it (above); connect answers GRACEUI_TOO_OLD to a mod whose floor
 * is above it. */
void graceui_mock_set_version(uint32_t version);

/* The ABI minor it serves (GRACEUI_ABI1_MINOR by default, at most that), as the GraceUI that brought it: the table's
 * size and abi_minor are that minor's, so GRACEUI_API1_COVERS is false for every later slot; its version becomes that
 * GraceUI's (graceui_mock_set_version after it overrides that); has_cap names that minor's caps alone, unless the test
 * named its own; and what the minor brought is not given (a pad chord before 1.3 is not read, hotkey_by before 1.7 is
 * 0). */
void graceui_mock_set_minor(uint32_t minor);

/* The caps has_cap names, separated by spaces; NULL for the default, every GRACEUI_CAP_* of the minor's but "wake",
 * since the mock has no wake event to give. */
void graceui_mock_set_caps(const char* caps);

/* connect answers GRACEUI_INACTIVE with this GRACEUI_INACTIVE_* reason and a handle, after which every slot answers
 * GRACEUI_INACTIVE but disconnect, and notice with GRACEUI_INACTIVE_ANTI_CHEAT alone, as GraceUI's notice-only mode
 * (D88); 0, the default, for an active GraceUI. */
void graceui_mock_set_inactive(uint32_t reason);

/* A process that called GraceUI_ServeOnly (ABI 1.22, D408), once `on`: has_cap names pages, tiles, world-state, wake
 * (never the mock's), log and browser-view alone, every slot of another cap answers GRACEUI_INACTIVE, and stop_serving
 * ends it, after which every slot answers GRACEUI_INACTIVE. 0, the default, for the game's. */
void graceui_mock_set_serve_only(uint32_t on);

/* What browser_view answers: the port (0, the default, for none), this PC's tabs connected, and how long since the last
 * one left (GRACEUI_NO_TAB_YET, the default, for none yet; 0 while one is connected). */
void graceui_mock_set_browser_view(uint32_t port, uint32_t tabs, uint64_t idle_ms);

/* The slot's next call answers `status` and does nothing else (a GRACEUI_FAULT, a full store, a GRACEUI_NOT_READY),
 * then the slot works again. */
void graceui_mock_fail_next(uint32_t slot, GraceUiStatus status);

/* What request_input answers while no mod holds input (GRACEUI_INPUT_GRANTED by default): GRACEUI_INPUT_REFUSED with
 * `holder` named (the menu is "graceui"), or GRACEUI_INPUT_NOT_NOW with `why` (a GRACEUI_NOT_NOW_*). Whatever this says,
 * a request for a panel not shown is not now (not ready); a mod holding input refuses every other mod's request, naming
 * it; and a world-state provider's danger, loading or game menu makes it not now, as GraceUI's. The holder ends with
 * release_input, its panel hidden, a provider's danger or loading, or its mod's disconnect, and its mod hears
 * GRACEUI_EVENT_INPUT_ENDED, with why, if it asked with GRACEUI_INPUT_EVENTS. */
void graceui_mock_set_input_answer(uint32_t answer, uint32_t why, const char* holder);

/* GraceUI's warm-up: with `table` given, glyph_table answers GRACEUI_OK and that table for every mod's face, and for
 * the soft edges of one registered with GRACEUI_FACE_EDGE (its glyphs the test's own, which must outlive the calls); for
 * the smaller sizes of one registered with GRACEUI_FACE_SMALLER it answers copies of it at 0.71, 0.5 and 0.35 of its
 * size, each measure in proportion, the mock's own until the next table or reset. And
 * register_face answers GRACEUI_TOO_LATE from now; NULL, the default, for before warm-up, when glyph_table is
 * GRACEUI_NOT_READY. */
void graceui_mock_set_glyph_table(const GraceUiGlyphTable* table);

/* ---- Events for a mod's poll, in the order queued, at most 256 waiting for each mod. Each answers 0 if not queued (the
 * handle names no connected mod, or its queue is full). An event is given to a poll whose GraceUiEvent can hold it, as
 * GraceUI gives it (a protocol frame to an event of GraceUI 0.2's size or more, a holder's or the display's to one of
 * ABI 1.1's or 1.2's); a smaller event's poll passes it by and it waits. Poll gives them in GraceUI's order: a
 * holder's first, then the display, then hotkeys and their changes, then a space's frames, each in the order queued. */

/* A hotkey's presses: `count` of them, 1 or more, by its key. Answers 1 if queued. */
int graceui_mock_push_hotkey(GraceUiConsumer consumer, uint32_t hotkey_id, uint32_t count);

/* The hotkey let go (ABI 1.27, D521): GRACEUI_EVENT_HOTKEY_RELEASED, given to a mod connected with ABI minor 27 or more.
 * Push its press first, as GraceUI tells of it first. Answers 1 if queued. */
int graceui_mock_release_hotkey(GraceUiConsumer consumer, uint32_t hotkey_id);

/* What the player does in the list of a panel that holds input (ABI 1.27, D520): `what` GRACEUI_LIST_ROW, _TAB or _BACK,
 * and `id` the row's or the tab's (NULL for back), queued as GRACEUI_EVENT_LIST. The mock does not look for the id among
 * the list's. Answers 1 if queued; 0 if the panel has no list, holds no input, or its holder did not ask with
 * GRACEUI_INPUT_EVENTS. A row or a tab may also be clicked in the list the mod named with set_pointer_list (ABI 1.31),
 * while another panel of its holds input with the mouse. */
int graceui_mock_choose(uint64_t panel_id, uint32_t what, const char* id);

/* A view's frame for the mod's space: GRACEUI_EVENT_WATCHED, _UNWATCHED or _COMMAND, `frame` its JSON, copied. Answers
 * a command's reply handle, which answer takes once; 1 for a watch or an unwatch; 0 if not queued. */
uint64_t graceui_mock_push_frame(GraceUiConsumer consumer, uint32_t kind, const char* frame);

/* A view's request for one of the space's map tiles (ABI 1.12, D298): GRACEUI_EVENT_TILE with its frame as GraceUI
 * writes it ({"v":1,"t":"tile","space","map","kind","rev","level","x","y"}, the space the mod's id), `kind` "image" or
 * "height". Answers its reply handle, which answer_tile takes once, held to the kind's length as GraceUI holds it; 0 if
 * not queued, or if the mod connected with an ABI minor below 12 (GraceUI never asks one) or the map's name is not one
 * the tile route takes. The mock does not hold the request to the map's levels: GraceUI has done that before a mod
 * hears of a tile. */
uint64_t graceui_mock_push_tile(GraceUiConsumer consumer, const char* map, const char* kind, uint32_t rev,
                                uint32_t level, uint32_t x, uint32_t y);

/* The tile request's 10 s pass, unanswered: its view has none for now, and the mod's next answer_tile is told
 * GRACEUI_TOO_LATE, and any after it GRACEUI_REFUSED. Answers 1 if it was a tile request still waiting. */
int graceui_mock_time_out_tile(uint64_t reply);

/* Any other event (a holder's key or character, the display, a hotkey's change), its fields copied up to `event->size`
 * bytes; its frame and file are not read. Answers 1 if queued. */
int graceui_mock_push_event(GraceUiConsumer consumer, const GraceUiEvent* event);

/* ---- What the mod did. A call's record, and the text it points to, hold until graceui_mock_reset. */

size_t graceui_mock_call_count(void);                     /* calls recorded, in order */
const GraceUiMockCall* graceui_mock_call(size_t index);   /* the index-th, NULL past the last */
size_t graceui_mock_count(uint32_t slot);                 /* calls to one slot */
const GraceUiMockCall* graceui_mock_last(uint32_t slot);  /* the last call to one slot, NULL if none */
const char* graceui_mock_answer_to(uint64_t reply);       /* the result frame the mod answered a command with, NULL if
                                                             it has not answered */
/* The file the mod answered a command with (ABI 1.24, D464): 1 with its name and its bytes (the mock's copies, held until
 * graceui_mock_reset) and their length; 0 if it has not answered it, or answered without one. The mock checks the file as
 * GraceUI does, but not that the page data's download_commands names the command. Any pointer may be NULL. */
int graceui_mock_file_answer(uint64_t reply, const char** name, const uint8_t** bytes, uint64_t* length);
/* The mod's answer to a tile request: 1 with its GRACEUI_TILE_* status, and with GRACEUI_TILE_BYTES its bytes (the
 * mock's copy, held until graceui_mock_reset) and their length, else NULL and 0; 0 if it has not answered it. */
int graceui_mock_tile_answer(uint64_t reply, uint32_t* status, const uint8_t** bytes, uint64_t* length);
GraceUiConsumer graceui_mock_input_holder(void);          /* the handle holding input, 0 if none */
/* The holder's pointer (ABI 1.19, D374): 1 with what it takes now (request_input's wants, then set_input_wants'), its
 * pointer's shape (set_pointer_shape's, the arrow at each grant), and where its pointer started in its panel (-1 for
 * each when the request named no GRACEUI_INPUT_POINTER_AT); 0 if no mod holds input. Any pointer may be NULL. */
int graceui_mock_input_pointer(uint32_t* wants, uint32_t* shape, float* x, float* y);
/* GraceUI's menu as open_page left it (ABI 1.20, D375): 1 with the page it opened on (copied into `page`, cut to
 * `capacity`; `page` may be NULL), 0 if no open_page was granted since graceui_mock_reset. */
int graceui_mock_menu_page(char* page, size_t capacity);
uint32_t graceui_mock_panel_shown(uint64_t panel_id);     /* 1 if the panel is shown, 0 if hidden or unknown */
/* The panel's bounds now, as create_panel or set_panel_bounds (ABI 1.15, D350) last gave them: 1 with them, 0 for an
 * unknown panel. */
int graceui_mock_panel_bounds(uint64_t panel_id, GraceUiPanelDesc* bounds);
/* Where the panel stands in the world (ABI 1.27, D519): 1 with the place it was last given, a late frame's let go as
 * GraceUI lets it go; 0 for a panel that lies on the display, or an unknown one. `place` may be NULL. */
int graceui_mock_panel_place(uint64_t panel_id, GraceUiPlace* place);
/* The list GraceUI draws on the panel (ABI 1.27, D520), as its mod last gave it, NUL-terminated; NULL for none. The mock
 * holds it to its length and to being an object, and reads no more of it: GraceUI itself refuses a list without a title, a
 * row without an id or a label, a text too long, and what else graceui.h says. */
const char* graceui_mock_panel_list(uint64_t panel_id);
uint32_t graceui_mock_hotkey_enabled(uint32_t hotkey_id); /* 1 if enabled (as registered), 0 if paused or unknown */
const char* graceui_mock_hotkey_opens(uint32_t hotkey_id); /* a page key's page (ABI 1.13, D306), else "" */

/* One frame of a panel's on_present callback, as GraceUI's present thread would call it: `list` zeroed but for its size
 * and command_size, then handed to the callback with `frame` (its panel set to `panel_id`; NULL for a frame of 1/60 s at
 * 1920 by 1080, at the panel's place). Answers GRACEUI_PRESENT_DRAW if the callback did and its list fits the room the
 * hook asked for and GraceUI's bounds, else GRACEUI_PRESENT_KEEP (GraceUI draws the submitted list then), and
 * GRACEUI_PRESENT_KEEP if the panel has no callback. Every slot called from inside the callback answers GRACEUI_REFUSED,
 * has_cap alone excepted, as GraceUI's do (D259). The list's arrays are the callback's own, valid until it is called
 * again. */
uint32_t graceui_mock_present(uint64_t panel_id, const GraceUiPresentFrame* frame, GraceUiDrawList* list);

/* ---- GraceUI's desktop (ABI 1.16, G46). create_window makes a panel the mock keeps as a window (closed, hidden);
 * open_window opens the desktop if it is closed (granted unless a mod's panel holds input, or as
 * graceui_mock_set_input_answer and a provider's danger, loading or game menu say), brings the window to the front with
 * the focus and queues GRACEUI_EVENT_WINDOW for its mod: opened (with its content's size) the first time, then focused;
 * the window that had the focus hears unfocused. hide_panel closes a window (why GRACEUI_WINDOW_BY_MOD), show_panel
 * and request_input refuse one, set_panel_bounds resizes it (resized, if open), and a provider's danger or loading
 * closes the desktop. A window's events go to a poll whose event is ABI 1.16's size, never a smaller one. */

#define GRACEUI_MOCK_WINDOW_KEY_MAX 64u

typedef struct GraceUiMockWindow {
  uint32_t open;     /* 1 while open */
  uint32_t focused;  /* 1 while it has the keyboard and the pad */
  float width;       /* its content's size now */
  float height;
} GraceUiMockWindow;

/* The player closes window `panel_id`: its close button (GRACEUI_WINDOW_BY_CLOSE_BUTTON) or Escape (_ESCAPE). Its mod
 * hears closed with why, and the window that last had the focus takes it. Answers 1 if it was open. */
int graceui_mock_close_window(uint64_t panel_id, uint32_t why);
/* The player clicks window `panel_id`, or the menu's ground (0): it takes the focus. Answers 1 if the desktop is open
 * and the window open. */
int graceui_mock_focus_window(uint64_t panel_id);
/* The player drags a resizable window's grip: its content's new size, held between its least and greatest; its mod
 * hears resized. Answers 1 if the size changed. */
int graceui_mock_resize_window(uint64_t panel_id, float width, float height);
/* The desktop closes: the menu key or the player's exit (GRACEUI_WINDOW_BY_DESKTOP), or danger (_DANGER). Every open
 * window closes, each mod told why; GraceUI's menu that open_page opened closes with it (ABI 1.20). */
void graceui_mock_close_desktop(uint32_t why);
uint32_t graceui_mock_desktop_open(void);  /* 1 while the desktop is open */
/* Window `panel_id`'s state: 1 with it, 0 for a panel that is not a window. */
int graceui_mock_window(uint64_t panel_id, GraceUiMockWindow* out);

/* ---- Pictures (ABI 1.17, D369). capture checks the request as GraceUI does (its flags, its key, its crop; a mod built
 * before ABI 1.17 refused) and keeps it waiting, answering a ticket, or GRACEUI_BUSY when three of the mod's are
 * waiting or ended and not yet polled; nothing is taken until the test ends it. forget_pictures deletes the mod's
 * pictures under its prefix from the mock's store and ends its waiting captures under it as failed. A capture's end
 * goes to a poll whose event is ABI 1.17's size, never a smaller one. */

/* The test ends capture `ticket` as GraceUI would, at a later frame: with GRACEUI_CAPTURE_OK its key's picture is in
 * the mod's store (replacing the key's), of `width` by `height`; with GRACEUI_CAPTURE_OVERLAID, _FAILED or _OFF it is
 * not. Its mod hears GRACEUI_EVENT_CAPTURED. Answers 1 if it was waiting. */
int graceui_mock_end_capture(uint64_t ticket, uint32_t status, uint32_t width, uint32_t height);
/* The captures of `consumer`'s waiting, oldest first: their tickets into `out`, at most `capacity`; answers how many
 * wait. */
uint32_t graceui_mock_captures_waiting(GraceUiConsumer consumer, uint64_t* out, uint32_t capacity);
/* 1 if `consumer`'s store holds a picture under `key`. */
int graceui_mock_has_picture(GraceUiConsumer consumer, const char* key);
/* How many pictures `consumer`'s store holds. */
uint32_t graceui_mock_pictures(GraceUiConsumer consumer);
/* ---- A capture's bytes (ABI 1.18, D373). capture with GRACEUI_CAPTURE_BYTES checks it as GraceUI does (a mod built
 * before ABI 1.18 refused; a side of 64 to 2,048, 0 for 1,280; no key) and keeps it waiting; the call's record holds
 * the side as its second number. Its bytes are held from its end until the mod takes them with take_capture, or it
 * disconnects; they count with the mod's three, as GraceUI's do. */
/* The test ends bytes capture `ticket` with GRACEUI_CAPTURE_OK, of `width` by `height`, its JPEG `bytes` (copied) held
 * for take_capture. Answers 1 if it was a waiting bytes capture. Its other ends go through graceui_mock_end_capture,
 * which refuses an ok end for a bytes capture. */
int graceui_mock_end_capture_bytes(uint64_t ticket, uint32_t width, uint32_t height, const uint8_t* bytes,
                                   uint64_t length);
/* Lets go every held capture's bytes, as GraceUI does 10 s after their ends; answers how many. */
uint32_t graceui_mock_expire_bytes(void);

/* ---- A kept picture in the mod's own panels (ABI 1.23, D434). show_picture checks its request as GraceUI does, gives
 * the mod its texture's id, the same for as long as it is connected, and answers its next poll: ready with the size, for
 * a picture of the mock's store captured with GRACEUI_CAPTURE_PANEL; not there for any other; off while its pictures are
 * off (below). forget_pictures of the picture shown tells gone. The event goes to a poll whose event is ABI 1.23's size,
 * never a smaller one. The call's record holds the texture and the side asked. */

/* A picture under `key` in `consumer`'s store with no capture, as one kept in an earlier session: of `width` by
 * `height`, and for its panels too when `panel` is not 0. Answers 1, or 0 for a key that is not valid. */
int graceui_mock_keep_picture(GraceUiConsumer consumer, const char* key, uint32_t width, uint32_t height, int panel);
/* The player's Pictures switch for `consumer` (GraceUI's Installed mods page): off, the picture it shows goes, and
 * show_picture tells off. On by default, and again when the mod connects. */
void graceui_mock_set_pictures_off(GraceUiConsumer consumer, int off);
/* The key of the picture `consumer`'s texture draws now, or an empty string. */
const char* graceui_mock_shown_picture(GraceUiConsumer consumer);

/* The player holds the right button down, or lets it go, over a holder that asked with GRACEUI_INPUT_LOOK (ABI 1.30,
 * D540): its mod hears GRACEUI_EVENT_LOOK, and every tap is answered GRACEUI_TAP_PLAYER meanwhile. Ends with the holder.
 * Answers 1, or 0 if no mod holds input, or its holder did not ask for it or has let the mouse go. */
int graceui_mock_look(int on);

/* ---- Taps for the game's own list (ABI 1.29, D530). tap_list checks its request as GraceUI does and answers
 * GRACEUI_TAP_NOT_ALLOWED until the test allows the mod (and for GRACEUI_TAP_TALK, ABI 1.30, unless the mod named the cap
 * "tap-talk"); then one tap is under way at a time, until the test ends it. The
 * mock has no game: which line is lit is the test's own to say. The call's record holds the key and the action. */

/* The player's switch for `consumer` (GraceUI's Installed mods page): off by default, and again when the mod connects. */
void graceui_mock_allow_taps(GraceUiConsumer consumer, int on);
/* Whether the player holds a key that reaches the game: tap_list answers GRACEUI_TAP_PLAYER meanwhile, unless the mod's
 * own input or hold_back_player keeps it from the game. */
void graceui_mock_player_holds_a_key(int held);
/* The tap under way, its key and its action (GRACEUI_TAP_*), and whose it is: its ticket, 0 for none. */
uint64_t graceui_mock_tap(uint32_t* action, uint32_t* key, GraceUiConsumer* consumer);
/* Ends the tap `ticket` with GRACEUI_TAP_END_*, told by its mod's next poll; a choice or a talk ends the holding back with it.
 * Answers 1 if it was under way. */
int graceui_mock_end_tap(uint64_t ticket, uint32_t how);
/* A page of goods (ABI 1.33, D556): the player's other switch, for a mod that names "tap-goods". Their press of a list's
 * button is graceui_mock_choose of a row that can be pressed, of a list whose own "press" says something: from then on
 * GRACEUI_TAP_ON_GOODS is taken, for two choices, until a tap ends early, the player holds a key that reaches the game,
 * danger or a load comes, or the test ends it, as GraceUI's 30 seconds do. Off, it ends a tap under way as well. */
void graceui_mock_allow_goods(GraceUiConsumer consumer, int on);
void graceui_mock_end_press(void);
/* Whose player is held back now (hold_back_player), 0 for none; and its 150 ms over. */
GraceUiConsumer graceui_mock_held_back(void);
void graceui_mock_end_hold_back(void);

#ifdef __cplusplus
}
#endif

#endif /* GRACEUI_MOCK_H */
