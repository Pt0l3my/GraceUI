# Proposal 0019: The GraceUI desktop, with mods' windows inside GraceUI's area (G46)

**Status: decided by the owner on 2026-12-05 (G46), its details settled here; built in GraceUI 0.2.129 (ABI 1.16, D353
to D357 in DESIGN §13). It
replaces invariant 17's one holder for windows: while the desktop is open it is the one holder, and inside it the player
moves between windows with the mouse or the pad, as on a desktop.**

## 1. What the owner asked

"Just make the UI global one that opens UI windows within. If two or more mods are open, then this way the user can
click wherever he wants, just like how Windows (Microsoft) works with apps and index windows open, the user can click
within any window area to interact or drag."

Asked to settle the rest, the owner chose (2026-12-05, the question dialog):

- **When the windows have the controls:** while a window is open. Opening any window (F5's menu, a mod's window) shows
  the cursor and takes the controls; every open window can then be clicked and dragged. Closing the last, or closing
  them all, gives the controls back to the game.
- **GraceUI's own menu:** "Users will have option to use fullscreen or windowed UI, but regardless GraceUI will work as
  a desktop UI within its own area. The desktop/browser version will be full window size only." Confirmed the same day:
  GraceUI's area (its menu, with the rail and pages) is the desktop, full screen or windowed by a setting, and other
  mods' windows open inside that area, on top of the menu, where they are clicked and dragged.
- **A pad:** "Button cycles option by default, but let's provide a setting to use virtual mouse for the stick on the
  controller."
- **Positions:** remembered per window.
- **Mods' panels that belong on the game screen** (EldenNet's chat box and choices, subtitles, a map key's view): they
  stay on the game screen, where the mod puts them, and take the controls alone as today. Only what a mod opens as a
  window goes into the desktop.

## 2. The desktop

1. **GraceUI's area** is the desktop. Its ground is the menu: the rail and the open page, as today. A setting,
   `ui.menu.layout` in GraceUI › Menu, chooses:
   - **Full screen** (the default, today's look): the scrim over the game and the menu at full height, at most 1.9
     times the height wide, centred.
   - **Windowed:** GraceUI's area is a frame over the game, which stays visible around it with no scrim. The frame has
     its own title bar ("GraceUI", dragged to move the area) and a grip at its bottom-right corner (dragged to resize
     it). It is at least 900 × 560 pixels at the menu's scale, and at most the display. It first opens at 80 % of the
     display each way, centred.

   The menu lays out in the area as it lays out on the screen today: the rail collapses under 1100 pixels of width
   (D294), and the page reflows.
2. **A window** is a mod's panel made as a window (§5). It lives only inside GraceUI's area, never on the game screen.
   GraceUI draws its frame:
   - a title bar with the window's title (the mod's name if it gives none) and a close button;
   - a border one pixel wide;
   - for a window that says it is resizable, a grip at its bottom-right corner, between the window's own least and
     greatest sizes.

   The mod draws the window's content, its client area. Its lists are submitted for the client area's size and clipped
   to it and to GraceUI's area. A window counts against the mod's 16 panels.
3. **Order:** the game, then mods' hud and panel layers on the game screen, then GraceUI's area (its scrim when full
   screen, then the menu), then the windows, back to front, then the modal layer and the notices. A window is always in
   front of the menu. Clicking the menu's ground focuses the menu without sending the windows behind it.
4. **The browser view** is unchanged: full window, the pages alone. Mods' windows are drawn in game only.

## 3. Opening, focus and closing

1. **The desktop is one input holder** (D77), of the menu's kind. While it is open, no in-game panel holds input, and
   a mod's `request_input` is answered `refused`, naming GraceUI, as it is while the menu is open today.
2. **Opening.**
   - The menu key (F5) opens the desktop with the menu focused.
   - A mod opens one of its windows with `open_window` (§5), normally on its own hotkey. If the desktop is closed, it
     opens with that window in front and focused, the menu behind it at its last page. If the desktop is open, the
     window comes to the front and takes the focus. `open_window` is answered at once: `granted`, `refused` naming the
     holder (an in-game panel holds input), or `not_now` with the reason (danger, loading, GraceUI not ready, the game
     not in front). A window never takes the controls in any case where `request_input` would not be granted
     (invariant 17).
