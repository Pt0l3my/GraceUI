/* SPDX-License-Identifier: MIT */
/*
 * layout_checks.h: graceui.h's layout, field by field (D109): every struct's size and every field's offset, as ABI 1.0
 * fixes them for x64, and as ABI 1.1 appends to them (D176). Included by layout.c (compiled as C) and layout.cpp (as C++), on Linux and by both Windows
 * toolchains: a build that compiles them has the layout GraceUI promises. tools/check_safety.py keeps the header itself
 * append-only against the first one (D132); these keep the compilers honest about what it means.
 */
#ifndef GRACEUI_LAYOUT_CHECKS_H
#define GRACEUI_LAYOUT_CHECKS_H

#include <stddef.h>

#include "graceui.h"

#ifdef __cplusplus
#define GU_ASSERT(condition, message) static_assert(condition, message)
#else
#define GU_ASSERT(condition, message) _Static_assert(condition, message)
#endif

#define GU_SIZE(type, bytes) GU_ASSERT(sizeof(type) == (bytes), #type "'s size")
#define GU_AT(type, field, offset) GU_ASSERT(offsetof(type, field) == (offset), #type "." #field "'s offset")

GU_ASSERT(sizeof(void*) == 8, "x64 only");

GU_SIZE(GraceUiStatus, 4);
GU_SIZE(GraceUiConsumer, 8);

GU_SIZE(GraceUiConnectRequest, 64);
GU_AT(GraceUiConnectRequest, size, 0);
GU_AT(GraceUiConnectRequest, abi_minor, 4);
GU_AT(GraceUiConnectRequest, version, 8);
GU_AT(GraceUiConnectRequest, floor, 12);
GU_AT(GraceUiConnectRequest, id, 16);
GU_AT(GraceUiConnectRequest, id_length, 24);
GU_AT(GraceUiConnectRequest, name, 32);
GU_AT(GraceUiConnectRequest, name_length, 40);
GU_AT(GraceUiConnectRequest, caps, 48);
GU_AT(GraceUiConnectRequest, caps_length, 56);

GU_SIZE(GraceUiConnectAnswer, 56); /* 32 in ABI 1.0; the display appended in 1.2 (D180); Plain text in 1.9 (D268) */
GU_AT(GraceUiConnectAnswer, size, 0);
GU_AT(GraceUiConnectAnswer, status, 4);
GU_AT(GraceUiConnectAnswer, reason, 8);
GU_AT(GraceUiConnectAnswer, graceui_version, 12);
GU_AT(GraceUiConnectAnswer, floor, 16);
GU_AT(GraceUiConnectAnswer, abi_minor, 20);
GU_AT(GraceUiConnectAnswer, consumer, 24);
GU_AT(GraceUiConnectAnswer, ui_scale, 32);
GU_AT(GraceUiConnectAnswer, ui_scale_default, 36);
GU_AT(GraceUiConnectAnswer, display_width, 40);
GU_AT(GraceUiConnectAnswer, display_height, 44);
GU_AT(GraceUiConnectAnswer, plain_text, 48);
GU_AT(GraceUiConnectAnswer, reserved19, 52);

GU_SIZE(GraceUiNotice, 32);
GU_AT(GraceUiNotice, size, 0);
GU_AT(GraceUiNotice, tone, 4);
GU_AT(GraceUiNotice, key, 8);
GU_AT(GraceUiNotice, duration_ms, 12);
GU_AT(GraceUiNotice, text, 16);
GU_AT(GraceUiNotice, text_length, 24);

GU_SIZE(GraceUiTextureDesc, 32);
GU_AT(GraceUiTextureDesc, size, 0);
GU_AT(GraceUiTextureDesc, format, 4);
GU_AT(GraceUiTextureDesc, width, 8);
GU_AT(GraceUiTextureDesc, height, 12);
GU_AT(GraceUiTextureDesc, row_bytes, 16);
GU_AT(GraceUiTextureDesc, reserved, 20);
GU_AT(GraceUiTextureDesc, pixels, 24);

GU_SIZE(GraceUiFaceDesc, 48); /* 40 in ABI 1.0; flags appended in 1.2 (D180) */
GU_AT(GraceUiFaceDesc, size, 0);
GU_AT(GraceUiFaceDesc, pixel_height, 4);
GU_AT(GraceUiFaceDesc, data, 8);
GU_AT(GraceUiFaceDesc, data_length, 16);
GU_AT(GraceUiFaceDesc, ranges, 24);
GU_AT(GraceUiFaceDesc, range_count, 32);
GU_AT(GraceUiFaceDesc, flags, 40);
GU_AT(GraceUiFaceDesc, reserved, 44);

