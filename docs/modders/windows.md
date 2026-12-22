# Windows in GraceUI's desktop

From GraceUI 0.2.129 (ABI 1.16, cap `windows`), a mod may open windows inside GraceUI's own area, over the menu, as
apps open windows on a computer's desktop (G46, [proposal 0019](../proposals/0019-desktop.md)). The player clicks any
window to bring it to the front, drags its title bar to move it, drags a resizable window's corner to resize it, and
closes it with its close button or Escape. GraceUI draws each window's frame; the mod draws its content, as it draws a
panel's.

A window is for something the player opens on purpose and works in: a debug view, a log, a ledger, a tool. What
belongs over the game while the player plays (a chat box, choices, a subtitle) stays an in-game panel
([Panels and your own Dear ImGui](panels.md)), and never a window.

## The desktop

GraceUI's area is the desktop, and the menu is its ground. The player chooses on GraceUI › Menu how it sits over the
game, with **Layout in game**:

- **Full screen** (the default): the menu over the whole display, the game dimmed behind it, as before windows.
- **Windowed**: the menu in a frame of its own, first 80 % of the display, centred, which the player moves by its
  title bar ("GraceUI") and resizes by its corner; the game shows around it, with no dimming.

Windows open inside that area and never leave it. The browser view has no windows: it shows the pages alone, at the
browser window's full size.

The desktop is one input holder, the menu's ([Input and focus](input.md)): while it is open, no in-game panel takes
input, and a mod's `request_input` is refused, naming GraceUI. Inside it one thing has the keyboard and the pad, the
menu or one window, and only the player moves that focus: a click, the pad's cycle, or the player's own key for the
mod's window. A mod never takes the focus.

| The player | What happens |
|---|---|
| Presses a mouse button on a window | It comes to the front with the focus; a press on its content also goes to its mod |
| Moves the pointer or turns the wheel | To the window under it, focused or not |
| Drags a title bar, or a resizable window's corner | The window moves, kept whole inside the area; or it resizes, between its least and greatest sizes |
| Clicks a window's close button, or presses Escape on it | It closes, and its mod is told why; the window behind it takes the focus, or the menu |
| Presses the menu key, the player's exit, or meets danger | The whole desktop closes: every window, each mod told why |
| Holds View and presses RB or LB | The next or previous window takes the focus, the menu among them |
| Holds View and moves the left stick | The focused window moves (or, when the menu has the focus, the windowed menu) |

A window that takes Escape itself (`GRACEUI_WINDOW_TAKES_ESCAPE`, for a field or a menu of its own) gets Escape as a
key instead of closing. With **Pad pointer** on (GraceUI › Menu), the left stick moves the Grace pointer over the
desktop, A is its left button, X its right and the right stick its wheel, so title bars and close buttons work from a
pad as from a mouse.

GraceUI keeps where the player left each window, by the mod's id and the window's key, in `user\windows.toml` beside
its settings: ids, keys and numbers only. A window opens again where it was, clamped into the area. **Reset window
positions** on GraceUI › Menu forgets every place.

## Making a window

`create_window` makes a window, closed, from a `GraceUiWindowDesc`:

| Field | What it is |
|---|---|
| `size` | `sizeof(GraceUiWindowDesc)` |
| `flags` | `GRACEUI_WINDOW_RESIZABLE`, `GRACEUI_WINDOW_TAKES_ESCAPE`, or 0 |
| `title`, `title_length` | Its title bar's words: at most 64 bytes of UTF-8; none for the mod's name |
| `key`, `key_length` | Its name for its remembered place: 1 to 64 bytes of `a-z 0-9 . _ -`, one per window of the mod |
| `width`, `height` | Its content's first size, in the display's pixels |
| `min_width`, `min_height` | 0: its first size, or for a resizable window a little less |
| `max_width`, `max_height` | 0: no greatest but the area (a window that is not resizable keeps its first size) |
| `anchor`, `x`, `y` | Its first place within GraceUI's area, as a panel's on the display (`GRACEUI_ANCHOR_*`) |
| `reserved` | 0 |

