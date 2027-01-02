# A panel in the world, and a list GraceUI draws

Two things a mod can do with a panel of its own from ABI 1.27 (GraceUI 0.2.194, D519 to D521): stand it in the game's
world, beside somebody, and hand GraceUI a list to draw on it. Each works without the other. Together they are a
person's own menu beside them: what they sell, what they can be asked, what they are talking about.

Like every part of GraceUI, neither reads the game (D78). A mod gives GraceUI the camera and the places, says what the
rows are, and does what a chosen row means.

## A panel in the world

`set_panel_place(consumer, panel_id, &place)`, cap `world-panels`, stands one of the mod's panels in the world. Call it
once for each of the game's frames, from the thread that has just read the camera: it waits for nothing and allocates
nothing. A null place lays the panel on the display again.

| `GraceUiPlace` | Meaning |
|---|---|
| `frame` | The game's frame it was read in, any number that rises: a place with a lower one than the panel's last is let go. 0: always taken |
| `camera` | Where the camera is |
| `camera_right`, `camera_up`, `camera_forward` | Its three directions, each of length 1 and at right angles to the others. Either handedness |
| `fov_y` | The picture's vertical field of view, in radians |
| `aspect` | The picture's width by its height, where the game draws bars around it; 0: the display's own |
| `world_up` | Away from the ground |
| `beside`, `beside_height`, `beside_radius` | The feet of whom it stands beside, their height, and half their width for somebody large (0: a person's) |
| `faces` | What the screen faces: the player's character |
| `object_size` | Its size in the world (ABI 1.30, cap `world-object`): 0, or 0.25 to 4; below |
| `front`, `front_count`, `front_size` | What is seen before the screen (ABI 1.32, cap `world-front`): up to 16 rods with round ends; below |

All of them are in the game's own units, metres. What GraceUI then does:

- **Its size.** One of the panel's pixels is one of the display's at the person's distance, so that words are as large
  and as sharp as on the display. Past 3.6 m of height the screen grows no more, and looks smaller from further off.
- **Its size as an object's** (ABI 1.30, D539). With `object_size` above 0 the screen is as large in the world wherever
  the camera is: smaller further off and larger close by, as the person beside it. 1 is 3.4 mm for one of the panel's
  pixels at 1080 lines, a list of GraceUI's about as high as a person; 0.5 is half of it. Give the player's own size here,
  in every place. It never fills more than nine tenths of the display, and far off it may be too small to read: that is
  what an object does. While it holds input it slides up or down just so far that all of it is seen; less and less far
  as the camera comes to look steeply down or up at it, where that helps no more.
- **Its side.** It stands on the side of the person that the camera sees better, and changes sides through a fade, once
  the other has been clearly better for a second. It never jumps.
- **How it moves.** It glides, also where the display shows more pictures than the game has frames (frame generation, a
  fast display): GraceUI keeps the last few places, and draws the screen as it stood one of the game's frames ago,
  between the two on either side of that moment. So give a place in every one of the game's frames, as soon as the
  camera is read, and never from a slower thread. A mod with no code in the game's frames does as well with a thread that
  looks at the camera every 2 ms and gives a place as soon as it has moved, and the same place again every 100 ms or so
  where nothing moves, which keeps the screen in sight and is no measure of how often places come: in a steady turn no step is a tenth longer or shorter than another, and the screen is 20 ms behind. Read every
  33 ms, some steps are half as long again, and it is 50 ms behind. Where the camera or the person jumps, the screen
  jumps with them.
- **From behind**, from its edge or from high above, it fades out, between 65 and 80 degrees off its face. A screen that
  faces the player's character is read from about two thirds of all directions of the camera.
- **What is in front of it.** GraceUI knows where the screen is, not how far away what is in the picture is, so nothing
  in the world covers it but what the mod names itself ([Somebody before it](#somebody-before-it)). It is drawn beneath
  every panel that lies on the display, and the farther of two first.
- **When the mod says nothing.** A place 250 ms old hides it. A load or a pause needs no call.

Everything else is as for any panel: `show_panel` and `hide_panel`, the mod's own draw lists in the panel's own pixels,
an `on_present` callback (its `x` and `y` are then 0). While it stands its anchor and offsets are not used.

### Somebody before it

With ABI 1.32 (cap `world-front`, D551) a place also says what stands before the screen, the player's own character above
all: up to `GRACEUI_FRONT_MAX` (16) rods with round ends, each from `a` to `b` in metres with its `radius` (0.01 to 2).
The screen is then not drawn where a rod is nearer to the camera than it is, so that it seems to stand behind the figure.
The edge is a pixel or two of the display, only to be smooth (some 3 cm before GraceUI 0.2.206, D559): what shows round the
figure is what your rods are wider than the body. Take their radii a little too small rather than too large.

```c
GraceUiCapsule body[14];
size_t rods = 0;
body[rods++] = (GraceUiCapsule){{px, py, pz}, {cx, cy, cz}, 0.17f};  /* the pelvis to the chest */
body[rods++] = (GraceUiCapsule){{hx, hy, hz}, {tx, ty, tz}, 0.13f};  /* the head */
/* the upper and lower arms at about 0.06, the thighs at 0.09, the lower legs at 0.07 ... */
place.front = body;
place.front_count = (uint32_t)rods;
place.front_size = sizeof body[0];
```

- Read the joints in the same frame as the camera, and give a place whenever either has moved: a figure moves while the
  camera stands still. The rods glide with the camera as the screen does; while their number
  stays the same each goes its own way from place to place, so give them in the same order every time.
- It is the outline of a body: a cloak, a wide hat or a shield is still drawn over, or leaves a gap. Rods a little thinner
  than the limbs look better than thicker ones: a gap is seen sooner than an edge that is drawn over.
- **The better side** of the person is now also the one that the figure covers less of: with a quarter of the screen
  behind the figure it goes to the other side, unless that is seen some 14 degrees worse, after a second and through a
  fade, as ever. It never goes where its middle would be past the display's edge for that.
- The array is the mod's own and read within the call. More than 16 rods, a radius outside 0.01 to 2 or a number that is
  none: the whole place is refused.
- No rod, or `front_count` 0: nothing covers it, as before.

**Input.** `request_input` works as ever, and a pointer event gives the point of the panel under the pointer, however it
stands; past the screen's plane it is -1, -1. While the screen can't be seen, from behind, off the display or with an old
place, the answer is not now (`GRACEUI_NOT_NOW_NOT_READY`), and a holder whose screen has not been seen for two seconds ends with
`GRACEUI_CLOSED_NO_RENDER`, so that nobody is left without their keys for a screen they can't see.

| Answer | When |
|---|---|
| `GRACEUI_OK` | Taken, whether the panel is shown or hidden |
| `GRACEUI_REFUSED` | A panel that is not the mod's, or a window; a place smaller than 1.27's; a number that is not finite; directions that are not of length 1 or not at right angles; a field of view or a height that nobody has. GraceUI's log says so once for each connection of the mod |

## A list GraceUI draws

`set_panel_list(consumer, panel_id, json, length)`, cap `list-panels`, gives a panel a title, tabs and rows, drawn by
GraceUI in the menu's look, at the player's Menu size, in Plain text if they chose it. The mod gives the list again
whenever something in it changes:

<!-- snippet: src/graceui-mock/tests/mock_tests.cpp -->

      const std::string_view wares = R"({"title":"Tinker","rows":[{"id":"kettle","label":"Copper kettle"}]})";

| The list | |
|---|---|
| `title`, `note` | At its top, left and right (80 and 40 characters at the most): who it is, and what the player has to spend |
| `text` | Over the rows, whole, and scrolling with them (1,000): what is asked |
| `tabs`, `tab` | Up to 8, each an `id` and a `label` (24 characters), and the one that is open |
| `rows` | Up to 200 |
| `empty` | Said when there are none (200) |
| `back` | `false` when there is no step back: Escape and B then tell the mod nothing |

| A row | |
|---|---|
| `id` | 1 to 64 letters, digits, `.`, `_`, `-` and `:`, its own among the rows |
| `label`, `note` | Its words (200 characters), and more under them (400) |
| `value`, `value_note` | At its right end: a price (24), and under it "3 left" (40) |
| `icon` | One of the menu's own names ([Components](components.md)) |
| `off`, `why` | Faint, and pressed for nothing; and why, in the note's place (120) |
| `press` | `false`: looked at as any other, and not pressed; its `why` stands beside the button ([below](#a-button)) |
| `marked` | In gold, wherever the focus is: the one being talked about |

Every word is shown: a row is as high as its words need. Where a row, or the question over the first one, is higher than
the screen, Up and Down read on before they move the focus.

Only the `title`, and of each row its `id` and `label`, must be there. The whole is UTF-8, 64 KiB at the most. A
member GraceUI doesn't know is passed over; anything else wrong refuses the list, and the log says where, never what.

### Goods, as pictures

What a merchant has is a list with `"layout": "grid"` (ABI 1.28, cap `list-pictures`): pictures side by side, as a shop's
window has them, with the open tab's name and what there is to pay with over them, and the one looked at named and told
of under them.

| Of the list | |
|---|---|
| `layout`, `columns` | `grid`, and how many stand side by side: 3 to 8, else 5 |
| `picture` | Beside the title |
| `note_picture` | The sign of what is paid with, before `note` and before each price |

| Of a tab, or of a row | |
|---|---|
| `picture` | Its number in the sheet |
| `value`, `value_note` | The price under the picture, and how many are left, at its corner |
| `dear` | The price in red: more than the player has |
| `kind`, `facts`, `note` | Under the goods while it is looked at: what kind of thing it is, up to 4 pairs of `label` and `value`, and its words |

The pictures are the mod's. `set_list_pictures(consumer, &sheet)` gives them as one sheet of equal cells, RGBA, at most
2,048 pixels a side; its pixels are copied before the call returns. Give it when the goods are shown, and again when a
picture in it is new: each call uploads the whole sheet, so never each frame. A list may come before its pictures: a cell
shows its name until then. Cells of 128 to 192 pixels stay crisp up to 4K, and with sides that divide by 4 they stay so
on a screen seen small, for GraceUI then keeps smaller copies of them (D545). One sheet serves all of a mod's lists. Take
it away with a null when the goods are closed: until then its pictures stay on the GPU, and GraceUI never writes them
anywhere. Take it away too before a sheet whose numbers mean other goods: while a sheet is on its way, a few frames, a
list is drawn with the one before it. A sheet that only gains pictures keeps its numbers, and needs no null.

The name has as many lines as the longest in the grid needs, and so has the note as long as two lines of goods stay in
sight: on a small display keep notes under some 250 characters.

The arrows go through the goods, left and right too; Q and E, or LB and RB, turn the tabs; the one under the mouse is
looked at, and Enter chooses the one looked at. A grid takes no `text`, and draws no row's `icon`. It takes up to 24
tabs: where they don't all fit, some are shown, and they move with the open one. A mod that names `list-pictures` with `world-panels` and `list-panels` in its `caps` has the grid's letters
baked larger as well.

### Goods in sorts

`"apart": true` says that a sort begins with this row (ABI 1.31, cap `list-apart`, D547), as a player's own things stand
in sorts within a tab: it starts a new line of pictures, with a thin line over it. The arrows go over the line in their
own column: past a line too short for it they stand on its last, and come back into the column on the next that is long
enough. The first row needs no mark. An older GraceUI passes it over, and the goods follow each other without a line.

### A button

`press` names what pressing a row does, in up to 24 characters, on a button at the foot (ABI 1.30, cap `list-press`,
D541): `"press": "Buy"`. A click on a row then only looks at it, as the arrows do. The button, Enter, A, or a second click
on the same row presses it, and the mod hears `GRACEUI_LIST_ROW` as ever. Give it to goods and to whatever else costs
something. Where your next list no longer has the row in focus, as when the last of a good was bought, the button and
Enter press nothing for half a second: a second press was meant for the row that is gone (D546).

A row with `"press": false` can't be pressed now: the button is greyed while it is looked at, with the row's `why` beside
it ("Too few runes" in a few words). Unlike `off`, it leaves the row as it looks. An older GraceUI passes both over: a
click presses at once there, so weigh the press yourself when it comes.

A row may have a word of its own for the button, where pressing it does something else than pressing the others: `"press":
"Buy"` for the list, and `"press_word": "Buy in the shop"` on a row (up to 24 characters, since GraceUI 0.2.206, D555). The
button says it while that row is looked at, and is as wide as the longest of them from the first. Where your next list changes
the word while the player presses, the press is for neither. An older GraceUI passes it over and says the list's word.

### Only to look at

`choose` false is for rows that nothing comes of yet, such as goods that can't be bought here: the player goes through them
and reads what is said of each, no press does anything, and the foot doesn't offer it. `text`, `back` and `tabs` are as
ever. Since GraceUI 0.2.197; an older one tells the mod of a press all the same, so pass it over.

### A question

A question with its two or three answers is a list too: the question in `text`, the answers as rows, and `back` false if
the player has to choose. Give each question's answers ids of their own, for the focus stays on a row by its id.

- **Its size is GraceUI's.** 460 px wide by the Menu size, and as high as it needs, up to 46 % of the display's height;
  then the rows scroll. A grid is as wide as its columns, and up to 80 % of the display's height. `set_panel_bounds` still moves a list that lies on the display. `submit` and
  `set_on_present` are refused.
- **Say that you use it.** A mod that names `world-panels` and `list-panels` among its `caps` when it connects has the
  letters of its lists baked larger for them, and smaller too (D544), so that they stay crisp on a tilted screen and on
  one seen from further off; its lines keep a pixel of the display. Without that the menu's own letters serve, a little
  softer. A mod that draws a standing panel itself does the same with a face about twice as large as it is seen.
- **Without the input** it is shown with no focus and no keys at its foot: something to look at while the player walks,
  fights or types in a field of the mod's. Nothing of it moves as the input goes and comes: a grid has room for the keys'
  words from the first, and a list of rows keeps the room it once made for them (since 0.2.205, D554).
- **Give it again as often as you like**: the focus, the scroll and the light under a resting pointer stay where they are,
  by the rows' ids.
- **With it** (`request_input` for its panel), GraceUI takes the keys (the arrows, Page Up and Down, Enter, Q and E for
  the tabs, Escape), the pad (the d-pad or the left stick, A, LB and RB, B) and the mouse with its wheel. The focus
  begins on the marked row. A list given to a panel that holds input already takes it over, and gives it back when it is
  taken away.

A mod that asked with `GRACEUI_INPUT_EVENTS` hears what was chosen, and no single key, as `GRACEUI_EVENT_LIST` with the
panel in `panel_id` and the id in the mod's `frame` buffer:

| `list_event` | |
|---|---|
| `GRACEUI_LIST_ROW` | A row was pressed |
| `GRACEUI_LIST_TAB` | The player turned to another tab: answer with its rows |
| `GRACEUI_LIST_BACK` | Escape or B: go a step back, or let go of the input |

Its holder's end comes as ever (`GRACEUI_EVENT_INPUT_ENDED`). The mod's own hotkeys come to it while its list has the
keyboard, before the list's own keys, so that the key that opened it can close it, whichever it is; a pad chord does not,
for the pad is the list's. GraceUI itself does nothing with a choice: what a row means is the
mod's.

<!-- snippet: src/graceui-mock/tests/mock_tests.cpp -->

      REQUIRE(request_input(me, panel, GRACEUI_INPUT_EVENTS).answer == GRACEUI_INPUT_GRANTED);
      REQUIRE(graceui_mock_choose(panel, GRACEUI_LIST_ROW, "kettle") == 1);
      REQUIRE(graceui_mock_choose(panel, GRACEUI_LIST_BACK, nullptr) == 1);

### The mouse, beside a chat box

While another panel of your mod's holds input, such as a chat box the player types in, the list beside it can still be
clicked (ABI 1.31, cap `pointer-list`, D549). `set_pointer_list(consumer, panel)` names the one list for it, in the world or
on the display; 0 takes it back. Say it once: it stands until you name another or the panel is removed, and works whenever
a holder of yours on another panel has the mouse.

- The row under the pointer is lit, and a click on it comes as `GRACEUI_EVENT_LIST` with the list's `panel_id`, a click on
  a tab and the wheel as in a list that holds input. `press`, `off` and `choose` hold as they do there.
- A list whose own panel holds the mouse alone ([The mouse alone](input.md#the-mouse-alone)) works in the same way.
- The keys and the pad stay with the panel that holds input, so the list's foot names none of them and there is no
  `GRACEUI_LIST_BACK`.
- Where the holder's panel lies over the list, the pointer is the holder's. Of a click the list took its holder hears
  nothing; the pointer's moves it always hears.

<!-- snippet: src/graceui-mock/tests/mock_tests.cpp -->

      CHECK(api->set_pointer_list(me, list) == GRACEUI_OK);

## A key held to look

A mod built with ABI 1.27 is also told when a hotkey of its own is let go (`GRACEUI_EVENT_HOTKEY_RELEASED`,
[Input and focus](input.md#letting-go-of-a-hotkey)). Show the panel at the press and hide it at the release, and the
player looks for as long as they hold the key, with the game going on under it.
