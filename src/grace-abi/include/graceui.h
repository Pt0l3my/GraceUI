/* SPDX-License-Identifier: MIT */
/*
 * graceui.h: GraceUI's public C ABI (D73, D109), the one way any mod reaches GraceUI (invariant 15). This header is the
 * ABI's source: graceui.dll is built from it, and its first form, ABI 1.0, is kept as src/grace-abi/baseline/
 * graceui-abi1-0.h, against which every later header may only grow (D132).
 *
 * ABI 1 is a preview until GraceUI 1.1 opens the framework to other mods (G18): until then a mod pins GraceUI by its
 * release.
 *
 * The rules (D73). Plain C, x64 only, default packing. Every struct a mod passes starts with its size: set it to sizeof.
 * GraceUI reads the smaller of the two sizes, takes the rest as zero, and refuses a struct smaller than this header's
 * first form of it; of a struct it fills, it writes the smaller of the two sizes. Strings are UTF-8 with a length (no
 * NUL needed) and are copied before the call returns. Nothing is freed across the boundary, and no call throws: every
 * slot answers a status.
 *
 * Finding GraceUI (D70): from a thread of the mod's own, never in DllMain; graceui_sys.h does it. GraceUI_RequestApi(1)
 * then answers ABI 1's table, GraceUiApi1, or null.
 *
 * The compatibility rule (D74), the only one: a mod works with every GraceUI of the ABI major it was built for whose
 * version is at least the floor it names in connect. It calls a slot only if the table's size covers it
 * (GRACEUI_API1_COVERS) and uses a feature only if has_cap names it; a later minor only appends. A new major is a new
 * table from the same export.
 */
#ifndef GRACEUI_H
#define GRACEUI_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(GRACEUI_BUILDING_DLL)
#define GRACEUI_API __declspec(dllexport)
#elif defined(_WIN32)
#define GRACEUI_API __declspec(dllimport)
#else
#define GRACEUI_API
#endif

/* GraceUI's version as three numbers packed in one: major (10 bits), minor (10 bits) and patch (12 bits). The macros
 * work in unsigned arithmetic without a cast, so C++ code built with -Wold-style-cast may use them too. */
#define GRACEUI_VERSION_PACK(major, minor, patch) \
  (((0u + (major)) << 22) | ((0u + (minor)) << 12) | (0u + (patch)))
#define GRACEUI_VERSION_MAJOR(v) ((0u + (v)) >> 22)
#define GRACEUI_VERSION_MINOR(v) (((0u + (v)) >> 12) & 0x3FFu)
#define GRACEUI_VERSION_PATCH(v) ((0u + (v)) & 0xFFFu)

/* The ABI major this header describes, and its minor: the number of the newest appends (0: the first table). */
#define GRACEUI_ABI_MAJOR 1u
#define GRACEUI_ABI1_MINOR 33u /* 1: a holder's events and set_caret (GraceUI 0.2.1, D176); 2: the display and scaled
                                 faces (GraceUI 0.2.2, D180); 3: pad chords (GraceUI 0.2.14, D204); 4: a hotkey's
                                 binding as the player set it (GraceUI 0.2.16, D210); 5: a wait handle for the mod's
                                 events (GraceUI 0.2.17, D212); 6: an uploaded file with its command (GraceUI 0.2.26,
                                 D226); 7: what pressed a hotkey, its key or its pad chord (GraceUI 0.2.38, D243); 8: a
                                 panel's drawing each frame, on the present thread (GraceUI 0.2.52, D259); 9: Plain
                                 text, at connect and with the display (GraceUI 0.2.61, D268); 10: Steam's floating
                                 keyboard for the holder's field (GraceUI 0.2.69, D276); 11: a mod's own hotkey paused
                                 and resumed (GraceUI 0.2.72, D280); 12: a map's tiles, asked of the space and answered
                                 by it (GraceUI 0.2.83, D298); 13: a page key, a hotkey that opens a page of the mod's
                                 space (GraceUI 0.2.87, D306); 14: a mod's lines in GraceUI's log (GraceUI 0.2.100,
                                 D323); 15: a panel moved or resized in place (GraceUI 0.2.126, D350); 16: windows in
                                 GraceUI's desktop (GraceUI 0.2.129, G46); 17: pictures, captures of the game's frame
                                 kept in GraceUI's store (GraceUI 0.2.136, D369); 18: a capture's bytes, handed to
                                 the mod that asked it (GraceUI 0.2.138, D373); 19: the holder's pointer: where it
                                 starts, the mouse dropped and taken back, and its shape (GraceUI 0.2.139, D374); 20:
                                 a mod's own page opened in GraceUI's menu by the mod (GraceUI 0.2.140, D375); 21: the
                                 menu key's name in a notice (GraceUI 0.2.147, D393); 22: the browser view served with
                                 no game, its state and its stop (GraceUI 0.2.152, D408); 23: one of the mod's kept
                                 pictures in its own panels (GraceUI 0.2.161, D434); 24: a file with a command's
                                 answer, for the browser to save (GraceUI 0.2.171, D464); 25: a face's soft edges
                                 (GraceUI 0.2.181, D491); 26: a face's pairs of glyphs that need room between them
                                 (GraceUI 0.2.182, D493); 27: a panel that stands in the game's world, a list GraceUI
                                 draws on a mod's panel, and a hotkey's release (GraceUI 0.2.194, G54); 28: a list as
                                 a grid of pictures (GraceUI 0.2.195, G55); 29: the game's own list answered for the
                                 player, by a mod they allow it (GraceUI 0.2.198, G56); 30: a standing panel of a
                                 fixed size in the world, the camera turned while a panel holds the mouse, a list's
                                 button, and a fourth tap (GraceUI 0.2.201, D539 to D542); 31: a face in smaller sizes
                                 too, and goods in sorts (GraceUI 0.2.203, D547, D548); 32: what stands before a
                                 screen in the world (GraceUI 0.2.204, D551); 33: taps on a page of goods, by the
                                 player's own press (GraceUI 0.2.206, D556) */

/*
 * GraceUI's own version (GRACEUI_VERSION_PACK). Needs no start: callable from any thread, at any time after the DLL is
 * loaded, and it starts nothing.
 */
GRACEUI_API uint32_t GraceUI_Version(void);

/*
 * The table of ABI major `major` (a const GraceUiApi1* for 1), or null. The first call in the process takes GraceUI's
 * single-instance mutex and, in the copy that takes it, runs the anti-cheat check and starts the host: a short-lived
 * thread that waits for the game's window and installs the overlay's hooks (D71, D72, D133). A second copy of GraceUI
 * loaded from another folder starts nothing and answers null to every call, its first included (invariant 18). Never
 * call it from DllMain.
 */
GRACEUI_API const void* GraceUI_RequestApi(uint32_t major);

/*
 * For a program that is not the game (a mod's dashboard while the game is closed): this process's GraceUI serves the
 * browser view and nothing else. Called before the process's first GraceUI_RequestApi: GRACEUI_OK, again too;
 * GRACEUI_TOO_LATE after it; GRACEUI_REFUSED in the game's own process, whichever way it was started. It starts
 * nothing: the first GraceUI_RequestApi does, with the anti-cheat check as ever, and then no window is waited for,
 * nothing is hooked or drawn, and no input is taken. connect answers GRACEUI_OK; has_cap names GRACEUI_CAP_PAGES,
 * _TILES, _WORLD_STATE, _WAKE, _LOG and _BROWSER_VIEW alone; every slot of another cap answers GRACEUI_INACTIVE, notice
 * among them. The browser view is served for a space that asks for it on this PC alone, whether or not the player
 * switched it off or let other devices in for the game. End it with stop_serving. Since GraceUI 0.2.152 (ABI 1.22,
 * D408); find it with GetProcAddress, for an older GraceUI has no such export.
 */
GRACEUI_API uint32_t GraceUI_ServeOnly(void);

/* The exports' types, for GetProcAddress. */
typedef uint32_t (*GraceUiVersionFn)(void);
typedef const void* (*GraceUiRequestApiFn)(uint32_t major);
typedef uint32_t (*GraceUiServeOnlyFn)(void);

/* ---- Statuses: what every slot answers. */

typedef uint32_t GraceUiStatus;

#define GRACEUI_OK 0u
#define GRACEUI_TOO_OLD 1u       /* connect: this GraceUI is older than the mod's floor; the answer names both versions */
#define GRACEUI_DUPLICATE_ID 2u  /* connect: a connected mod has this id already */
#define GRACEUI_INACTIVE 3u      /* GraceUI is inactive for this session (connect's answer says why): calls do nothing,
                                    but notice, in the anti-cheat's notice-only mode (D88) */
#define GRACEUI_REFUSED 4u       /* an argument failed its check (connect's answer says which); nothing was done */
#define GRACEUI_NOT_CONNECTED 5u /* the handle names no connected mod */
#define GRACEUI_NOT_YET 6u       /* the slot is declared, but this GraceUI does not provide it yet (has_cap) */
#define GRACEUI_FULL 7u          /* a bounded store has no room: this mod's notices, panels, textures or faces, or the
                                    session's */
#define GRACEUI_FAULT 8u         /* a fault inside GraceUI: nothing was done, and GraceUI's log has a line (D110) */
#define GRACEUI_NOT_READY 9u     /* not yet possible in this session: ask again later (glyph_table before the shared
                                    atlas is baked at the overlay's warm-up) */
#define GRACEUI_TOO_LATE 10u     /* past its time: a texture after the mod's registration window (its first submit),
                                    a face after warm-up */
#define GRACEUI_UNBOUND 11u      /* register_hotkey: the hotkey is registered, with its id, but its default is taken (by
                                    another hotkey or the menu key) or it has none: it fires nothing until the player
                                    binds it (D164) */
#define GRACEUI_UNAVAILABLE 12u  /* pad_keyboard: this game has no Steam floating keyboard to show now (Steam's library
                                    or its exports missing, Steam not started, or Steam declining: it opens on a Steam
                                    Deck or in Big Picture); GraceUI's log says which (ABI 1.10, D276) */
#define GRACEUI_BUSY 13u         /* capture: three of the mod's captures are waiting, in flight or not yet told; ask
                                    again after its next GRACEUI_EVENT_CAPTURED (ABI 1.17, D369) */

/* Why connect answered GRACEUI_INACTIVE. */
#define GRACEUI_INACTIVE_ANTI_CHEAT 1u  /* an anti-cheat was found before GraceUI hooked: notices only (D88) */
#define GRACEUI_INACTIVE_HOST_FAILED 2u /* the overlay could not start (no game window, a hook refused) */
#define GRACEUI_INACTIVE_RENDER_DEAD 3u /* the overlay turned itself off after a fault: nothing more is drawn */
#define GRACEUI_INACTIVE_STOPPED 4u     /* stop_serving ended it, in a process that is not the game (1.22, D408) */

/* Why connect answered GRACEUI_REFUSED. */
#define GRACEUI_REFUSED_ARGUMENT 1u /* a null pointer, or a struct smaller than its first size */
#define GRACEUI_REFUSED_ID 2u       /* the id is not 3 to 32 of a-z, 0-9 and '-' */
#define GRACEUI_REFUSED_NAME 3u     /* the display name is empty, longer than 64 bytes, or not UTF-8 text */
#define GRACEUI_REFUSED_CAPS 4u     /* the caps are longer than 256 bytes, or not cap names separated by spaces */
#define GRACEUI_REFUSED_TOO_MANY 5u /* GRACEUI_MODS_MAX mods are connected */

/* ---- Limits. */

#define GRACEUI_MODS_MAX 32u           /* mods connected at once */
#define GRACEUI_ID_MAX 32u             /* bytes of a mod's id */
#define GRACEUI_NAME_MAX 64u           /* bytes of a display name */
#define GRACEUI_CAPS_MAX 256u          /* bytes of a mod's caps */
#define GRACEUI_NOTICE_TEXT_MAX 512u   /* bytes of a notice's text */
#define GRACEUI_NOTICES_PER_MOD 4u     /* a mod's notices showing at once */
#define GRACEUI_PANELS_MAX 64u         /* panels in the session (EST) */
#define GRACEUI_PANELS_PER_MOD 16u     /* a mod's panels (EST: EldenNet's surfaces are eight or more) */
#define GRACEUI_TEXTURES_MAX 64u       /* textures in the session (EST) */
#define GRACEUI_TEXTURES_PER_MOD 8u    /* a mod's textures (EST) */
#define GRACEUI_TEXTURE_BYTES_PER_MOD 8388608u /* a mod's textures' pixels, 4 bytes each (EST: 8 MiB) */
#define GRACEUI_TEXTURE_SIDE_MAX 4096u /* a texture's width and height */
#define GRACEUI_FACES_PER_MOD 2u       /* a mod's faces in the shared atlas (EST), but EldenNet's: */
#define GRACEUI_FACES_ELDENNET 8u      /* the mod whose id is "eldennet": its surfaces' faces (EST; D80, D139) */
#define GRACEUI_FACES_ALL_MODS 24u     /* every mod's faces together, after which register_face answers full (EST) */
#define GRACEUI_FACE_BYTES_MAX 4194304u /* a face's font file (EST: 4 MiB) */
#define GRACEUI_FACE_RANGES_MAX 64u    /* a face's code-point ranges */
#define GRACEUI_DRAW_VERTEX_BYTES_MAX 262144u /* a submission's vertices (D76, EST: 256 KiB, 13,107 vertices) */
#define GRACEUI_DRAW_INDEX_BYTES_MAX 262144u  /* a submission's indices (EST: 256 KiB) */
#define GRACEUI_DRAW_COMMANDS_MAX 64u  /* a submission's commands (D76, EST) */
#define GRACEUI_DRAW_COMMAND_SIZE_MAX 256u /* a submission's command stride, in bytes (EST): a larger one is refused */
#define GRACEUI_HOTKEYS_PER_MOD 8u     /* a mod's hotkeys (EST) */
#define GRACEUI_HOTKEYS_MAX 64u        /* hotkeys in the session (EST) */
#define GRACEUI_PRESENT_HOOKS_PER_MOD 4u /* a mod's panels drawn each frame by set_on_present (ABI 1.8, D259; EST) */
#define GRACEUI_PRESENT_HOOKS_MAX 8u     /* ... and in the session (EST) */
#define GRACEUI_PRESENT_BUDGET_US 500u   /* a mod's on_present callbacks together, each frame (D71, EST: 0.5 ms) */
#define GRACEUI_PRESENT_OVER_FRAMES 120u /* frames running over that budget before they are suspended (D71) */

/* ---- Capabilities: the features has_cap names. */

#define GRACEUI_CAP_NOTICES "notices" /* notice: since GraceUI 0.1 */
#define GRACEUI_CAP_PANELS "panels"   /* create_panel, submit, show_panel, hide_panel: since GraceUI 0.1 */
#define GRACEUI_CAP_TEXTURES "textures" /* register_texture: since GraceUI 0.1 */
#define GRACEUI_CAP_FACES "faces"     /* register_face, glyph_table: since GraceUI 0.1 */
#define GRACEUI_CAP_INPUT "input"     /* request_input, release_input: since GraceUI 0.1 */
#define GRACEUI_CAP_WORLD_STATE "world-state" /* set_world_state: since GraceUI 0.1 */
#define GRACEUI_CAP_HOTKEYS "hotkeys" /* register_hotkey, and poll's hotkey events: since GraceUI 0.1 (D155) */
#define GRACEUI_CAP_PAGES "pages"     /* register_pages, publish, answer, and poll's protocol events: since 0.2 (D169) */
#define GRACEUI_CAP_HOLDER_EVENTS "holder-events" /* GRACEUI_INPUT_EVENTS, poll's holder events, set_caret: since
                                                    0.2.1, ABI 1.1 (D176) */
#define GRACEUI_CAP_DISPLAY "display" /* connect's display fields, GRACEUI_EVENT_DISPLAY, GRACEUI_FACE_SCALED: since 0.2.2,
                                        ABI 1.2 (D180) */
#define GRACEUI_CAP_PAD_CHORDS "pad-chords" /* register_hotkey's pad_chord: since 0.2.14, ABI 1.3 (D204) */
#define GRACEUI_CAP_HOTKEY_BINDINGS "hotkey-bindings" /* describe_hotkey, GRACEUI_EVENT_HOTKEY_CHANGED: since 0.2.16, ABI
                                                        1.4 (D210) */
#define GRACEUI_CAP_WAKE "wake" /* wake_event: since 0.2.17, ABI 1.5 (D212) */
#define GRACEUI_CAP_HOTKEY_BY "hotkey-by" /* GraceUiEvent.hotkey_by: since 0.2.38, ABI 1.7 (D243) */
#define GRACEUI_CAP_ON_PRESENT "on-present" /* set_on_present: since 0.2.52, ABI 1.8 (D259) */
#define GRACEUI_CAP_PLAIN_TEXT "plain-text" /* connect's and GRACEUI_EVENT_DISPLAY's plain_text: since 0.2.61, ABI 1.9
                                               (D268) */