The answer is a panel id. A window counts against the mod's 16 panels. `submit`, `set_on_present`, `set_caret` and
`hide_panel` work on it as on any panel; `set_panel_bounds` resizes it, and sets its first place (its layer and flags
are GraceUI's); `show_panel` and `request_input` refuse it. A mod built for an ABI before 1.16 cannot make one: its
events could not carry a window's.

`hello-windows` makes a resizable notes window, centred at first:

<!-- snippet: examples/hello-windows/hello_windows.cpp -->

    GraceUiWindowDesc desc{};
    desc.size = sizeof desc;
    desc.flags = GRACEUI_WINDOW_RESIZABLE;
    desc.title = HELLO_WINDOWS_NOTES_TITLE;
    desc.title_length = std::strlen(HELLO_WINDOWS_NOTES_TITLE);
    desc.key = HELLO_WINDOWS_NOTES_KEYNAME;
    desc.key_length = std::strlen(HELLO_WINDOWS_NOTES_KEYNAME);
    desc.width = HELLO_WINDOWS_NOTES_WIDTH;
    desc.height = HELLO_WINDOWS_NOTES_HEIGHT;
    desc.min_width = 240;
    desc.min_height = 140;
    desc.anchor = GRACEUI_ANCHOR_CENTRE;
    if (api.create_window(me, desc, notes.panel) != GRACEUI_OK) {
      return 0;
    }

Submit a window's first list before it can open, so that it never shows empty.

## Opening it

`open_window` opens the window in front, with the keyboard and the pad, opening the desktop if it is closed (the menu
behind it at its last page). It is answered at once, as `request_input` is:

- `GRACEUI_INPUT_GRANTED`: open, in front, focused.
- `GRACEUI_INPUT_REFUSED`: an in-game panel holds input; the answer names its mod.
- `GRACEUI_INPUT_NOT_NOW`, with why: danger, loading, the game's own menu, or GraceUI not ready.

A mod opens its window when the player asks for it, normally on a hotkey of its own:

<!-- snippet: examples/hello-windows/hello_windows.cpp -->

      if (event.kind == GRACEUI_EVENT_HOTKEY) {
        Window* w = event.hotkey_id == notes_key ? &notes : event.hotkey_id == ledger_key ? &ledger : nullptr;
        GraceUiInputAnswer opened{};
        if (w != nullptr) {
          api.open_window(me, w->panel, opened);  // granted, or refused or not now: nothing more to do either way
        }
        continue;
      }

`hide_panel` closes it; the mod's own close comes back to it as closed, why `GRACEUI_WINDOW_BY_MOD`.

## Its events

A window's events come through `poll` with an event of ABI 1.16's size or more (192 bytes; `sizeof(GraceUiEvent)` is
224 from ABI 1.18), and each carries the window's `panel_id`. A smaller event never gets them.

`GRACEUI_EVENT_WINDOW` says what happened to it, in `window_event`:

| `window_event` | With |
|---|---|
| `GRACEUI_WINDOW_OPENED` | `window_width`, `window_height`: its content's size as it opens (a remembered size, if the player left one) |
| `GRACEUI_WINDOW_CLOSED` | `window_why`: `GRACEUI_WINDOW_BY_CLOSE_BUTTON`, `_ESCAPE`, `_DESKTOP` (the menu key or the player's exit), `_DANGER` or `_MOD` |
| `GRACEUI_WINDOW_FOCUSED`, `GRACEUI_WINDOW_UNFOCUSED` | Nothing more: the keyboard and the pad are the window's, or no longer |
| `GRACEUI_WINDOW_RESIZED` | `window_width`, `window_height`: its content's new size, from the player's drag or the mod's `set_panel_bounds` |

While it has the focus, its keys (`GRACEUI_EVENT_KEY`), characters (`GRACEUI_EVENT_CHARACTER`) and the pad's buttons
(`GRACEUI_EVENT_PAD`, View excepted, which is the desktop's) come to its mod; the pointer (`GRACEUI_EVENT_POINTER`)
comes while it is over the window, or holding it after a press there, in its content's pixels. They come whatever
holder the mod has or has not, and whether or not it asked for a holder's events: a window's events are the window's.

Every press a window sees has its release, to the same window (since 0.2.141): a key or a pad button let go once the
focus is elsewhere is still told, with the window's `panel_id`; every mouse button pressed while one is held in the
window is the window's until the last is let go; and at an Alt+Tab, which takes the releases elsewhere, they are told
at once. A key held since before the window had the focus is never its own, neither its repeats nor its release. A
window that closes is told that alone.

`open_window` is answered not now, `GRACEUI_NOT_NOW_NOT_READY`, while the game's window is not in front (since
0.2.141); the windows the player left open wait for the return.

A mod with a context of Dear ImGui's for each window feeds each event to the context of the window it names.
`graceui::imgui::feed` takes a window's events as it takes a holder's, and clears what was held when its window loses
the focus or closes; following its size is the mod's:

<!-- snippet: examples/hello-windows/hello_windows.cpp -->

      Window* w = window_of(event.panel_id);
      if (w == nullptr) {
        continue;
      }
      if (event.kind == GRACEUI_EVENT_WINDOW) {
        switch (event.window_event) {
          case GRACEUI_WINDOW_OPENED:
          case GRACEUI_WINDOW_RESIZED:
            w->open = true;
            w->width = event.window_width;
            w->height = event.window_height;
            break;
          case GRACEUI_WINDOW_CLOSED: w->open = false; break;
          default: break;
        }
      }
      ImGui::SetCurrentContext(w->context);
      graceui::imgui::feed(ImGui::GetIO(), event);  // its keys, characters, pointer and pad, to its own context

Two contexts may share one font atlas, registered once as the mod's texture:

<!-- snippet: examples/hello-windows/hello_windows.cpp -->

    ImFontAtlas* atlas = IM_NEW(ImFontAtlas)();
    Window notes;
    Window ledger;
    notes.context = ImGui::CreateContext(atlas);
    ledger.context = ImGui::CreateContext(atlas);

## Testing it

The mock of the ABI ([Testing a mod](testing.md)) keeps a desktop of its own: `create_window` and `open_window` answer
as GraceUI's do, and a test plays the player with `graceui_mock_focus_window`, `graceui_mock_resize_window`,
`graceui_mock_close_window` and `graceui_mock_close_desktop`, each change queued for the mod's poll as GraceUI sends it.

<!-- snippet: src/graceui-mock/tests/mock_tests.cpp -->

      CHECK(graceui_mock_close_window(notes, GRACEUI_WINDOW_BY_CLOSE_BUTTON) == 1);
      event = poll(me);
      CHECK(event.event.window_event == GRACEUI_WINDOW_CLOSED);
      CHECK(event.event.window_why == GRACEUI_WINDOW_BY_CLOSE_BUTTON);