GU_SIZE(GraceUiGlyph, 40);
GU_AT(GraceUiGlyph, code_point, 0);
GU_AT(GraceUiGlyph, advance, 4);
GU_AT(GraceUiGlyph, x0, 8);
GU_AT(GraceUiGlyph, y0, 12);
GU_AT(GraceUiGlyph, x1, 16);
GU_AT(GraceUiGlyph, y1, 20);
GU_AT(GraceUiGlyph, u0, 24);
GU_AT(GraceUiGlyph, v0, 28);
GU_AT(GraceUiGlyph, u1, 32);
GU_AT(GraceUiGlyph, v1, 36);

GU_SIZE(GraceUiPair, 16);
GU_AT(GraceUiPair, first, 0);
GU_AT(GraceUiPair, second, 4);
GU_AT(GraceUiPair, room, 8);
GU_AT(GraceUiPair, joined, 12);

GU_SIZE(GraceUiGlyphTable, 64);
GU_AT(GraceUiGlyphTable, size, 0);
GU_AT(GraceUiGlyphTable, generation, 4);
GU_AT(GraceUiGlyphTable, face_id, 8);
GU_AT(GraceUiGlyphTable, glyph_count, 12);
GU_AT(GraceUiGlyphTable, pixel_height, 16);
GU_AT(GraceUiGlyphTable, ascent, 20);
GU_AT(GraceUiGlyphTable, descent, 24);
GU_AT(GraceUiGlyphTable, line_gap, 28);
GU_AT(GraceUiGlyphTable, atlas, 32);
GU_AT(GraceUiGlyphTable, glyphs, 40);
GU_AT(GraceUiGlyphTable, pair_count, 48);
GU_AT(GraceUiGlyphTable, reserved, 52);
GU_AT(GraceUiGlyphTable, pairs, 56);

GU_SIZE(GraceUiPanelDesc, 32);
GU_AT(GraceUiPanelDesc, size, 0);
GU_AT(GraceUiPanelDesc, layer, 4);
GU_AT(GraceUiPanelDesc, anchor, 8);
GU_AT(GraceUiPanelDesc, flags, 12);
GU_AT(GraceUiPanelDesc, x, 16);
GU_AT(GraceUiPanelDesc, y, 20);
GU_AT(GraceUiPanelDesc, width, 24);
GU_AT(GraceUiPanelDesc, height, 28);

/* Dear ImGui's default ImDrawVert (D76): 20 bytes, position, texture coordinate, colour. */
GU_SIZE(GraceUiDrawVert, 20);
GU_AT(GraceUiDrawVert, x, 0);
GU_AT(GraceUiDrawVert, y, 4);
GU_AT(GraceUiDrawVert, u, 8);
GU_AT(GraceUiDrawVert, v, 12);
GU_AT(GraceUiDrawVert, colour, 16);

GU_SIZE(GraceUiDrawCommand, 40);
GU_AT(GraceUiDrawCommand, clip_x0, 0);
GU_AT(GraceUiDrawCommand, clip_y0, 4);
GU_AT(GraceUiDrawCommand, clip_x1, 8);
GU_AT(GraceUiDrawCommand, clip_y1, 12);
GU_AT(GraceUiDrawCommand, texture, 16);
GU_AT(GraceUiDrawCommand, vertex_offset, 24);
GU_AT(GraceUiDrawCommand, vertex_count, 28);
GU_AT(GraceUiDrawCommand, index_offset, 32);
GU_AT(GraceUiDrawCommand, index_count, 36);

GU_SIZE(GraceUiDrawList, 48);
GU_AT(GraceUiDrawList, size, 0);
GU_AT(GraceUiDrawList, atlas_generation, 4);
GU_AT(GraceUiDrawList, vertex_count, 8);
GU_AT(GraceUiDrawList, index_count, 12);
GU_AT(GraceUiDrawList, command_count, 16);
GU_AT(GraceUiDrawList, command_size, 20);
GU_AT(GraceUiDrawList, vertices, 24);
GU_AT(GraceUiDrawList, indices, 32);
GU_AT(GraceUiDrawList, commands, 40);

GU_SIZE(GraceUiInputRequest, 40); /* 24 in ABI 1.0; flags and reserved2 appended in 1.1 (D176); the pointer's start
                                     in 1.19 (D374) */