#define GRACEUI_CAP_PAD_KEYBOARD "pad-keyboard" /* pad_keyboard: since 0.2.69, ABI 1.10 (D276) */
#define GRACEUI_CAP_HOTKEY_PAUSE "hotkey-pause" /* set_hotkey_enabled: since 0.2.72, ABI 1.11 (D280) */
#define GRACEUI_CAP_TILES "tiles"     /* GRACEUI_EVENT_TILE, answer_tile: since 0.2.83, ABI 1.12 (D298) */
#define GRACEUI_CAP_PAGE_KEYS "page-keys" /* GraceUiHotkeyDesc.opens: since 0.2.87, ABI 1.13 (D306) */
#define GRACEUI_CAP_LOG "log"         /* log: since 0.2.100, ABI 1.14 (D323) */
#define GRACEUI_CAP_PANEL_BOUNDS "panel-bounds" /* set_panel_bounds: since 0.2.126, ABI 1.15 (D350) */
#define GRACEUI_CAP_WINDOWS "windows" /* create_window, open_window and the window events: since 0.2.129, ABI 1.16
                                         (G46) */
#define GRACEUI_CAP_PICTURES "pictures" /* capture, forget_pictures and GRACEUI_EVENT_CAPTURED: since 0.2.136, ABI 1.17
                                           (D369) */
#define GRACEUI_CAP_PICTURE_BYTES "picture-bytes" /* GRACEUI_CAPTURE_BYTES and take_capture: since 0.2.138, ABI
                                                      1.18 (D373) */
#define GRACEUI_CAP_POINTER "pointer" /* GRACEUI_INPUT_POINTER_AT, set_input_wants and set_pointer_shape: since
                                         0.2.139, ABI 1.19 (D374) */
#define GRACEUI_CAP_OPEN_PAGE "open-page" /* open_page and GRACEUI_CLOSED_OPEN_PAGE: since 0.2.140, ABI 1.20 (D375) */
#define GRACEUI_CAP_NOTICE_KEYS "notice-keys" /* {menu_key} in a notice's text: since 0.2.147, ABI 1.21 (D393) */
#define GRACEUI_CAP_BROWSER_VIEW "browser-view" /* browser_view and stop_serving: since 0.2.152, ABI 1.22 (D408) */
#define GRACEUI_CAP_PANEL_PICTURE "panel-picture" /* GRACEUI_CAPTURE_PANEL, show_picture and GRACEUI_EVENT_PICTURE: since
                                                     0.2.161, ABI 1.23 (D434) */
#define GRACEUI_CAP_FILES "files"     /* answer_file: since 0.2.171, ABI 1.24 (D464) */
#define GRACEUI_CAP_FACE_EDGES "face-edges" /* GRACEUI_FACE_EDGE and GRACEUI_FACE_EDGES_OF: since 0.2.181, ABI 1.25
                                               (D491) */
#define GRACEUI_CAP_GLYPH_PAIRS "glyph-pairs" /* a glyph table's pairs: since 0.2.182, ABI 1.26 (D493) */
#define GRACEUI_CAP_WORLD_PANELS "world-panels" /* set_panel_place: since 0.2.194, ABI 1.27 (D519) */
#define GRACEUI_CAP_LIST_PANELS "list-panels" /* set_panel_list and GRACEUI_EVENT_LIST: since 0.2.194, ABI 1.27
                                                 (D520) */
#define GRACEUI_CAP_HOTKEY_RELEASE "hotkey-release" /* GRACEUI_EVENT_HOTKEY_RELEASED: since 0.2.194, ABI 1.27
                                                       (D521) */
#define GRACEUI_CAP_LIST_PICTURES "list-pictures" /* set_list_pictures, and a list's "layout": "grid": since 0.2.195,
                                                     ABI 1.28 (D524) */
#define GRACEUI_CAP_LIST_TAPS "list-taps" /* tap_list and hold_back_player: since 0.2.198, ABI 1.29 (D530) */
#define GRACEUI_CAP_WORLD_OBJECT "world-object" /* GraceUiPlace.object_size: since 0.2.201, ABI 1.30 (D539) */
#define GRACEUI_CAP_INPUT_LOOK "input-look" /* GRACEUI_INPUT_LOOK and GRACEUI_EVENT_LOOK: since 0.2.201, ABI 1.30
                                               (D540) */
#define GRACEUI_CAP_LIST_PRESS "list-press" /* a list's "press", its button in the foot: since 0.2.201, ABI 1.30
                                               (D541) */
#define GRACEUI_CAP_TAP_TALK "tap-talk" /* GRACEUI_TAP_TALK: since 0.2.201, ABI 1.30 (D542) */
#define GRACEUI_CAP_TAP_GOODS "tap-goods" /* GRACEUI_TAP_ON_GOODS, and the taps for it alone, GRACEUI_TAP_LEFT to
                                             GRACEUI_TAP_NEXT_KIND: since 0.2.206, ABI 1.33 (D556) */
#define GRACEUI_CAP_LIST_APART "list-apart" /* a grid's row with "apart", which begins a sort: since 0.2.203, ABI 1.31
                                               (D547) */
#define GRACEUI_CAP_POINTER_LIST "pointer-list" /* set_pointer_list: since 0.2.203, ABI 1.31 (D549) */
#define GRACEUI_CAP_WORLD_FRONT "world-front" /* GraceUiPlace.front: since 0.2.204, ABI 1.32 (D551) */
#define GRACEUI_CAP_FACE_SIZES "face-sizes" /* GRACEUI_FACE_SMALLER and GRACEUI_FACE_SMALLER_OF: since 0.2.203, ABI 1.31
                                               (D548) */

/* A connected mod's handle, which every slot after connect takes; 0 is none. */
typedef uint64_t GraceUiConsumer;

/* ---- connect (D73). */

typedef struct GraceUiConnectRequest {
  uint32_t size;          /* sizeof(GraceUiConnectRequest) */
  uint32_t abi_minor;     /* GRACEUI_ABI1_MINOR as the mod was built */
  uint32_t version;       /* the mod's own version, GRACEUI_VERSION_PACK */
  uint32_t floor;         /* the oldest GraceUI it works with, GRACEUI_VERSION_PACK; 0 for any */
  const char* id;         /* 3 to 32 of a-z, 0-9 and '-', unique among the mods connected */
  uint64_t id_length;
  const char* name;       /* its display name, which players see: 1 to 64 bytes of UTF-8 */
  uint64_t name_length;
  const char* caps;       /* the GraceUI features it uses: cap names separated by spaces, or empty */
  uint64_t caps_length;
} GraceUiConnectRequest;

typedef struct GraceUiConnectAnswer {
  uint32_t size;             /* set by the caller to sizeof(GraceUiConnectAnswer) */
  GraceUiStatus status;      /* what connect answered: GRACEUI_OK, _TOO_OLD, _DUPLICATE_ID, _INACTIVE or _REFUSED */
  uint32_t reason;           /* with GRACEUI_INACTIVE a GRACEUI_INACTIVE_*, with GRACEUI_REFUSED a GRACEUI_REFUSED_* */
  uint32_t graceui_version;  /* this GraceUI's version */
  uint32_t floor;            /* with GRACEUI_TOO_OLD: the version the mod needs */
  uint32_t abi_minor;        /* the ABI minor this GraceUI serves */
  GraceUiConsumer consumer;  /* with GRACEUI_OK or GRACEUI_INACTIVE: the mod's handle; else 0 */
  /* From ABI 1.2 (D180): the display as it stands at connect (a mod sizes its faces for the registration window). */
  float ui_scale;            /* GraceUI's ui.scale (Menu size): the player's, kept from the last session, or its default */
  float ui_scale_default;    /* its default: a mod's content scale is (H / 1080) x ui_scale / ui_scale_default */
  uint32_t display_width;    /* the back buffer's size; 0 until the game's swap chain is bound (often so at connect) */
  uint32_t display_height;
  /* From ABI 1.9 (D268): GraceUI's Plain text (ui.menu.plain_text), as ui_scale is: the player's, kept from the last
   * session, or its default. 1: the player wants prose and titles in a plain sans face (GraceUI's own fonts\
   * NotoSans-Regular.ttf and NotoSans-SemiBold.ttf, which a mod may register as faces of its own); 0: not. A GraceUI
   * without has_cap("plain-text") leaves it as the mod set it: zero it before connect, or check the cap. */
  uint32_t plain_text;
  uint32_t reserved19;       /* 0 */
} GraceUiConnectAnswer;

/* ---- notice: a short text GraceUI shows above everything else (the notice layer, D76), in game.
 *
 * Since ABI 1.21 (D393, GRACEUI_CAP_NOTICE_KEYS) each {menu_key} in the text is drawn as the name of the key that opens
 * GraceUI's menu, F5 unless the player chose another, as it is while the notice shows: "Press {menu_key} to begin."
 * An older GraceUI draws the text as it is written, so check has_cap first. */

#define GRACEUI_TONE_NORMAL 0u  /* a gold accent */
#define GRACEUI_TONE_WARNING 1u /* ember */
#define GRACEUI_TONE_DANGER 2u  /* rot */

typedef struct GraceUiNotice {
  uint32_t size;         /* sizeof(GraceUiNotice) */
  uint32_t tone;         /* GRACEUI_TONE_* */
  uint32_t key;          /* 0: a new notice. Otherwise the mod's own key: a notice with the key of one showing replaces
                            it in place, and one with an empty text withdraws it */
  uint32_t duration_ms;  /* how long it shows, from the call; 0 until it is replaced or withdrawn (a banner) */
  const char* text;      /* 1 to GRACEUI_NOTICE_TEXT_MAX bytes of UTF-8; empty, with a key, to withdraw */
  uint64_t text_length;
} GraceUiNotice;

/* ---- Textures, faces and glyphs (D76, D80): registered once, in the mod's registration window.
 *
 * A texture is registered from the mod's connect until its first submit (its registration window), within its budget
 * (GRACEUI_TEXTURES_PER_MOD, GRACEUI_TEXTURE_BYTES_PER_MOD): its pixels are copied before the call returns, and GraceUI
 * uploads it once, at the overlay's warm-up or, for a mod that comes later, at its next frame; a command that names it
 * is drawn once it is on the GPU. A face joins the one shared atlas, which GraceUI bakes once at warm-up and never
 * grows: register_face is taken only before warm-up (GRACEUI_TOO_LATE after it). glyph_table then gives any face's
 * glyphs, GraceUI's own among them (face 1: the notices' face), for a mod to lay out its own text in its draw lists. */

#define GRACEUI_TEXTURE_RGBA8 1u /* four bytes a pixel, R first, straight alpha */

typedef struct GraceUiTextureDesc {
  uint32_t size;
  uint32_t format;     /* GRACEUI_TEXTURE_RGBA8 */
  uint32_t width;
  uint32_t height;
  uint32_t row_bytes;  /* from one row's start to the next's: at least width * 4 */
  uint32_t reserved;   /* 0 */
  const void* pixels;  /* copied before the call returns */
} GraceUiTextureDesc;

typedef struct GraceUiFaceDesc {
  uint32_t size;
  uint32_t pixel_height;   /* the face's size at a scale of 1 */
  const void* data;        /* a TrueType or OpenType font file, copied before the call returns */
  uint64_t data_length;
  const uint32_t* ranges;  /* the code points to bake, as pairs of first and last; null for GraceUI's default */
  uint64_t range_count;    /* pairs */
  /* From ABI 1.2 (D180). */
  uint32_t flags;          /* GRACEUI_FACE_* */
  uint32_t reserved;       /* 0 */
} GraceUiFaceDesc;

/* A scaled face: baked at warm-up at pixel_height x the content scale, (H / 1080) x ui.scale / its default, rounded to a
 * whole pixel (6 to 128 px),
 * so a mod designs at 1080 lines and the default Menu size and need not know the display when it registers. Its glyph
 * table gives the size it was baked at; GRACEUI_EVENT_DISPLAY's faces_scale says the scale. The atlas is baked once
 * (invariant 11): after a later change of the display or of ui.scale, the mod draws its glyphs scaled by
 * content_scale / faces_scale, a little soft, until the next session. Without the flag a face is baked at pixel_height. */
#define GRACEUI_FACE_SCALED 1u

/* A face with soft edges (ABI 1.25, D491), for text over the game, whose ground may be any colour: each glyph has a
 * second quad, whole on the letter and at its outline, fading evenly to nothing at 0.16 of the pixel height. Its glyph
 * table is glyph_table's answer for GRACEUI_FACE_EDGES_OF(face_id): the same code points, advances, pixel height and
 * ascent, in the same atlas and generation, each quad larger than the glyph's own by the edge. Draw the whole text with
 * it first, in black at an alpha of about 0.8, then again from the same pens with the face itself, in its ink: two
 * quads a glyph, with no steps as moved copies of the text have. It counts as no face of its own; glyph_table refuses
 * it for a face registered without the flag, and for one whose edges found no room in the atlas: draw a shadow then.
 * An older GraceUI refuses the flag: ask has_cap(GRACEUI_CAP_FACE_EDGES) first. */
#define GRACEUI_FACE_EDGE 2u
#define GRACEUI_FACE_EDGES_OF(face_id) ((0u + (face_id)) | 0x80000000u)

/* A face in smaller sizes too (ABI 1.31, D548), for words drawn at more than one size, such as a box whose size the
 * player sets. A face drawn at less than about 0.7 of the size it was baked at loses strokes: whole rows of its glyphs
 * fall between two of the display's. With this flag it is baked at about 0.71, 0.5 and 0.35 of its size as well, and
 * glyph_table answers for each by GRACEUI_FACE_SMALLER_OF(face_id, step), step 1 to 3. Each has the face's own code
 * points, and its advances, ascent and pairs in proportion to its pixel_height: lay the words out once, and draw each
 * run from the table whose pixel_height is nearest to the size it is drawn at, scaled by that size / pixel_height. They
 * have no soft edges (GRACEUI_FACE_EDGE is for the face itself) and count as no faces of their own. Where the atlas is
 * full they are the first to be left out: glyph_table then refuses them, and the face itself is drawn smaller, as
 * before. An older GraceUI refuses the flag: ask has_cap(GRACEUI_CAP_FACE_SIZES) first. */
#define GRACEUI_FACE_SMALLER 4u
#define GRACEUI_FACE_SMALLER_OF(face_id, step) ((0u + (face_id)) | ((0u + (step)) << 28))

typedef struct GraceUiGlyph {
  uint32_t code_point;
  float advance;
  float x0, y0, x1, y1;  /* the glyph's quad from the pen's position, in pixels */
  float u0, v0, u1, v1;  /* its place in the atlas */
} GraceUiGlyph;

/* Two glyphs whose ink would touch or cross, one after the other, by their advances alone (ABI 1.26, D493): a serif's f
 * reaches past its own advance, into the sign or the letter after it. GraceUI measures them as it bakes the face.
 * Between `first` and `second` add `room` to the pen, less the tracking the text already has, and never less than
 * nothing. Where `joined` is not 0 it is the font's own glyph for both (fi, fl), in the same table: draw it in place of
 * the two, unless the text has tracking. */
typedef struct GraceUiPair {
  uint32_t first;   /* code points */
  uint32_t second;
  float room;       /* in pixels at the table's pixel_height: 0 only for a pair that is there to be joined */
  uint32_t joined;  /* a code point, or 0 */
} GraceUiPair;

typedef struct GraceUiGlyphTable {
  uint32_t size;               /* set by the caller to sizeof(GraceUiGlyphTable) */
  uint32_t generation;         /* the shared atlas's generation: a draw list built from this table names it */
  uint32_t face_id;
  uint32_t glyph_count;
  float pixel_height;
  float ascent;
  float descent;
  float line_gap;
  uint64_t atlas;              /* the atlas's texture id, for draw commands */
  const GraceUiGlyph* glyphs;  /* GraceUI's, read-only, sorted by code point: valid while `generation` is current */
  /* From ABI 1.26 (D493). */
  uint32_t pair_count;
  uint32_t reserved;           /* 0 */
  const GraceUiPair* pairs;    /* GraceUI's as the glyphs are, sorted by `first`, then by `second`; null with none */
} GraceUiGlyphTable;
/* A glyph's quad is measured from the pen at the top of the line, as Dear ImGui's are: a line's baseline is at the pen's
 * y plus `ascent`; `descent` is below the baseline, negative as fonts give it; the next line is `pixel_height` below.
 * In GraceUI 0.1 the atlas is never rebuilt, so a table stays valid for the session. */

/* ---- Panels and draw lists (D76).
 *
 * A panel is a rectangle of the display a mod draws itself, on a layer, hidden until show_panel. Its draw lists are in
 * the panel's own pixels, its top-left corner at 0,0, whatever its place on the display: GraceUI moves them where the
 * anchor puts the panel, and every clip rectangle must lie within the panel's width and height, so nothing is drawn
 * outside it. submit copies the list before it returns and checks it (counts, each command's ranges, every index
 * within its command's own vertices, clip rectangles, texture ids, the atlas's generation, the size bounds); a list
 * that fails is refused (GRACEUI_REFUSED), logged once, and the panel keeps its last list. */

