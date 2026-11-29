# Proposal 0016: How a mod hands GraceUI its map

**Status: proposal, 2026-11-29, sent to EldenNet's session before anything is built on it (§9). To be settled under
the owner's instruction of 2026-11-24 to carry on without asking, as D295 to D299, once EldenNet answers. Built ahead
of the plan: the map ships in 1.1 (G24 (a)), and nothing here needs the game.**

**Settled, 2026-11-29: DESIGN D295 to D300, with EldenNet's answers.** Its fault in §3 corrected: the game's levels share
the top-left corner but not the fraction they cover, so each level gives its `scale` against the finest (1, 0.74857,
0.19875), and what lies past level 0's grid is margin. Its other answers taken: (a) the formats as proposed, with the
heights' grid at level 0's tiles (4 m a sample), coarser height levels the space averages, and two kinds of no height,
−32768 not shown and −32767 no ground read, drawn level with the ground around it; (b) one map a sheet, each with its
own revision, the cache emptied for that map alone, and a space's tiles dropped by views and the server when it
registers again; (c) 10 s, and `answer_tile` from any thread of the mod's; (d) the map's name in its revision topic's
body, the page data's `name` only a fallback, and a map shown only once its revision topic is published. `metres`
stays, and EldenNet gives 10,496 m on all three sheets. The text below is the proposal as sent.

The owner decided what the map is in G21 to G27 (proposal 0002, DESIGN §4.13): the player's own game map as its base,
a 3D relief of the game's own terrain in the browser, and a relief image in game. This proposal settles the one thing
those decisions leave open: how the base's tiles and the terrain's heights travel from the mod that reads them
(EldenNet) to GraceUI's two views.

## 1. What has to travel, and what stops it now

- **The base.** The game's map is a set of 256-pixel tiles at three zoom levels, 41, 31 and 9 tiles a side, in a
  variant for each set of map pieces held (proposal 0002 §14.1). EldenNet composes them and caches them on the
  player's PC (D94). At level 0 a whole sheet is 1,681 tiles, about 440 MB as pixels.
- **The terrain.** Heights from the game's ground models at the 1 km level (D98; EldenNet WHY§90, §92, §94), a grid of
  a few megabytes at most.
- **What stops it.** A frame from a space to a view carries one state payload of at most 256 KiB (§6.8). A texture
  is registered only in its mod's registration window and within 8 MiB (D76, invariant 11). The server serves only
  the files `graceui.toml` lists (invariant 4). None of these carries a map, and none should be stretched to.

## 2. Proposed: GraceUI asks for each tile as a view needs it (D295)

A space that has a map declares it in its page data. A view asks GraceUI's server for one tile at a time. GraceUI
passes each request to the space as an event, and the space answers it with the tile's bytes, or with "none".

- **Why asking, not handing over.** The space holds nothing extra in GraceUI's memory, and masking stays where D90
  puts it, in the space: it answers only for what the player's own map shows, so no unrevealed tile is ever held,
  drawn or sent. GraceUI decodes no image format and reads no file of the space's. A view asks only for what is on
  screen.
- **The rejected ways.**
  - *A folder the space names, served by GraceUI.* It breaks invariant 4, and a path from a mod is one more thing to
    check.
  - *Every tile handed over at registration.* Hundreds of megabytes held twice.
  - *Tiles inside topics.* The 256 KiB cap, and a JSON path for binary bytes.

## 3. The map in page data (D296; protocol 1.24)

The space's page data gains a top-level `maps` list. Each map is drawn by a block of a later part, which names it by
`id`.

```json
"maps": [
  {"id": "lands", "name": "The Lands",
   "levels": [[41, 41], [31, 31], [9, 9]],
   "heights": [33, 33],
   "metres": [33000, 33000],
   "revision": "map.revision"}
]
```

- `id`: 1 to 32 of a-z, 0-9, '.', '_' and '-'. At most 8 maps a space.
- `levels`: the tile grid of each zoom level, `[columns, rows]`, finest first. Each side is 1 to 64 tiles, and each
  level covers the whole map, so a tile's place on the map is the same fraction at every level. At most 6 levels.
- `heights`, optional: the grid of height tiles over the same whole map, `[columns, rows]`, 1 to 64 a side. A map
  without it is flat.
- `metres`, with `heights`: the ground the whole map covers, `[width, height]` in metres, 1 to 1,000,000 each, so that
  the relief keeps its true proportions. *(Added 2026-11-29, before EldenNet's answer: without it a view cannot tell
  how far apart two height samples stand.)*
- `revision`: a state topic of the space whose body is `{"rev": <n>}`, n from 0 to 2³²−1. The space raises it whenever
  any tile's answer changes, such as a map piece gained (G26), and a view asks for tiles at the revision it last read.
  It is an ordinary topic: watched and published as any other, with no story text in it (SP9).
- The lint checks every member. A page or topic marked `pc_only` (D264) keeps its map to this PC too, through the
  block that draws it.

## 4. The tiles' formats (D297)

Raw bytes, so that neither view nor GraceUI needs a codec:

- **An image tile**: 256 × 256 pixels in RGBA8 (four bytes a pixel, R first, straight alpha, the top row first),
  262,144 bytes exactly, as `register_texture` takes them.
- **A height tile**: 65 × 65 samples, each a little-endian `int16` in decimetres above the map's datum, the top row
  first, 8,450 bytes exactly. Samples sit on the tile's corners and edges, so neighbouring tiles share their edge
  samples and meet without a seam. −32768 means no ground there, drawn as a hole.