GU_AT(GraceUiInputRequest, size, 0);
GU_AT(GraceUiInputRequest, kind, 4);
GU_AT(GraceUiInputRequest, wants, 8);
GU_AT(GraceUiInputRequest, reserved, 12);
GU_AT(GraceUiInputRequest, panel, 16);
GU_AT(GraceUiInputRequest, flags, 24);
GU_AT(GraceUiInputRequest, reserved2, 28);
GU_AT(GraceUiInputRequest, pointer_x, 32);
GU_AT(GraceUiInputRequest, pointer_y, 36);

GU_SIZE(GraceUiInputAnswer, 56);
GU_AT(GraceUiInputAnswer, size, 0);
GU_AT(GraceUiInputAnswer, answer, 4);
GU_AT(GraceUiInputAnswer, why, 8);
GU_AT(GraceUiInputAnswer, holder_kind, 12);
GU_AT(GraceUiInputAnswer, holder, 16);

GU_SIZE(GraceUiCaret, 32); /* ABI 1.1 (D176) */
GU_AT(GraceUiCaret, size, 0);
GU_AT(GraceUiCaret, reserved, 4);
GU_AT(GraceUiCaret, panel, 8);
GU_AT(GraceUiCaret, x, 16);
GU_AT(GraceUiCaret, y, 20);
GU_AT(GraceUiCaret, height, 24);
GU_AT(GraceUiCaret, reserved2, 28);

GU_SIZE(GraceUiHotkeyDesc, 64); /* 48 until ABI 1.13 added the page key's `opens` (D306) */
GU_AT(GraceUiHotkeyDesc, size, 0);
GU_AT(GraceUiHotkeyDesc, key, 4);
GU_AT(GraceUiHotkeyDesc, modifiers, 8);
GU_AT(GraceUiHotkeyDesc, pad_chord, 12);
GU_AT(GraceUiHotkeyDesc, action, 16);
GU_AT(GraceUiHotkeyDesc, action_length, 24);
GU_AT(GraceUiHotkeyDesc, name, 32);
GU_AT(GraceUiHotkeyDesc, name_length, 40);
GU_AT(GraceUiHotkeyDesc, opens, 48);
GU_AT(GraceUiHotkeyDesc, opens_length, 56);

GU_SIZE(GraceUiEvent, 240); /* 48 in GraceUI 0.2 (ABI 1.0); a holder's fields in 1.1 (D176); the display's in 1.2; a
                               file in 1.6 (D226); Plain text in 1.9 (D268); a window's in 1.16 (G46); a capture's
                               end in 1.17 (D369); a bytes capture's length in 1.18 (D373); how a picture went in 1.23
                               (D434); a list's in 1.27 (D520) */
GU_AT(GraceUiEvent, size, 0);
GU_AT(GraceUiEvent, kind, 4);
GU_AT(GraceUiEvent, hotkey_id, 8);
GU_AT(GraceUiEvent, count, 12);
GU_AT(GraceUiEvent, reply, 16);
GU_AT(GraceUiEvent, frame, 24);
GU_AT(GraceUiEvent, frame_capacity, 32);
GU_AT(GraceUiEvent, frame_length, 40);
GU_AT(GraceUiEvent, key, 48);
GU_AT(GraceUiEvent, modifiers, 52);
GU_AT(GraceUiEvent, pressed, 56);
GU_AT(GraceUiEvent, repeat, 60);
GU_AT(GraceUiEvent, code_point, 64);
GU_AT(GraceUiEvent, button, 68);
GU_AT(GraceUiEvent, button_event, 72);
GU_AT(GraceUiEvent, pad, 76);
GU_AT(GraceUiEvent, why, 80);
GU_AT(GraceUiEvent, dropped, 84);
GU_AT(GraceUiEvent, x, 88);
GU_AT(GraceUiEvent, y, 92);
GU_AT(GraceUiEvent, wheel_x, 96);
GU_AT(GraceUiEvent, wheel_y, 100);
GU_AT(GraceUiEvent, display_width, 104);
GU_AT(GraceUiEvent, display_height, 108);
GU_AT(GraceUiEvent, ui_scale, 112);
GU_AT(GraceUiEvent, ui_scale_default, 116);
GU_AT(GraceUiEvent, scale, 120);
GU_AT(GraceUiEvent, content_scale, 124);
GU_AT(GraceUiEvent, faces_scale, 128);
GU_AT(GraceUiEvent, hotkey_by, 132);  /* reserved3 until ABI 1.7 (D243) */
GU_AT(GraceUiEvent, file, 136);
GU_AT(GraceUiEvent, file_capacity, 144);
GU_AT(GraceUiEvent, file_length, 152);
GU_AT(GraceUiEvent, plain_text, 160);
GU_AT(GraceUiEvent, reserved19, 164);
GU_AT(GraceUiEvent, panel_id, 168);
GU_AT(GraceUiEvent, window_event, 176);
GU_AT(GraceUiEvent, window_why, 180);
GU_AT(GraceUiEvent, window_width, 184);
GU_AT(GraceUiEvent, window_height, 188);
GU_AT(GraceUiEvent, ticket, 192);
GU_AT(GraceUiEvent, capture_status, 200);
GU_AT(GraceUiEvent, picture_width, 204);
GU_AT(GraceUiEvent, picture_height, 208);
GU_AT(GraceUiEvent, reserved117, 212);
GU_AT(GraceUiEvent, picture_bytes, 216);
GU_AT(GraceUiEvent, picture_status, 224);
GU_AT(GraceUiEvent, reserved123, 228);
GU_AT(GraceUiEvent, list_event, 232);
GU_AT(GraceUiEvent, tap_end, 236); /* ABI 1.29 (D530), in 1.27's reserved word */

