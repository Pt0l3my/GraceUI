# Input and focus

In game, capture and masking are GraceUI's, for every input holder: its menu, a mod's panel that takes input, or a
modal, one at a time under one rule (DESIGN §5, D77, invariant 17). A mod hooks none of the functions GraceUI hooks for
input (the game's window procedure, DirectInput's `GetDeviceState`, XInput's `XInputGetState`; invariant 16): it asks
GraceUI for input, and registers its keys as GraceUI's hotkeys. The browser view is an ordinary web page, with no
capture (§5.9). Minors are named as ABI 1.1 or protocol 1.4.

## The input holder

A mod asks for input with `request_input(consumer, &request, &answer)` (cap `input`).

| `GraceUiInputRequest` | Meaning |
|---|---|
| `kind` | `GRACEUI_HOLDER_PANEL` or `GRACEUI_HOLDER_MODAL` |
| `wants` | `GRACEUI_WANT_KEYBOARD`, `_MOUSE` and `_PAD`, any together |
| `panel` | The panel whose view takes the input: the mod's own, shown, made with `GRACEUI_PANEL_TAKES_INPUT`; on the modal layer for a modal, on another for a panel |
| `flags` | `GRACEUI_INPUT_EVENTS` (ABI 1.1), `GRACEUI_INPUT_POINTER_AT` (ABI 1.19), `GRACEUI_INPUT_LOOK` (ABI 1.30, [below](#the-camera-with-the-right-button)), or 0; an unknown flag is refused |
| `pointer_x`, `pointer_y` | With `GRACEUI_INPUT_POINTER_AT` (ABI 1.19): where the pointer starts, in the panel's own pixels ([below](#the-holders-pointer)) |

The slot answers `GRACEUI_REFUSED` for a request that names no panel of the mod's that may take input, or a kind that
does not suit its layer. Otherwise it answers `GRACEUI_OK`, with the answer given at once:

| `answer` | Meaning |
|---|---|
| `GRACEUI_INPUT_GRANTED` | The mod holds input |
| `GRACEUI_INPUT_REFUSED` | Another holds input: `holder_kind` is its `GRACEUI_HOLDER_*`, and `holder` its mod's id, NUL-terminated (`graceui` for the menu) |
| `GRACEUI_INPUT_NOT_NOW` | Not at this moment: `why` is `GRACEUI_NOT_NOW_NOT_READY` (the overlay cannot show the holder's view yet, or, since 0.2.141, the game's window is not in front, as at an Alt+Tab), `_DANGER`, `_LOADING` or `_GAME_MENU` |

There is one holder in the process at a time, and the first holder wins (D77). Nothing deposes the holder, and nothing
queues behind it: a request refused or not now is not kept. Telling a refused mod when input is free is left for when a
mod needs it (D176).

`release_input(consumer)` gives input back if the mod holds it, and answers `GRACEUI_OK` either way. Hiding the panel
that holds input ends the holder too.

A request granted with `GRACEUI_WANT_MOUSE` also reads where the cursor is, on the thread that called
`request_input`, just after the grant, so that the holder's pointer starts there without a call into the system in a
frame (D343). Those are two calls into Windows: quick on Windows, up to a millisecond each under Wine and Proton (a
Steam Deck). Call `request_input` from a thread of the mod's own, as every slot but the page data's is called, and
never from a thread whose frame time matters to the mod.

While a mod holds input, the menu key shows "‹Mod› has the controls" and opens nothing (§5.1), and hotkeys stand aside
(D77).

**Asked again.** The mod that holds input may ask once more, for the same panel or another: it is granted, by the same
holder. For another panel the holder takes what the new request names in `wants` (since GraceUI 0.2.203, for a mod built
with minor 31 or later; before, the first request's wants stayed). For the same panel its wants stay as they are:
`set_input_wants` changes those. The pointer is the arrow again for another panel, and a button held as the hold goes over
starts nothing there and ends nothing (since 0.2.205, D553).

### The mouse alone

A panel that asks for `GRACEUI_WANT_MOUSE` and nothing else, as a menu that stands beside somebody while the player walks
on, leaves everything else as it is without a holder (since GraceUI 0.2.203, D550):

- the keys and the pad are the game's, and the mods' hotkeys and pad chords work;
- the menu key opens GraceUI's menu over it with the first press, and a page key its page; the mod hears
  `GRACEUI_EVENT_INPUT_ENDED` with `GRACEUI_CLOSED_MENU_KEY`, and asks again once it is no longer refused;
- a list on the panel lights the row under the pointer and names no keys at its foot
  ([The mouse, beside a chat box](world.md#the-mouse-beside-a-chat-box)), and a panel in the world stays where it stands
  rather than sliding into the picture.

The mouse is the panel's wholly: the game sees no click and no movement of it, so the camera stands still. Ask with
`GRACEUI_INPUT_LOOK` too, and the player turns it with the right button held ([below](#the-camera-with-the-right-button)). A
modal with the mouse alone is a holder as any other.

Escape is the game's here, and opens its own menu, whose clicks would be your panel's: put the panel away, or let go of
the mouse, when the game's menu opens, and ask again after it. GraceUI doesn't do it for you; it only refuses a new
request meanwhile, where a provider reports the menu.

## The holder's pointer

A holder that takes the mouse is shown GraceUI's pointer, the Grace pointer (D178), moved by the mouse's motion. From
ABI 1.19 (cap `pointer`, D374) a mod shapes three things of it, as EldenNet's chat box does.
The game's own cursor, where it shows one, goes for as long as a holder has the mouse, and comes back where the pointer
stood (GraceUI 0.2.164, D442).

**Where it starts.** Without more, the pointer starts where the system cursor is, which this game keeps at the screen's
centre. With `GRACEUI_INPUT_POINTER_AT` and the mouse in `wants`, it starts at `pointer_x`, `pointer_y`, in the panel's
own pixels, within the panel (its far edges included): at a chat box's input row rather than the middle of the screen.
GraceUI also puts the system cursor there while the game's window is in front. The request must be 1.19's size (40
bytes); an older one that names the flag is refused, as is a start without the mouse or outside the panel.

**The mouse dropped and taken back.** `set_input_wants(consumer, wants)` changes what the mod's holder takes while it
holds input, any of `GRACEUI_WANT_KEYBOARD`, `_MOUSE` and `_PAD`, one at least. The hold goes on: no new holder, no
`GRACEUI_EVENT_INPUT_ENDED`, no "has the controls" notice. A chat box drops the mouse while Ctrl is held, so that the
camera turns with the box open, and takes it back when Ctrl is let go:

- What is dropped is the game's at once. Anything of it held at that moment stays hidden from the game until it is
  released (invariant 8), and a press the holder saw still brings its release in the holder's events.
- Dropping the mouse hides the pointer and frees the cursor; taking it back confines the cursor again and shows the
  pointer where it was hidden.
- A device taken back is the holder's from its next read; a press held then reaches the holder only once released and
  pressed again, as at a grant.

It answers `GRACEUI_OK`, also when nothing changes or the mod holds nothing (the holder's end is in its events), and
`GRACEUI_REFUSED` for wants of 0 or another device. Ctrl comes to the holder as a key, with its modifiers, while the
holder keeps the keyboard.

### The camera with the right button

With `GRACEUI_INPUT_LOOK` and the mouse in `wants` (ABI 1.30, cap `input-look`, D540), the player turns the camera while
your panel is open, by holding the right button down:

- The game gets the mouse's movement and nothing else: no button, no wheel, no key.
- The pointer is hidden and stays where it was. Typing goes on into your field.
- You never hear the right button, and a click of it does nothing. Other buttons' presses and the wheel go nowhere
  meanwhile.
- With `GRACEUI_INPUT_EVENTS` you hear `GRACEUI_EVENT_LOOK`: `pressed` 1 as it begins and 0 as it ends. If your holder ends
  meanwhile, `GRACEUI_EVENT_INPUT_ENDED` is all that comes.
- A tap for the game's own list is answered `GRACEUI_TAP_PLAYER` for as long as it lasts, since the movement moves the lit
  line too.

It is a flag because the right button may be yours: without it you get its presses as any other's. A request with it from
a mod built before 1.30, or without the mouse, is refused. Dropping the mouse by `set_input_wants` ends it.

**Its shape.** `set_pointer_shape(consumer, shape)` asks for `GRACEUI_POINTER_ARROW`, `_TEXT` (a text beam, over a
field the pointer places the caret in), `_MOVE` (four arrows, for a drag that moves), `_RESIZE_NWSE` or
`_RESIZE_NESW` (a two-headed arrow on either diagonal, for a corner's resize), each drawn in the Grace pointer's style.
The shape is the holder's, from the next frame until the mod sets another or the holder ends; each holder starts with
the arrow. A shape set while the mod does not hold the mouse is answered `GRACEUI_OK` and ignored, as a caret is, so a
mod sets it as the pointer moves over its parts. Another shape is refused.

The C mock answers all three and shows what the holder takes, its shape and its start
(`graceui_mock_input_pointer`).

## Your page in GraceUI's menu

`open_page(consumer, page, page_length, answer)` (1.20, cap `open-page`, D375) opens GraceUI's menu on one of your own
pages, as that page's key would ([Hotkeys](#hotkeys)): a link in your panel to the settings it shortcuts, for one.
`page` is the page's id, one of your space's pages that the game's menu shows (not `browser_only`). It is answered at
once, in the `GraceUiInputAnswer` that `request_input` fills:

- **Granted:** the menu is open on the page; an open menu moves to it. If you held input, your holder handed it to
  the menu in one step and ends with `GRACEUI_CLOSED_OPEN_PAGE` in your events. A key or button held then reaches
  neither the game nor the menu until it is released, so you may call it at a click's press or its release.
- **Refused, naming the holder:** another mod holds input. Nothing deposes it (invariant 17).
- **Not now, with why** (danger, loading, the game's menu, GraceUI not ready): nothing is done, and your holder keeps
  input. The one exception is danger or loading coming in that very step: your holder has then ended by it, as it would
  have, and your events say so (`GRACEUI_CLOSED_DANGER` or `_LOADING`).

`GRACEUI_OK` with the answer; `GRACEUI_REFUSED` for a page that is not one of yours in the game's menu, a mod built
before 1.20, a null answer, or a call from inside a callback. Where `has_cap("open-page")` is 0, draw the link as
plain words.

## How a holder ends

GraceUI's one close routine ends every holder, whatever the exit: it releases capture, masks every key and button still
held until it is released, and tells the holder why (D77, invariant 7). A mod with the holder's events hears it as
`GRACEUI_EVENT_INPUT_ENDED`, its `why` one of:

| `why` | The exit |
|---|---|
| `GRACEUI_CLOSED_RELEASED` | `release_input`, the holding panel hidden, or its mod gone |
| `GRACEUI_CLOSED_MENU_KEY` | The menu key |
| `GRACEUI_CLOSED_DANGER` | A world-state provider's danger (invariant 9) |
| `GRACEUI_CLOSED_LOADING` | A loading screen |
| `GRACEUI_CLOSED_FOCUS_LOST` | The game's window lost focus, as at Alt+Tab: every holder but the menu ends (D233). The menu and its windows stay on the screen meanwhile (D441); your own panel does if you leave it shown |
| `GRACEUI_CLOSED_NO_RENDER` | No overlay frame for 2 s |
| `GRACEUI_CLOSED_FAULT` | A fault |
| `GRACEUI_CLOSED_PLAYER` | The player's exit |
| `GRACEUI_CLOSED_OPEN_PAGE` | The mod's own `open_page`: its input handed to GraceUI's menu (1.20, D375) |

### The player's exit

A second press of the menu key within 2 s of "‹Mod› has the controls", or Escape held 1 s (both EST), ends any holder,
whether or not its view has reported ready, and the holder is told `GRACEUI_CLOSED_PLAYER` (D77). No holder can capture
it (invariant 17). A single Escape reaches the holder as a key; GraceUI keeps the menu key; Alt+F4 reaches the game
(D176).

### The closing press and the opening press

The press that closes a holder never reaches the game, whoever held input: Escape would open the game's menu, and B
would dodge. The press that opened the menu does nothing in it until it is released (invariant 8, §5.2). A holder's
closing pad press is masked from the game until it is released (D176).

## The holder's events

With `GRACEUI_INPUT_EVENTS` in its request (ABI 1.1, cap `holder-events`, D176), the holder's input comes to its mod
through `poll`, in the order it happened, only while it holds input, and never to another mod. Without the flag, as for
every ABI 1.0 mod, the input is taken from the game and the mod hears nothing of it. An event struct smaller than ABI
1.1's never gets these kinds.

| Kind | Fields |
|---|---|
| `GRACEUI_EVENT_KEY` | A key's press, auto-repeat or release: `key` (its virtual key), `modifiers` (`GRACEUI_MOD_*` held with it), `pressed`, `repeat` |
| `GRACEUI_EVENT_CHARACTER` | One character typed, `code_point`: a surrogate pair joined, an IME's result |
| `GRACEUI_EVENT_POINTER` | With `GRACEUI_WANT_MOUSE`: `x` and `y` in the panel's own pixels (moves coalesced to the newest); with `button_event` 1, a button's press or release (`button`, `pressed`); the wheel (`wheel_x`, `wheel_y`, in notches) |
| `GRACEUI_EVENT_PAD` | With `GRACEUI_WANT_PAD`: a pad button's press or release (`button`, one XInput button's mask; `pressed`; `pad`, 0 to 3). No sticks or triggers |
| `GRACEUI_EVENT_INPUT_ENDED` | The holder ended: `why`. Once, and last |

The mouse is the holder's wherever the pointer is in the game's window: pointer events come outside the panel too, `x`
and `y` still measured from the panel's top-left corner, so less than 0 or beyond its size there (a sheet of the mod's
own beside its panel can take its clicks this way). The pad is the holder's whole: while a holder has it, GraceUI keeps
no button for itself (its own uses, such as Y for search, are its menu's, never open then), and pad chords stand aside
as every hotkey does.

Each event carries `dropped`, the holder's events lost before it because the mod polled too slowly: 256 wait at most,
and the newest are dropped, never reordered. When the holder ends, its events not yet polled are discarded before
`GRACEUI_EVENT_INPUT_ENDED` (D176).

What is typed goes from the window procedure to the holder's mod alone, and GraceUI never logs or stores it (D176,
invariant 5). The clipboard is not GraceUI's: its chords come as keys, and GraceUI never reads it.

**The caret** (ABI 1.1). `set_caret(consumer, &caret)` gives the text caret of the mod's field, in its panel's own
pixels from the top-left corner (`x`, `y`, `height`), so that GraceUI places the IME's composition and candidate windows
at it (§5.6). A height of 0 clears it. Only the holder's caret counts: one set while the mod does not hold input is
answered `GRACEUI_OK` and ignored, and the caret ends with its holder, so a mod sets it while it holds, each frame its
field has the caret. A desktop window's caret counts while the window has the focus (since 0.2.141): set it again when
you are told the focus is back.

## Hotkeys

Hotkeys belong to the framework (D77, D155). A mod registers a named action with a default key and modifiers, a pad
chord, or both, and the player binds every mod's keys on GraceUI's Hotkeys page. `register_hotkey(consumer, &hotkey,
&hotkey_id)` takes:

| `GraceUiHotkeyDesc` | Meaning |
|---|---|
| `key` | The default key, a Windows virtual key (not Escape, a modifier or a mouse button); 0 for none |
| `modifiers` | `GRACEUI_MOD_CTRL`, `_SHIFT` and `_ALT`; Alt with F4 is refused |
| `pad_chord` | The default pad chord, `GRACEUI_PAD_CHORD(anchor, key)`; 0 for none (ABI 1.3) |
| `action` | The action's id within the mod: 1 to 32 of a-z, 0-9 and `-`, not the mod's already |
| `name` | What the Hotkeys page calls it: 1 to 64 bytes of UTF-8 |

| Answer | Meaning |
|---|---|
| `GRACEUI_OK` | Registered, with its id, and bound |
| `GRACEUI_UNBOUND` | Registered, with its id, but its default is taken (by another hotkey, or the menu key) or it has none: it fires nothing until the player binds it, and GraceUI's log names it (D164). With a key and a chord, either taken; the other still fires it |
| `GRACEUI_REFUSED` | A reserved key, an unknown modifier, Alt+F4, an action that is not an id or already the mod's, a name that is not 1 to 64 bytes of UTF-8, a key with no place on the keyboard, or a pad chord that is not two different buttons |
| `GRACEUI_FULL` | 8 hotkeys a mod, or 64 in the session |
| `GRACEUI_NOT_YET` | A pad chord from a mod built before ABI 1.3 |

A mod that gets `GRACEUI_UNBOUND` may keep a fallback of its own (D164).

**A press.** GraceUI watches for the hotkey in the game's window procedure. A fresh press of its key with exactly its
modifiers, while no holder has input, is one press, which the mod takes through `poll` on its own thread as
`GRACEUI_EVENT_HOTKEY`, with `count`, its presses since its last event. The press, its repeats, characters and release
never reach the game; a key bound with no modifier is never the game's while it is bound, through DirectInput as well.
A press the game saw begin reaches the game to its release (D155). Hotkeys stand aside while any holder has input, but one
with [the mouse alone](#the-mouse-alone), or a text field has focus (§5.2); a holder that takes the keyboard gets the key as any other (D155). While a list GraceUI
draws holds the keyboard ([A list GraceUI draws](world.md#a-list-graceui-draws)), its mod's own keys still come to it.

`hello-debug-view` (`examples/hello-debug-view/hello_debug_view.cpp`) registers F11 through `graceui_sys.hpp` and
toggles its view on each press:

<!-- snippet: examples/hello-debug-view/hello_debug_view.cpp -->

    while ((status = api.poll(me, event)) == GRACEUI_OK && event.kind != GRACEUI_EVENT_NONE) {
      if (event.kind == GRACEUI_EVENT_HOTKEY && event.hotkey_id == hotkey) {
        toggles += event.count;
        if ((event.count & 1u) != 0) {
          open = !open;
          if (open) {
            build(list, ++frames, toggles);
            api.submit(me, panel, list.view());  // its first list before it shows, so it never shows empty
            api.show_panel(me, panel);
            banner(api, me, HELLO_DEBUG_BANNER_OPEN);
          } else {
            api.hide_panel(me, panel);
            banner(api, me, HELLO_DEBUG_BANNER_CLOSED);
          }
        }
      }
    }

### The Hotkeys page

GraceUI › Hotkeys lists the menu key first, then every hotkey registered, with its mod, its name, its key ("Ctrl+K", or
"No key"), its pad chord ("D-pad Up, then View", or "No pad chord") and its state: "Bound"; "Unbound: no default";
"Unbound: ‹mod› took F9 first"; "Paused by its mod for now" (D206, D280). There the player changes any mod's key and pad
chord, or resets it (D208):

- A key or chord another bound hotkey has is asked first, and moved with the player's yes, the other hotkey left with
  none.
- The menu's key is never taken from it. Escape, Alt+F4, the modifiers and the Windows keys are refused.
- The player's bindings are kept between sessions, by mod and action, and applied at each registration.

So a mod needs no hotkey page of its own. The bindings live in game only: a host outside the game holds no hotkey table
(D211).

### describe_hotkey and HOTKEY_CHANGED

A mod that names its key in its own words ("Press T to talk") reads it with `describe_hotkey(consumer, hotkey_id,
&binding)` (ABI 1.4, cap `hotkey-bindings`, D210):

| `GraceUiHotkeyBinding` | Meaning |
|---|---|
| `bound` | `GRACEUI_HOTKEY_KEY_BOUND` (its key fires it now), `GRACEUI_HOTKEY_CHORD_BOUND` (its pad chord fires it now), both or neither |
| `key`, `modifiers` | Its key, a Windows virtual key, and its `GRACEUI_MOD_*`; 0 for none |
| `pad_chord` | `GRACEUI_PAD_CHORD(anchor, key)`; 0 for none |
| `key_text` | The key as the Hotkeys page writes it ("Ctrl+K"), NUL-terminated; empty for none |
| `chord_text` | The chord likewise ("D-pad Up, then View"); empty for none |

When the player changes a hotkey's key or pad chord, a mod connected with ABI minor 4 or more gets
`GRACEUI_EVENT_HOTKEY_CHANGED` with its `hotkey_id`, after its presses, and reads the binding again.

### What pressed it

`GraceUiEvent.hotkey_by` (ABI 1.7, cap `hotkey-by`, D243) says what made the presses `count` counts:
`GRACEUI_HOTKEY_BY_KEY`, `GRACEUI_HOTKEY_BY_CHORD`, or both when both did since the mod last polled. A GraceUI without
the cap writes 0 there.

### Letting go of a hotkey

A mod built with ABI minor 27 or more is told when a hotkey of its own is let go: `GRACEUI_EVENT_HOTKEY_RELEASED` with its
`hotkey_id` (cap `hotkey-release`, D521). It comes after the press it ends, whether its key or either button of its pad
chord went up, and whoever has the input by then.

- It says that nothing holds the hotkey down now. Let go and pressed again before the mod polled, a hotkey gives one
  `GRACEUI_EVENT_HOTKEY` with both presses, and its release once the second has ended.
- With modifiers, the key's own release ends it, not Ctrl's.
- Alt+Tab ends every one: no release will come from another window.

What shows at the press and goes at the release is there for as long as the player holds the key. A mod that toggles
something at each press passes the event over.

### Pausing a hotkey

`set_hotkey_enabled(consumer, hotkey_id, enabled)` (ABI 1.11, cap `hotkey-pause`, D280) pauses (`enabled` 0) or resumes
one of the mod's own hotkeys, such as while the game's own menu is open. GraceUI never guesses that moment: the mod
knows it.

- Paused, the hotkey neither fires nor keeps its key or pad chord from the game.
- The player's binding stays, held against other hotkeys, and the Hotkeys page says it is paused.
- A press under way stays whole on the side that saw it begin: one the hotkey took stays hidden from the game until
  released, and one the game saw begin reaches the game until released and fires nothing.
- It is not the player's change: no `GRACEUI_EVENT_HOTKEY_CHANGED`. A reconnect starts every hotkey live.
- It never waits on the game, so any of the mod's threads may call it. It answers `GRACEUI_OK`, also when the hotkey
  was so already, or `GRACEUI_REFUSED` for an id not the mod's.

### Page keys

A page key (ABI 1.13, cap `page-keys`, D306) is a hotkey that opens a page of the mod's own space: register it as any
hotkey, with `opens` set to the page's id (1 to 64 bytes, as page ids are). Check the cap first: a GraceUI before 1.13
reads the struct only as far as `name_length` and takes an ordinary hotkey.

- **Its first press** opens the menu on that page, its focus on the page's first map once the map is published (as a
  flow lands), the press masked from the game as the menu key's is. The mod hears no event of it: the player's own press
  opens the menu, never the mod (invariant 17). With the menu already open, the press takes it to that page.
- **Where the menu cannot open** (danger, loading, a game menu a provider names, another holder, GraceUI's menu off),
  the press reaches the game untouched, so the game's own action for that key happens as ever. A page key whose page is
  not among the space's pages for the game's view is the game's key until the page is there.
- **Pressed again** while the menu shows its page, the menu closes by its one close routine and the press reaches the
  game: the one exception to the closing press's mask (invariant 8), which G25 (a) names for a map key. The press is
  shown to every reader of the keyboard until it is released, never masked as a key held through a close.
- **Pause it** with `set_hotkey_enabled`, as any hotkey; paused, its key is the game's. The player rebinds it on the
  Hotkeys page.
- **Typed, it is a letter** (since 0.2.141): pressed in a desktop's window, in a field of the menu's being edited or
  while a key is being chosen, a page key is that one's as any other key is; the menu neither moves nor closes for it.
- **Keyboard only, for now**: a page key with a `pad_chord` is refused. A hold that lets the press through (proposal
  0017's) waits on a check in the game that a key unmasked mid-hold reads as a press there.

## Pad chords

A hotkey's pad chord (ABI 1.3, cap `pad-chords`, D204) is two of XInput's buttons in order, an anchor and a key, given
as `GRACEUI_PAD_CHORD(anchor, key)`: each exactly one `XINPUT_GAMEPAD_*` button, not a trigger or a stick, the two
different.

- The anchor always reaches the game.
- A key pressed while the anchor has been held for 150 ms is held back from the game.
- Both held for 0.4 s from the key's press fire the hotkey; the key never reaches the game, and both are hidden from it
  until each is released.
- Either released sooner replays the key to the game as one tap.
- Chords stand aside while any holder has input and whenever `request_input` would answer not now (danger, a game menu,
  loading, not ready): then the key reaches the game at once.

The times are estimates (EST), to be confirmed on a pad. A chord another hotkey has bound registers unbound, as a taken
key does. One action may have a key and a chord, each bound on its own, and either fires it. A mod built before ABI 1.3,
and any GraceUI before 0.2.14, answers a chord `GRACEUI_NOT_YET`.

A space's row action may also take a key or a pad chord from the player before it is sent (protocol 1.4, D209): see
[Components](components.md).

## The game's own list, answered for the player

When the player has said their answer, a mod may light the line it stands on in the game's own list, and choose it, by
single taps of the game's own keys (ABI 1.29, cap `list-taps`, D530). GraceUI gives the game a tap in its own read of the
keyboard, DirectInput's: nothing goes to Windows, to another program or to a hotkey. It is four actions and no more.
There is no way here to press a key at large, and none to hold one down.

**The player allows it first**, for each mod, on GraceUI's Installed mods page, and may take it back there. Until then
every ask is answered `GRACEUI_TAP_NOT_ALLOWED`, and at the first of them GraceUI tells the player where to allow it. Name
`list-taps` among your `caps`, and you are listed there from your connect on.

`tap_list(consumer, &tap, &answer)` asks for one tap. `tap.action` is `GRACEUI_TAP_UP`, `_DOWN`, `_CHOOSE` or `_TALK`;
`tap.key` is the key the player has for it in the game, a Windows virtual key. It is answered at once:

| `answer` | Meaning |
|---|---|
| `GRACEUI_TAP_TAKEN` | Under way; its `ticket` names it in its event |
| `GRACEUI_TAP_NOT_ALLOWED` | The player has not allowed the mod |
| `GRACEUI_TAP_INPUT_HELD` | Another mod, or GraceUI's menu, holds input |
| `GRACEUI_TAP_PLAYER` | The player holds a key, a mouse button or a pad's control that the game sees, or turns the camera under your panel |
| `GRACEUI_TAP_UNDER_WAY` | The last tap is not over, or the player is held back for another mod |
| `GRACEUI_TAP_NOT_HELD_BACK` | The choice or the talk, while a key of the player's could reach the game |
| `GRACEUI_TAP_TOO_MANY` | 40 taps within 10 s, or held back within the last half second |
| `GRACEUI_TAP_NOT_NOW` | Danger, a loading screen, the game's window not in front, or GraceUI not drawing |
| `GRACEUI_TAP_NO_PRESS` | On a page of goods (below): the player has not pressed your button, or what the press went for is over |

A tap ends by itself: the game reads the key down twice at least and for 50 ms, then up, whatever the mod does meanwhile.
`GRACEUI_EVENT_TAP` tells its `ticket` and `tap_end` once: `GRACEUI_TAP_END_GIVEN`; `_PLAYER`, the player pressed something,
so it was let go at once and the game may have read it or not; `_UNREAD`, the game did not read its keyboard within 200 ms,
so it never arrived; `_STOPPED`, by danger, a load, the window left or another holder. Ask for the next once it has come.

**The choice** needs the player's own keys kept from the game, so that none of theirs answers instead:

- **With your panel open**, holding the keyboard, the mouse and the pad, there is nothing more to do. The player's keys
  are your panel's, and the taps reach the game all the same.
- **With your panel holding less than all three** (a chat box opened from a pad, which leaves the mouse to the game),
  `hold_back_player` holds the rest back around the choice, as below; your own hold goes on.
- **With no panel**, `hold_back_player(consumer, &answer)` keeps them from the game for 150 ms, and to the end of a choice
  taken within them. Look at the lit line and ask at once: what the player held until then is up for the game before the
  tap comes (before GraceUI 0.2.199 such an ask could be answered `GRACEUI_TAP_PLAYER` until the game's next read: ask
  again then, within the 150 ms). No other mod's tap is taken meanwhile. It is no holder: no pointer, no events, and the
  menu's key and the keyboard's hotkeys work as ever; a pad chord does nothing meanwhile. What the player still holds at
  its end stays hidden from the game until they let go.

**The talk** (`GRACEUI_TAP_TALK`, ABI 1.30, cap `tap-talk`, D542) begins the talk the game offers, so that a row of yours
can open the game's own page for it. It goes by the choice's rules. Name `tap-talk` among your `caps` beside `list-taps`:
without it the tap is answered `GRACEUI_TAP_NOT_ALLOWED`, for the player was never told. A player who allowed you the three
before you named it is asked again, and until then no tap of yours is taken. The same key does other things where no talk
is offered: look first that one is, and with whom, and that no window of a talk is up.

**What GraceUI can't see, and you must:** which list is up, which line is lit, and that nothing has changed since you
looked. So look before each tap and after it; give up when a line is not where it should be; and within the holding back,
look once more before you choose. Never tap on a page of goods, where the choice buys, but as the next part has it. A pad that the game doesn't read
through XInput is neither seen nor held back, nor is a pointer that rests on a line. And what is held back is what the
game's window is told and what DirectInput and XInput read: a game that asks Windows itself which keys are down
(`GetKeyState`, `GetAsyncKeyState`) still sees the player's.

Each tap is a line in GraceUI's log: whose, which, and how it ended.

### Buying and selling for the player

With ABI 1.33 (cap `tap-goods`, GraceUI 0.2.206, D556) one press of your "Buy" can do the whole of it in the game's own shop:
the way to the good, the choice, the box that says one piece, and out again. A choice there spends something that doesn't come
back, so more stands before it:

- **Say where the tap is for.** `GraceUiListTap`'s `where` is `GRACEUI_TAP_ON_GOODS` for a page of goods, a shop's or the
  player's own. `GRACEUI_TAP_LEFT`, `_RIGHT`, `_BACK`, and `_PREVIOUS_KIND` and `_NEXT_KIND` for a page that shows one kind of
  goods at a time, are for such a page alone, and `GRACEUI_TAP_TALK` never is. Back goes by the choice's rules, with the
  player held back; the others move the light and need none of that. The way
  into the page, the talk and the entry in the game's list, goes unmarked as above.
- **The player allows it by itself**, on Installed mods under "Buying and selling": name `tap-goods` among your `caps`. What
  they said of lists and talks counts for nothing here.
- **The player presses first.** The button of a list GraceUI draws for you ([A button](world.md#a-button)), pressed by key,
  pad or mouse, opens it, as GraceUI itself sees it: you have nothing to call. From there your marked taps are taken for 30
  seconds, and two of them may choose, the good and the box. One press, one piece.
- **Whatever ends one tap early ends them all**, and so does anything of the player's that reaches the game, danger or a
  load. From then on the answer is `GRACEUI_TAP_NO_PRESS`, until they press your button again. The game's page stays open, and
  the player goes on by hand: say so in a word.

GraceUI can't see that the lit good is the one the player meant. Choose only when the game itself says so, by its own number
for it and never by its place, and by two looks that agree. Look at what the player has before and after, and say nothing was
bought only where you know it. Leave any question the game asks to them. Press back once, and only on a look that shows the
page; its key may not be Escape, which opens the game's own menu.

## Danger

A mod that knows the game's state may register as a world-state provider with `set_world_state` (D78;
[The C ABI](abi.md#world-state)). Every provider's claims are combined:

- Any provider's danger closes every view at once and cancels any open confirmation (invariant 9); any provider's danger
  or loading ends the input holder.
- A view opens only when every provider allows it, or at the title screen.
- `request_input` answers not now with its reason: danger, loading, a game menu open, or the overlay not ready.

Without a provider there is no danger close: GraceUI reads no game state, views open at any time, and capture still
masks game input while a holder has it (D78).

## Steam's floating keyboard

The mod that holds input with the keyboard, whose field begins editing from the pad (its pad events say so), may ask
GraceUI to open Steam's floating keyboard beside the field with `pad_keyboard(consumer, &keyboard)` (ABI 1.10, cap
`pad-keyboard`, D276). The mod then makes no call into Steam of its own: GraceUI opens it through the
`steam_api64.dll` the game has already loaded, never loads it, and calls no game code.

| `GraceUiPadKeyboard` | Meaning |
|---|---|
| `mode` | `GRACEUI_PAD_KEYBOARD_LINE` (one line: Enter ends it), `_LINES` (several lines), `_EMAIL` (an e-mail address) or `_NUMERIC` (digits) |
| `panel` | The mod's panel that holds the field |
| `x`, `y`, `width`, `height` | The field in the panel, width and height more than 0 |

- The keyboard types into the game's window as keys do, so the mod's field takes its characters as the holder's other
  key events.
- A null keyboard closes the one GraceUI opened for the mod; GraceUI closes it itself when the mod's holder ends,
  whatever ends it (invariant 7), when the holder goes on without the keyboard (since 0.2.205, D553), and at the mod's
  disconnect.
- Steam shows it on a Steam Deck or in Big Picture only. `GRACEUI_UNAVAILABLE` means no keyboard to show here (Steam's
  library or its exports missing, Steam not started, or Steam declining), and GraceUI's log says which.
- `GRACEUI_REFUSED` answers a mod that does not hold input with the keyboard, among the other checks in
  [The C ABI](abi.md#pad_keyboard).
- It may take a moment, as Steam's call does: call it from the mod's own thread.