#define GRACEUI_LAYER_HUD 1u    /* the layers a mod's panel takes: hud < panel < (GraceUI's menu) < modal < (notices) */
#define GRACEUI_LAYER_PANEL 2u
#define GRACEUI_LAYER_MODAL 4u

#define GRACEUI_ANCHOR_TOP_LEFT 0u /* the point of the display a panel's bounds are measured from */
#define GRACEUI_ANCHOR_TOP 1u
#define GRACEUI_ANCHOR_TOP_RIGHT 2u
#define GRACEUI_ANCHOR_LEFT 3u
#define GRACEUI_ANCHOR_CENTRE 4u
#define GRACEUI_ANCHOR_RIGHT 5u
#define GRACEUI_ANCHOR_BOTTOM_LEFT 6u
#define GRACEUI_ANCHOR_BOTTOM 7u
#define GRACEUI_ANCHOR_BOTTOM_RIGHT 8u

#define GRACEUI_PANEL_TAKES_INPUT 1u /* the panel may take input (request_input) */

typedef struct GraceUiPanelDesc {
  uint32_t size;
  uint32_t layer;   /* GRACEUI_LAYER_* */
  uint32_t anchor;  /* GRACEUI_ANCHOR_* */
  uint32_t flags;   /* GRACEUI_PANEL_* */
  float x;          /* the panel's bounds from its anchor, in the display's pixels: x and y move it inwards from the
                       anchor's edges (from the centre, rightwards and downwards, for a centred anchor); width and
                       height from 1 to 16384 */
  float y;
  float width;
  float height;
} GraceUiPanelDesc;

/* Dear ImGui's default ImDrawVert, as D76 fixes it: position, texture coordinate, and colour as bytes R, G, B, A. */
typedef struct GraceUiDrawVert {
  float x;
  float y;
  float u;
  float v;
  uint32_t colour;
} GraceUiDrawVert;

typedef struct GraceUiDrawCommand {
  float clip_x0;           /* the clip rectangle, in the panel's pixels: within its width and height */
  float clip_y0;
  float clip_x1;
  float clip_y1;
  uint64_t texture;        /* register_texture's id, or the shared atlas's (glyph_table) */
  uint32_t vertex_offset;  /* the command's vertices: at most 65,536 from here */
  uint32_t vertex_count;
  uint32_t index_offset;   /* its indices, each relative to vertex_offset */
  uint32_t index_count;
} GraceUiDrawCommand;

typedef struct GraceUiDrawList {
  uint32_t size;
  uint32_t atlas_generation;  /* the shared atlas's generation the list was built against, if it draws glyphs */
  uint32_t vertex_count;
  uint32_t index_count;
  uint32_t command_count;
  uint32_t command_size;      /* sizeof(GraceUiDrawCommand) as the mod was built: the commands' stride */
  const GraceUiDrawVert* vertices;
  const uint16_t* indices;
  const GraceUiDrawCommand* commands;
} GraceUiDrawList;

/* ---- A panel's drawing each frame (ABI 1.8, D259; D71): an opt-in callback on the present thread.
 *
 * A panel is drawn from the newest list its mod submitted, one frame or more after the mod built it. A mod that must
 * change a panel in every frame (a fade, a label that follows the camera) asks set_on_present for a callback on the
 * game's present thread instead. In each frame the panel is shown, GraceUI calls it with the frame's time and the
 * panel's place, and it answers:
 *  - GRACEUI_PRESENT_KEEP: draw the panel's newest submitted list, as without a callback;
 *  - GRACEUI_PRESENT_DRAW: draw the list it wrote into `list`, from arrays of its own that hold until it returns.
 *    GraceUI copies that list into the room it reserved when the callback was set (the capacities below), checks the
 *    copy as submit checks a list, and draws it in this frame alone, in place of the submitted one; a list that does
 *    not fit or fails the check is not drawn (the submitted one is), and is logged once.
 * Any other answer is KEEP. A callback binds invariant 10 as GraceUI's own drawing does: it never waits, takes no lock,
 * allocates nothing per frame after its first frames, and never lets an exception leave it. It calls no slot of this
 * table: from inside it each answers GRACEUI_REFUSED, has_cap alone excepted. A mod's callbacks together have
 * GRACEUI_PRESENT_BUDGET_US in each frame (EST, measured on GraceUI's clock around each call): over it in
 * GRACEUI_PRESENT_OVER_FRAMES frames running, or an exception out of one, and every callback of the mod is suspended
 * for the session, with one notice naming the mod and a log line; its panels then draw their submitted lists, and
 * set_on_present answers GRACEUI_REFUSED for a callback (clearing one is taken). set_on_present that replaces or clears
 * a callback, and disconnect, return only once the old callback is not running, and it is never called again: a mod may
 * then free what `user` points to, or unload. Each waits for the frame being drawn to end, for as long as that takes;
 * never call either from DllMain, nor from a thread the present thread may be waiting for. */

#define GRACEUI_PRESENT_KEEP 0u /* the callback's answers */
#define GRACEUI_PRESENT_DRAW 1u

#define GRACEUI_PRESENT_MENU_OPEN 1u /* GraceUiPresentFrame.flags: GraceUI's menu is open in this frame */

typedef struct GraceUiPresentFrame {
  uint32_t size;            /* sizeof(GraceUiPresentFrame) in this GraceUI: a field exists only if it ends within it */
  uint32_t reserved;        /* 0 */
  uint64_t panel;           /* the panel (create_panel's id) */
  uint64_t frame;           /* GraceUI's frames this session in which it drew shown panels, counting this one: it rises by
                               one in each frame a callback can be called in, not in frames GraceUI passed by */
  int64_t time_us;          /* this frame's time: microseconds of a steady clock (on Windows, QueryPerformanceCounter's) */
  float delta_seconds;      /* since the frame before it in that count (1/60 for the first, and at most 0.25 after a
                               pause: time_us gives the clock itself) */
  float x;                  /* the panel's place on the display now (its anchor applied), in the display's pixels: the */
  float y;                  /*   list stays in the panel's own pixels, as submit's do, and GraceUI moves it there */
  float width;
  float height;
  uint32_t display_width;   /* the back buffer's size */
  uint32_t display_height;
  uint32_t flags;           /* GRACEUI_PRESENT_MENU_OPEN, or 0 */
  float spent_us;           /* the mod's callbacks together in the frame before it in that count, in microseconds on
                               GraceUI's clock: what its budget weighs (0 if none of them ran then) */
  uint32_t reserved2;       /* 0 */
} GraceUiPresentFrame;

/* `list` comes zeroed but for its size and command_size (sizeof(GraceUiDrawCommand)), which the callback may set to its
 * own stride; it writes the counts, the generation and the array pointers, as for submit. */
typedef uint32_t (*GraceUiPresentCallback)(void* user, const GraceUiPresentFrame* frame, GraceUiDrawList* list);

typedef struct GraceUiPresentHook {
  uint32_t size;
  uint32_t vertex_capacity;   /* the most vertices a list it draws holds: 1 to GRACEUI_DRAW_VERTEX_BYTES_MAX's 13,107 */
  uint32_t index_capacity;    /* ... indices: 1 to GRACEUI_DRAW_INDEX_BYTES_MAX's 131,072 */
  uint32_t command_capacity;  /* ... commands: 1 to GRACEUI_DRAW_COMMANDS_MAX */
  GraceUiPresentCallback callback; /* null: the panel's callback cleared (the capacities are then not read) */
  void* user;                 /* given back to it as is */
} GraceUiPresentHook;

/* ---- A panel that stands in the game's world (ABI 1.27, D519; G54, proposal 0023).
 *
 * set_panel_place puts a panel beside somebody, as an upright flat screen turned to face somewhere (the player's
 * character), seen through the game's camera. GraceUI never reads the game: the mod gives it the camera and the two
 * places, once for each of the game's frames, from the thread that read them, and GraceUI does the rest:
 *  - its size is one of two. By itself, one of the panel's pixels is one of the display's at the person's distance, so
 *    that words are as large and as sharp as on the display, until the screen would stand higher than 3.6 m: further off
 *    it grows smaller instead. Or the mod gives it a size of its own in the world (object_size, ABI 1.30): it is smaller
 *    further off and larger close by, as the person beside it is, but never larger than nine tenths of the display, and
 *    while it holds input it slides up or down just so far that all of it is seen;
 *  - it stands on the side of the person that the camera sees better, and changes sides through a fade, only once the
 *    other has been clearly better for a second;
 *  - it fades out as the camera comes to see it edge-on, from behind or from high above (from 65 to 80 degrees off its
 *    face), and shows nothing while the person is behind the camera;
 *  - it is drawn beneath every panel on the display, the farther one first. Nothing in the world covers it but what
 *    `front` names: GraceUI knows how far away the screen is, not how far away what is in the picture is;
 *  - it glides: the picture on the display shows the game as it stood a little before, and there may be more pictures
 *    than the game has frames, so the screen is drawn as it stood one of the game's frames ago, between the last places
 *    given (D522). A place for each of the game's frames, given as soon as it is read, is what makes it smooth;
 *  - a place 250 ms old hides it: a mod whose game has stopped (a load, a pause) need do nothing.
 * The mod draws on it as on any panel, in the panel's own pixels, or gives it a list (below). Its anchor and offsets
 * are not used while it stands. Input works as for any panel, the pointer coming in the panel's own pixels wherever it
 * stands (at -1, -1 where it points past the screen's plane); request_input answers not now (GRACEUI_NOT_NOW_NOT_READY)
 * while the screen can't be seen, off the display among the reasons, and a holder whose screen has not been seen for 2 s
 * ends with GRACEUI_CLOSED_NO_RENDER. */
/* A part of a figure that stands before a screen in the world (ABI 1.32, D551; G59): a rod with round ends, in the game's
 * units as the place's own numbers. */
typedef struct GraceUiCapsule {
  float a[3];
  float b[3];
  float radius; /* 0.01 to 2; with the clothes, not the bones alone */
} GraceUiCapsule;
#define GRACEUI_FRONT_MAX 16u /* of them in one place */

typedef struct GraceUiPlace {
  uint32_t size;            /* sizeof(GraceUiPlace) */
  uint32_t flags;           /* 0 */
  uint64_t frame;           /* the game's frame it was read in, any number that rises: a place with a lower one than the
                               panel's last is let go, so that a late one never replaces a newer; 0: always taken */
  float camera[3];          /* where the camera is, in the game's own units (metres), as every place here */
  float camera_right[3];    /* its three directions, each of length 1 and at right angles: the picture's right, */
  float camera_up[3];       /*   the picture's up, */
  float camera_forward[3];  /*   and into the picture. GraceUI takes either handedness from the three */
  float fov_y;              /* the picture's vertical field of view, in radians */
  float aspect;             /* the picture's width by its height where it has bars around it; 0: the display's own */
  float world_up[3];        /* away from the ground, of length 1 */
  float beside[3];          /* the feet of whom it stands beside */
  float beside_height;      /* their height */
  float beside_radius;      /* half their width, for somebody large: the screen stands clear of it; 0: a person's */
  float faces[3];           /* what the screen faces: the player's character */
  float object_size;        /* ABI 1.30 (D539), in a word that was reserved: 0, its size on the display is kept as the
                               camera moves; 0.25 to 4, its size in the world is, 1 being GraceUI's own for it: 3.4 mm
                               for one of the panel's pixels at 1080 lines. Read from every place given. A GraceUI
                               without has_cap("world-object") passes it over */
  /* ABI 1.32 (D551): what is seen before the screen, such as the player's own character: GraceUI draws over the game's
   * picture and can't know it. Where a rod is nearer to the camera than the screen is, its outline is left free of the
   * screen, its edge a pixel or two wide; behind the screen it does nothing. And the screen takes the side of the person
   * where the figure covers less of it. They glide as the camera does, each with the one of the same number in the place
   * before, so keep their order; with another count than before, the newest are taken at once. Copied before the call
   * returns. Read from a mod built with minor 32; a GraceUI without has_cap("world-front") passes them over. */
  const GraceUiCapsule* front; /* null with a count of 0: nothing */
  uint32_t front_count;        /* at most GRACEUI_FRONT_MAX */
  uint32_t front_size;         /* sizeof(GraceUiCapsule) */
} GraceUiPlace;

/* ---- A list that GraceUI draws on a mod's panel (ABI 1.27, D520; G54): a title, tabs and rows, in the menu's look and
 * at its size, with the menu's keys, pad and mouse, on a panel that stands in the world or lies on the display. The mod
 * gives it as JSON (UTF-8, at most GRACEUI_LIST_BYTES_MAX), and again whenever it changes:
 *
 *   {"title": "Wandering tinker", "note": "1,240", "tab": "wares",
 *    "tabs": [{"id": "wares", "label": "Wares"}, {"id": "talk", "label": "Talk"}],
 *    "rows": [{"id": "r1", "label": "Copper kettle", "note": "Dented, but it holds water", "value": "40",
 *              "value_note": "3 left", "icon": "chest", "marked": true},
 *             {"id": "r2", "label": "Lamp oil", "value": "12", "off": true, "why": "Sold out"}],
 *    "empty": "Nothing to trade today."}
 *
 * Only "title" is required, and of a row its "id" (1 to 64 letters, digits, '.', '_', '-' and ':') and "label". "off"
 * shows a row faint and lets nothing press it, "why" saying why; "marked" shows a row in gold, wherever the focus is:
 * the one being talked about. At most 200 rows and 8 tabs (a grid 24); an "icon" is one of the menu's own names. A member GraceUI
 * doesn't know is passed over.
 *
 * A question with its answers is a list too: "text" (at most 1,000 characters) stands whole over the rows and scrolls
 * with them, and "back": false says that there is no step back, so that Escape and B tell the mod nothing and are not
 * shown at the foot. The player's own way out of any holder stays (request_input):
 *
 *   {"title": "Wandering tinker", "text": "The bridge is out. Will you go round by the mill, or wait for the ferry?",
 *    "rows": [{"id": "q7.mill", "label": "By the mill"}, {"id": "q7.ferry", "label": "I'll wait"}], "back": false}
 *
 * The focus stays on a row by its id, so another question's answers have other ids.
 *
 * "choose": false (GraceUI 0.2.197) is a list to look through alone: the focus goes along its rows as ever, but nothing
 * presses one, and the foot doesn't say "Choose". An older GraceUI passes the member over and tells the mod of a press.
 *
 * "press": "Buy" (ABI 1.30, D541) names what pressing a row does, in at most 24 characters, on a button at the foot. A
 * click on a row then only looks at it, as the arrows do; the button, Enter, A, or a second click on the same row
 * presses it, and the mod hears GRACEUI_LIST_ROW with the row's id, as ever. A row with "press": false can be looked at
 * as any other, but not pressed: the button is greyed while it is, with the row's "why" beside it ("Too few runes"). An
 * older GraceUI passes both over: a click presses at once, and the mod is told of it. A row's "press_word" (GraceUI
 * 0.2.206, D555) is what the button says while that row is looked at, where it does something else than the others; an
 * older GraceUI passes it over and says the list's word.
 *
 * Goods are a list too, as a shop's window has them (ABI 1.28, D524): "layout": "grid" lays the rows out as pictures,
 * "columns" across (3 to 8, else 5), each with its "value" under it and its "value_note", how many are left, at its
 * corner. The pictures are the mod's (set_list_pictures), named by their number in its sheet: a row's and a tab's
 * "picture", the title's own, and "note_picture", the sign of what is paid with, drawn before "note" and before each
 * value. A picture that isn't there yet leaves its row's or its tab's name in its place. Over the goods stands the name
 * of the one looked at, and under them its picture once more with what else there is to say of it: its "kind", up to
 * four "facts" (each a "label" and a "value") and its "note". "dear" draws a value in red: the player can't pay it.
 * "apart" (ABI 1.31, D547) says that a sort begins with this row: it starts a new line, with a thin line over it. The
 * arrows go through the goods, left and right too; Q and E, or LB and RB, turn the tabs. A grid has no "text" (it is
 * refused with one), and draws no row's "icon":
 *
 *   {"title": "Wares", "layout": "grid", "note": "1,240", "note_picture": 0, "tab": "all",
 *    "tabs": [{"id": "all", "label": "All goods", "picture": 1}, {"id": "tools", "label": "Tools", "picture": 2}],
 *    "rows": [{"id": "g1", "label": "Copper kettle", "picture": 3, "value": "40", "value_note": "3", "kind": "Tool",
 *              "note": "Dented, but it holds water"},
 *             {"id": "g2", "label": "Storm lantern", "picture": 4, "value": "2,000", "dear": true}]}
 *
 * GraceUI makes the panel as large as the list needs, up to 46 % of the display's height (a grid 80 %, and as wide as
 * its columns), past which its rows scroll:
 * its width and height are GraceUI's from then on, its anchor and offsets the mod's. The mod submits no list to it.
 * While the panel holds input (request_input, as ever), GraceUI takes the keys, the pad and the mouse for it: the focus
 * moves, the rows scroll, and the mod, if it asked for its holder's events, is told what was chosen
 * (GRACEUI_EVENT_LIST) and of the holder's end (GRACEUI_EVENT_INPUT_ENDED), and of no single key. The mod's own hotkeys
 * still come to it then, as GRACEUI_EVENT_HOTKEY, before the list's own keys, so that the key that opened it can close
 * it; if the holder took the keyboard, and never by a pad chord, for the pad is the list's. Nothing is done by
 * GraceUI itself: a row chosen, a tab turned or Back pressed is the mod's to answer, with another list, or by letting
 * go. While it holds no input the list is shown without a focus; the mouse alone may still be its, beside a chat box that
 * has the keys (set_pointer_list). */
