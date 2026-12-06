/* SPDX-License-Identifier: MIT */
/*
 * hello_windows.h: what the fifth example mod shows, and where, so that tools/grace-harness can read it back from the
 * game's frame. Everything about it is invented.
 */
#ifndef HELLO_WINDOWS_H
#define HELLO_WINDOWS_H

#define HELLO_WINDOWS_ID "hello-windows"
#define HELLO_WINDOWS_NAME "Hello windows"

/* Its two hotkeys (Windows virtual keys, no modifier): each opens its window in GraceUI's desktop, or brings it to the
 * front with the focus. */
#define HELLO_WINDOWS_NOTES_ACTION "notes"
#define HELLO_WINDOWS_NOTES_KEY 0x76 /* F7 */
#define HELLO_WINDOWS_LEDGER_ACTION "ledger"
#define HELLO_WINDOWS_LEDGER_KEY 0x77 /* F8 */

/* The notes window: resizable, centred in GraceUI's area at first; a button that lights a lamp, counted. */
#define HELLO_WINDOWS_NOTES_KEYNAME "notes"
#define HELLO_WINDOWS_NOTES_TITLE "Lamplighter's notes"
#define HELLO_WINDOWS_NOTES_WIDTH 360
#define HELLO_WINDOWS_NOTES_HEIGHT 200
#define HELLO_WINDOWS_NOTES_R 40
#define HELLO_WINDOWS_NOTES_G 110
#define HELLO_WINDOWS_NOTES_B 90

/* The ledger window: fixed in size, at first its top-left corner this far from the area's; a field that takes typing,
 * and Escape for itself (its field's, to leave it). */
#define HELLO_WINDOWS_LEDGER_KEYNAME "ledger"
#define HELLO_WINDOWS_LEDGER_TITLE "Ferry ledger"
#define HELLO_WINDOWS_LEDGER_X 60
#define HELLO_WINDOWS_LEDGER_Y 60
#define HELLO_WINDOWS_LEDGER_WIDTH 300
#define HELLO_WINDOWS_LEDGER_HEIGHT 140
#define HELLO_WINDOWS_LEDGER_R 150
#define HELLO_WINDOWS_LEDGER_G 90
#define HELLO_WINDOWS_LEDGER_B 40

#endif /* HELLO_WINDOWS_H */
