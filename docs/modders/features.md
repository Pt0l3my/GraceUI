# Features by version

A mod meets two version numbers.

- **The bridge protocol** (`src/grace-protocol/protocol.toml`): its page data names the protocol minor it needs, its
  `minor`. GraceUI refuses page data above its own minor, saying which it needs (D264); a view of an older minor draws
  nothing it does not know.
- **The C ABI** (`src/grace-abi/include/graceui.h`): a mod connects naming the ABI version it was built against. The
  table of slots only grows within a major; every struct starts with its size, so an older mod's smaller struct is read
  as it was. A mod asks whether a feature is there by its cap string (`has_cap`), never by GraceUI's version.

Both majors are 1. The decision named in each row is in `docs/DESIGN.md` §13.

## The protocol

| Minor | GraceUI | Decision | What it adds |
|---|---|---|---|
| 1.0 | 0.2.0 | D159, D160 | The envelope and message kinds, the settings description, a space's page data: categories, pages, tabs, sections, settings and shortcut blocks, components bound to topics, header actions |
| 1.1 | 0.2.0 | D172 | A result's `detail`, the refusal in the space's own words; a stream cleared by an empty batch past a gap |
| 1.2 | 0.2.8 | D192 to D195 | A table's row actions and row secret; the form block; a text setting's `choices_from` |
| 1.3 | 0.2.12 | D202 | A section's chip, live status and own actions |
| 1.4 | 0.2.16 | D209 | A row action that captures a key or a pad chord first |
| 1.5 | 0.2.19 | D215 | Topic families; a page's master list, its tabs and sections the chosen row's detail |
| 1.6 | 0.2.20 | D216 | Slow commands, answered within 90 s |
| 1.7 | 0.2.21 | D217 | The editor block, and the `conflict` error |
| 1.8 | 0.2.25 | D221, D224 | Sensitive commands and settings, refused from paired devices; the view that sent a command |
| 1.9 | 0.2.26 | D226 | File commands, the upload block and its ticket; welcome's view |
| 1.10 | 0.2.42 | D248 | A category at the rail's foot |
| 1.11 | 0.2.43 | D250 | A table's or a master list's filter bar |
| 1.12 | 0.2.44 | D251 | The document block; a form's prose field; the report preview's command |
| 1.13 | 0.2.45 | D252 | A space's quick switches; a page's live updates |
| 1.14 | 0.2.47 | D254 | A space's scope and its scoped pages; tables and master lists read a page at a time; a filter's own choices |
| 1.15 | 0.2.49 | D256 | A header action that is a switch on a state topic's boolean |
| 1.16 | 0.2.50 | D257 | A filter bar on a stream, a live feed or a log tail |
| 1.17 | 0.2.51 | D258 | A page in the browser alone, shown with a setting, gated, with a ribbon |
| 1.18 | 0.2.55 | D262 | A filter's own choices on any bar, words for its rows' values |
| 1.19 | 0.2.56 | D263 | A report preview's Copy and Save, and the text it shares |
| 1.20 | 0.2.57 | D264 | A page and a topic on this PC alone, never on a paired device |
| 1.21 | 0.2.67 | D274 | A confirmation that waits before its second press counts; a private topic |
| 1.22 | 0.2.70 | D277 | A category's line icon, one of GraceUI's own |
| 1.23 | 0.2.71 | D278 | A page that is a flow, outside the rail, its tabs its steps; an action that opens a page once answered |
| 1.24 | 0.2.83 | D295 to D300 | A space's maps and the `map` block: land in relief in the browser, from tiles the space answers |
| 1.25 | 0.2.88 | D307 to D312 | A map's layers (marks, lines, areas, labels) from the space's topics, with tooltips, a detail, a timeline and new things, in both views |
| 1.26 | 0.2.90 | D314 | A map's glow level, full, soft or off, from a setting of the space's |
| 1.27 | 0.2.130 | D360 | A table column's `tag`: a member of the row drawn as a chip after the cell's words, in both views |
| 1.28 | 0.2.131 | D361 | `graphs` and the `graph` component: things and their links in 3D, play time along one axis, in the browser view; in game from 0.2.132 |
| 1.28 | 0.2.132 | D362 | The graph in the game's menu: lit bodies from the atlas, the browser's stops and walk, keys, pad and mouse |
| 1.29 | 0.2.133 | D363 | Six line icons for a graph's kinds: `person`, `pin`, `swords`, `candle`, `flame`, `broken` |
| 1.29 | 0.2.133 | D364 | A graph's `family` and its body's `parts`, members drawn before the topic's own; each body at most 256 KiB |
| 1.29 | 0.2.133 | D365 | A graph on a scoped page from a family, the scope's member drawn, begun afresh at another scope |
| 1.29 | 0.2.134 | D366 | A burst of a graph's parts sent as a tab reads it; the chosen node kept by its id when a part changes; links faint until hovered or chosen |
| 1.29 | 0.2.134 | D367 | A long graph drawn to its end in game: far nodes as dots, one a few pixels, each thread one line |
| 1.30 | 0.2.135 | D368 | A graph's `chains`: each a strand of its steps with a row below the graph, framed on a press; a private `detail_family` |
| 1.31 | 0.2.137 | D370, D371 | A graph's nodes with a picture of the mod's own (`image`) |
| 1.31 | 0.2.137 | D372 | A document's quotation, with who said it |
| 1.32 | 0.2.141 | D379 | 128 topics a space, 64 before |
| 1.33 | 0.2.149 | D400 | A table's row opens a document under it (`row_detail`); a column's `tone`, `dot` and `tag_tone`; a document's second column |
| 1.34 | 0.2.153 | D409 | A master list under headings (`master.group`); a filter and a search over a member that holds a list; a document's link to a row of another page's list |
| 1.35 | 0.2.158 | D425 to D427 | A number on its switch's row (a setting's `with`); sections in two columns (`column`); the `transcript` component |
| 1.36 | 0.2.159 | D429 to D432 | What a family follows (`of`: the row, the scope or both); a scoped list's plain one while no scope is in view (`master.unscoped`); a tab there while a topic has something for it (`shown_with`) |
| 1.37 | 0.2.165 | D443 to D445 | A section there while a topic has something for it (`shown_with`), in a flow's step too; a picker on another picker's row (`with`); a picker's own words for no choices (`empty`); a form field's `example` |
| 1.38 | 0.2.166 | D448 | A text setting's `example` |
| 1.39 | 0.2.171 | D464 | `download_commands`: a command whose answer gives the browser a file to save, and the result's `file` |
| 1.39 | 0.2.171 | D467 | 24 sensitive commands a space, 16 before |
| 1.40 | 0.2.184 | D499 | A form's and an upload block's `key`: the chosen row's id with the command; an upload block's `several`: up to 50 files, one after another |
| 1.40 | 0.2.184 | D500 | 32 sensitive commands a space, 24 before; a file command may be slow |
| | 0.2.185 | D501 | Every button shows that it is under the mouse, pressed, at work, and how it was answered; no change to a page |
| 1.41 | 0.2.185 | D502 | An action's `choices_from` and `chosen`: a window over the page to choose from, before its command |
| 1.41 | 0.2.185 | D503 | A header's or a section's action's `key`: the chosen row's id with the command |
| 1.41 | 0.2.185 | D504 | An upload block's `file_name`: the file's own name with the command |
| | 0.2.186 | D505 | A search finds a name without its accents, and a sort puts É among the E's; no change to a page |
| 1.42 | 0.2.187 | D506 | An action's `place`: two of your numbers moved on the screen with the arrows, the menu out of the way; `moving` with each change but the last |
| 1.43 | 0.2.188 | D508 | `finds`: things of your own, such as people, found by the search over every page |
| 1.44 | 0.2.190 | D511 | A row action's `words`: one of the row's texts changed in a window, sent as `value`; `row_detail` beside a master list |
| | 0.2.201 | D537 | A search looks for each typed word by itself, in any column and any order; no change to a page |
| 1.45 | 0.2.201 | D543 | A number setting's `preview`: a small picture under its slider of the size it gives |
| 1.34 | 0.2.153 | D410 | A header switch with words to confirm, asked before it is turned on; what a confirmation asks, read in game |