#define GRACEUI_LIST_BYTES_MAX 65536u

/* The pictures of the mod's lists (set_list_pictures, ABI 1.28): equal cells in one picture, numbered from 0 at its top
 * left, row by row. A cell is drawn as large as fits, in its own proportions: about 96 pixels at 1080 lines, so that 128
 * to 192 stay crisp up to 4K. */
#define GRACEUI_SHEET_SIDE_MAX 2048u

typedef struct GraceUiPictureSheet {
  uint32_t size;        /* sizeof(GraceUiPictureSheet) */
  uint32_t width;       /* the sheet's, in pixels: at most GRACEUI_SHEET_SIDE_MAX */
  uint32_t height;
  uint32_t row_bytes;   /* from one row's start to the next's: at least width * 4 */
  uint32_t cell_width;  /* a picture's, 16 to 512 */
  uint32_t cell_height;
  const void* pixels;   /* four bytes a pixel, R first, straight alpha */
} GraceUiPictureSheet;

/* ---- The game's own list answered for the player (ABI 1.29, G56, D530): when the player has said their answer, a mod
 * may light the line it stands on and choose it, by single taps of the game's own keys. GraceUI gives the game a tap in
 * its own read of the keyboard (DirectInput): nothing is sent to Windows, to another program or to a hotkey. It is four
 * actions and no more, for a list or a question of the game's; there is no way here to press a key at large, and none to
 * hold one down. The fourth, GRACEUI_TAP_TALK (ABI 1.30, D542), begins the talk with the person the game offers it for,
 * so that a mod's own "Purchase" can open the game's page for it. It goes by the choice's rules (below), and a player who
 * allowed the three before it came is asked again.
 *
 * The player allows it for each mod, on GraceUI's Installed mods page; until then every ask is answered
 * GRACEUI_TAP_NOT_ALLOWED. A mod that names the cap "list-taps" among its caps is listed there from its connect on.
 *
 * What GraceUI sees to: one tap at a time, shown to the game for two of its reads and 50 ms at least and 200 ms at most,
 * then up, whatever the mod does meanwhile; never while anything the player holds reaches the game, and let go at once
 * when something does; every tap a line in GraceUI's log. What it cannot see, and the mod must: which list is up, which
 * line is lit, and that the list has not changed. Look before each tap and after it, and never tap on a page of goods,
 * where a choice buys or sells, but as the next paragraph has it.
 *
 * On a page of goods (ABI 1.33, D556; G58): a tap there says so, by GRACEUI_TAP_ON_GOODS in `where`, and GRACEUI_TAP_LEFT,
 * _RIGHT, _BACK, _PREVIOUS_KIND and _NEXT_KIND are for it alone. A mod that would press there names the cap "tap-goods" as it connects, and the player
 * allows it by a switch of its own, off until then; what they said of lists and talks counts for nothing here. And each
 * needs the player's own press first: of the button of a list GraceUI draws for the mod ("press", set_panel_list), by the
 * key, the pad or the mouse, as GraceUI itself sees it. From that press the taps are taken for 30 seconds, and two of them
 * may choose, the good and the box that says one piece: one press, one piece. Without it, and once it is used up, the
 * answer is GRACEUI_TAP_NO_PRESS. Whatever ends one tap early ends them all, and so does a key, a button or a pad's control
 * of the player's that reaches the game: the next needs a new press. Choose by what the game itself says is lit, never by
 * a place alone, and leave any question the game asks to the player. hold_back_player works as for a list. The key for
 * back may not be Escape, which opens the game's own menu.
 *
 * To choose, the player's own keyboard, mouse and pads must be held back, so that no key of theirs answers instead: by
 * the mod's own holder with all three devices (a chat box that is open), or, with none, by hold_back_player, which holds
 * them back for 150 ms and as long as the choice's tap takes after it. Look at the lit line once more within it, and ask
 * at once: what the player held until then is up for the game before the tap comes (since GraceUI 0.2.199; before, such
 * an ask could be answered GRACEUI_TAP_PLAYER until the game's next read). Nobody else's tap is taken meanwhile. What the
 * player holds at its end stays hidden from the game until released. A pad the game does not read through XInput, and
 * a pointer that rests on a line, are neither seen nor held back. */
#define GRACEUI_TAP_UP 1u     /* one line up */
#define GRACEUI_TAP_DOWN 2u   /* one line down */
#define GRACEUI_TAP_CHOOSE 3u /* the lit line */
#define GRACEUI_TAP_TALK 4u   /* the talk the game offers (ABI 1.30): held back for as GRACEUI_TAP_CHOOSE is */
#define GRACEUI_TAP_LEFT 5u   /* ABI 1.33, on a page of goods alone: one good to the left, */
#define GRACEUI_TAP_RIGHT 6u  /*   one to the right, */
#define GRACEUI_TAP_BACK 7u   /*   off the page: held back for as GRACEUI_TAP_CHOOSE is, */
#define GRACEUI_TAP_PREVIOUS_KIND 8u /* and to the kind of goods before */
#define GRACEUI_TAP_NEXT_KIND 9u     /*   and the next one, where the page shows one kind at a time */

/* Where a tap is for (GraceUiListTap.where, ABI 1.33). */
#define GRACEUI_TAP_ON_LIST 0u   /* a list or a question of the game's, or a talk it offers */
#define GRACEUI_TAP_ON_GOODS 1u  /* a page of goods, a shop's or the player's own; never with GRACEUI_TAP_TALK */

#define GRACEUI_TAP_TAKEN 0u         /* tap_list: under way, its end comes as GRACEUI_EVENT_TAP; hold_back_player: held back */
#define GRACEUI_TAP_NOT_ALLOWED 1u   /* the player has not allowed the mod */
#define GRACEUI_TAP_INPUT_HELD 2u    /* another mod, or GraceUI's menu, holds input */
#define GRACEUI_TAP_PLAYER 3u        /* the player holds a key, a mouse button or a pad's control that the game sees, or
                                        turns the camera (GRACEUI_INPUT_LOOK) */
#define GRACEUI_TAP_UNDER_WAY 4u     /* the last tap is not over, or the player is held back for another mod */
#define GRACEUI_TAP_NOT_HELD_BACK 5u /* GRACEUI_TAP_CHOOSE or _TALK while a key of the player's could reach the game */
#define GRACEUI_TAP_TOO_MANY 6u      /* 40 taps within 10 s, or held back within the last half second */
#define GRACEUI_TAP_NOT_NOW 7u       /* danger, a loading screen, the game's window not in front, or GraceUI not drawing */
#define GRACEUI_TAP_NO_PRESS 8u      /* on a page of goods: no press of the player's to go by, or what it went for is over */

/* How a tap ended (GraceUiEvent.tap_end). */
#define GRACEUI_TAP_END_GIVEN 1u   /* the game read the key down, and up again */
#define GRACEUI_TAP_END_PLAYER 2u  /* the player pressed something: let go at once. The game may have read it or not */
#define GRACEUI_TAP_END_UNREAD 3u  /* the game did not read its keyboard within 200 ms: it never arrived */
#define GRACEUI_TAP_END_STOPPED 4u /* danger, a load, the window left, another holder, or no longer held back: as above */

typedef struct GraceUiListTap {
  uint32_t size;
  uint32_t action;    /* GRACEUI_TAP_* */
  uint32_t key;       /* the key the player has for it in the game, a Windows virtual key. Not Escape, a modifier, a
                         Windows key, a function key, Print Screen or GraceUI's menu key */
  uint32_t where;     /* GRACEUI_TAP_ON_* (ABI 1.33), in a word that was reserved: 0 for a list. Read from a mod built with
                         minor 33; another value than 0 is refused before */
} GraceUiListTap;

typedef struct GraceUiTapAnswer {
  uint32_t size;      /* set by the caller to sizeof(GraceUiTapAnswer) */
  uint32_t answer;    /* GRACEUI_TAP_TAKEN, or why not */
  uint64_t ticket;    /* tap_list, taken: the tap's, for its event; else 0 */
} GraceUiTapAnswer;

/* ---- Input (D77): one holder in the process at a time, answered at once. */

#define GRACEUI_HOLDER_MENU 1u  /* GraceUI's menu (never a mod's request) */
#define GRACEUI_HOLDER_PANEL 2u
#define GRACEUI_HOLDER_MODAL 3u

#define GRACEUI_WANT_KEYBOARD 1u
#define GRACEUI_WANT_MOUSE 2u
#define GRACEUI_WANT_PAD 4u

#define GRACEUI_INPUT_GRANTED 0u
#define GRACEUI_INPUT_REFUSED 1u  /* another holds input: the answer names it */
#define GRACEUI_INPUT_NOT_NOW 2u  /* the answer says why */

#define GRACEUI_NOT_NOW_NOT_READY 1u /* the overlay cannot show the holder's view yet, or (since 0.2.141) the game's
                                         window is not in front (an Alt+Tab): ask again once it is */
#define GRACEUI_NOT_NOW_DANGER 2u
#define GRACEUI_NOT_NOW_LOADING 3u
#define GRACEUI_NOT_NOW_GAME_MENU 4u

/* A request's flags (ABI 1.1, D176): with GRACEUI_INPUT_EVENTS the holder's input comes to its mod through poll (its
 * keys, characters, pointer and pad buttons, and why its holder ended), never to another mod. Without it, as for every
 * ABI 1.0 mod, the input is taken from the game and the mod hears nothing of it. */
#define GRACEUI_INPUT_EVENTS 1u
/* With GRACEUI_WANT_MOUSE (ABI 1.19, D374): the pointer starts at pointer_x, pointer_y, in the panel's own pixels and
 * within its size, rather than where the system cursor is (this game keeps it at the screen's centre). Refused without
 * the mouse, outside the panel, or in a request smaller than 1.19's. */
#define GRACEUI_INPUT_POINTER_AT 2u
/* With GRACEUI_WANT_MOUSE (ABI 1.30, D540): while the player holds the right button down, the game gets the mouse's
 * movement and nothing else, so that the camera turns with the panel open: no button, no wheel, no key. The pointer is
 * hidden meanwhile and stays where it was. The holder never hears the right button, and a click of it does nothing; its
 * mod is told of the turning by GRACEUI_EVENT_LOOK. Typing goes on. Refused without the mouse. */
#define GRACEUI_INPUT_LOOK 4u

/* A GRACEUI_HOLDER_PANEL with GRACEUI_WANT_MOUSE and nothing else (since GraceUI 0.2.203, D550) leaves the keys and the pad
 * as they are without a holder: the mods' hotkeys and pad chords work, and the menu's key opens the menu over it at
 * once, its mod told GRACEUI_CLOSED_MENU_KEY. Before, every holder silenced them. The mod that holds input may ask again
 * for another of its panels: the same holder goes there with what that request wants (since GraceUI 0.2.203, for a mod
 * built with minor 31; before, and for the same panel, its wants stay, and set_input_wants changes them). */

typedef struct GraceUiInputRequest {
  uint32_t size;
  uint32_t kind;      /* GRACEUI_HOLDER_PANEL or GRACEUI_HOLDER_MODAL */
  uint32_t wants;     /* GRACEUI_WANT_* */
  uint32_t reserved;  /* 0 */
  uint64_t panel;     /* the panel whose view takes the input (create_panel's id): the mod's own, shown, made with
                         GRACEUI_PANEL_TAKES_INPUT, on the modal layer for GRACEUI_HOLDER_MODAL and on another for
                         GRACEUI_HOLDER_PANEL */
  /* ABI 1.1 (D176): */
  uint32_t flags;     /* GRACEUI_INPUT_EVENTS, _POINTER_AT and _LOOK, or 0; an unknown flag is refused */
  uint32_t reserved2; /* 0 */
  /* ABI 1.19 (D374): */
  float pointer_x;    /* with GRACEUI_INPUT_POINTER_AT: where the pointer starts, from the panel's left edge */
  float pointer_y;    /* ... and from its top */
} GraceUiInputRequest;

/* The pointer's shapes (ABI 1.19, D374), set_pointer_shape's: each in the Grace pointer's style (G31), its hotspot
 * where the arrow's tip is, the beam's middle, or the arrows' centre. */
#define GRACEUI_POINTER_ARROW 0u
#define GRACEUI_POINTER_TEXT 1u        /* a text beam: over a field the pointer places the caret in */
#define GRACEUI_POINTER_MOVE 2u        /* four arrows: a drag that moves what is under it */
#define GRACEUI_POINTER_RESIZE_NWSE 3u /* a two-headed arrow from top left to bottom right: such a corner's resize */
#define GRACEUI_POINTER_RESIZE_NESW 4u /* from top right to bottom left */

/* ---- Windows (ABI 1.16, G46): a mod's window lives inside GraceUI's area, the desktop, never on the game's screen.
 * GraceUI draws its frame (a title bar with its title and a close button, a border, and a grip if it is resizable); the
 * mod draws its content, submitting lists for the content's size. While any window is open the desktop holds input,
 * and the player clicks, drags and resizes windows, and moves between them, as on a desktop. */
#define GRACEUI_WINDOW_RESIZABLE 1u     /* the player may resize it, between its least and greatest sizes */
#define GRACEUI_WINDOW_TAKES_ESCAPE 2u  /* Escape goes to it; without, Escape closes it */

typedef struct GraceUiWindowDesc {
  uint32_t size;
  uint32_t flags;          /* GRACEUI_WINDOW_*, or 0 */
  const char* title;       /* its title bar's words: at most 64 bytes of UTF-8, or none for the mod's name */
  uint64_t title_length;
  const char* key;         /* its name, for the place the player leaves it in: 1 to 64 bytes of a-z 0-9 . _ - */
  uint64_t key_length;
  float width;             /* its content's first size, in the display's pixels (at the mod's content scale) */
  float height;
  float min_width;         /* 0: its first size, or for a resizable window a little less */
  float min_height;
  float max_width;         /* 0: no greatest but the area (a window that is not resizable keeps its first size) */
  float max_height;
  uint32_t anchor;         /* GRACEUI_ANCHOR_*: its first place within GraceUI's area, as a panel's on the display */
  float x;
  float y;
  uint32_t reserved;       /* 0 */
} GraceUiWindowDesc;

typedef struct GraceUiInputAnswer {
  uint32_t size;         /* set by the caller to sizeof(GraceUiInputAnswer) */
  uint32_t answer;       /* GRACEUI_INPUT_* */
  uint32_t why;          /* with GRACEUI_INPUT_NOT_NOW: GRACEUI_NOT_NOW_* */
  uint32_t holder_kind;  /* with GRACEUI_INPUT_REFUSED: the holder's GRACEUI_HOLDER_* */
  char holder[40];       /* with GRACEUI_INPUT_REFUSED: the holder's mod id, NUL-terminated ("graceui": the menu) */
} GraceUiInputAnswer;

/* A text caret (ABI 1.1, D176): its rectangle in the panel's own pixels, from its top-left corner. */
typedef struct GraceUiCaret {
  uint32_t size;
  uint32_t reserved;  /* 0 */
  uint64_t panel;     /* the mod's panel that holds the field (create_panel's id) */
  float x;            /* the caret's left edge */
  float y;            /* its top */
  float height;       /* its height; 0: no caret */
  float reserved2;    /* 0 */
} GraceUiCaret;

/* ---- Steam's floating keyboard for the holder's field (ABI 1.10, D276; GraceUI's own fields since D275).
 *
 * The mod that holds input, whose field begins editing from the pad (the holder's pad events say so), asks GraceUI to
 * open Steam's floating keyboard beside the field, so that the mod makes no call into Steam of its own: GraceUI opens it
 * through the steam_api64.dll the game has already loaded, never loads it, and calls no game code. The keyboard types
 * into the game's window as keys do, so the mod's field takes its characters as the holder's other key events. A null
 * keyboard closes the one GraceUI opened for the mod; and GraceUI closes it itself when the mod's holder ends, whatever
 * ends it (invariant 7), or goes on without the keyboard. Steam shows it on a Steam Deck or in Big Picture only. */
#define GRACEUI_PAD_KEYBOARD_LINE 0u    /* one line: Enter ends it */
#define GRACEUI_PAD_KEYBOARD_LINES 1u   /* several lines */
#define GRACEUI_PAD_KEYBOARD_EMAIL 2u   /* an e-mail address */
#define GRACEUI_PAD_KEYBOARD_NUMERIC 3u /* digits */