GU_SIZE(GraceUiSpaceDesc, 64);
GU_AT(GraceUiSpaceDesc, size, 0);
GU_AT(GraceUiSpaceDesc, views, 4);
GU_AT(GraceUiSpaceDesc, version, 8);
GU_AT(GraceUiSpaceDesc, reserved, 12);
GU_AT(GraceUiSpaceDesc, pages, 16);
GU_AT(GraceUiSpaceDesc, pages_length, 24);
GU_AT(GraceUiSpaceDesc, settings, 32);
GU_AT(GraceUiSpaceDesc, settings_length, 40);
GU_AT(GraceUiSpaceDesc, increment, 48);
GU_AT(GraceUiSpaceDesc, increment_length, 56);

GU_SIZE(GraceUiWorldState, 8);
GU_AT(GraceUiWorldState, size, 0);
GU_AT(GraceUiWorldState, flags, 4);

/* The table: its four numbers, then D73's twenty slots in D73's order, 8 bytes each, then ABI 1.1's one (D176). */
GU_SIZE(GraceUiApi1, 384); /* 184 in ABI 1.1 to 1.3; describe_hotkey in 1.4 (D210); wake_event in 1.5 (D212);
                               set_on_present in 1.8 (D259); pad_keyboard in 1.10 (D276); set_hotkey_enabled in 1.11
                               (D280); answer_tile in 1.12 (D298); set_panel_bounds in 1.15 (D350); create_window and
                               open_window in 1.16 (G46); capture and forget_pictures in 1.17 (D369); take_capture in
                               1.18 (D373); set_input_wants and set_pointer_shape in 1.19 (D374); open_page in 1.20
                               (D375); browser_view and stop_serving in 1.22 (D408); show_picture in 1.23 (D434);
                               answer_file in 1.24 (D464); set_panel_place and set_panel_list in 1.27 (G54);
                               set_list_pictures in 1.28 (G55); tap_list and hold_back_player in 1.29 (G56);
                               set_pointer_list in 1.31 (D549) */
GU_AT(GraceUiApi1, size, 0);
GU_AT(GraceUiApi1, abi_minor, 4);
GU_AT(GraceUiApi1, graceui_version, 8);
GU_AT(GraceUiApi1, reserved, 12);
GU_AT(GraceUiApi1, has_cap, 16);
GU_AT(GraceUiApi1, connect, 24);
GU_AT(GraceUiApi1, disconnect, 32);
GU_AT(GraceUiApi1, register_pages, 40);
GU_AT(GraceUiApi1, publish, 48);
GU_AT(GraceUiApi1, poll, 56);
GU_AT(GraceUiApi1, answer, 64);
GU_AT(GraceUiApi1, register_texture, 72);
GU_AT(GraceUiApi1, register_face, 80);
GU_AT(GraceUiApi1, glyph_table, 88);
GU_AT(GraceUiApi1, create_panel, 96);
GU_AT(GraceUiApi1, submit, 104);
GU_AT(GraceUiApi1, show_panel, 112);
GU_AT(GraceUiApi1, hide_panel, 120);
GU_AT(GraceUiApi1, request_input, 128);
GU_AT(GraceUiApi1, release_input, 136);
GU_AT(GraceUiApi1, register_hotkey, 144);
GU_AT(GraceUiApi1, notice, 152);
GU_AT(GraceUiApi1, set_world_state, 160);
GU_AT(GraceUiApi1, log, 168);
GU_AT(GraceUiApi1, set_caret, 176);
GU_AT(GraceUiApi1, describe_hotkey, 184);
GU_AT(GraceUiApi1, wake_event, 192);
GU_AT(GraceUiApi1, set_on_present, 200);
GU_AT(GraceUiApi1, pad_keyboard, 208);
GU_AT(GraceUiApi1, set_hotkey_enabled, 216);
GU_AT(GraceUiApi1, answer_tile, 224);
GU_AT(GraceUiApi1, set_panel_bounds, 232);
GU_AT(GraceUiApi1, create_window, 240);
GU_AT(GraceUiApi1, open_window, 248);
GU_AT(GraceUiApi1, capture, 256);
GU_AT(GraceUiApi1, forget_pictures, 264);
GU_AT(GraceUiApi1, take_capture, 272);
GU_AT(GraceUiApi1, set_input_wants, 280);
GU_AT(GraceUiApi1, set_pointer_shape, 288);
GU_AT(GraceUiApi1, open_page, 296);
GU_AT(GraceUiApi1, browser_view, 304);
GU_AT(GraceUiApi1, stop_serving, 312);
GU_AT(GraceUiApi1, show_picture, 320);
GU_AT(GraceUiApi1, answer_file, 328);
GU_AT(GraceUiApi1, set_panel_place, 336);
GU_AT(GraceUiApi1, set_panel_list, 344);
GU_AT(GraceUiApi1, set_list_pictures, 352);
GU_AT(GraceUiApi1, tap_list, 360);
GU_AT(GraceUiApi1, hold_back_player, 368);
GU_AT(GraceUiApi1, set_pointer_list, 376);