## The C ABI

| Minor | GraceUI | Decision | Cap | What it adds |
|---|---|---|---|---|
| 1.0 | 0.1 | D69 to D78 | `notices`, `panels`, `textures`, `faces`, `input`, `world-state`, `hotkeys` | `GraceUI_RequestApi` and `connect`; notices; panels and their checked draw lists; textures and faces in the registration window; the input holder; world-state providers; hotkeys |
| 1.0 | 0.2.0 | D169 | `pages` | `register_pages`, `publish`, `answer`, and poll's protocol events: a mod's space in both views |
| 1.1 | 0.2.1 | D176 | `holder-events` | The holder's keys, characters, pointer and pad through poll (`GRACEUI_INPUT_EVENTS`); `set_caret` for the IME |
| 1.2 | 0.2.2 | D180 | `display` | The display at connect and `GRACEUI_EVENT_DISPLAY`; faces baked at the player's scale (`GRACEUI_FACE_SCALED`) |
| 1.3 | 0.2.14 | D204 | `pad-chords` | A hotkey's pad chord |
| 1.4 | 0.2.16 | D210 | `hotkey-bindings` | `describe_hotkey`, and `GRACEUI_EVENT_HOTKEY_CHANGED` when the player rebinds one |
| 1.5 | 0.2.17 | D212 | `wake` | `wake_event`, a handle set when something is kept for the mod |
| 1.6 | 0.2.26 | D226 | — | A file command's file, uploaded in the browser on this PC, in poll's event |
| 1.7 | 0.2.38 | D243 | `hotkey-by` | Whether a hotkey was pressed by its key or its pad chord |
| 1.8 | 0.2.52 | D259 | `on-present` | `set_on_present`: a panel drawn in each frame by its mod's callback, timed by GraceUI |
| 1.9 | 0.2.61 | D268 | `plain-text` | Whether Plain text is on, at connect and in `GRACEUI_EVENT_DISPLAY` |
| 1.10 | 0.2.69 | D276 | `pad-keyboard` | `pad_keyboard`: Steam's floating keyboard for the holder's field |
| 1.11 | 0.2.72 | D280 | `hotkey-pause` | `set_hotkey_enabled`: one of the mod's own hotkeys paused and resumed, a press under way kept whole |
| 1.12 | 0.2.83 | D298 | `tiles` | `GRACEUI_EVENT_TILE` and `answer_tile`: a map's tiles asked of the space and answered by it |
| 1.13 | 0.2.87 | D306 | `page-keys` | A page key: a hotkey that opens a page of the mod's space, its second press the game's |
| 1.14 | 0.2.100 | D323 | `log` | `log`: a mod's lines in GraceUI's log, under its id, within a budget |
| 1.15 | 0.2.126 | D350 | `panel-bounds` | `set_panel_bounds`: a panel moved or resized in place, for a new display size or Menu size |
| 1.16 | 0.2.129 | D353 | `windows` | `create_window`, `open_window` and `GRACEUI_EVENT_WINDOW`: windows in GraceUI's desktop ([Windows](windows.md)) |
| 1.17 | 0.2.136 | D369 | `pictures` | `capture`, `forget_pictures` and `GRACEUI_EVENT_CAPTURED`: pictures of the game's frame ([Pictures](pictures.md)) |
| 1.18 | 0.2.138 | D373 | `picture-bytes` | `GRACEUI_CAPTURE_BYTES` and `take_capture`: a capture's JPEG handed to the mod that asked it, never kept ([Pictures](pictures.md#for-its-bytes)) |
| 1.19 | 0.2.139 | D374 | `pointer` | `GRACEUI_INPUT_POINTER_AT`, `set_input_wants` and `set_pointer_shape`: where the holder's pointer starts, the mouse dropped and taken back, and its shape ([Input](input.md#the-holders-pointer)) |
| 1.20 | 0.2.140 | D375 | `open-page` | `open_page` and `GRACEUI_CLOSED_OPEN_PAGE`: GraceUI's menu opened on one of the mod's own pages, its holder handing input over ([Input](input.md#your-page-in-graceuis-menu)) |
| 1.21 | 0.2.147 | D393 | `notice-keys` | `{menu_key}` in a notice's text: the name of the key that opens GraceUI's menu, as the player set it ([Notices](abi.md#notices)) |
| 1.22 | 0.2.152 | D408 | `browser-view` | `browser_view`: the port, this PC's tabs and how long since the last one left; `GraceUI_ServeOnly` and `stop_serving`: a mod's pages served with the game closed ([Pages with no game](abi.md#pages-with-no-game)) |
| 1.23 | 0.2.161 | D434 | `panel-picture` | `GRACEUI_CAPTURE_PANEL`, `show_picture` and `GRACEUI_EVENT_PICTURE`: one of the mod's kept pictures in its own panels ([Pictures](pictures.md#in-your-own-panels)) |
| 1.24 | 0.2.171 | D464 | `files` | `answer_file`: a file with a command's answer, for the browser to save ([A file for the browser](protocol.md#a-file-for-the-browser-139)) |
| 1.25 | 0.2.181 | D491 | `face-edges` | `GRACEUI_FACE_EDGE`: a face's soft edges, for words over the game ([Words over the game](panels.md#words-over-the-game-125)) |
| 1.26 | 0.2.182 | D493 | `glyph-pairs` | A glyph table's `pairs`: the room between characters that would run into each other, and the joined fi and fl ([Letters that reach into each other](panels.md#letters-that-reach-into-each-other-126)) |
| 1.27 | 0.2.194 | D519 | `world-panels` | `set_panel_place`: a panel that stands in the game's world, beside a person and facing the player's character ([A panel in the world](world.md)) |
| 1.27 | 0.2.194 | D520 | `list-panels` | `set_panel_list` and `GRACEUI_EVENT_LIST`: a title, tabs and rows that GraceUI draws on a mod's panel and takes the keys, the pad and the mouse for ([A list GraceUI draws](world.md#a-list-graceui-draws)) |
| 1.27 | 0.2.194 | D521 | `hotkey-release` | `GRACEUI_EVENT_HOTKEY_RELEASED`: a hotkey let go, for what shows while a key is held ([Input](input.md#letting-go-of-a-hotkey)) |
| 1.28 | 0.2.195 | D524 | `list-pictures` | `set_list_pictures`, and a list with `"layout": "grid"`: a merchant's goods as pictures, with their price and what is left of them ([Goods, as pictures](world.md#goods-as-pictures)) |
| 1.29 | 0.2.198 | D530 | `list-taps` | `tap_list` and `hold_back_player`: a line of the game's own list lit and chosen for the player, by a mod they allow it ([Input](input.md#the-games-own-list-answered-for-the-player)) |
| 1.30 | 0.2.201 | D539 | `world-object` | `object_size`: a standing panel of a fixed size in the world, smaller further off ([A panel in the world](world.md)) |
| 1.30 | 0.2.201 | D540 | `input-look` | `GRACEUI_INPUT_LOOK`: the camera turned with the right button held while a panel has the mouse ([Input](input.md#the-camera-with-the-right-button)) |
| 1.30 | 0.2.201 | D541 | `list-press` | A list's button, such as Buy, and a click that only looks ([A button](world.md#a-button)) |
| 1.30 | 0.2.201 | D542 | `tap-talk` | `GRACEUI_TAP_TALK`: the talk the game offers begun for the player ([Input](input.md#the-games-own-list-answered-for-the-player)) |
| 1.31 | 0.2.203 | D547 | `list-apart` | A line between the sorts of a grid's goods ([Goods in sorts](world.md#goods-in-sorts)) |
| 1.31 | 0.2.203 | D549 | `pointer-list` | `set_pointer_list`: a list clicked with the mouse while another panel of the mod's, such as a chat box, holds input ([The mouse, beside a chat box](world.md#the-mouse-beside-a-chat-box)) |
| 1.31 | 0.2.203 | D548 | `face-sizes` | `GRACEUI_FACE_SMALLER`: a face in smaller sizes too, for words of any size ([Words of any size](panels.md#words-of-any-size-131)) |
| 1.32 | 0.2.204 | D551 | `world-front` | `front`: the player's character, or whoever stands before a screen in the world, left free of it ([Somebody before it](world.md#somebody-before-it)) |
| 1.33 | 0.2.206 | D556 | `tap-goods` | Taps on a page of goods: one piece bought or sold by the player's own press of your button ([Input](input.md#buying-and-selling-for-the-player)) |

A cap names what a mod may rely on; GraceUI's version does not. A mod that finds a cap missing goes without the
feature, and says so in its own words if the player would notice.
