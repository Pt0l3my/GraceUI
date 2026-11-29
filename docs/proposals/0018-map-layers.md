# Proposal 0018: How a mod hands GraceUI its map's layers

**Status: settled, 2026-11-29, as DESIGN D307 to D312, with EldenNet's answers to §7 (§9), and built in GraceUI 0.2.88
(protocol 1.25). It was put to EldenNet's session before anything was built on it, and settled under the owner's
instruction of 2026-11-24 to carry on without asking. It is D91's remaining part: the map panel's layers, tooltips,
detail pane and timeline over the base that D295 to D305 built.**

## 1. Where the map stands

The base is built in both views: a space declares its maps and answers their tiles (D295 to D299). The browser draws the
land in 3D relief (D300), and the game's menu draws one composed texture on the same relief (D301 to D305). What D91
also names is still to come: **layers of marks, lines, areas and labels, a tooltip and a detail pane from page data,
and a timeline**. These are what make proposal 0002's map a map of the player's journey (its §4: discovery, people and
trails, quests, world changes, notes, and where the player is). GraceUI draws them and never reads the game. What
they hold, and the masking and spoiler rules on it, stay the space's (D90; EldenNet's PAGES §4.8 and §4.9).

## 2. The proposal: layers in page data, items in state topics (protocol 1.25)

1. **Declared in page data**, under each map: `layers`, an ordered list (drawn bottom to top), each with:
   - `id` (1 to 64 bytes) and `name` (the legend's words, the player's own language);
   - `kind`: `marks`, `lines`, `areas` or `labels`;
   - `topic`: the state topic holding its items;
   - `icon` (marks only), one of D277's line icons; and `tone`, one of the map tokens' roles (§4);
   - `shown`, optional: a boolean setting key of the space's own that says whether the layer is shown when the map opens
     (EldenNet's "the layers shown when the map opens", D95). Without it the layer opens shown. The player can still
     hide or show it for the moment from the map's legend, and the space is not told.
2. **The items** are the topic's body: `{"items": [...]}`, at most 4096 a layer and 256 KiB a body (§6.8), each with an
   `id` unique within its layer:
   - a **mark**: `at` (one point); optional `label` (a few words drawn beside it); `tip` (its tooltip, one line);
     `detail` (§3); `t` (§5); `new` (§6); `size` (`small`, `normal` or `large`);
   - a **line**: `points` (2 to 256 points, in order), with `t` on each point where a trail's steps have times; optional
     `tip`, `detail` and `fade` (older points drawn fainter, for a trail, D89);
   - an **area**: `points` (3 to 256 points: one simple polygon, never crossing itself); optional `tip` and `detail`;
   - a **label**: `at`, `text` (at most 64 bytes) and `size`; drawn flat on the land, never covering another label (the
     later one in the layer is left out where they would meet).
3. **Points** are in level 0's pixels, as the tiles are (D296): x to the east, y to the south, (0, 0) the top-left
   corner of level 0's grid, fractions allowed. In 3D each point sits on the relief at the height under it, which
   GraceUI reads from the heights the space already gives (D297); a line is draped over the land between its points.
4. **Nothing unpublished is drawn or hinted at** (invariant 2). A layer whose topic is unpublished has no legend entry.
   An empty layer has an entry and draws nothing, with no count. A point outside level 0's grid is refused by the lint
   and left out by the views.

## 3. The tooltip and the detail pane

- **The tooltip** is the item's `tip`, shown on hover in the browser and for the item under the focus in game. It is
  one line, plain text, with no markup.
- **The detail pane** reuses master–detail (D215). An item's `detail` is a key into a topic family the layer declares
  (`detail_family`). Choosing the item (a click, or Enter on it in game) shows that family's member beside the map,
  through the same blocks a page uses: key-value lists, text, links to the space's other pages. So a layer's detail
  is written like any of the space's pages, and holds only what the space publishes for it.

## 4. How it looks

- **Tokens**: new map roles in the one token file (invariant 13): `map.mark`, `map.thread`, `map.area`, `map.label` and
  `map.glow`, each at 4.5:1 or better against the land where it is text. A layer's `tone` picks one.
- **Glow** (G22 (a), D95: full, soft or off). It is a still halo under a mark or along a line, brighter under hover or
  focus. In the browser it is a bloom pass; in game, one halo sprite baked into the atlas at load (§4.13), so nothing is
  uploaded later.
- **In game**: marks are quads of the atlas: each icon of D277's set is baked at the map's two mark sizes at load, so a
  mark costs 4 vertices and 8 with its halo. Lines are strips of quads, areas filled fans of their triangles (ear
  clipping, on GraceUI's thread), and labels the menu's own text. All are projected through the relief camera (D305)
  and painted over the land, never hidden by a hill: map pins, as the game's own are. A page with its map keeps within
  a mod's bounds for one submission (D256): past the vertices left after the land, the nearest items to the view's
  centre are drawn and the farthest left out, never a count shown.
- **Focus in game**: once moving the map has begun (D303, D305), one more key (the right stick's press on a pad; a
  letter on the keyboard, settled with the build) moves the focus to the item nearest the view's centre. The arrows
  then step to the nearest item in their direction, Enter opens its detail and Escape steps back to moving the map.

## 5. The timeline (D96)

- Any item, or a line's point, may carry `t`, the play time in seconds at which it happened. The map's page data may
  name `now_topic`, whose body `{now}` is the play time now.
- Where any layer has a `t`, the map shows a timeline under it: dragged back, it draws only the items with `t` at or
  before the time chosen, and lines up to their last point by then. It never goes past `now`. Items without `t` are
  always drawn.
- The filtering is GraceUI's, on what the space has published: the space publishes the journey up to now once, and
  never republishes it for each step of the timeline. Every item drawn is still one the space published, so spoiler
  rule SP5 holds whatever the time chosen.

## 6. New since the map was last opened (G22 (a))

An item with `new: true` flares once when the map opens, then settles (off under reduced motion, and with D95's
setting off; invariant 14). When the player closes a map they saw, GraceUI sends the space's `seen_command`, if the map
names one, with `{map}`. The space then clears its `new` flags as it judges; GraceUI keeps no record of what is new.

## 7. Questions for EldenNet

- (a) **Points in level 0's pixels**, as the tiles: right for you, or would you rather send game coordinates and have
  GraceUI convert them through a transform your page data gives?
- (b) **The budgets**: 4096 items a layer, 256 points a line or area, 16 layers a map. Do your discovery and trails
  layers fit them at the end of a long playthrough, or does one need more?
- (c) **The detail pane** as a topic family member (D215): right, or do you need inline fields on the item too?
- (d) **The timeline's `t`** in play seconds, filtered by GraceUI: does your event log give every item its time, and
  is filtering on GraceUI's side right for your spoiler goldens?
- (e) **`new` and `seen_command`**: right for "brighten new things once", or should GraceUI keep the last opening's
  play time itself and flare what is later?

## 8. Tests

- The protocol suite: layers in page data and items in topics, with the lint's refusals (a point outside the grid, a
  crossing area, a label over 64 bytes, a layer past its budgets).
- The demo space's isle: invented layers (a few lanterns as marks, a walk as a line, a harbour as an area, names as
  labels, a timeline of the walk), in both views' goldens and the harness's map scenario: what is drawn at revisions 0
  and 1, at a timeline's earlier time, and a mark's detail opened by mouse and by keys.