GU_SIZE(GraceUiListTap, 16); /* ABI 1.29 (D530) */
GU_AT(GraceUiListTap, size, 0);
GU_AT(GraceUiListTap, action, 4);
GU_AT(GraceUiListTap, key, 8);
GU_AT(GraceUiListTap, where, 12); /* a reserved word before ABI 1.33 (D556) */

GU_SIZE(GraceUiTapAnswer, 16);
GU_AT(GraceUiTapAnswer, size, 0);
GU_AT(GraceUiTapAnswer, answer, 4);
GU_AT(GraceUiTapAnswer, ticket, 8);

GU_SIZE(GraceUiPlace, 136); /* 120 in ABI 1.27 (D519); the front in 1.32 (D551) */
GU_AT(GraceUiPlace, size, 0);
GU_AT(GraceUiPlace, flags, 4);
GU_AT(GraceUiPlace, frame, 8);
GU_AT(GraceUiPlace, camera, 16);
GU_AT(GraceUiPlace, camera_right, 28);
GU_AT(GraceUiPlace, camera_up, 40);
GU_AT(GraceUiPlace, camera_forward, 52);
GU_AT(GraceUiPlace, fov_y, 64);
GU_AT(GraceUiPlace, aspect, 68);
GU_AT(GraceUiPlace, world_up, 72);
GU_AT(GraceUiPlace, beside, 84);
GU_AT(GraceUiPlace, beside_height, 96);
GU_AT(GraceUiPlace, beside_radius, 100);
GU_AT(GraceUiPlace, faces, 104);
GU_AT(GraceUiPlace, object_size, 116); /* ABI 1.30 (D539), in a word that was reserved */
GU_AT(GraceUiPlace, front, 120);       /* ABI 1.32 (D551) */
GU_AT(GraceUiPlace, front_count, 128);
GU_AT(GraceUiPlace, front_size, 132);

GU_SIZE(GraceUiCapsule, 28); /* ABI 1.32 (D551) */
GU_AT(GraceUiCapsule, a, 0);
GU_AT(GraceUiCapsule, b, 12);
GU_AT(GraceUiCapsule, radius, 24);

GU_SIZE(GraceUiPictureSheet, 32);
GU_AT(GraceUiPictureSheet, size, 0);
GU_AT(GraceUiPictureSheet, width, 4);
GU_AT(GraceUiPictureSheet, height, 8);
GU_AT(GraceUiPictureSheet, row_bytes, 12);
GU_AT(GraceUiPictureSheet, cell_width, 16);
GU_AT(GraceUiPictureSheet, cell_height, 20);
GU_AT(GraceUiPictureSheet, pixels, 24);

GU_SIZE(GraceUiFile, 40);
GU_AT(GraceUiFile, size, 0);
GU_AT(GraceUiFile, reserved, 4);
GU_AT(GraceUiFile, name, 8);
GU_AT(GraceUiFile, name_length, 16);
GU_AT(GraceUiFile, bytes, 24);
GU_AT(GraceUiFile, length, 32);