typedef struct GraceUiPadKeyboard {
  uint32_t size;
  uint32_t mode;   /* GRACEUI_PAD_KEYBOARD_* */
  uint64_t panel;  /* the mod's panel that holds the field (create_panel's id) */
  float x;         /* the field's left edge in the panel */
  float y;         /* its top */
  float width;     /* its width, more than 0 */
  float height;    /* its height, more than 0 */
} GraceUiPadKeyboard;

/* ---- Hotkeys (D77, D155): an action with a default key and modifiers or a pad chord; GraceUI's Hotkeys page rebinds it.
 *
 * GraceUI watches for the hotkey in the game's window procedure: a fresh press of its key with exactly its modifiers,
 * while no holder has input, or a panel with the mouse alone (D550), is one press, which the mod takes through poll (GRACEUI_EVENT_HOTKEY) on its own thread.
 * The press, its repeats, characters and release never reach the game; a key bound with no modifier is never the
 * game's while it is bound, through DirectInput as well. A default already taken (by another hotkey, or the menu key)
 * registers unbound: the hotkey exists and fires nothing until the player binds it (GraceUI 0.6's Hotkeys page), and
 * GraceUI's log names it.
 *
 * A pad chord (ABI 1.3, GRACEUI_CAP_PAD_CHORDS, D204; proposal 0005): two of XInput's buttons in order, an anchor and a
 * key, given as GRACEUI_PAD_CHORD(anchor, key). The anchor always reaches the game. A key pressed while the anchor has
 * been held for 150 ms is held back from the game; both held for 0.4 s from the key's press fire the hotkey, the key
 * never reaches the game, and both are hidden from it until each is released. Either released sooner replays the key
 * to the game as one tap. Chords stand aside while any holder has input (but one with the mouse alone, D550) and
 * whenever request_input would answer not_now (danger, a game menu, loading, not ready): then the key reaches the game
 * at once. The times are estimates
 * (EST) that S4 confirms on a pad. A chord another hotkey has bound registers unbound, as a taken key does; one action
 * may have a key and a chord, each bound on its own, and either fires it. A mod built before ABI 1.3, and any GraceUI
 * before 0.2.14, answers a chord GRACEUI_NOT_YET. */

/* A hotkey as the player has bound it (ABI 1.4, D210; G37): GraceUI's Hotkeys page lets the player change any mod's
 * key and pad chord, kept between sessions, and the mod learns of a change by GRACEUI_EVENT_HOTKEY_CHANGED. A mod that
 * names its key in its own words ("Press T to talk") reads it here. */
#define GRACEUI_HOTKEY_KEY_BOUND 1u    /* its key fires it now */
#define GRACEUI_HOTKEY_CHORD_BOUND 2u  /* its pad chord fires it now */

typedef struct GraceUiHotkeyBinding {
  uint32_t size;        /* set by the caller to sizeof(GraceUiHotkeyBinding) */
  uint32_t bound;       /* GRACEUI_HOTKEY_*_BOUND */
  uint32_t key;         /* its key, a Windows virtual key; 0 for none */
  uint32_t modifiers;   /* GRACEUI_MOD_* */
  uint32_t pad_chord;   /* GRACEUI_PAD_CHORD(anchor, key); 0 for none */
  uint32_t reserved;    /* 0 */
  char key_text[32];    /* the key as the Hotkeys page writes it ("Ctrl+K"), NUL-terminated; empty for none */
  char chord_text[48];  /* the chord likewise ("D-pad Up, then View"); empty for none */
} GraceUiHotkeyBinding;

/* A pad chord for GraceUiHotkeyDesc.pad_chord: `anchor` then `key`, each exactly one XINPUT_GAMEPAD_* button (not a
 * trigger or a stick), the two different. */
#define GRACEUI_PAD_CHORD(anchor, key) ((((0u + (anchor)) & 0xFFFFu) << 16) | ((0u + (key)) & 0xFFFFu))

#define GRACEUI_MOD_CTRL 1u
#define GRACEUI_MOD_SHIFT 2u
#define GRACEUI_MOD_ALT 4u

typedef struct GraceUiHotkeyDesc {
  uint32_t size;
  uint32_t key;          /* the default key, a Windows virtual key (not Escape, a modifier or a mouse button); 0 for
                            none */
  uint32_t modifiers;    /* GRACEUI_MOD_*; Alt with F4 is refused */
  uint32_t pad_chord;    /* the default pad chord, GRACEUI_PAD_CHORD(anchor, key); 0 for none (ABI 1.3) */
  const char* action;    /* the action's id within the mod: 1 to 32 of a-z, 0-9 and '-', not the mod's already */
  uint64_t action_length;
  const char* name;      /* what the Hotkeys page calls it: 1 to 64 bytes of UTF-8 */
  uint64_t name_length;
  /* ABI 1.13 (D306): a page key. With `opens`, a page id of the mod's own space (1 to 64 bytes), the hotkey's press
   * opens GraceUI's menu on that page instead of sending the mod an event, its focus on the page's first map; pressed
   * again while the menu shows that page, the menu closes and the press reaches the game (the one exception to the
   * closing press's mask, G25 (a)). Where the menu cannot open (danger, loading, a game menu, another holder, the page
   * absent), the press is the game's. Pause it with set_hotkey_enabled as any hotkey. Keyboard only for now: a page key
   * with a pad_chord is refused. A GraceUI before 1.13 reads the struct only to name_length and takes an ordinary
   * hotkey, so check has_cap(GRACEUI_CAP_PAGE_KEYS) first. 0 and null: an ordinary hotkey. */
  const char* opens;
  uint64_t opens_length;
} GraceUiHotkeyDesc;

/* ---- poll's events (D155): what GraceUI has for a mod, one at a time, on the mod's own thread. GraceUI 0.1 gives
 * hotkey presses; the bridge protocol (§6, GraceUI 0.2) adds its own kinds, and their fields after these. */

#define GRACEUI_EVENT_NONE 0u      /* nothing is waiting */
#define GRACEUI_EVENT_HOTKEY 1u    /* a hotkey of the mod's was pressed */
#define GRACEUI_EVENT_WATCHED 2u   /* a view now watches a topic of the mod's space: `frame` holds its sub frame (D169) */
#define GRACEUI_EVENT_UNWATCHED 3u /* no view watches the topic now: `frame` holds its unsub frame; stop building it */
#define GRACEUI_EVENT_COMMAND 4u   /* a view's command: `frame` holds its cmd frame, `reply` the handle answer takes;
                                      * since protocol 1.8 the frame's "view" names who sent it, from the channel it
                                      * came on: "game", "browser" (this PC) or "device" (one paired at home, D224) */
/* A holder's events (ABI 1.1, D176), for the mod that holds input and asked with GRACEUI_INPUT_EVENTS, only while it
 * holds it, in the order they happened; an event smaller than ABI 1.1's never gets them. */
#define GRACEUI_EVENT_KEY 5u         /* a key's press, auto-repeat or release: key, modifiers, pressed, repeat */
#define GRACEUI_EVENT_CHARACTER 6u   /* one character typed: code_point (a surrogate pair joined, an IME's result) */
#define GRACEUI_EVENT_POINTER 7u     /* with GRACEUI_WANT_MOUSE: x and y in the panel's own pixels (moves coalesced to
                                        the newest); a button's press or release (button, pressed); the wheel */
#define GRACEUI_EVENT_INPUT_ENDED 8u /* the mod's holder ended: why; once, after its other events */
#define GRACEUI_EVENT_PAD 9u         /* with GRACEUI_WANT_PAD: a pad button's press or release (button, pressed, pad) */
/* From ABI 1.2 (D180), to every mod that polls with an event of 1.2's size: */
#define GRACEUI_EVENT_DISPLAY 10u    /* the display: once after warm-up, then after each change of its size or ui.scale,
                                        and from ABI 1.9 (D268) of Plain text */
/* From ABI 1.4 (D210), to a mod connected with ABI minor 4 or more: */
#define GRACEUI_EVENT_HOTKEY_CHANGED 11u /* the player changed a hotkey's key or pad chord (hotkey_id): describe_hotkey
                                            gives it as it is now */
/* From ABI 1.12 (D298), to a mod connected with ABI minor 12 or more whose space declares maps: */
/* From ABI 1.16 (G46), to a mod that polls with an event of 1.16's size: */
#define GRACEUI_EVENT_WINDOW 13u /* something happened to one of the mod's windows (panel_id): window_event says what */
/* From ABI 1.17 (D369), to a mod that polls with an event of 1.17's size: */
#define GRACEUI_EVENT_CAPTURED 14u /* one of the mod's captures has ended (ticket): capture_status says how */
/* From ABI 1.23 (D434), to a mod that polls with an event of 1.23's size: */
#define GRACEUI_EVENT_PICTURE 15u /* how the mod's newest show_picture went, or that its picture has gone since:
                                     picture_status says which */
/* From ABI 1.27 (D520, D521): the first to a mod that polls with an event of 1.27's size; the second to a mod connected
 * with ABI minor 27 or more: */
#define GRACEUI_EVENT_LIST 16u /* the player chose something in a list of the mod's (panel_id): list_event says what, and
                                  `frame` holds the row's or the tab's id */
#define GRACEUI_EVENT_HOTKEY_RELEASED 17u /* a hotkey of the mod's (hotkey_id) was let go: its key, or either button of
                                             its pad chord. It follows its GRACEUI_EVENT_HOTKEY, and is told only while
                                             nothing holds it down any more: a press since makes it wait for that one's
                                             own end. Alt+Tab lets go of everything. Something shown while a key is held
                                             is shown at the one and hidden at the other */
/* From ABI 1.29 (D530), to a mod connected with ABI minor 29 or more whose event holds 1.27's fields: */
#define GRACEUI_EVENT_TAP 18u /* one of the mod's taps is over (ticket): tap_end says how. Only its newest is told */
/* From ABI 1.30 (D540), to the mod that holds input with GRACEUI_INPUT_EVENTS and GRACEUI_INPUT_LOOK: */
#define GRACEUI_EVENT_LOOK 19u /* the player turns the camera (pressed 1), or has let go (pressed 0). A holder that ends
                                  meanwhile ends it: GRACEUI_EVENT_INPUT_ENDED is all that comes then */
#define GRACEUI_EVENT_TILE 12u /* a view wants one of the space's map tiles: `frame` holds {"v":1,"t":"tile","space",
                                  "map","kind":"image" or "height","rev","level","x","y"}, `reply` the handle
                                  answer_tile takes (below) */

/* Why a holder ended (GRACEUI_EVENT_INPUT_ENDED's `why`). */
#define GRACEUI_CLOSED_RELEASED 1u   /* release_input, the holding panel hidden, or its mod gone */
#define GRACEUI_CLOSED_MENU_KEY 2u   /* the player opened GraceUI's menu over a panel with the mouse alone (D550) */
#define GRACEUI_CLOSED_DANGER 3u
#define GRACEUI_CLOSED_LOADING 4u
#define GRACEUI_CLOSED_FOCUS_LOST 5u
#define GRACEUI_CLOSED_NO_RENDER 6u  /* no overlay frame for 2 s, or a standing panel not seen for as long (ABI 1.27) */
#define GRACEUI_CLOSED_FAULT 7u
#define GRACEUI_CLOSED_PLAYER 8u     /* the player's exit: Escape held 1 s, or the menu key twice */
/* 9 is GraceUI's own (a page key closing its menu, D306), never a mod's. */
#define GRACEUI_CLOSED_OPEN_PAGE 10u /* the mod's own open_page handed its input to GraceUI's menu (ABI 1.20, D375) */

/* A pointer event's button (GRACEUI_EVENT_POINTER with button_event 1). */
#define GRACEUI_BUTTON_LEFT 0u
#define GRACEUI_BUTTON_RIGHT 1u
#define GRACEUI_BUTTON_MIDDLE 2u
#define GRACEUI_BUTTON_X1 3u
#define GRACEUI_BUTTON_X2 4u

/* What pressed a hotkey (GraceUiEvent.hotkey_by, ABI 1.7, D243). */
#define GRACEUI_HOTKEY_BY_KEY 1u   /* its key */
#define GRACEUI_HOTKEY_BY_CHORD 2u /* its pad chord (D204) */

typedef struct GraceUiEvent {
  uint32_t size;       /* set by the caller to sizeof(GraceUiEvent) */
  uint32_t kind;       /* GRACEUI_EVENT_* */
  uint32_t hotkey_id;  /* with GRACEUI_EVENT_HOTKEY: register_hotkey's id */
  uint32_t count;      /* with GRACEUI_EVENT_HOTKEY: its presses since its last event, 1 or more */
  /* From GraceUI 0.2 (D169): an event smaller than this never gets the protocol's kinds, so a 0.1 mod sees hotkeys. */
  uint64_t reply;          /* with GRACEUI_EVENT_COMMAND: the handle answer takes */
  char* frame;             /* the mod's buffer, which GraceUI writes the event's frame into (UTF-8 JSON, no NUL) */
  uint64_t frame_capacity; /* its size in bytes: GRACEUI_FRAME_FROM_PAGE_MAX always suffices */
  uint64_t frame_length;   /* the frame's length; with GRACEUI_FULL, the size needed */
  /* From ABI 1.1 (D176): a holder's events. An event smaller than this never gets them. */
  uint32_t key;          /* GRACEUI_EVENT_KEY: its virtual key (VK_*) */
  uint32_t modifiers;    /* GRACEUI_EVENT_KEY: GRACEUI_MOD_* held with it */
  uint32_t pressed;      /* KEY, PAD, and a POINTER button: 1 pressed, 0 released. LOOK: 1 begun, 0 over */
  uint32_t repeat;       /* GRACEUI_EVENT_KEY: 1 for an auto-repeat of a held key */
  uint32_t code_point;   /* GRACEUI_EVENT_CHARACTER: one Unicode scalar value */
  uint32_t button;       /* POINTER: GRACEUI_BUTTON_*; PAD: one XInput button's mask (XINPUT_GAMEPAD_*) */
  uint32_t button_event; /* POINTER: 1 for a button's press or release, 0 for a move or the wheel */
  uint32_t pad;          /* GRACEUI_EVENT_PAD: the pad's index, 0 to 3 */
  uint32_t why;          /* GRACEUI_EVENT_INPUT_ENDED: GRACEUI_CLOSED_* */
  uint32_t dropped;      /* this holder's events lost before this one (the mod polled too slowly; 256 wait at most) */
  float x;               /* GRACEUI_EVENT_POINTER: in the panel's own pixels, from its top-left corner (outside it */
  float y;               /*   when the pointer is) */
  float wheel_x;         /* GRACEUI_EVENT_POINTER: wheel notches, rightwards */
  float wheel_y;         /*   and away from the player */
  /* From ABI 1.2 (D180): GRACEUI_EVENT_DISPLAY's fields. An event smaller than this never gets that kind. */
  uint32_t display_width;  /* the back buffer's size */
  uint32_t display_height;
  float ui_scale;          /* GraceUI's ui.scale (Menu size) */
  float ui_scale_default;  /* its default */
  float scale;             /* the effective scale, (display_height / 1080) x ui_scale, GraceUI's own text's (§3.13) */
  float content_scale;     /* scale / ui_scale_default: a mod's design size at 1080 lines and the default Menu size */
  float faces_scale;       /* the content scale the mod's GRACEUI_FACE_SCALED faces were baked at (0 if it has none) */
  /* From ABI 1.7 (D243), in a word that was reserved, so an event of 1.2's size holds it: with GRACEUI_EVENT_HOTKEY,
   * what made the presses `count` counts, GRACEUI_HOTKEY_BY_KEY and GRACEUI_HOTKEY_BY_CHORD (both, when both did).
   * 0 from a GraceUI without has_cap("hotkey-by"), which wrote 0 here. */
  uint32_t hotkey_by;
  /* From ABI 1.6 (D226): a file command's file, uploaded in the browser view on this PC (§7.2 item 18). With
   * GRACEUI_EVENT_COMMAND, GraceUI writes the file's bytes into the mod's buffer beside the frame; a buffer too small
   * answers GRACEUI_FULL with both lengths set, and the event waits for the next poll. GraceUI keeps no copy once it is
   * written. A mod whose event is smaller than this never gets a file command: GraceUI answers it not_now itself. */
  uint8_t* file;           /* the mod's buffer for the file, or null */
  uint64_t file_capacity;  /* its size in bytes: GRACEUI_UPLOAD_MAX always suffices */
  uint64_t file_length;    /* the file's length, 0 when the command has none; with GRACEUI_FULL, the size needed */
  /* From ABI 1.9 (D268): with GRACEUI_EVENT_DISPLAY, GraceUI's Plain text, as connect's plain_text. A mod whose event is
   * smaller than this still gets the display event, without it, and one more when only Plain text changed. A GraceUI
   * without has_cap("plain-text") leaves it as the mod set it. */
  uint32_t plain_text;
  uint32_t reserved19;  /* 0 */
  /* From ABI 1.16 (G46): a window's. With GRACEUI_EVENT_WINDOW, and with the key, character, pointer and pad events of
   * a window (the pointer in its content's pixels), the window; 0 for a holder's events. An event smaller than this
   * never gets a window's events, and its mod can make no window. */
  uint64_t panel_id;
  uint32_t window_event;  /* GRACEUI_EVENT_WINDOW: GRACEUI_WINDOW_* */
  uint32_t window_why;    /* with GRACEUI_WINDOW_CLOSED: GRACEUI_WINDOW_BY_* */
  float window_width;     /* opened and resized: its content's size now, in the display's pixels */
  float window_height;
  /* From ABI 1.17 (D369): a capture's end. With GRACEUI_EVENT_CAPTURED, its ticket, how it went and, taken, the
   * picture's size. An event smaller than this never gets it, and its mod can ask for no capture. */
  uint64_t ticket;
  uint32_t capture_status;  /* GRACEUI_CAPTURE_* */
  uint32_t picture_width;   /* with GRACEUI_CAPTURE_OK: in pixels, 512 on its longer side at most */
  uint32_t picture_height;
  uint32_t reserved117;     /* 0 */
  /* From ABI 1.18 (D373): with GRACEUI_CAPTURE_OK for a capture asked with GRACEUI_CAPTURE_BYTES, the JPEG's length in
   * bytes, held for take_capture; 0 for any other end. An event smaller than this never gets a bytes capture's end, and
   * its mod can ask for none. */
  uint64_t picture_bytes;
  /* From ABI 1.23 (D434): with GRACEUI_EVENT_PICTURE, how it went; ready, the texture's size is in picture_width and
   * picture_height. An event smaller than this never gets it, and its mod can show no picture. */
  uint32_t picture_status;  /* GRACEUI_PICTURE_* */
  uint32_t reserved123;     /* 0 */
  /* From ABI 1.27 (D520): with GRACEUI_EVENT_LIST, what was chosen; the panel is in panel_id. An event smaller than this
   * never gets it, and its mod can give no list. */
  uint32_t list_event;      /* GRACEUI_LIST_* */
  /* From ABI 1.29 (D530), in a word that was reserved: with GRACEUI_EVENT_TAP, how the tap in `ticket` ended. */
  uint32_t tap_end;         /* GRACEUI_TAP_END_* */
} GraceUiEvent;