## 9. As settled (2026-11-29)

EldenNet answered §7: (a) level 0's pixels, in whole numbers, a metre a pixel on its sheets, each sheet keeping its own
transform; (b) the budgets fit but for a long trail, which comes in parts (D308) rather than in one larger body; (c) the
detail as a member of a family, with no inline fields beyond `tip`; (d) `t` on every item from its event log, filtered
on GraceUI's side, which its spoiler goldens accept since every item drawn is one it published (it republishes every
layer and the play time after an older save is loaded, and a new game plus starts fresh layers); (e) `new` and the
seen command, which carries how long the map was shown (`shown_ms`), so that a map open only a moment counts for
nothing; and (f), a point of its own: a point over heights no tile shows sits at the datum, flat, never at a height
guessed from its neighbours. Where the build differs
from §2 to §6:

- **The parts.** A lines layer names a `family` in page data, and its topic's body a list of `parts` (D308); §2 had one
  body a layer.
- **The detail section.** A section of blocks bound to a layer's detail family alone is not shown until an item is
  chosen, rather than showing an empty pane (D307).
- **In game, icons and glow** are drawn for the walk's item only, until marks are quads of the atlas baked at load: a
  line icon as strokes is some 500 vertices, and the page's bound for a submission has room for some ten (D312). Every
  other mark is its tone's disc on the halo.
- **In game, a new thing** keeps a still ring until the map is first moved, rather than a flare, since the in-game
  frame has no per-frame animation (D310; G22's later note).
- **Areas in game** are not draped over the land, and draw their outline only up to 64 corners (D312).
- **Glow's level** (D95: full, soft, off) is EldenNet's setting; GraceUI draws one still glow until a space can name
  the level in page data, which waits on EldenNet (§117 of EldenNet's changes).

*Later (2026-11-29):* the atlas's quads came in GraceUI 0.2.89 (DESIGN D313): every mark in game is drawn with its
line icon and its still glow, as in the browser, at four or five quads a mark, and the 800 vertices kept aside for the
walk's icon return to the layers. The bullet above on icons and glow in game holds now only where the atlas has no
room for the sprites.

*Later (2026-11-29):* EldenNet answered the glow question: a map's `glow` names its setting `map.glow`, full, soft or
off, full when absent; soft at half the strength, off with no glow at all and the walk's highlight kept. Built in
GraceUI 0.2.90, protocol 1.26 (DESIGN D314).
