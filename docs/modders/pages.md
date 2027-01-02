# The space and its pages

A mod's pages are data. It describes them once, as a **space**: its rail of categories and pages, the topics those
pages draw, the commands they send, and its settings. GraceUI draws the same data in game and in the browser, with its
own components, so a mod writes no HTML, no script and no stylesheet (D81). This part describes that data. Every
component is described in [Components](components.md).

GraceUI draws every word of a mod's pages in its own faces in both views (Cinzel, EB Garamond, Noto Sans and Noto
Sans Mono, §3.4): baked into its atlas in game, and loaded by the browser view from GraceUI's own server, subset to the
same characters (D341). Those characters are Latin, Latin-1, Latin Extended-A and General Punctuation, the four arrows,
the joined fi and fl and the replacement character; any other is drawn as the replacement character in game, and in the browser's own
fallback font in the browser view. Words outside those ranges wait for localisation, which grows them in both views.

GraceUI's own built-in spaces are written as TOML, `src/grace-pages/spaces/<id>/space.toml`, and compiled by
`tools/pages/build.py`. The same file format is checked for any space by the page lint:

<!-- snippet: shell -->

    python3 -I tools/pages/build.py --lint path/to/space.toml

The lint is the authority on what is allowed: the rules below are its rules, numbered as in its own header. A mod hands
GraceUI the compiled page data and settings description with `register_pages` ([The C ABI](abi.md)); the same tool
compiles them from the mod's own `space.toml` ([Compiling a mod's space](#compiling-a-mods-space)).

## The file's parts

| Table | What it holds |
|---|---|
| `[space]` | The space's id and name, its commands and their kinds, its quick switches and its scope |
| `[[topic]]` | Each topic its pages draw: a state (one body, replaced) or a stream (rows, appended) |
| `[[map]]` | The maps its pages draw, each with its levels, heights and revision topic (1.24), its layers (1.25) and its glow level (1.26) |
| `[[graph]]` | The graphs its pages draw, each with its kinds of node and of link, its time axis's words, its detail family (1.28) and its family of parts (1.29) |
| `[[category]]` | The rail's categories, in order, and the pages each lists |
| `[[setting]]` | Every setting, with its one home page ([The settings description](settings.md)) |
| `[[page]]` | Each page, with its tabs or sections, under `[[page.tabs]]`, `[[page.sections]]` and `[[page.actions]]` |

## `[space]`

| Field | Meaning |
|---|---|
| `id`, `name` | The space's id (1 to 64 of a-z, 0-9, `.`, `_`, `-` and `/`) and its name on the rail |
| `settings_schema` | The settings description's schema number |
| `commands` | Every command its pages send, `settings.set` and `settings.reset` included if it has settings |
| `slow_commands` | Commands answered within 90 s, not 10, such as a model's draft (1.6) |
| `sensitive_commands` | Commands refused from a paired device, from this PC alone (1.8) |
| `file_commands` | Commands that take one uploaded file, by the upload block alone; each sensitive too (1.9) |
| `download_commands` | Commands whose answer may give the browser a file to save, on an action alone; each sensitive too (1.39) |
| `quick` | The top bar's quick switches: a setting's shortcut by its key, or a session switch with its own command and state (1.13) |
| `scope` | The top bar's chooser on the space's scoped pages, such as a playthrough: its label and a state topic of its choices (1.14) |
| `finds` | What the search at the top finds of your own, such as people: a state topic of its rows, and the words the empty search says (1.43, below) |

**Your own things in the search (1.43, D508).** The search at the top finds every page and setting by itself. With
`finds = { topic = "my.names", hint = "Search pages, settings and people" }` it finds things of yours too. The topic is a
state topic no page draws, neither private nor `pc_only`:

```json
{"rows": [{"id": "ivo", "label": "Ivo Farrow", "note": "The folk", "also": ["the ferryman"], "page": "demo.folk", "row": "ivo"}]}
```

`label` is shown and searched. `also`, up to 16 other words for it, is searched and never drawn, though it reaches the
browser. `note` stands beside the label; without one the page's name does. A press opens `page`, with `row` chosen in its
list if it has one. A thing on two pages is two rows. At most 1000; capitals and accents don't matter, and each word typed is looked for by itself (0.2.201). You are asked
for the topic while the player has the search open, so publish it then, and again if it changes meanwhile. What is in it can
be found: leave out what the player should not know yet. The demo space has its lamps and its folk in it.

## `[[topic]]`

| Field | Meaning |
|---|---|
| `id` | The topic's id |
| `shape` | `state` (one body, replaced on each change) or `stream` (rows with rising sequence numbers) |
| `ring` | A stream's rows kept for a view that comes later; a stream names it, a state does not |
| `family` | A family of state topics, `<id>/<key>`, each watched and published on its own, never the family itself (1.5) |
| `of` | A family's: what names its members on a page, `row`, `scope` or `both` (1.36, below) |
| `pc_only` | Never watched from a paired device (1.20) |
| `private` | It holds a player's or a model's words: drawn in its own blocks alone, never a status, a choice, a switch's state, nor anything GraceUI searches, titles, logs or keeps (1.21) |

**What a family follows.** A block bound to a family draws one member of it:

| `of` | The member | On a page |
|---|---|---|
| `row` | `<family>/<key>`, the chosen row's | with a `master` |
| `scope` | `<family>/<scope>`, the scope's in view | that is `scoped` |
| `both` | `<family>/<scope>.<key>` | with both |

Without `of`, a list's `detail` family follows the row, any other family on a scoped page the scope, and any other on a
page with a list the row. Say it where a page has both and that is not what you mean: how someone was in one journey is
of `both`, their own profile of the `row`. A block of the `row` alone stays open for editing while a read-only scope is
in view, for it is not that scope's (D430). A scope's id used with `both` has no dot, and the whole name at most 64
bytes. A family that a table's row, a map or a graph names has no `of`.

Two topics are the framework's own. `settings` is the settings body GraceUI serves from the space's description and
values. `space.state`, if declared, holds the space's greyed pages: `{"greyed": {"<page>": "<words>"}, "inactive":
"<words>"}` (D188), each text 1 to 200 bytes. Where a setting is why a page is greyed, name it in `"settings":
{"<page>": "<setting key>"}`: after the page's words both views draw a link, "Open the setting", to its row on its own
page (D389). A GraceUI before 0.2.146 draws the words alone.

## `[[map]]`

A map the space's pages draw with a `map` block (1.24, D295 to D300): GraceUI asks the space for its tiles one at a
time, as a view shows them ([The C ABI](abi.md#map-tiles)), and keeps none on disk. GraceUI's demo space declares one,
`isle`, of three levels (16, 8 and 4 tiles a side, at scales 1, 0.5 and 0.25), 8 by 8 height tiles in 3 levels over
8,000 metres a side, and `isle.revision` as its revision topic. Its image ends in a round edge inside its tiles while its
heights go on, as a game's map may (0.2.150, D402). A map whose image is answered none everywhere is styled from its
heights; there, mark the samples outside the map as not shown.

| Field | Meaning |
|---|---|
| `id` | 1 to 32 of a-z, 0-9, `.`, `_` and `-`, unique in the space; at most 8 maps |
| `name` | Its name, 1 to 64 characters, if the revision topic's body has none |
| `levels` | Its image's zoom levels, finest first, one to six: each a grid of 256-pixel tiles, `[columns, rows]` of 1 to 64, and its `scale` against the finest, 1 for level 0 and each next one smaller. Every level shares the top-left corner: a level-ℓ tile covers level 0's pixels x · 256 / scale to (x + 1) · 256 / scale, and what lies past level 0's grid is margin |
| `heights` | Its ground's height tiles, if it has relief: their grid over level 0's whole grid, `[columns, rows]` of 1 to 64, and 1 to 6 `levels`; level k is ceil(tiles / 2^k) a side |
| `metres` | The ground level 0's whole grid covers, `[width, height]`, 1 to 1,000,000 each; needed with `heights` |
| `revision` | A state topic of the space's own, neither a family nor private, whose body is `{rev, name}`: the map shows nothing until it is published, and a new `rev` empties GraceUI's tiles of it |
| `layers` | What is drawn on the land (1.25, D307), at most 16, bottom to top: see below |
| `now_topic` | A state topic of the space's own whose body is `{now}`, the play time now in seconds: the timeline runs to it (D309) |
| `seen_command` | A command of the space's, sent `{map, shown_ms}` when the map stops being shown, `shown_ms` how long it was (D310) |
| `glow` | A choice among the space's settings whose choices are `full`, `soft` and `off`: the glow on its marks and lines, at half its alpha when soft and none at all when off, the walk's ring kept; full without one (1.26, D314) |

The block names the map and is bound to its revision topic: `{ kind = "component", component = "map", topic =
"isle.revision", props = { map = "isle" } }`.

### A map's layers

Each layer is one state topic of the space's own whose body is `{items}`, drawn on the land in both views, with a
legend entry under the map to show or hide it for the moment. A layer whose topic is unpublished has no legend entry,
and an empty one draws nothing; neither is counted (invariant 2). The demo space's isle has one of each kind.

| Field | Meaning |
|---|---|
| `id` | 1 to 32 of a-z, 0-9, `.`, `_` and `-`, unique in the map |
| `name` | The legend's words, 1 to 64 bytes |
| `kind` | `marks`, `lines`, `areas` or `labels` |
| `topic` | A state topic of the space's own, neither a family, private nor the map's revision, and one layer's alone |
| `icon` | A marks layer's line icon, one of GraceUI's own (as a category's) |
| `tone` | `mark`, `thread`, `area` or `label`: one of the map's tones; its kind's own without one |
| `shown` | A switch among the space's settings: whether the layer opens shown (without one, it does) |
| `detail_family` | A topic family of the space's: an item's `detail` names its member, shown by the page's blocks bound to that family once the item is chosen, as a master's chosen row (D215) |
| `family` | A lines layer's alone: a topic family whose members hold the older parts of its lines (D308) |

**Items.** At most 4096 a layer (counted across its parts) and 256 KiB a body. Every item has an `id`, 1 to 64 bytes,
unique in its layer, and may have a `tip` (one line, 1 to 160 bytes), a `detail` (a member's key, with a detail
family), `t` (play seconds when it happened, 0 or more) and `new` (true or false). Points are `[x, y]` in level 0's
pixels, x to the east and y to the south, inside level 0's grid.

| Kind | Its own fields |
|---|---|
| `marks` | `at`, one point; `label`, 1 to 64 bytes; `size`, `small`, `normal` or `large` |
| `lines` | `points`, 2 to 256, each `[x, y]` or `[x, y, t]`; `fade`, its older points drawn fainter |
| `areas` | `points`, 3 to 256, one simple polygon: no two edges cross or touch |
| `labels` | `at`, one point; `text`, one line of 1 to 64 bytes; `size` |

An item that breaks a rule of a field it has is left out by both views, never mended, and the lint refuses it in the
space's fixtures; a field neither view knows is ignored. A layer's own items come after its parts'; an id seen before
in the layer is left out.

**A trail in parts** (D308). A lines layer with a `family` may give its topic's body `parts`, at most 64 keys of its
family's members, each a body `{items}` of its own: they are drawn first, in the order named, then the topic's own
items, as one layer. As a trail grows, publish its newest stretch in the topic and move a finished stretch into a new
member, so that only small bodies change.

**The timeline** (D309). Where a shown layer's items or a line's points carry `t`, the map shows a timeline from the
earliest time to `now_topic`'s now. Back from now it draws only what had happened by then: an item later than the time
is not drawn, a line only to its last point by then (a point without `t` takes the one's before it, else its item's),
and a line of fewer than two points not at all. What is drawn is still only what the space published.

**New things** (D310). An item with `new: true` is marked once as the map shows it. Clear `new` when the seen command
says the map was shown long enough for your own rule; GraceUI keeps no record of what is new.

**Pointer and keys.** Pointing at an item shows its tooltip and a click chooses it, in both views. On a map that is
moving by keys, F (Ctrl+F stays search), or the right stick's press in game, goes to the item nearest the middle; the
arrows step to the next the way they point, Enter shows its detail and Escape goes back to moving the map (in game
Backspace, or a pad's B: Escape closes the menu there, D557). In game, every mark is drawn with its layer's line icon
and its glow, from sprites baked into the atlas at warm-up (0.2.89, D313), and a line as one stroke with its glow,
thinned on screen and drawn coarser rather than torn when a map holds more than the menu can draw (0.2.92, D316).

## `[[graph]]`

A graph the space's pages draw with a `graph` block (1.28, D361): things and the links between them, laid out in 3D
with play time along one axis, in the browser view. GraceUI places every node itself, from the node's time, kind and
group alone, the same way each time; the space never sends a position. GraceUI's demo space declares one, `year`, an
invented year of the lantern keepers, on its page The year.

| Field | Meaning |
|---|---|
| `id` | 1 to 32 of a-z, 0-9, `.`, `_` and `-`, unique in the space; at most 4 graphs |
| `name` | The graph's name, for its legend and its canvas's label |
| `kinds` | The kinds of node, 1 to 16, in order, the first nearest the time axis: each `{id, name, icon, shown}`, `icon` one of GraceUI's line icons (D277; since 1.29 also `person`, `pin`, `swords`, `candle`, `flame` and `broken`, D363) and `shown = false` to keep that kind out of the drawing until the player adds it in the legend |
| `links` | The kinds of link, 1 to 8: each `{id, name, style}`, `style` `line` (the default) or `thread`, drawn heavier and in gold, for the order things came in |
| `time` | The time axis's words, 1 to 32 characters ("Play time" if none) |
| `detail_family` | A family of the space's own: a node's `detail` opens that family's member `<family>/<detail>` in the page's sections below the graph, as a map item's detail does (D312); private from 1.30, for a step's words (D274, D368) |
| `family` | 1.29 (D364): a state family of the space's own, not its `detail_family`, whose members are the body's parts (below) |

The block names the graph and is bound to a state topic of the space's own: `{ kind = "component", component =
"graph", topic = "lantern.year", props = { graph = "year" } }`. On a scoped page (1.29, D365) the topic may be a family
of the space's own: the block draws the scope's member, `<family>/<scope>`, a graph for each scope, as GraceUI's demo
draws a year for each season (`lantern.year/winter`, `lantern.year/autumn`); another scope's graph begins afresh, its
camera, focus, legend and range as it opens, and a thing chosen in it is let go. Its body is `{nodes, links}`:

- a **node**: `id` (1 to 64 of a-z, 0-9, `.`, `_`, `/` and `-`, once, and the same from one publish to the next, so
  that the focus and the view keep their place), `kind` (one declared), `label` (one line, at most 64 characters),
  `t` (whole seconds of play, 0 or more), and optionally `group` (nodes of one group sit together round the axis, as
  a region would), `detail` (a member of the detail family), `tip` (one line, at most 160 characters) and, from
  1.31, `image` (a picture key of your mod's, below);
- a **link**: `{from, to, kind}`, between two nodes of the body, of a declared link kind.

At most 4096 nodes and 16384 links, and each body at most 256 KiB as JSON: a topic reaches a view as one frame, and
no frame to a page passes 256 KiB (§6.8 of the design; 1.28's guide said 384 KiB, which no frame could carry, D364).
A node of a kind not declared, and a link to a node the body does not hold, are left out, never guessed at, and the
lint names both in your fixtures. Send only what the player has reached: the legend counts what you send, and nothing
else (invariant 2).

**A long graph in parts** (1.29, D364), as a map's trail is sent (D308). Declare `family` on the graph, and let the
topic's body name `parts`, at most 64 keys of 1 to 32 of a-z, 0-9, `.`, `_` and `-`: `{parts = ["s1", "s2"], nodes,
links}`. Each part is the member `<family>/<key>`, whose body is `{nodes, links}`, published when a view watches it, as
any family's member is. A view reads the parts in the order named and then the topic's own; a node id it has seen before
is left out, a link may join nodes of two bodies, and the limits count across them all. Keep the older parts closed and
the newest stretch in the topic's own body: a change then sends only the topic. When the topic's own grows large,
publish a new part with its things first, then the topic naming it with its own body emptied. A view draws the graph
once every part it names has come, laid out whole, and while a part newly named is on its way it keeps the graph it last
drew whole, so the player never sees it jump. A tab watches every part at once; the server sends them as the tab reads
them, however many there are (D366). A part republished under its key is read again, and the thing the player chose
stays chosen by its id. In game a journey of a few thousand things is drawn to its end, far things as dots and each
thread one line (D367); keep a part to a few hundred things. GraceUI's demo sends its year's spring as
`lantern.year_part/spring`.

**Chains** (1.30, D368, proposal 0021), for a journey read as an order rather than a web. The body may hold `chains`, at
most 256 across its bodies, each `{id, title, kind, detail}` (`kind` one of the graph's kinds, for its tone; `detail` a
member of the detail family); a node names its chain with `chain`. A chain's steps are its nodes in order of `t`, then
`id`, on one strand along play time, the strands apart across the axis; the strand is implied, so send no link for it,
only the few links between chains that tell something. Below the view each chain has a row: its title, then its steps
numbered, wrapped to the width. A row is one stop: ← and → light its steps, Enter frames the chain (the others fall
back) and then opens the step lit; a click on a step opens it. A step's details are its `detail`, fetched when it is
opened: with a private detail family (from 1.30) they may hold an NPC's and the player's words, which stay in their
blocks. Build with `--minor 30`; the lint names chains below it. GraceUI's demo gives each keeper of its year a chain.

**Pictures** (1.31, D370, D371, proposal 0021). A node may name `image`, the key of a picture your mod captured
([Pictures](pictures.md)): 1 to 64 of a-z, 0-9, `.`, `_` and `-`. In the browser on this PC the node wears it as its
face, cut to a disc inside its rim, and its step shows it in its row; GraceUI fetches it from its own store on the
page's origin. In the game's menu, when the page opens, GraceUI composes the newest 210 pictures the graph names into
one texture, uploaded once, and again only at a later opening after one of them changed: a picture taken while the
page shows appears at its next opening. A node whose picture is not kept, is past the 210, or belongs to a mod whose
pictures the player turned off keeps its body; a device paired at home and a showcase build show bodies alone. Build
with `--minor 31`; the lint names `image` below it.

**Pointer and keys.** It opens on the nearest view that holds every thing shown, their middle in the frame's. A drag
turns it; a drag with the mouse wheel held moves it any way, as the right button or Shift does; the wheel zooms. In game
the menu's hint line says so while the pointer is over it. A map's land moves with the wheel held too.
On the focused graph, ← and → walk its shown things in time, ↑ and ↓ the links of the one chosen, Enter opens it (its
`detail` below the graph, or else a card beside it with its kind, time, tip and links), Escape lets it go, + and −
zoom, Q and E turn, Page Up and Page Down tilt, and Home shows it whole. The legend shows or hides a kind for the moment
and a range narrows the play time; neither is sent to the space. The player's setting GraceUI › Menu › Graphs chooses
the full look or a plain one, flat discs and lines, for a weaker PC.

**In game** (0.2.132, D362) the same graph from the same data: Enter (A) explores it, ← → and ↑ ↓ (the d-pad) walk it,
Enter opens, Backspace (B) steps back, Q E (LB RB) turn, Shift+↑ ↓ and the right stick tilt, Page Up and Page Down (the
triggers) zoom, R (X) shows it whole; the legend's kinds and the range's two ends are stops of their own. A graph far
larger than the menu can draw is drawn coarser, its farthest nodes as discs, then left out, the focus and its links
first.

## `[[category]]`

| Field | Meaning |
|---|---|
| `id`, `name` | The category's id and its name on the rail |
| `pages` | Its pages, in order; every page of the rail is in exactly the category it names (rule 2). A category whose only page has the category's own name is one row, the page's (0.2.145, D387) |
| `foot` | At the rail's foot, under a rule, after every other category (1.10) |
| `icon` | Its line icon, one of GraceUI's own: home, spark, voice, people, map, history, sliders, pulse, tools, gear, grace, lamp, book, chat, cube, shield (1.22); person, pin, swords, candle, flame, broken (1.29, D363). Give one to every category or to none. Under 1100 px of menu width the rail shows only these marks, in both views, and a category without an icon shows its name's first letter |

## `[[page]]`

| Field | Meaning |
|---|---|
| `id`, `category` | The page's id, and the category it belongs to |
| `name`, `description` | Its title (at most 64 characters) and its line under the title (at most 160) |
| `help` | `purpose` (at most 512) and `steps`, three to five of at most 256 each (rule 3) |
| `related` | Up to eight pages for its Related card: the space's own, or a built-in space's as `<space>/<page>`, never itself |
| `increment` or `tag` | One of the two: the increment it ships in (`"0.2"`: absent before it), or `wip` or `later` |
| `actions` | Up to four header actions (below) |
| `tabs` or `sections` | One of the two: up to eight tabs, each with an id, a name and its sections; or up to 32 sections. A lone tab is not drawn as one (0.2.157, D423). A tab may come and go with what there is for it (`shown_with`, below) |
| `master` | A master list at the left, its rows a state topic's or read a page at a time; the tabs and sections its chosen row's detail (1.5). A long list scrolls in a frame of its own, beside the detail (0.2.143, D382). `group` names a member of its rows, whose words head the rows that share them: give the rows in the order of the groups, and a sort goes on inside each; rows without such words come first, under none (1.34, D409; not for a list read a page at a time). `unscoped` is a scoped page's list while no scope is in view (1.36, below) |
| `live` | Its topics move by themselves, and the player's Live updates may hold them (1.13) |
| `scoped` | It follows the space's scope (1.14) |
| `browser_only` | In the browser alone (1.17); no setting is homed on it |
| `shown_with` | Present only while this switch of the space's is on (1.17) |
| `gate` | Words asked once a session before it opens, with a confirm label; a browser-only page's (1.17) |
| `ribbon` | A band at its top while it is open, at most 32 characters (1.17) |
| `pc_only` | Never in a paired device's view (1.20); a map only such pages draw is kept to this PC whole, its tiles and its layers' topics and seen command with it |
| `flow` | A setup flow outside the rail, its tabs its steps (1.23, below) |

**A tab that comes and goes** (1.36, D432). A tab with `shown_with = { topic = "lantern.met", field = "talk" }` is
there only while that topic, or that member of its body, has something: not while it is unpublished, null, `false`, 0,
or an empty text, list or object. To take a tab away, publish the topic with an empty body, `{}`. The topic is read as
a block of the page reads it, so with a family of the row's it differs from row to row. The page opens on its first tab
that is there, and a tab the player chose, or went into, is shown again for the next row that has it. Leave `field` out
for the whole body. No setting is homed on such a tab, and a flow's steps have none. A section may come and go in the
same way (below).

**A list with a scope** (1.36, D431). A scoped page's `master` may read a family, one list for each scope. With `unscoped`
it has a list before there is a scope as well: a plain state topic of the same form, with the same keys, drawn while the
scope's topic lists no choice or has not come. The chosen row stays chosen from one list to the other.

GraceUI's demo space does all three on its Folk page: a list for each season, how someone was in it (`both`), and notes
on them that are the same in every season (`row`).

### Sections

| Field | Meaning |
|---|---|
| `id`, `title` | The section's id and its card's label (at most 64) |
| `description` | A line under the label (at most 256) |
| `collapsed` | It starts folded |
| `blocks`, `advanced` | Its blocks (up to 32), and those behind its Advanced disclosure (up to 16) |
| `chip` | A short static label beside the title, at most 24 characters (1.3) |
| `status` | A live status, `{word, tone}`, from a state topic of the space's or a member of its body (1.3) |
| `actions` | Up to two actions of its own, as a header's (1.3) |
| `column` | 1 or 2: beside its neighbours of the other column (1.35, D426; below) |
| `shown_with` | It is there only while a topic has something for it (1.37, D443; below) |

**Sections side by side** (1.35, D426). Sections with a `column` that follow each other stand in two columns, those of 1 at
the left and those of 2 at the right, each in their order. Give those of 1 first: that is the order the keys take, and
the order of a narrow window, where they stand one under the other. The two are apart where each has 416 px. A side with
nothing to draw gives the other the whole width. Use them for short sections read together; a wide table wants the
page's width. A flow's steps have none.

**A section that comes and goes** (1.37, D443). `shown_with = { topic, field }` on a section is read as a tab's is (above):
the section is there while that has something, and otherwise neither it nor a word of it. Use it for what belongs to a
state the player is in: the key a chosen server asks for, an order on its way. It may stand in a flow's step.
- No `settings` block goes in it, for a setting can always be reached; `shortcuts`, components, forms and editors may.
- Publish the topic as the page is watched, with an empty body where there is nothing: until it is known, the page ends
  above the section, for a quarter of a second at most, so that nothing comes in over what the player reads.

### Blocks

| `kind` | What it holds |
|---|---|
| `settings` | `keys`: the rows of settings homed on this page; each setting appears on exactly one settings block, on its home page (rule 4) |
| `shortcuts` | `keys`: rows of settings homed elsewhere, editable in place, each with a "Lives in" link to its home |
| `component` | A `component` bound to a `topic`, with its `props`; a table's `row_actions`, `row_secret`, `row_detail`, `filter_bar` and `page` source ([Components](components.md)) |
| `form` | A small form: a `command`, one to four `fields` (each an id, a label and its most bytes; `prose` for several lines; `example`, 1 to 60 characters, faint while nothing is typed and never sent, 1.37) and a `submit` label; `key` (1.40, below) |
| `editor` | A document on a state topic, edited field by field, with its own save, check, reset, restore and draft commands (1.7) |
| `upload` | A file command's drop zone in the browser: its `command`, a `submit` label and an `accept` hint (1.9); `several` and `key` (1.40, below), `file_name` (1.41, below) |
| `document` | A family's member drawn as a document, on a page with a master list (1.12) |

**About the chosen row (1.40, D499).** On a page with a master list, a form's or an upload block's `key` names an
argument, and the chosen row's id goes in it: with `key = "id"` the command comes with `{"id": "<row>", …}`, the form's
fields beside it. It is no field's own id. What is typed, a refusal and the files' answers are that row's: they stay with
it when another row is chosen, and are there again when it is.

**Several files (1.40, D499).** With `several = true` an upload block takes up to 50 files at once, dropped or chosen. They
go one after another, each its own command, once the last is answered; one that is refused doesn't stop the rest. The zone
says which were taken, and of each refused one why.

**A file's own name (1.41, D504).** A file comes without its name, which may be the player's own business. Where your page
lists the files by name, `file_name` names an argument that carries it: `file_name = "name"` sends
`{"name": "harbour roster.toml"}`, never the folder, at most 120 bytes. Say on the page that the name is kept, and never
make a path of it.

### Actions

A header action or a section action:

| Field | Meaning |
|---|---|
| `id`, `label` | Its id and its button's words |
| `command` | The space's command it sends |
| `tone` | `primary`, `secondary` or `destructive`; a destructive one has a confirmation and sends `"confirm": true`, and GraceUI refuses its command without it (`confirm_required`) before the space hears of it, from every view |
| `confirm` | Words asked before it is sent, in the browser's dialog and, in game, under the header, the section's head or the row until the second press (0.2.153). On a header switch, asked before it is turned on and never before it is turned off (1.34) |
| `confirm_after_ms` | Its second press counts only this long after the first, 1 to 3000 ms (1.21) |
| `state` | A header switch: a boolean member of a state topic of the space's, its command sent with `{on}` (1.15) |
| `opens` | Another page of the space's, opened once its command is answered ok, if the player is still on the page that sent it (1.23) |
| `choices_from`, `chosen` | A window to choose from first (1.41, below) |
| `key` | On a page with a master list: the argument that names the chosen row, `{"id": "<row>"}` for `key = "id"` (1.41, D503). While none is chosen the button waits and says so. Never on a switch |
| `place` | Two numbers moved on the screen (1.42, below) |

**Answer every command.** A button shows the player that its command is under way, and then your answer: a check mark for
`ok`, a red edge and your words for a refusal (0.2.185, D501). One that is never answered looks at work for 100 seconds.

**A window to choose from (1.41, D502).** A header's, a section's or a row's action with `choices_from` asks for one of a
topic's choices before it sends its command. The topic is a state topic of the space's own, neither a family nor private:

```json
{"choices": [{"value": "g1", "label": "Green", "note": "for the harbour mouth"}], "empty": "No glass on the shelf."}
```

At most 256 choices; a `value` of at most 200 bytes, and a `note` of 1 to 120 characters if there is something to say of it.
The window lists them over the page, with a search over more than ten; the player chooses one and presses OK, and the
command goes with it as `value`. `chosen` says which is in use now: for a page's action a member of a state topic,
`chosen = { topic = "lantern.lamp", member = "glass" }`, a family's being the chosen row's; for a row's action the id of one
of its columns. That one is marked, and OK on it sends nothing. Such an action has no `confirm`, `capture`, `state` or
`opens` and is not destructive: its OK is the second press. The window stays open until you have answered, in both views
(0.2.199, D531): a refusal's words stand over its buttons with the choice still there, and after `confirm_required` your
question does, with Yes for OK. The demo space's Lamps page has one, Change the glass.

**A row's words changed in a window (1.44, D511).** For a list of things with a text of their own (memories, notes, names),
where each is changed by itself. A table's row action with `words` opens a window over the page with one field, filled
from a member of the row:

```toml
row_actions = [{ id = "change", label = "Edit", command = "recall.edit", key = "id", tone = "secondary", words = { member = "text", label = "What they remember", max = 400, prose = true } }]
```

`member` holds the row's text as it is now, whole; no column needs to draw it. `max` is 1 to 1000 bytes of UTF-8, so an
accented letter counts two; `prose` wraps it over several lines, still one paragraph, a line break being a space. OK or
Enter sends the command with the row's key and the new text as `value`; a text left as it was, or an empty one, sends
nothing, and Escape closes the window. Your refusal's words stand in the window, which stays open with what was typed.
Such an action has no `confirm`, `capture` or `choices_from` and is not destructive. The demo space's Folk page has one on
its What they remember tab, beside a Delete and a `row_detail` that opens each row whole.

**Two numbers moved on the screen (1.42, D506).** For something of yours whose place the player sets: a panel, a clock. A
header's or a section's action with `place` names two of your number settings, and its command is `settings.set`:

```toml
actions = [{ id = "move_dial", label = "Move it on the screen", command = "settings.set", tone = "secondary", place = { x = "dial.x", y = "dial.y", shown_with = "dial.shown" } }]
```

In game the menu gets out of the way and a small card stands in the middle of the screen, with X, Y and four arrows; in the
browser the card lies over the page. A tap of an arrow moves by the setting's `step`, and held it goes faster and faster,
at its fastest after 3 seconds. Enter keeps the place, Escape puts it back. X grows to the right and Y down, so give them a
`min` and a `max` to suit, and `0` as the usual place. Both settings are homed on the action's own page and take effect
`now`. `shown_with`, if there is one, is the switch that shows the thing: while it is off the button waits and says so.

You get `settings.set` for each number as it changes, the newest value alone. While the player still moves it, its args
have `"moving": true`: show the value, and don't write it to your file yet. The last one of each number comes without
`moving`, however the player ends it. The demo space's page The watch has one, Move it on the screen.

## Flows

A page with `flow` is a setup flow outside the rail, such as EldenNet's First light (1.23, D278). No category lists
it; its `category` is the rail's row left open while it shows. Its tabs are its steps, two to twelve, in order. It has
no sections of its own, no master list and no setting homed on it, and is neither live nor scoped.

| `flow` field | Meaning |
|---|---|
| `topic` | A state topic of the space's own (neither a family nor private): the flow's state |
| `command` | The command its buttons send, with `{step, go}` |
| `optional` | Steps the player may skip, never the last |
| `done` | The last step's button; "Done" without it |
| `then` | The page Done opens once answered; the space's first page without it |

The space owns where the flow is. Its state holds:
- `step`: the step shown; the first while none is published;
- `done`: the steps checked;
- `blocked`: its words for what Next waits for, at most 160 characters;
- `start`: asking to be shown.

Back, Skip, Next and Done send the command with `step`, the step the view showed, and `go`: back, skip, next or done.
The space checks `step` against its own, answers, and publishes the step it moved to; the view follows what it
publishes.

A step is read once, from its top down (0.2.157, D422): its sections do not fold unless they say `collapsed`, a section's
own actions stand after its blocks, a shortcut row has no "Lives in" link, and the Related card shows on the last step
alone. So put what is tested before the button that tests it.

When the state says `start`, the menu's next opening and the dashboard's first load land on the flow, once a session
each. GraceUI never opens the menu for it: invite the player with a notice of your own.

## Compiling a mod's space

The page tool compiles a mod's `space.toml` as it does GraceUI's own spaces, after the lint passes (D283):

<!-- snippet: shell -->

    python3 -I tools/pages/build.py --build path/to/space.toml --out path/to/space [--minor N] [--header FILE] [--check]

| Option | What it does |
|---|---|
| `--build FILE` | The mod's `space.toml`, linted with the `topics.json` beside it as its fixtures, if there is one. A space with the id of one of GraceUI's own is refused |
| `--out DIR` | Writes `pages.json` (the page data) and `settings.json` (the settings description): a space folder, as grace-dev and the space check read it; add a `topics.json` of fixtures to it for them |
| `--minor N` | The protocol minor the page data names: that of the GraceUI the mod names as its floor (§6.4), 0 to this GraceUI's; by default this GraceUI's own. GraceUI refuses page data above its own minor (D264) |
| `--header FILE` | Also writes a C header (C89 or C++, any compiler) with both documents as arrays of ASCII JSON, `<ID>_PAGES` and `<ID>_SETTINGS`, with `<ID>_PAGES_LENGTH` and `<ID>_SETTINGS_LENGTH`: `<ID>` is the space's id in capitals, every other character an underscore, after `SPACE_` if it starts with a digit. That is what the mod hands `register_pages` |
| `--check` | Writes nothing, and fails if an output is not what the source builds: for a mod's CI, where the outputs are committed |

The lint checks a space against the GraceUI the tool comes with, and against the floor its `--minor` names: since
GraceUI 0.2.110 it refuses a field, a block's kind or a component that arrived after that minor, naming each with the
minor it needs (D331). An older GraceUI ignores a field it does not know, so without this a page would lose it there
without a word: a category's icon on a floor of 1.21, say, or a filter bar on a stream on 1.15. A space of more than 64
topics, 128 at the most, needs `--minor 32` (GraceUI 0.2.141, D379), and one of more than 16 sensitive commands
`--minor 39` (GraceUI 0.2.171, D467), of more than 24, 32 at the most, or with a file command that is slow, `--minor 40`
(GraceUI 0.2.184, D500).

`examples/hello-space` runs it at its build: its `CMakeLists.txt` writes the space folder and the header into the build
tree from `space/space.toml`, with `--minor 22` for its floor, GraceUI 0.2.70.

## The lint's rules, in short

The lint's header (`tools/pages/build.py`) holds them in full, numbered 1 to 11:
1. Ids are unique.
2. The rail lists every page in its category, the foot last.
3. A page has tabs or sections, an increment or a tag, three to five help steps, and Related links that exist.
4. Every setting has exactly one home.
5. A setting's description is valid (its default, bounds and availability); a number's default and most are on its
   steps, counted from its least, as GraceUI takes them (D379).
6. A component's topic exists and has the shape it draws.
7. An action's command is the space's, and a destructive one asks first.
8. Fixtures, where they exist, have every topic, of its shape.
9. Flows keep the rules above.
10. Maps are well formed, each with a revision topic of its own, and a map block names one, bound to its revision;
    a map's layers, now topic and seen command are the space's own, its glow a full, soft and off choice of its
    settings, and every item in the fixtures keeps its rules.
11. Graphs are well formed, a graph block names one and draws a state topic of the space's own, its detail family is
    the space's, and every node and link in the fixtures is whole, within the limits.

A page that needs something no component offers asks GraceUI for it: only GraceUI adds a component, in both views at
once, with the protocol minor that brings it.