GU_SIZE(GraceUiPictureRequest, 24);
GU_AT(GraceUiPictureRequest, size, 0);
GU_AT(GraceUiPictureRequest, longest_side, 4);
GU_AT(GraceUiPictureRequest, key, 8);
GU_AT(GraceUiPictureRequest, key_length, 16);

GU_SIZE(GraceUiBrowserView, 24);
GU_AT(GraceUiBrowserView, size, 0);
GU_AT(GraceUiBrowserView, port, 4);
GU_AT(GraceUiBrowserView, tabs, 8);
GU_AT(GraceUiBrowserView, serve_only, 12);
GU_AT(GraceUiBrowserView, idle_ms, 16);

GU_SIZE(GraceUiCaptureRequest, 48); /* 40 in ABI 1.17 (D369); longest_side in 1.18 (D373) */
GU_AT(GraceUiCaptureRequest, size, 0);
GU_AT(GraceUiCaptureRequest, flags, 4);
GU_AT(GraceUiCaptureRequest, crop_x, 8);
GU_AT(GraceUiCaptureRequest, crop_y, 12);
GU_AT(GraceUiCaptureRequest, crop_w, 16);
GU_AT(GraceUiCaptureRequest, crop_h, 20);
GU_AT(GraceUiCaptureRequest, key, 24);
GU_AT(GraceUiCaptureRequest, key_length, 32);
GU_AT(GraceUiCaptureRequest, longest_side, 40);
GU_AT(GraceUiCaptureRequest, reserved118, 44);

GU_SIZE(GraceUiWindowDesc, 80); /* ABI 1.16 (G46) */
GU_AT(GraceUiWindowDesc, size, 0);
GU_AT(GraceUiWindowDesc, flags, 4);
GU_AT(GraceUiWindowDesc, title, 8);
GU_AT(GraceUiWindowDesc, title_length, 16);
GU_AT(GraceUiWindowDesc, key, 24);
GU_AT(GraceUiWindowDesc, key_length, 32);
GU_AT(GraceUiWindowDesc, width, 40);
GU_AT(GraceUiWindowDesc, height, 44);
GU_AT(GraceUiWindowDesc, min_width, 48);
GU_AT(GraceUiWindowDesc, min_height, 52);
GU_AT(GraceUiWindowDesc, max_width, 56);
GU_AT(GraceUiWindowDesc, max_height, 60);
GU_AT(GraceUiWindowDesc, anchor, 64);
GU_AT(GraceUiWindowDesc, x, 68);
GU_AT(GraceUiWindowDesc, y, 72);
GU_AT(GraceUiWindowDesc, reserved, 76);

GU_SIZE(GraceUiTile, 24); /* ABI 1.12 (D298) */
GU_AT(GraceUiTile, size, 0);
GU_AT(GraceUiTile, status, 4);
GU_AT(GraceUiTile, bytes, 8);
GU_AT(GraceUiTile, length, 16);

GU_SIZE(GraceUiPadKeyboard, 32); /* ABI 1.10 (D276) */
GU_AT(GraceUiPadKeyboard, size, 0);
GU_AT(GraceUiPadKeyboard, mode, 4);
GU_AT(GraceUiPadKeyboard, panel, 8);
GU_AT(GraceUiPadKeyboard, x, 16);
GU_AT(GraceUiPadKeyboard, y, 20);
GU_AT(GraceUiPadKeyboard, width, 24);
GU_AT(GraceUiPadKeyboard, height, 28);

GU_SIZE(GraceUiPresentFrame, 72); /* ABI 1.8 (D259) */
GU_AT(GraceUiPresentFrame, size, 0);
GU_AT(GraceUiPresentFrame, reserved, 4);
GU_AT(GraceUiPresentFrame, panel, 8);
GU_AT(GraceUiPresentFrame, frame, 16);
GU_AT(GraceUiPresentFrame, time_us, 24);
GU_AT(GraceUiPresentFrame, delta_seconds, 32);
GU_AT(GraceUiPresentFrame, x, 36);
GU_AT(GraceUiPresentFrame, y, 40);
GU_AT(GraceUiPresentFrame, width, 44);
GU_AT(GraceUiPresentFrame, height, 48);
GU_AT(GraceUiPresentFrame, display_width, 52);
GU_AT(GraceUiPresentFrame, display_height, 56);
GU_AT(GraceUiPresentFrame, flags, 60);
GU_AT(GraceUiPresentFrame, spent_us, 64);
GU_AT(GraceUiPresentFrame, reserved2, 68);

