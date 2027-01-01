# Components

A `component` block draws one of the space's topics with one of GraceUI's components. The space publishes the topic's
body; GraceUI draws it, in game and in the browser, and draws nothing the space has not published. A block's topic is
watched while its page is open, so the space publishes it only while someone is looking.

## Props

A block's `props` shape how its body is read:

| Prop | Meaning |
|---|---|
| `field` | A member of a state topic's body to draw, so that one topic can feed several blocks (D185) |
| `empty` | The space's own words, 1 to 80 characters, once its topic has spoken and has nothing to show; "Nothing to show." without them (D186, D249), and for a topic that has not spoken, after a quarter of a second (D437). A section that is one `computed_sentence` without them is not drawn while there is no sentence, title and all (0.2.157, D419) |
| `newest_first` | A log tail's newest row first (D187) |
| `text` | A statement's words: a statement takes no topic |

## Drawn in both views

| Component | Topic | Its body |
|---|---|---|
| `stat_tiles` | state | `{tiles: [{label, value, unit}]}`: a value in the display face, its unit small after it |
| `computed_sentence` | state | `{sentence}`: one sentence, wrapped |
| `key_value_list` | state | `{items: [{label, value}]}`; four or more that are all short (a label of at most 24 characters, a value of at most 32) stand in two columns where there is room, read across (0.2.157, D419) |
| `check_list` | state | `{checks: [{label, state, detail}]}`, `state` one of `pass`, `warn`, `fail`, `wait` (Passed, Warning, Failed, Waiting) |
| `transcript` | state | `{lines: [{who, to, text, when, own}]}`, a conversation (1.35, D427), below |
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
  - `tag` names another member of the row, drawn as a chip after the cell's words, in both views: a standing, a
    status or a mark the space words itself, such as "Head keeper". Its words are cut to 24 characters, the 24th an
    ellipsis. A row without that member, or with it empty, shows no chip and no room for one. In the row's drawer the
    chip follows the value's last line. In game, a cell too narrow for its words and the chip keeps its words and
    leaves the chip out. A switch's and a row secret's column take none (1.27, D360).
  - `tone`, `dot` and `tag_tone` each name another member of the row, whose word is one of the menu's tones: the
    colour of the cell's words, of a dot before them, and of the cell's `tag`. The tones are `moss` (well), `ember`
    (slow, or with care), `rot` (failed), `glint` (under way), `gold`, and `kind1` to `kind6` for kinds with no better
    or worse, such as jobs. Any other word is no colour; a row with no dot keeps its room, so the words line up. You
    choose the tone, for only you know what is slow; say it in the words too, for not everybody sees a colour (1.33,
    D400).
- Each row is an object of its members.
- A column that no row has a word or a tag in is not drawn, but the one that names the row, a switch's and a row
  secret's; a table read a page at a time keeps all of them (0.2.157, D419).
- Put the columns most important first. On a narrow screen (a Steam Deck, a narrow browser window) a table's last
  plain columns move into each row's drawer while a column would be narrower than 96 px. The first column, a switch's
  and a row secret's stay (GraceUI 0.2.104, D327).
- On a phone, where the first column is the only one left, the browser view writes the others' values under it on one
  muted line of up to two rows, in your columns' order: "Left a great fight · Play time 41:12 · Certain". A number,
  a time or anything else with no letter in it stands after its column's label. The row's switch, its secret's field
  and its buttons go under that. So word each value to be read on its own, and put what tells rows apart second
  (0.2.148, D397).

