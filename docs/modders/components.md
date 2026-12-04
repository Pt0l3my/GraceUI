# Components

A `component` block draws one of the space's topics with one of GraceUI's components. The space publishes the topic's
body; GraceUI draws it, in game and in the browser, and draws nothing the space has not published. A block's topic is
watched while its page is open, so the space publishes it only while someone is looking.

## Props

A block's `props` shape how its body is read:

| Prop | Meaning |
|---|---|
| `field` | A member of a state topic's body to draw, so that one topic can feed several blocks (D185) |
| `empty` | The space's own words, 1 to 80 characters, once its topic has spoken and has nothing to show; "Nothing to show." without them (D186, D249) |
| `newest_first` | A log tail's newest row first (D187) |
| `text` | A statement's words: a statement takes no topic |

## Drawn in both views

| Component | Topic | Its body |
|---|---|---|
| `stat_tiles` | state | `{tiles: [{label, value, unit}]}`: a value in the display face, its unit small after it |
| `computed_sentence` | state | `{sentence}`: one sentence, wrapped |
| `key_value_list` | state | `{items: [{label, value}]}` |
| `check_list` | state | `{checks: [{label, state, detail}]}`, `state` one of `pass`, `warn`, `fail`, `wait` (Passed, Warning, Failed, Waiting) |
| `table` | state, or a page source | `{columns: [...], rows: [...]}`, below |
| `report_preview` | state | `{parts: [...], share}`, below (1.12, 1.19) |
| `live_feed` | stream | Rows `{seq, time, line}`, newest first, moving by themselves; a row that comes while the page is shown is tinted for a moment (D325) |
| `log_tail` | stream | Rows `{seq, time, line}`, oldest first unless `newest_first` |
| `statement` | none | `props.text`: words of the page's own, such as "This arrives in a later version." |

A stream's rows carry `seq`, rising; other members of a row may be filtered on by a filter bar (1.16). Words are always
text: a view never reads markup in them (D81).

### Tables

A table's body has its `columns` and its `rows`:

- Each column has an `id` (the row's member it shows) and a `label`.
  - `numeric` aligns it as a number.
  - `drawer` shows it only in the row's drawer, opened from the row (1.15).
  - `switch: {command, key, on, off}` makes each cell a switch. It shows the state the space published, and sends
    `command` with the row's `key` and `on` (D181).
- Each row is an object of its members.
- Put the columns most important first. On a narrow screen (a Steam Deck, a narrow browser window) a table's last
  plain columns move into each row's drawer while a column would be narrower than 96 px. The first column, a switch's
  and a row secret's stay (GraceUI 0.2.104, D327).

On the block:
- `row_actions`: up to three buttons on each row. Each sends its `command` with the row's `key` member.
  - A destructive one asks first.
  - One with `capture` takes a key or a pad chord from the player first (1.2, 1.4).
- `row_secret`: a write-only secret per row (1.2). Its `column` holds the status the space publishes: "set", empty
  (Missing), or "none" for a row that needs none. Its `command` sets it, sent with the row's `key` and the value,
  which no view keeps; an empty value clears it.
- `filter_bar`: filters, a sort and a search over the rows the view holds, never sent to the space (1.11).
- `page`: rows read a page at a time from a command of the space's, with Show more (1.14). See
  [The protocol](protocol.md#rows-a-page-at-a-time-114).
- `drawer_family`: a family of the space's own whose member `<family>/<row id>` the row's drawer draws under its
  columns (1.27, D330). See [A row drawer's member](#a-row-drawers-member-127).

#### A row drawer's member (1.27)

For what is too long for a cell: a model call's whole payload, a letter, a record. A table names a `drawer_family`, a
family of the space's (`family = true`; mark it `private` if it holds a player's or a model's words). Each row whose
`id` is a member key (a-z, 0-9, '.', '_', '-'; the whole member id at most 64 bytes) gets a drawer even with no
drawer columns. Opening it watches `<family>/<row id>`; closing it, or opening another row's, lets it go. One drawer
is open in a table, so a view watches at most one member a table. GraceUI never logs, searches, titles or keeps a
member; it holds it only while its drawer is open (PV3).

The member's body is `{"parts": [...]}`, or `{"gone": "<your words>"}` for a row older than the ones you keep (1 to
256 characters, shown muted). Each part has a `label` (1 to 64 characters), `folded` (optional; open by default) and
exactly one of:

| Content | What it is | Limits |
|---|---|---|
| `fields` | Short `{label, value}` lines, such as a call's sampling | 1 to 16; a label 1 to 64 characters, a value at most 1024 |
| `text` | One long text, wrapped, its line breaks kept | at most 64 KiB |
| `runs` | A text in spans: `{text}`, or `{text, mark, note}` with `mark` `muted` or `struck` and a `note` of 1 to 64 characters, your words ("Recall line", "Removed: stage direction") | 1 to 512, at most 64 KiB together |

The runs, joined in order, are the text, so it reads whole with its cuts seen. A marked run is led by its note in
brackets and drawn muted (still 4.5:1) or muted and struck through, so that no mark is told by colour or a line alone.
Runs carry no offsets, which would differ between the views' encodings.

Both views draw "Loading…" until the member comes, then each part as a header (its label and a triangle) that Enter,
the pad's A or a click opens or folds; a fold the reader changes lasts while that drawer stays open. An empty `parts`
says "Nothing to show." At most 32 parts are drawn. A part without a label is left out; a part that breaks one of the
rules above shows its label and "This part cannot be shown." `build.py`'s lint names the rule a fixture's member
breaks, and so do `check:space`, which lists each member in its dump, and grace-dev, as it publishes one.

Page data that names a `drawer_family` is minor 27 or later (GraceUI 0.2.109): the lint refuses it with a lower
`--minor`, so that an older GraceUI refuses the pages rather than drawing the drawers without their members (D264).

In game a text is read in steps of about ten lines, each a focus stop, so that keys and a pad can read a long answer
through and the page follows; the wheel and the right stick scroll as ever, and only the lines in view are drawn. Esc
on a part or a step closes the drawer and puts focus back on its row.

How tall a row is belongs to the player, not the page data:
- Rows are comfortable by default: 44 px in the browser and 48 in game.
- GraceUI › Menu's Table rows makes every space's rows compact, 36 px (GraceUI 0.2.80, D290). In game, pad mode keeps
  them comfortable.
- A row's controls keep their size, centred in the row.
- In game, a press within 32 px of a control drawn smaller still reaches it (0.2.78, D288).

So a page counts on no row height, and a golden of a page with a table is taken at the default, as `check:space` and
grace-dev take it.

### Report previews

A report preview shows what a report would hold before the player sends or saves it (1.12):

- Each part has an `id`, a `label` and its `fields`: `{label, value, code}`, `code` drawn in the mono face with its
  lines kept.
- A part may be `optional`. Its switch sends the block's `command` with `{id, on}`, and the space publishes whether it
  is `included`.
- The block's `share` offers Copy, Save or both (1.19).
  - The body's `share` is `{text, file}`, the text the space has scanned, or `{blocked}`, its words for what to change
    first.
  - Copy puts the text on the clipboard. Save sends the space's command in game, where the space writes the file, and
    downloads the text in the browser.
  - Neither is offered on a paired device.

## Other blocks that draw a topic

| Block | Its body |
|---|---|
| `editor` | A document of fields on a state topic, or a family's member on a master page: edited in the view, saved through the space's commands, a draft beside it (1.7, D217) |
| `document` | `{title, blocks}` on a family's member: headings, paragraphs, lists, notes, code and plain tables, with links between documents (1.12, D251) |
| `map` | `{rev, name}`, the map's revision topic: the map that `props.map` names, drawn in the browser as land in relief from the space's tiles, to move, turn, tilt and zoom by pointer, wheel or keys, flat where it has no heights (1.24, D300); in game from one texture GraceUI composes from the same tiles and lights by the heights, composed again for each new revision the player opens it at (0.2.84, D301 to D303), and drawn on the same relief in 3D, to drag, turn, tilt and zoom by mouse, keys or pad, with nothing uploaded at a change of view (0.2.85, D305); its layers drawn on the land in both views, with a legend, tooltips, a detail for an item chosen, a timeline and new things (1.25, D307 to D312), every mark in game with its icon and glow (0.2.89, D313), the glow at the level a setting of the space's names (1.26, D314) |

## Not drawn yet

`card_grid`, `segmented_switch`, `journal`, `transcript` and `action_button` are named in the protocol and drawn by
neither view yet. In game a block of them says "Shown in the browser view."; in the browser, "Not shown in this
version of the browser view." `master_detail` and `filter_bar` are a page's `master` and a table's `filter_bar`
fields, not blocks. `wizard_steps` is drawn by a flow from its tabs, and the lint refuses it as a block (1.23).