GU_SIZE(GraceUiPresentHook, 32); /* ABI 1.8 (D259) */
GU_AT(GraceUiPresentHook, size, 0);
GU_AT(GraceUiPresentHook, vertex_capacity, 4);
GU_AT(GraceUiPresentHook, index_capacity, 8);
GU_AT(GraceUiPresentHook, command_capacity, 12);
GU_AT(GraceUiPresentHook, callback, 16);
GU_AT(GraceUiPresentHook, user, 24);

/* The numbers a mod compiles in. */
/* 1.13 brought a page key's field in GraceUiHotkeyDesc and no new slot (D306); 1.14 the log slot's working, with its
 * cap and no new slot (D323); 1.15 set_panel_bounds, the table's 27th slot (D350); 1.16 create_window and
 * open_window, the 28th and 29th, and a window's fields in GraceUiEvent (G46); 1.17 capture and forget_pictures, the
 * 30th and 31st, and a capture's end in GraceUiEvent (D369); 1.18 take_capture, the 32nd, a bytes capture's length
 * in GraceUiEvent and its side in GraceUiCaptureRequest (D373); 1.19 set_input_wants and set_pointer_shape, the 33rd
 * and 34th, and the pointer's start in GraceUiInputRequest (D374); 1.20 open_page, the 35th, and a holder's end by it
 * (D375); 1.21 the menu key's name in a notice, with its cap and no new slot (D393); 1.22 browser_view and
 * stop_serving, the 36th and 37th, a process that serves alone, and its end as a reason to be inactive (D408); 1.23
 * show_picture, the 38th, with a capture's flag and the event that says how it went (D434); 1.24 answer_file, the
 * 39th (D464); 1.25 a face's soft edges, a flag and an id with its cap and no new slot (D491); 1.26 a glyph
 * table's pairs, with their cap and no new slot (D493); 1.27 set_panel_place and set_panel_list, the 40th and 41st, a
 * list's event and a hotkey's release (G54); 1.28 set_list_pictures, the 42nd (G55); 1.29 tap_list and
 * hold_back_player, the 43rd and 44th, and a tap's end in GraceUiEvent (G56); 1.31 set_pointer_list, the 45th (D549); 1.32
 * what stands before a screen, in GraceUiPlace, with its cap and no new slot (D551). */
GU_ASSERT(GRACEUI_ABI_MAJOR == 1u && GRACEUI_ABI1_MINOR == 33u, "ABI 1.33");
GU_ASSERT(GRACEUI_TAP_TALK == 4u && GRACEUI_INPUT_LOOK == 4u && GRACEUI_EVENT_LOOK == 19u, "the 1.30 values");
GU_ASSERT(GRACEUI_TAP_UP == 1u && GRACEUI_TAP_DOWN == 2u && GRACEUI_TAP_CHOOSE == 3u && GRACEUI_TAP_TAKEN == 0u &&
              GRACEUI_TAP_NOT_ALLOWED == 1u && GRACEUI_TAP_INPUT_HELD == 2u && GRACEUI_TAP_PLAYER == 3u &&
              GRACEUI_TAP_UNDER_WAY == 4u && GRACEUI_TAP_NOT_HELD_BACK == 5u && GRACEUI_TAP_TOO_MANY == 6u &&
              GRACEUI_TAP_NOT_NOW == 7u && GRACEUI_TAP_END_GIVEN == 1u && GRACEUI_TAP_END_PLAYER == 2u &&
              GRACEUI_TAP_END_UNREAD == 3u && GRACEUI_TAP_END_STOPPED == 4u && GRACEUI_EVENT_TAP == 18u,
          "the taps for the game's own list (D530)");
GU_ASSERT(GRACEUI_FACE_SMALLER == 4u && GRACEUI_FACE_SMALLER_OF(16u, 1u) == 0x10000010u &&
              GRACEUI_FACE_SMALLER_OF(16u, 3u) == 0x30000010u,
          "a face's smaller sizes: one flag and an id of their own");
GU_ASSERT(GRACEUI_FACE_SCALED == 1u && GRACEUI_FACE_EDGE == 2u && GRACEUI_FACE_EDGES_OF(16u) == 0x80000010u &&
              GRACEUI_FACE_EDGES_OF(GRACEUI_FACE_EDGES_OF(16u)) == 0x80000010u,
          "a face's flags, and its edges' id (D180, D491)");
GU_ASSERT(GRACEUI_FILE_MAX == 67108864u && GRACEUI_FILE_NAME_MAX == 80u && GRACEUI_FILE_WAIT_MS == 60000u,
          "a file's bounds (D464)");