/* What the player did in a list (GraceUiEvent.list_event, ABI 1.27). */
#define GRACEUI_LIST_ROW 1u  /* pressed a row that is not off: its id in `frame` */
#define GRACEUI_LIST_TAB 2u  /* turned to another tab: its id in `frame`. The mod answers with that tab's rows */
#define GRACEUI_LIST_BACK 3u /* Escape or B, `frame_length` 0: the mod goes a step back, or lets go of the input. Never
                                with "back": false */

/* What happened to a window (GraceUiEvent.window_event, ABI 1.16). */
#define GRACEUI_WINDOW_OPENED 1u
#define GRACEUI_WINDOW_CLOSED 2u
#define GRACEUI_WINDOW_FOCUSED 3u   /* its keys and pad come to it from now */
#define GRACEUI_WINDOW_UNFOCUSED 4u /* a key or a pad button held then: its release still comes (since 0.2.141) */
#define GRACEUI_WINDOW_RESIZED 5u   /* submit lists for its new size */
/* Why it closed (window_why). */
#define GRACEUI_WINDOW_BY_CLOSE_BUTTON 1u
#define GRACEUI_WINDOW_BY_ESCAPE 2u
#define GRACEUI_WINDOW_BY_DESKTOP 3u /* the player closed GraceUI's desktop, or it closed for them (their exit) */
#define GRACEUI_WINDOW_BY_DANGER 4u
#define GRACEUI_WINDOW_BY_MOD 5u     /* hide_panel */

/* How a capture went (GraceUiEvent.capture_status, ABI 1.17, D369). */
#define GRACEUI_CAPTURE_OK 1u       /* taken and kept under its key, its picture and thumbnail replacing the key's; for
                                       GRACEUI_CAPTURE_BYTES, its JPEG held for take_capture, never kept (D373) */
#define GRACEUI_CAPTURE_OVERLAID 2u /* not taken: a hook put on Present after GraceUI's leads to it, and may have drawn
                                       into the frame (an overlay of another program's); nothing is kept */
#define GRACEUI_CAPTURE_FAILED 3u   /* not taken: the frame changed size or format, the device was lost, the objects
                                       could not be made, its key was forgotten meanwhile, or the files not written */
#define GRACEUI_CAPTURE_OFF 4u      /* not taken: the player turned the mod's pictures off on GraceUI's Mods page */

/* How show_picture went (GraceUiEvent.picture_status, ABI 1.23, D434). A newer ask's word alone is told, and nothing is
 * told of a picture the mod let go. */
#define GRACEUI_PICTURE_READY 1u     /* drawn from now wherever the mod's lists name its texture */
#define GRACEUI_PICTURE_NOT_THERE 2u /* no picture of that key, one kept without GRACEUI_CAPTURE_PANEL, its file not
                                        whole, or its texture refused by the graphics device */
#define GRACEUI_PICTURE_OFF 3u       /* the player turned the mod's pictures off on GraceUI's Mods page */
#define GRACEUI_PICTURE_GONE 4u      /* it was ready, and is drawn no more: forgotten (forget_pictures), or the player
                                        turned the mod's pictures off. (GraceUI's drawing off for the session answers
                                        GRACEUI_INACTIVE to every call, as ever) */

/* ---- Pictures (ABI 1.17, D369; proposal 0021 §3): a capture of the game's frame, or a crop of it, as it was before
 * GraceUI's own overlay drew (no menu, panel, notice or chat box in it), kept in GraceUI's store,
 * Game\GraceUI\user\pictures\<mod id>\<key>.jpg (512 pixels on its longer side at most, mapped to SDR in HDR) with
 * <key>.thumb beside it (96 by 96 pixels of GraceUI's own format), never in the mod's folder. GraceUI shows a picture in
 * this PC's views only, never sends it anywhere, and never puts one in a log or a report. A mod's pictures are held to
 * 256 MiB; the player may turn them off (GRACEUI_CAPTURE_OFF). */
#define GRACEUI_CAPTURE_CROP 1u /* GraceUiCaptureRequest.flags: the crop is set (else the whole frame) */
/* From ABI 1.18 (D373): the capture's JPEG is handed to the mod that asked it, for its own use (a vision model it
 * sends it to, under its own rules and the player's consent), and is never kept in GraceUI's store, counted in its 256
 * MiB, or shown in a view; its key is not read. Its longer side is `longest_side` (64 to 2,048; 0 asks 1,280), never
 * more than the crop's own. Its end's picture_bytes is its length; take_capture copies it into the mod's buffer, within
 * 10 s of the end, after which, or at a disconnect, it is let go. The player's Pictures switch turns these off too
 * (GRACEUI_CAPTURE_OFF), and GraceUI's Mods page counts the pictures each mod has taken as bytes this session. */
#define GRACEUI_CAPTURE_BYTES 2u
/* From ABI 1.23 (D434): the picture is kept so that show_picture can draw it in the mod's own panels too: its pixels as
 * they are, in <key>.panel beside its JPEG (up to 768 KiB, counted in the mod's 256 MiB). Not with
 * GRACEUI_CAPTURE_BYTES. A key captured again without it is no longer there for show_picture. */
#define GRACEUI_CAPTURE_PANEL 4u

typedef struct GraceUiCaptureRequest {
  uint32_t size;          /* sizeof(GraceUiCaptureRequest) */
  uint32_t flags;         /* GRACEUI_CAPTURE_* flags: GRACEUI_CAPTURE_CROP */
  float crop_x;           /* with GRACEUI_CAPTURE_CROP: the crop's top left, 0 to 1 of the frame's width and height */
  float crop_y;
  float crop_w;           /* its size, 1/16 to 1 of the frame's; the crop inside the frame */
  float crop_h;
  const char* key;        /* the picture's name: 1 to 64 of a-z, 0-9, '.', '_' and '-' (not "." or "..", nor a device's
                             name, such as "nul", before its first '.'); a key captured again replaces its picture.
                             Not read with GRACEUI_CAPTURE_BYTES */
  uint64_t key_length;
  /* From ABI 1.18 (D373): with GRACEUI_CAPTURE_BYTES, the picture's longer side at most, 64 to 2,048 pixels; 0, or a
   * request too small to hold it, asks 1,280. */
  uint32_t longest_side;
  uint32_t reserved118;   /* 0 */
} GraceUiCaptureRequest;

/* One of the mod's kept pictures, for its own panels (show_picture, ABI 1.23, D434). */
typedef struct GraceUiPictureRequest {
  uint32_t size;          /* sizeof(GraceUiPictureRequest) */
  uint32_t longest_side;  /* the texture's longer side at most, 16 to 512 pixels, so that it is drawn as large as it is and
                             stays sharp; 0: as the picture is kept. Never enlarged */
  const char* key;        /* the picture's name, as captured (GRACEUI_CAPTURE_PANEL) */
  uint64_t key_length;    /* 0: the mod shows none from now */
} GraceUiPictureRequest;

/* ---- A space (D75, D81, D169): the mod's pages, topics and commands, as the bridge protocol's frames (§6). The same
 * JSON frames as the browser's WebSocket cross the ABI, so a space has one code path for both views. GraceUI routes and
 * checks; the space validates its own commands (invariant 3). Each of register_pages, publish, poll and answer may be
 * called from any thread of the mod's, during GraceUI's warm-up too, but never from DllMain; none waits for a view. */
#define GRACEUI_VIEW_GAME 1u    /* the in-game menu shows the space */
#define GRACEUI_VIEW_BROWSER 2u /* the browser view serves it: GraceUI's server runs while a space asks (§7.2 item 1) */
#define GRACEUI_FRAME_FROM_PAGE_MAX 16384u /* a frame from a view: a sub, an unsub or a cmd, at most this many bytes */
#define GRACEUI_UPLOAD_MAX 33554432u       /* an uploaded file, at most 32 MiB (ABI 1.6, D226) */
#define GRACEUI_FRAME_TO_PAGE_MAX 262144u  /* a frame to a view: a state, rows or a result, at most this many bytes */
#define GRACEUI_ANSWER_DEADLINE_MS 10000u  /* a command unanswered this long is answered internal by GraceUI */
#define GRACEUI_SLOW_ANSWER_DEADLINE_MS 90000u  /* one the space's page data names in slow_commands (protocol 1.6,
                                                   D216): a model's draft, answered within this */

typedef struct GraceUiSpaceDesc {
  uint32_t size;      /* set by the caller to sizeof(GraceUiSpaceDesc) */
  uint32_t views;     /* GRACEUI_VIEW_*, one or both */
  uint32_t version;   /* the space's version, GRACEUI_VERSION_PACK, named in welcome */
  uint32_t reserved;  /* 0 */
  const char* pages;  /* its page data, space_pages as UTF-8 JSON (D160): its "space" is the mod's id */
  uint64_t pages_length;
  const char* settings; /* its settings description, settings_description as UTF-8 JSON (§6.9) */
  uint64_t settings_length;
  const char* increment; /* the increment the space is at ("0.2"), named in welcome */
  uint64_t increment_length;
} GraceUiSpaceDesc;

/* ---- A file for the browser (ABI 1.24, D464). A space whose page data names a command in download_commands (protocol
 * 1.39; in sensitive_commands too) may answer it with a file: the page that asked gets it, and the browser saves it as
 * any download. On this PC's browser alone, never a paired device. The game's menu sends the command too, its frame's
 * "view" being "game" (D224): it has nowhere to save a file, so the mod answers it with answer, having done what suits
 * the game, such as opening the folder. GraceUI takes the bytes, never a path, holds them in memory alone, and lets
 * them go once the page has them, after GRACEUI_FILE_WAIT_MS, or when the page closes: a mod that wrote a file to make
 * them may delete it as soon as answer_file returns. One that takes long to make: name the command in slow_commands
 * too, for 90 s. */
#define GRACEUI_FILE_MAX 67108864u    /* a file's bytes, at most 64 MiB */
#define GRACEUI_FILE_NAME_MAX 80u
#define GRACEUI_FILE_WAIT_MS 60000u   /* a page fetches its file at once; one it never fetched is let go after this */

typedef struct GraceUiFile {
  uint32_t size;        /* set by the caller to sizeof(GraceUiFile) */
  uint32_t reserved;    /* 0 */
  const char* name;     /* the name the browser saves it under: letters, digits, spaces, '.', '_' and '-', the first a
                           letter or a digit, ending in .7z, .zip, .txt, .json or .toml; never a path */
  uint64_t name_length; /* 1 to GRACEUI_FILE_NAME_MAX */
  const uint8_t* bytes; /* the file's bytes, copied before answer_file returns */
  uint64_t length;      /* 1 to GRACEUI_FILE_MAX */
} GraceUiFile;

/* ---- A map's tiles (ABI 1.12, D295 to D299; proposal 0016). A space whose page data declares maps draws each on a
 * page's map block; the view asks for the tiles it shows, and GraceUI asks the space for each one it does not hold, as
 * a GRACEUI_EVENT_TILE, which the mod answers with answer_tile from any of its threads, once. GraceUI has already held
 * the request to what the map declares (its levels and their grids), so the space answers only for its own revision:
 * the tile's bytes; none (nothing of it is shown, or the space has nothing yet: answer none at once, then publish a new
 * revision when it has); or stale, for a revision no longer current. Unanswered after GRACEUI_TILE_DEADLINE_MS the view
 * has none for now, and a late answer is GRACEUI_TOO_LATE; at most GRACEUI_TILES_WAITING requests of a space's wait at
 * once (the next view's request is told to come back). GraceUI keeps answered tiles in memory, never on disk, until the
 * map's revision topic is published with a new rev.
 *
 * The formats (D297): an image tile is GRACEUI_TILE_PIXELS square, RGBA8, rows top first, no padding; a height tile is
 * GRACEUI_TILE_SAMPLES square, int16 little-endian, rows top first, each the height in decimetres, its edges shared with
 * the tiles beside it, GRACEUI_HEIGHT_NOT_SHOWN where nothing is shown (never drawn) and GRACEUI_HEIGHT_NO_GROUND where
 * the space has no ground read (drawn level with the ground around it). */
#define GRACEUI_TILE_BYTES 1u /* answer_tile: the tile's bytes, `length` its kind's */
#define GRACEUI_TILE_NONE 2u  /* nothing to draw: no bytes */
#define GRACEUI_TILE_STALE 3u /* the request's revision is no longer the map's: no bytes */
#define GRACEUI_TILE_PIXELS 256u
#define GRACEUI_TILE_SAMPLES 65u
#define GRACEUI_TILE_IMAGE_LENGTH 262144u /* 256 × 256 × 4 */
#define GRACEUI_TILE_HEIGHT_LENGTH 8450u  /* 65 × 65 × 2 */
#define GRACEUI_HEIGHT_NOT_SHOWN (-32768)
#define GRACEUI_HEIGHT_NO_GROUND (-32767)
#define GRACEUI_TILE_DEADLINE_MS 10000u
#define GRACEUI_TILES_WAITING 8u

typedef struct GraceUiTile {
  uint32_t size;        /* set by the caller to sizeof(GraceUiTile) */
  uint32_t status;      /* GRACEUI_TILE_* */
  const uint8_t* bytes; /* with GRACEUI_TILE_BYTES: the tile, copied before answer_tile returns; else null */
  uint64_t length;      /* its length: GRACEUI_TILE_IMAGE_LENGTH or _HEIGHT_LENGTH as the request's kind; else 0 */
} GraceUiTile;

/* ---- World-state providers (D78): every claim of every provider is combined. */

#define GRACEUI_WORLD_DANGER 1u
#define GRACEUI_WORLD_LOADING 2u
#define GRACEUI_WORLD_GAME_MENU 4u   /* a game menu, or the game's own text entry, is open */
#define GRACEUI_WORLD_TITLE 8u       /* the title screen */
#define GRACEUI_WORLD_MULTIPLAYER 16u
#define GRACEUI_WORLD_ANTI_CHEAT 32u /* the provider found an anti-cheat: the browser view closes for the session (D81) */

typedef struct GraceUiWorldState {
  uint32_t size;
  uint32_t flags;  /* GRACEUI_WORLD_* */
} GraceUiWorldState;