- **"None"**: no tile here, outside the land or not shown yet (D90). A view draws nothing for an image and a hole for
  a height.

GraceUI checks each answer's length against its kind before it is cached or sent. Any other length is refused, and
the view gets "none".

## 5. The ABI (D298; ABI 1.12, `has_cap("tiles")`)

- **`GRACEUI_EVENT_TILE` (12)**, polled as every event is. Its `frame` holds the request, and its `reply` the handle
  the answer takes:

  ```json
  {"t": "tile", "map": "lands", "kind": "image", "level": 2, "x": 4, "y": 7, "rev": 3}
  ```

  `kind` is `image` or `height`; for `height`, `level` is 0 and `x`, `y` index the heights' grid.
- **`answer_tile(consumer, reply, const GraceUiTile* tile)`**: `GraceUiTile` starts with its `size`, then `status`
  (`GRACEUI_TILE_BYTES`, `GRACEUI_TILE_NONE` or `GRACEUI_TILE_STALE` for a revision no longer current), then
  `bytes` and `length`. The bytes are copied before it returns. It answers `GRACEUI_OK`; `_REFUSED` for a wrong
  length, an unknown reply or a reply already answered; or `_TOO_LATE` once the request has timed out.
- **Bounds (EST).** At most 16 tile requests outstanding per space; a request unanswered after 10 s times out, and
  the view gets "none" for now and may ask again. A space that does not have the cap, or has declared no maps, is
  never asked.
- **The mock and grace-dev** answer tile requests from an invented terrain of our own (§8).

## 6. The server's route (D299)

`GET /tiles/<space>/<map>/<kind>/<rev>/<level>/<x>/<y>`, on both listeners, under every check of an API call in §7.2
(Host, Origin, Fetch Metadata and the session cookie on the loopback listener; a paired device's own session on the
network listener). Nothing is listed or indexed.

- **Checked before the space hears of it.** Every segment is parsed strictly, with no percent-escapes and no dots. The
  map must be one the space declared, the level one it declared, and x and y inside that level's grid. A map drawn
  only on `pc_only` pages is refused to a paired device. Anything else is a 404, and the space is not asked.
- **The answer.** 200 with the raw bytes (`Content-Type: application/octet-stream`, `X-Content-Type-Options: nosniff`,
  `Cache-Control: no-store`, so that no browser keeps the player's map on its disk), 204 for "none", 404 for a stale
  revision, and 503 with `Retry-After: 1` when the space's 16 requests are all outstanding.
- **A cache in GraceUI's memory**: at most 32 MiB (EST), least recently used first, keyed by space, map, kind,
  revision, level, x and y. It is emptied for a space when that space raises its revision or disconnects, and it is
  never written to disk, logged or put in a report. The log counts tiles served and refused, nothing more.
- **Invariant 4 is unchanged in spirit.** The server still serves no file of anyone's. A tile is a space's answer, as
  a topic's state is.

## 7. In game (part c, outlined here)

GraceUI's own thread asks for the same tiles, at the coarsest level whose pixels fit 2048 × 2048 (proposal 0002 §5).
It composes the map's texture and, where the map has heights, shades the relief into it (D98). It uploads that texture
when the map's first revision arrives, and again at each later revision (G26 (a)).

- **The upload never makes the present thread wait.** It uses a copy and a fence that the present thread only checks
  (invariant 10), and the new texture replaces the old one once the fence has passed.
- **The upload counter** counts every map upload (invariant 11's exception).
- **"At start" in G26** means when the map's first revision arrives. With EldenNet's cache built, that is as the game
  loads. On a first run it is a few minutes later, while the cache is built (G27).

Part c's D-entries settle the budget and its tests.

## 8. Tests and the invented terrain

- **An invented terrain, ours alone.** grace-dev, the mock and the web tests share one generated island: its heights
  from our own noise function with a fixed seed, its image tiles shaded from those heights in GraceUI's colours, and
  one map piece's worth of tiles answered "none" until a test raises the revision. No shape or name of any game's land
  is used, as §4.13 requires.
- **The server suite.** The route's parsing and its 404s, the checks of an API call, a paired device refused a
  `pc_only` map, 503 at 16 outstanding, the timeout, the cache's bound and its emptying at a new revision, and a wrong
  length refused.
- **The fuzzers.** A route fuzz target for the path and the answer, and the page data's `maps` in D292's fuzzer.

## 9. What EldenNet would do (for its answer)

1. Declare its maps in its page data: the three sheets as GraceUI's `maps`, with the game's levels and the heights'
   grid.
2. Answer `GRACEUI_EVENT_TILE` from its cache (D94), masked by the pieces held (D90): bytes for a tile the player's
   own map shows, "none" otherwise.
3. Raise the map's revision topic when a piece is gained, and when the cache is first built.

**Questions for EldenNet:**

- (a) Do the formats of §4 fit what the terrain read gives, or would a 129-sample tile or a float suit it better?
- (b) Is one revision for a whole map right, or should each sheet have its own? Here, each sheet is a map of its own.
- (c) Is 10 s enough for a tile from your cache, the first time after a start?
- (d) Anything in §3 that your projection would rather name differently?

## 10. What it changes

- **Protocol 1.24**: `maps` in page data, and its lint.
- **ABI 1.12**: `GRACEUI_EVENT_TILE`, `answer_tile` and the cap `tiles`.
- **grace-serve**: the tile route and its cache.
- **grace-dev and the mock**: the invented terrain.
- **docs/eldennet-changes.md**: a section with §9.
- **Nothing in game yet**; part c follows.