GU_ASSERT(GRACEUI_CAPTURE_PANEL == 4u && GRACEUI_EVENT_PICTURE == 15u && GRACEUI_PICTURE_READY == 1u &&
              GRACEUI_PICTURE_NOT_THERE == 2u && GRACEUI_PICTURE_OFF == 3u && GRACEUI_PICTURE_GONE == 4u,
          "a kept picture in a mod's panels: the flag, the event and how it went (D434)");
GU_ASSERT(GRACEUI_INACTIVE_STOPPED == 4u && GRACEUI_NO_TAB_YET == UINT64_MAX, "an end and no tab yet (D408)");
GU_ASSERT(GRACEUI_CLOSED_OPEN_PAGE == 10u && GRACEUI_CLOSED_PLAYER == 8u, "a holder's end by open_page (D375)");
GU_ASSERT(GRACEUI_INPUT_POINTER_AT == 2u && GRACEUI_POINTER_ARROW == 0u && GRACEUI_POINTER_TEXT == 1u &&
              GRACEUI_POINTER_MOVE == 2u && GRACEUI_POINTER_RESIZE_NWSE == 3u && GRACEUI_POINTER_RESIZE_NESW == 4u,
          "the pointer's start flag and its shapes (D374)");
GU_ASSERT(GRACEUI_CAPTURE_BYTES == 2u, "a bytes capture's flag (D373)");
GU_ASSERT(GRACEUI_EVENT_CAPTURED == 14u && GRACEUI_CAPTURE_OK == 1u && GRACEUI_CAPTURE_OVERLAID == 2u &&
              GRACEUI_CAPTURE_FAILED == 3u && GRACEUI_CAPTURE_OFF == 4u && GRACEUI_CAPTURE_CROP == 1u &&
              GRACEUI_BUSY == 13u,
          "the capture's event, ends, flag and status (D369)");
GU_ASSERT(GRACEUI_EVENT_WINDOW == 13u && GRACEUI_WINDOW_OPENED == 1u && GRACEUI_WINDOW_RESIZED == 5u &&
              GRACEUI_WINDOW_BY_CLOSE_BUTTON == 1u && GRACEUI_WINDOW_BY_MOD == 5u && GRACEUI_WINDOW_RESIZABLE == 1u &&
              GRACEUI_WINDOW_TAKES_ESCAPE == 2u,
          "the window events' and flags' values (G46)");
GU_ASSERT(GRACEUI_LOG_INFO == 0u && GRACEUI_LOG_WARNING == 1u && GRACEUI_LOG_ERROR == 2u, "log's levels (D323)");
GU_ASSERT(GRACEUI_EVENT_TILE == 12u && GRACEUI_TILE_BYTES == 1u && GRACEUI_TILE_NONE == 2u && GRACEUI_TILE_STALE == 3u,
          "a tile's event and answers (D298)");
GU_ASSERT(GRACEUI_TILE_IMAGE_LENGTH == 256u * 256u * 4u && GRACEUI_TILE_HEIGHT_LENGTH == 65u * 65u * 2u,
          "a tile's two formats (D297)");
GU_ASSERT(GRACEUI_HEIGHT_NOT_SHOWN == -32768 && GRACEUI_HEIGHT_NO_GROUND == -32767, "a height tile's marks (D297)");
GU_ASSERT(GRACEUI_UNAVAILABLE == 12u && GRACEUI_PAD_KEYBOARD_NUMERIC == 3u, "pad_keyboard's numbers (D276)");
GU_ASSERT(GRACEUI_UPLOAD_MAX == 32u * 1024u * 1024u, "an upload's 32 MiB (D226)");
GU_SIZE(GraceUiHotkeyBinding, 104); /* ABI 1.4 (D210) */
GU_AT(GraceUiHotkeyBinding, key_text, 24);
GU_AT(GraceUiHotkeyBinding, chord_text, 56);
GU_ASSERT(GRACEUI_PAD_CHORD(0x0001u, 0x0020u) == 0x00010020u, "a chord: the anchor high, the key low (D204)");
GU_ASSERT(GRACEUI_VERSION_PACK(1, 2, 3) == ((1u << 22) | (2u << 12) | 3u), "the version's packing");
GU_ASSERT(GRACEUI_VERSION_MAJOR(GRACEUI_VERSION_PACK(1023, 1023, 4095)) == 1023u, "a major's ten bits");
GU_ASSERT(GRACEUI_VERSION_MINOR(GRACEUI_VERSION_PACK(1023, 1023, 4095)) == 1023u, "a minor's ten bits");
GU_ASSERT(GRACEUI_VERSION_PATCH(GRACEUI_VERSION_PACK(1023, 1023, 4095)) == 4095u, "a patch's twelve bits");

#endif /* GRACEUI_LAYOUT_CHECKS_H */