3. **Focus.** One thing has the keyboard and the pad: the menu or one window.
   - A press of a mouse button on a window (its title bar or its content) brings it to the front and focuses it. On
     its content, the press also goes to the mod.
   - Moving the pointer and turning the wheel go to the window under the pointer, focused or not.
   - Dragging a title bar moves its window, kept wholly inside GraceUI's area (as built, D354; first written as its
     title bar alone). Dragging a resizable window's grip resizes it.
   - A mod never moves the focus. Only the player's click, the pad's cycle (§4) or the player's own `open_window`
     (their key for the mod's window) does.
4. **Closing.**
   - A window's close button closes that window. Its mod is told why (§5), and the focus goes to the window behind it,
     or to the menu.
   - Escape on a focused window closes it, unless the window takes Escape itself (a flag, for a mod with a field or a
     menu of its own). Escape on the menu works as today: back, then close.
   - The menu key, the player's exit (Escape held 1 s, or the menu key twice) and danger (invariant 9) close the whole
     desktop: every window is closed, each mod is told, and the controls go back to the game, with the closing press
     kept from it (invariants 7 and 8).
   - A mod may close its own window (`hide_panel`) at any time.
5. **The cursor** is confined and freed once for the desktop, not per window. All confinement and its undoing move to
   GraceUI's own thread, in the order the grants and closes happened. This also ends the race the review of 0.2.128
   left open (D352), where two holders' confinements on two threads interleaved.

## 4. A pad

1. **By default the pad cycles windows.**
   - View held with RB brings the next window to the front and focuses it, the menu among them; View held with LB
     brings the previous one.
   - View held with the left stick moves the focused window, or, when the menu has the focus, the windowed area. The
     window moves at a speed scaled to the display.
   - Inside the focused window the pad works as a holder's does today: its buttons go to the mod as pad events.
   - View pressed alone still hides the menu's hints (D235). A View press that took part in a chord does not.
2. **The virtual mouse** is a setting, `ui.pad.virtual_mouse` (off by default), in GraceUI › Menu.
   - When on, the left stick moves a pointer over the desktop, A is the left button, X the right, and the right stick
     scrolls.
   - The pointer is the Grace pointer, drawn as it is for the mouse, so title bars, grips and close buttons work from
     the pad as they do from the mouse.
   - The d-pad still moves the focus within the focused window or the menu, and the View chords still cycle.

## 5. What a mod calls (ABI 1.16, cap `windows`)

1. **`create_window(consumer, &GraceUiWindowDesc, &panel_id)`** makes a window, closed. `GraceUiWindowDesc` holds:
   - `size`;
   - `title`, its length, at most 64 bytes of UTF-8 (the mod's name if empty);
   - `key`, its length, 1 to 64 bytes from `a-z 0-9 . _ -`, the window's name for remembering its place (§6);
   - the client area's `width` and `height` at the mod's content scale;
   - its least and greatest sizes;
   - an `anchor` and offsets for its first place within GraceUI's area, as a panel's (D76);
   - `flags`: `GRACEUI_WINDOW_RESIZABLE` and `GRACEUI_WINDOW_TAKES_ESCAPE`.

   The answer is a panel id. `submit`, `set_on_present`, `set_caret` and `hide_panel` work with it as with any panel.
   `set_panel_bounds` moves or resizes it within GraceUI's area. `show_panel` and `request_input` refuse it: a window
   opens with `open_window`, and takes input by the desktop.
2. **`open_window(consumer, panel_id, &GraceUiInputAnswer)`** opens it, as §3.2 says.
3. **Events.** A new kind, `GRACEUI_EVENT_WINDOW`, carries the window's `panel_id` (a field appended to `GraceUiEvent`)
   and what happened:
   - opened;
   - closed, with why (its close button, Escape, the desktop closed, danger, the mod);
   - focused, or unfocused;
   - resized, with the client area's new width and height.

   Key, character, pointer and pad events for a window carry its `panel_id`, the pointer in its client area's pixels.
   An event smaller than ABI 1.16's never gets a window's events, and a mod built before 1.16 cannot make a window.
4. **`graceui_imgui.hpp`** feeds a window's events to the mod's context as it feeds a holder's. The C mock and the C++
   wrapper have both calls. A fifth example, `hello-windows`, opens two windows of its own beside `hello-panel`.

## 6. Remembered places

- Each window's place and size are kept by its mod's id and the window's `key`, in `user\windows.toml` beside
  GraceUI's settings. The windowed area's place and size are kept there too.
- A place is kept as fractions of GraceUI's area, and a size in pixels at the menu's scale. A window comes back where
  it was, clamped into the area if the display or the area has shrunk.
- GraceUI › Menu gains **Reset window positions**, which forgets them all and puts open windows back at their mods'
  first places.
- Nothing personal is kept: ids, keys and numbers only (PV3).

## 7. What changes elsewhere

- **Invariant 17** reads: one input holder at a time, the desktop counting as one. Inside it, only the player moves the
  focus. `open_window` is answered at once, as `request_input` is. The player's exit is never captured.
- **Invariants 7 and 8** cover the desktop's close and each window's.
- **U2 and U3** gain the desktop's cases: two mods' windows, clicks, drags, the pad's cycle, the close matrix.
- **§8's budgets** count windows' lists with the panels', and the desktop's own drawing with the menu's.
- **EldenNet** keeps its chat box, choices and subtitles as in-game panels. Its F11 view may become a window, if
  Engine wants it to (eldennet-changes).

## 8. The parts

1. **a. The model**, pure: windows, order, focus, hit tests, the title bar's, close button's and grip's geometry,
   dragging and resizing within the area, the pad's cycle and its virtual pointer, and the remembered places'
   file; with its unit tests.
2. **b. The host:**
   - the area full screen or windowed, the menu laid out in it;
   - windows' frames drawn, input routed to the focused window or the one under the pointer;
   - the desktop's open and close rules, the settings, and the places kept;
   - confinement on GraceUI's thread.
3. **c. ABI 1.16:** `create_window` and `open_window`, the window events, the mock, the wrapper and the ImGui header;
   `hello-windows`; and a harness scenario. Two mods' windows are clicked, dragged, resized, cycled by the pad and
   closed every way, and come back in their places after a restart.
4. **d. The guide's Windows page:** DESIGN's entries, eldennet-changes, the version, the full run and the release.