/* ---- log (cap "log", ABI 1.14, D323). One line in GraceUI's log, "<the mod's id> <info|warning|error>: <text>": the
 * debugger's output and GraceUI\user\graceui.log, which a player may send with a report, so a text holds nothing
 * personal (PV3); a line that seems to name a place on the player's PC, a network address other than loopback's, an
 * e-mail address, a SteamID or a key (D348) is left out of the file and the Log page, as GraceUI's own are. From
 * GraceUI 0.2.128 (D352) a mod's text is judged whole, before it is cut, and such a line is left out of the debugger's
 * output too, a line saying so in its place.
 * The text is UTF-8 of 1 to 4096 bytes, its control characters made spaces, cut with an ellipsis to fit one of
 * GraceUI's lines (160 bytes with its id and level); copied before the call returns. Any thread of the mod's but the
 * present thread's callbacks; it never waits. GRACEUI_OK; _REFUSED for a level not below, or a text empty, longer or
 * not UTF-8; _FULL past the mod's budget, 32 lines at once and then 8 a second (EST): the line is dropped, and the
 * mod's next line that is taken is preceded by one saying how many were. GRACEUI_INACTIVE while GraceUI is, the
 * notice-only mode included, where notice alone is callable (D88). */

#define GRACEUI_LOG_INFO 0u
#define GRACEUI_LOG_WARNING 1u
#define GRACEUI_LOG_ERROR 2u

/* ---- The browser view's state (cap "browser-view", ABI 1.22, D408), in the game and out of it. */

#define GRACEUI_NO_TAB_YET 0xFFFFFFFFFFFFFFFFull /* idle_ms: no tab has connected since GraceUI started */

typedef struct GraceUiBrowserView {
  uint32_t size;        /* set by the caller to sizeof(GraceUiBrowserView) */
  uint32_t port;        /* the port it is served on, at 127.0.0.1; 0 while it is not served */
  uint32_t tabs;        /* this PC's browser tabs connected now; a paired device's is not counted */
  uint32_t serve_only;  /* 1 after GraceUI_ServeOnly, 0 in the game */
  uint64_t idle_ms;     /* since the last of them left: 0 while one is connected, GRACEUI_NO_TAB_YET if none has come */
} GraceUiBrowserView;

/* A slot whose place is kept for a later increment, which gives it its type: until then it answers GRACEUI_NOT_YET, and
 * a mod never calls it. */
typedef GraceUiStatus (*GraceUiReservedSlot)(GraceUiConsumer consumer, const void* reserved);

/*
 * ABI 1's table (D73, D131), in D73's order. Each slot answers GRACEUI_NOT_CONNECTED for a handle that names no
 * connected mod, then GRACEUI_INACTIVE while GraceUI is inactive (notice excepted in notice-only mode), then
 * GRACEUI_NOT_YET where this GraceUI does not provide it. GraceUI 0.1 provides every slot but three of the bridge
 * protocol's four (register_pages, publish, answer) and log, and its poll gives hotkey events alone (D155); GraceUI 0.2
 * provides the protocol's three and poll's protocol events (D169), and log is declared for the increment that builds
 * it (GraceUI 0.2.100, ABI 1.14, D323); GraceUI 0.2.1 (ABI 1.1) adds set_caret and poll's holder events (D176);
 * GraceUI 0.2.2 (ABI 1.2) connect's display fields, poll's display event and scaled faces (D180), with no new slot.
 */