On the block:
- `row_actions`: up to three buttons on each row. Each sends its `command` with the row's `key` member. One with
  `choices_from` asks first, in a window over the page, which of a topic's choices to send as `value` (1.41;
  [Actions](pages.md#actions)).
  - A destructive one asks first.
  - One with `capture` takes a key or a pad chord from the player first (1.2, 1.4), in a window that waits for your answer.
  - One with `words` has the player change one of the row's texts first, in a window with one field (1.44;
    [Actions](pages.md#actions)).
- `row_secret`: a write-only secret per row (1.2). Its `column` holds the status the space publishes: "set", empty
  (Missing), or "none" for a row that needs none. Its `command` sets it, sent with the row's `key` and the value,
  which no view keeps; an empty value clears it.
- `row_detail`: what a row opens under it (1.33, D400): `{family = "signal", key = "id"}` names a family of your
  topics and the row's member that holds the family's key. Pressing a row, anywhere on its line, opens that member's
  document (`{title, blocks}`, below) across the card; its title is not drawn, for the row says it. The member is
  watched only while its row is open, one row at a time, so publish it when it is watched and not before; closed and
  opened again, it is asked for anew. While it is read its row's line stays under the labels and closes it. Such a
  table's rows are a line each, 36 px: put what tells them apart first, and keep every value short. It has the most
  room on a page with no master list, and works beside one too: the rows are then what belongs to the row chosen in the
  list (0.2.190, D511). Its family's key comes from the table's row alone, so it is one no other table's row has. Columns with no room go into the opened row, on one line above the document. For a long list with a
  long body behind each row (calls, letters, reports) this reads better than a master list, whose rows have room for a
  name and little more.
- `filter_bar`: filters, a sort and a search over the rows the view holds, never sent to the space (1.11).
  - A filter's or the search's column may be a member that no column draws, and may hold a list of strings: the filter
    offers each value once and keeps the rows that hold the chosen one, and the search looks at each (1.34, D409). So
    a record with three themes is found under all three.
  - The search and a sort by words pay no heed to capitals or accents, so "eli" finds Éli (0.2.186, D505).
  - Each word typed is looked for by itself, in any of the search's columns and in any order, so "wall tamsin" finds
    Tamsin Reed of the Harbour wall (0.2.201, D537; before, all that was typed had to stand as one piece in one value).
    A column that is only searched, and never drawn, may then hold each word of its texts once.
- `page`: rows read a page at a time from a command of the space's, with Show more (1.14). See
  [The protocol](protocol.md#rows-a-page-at-a-time-114).

How tall a row is belongs to the player, not the page data:
- Rows are compact by default, 36 px (0.2.157, D419).
- GraceUI › Menu's Table rows makes every space's rows comfortable: 44 px in the browser and 48 in game (GraceUI 0.2.80,
  D290). In game, pad mode always has them so.
- A row's controls keep their size, centred in the row.
- In game, a press within 32 px of a control drawn smaller still reaches it (0.2.78, D288).

So a page counts on no row height, and a golden of a page with a table is taken at the default, as `check:space` and
grace-dev take it.

### Report previews

A report preview shows what a report would hold before the player sends or saves it (1.12):

- Each part has an `id`, a `label` and its `fields`: `{label, value, code}`, `code` drawn in the mono face with its
  lines kept, each wrapped to the column as a document's code is (GraceUI 0.2.111, D332).
- A part may be `optional`. Its switch sends the block's `command` with `{id, on}`, and the space publishes whether it
  is `included`.
- The block's `share` offers Copy, Save or both (1.19).
  - However long the report, both stay at the page's foot while it is read, in both views, and come to rest at its
    end (0.2.156, D417).
  - The body's `share` is `{text, file}`, the text the space has scanned, or `{blocked}`, its words for what to change
    first.
  - Copy puts the text on the clipboard. Save sends the space's command in game, where the space writes the file, and
    downloads the text in the browser.
  - Neither is offered on a paired device.

## Other blocks that draw a topic

| Block | Its body |
|---|---|
| `editor` | A document of fields on a state topic, or a family's member on a master page: edited in the view, saved through the space's commands, a draft beside it (1.7, D217). A choice, a pick, a number and a switch stand on their field's own line, the shipped value as the words of a choice not set, and the state and buttons stay at the page's top while the fields are read (0.2.157, D424) `"saved": false` in the document, while there is no file of the player's, leaves Restore out, and Reset until something is typed (D436) |
| `document` | `{title, blocks}` on a family's member: headings, paragraphs, lists, notes, code and plain tables, with links between documents (1.12, D251), a span's `doc` naming a row of the page's own list, or with `page` a row of another page's: that page opens on it (1.34, D409); a link to a row the list has not, or to a page the view has not, is its words; a code block's lines wrap to the block in both views, what follows a break drawn two characters in, nothing cut or scrolled sideways (GraceUI 0.2.111, D332); from 1.31 a quotation, `{"quote": words, "by": who}`, plain words of at most 2,000 characters set in from the text in the serif's italic, and who said them, one line of at most 64, below (D372); from 1.33 `{"column": true}`, once, between two blocks: what follows it stands beside what came before where each half has 320 px, and after it elsewhere (D400); drawn too under a table's opened row (`row_detail`, above) |
| `map` | `{rev, name}`, the map's revision topic: the map that `props.map` names, drawn in the browser as land in relief from the space's tiles, to move, turn, tilt and zoom by pointer, wheel or keys, flat where it has no heights (1.24, D300); in game from one texture GraceUI composes from the same tiles and lights by the heights, composed again for each new revision the player opens it at (0.2.84, D301 to D303), and drawn on the same relief in 3D, to drag, turn, tilt and zoom by mouse, keys or pad, with nothing uploaded at a change of view (0.2.85, D305); its layers drawn on the land in both views, with a legend, tooltips, a detail for an item chosen, a timeline and new things (1.25, D307 to D312), every mark in game with its icon and glow (0.2.89, D313), the glow at the level a setting of the space's names (1.26, D314) |
| `graph` | `{nodes, links}` on a state topic of the space's own: the graph that `props.graph` names, laid out by GraceUI with play time along one axis and drawn in the browser in 3D, its nodes as lit bodies with their kind's icon, its links as tubes of light and its threads in gold, on a floor of rings, to turn, move and zoom by pointer, wheel or keys, with a legend of its kinds, a play-time range, and a node's detail below it or on a card beside it; a plain look, flat discs and lines, by the player's setting (1.28, GraceUI 0.2.131, D361); in game from the same data, its bodies lit sprites of the atlas within a share of the page's vertices, explored with keys, a pad or the mouse (0.2.132, D362); a long one in parts, members of the graph's `family` its body names, drawn once all have come (1.29, D364); on a scoped page a family's member, the scope's (D365); links faint until their node is hovered or chosen (0.2.134, D366); in game a journey of thousands of moments to its end, far nodes as dots and each thread one line (D367); its `chains` as strands, each with a row of its steps below the view that frames the chain on a press (1.30, D368) |

A transcript's `lines` are who said what, in order (1.35, D427):

| Member | Meaning |
|---|---|
| `text` | The words, one paragraph; the only member a line must have |
| `who` | Who says them. A line without it is a note between the others, such as "The fog came in." |
| `to` | To whom, shown after the name: "Orla Venn › Tamsin Reed" |
| `when` | When, in your words, at the line's right |
| `own` | `true` for the player's own lines, which stand on a ground of their own |

Lines that follow each other with the same `who`, `to` and `own` are one turn: the name stands once, at the left where the
card has the room and above the lines elsewhere, and a time that has not changed is said once.

## Not drawn yet

`card_grid`, `segmented_switch`, `journal` and `action_button` are named in the protocol and drawn by
neither view yet. In game a block of them says "Shown in the browser view."; in the browser, "Not shown in this
version of the browser view." `master_detail` and `filter_bar` are a page's `master` and a table's `filter_bar`
fields, not blocks. `wizard_steps` is drawn by a flow from its tabs, and the lint refuses it as a block (1.23).