typedef struct GraceUiApi1 {
  uint32_t size;             /* the table's size in this GraceUI: a slot exists only if it ends within it */
  uint32_t abi_minor;        /* ABI 1's minor in this GraceUI */
  uint32_t graceui_version;  /* GraceUI_Version() */
  uint32_t reserved;         /* 0 */

  /* 1 if this GraceUI provides the feature named (GRACEUI_CAP_*), else 0, whatever the session's state. */
  uint32_t (*has_cap)(const char* name, uint64_t name_length);

  /* Connects a mod: GRACEUI_OK, _TOO_OLD (with a notice naming the mod and both versions, and one log line),
   * _DUPLICATE_ID, _INACTIVE (with the reason) or _REFUSED (with the reason), never silence. With GRACEUI_OK and with
   * GRACEUI_INACTIVE the mod is connected and has its handle; nothing else connects it. */
  GraceUiStatus (*connect)(const GraceUiConnectRequest* request, GraceUiConnectAnswer* answer);

  /* The handle's mod is no longer connected: its notices are withdrawn, and its id is free again. */
  GraceUiStatus (*disconnect)(GraceUiConsumer consumer);

  /* The mod's one space (above), copied before it returns: GRACEUI_OK; _REFUSED (its JSON fails the protocol's
   * decoders, its pages and settings disagree or a default fails, its "space" is not the mod's id, no known view);
   * _DUPLICATE_ID (the mod, or another mod, has registered this space already); _FULL (16 spaces); _INACTIVE in the
   * notice-only mode, where no server runs beside an anti-cheat. Since GraceUI 0.2 (GRACEUI_CAP_PAGES). */
  GraceUiStatus (*register_pages)(GraceUiConsumer consumer, const GraceUiSpaceDesc* space);
  /* A state or rows frame of the mod's own space ({"v":1,"t":"state","space":…,"topic":…,"rev":…,"body":{…}}), at
   * most GRACEUI_FRAME_TO_PAGE_MAX bytes, copied: GRACEUI_OK (dropped if no view watches the topic); _REFUSED (another
   * space's, a topic it does not declare or not of its shape, too long, not a frame); _NOT_YET before register_pages. */
  GraceUiStatus (*publish)(GraceUiConsumer consumer, const char* frame, uint64_t frame_length);
  /* The mod's next event, at once: GRACEUI_OK with one (GRACEUI_EVENT_NONE if nothing is waiting), or _REFUSED for an
   * event that is null or below its first size. Call it until it gives GRACEUI_EVENT_NONE; it never waits (D155).
   * Hotkeys come first, then the space's events (D169), each frame written into the event's buffer; a buffer too small
   * answers GRACEUI_FULL with frame_length the size needed, and the event waits for the next call. */
  GraceUiStatus (*poll)(GraceUiConsumer consumer, GraceUiEvent* event);
  /* The result frame of the command `reply` names ({"v":1,"t":"result","space":…,"id":…,"ok":true}, or with "error"
   * and an optional "body", whose "detail" gives the reason in words, never a secret): GraceUI sets its space and id
   * and routes it to the one view that asked. GRACEUI_OK; _REFUSED (not a result with ok or an error, too long, or a
   * reply that is unknown, answered already or past GRACEUI_ANSWER_DEADLINE_MS, which GraceUI answered internal; or the
   * browser view could not take it, and the command still waits for another: since GraceUI 0.2.175, D475). */
  GraceUiStatus (*answer)(GraceUiConsumer consumer, uint64_t reply, const char* frame, uint64_t frame_length);

  /* A texture, in the mod's registration window: GRACEUI_OK with its id, _REFUSED (a format, size or row length
   * GraceUI does not take), _FULL (over the mod's budget or the session's) or _TOO_LATE (after its first submit). */
  GraceUiStatus (*register_texture)(GraceUiConsumer consumer, const GraceUiTextureDesc* texture, uint64_t* texture_id);
  /* A face for the shared atlas, before warm-up: GRACEUI_OK with its id, _REFUSED (not a TrueType or OpenType file,
   * a size outside 6 to 128 pixels, bad ranges), _FULL or _TOO_LATE. */
  GraceUiStatus (*register_face)(GraceUiConsumer consumer, const GraceUiFaceDesc* face, uint32_t* face_id);
  /* A face's glyphs in the shared atlas: GRACEUI_OK, _NOT_READY before warm-up, or _REFUSED for an unknown face. */
  GraceUiStatus (*glyph_table)(GraceUiConsumer consumer, uint32_t face_id, GraceUiGlyphTable* table);
  /* A panel, hidden: GRACEUI_OK with its id, _REFUSED or _FULL (GRACEUI_PANELS_PER_MOD). A panel is never freed while
   * its mod is connected: move or resize it with set_panel_bounds (ABI 1.15) rather than make another. */
  GraceUiStatus (*create_panel)(GraceUiConsumer consumer, const GraceUiPanelDesc* panel, uint64_t* panel_id);
  /* The panel's next draw list (above): GRACEUI_OK or _REFUSED. The mod's first submit closes its registration
   * window. */
  GraceUiStatus (*submit)(GraceUiConsumer consumer, uint64_t panel_id, const GraceUiDrawList* list);
  GraceUiStatus (*show_panel)(GraceUiConsumer consumer, uint64_t panel_id);
  /* Hiding a panel that holds input ends its holder (released). */
  GraceUiStatus (*hide_panel)(GraceUiConsumer consumer, uint64_t panel_id);
  /* GRACEUI_OK with the answer, given at once (D77): granted, refused naming the holder, or not now with the reason;
   * nothing queues and nothing deposes the holder. The player's exit (a second press of the menu key within 2 s of
   * "<mod> has the controls", or Escape held 1 s) always ends a holder. _REFUSED for a request that names no panel of
   * the mod's that may take input, or a kind that does not suit its layer. */
  GraceUiStatus (*request_input)(GraceUiConsumer consumer, const GraceUiInputRequest* request,
                                 GraceUiInputAnswer* answer);
  /* Gives input back if the mod holds it; GRACEUI_OK either way. */
  GraceUiStatus (*release_input)(GraceUiConsumer consumer);
  /* A hotkey (above): GRACEUI_OK with its id, bound; GRACEUI_UNBOUND with its id, registered but unbound (D164); _REFUSED (a reserved key, an
   * unknown modifier, Alt+F4, an action that is not an id or already the mod's, a name that is not 1 to 64 bytes of
   * UTF-8, a key with no place on the keyboard, a pad chord that is not two different buttons); _FULL
   * (GRACEUI_HOTKEYS_PER_MOD, or the session's); _NOT_YET for a pad chord from a mod built before ABI 1.3. With a key
   * and a chord, _UNBOUND if either is taken; the other still fires it. */
  GraceUiStatus (*register_hotkey)(GraceUiConsumer consumer, const GraceUiHotkeyDesc* hotkey, uint32_t* hotkey_id);

  /* Shows, replaces or withdraws one of the mod's notices: GRACEUI_OK, _REFUSED (a text that is not UTF-8, too long,
   * or empty without a key) or _FULL (GRACEUI_NOTICES_PER_MOD showing). Callable in the anti-cheat's notice-only mode,
   * after connect answered GRACEUI_INACTIVE with GRACEUI_INACTIVE_ANTI_CHEAT (D88). */
  GraceUiStatus (*notice)(GraceUiConsumer consumer, const GraceUiNotice* notice);

  /* The mod's claims as a world-state provider (D78), replacing its earlier ones; every provider's are combined, and
   * any provider's danger or loading ends the input holder (invariant 9). GRACEUI_OK or _REFUSED (an unknown flag). */
  GraceUiStatus (*set_world_state)(GraceUiConsumer consumer, const GraceUiWorldState* state);
  GraceUiStatus (*log)(GraceUiConsumer consumer, uint32_t level, const char* text, uint64_t text_length);

  /* ---- ABI 1.1 (GraceUI 0.2.1, D176). */

  /* Where the text caret of the mod's field is, so that GraceUI places the IME's composition and candidate windows at
   * it while the mod holds input (§5.6): GRACEUI_OK; _REFUSED (a panel not the mod's, or a caret not finite). Height 0
   * clears it. Only the holder's caret counts: one set while the mod does not hold input is answered OK and ignored,
   * and the caret ends with its holder, so a mod sets it while it holds (each frame its field has the caret). A desktop
   * window's counts while the window has the focus (since 0.2.141; set it again when it is told the focus is back).
   * Since GraceUI 0.2.1 (GRACEUI_CAP_HOLDER_EVENTS). */
  GraceUiStatus (*set_caret)(GraceUiConsumer consumer, const GraceUiCaret* caret);

  /* ---- ABI 1.4 (GraceUI 0.2.16, D210). */

  /* One of the mod's hotkeys as the player has bound it now (above): GRACEUI_OK; _REFUSED (an id not the mod's, or a
   * binding that is null or smaller than 1.4's). Since GraceUI 0.2.16 (GRACEUI_CAP_HOTKEY_BINDINGS). */
  GraceUiStatus (*describe_hotkey)(GraceUiConsumer consumer, uint32_t hotkey_id, GraceUiHotkeyBinding* binding);

  /* ---- ABI 1.5 (GraceUI 0.2.17, D212). */

  /* A wait handle for the mod's events (D71), so that its thread waits for GraceUI instead of polling on a timer:
   * GRACEUI_OK with `*event` a Win32 HANDLE of the mod's own (SYNCHRONIZE access: wait on it, close it when done; ask
   * again for another), or _REFUSED (event null), _FAULT (Windows made no event). GraceUI sets the event, auto-reset,
   * whenever something is kept for the mod's poll: a hotkey's press or change, a holder's event, a view's watch,
   * unwatch or command, the display event; and once when it is asked for. So a mod waits on it, then polls until
   * GRACEUI_EVENT_NONE, then waits again; a wake with nothing to poll can happen and costs one poll. GraceUI never calls
   * the mod's code to wake it. One event for the connection's life; since GraceUI 0.2.17 (GRACEUI_CAP_WAKE). */
  GraceUiStatus (*wake_event)(GraceUiConsumer consumer, void** event);

  /* ---- ABI 1.8 (GraceUI 0.2.52, D259). */

  /* Sets, replaces or clears (a null callback) the callback that draws one of the mod's panels each frame (above):
   * GRACEUI_OK; _REFUSED (a panel not the mod's, or with a list, which GraceUI draws (set_panel_list); a hook null or
   * below its size, capacities outside their bounds, a callback set while the mod's are suspended (clearing one is taken), or called from inside a callback); _FULL (GRACEUI_PRESENT_HOOKS_PER_MOD, or the
   * session's). Setting one closes the mod's registration window, as its first submit does. It may wait for the frame
   * being drawn to end; GraceUI's present thread never waits for it. Since GraceUI 0.2.52 (GRACEUI_CAP_ON_PRESENT). */
  GraceUiStatus (*set_on_present)(GraceUiConsumer consumer, uint64_t panel_id, const GraceUiPresentHook* hook);

  /* ---- ABI 1.10 (GraceUI 0.2.69, D276). */

  /* Opens Steam's floating keyboard beside the field of the mod's that holds input (above), or with a null keyboard
   * closes the one GraceUI opened for it: GRACEUI_OK (shown, or closed or none to close); _UNAVAILABLE (no keyboard to
   * show here: GraceUI's log says why); _REFUSED (the mod does not hold input, a panel not the mod's, a mode not
   * above, a field not finite or not more than 0 wide and high, a keyboard below its size, or called from inside a
   * callback). It may take a moment, as Steam's call does: call it from the mod's own thread. Since GraceUI 0.2.69
   * (GRACEUI_CAP_PAD_KEYBOARD). */
  GraceUiStatus (*pad_keyboard)(GraceUiConsumer consumer, const GraceUiPadKeyboard* keyboard);

  /* ---- ABI 1.11 (GraceUI 0.2.72, D280). */

  /* Pauses (enabled 0) or resumes (any other) one of the mod's own hotkeys, such as while the game's own menu is
   * open: GRACEUI_OK, also when it was so already; _REFUSED (a hotkey id that is not the mod's, or called from inside a
   * callback). Paused, the hotkey neither fires nor keeps its key or pad chord from the game; the player's binding
   * stays, held against other hotkeys, and the Hotkeys page says it is paused. A press under way stays whole on the
   * side that saw it begin: one the hotkey took stays hidden from the game until released, and one the game saw begin
   * reaches the game until released and fires nothing. No GRACEUI_EVENT_HOTKEY_CHANGED; a reconnect starts every
   * hotkey live. It never waits on the game: call it from any of the mod's threads. Since GraceUI 0.2.72
   * (GRACEUI_CAP_HOTKEY_PAUSE). */
  GraceUiStatus (*set_hotkey_enabled)(GraceUiConsumer consumer, uint32_t hotkey_id, uint32_t enabled);

  /* ---- ABI 1.12 (GraceUI 0.2.83, D298). */

  /* The answer to a GRACEUI_EVENT_TILE (above), from any of the mod's threads, its bytes copied before it returns:
   * GRACEUI_OK; _REFUSED (a reply that names no tile request of the mod's waiting, answered already, a status not
   * above, or bytes that are null or not the request's kind's length, or any with none or stale: the request still
   * waits for a right answer within its time; or called from inside a callback); _TOO_LATE (the request was not
   * answered within GRACEUI_TILE_DEADLINE_MS, and its view had none for now). Since GraceUI 0.2.83
   * (GRACEUI_CAP_TILES). */
  GraceUiStatus (*answer_tile)(GraceUiConsumer consumer, uint64_t reply, const GraceUiTile* tile);

  /* ---- ABI 1.15 (GraceUI 0.2.126, D350). */

  /* Moves or resizes the mod's panel in place: `bounds`'s anchor, x, y, width and height, as create_panel takes them;
   * its layer and flags must be the panel's own, which a panel keeps for its life. Its id, whether it is shown, its
   * newest list and any holder it has all stay; from GraceUI's next frame the panel is drawn there, a list made for the
   * old size clipped to the new, until the mod submits one for it (a list is checked against the panel's size when it
   * is submitted). It takes none of the mod's room, so a mod follows each GRACEUI_EVENT_DISPLAY with its panels' new
   * bounds rather than new panels. From any of the mod's threads, never from a present callback; it never waits on the
   * game. GRACEUI_OK; _REFUSED (a panel that is not the mod's, bounds create_panel would refuse, or another layer or
   * flags). Since GraceUI 0.2.126 (GRACEUI_CAP_PANEL_BOUNDS). */
  GraceUiStatus (*set_panel_bounds)(GraceUiConsumer consumer, uint64_t panel_id, const GraceUiPanelDesc* bounds);

  /* ---- ABI 1.16 (GraceUI 0.2.129, G46). */

  /* Makes a window, closed: GRACEUI_OK with its panel id; _REFUSED (a description that is not valid, a key the mod
   * already gave another window, or a mod whose poll would not hold a window's events: one built before ABI 1.16);
   * _FULL (GRACEUI_PANELS_PER_MOD, or the session's). submit, set_on_present, set_caret, set_panel_bounds (within
   * GraceUI's area) and hide_panel (which closes it) take its id as a panel's; show_panel and request_input refuse it.
   * Since GraceUI 0.2.129 (GRACEUI_CAP_WINDOWS). */
  GraceUiStatus (*create_window)(GraceUiConsumer consumer, const GraceUiWindowDesc* window, uint64_t* panel_id);
  /* Opens the mod's window at the front of GraceUI's desktop, with the keyboard and the pad, opening the desktop if it
   * is closed: answered at once, as request_input is: granted; refused naming the holder (an in-game panel holds
   * input); or not now with why (danger, loading, the game's menu, GraceUI not ready). GRACEUI_OK with the answer;
   * _REFUSED for a panel that is not one of the mod's windows. Since GraceUI 0.2.129 (GRACEUI_CAP_WINDOWS). */
  GraceUiStatus (*open_window)(GraceUiConsumer consumer, uint64_t panel_id, GraceUiInputAnswer* answer);

  /* ---- ABI 1.17 (GraceUI 0.2.136, D369). */

  /* Asks for a capture of the game's frame (Pictures, above), taken at a later frame: answered at once, GRACEUI_OK with
   * its ticket (from 1, never reused in the session), whose end comes to poll as GRACEUI_EVENT_CAPTURED; _BUSY (three
   * of the mod's captures are waiting, in flight or not yet told); _REFUSED (a request that is not valid, a mod whose
   * poll would not hold a capture's end, built before ABI 1.17, or the mod's pictures at their 256 MiB until it forgets
   * some); _INACTIVE. From any of the mod's threads, never from a present callback; it never waits on the game. Since
   * GraceUI 0.2.136 (GRACEUI_CAP_PICTURES). */
  GraceUiStatus (*capture)(GraceUiConsumer consumer, const GraceUiCaptureRequest* request, uint64_t* ticket);
  /* Deletes the mod's pictures whose keys start with `prefix` (all of them for an empty one), at once: their files
   * are gone when it returns. Its captures waiting under the prefix are dropped, each told GRACEUI_CAPTURE_FAILED, and
   * one in flight under it is not kept. GRACEUI_OK; _REFUSED (a prefix of other characters, or longer than a key). From
   * any of the mod's threads, never from a present callback. Since GraceUI 0.2.136 (GRACEUI_CAP_PICTURES). */
  GraceUiStatus (*forget_pictures)(GraceUiConsumer consumer, const char* prefix, uint64_t prefix_length);

  /* ---- ABI 1.18 (GraceUI 0.2.138, D373). */

  /* Copies a bytes capture's JPEG (GRACEUI_CAPTURE_BYTES, its end GRACEUI_CAPTURE_OK) into `buffer`, `*length` its
   * size, and lets it go: GRACEUI_OK; _FULL, `*length` its size and nothing copied, for a buffer smaller than it (it is
   * kept); _REFUSED for a ticket not the mod's, not held (taken, past its 10 s, or never bytes), or a null length. From
   * any of the mod's threads, never from a present callback. Since GraceUI 0.2.138 (GRACEUI_CAP_PICTURE_BYTES). */
  GraceUiStatus (*take_capture)(GraceUiConsumer consumer, uint64_t ticket, uint8_t* buffer, uint64_t capacity,
                                uint64_t* length);

  /* ---- ABI 1.19 (GraceUI 0.2.139, D374). */

  /* Changes what the mod's holder takes (GRACEUI_WANT_*, one or more) while it holds input from request_input, its
   * hold kept, so that it may give the mouse to the game for a while (the camera turning while a chat box stays open)
   * and take it back. A device dropped is the game's at once: anything of it held then stays hidden from the game until
   * released (invariant 8), and a press the holder saw still ends in its events. Dropping the mouse hides the pointer
   * and frees the cursor. A device taken back is the holder's from its next read, a press held then reaching the holder
   * only once released and pressed again; the mouse taken back shows the pointer where it was hidden. GRACEUI_OK, also
   * when nothing changes or the mod holds no input (nothing is done: its holder's end is in its events); _REFUSED
   * (wants that are 0 or name another device, or called from inside a callback). From any of the mod's threads; it
   * never waits on the game. Since GraceUI 0.2.139 (GRACEUI_CAP_POINTER). */
  GraceUiStatus (*set_input_wants)(GraceUiConsumer consumer, uint32_t wants);
  /* The shape of the pointer GraceUI draws for the mod's holder (GRACEUI_POINTER_*), from its next frame until the mod
   * sets another, the hold goes to another of its panels or the holder ends; each starts with the arrow. GRACEUI_OK, also while the mod holds no input
   * with the mouse (then ignored, as set_caret is); _REFUSED (a shape not above, or called from inside a callback).
   * From any of the mod's threads; it never waits on the game. Since GraceUI 0.2.139 (GRACEUI_CAP_POINTER). */
  GraceUiStatus (*set_pointer_shape)(GraceUiConsumer consumer, uint32_t shape);

  /* ---- ABI 1.20 (GraceUI 0.2.140, D375). */

  /* Opens GraceUI's menu on `page` (its id, 1 to 64 bytes), a page of the mod's own space that the game's menu shows,
   * as the page's key would (D306): answered at once, as request_input is. If the mod holds input, its holder hands it
   * to the menu in one step, ending with GRACEUI_CLOSED_OPEN_PAGE (in its events, after its others), and a key or button
   * held then reaches neither the game nor the menu until released (invariant 8). Granted: the menu is open on the page
   * (a menu open already moves to it). Refused naming the holder: another mod holds input. Not now with why (danger,
   * loading, the game's menu, GraceUI not ready): nothing is done, and the mod's holder is kept, unless danger or
   * loading came in the very step: then the mod's holder has ended by it, as it would have, and its events say so
   * (GRACEUI_CLOSED_DANGER or _LOADING, not _OPEN_PAGE). GRACEUI_OK with the answer; _REFUSED (a page that is not one
   * of the mod's pages in game, a space with no game view, a mod built before ABI 1.20, a null answer, or called from
   * inside a callback); _INACTIVE. From any of the mod's threads; it never
   * waits on the game. Since GraceUI 0.2.140 (GRACEUI_CAP_OPEN_PAGE). */
  GraceUiStatus (*open_page)(GraceUiConsumer consumer, const char* page, uint64_t page_length,
                             GraceUiInputAnswer* answer);

  /* ---- Since GraceUI 0.2.152 (ABI 1.22, D408, GRACEUI_CAP_BROWSER_VIEW). */

  /* The browser view's state, at most a second old: GRACEUI_OK; _REFUSED for a null struct or one below its first size;
   * _INACTIVE. It never waits: a mod may ask as often as it likes, from any thread but the present thread's callbacks. */
  GraceUiStatus (*browser_view)(GraceUiConsumer consumer, GraceUiBrowserView* view);

  /* The end of a process that called GraceUI_ServeOnly, asked once its mod has nothing more to publish: GraceUI's
   * settings are written if a change waits, the views are told, and the server is closed. With GRACEUI_OK the port is
   * free, and from then on GraceUI writes no file, calls no callback and answers every slot GRACEUI_INACTIVE;
   * GRACEUI_FAULT if it did not end within 5 s, though it may yet. GRACEUI_REFUSED in the game, where other mods' pages
   * are served too, and from GraceUI's own thread. It stops for every mod of the process. */
  GraceUiStatus (*stop_serving)(GraceUiConsumer consumer);

  /* ---- ABI 1.23 (GraceUI 0.2.161, D434; proposal 0022). */

  /* Shows one of the mod's kept pictures in its own panels and windows, one at a time: answered at once, GRACEUI_OK with
   * the texture's id, which stays the mod's for as long as it is connected, whichever picture it shows. The mod's lists
   * may name it from then on (not an on_present callback's); its commands draw nothing until GraceUI has read the
   * picture and copied it to the GPU, which GRACEUI_EVENT_PICTURE tells with its size, or else why not. Ask once each
   * time a picture is wanted, never each frame: every ask copies one. An ask lets the picture before it go at once, one
   * with a key_length of 0 shows none, and a disconnect lets it go. A picture captured again under the key is shown from
   * the next ask. _REFUSED (a request or an id that is null, a key or a side that is not valid, a mod whose poll would
   * not hold the event, built before ABI 1.23, or called from inside a callback); _FULL (as many mods as GraceUI serves
   * at once, four, show one already); _INACTIVE. From any of the mod's threads; it never waits on the game or the disk.
   * Since GraceUI 0.2.161 (GRACEUI_CAP_PANEL_PICTURE). */
  GraceUiStatus (*show_picture)(GraceUiConsumer consumer, const GraceUiPictureRequest* request, uint64_t* texture_id);

  /* ---- ABI 1.24 (GraceUI 0.2.171, D464). */

  /* answer, with a file (above): the result frame of the download command `reply` names, "ok": true and any "body",
   * and the file the page that asked saves. GRACEUI_OK, also when that page has gone since; _REFUSED (a frame answer
   * would refuse or one with an error, a command that download_commands does not name or that came from the game's
   * menu, a reply that waits for no answer, or a file that is null, below its first size, or whose name or length is
   * not as above: the command still waits, for answer with an error's words, within its deadline; or called from inside
   * a callback). A command that made no file is answered by answer, as any other. From any of the mod's threads. Since
   * GraceUI 0.2.171 (GRACEUI_CAP_FILES). */
  GraceUiStatus (*answer_file)(GraceUiConsumer consumer, uint64_t reply, const char* frame, uint64_t frame_length,
                               const GraceUiFile* file);

  /* ---- ABI 1.27 (GraceUI 0.2.194, G54; proposal 0023). */

  /* Stands one of the mod's panels in the game's world (GraceUiPlace, above), or moves it there: called once for each of
   * the game's frames while it is to be seen. A null `place` lifts it: the panel lies on the display again, as
   * create_panel or set_panel_bounds put it. GRACEUI_OK, shown or hidden; _REFUSED (a panel that is not the mod's, or a
   * window; a place below its first size, a number that is not finite, directions that are not of length 1 or not at
   * right angles, a field of view or a height that nobody has; or called from inside a callback). From any of the mod's
   * threads, the game's own task among them: it waits for nothing and allocates nothing. The room to draw a panel in is
   * made by GraceUI's own thread at its first place, a few frames before it shows. Since GraceUI 0.2.194
   * (GRACEUI_CAP_WORLD_PANELS). */
  GraceUiStatus (*set_panel_place)(GraceUiConsumer consumer, uint64_t panel_id, const GraceUiPlace* place);

  /* Gives one of the mod's panels a list for GraceUI to draw (above), in place of the one before it; a null `json`, with
   * length 0, takes the list away, and the panel is the mod's to draw again, at the size GraceUI left it. A holder the
   * panel has goes on: its input is the list's from the first list on, and the mod's again once it is taken away. The
   * focus stays on its row, by its id. It ends the mod's registration window, as a submit does. GRACEUI_OK; _REFUSED (a
   * panel that is not the mod's, or a window, or one that a callback of the mod's draws (set_on_present); a list that is
   * not as above, which GraceUI's log says where, never what; a mod whose poll would not hold GRACEUI_EVENT_LIST, built before
   * ABI 1.27; or called from inside a callback); _INACTIVE. From any of the mod's threads; it never waits on the game.
   * Since GraceUI 0.2.194 (GRACEUI_CAP_LIST_PANELS). */
  GraceUiStatus (*set_panel_list)(GraceUiConsumer consumer, uint64_t panel_id, const char* json, uint64_t length);

  /* ---- ABI 1.28 (GraceUI 0.2.195, G55; proposal 0024). */

  /* Gives the pictures of the mod's lists (above), one sheet for them all, in place of the one before it; null takes
   * them away. The pixels are copied before the call returns, and GraceUI's own thread hands them to the GPU a few
   * frames later: until then the lists show the sheet before it, or names. Each call uploads the whole sheet, so give it
   * when the goods are shown and again when a picture in it is new, never each frame: GraceUI takes a mod's sheets some
   * 100 ms apart, the newest of those given meanwhile. While a sheet is on its way, a list is drawn with the one before
   * it: if the numbers mean other goods from now on, take the old one away first, with a null. Its pictures are kept in memory
   * alone, for as long as they are shown: never on the disk, in a log or in a report. GRACEUI_OK; _REFUSED (a sheet below
   * its first size, wider or higher than GRACEUI_SHEET_SIDE_MAX, cells of less than 16 or more than 512 pixels or larger
   * than the sheet, a row length below its width, no pixels; or called from inside a callback); _FULL (as many mods as
   * GraceUI serves at once, two, have a sheet already); _INACTIVE. From any of the mod's threads; it never waits on the
   * game. Since GraceUI 0.2.195 (GRACEUI_CAP_LIST_PICTURES). */
  GraceUiStatus (*set_list_pictures)(GraceUiConsumer consumer, const GraceUiPictureSheet* sheet);

  /* ---- ABI 1.29 (GraceUI 0.2.198, G56). */

  /* One tap of one key for the game's own list (above), answered at once: GRACEUI_OK with the answer, GRACEUI_TAP_TAKEN
   * and the tap's ticket, or why nothing was done. A tap taken ends by itself within half a second, told once by
   * GRACEUI_EVENT_TAP. While the mod holds input itself the game sees none of the player's keys and still gets the tap,
   * so a chat box may stay open. _REFUSED (a tap below its first size, an action not above, a key it may not be, a null
   * answer, a mod built before ABI 1.29, or called from inside a callback); _INACTIVE. From any of the mod's threads; it
   * never waits. Since GraceUI 0.2.198 (GRACEUI_CAP_LIST_TAPS). */
  GraceUiStatus (*tap_list)(GraceUiConsumer consumer, const GraceUiListTap* tap, GraceUiTapAnswer* answer);
  /* Holds the player's keyboard, mouse and pads back from the game for the mod's last look at the list and its choice
   * (above): GRACEUI_TAP_TAKEN, from the game's next read on, for 150 ms, and to the end of a GRACEUI_TAP_CHOOSE taken
   * within them. Asked again while it stands: taken, and not made longer. It is no holder: no pointer, no events, and
   * the menu's key and the keyboard's hotkeys work as ever; a pad chord does nothing meanwhile. Not needed while the
   * mod's own holder has all three devices. Statuses and threads as tap_list's. */
  GraceUiStatus (*hold_back_player)(GraceUiConsumer consumer, GraceUiTapAnswer* answer);

  /* ---- ABI 1.31 (GraceUI 0.2.203, D549). */

  /* Names the one list of the mod's that the mouse reaches while the mod holds input on another of its panels: a chat box
   * has the keyboard, and the list that stands beside somebody is clicked with the same pointer. `panel` is the mod's and
   * has a list (set_panel_list), in the world or on the display; 0 takes it back. It may be said at any time, and stands
   * until another is named, the panel is removed or the mod disconnects. It works while the mod's holder is a
   * GRACEUI_HOLDER_PANEL on another panel and has the mouse: the row under the pointer is lit, a click on it comes as
   * GRACEUI_EVENT_LIST with this panel's id, whether or not the holder asked for its events, and a click on a tab and the
   * wheel work as in a list that holds input. The keys and the pad stay the holder's, and the list names none of them. Where the holder's
   * panel covers the list, the pointer is the holder's. What the list takes (a press of the left button on it, its
   * release, the wheel) is told to the holder by no event; the pointer's moves still are. GRACEUI_OK; _REFUSED (a panel
   * that is not the mod's or has no list, or called from inside a callback); _INACTIVE. From any of the mod's threads; it
   * never waits on the game. Since GraceUI 0.2.203 (GRACEUI_CAP_POINTER_LIST). */
  GraceUiStatus (*set_pointer_list)(GraceUiConsumer consumer, uint64_t panel);
} GraceUiApi1;

/* Whether `api`'s size covers `slot` (a member of GraceUiApi1): call a slot only then. */
#define GRACEUI_API1_COVERS(api, slot) \
  ((api) != NULL && (api)->size >= offsetof(GraceUiApi1, slot) + sizeof((api)->slot))

#ifdef __cplusplus
}
#endif

#endif /* GRACEUI_H */
