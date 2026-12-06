# Proposal 0020: A graph component, for a journey drawn in 3D

**Status: settled as D361, and its browser half built as GraceUI 0.2.131 (protocol 1.28) on 2026-12-06, as EldenNet's
K26 asked ("build the browser half first"); the game's half built as GraceUI 0.2.132 (D362) the same day. Put to
EldenNet's session on 2026-12-06 (GR12). EldenNet's need is the owner's O210 (2026-12-06), asked of GraceUI in Engine's
K26. GraceUI's side is settled here, under the owner's instruction of 2026-11-24 to carry on without asking, unless §8
turns up a choice that is the owner's. Changed in the build (dated 2026-12-06): a node's `row` became `detail`, opening
the member of the graph's `detail_family`, as a map item's detail does (§2.1, §2.3, §2.6); `time` is the axis's words as
a string; a body is at most 384 KiB as JSON (§2.3). Later (2026-12-06, D364, GraceUI 0.2.133, protocol 1.29, after
§8's answers in Engine's K37): 384 KiB was past the 256 KiB a frame to a page may carry, so each body is held to
256 KiB, and a long graph comes in parts, members of its `family` the body names, as a map's trail does (D308); six
line icons were added for EldenNet's kinds (D363); and §2.2's scoped graph is built: on a scoped page the block's
topic may be a family, the scope's member drawn (D365, Engine's K39).**

## 1. The need

EldenNet's Playthrough page (its PAGES §4.6.4, "Journey graph") becomes a 3D graph of the journey: the people met, the
places reached, the stories seen and the notable events, linked by who was where, who was in what, and the order in
which things happened, with play time along one axis. The owner decided it as O210: both views, the browser first, then
the game's menu from the same page data; a story a node only once a stage of it is seen; the notable events as nodes,
with a filter for the rest. The page's table and its detail stay, as the graph's details and as the accessible view,
one switch away.

GraceUI has no component for this. The map (D296 to D316) draws items over land; a graph has no land, only things and
their links. What the map built is reused: its orbit camera, its legend and timeline, its marks as icon sprites in game
(D313), its lines (D316) and its walk from item to item (D311).

## 2. The proposal: a `graph` component (protocol 1.28)

1. **Declared in page data**, under the space: `graphs`, each with
   - `id` (1 to 32 bytes, as a map's) and `name` (the legend's heading, the player's language);
   - `kinds`: the kinds of node, 1 to 16, each with `id`, `name` (the legend's words), `icon` (one of D277's line
     icons, the set widened if a kind needs one it lacks) and `shown` (optional, default true: false keeps that kind
     out of the drawing until the player adds it in the legend, as O210's "a filter for the rest" asks);
   - `links`: the kinds of link, 1 to 8, each with `id`, `name` and `style`: `line` (a plain link) or `thread` (the
     order of things: drawn heavier, through its nodes in time);
   - `time`: the time axis's words, a string (EldenNet's "Play time"); the axis's ticks are GraceUI's, as hours and
     minutes of play;
   - `detail_family` (optional): a family of the space's own whose member `<family>/<node.detail>` a node opens.
2. **A block** draws one: `{kind: "component", component: "graph", topic, props: {graph: "<id>"}}`. Its topic is a
   state topic (it may be scoped, as the Playthrough page is, D253).
3. **The topic's body** is `{"nodes": [...], "links": [...]}`:
   - a **node**: `id` (1 to 64 bytes, unique, and the same from one publish to the next, so that focus and the camera
     keep their place); `kind` (a declared kind); `label` (at most 64 characters, one line); `t` (play time, in whole
     seconds, 0 or more); `group` (optional, 1 to 64 bytes: nodes of one group sit together, EldenNet's region);
     `detail` (optional: a member of the graph's `detail_family`, drawn by the page's sections below the graph); `tip`
     (optional, at most 160 characters, one line: the tooltip's second line);
   - a **link**: `from` and `to` (node ids) and `kind` (a declared link kind). A thread's links follow time: its
     nodes are drawn joined in the order of their `t`.
   - At most 4096 nodes and 16384 links a body, and 384 KiB as JSON (a topic reaches a tab as one frame, and
     grace-serve closes a tab whose queue passes 512 KiB; more only if EldenNet's estimate in §8 needs it). A link
     that names a node the body does not hold is dropped, and so is a node of a kind not declared: nothing is drawn
     that was not sent whole (invariant 2), and the lint names both in a space's fixtures.
4. **The layout is GraceUI's**, from the body alone, and the same in both views: one algorithm written twice, in
   `web/src/graph/layout.ts` and in grace-view, held to one file of cases (`fixtures/graph-cases.json`), as the filter
   bar's and the map layers' logic are. The space sends no positions. That keeps the PAGES rule that "positions carry
   no meaning beyond time and links" GraceUI's to keep, for every space: a position is computed only from what the
   body shows.
   - **Time** runs along the long axis: each node at its play time, the axis compressed where nothing happens (a node's
     place along it is by the order of the times held, spaced by the square root of each gap, so that one long night
     does not push the rest to the edge), and ticks in play time beneath it.
   - **Round the axis**, each group has its own direction, in the order the group first appears in time, so that a
     region's things gather on one side; nodes with no group take the direction of their kind. Each kind keeps a
     radius of its own (places outermost, events nearest the axis, in the declared order of kinds), so that the drawing
     reads as a cluster with the thread of events through its middle.
   - Nodes that would overlap are moved apart along the axis's circle by a fixed rule (by `id`'s order, never by a
     random number), and the whole is fitted to its box.
   - **Computed once a body arrives**, never per frame, and nothing settles or moves on its own after (invariant 14): a
     new body moves nodes to their new places at once, as a published table's rows change at once.
5. **The look** (the owner's words through Engine's K34: "add glow and graphic elements to make it look neat, make
   the elements and link as well as the space look as if they had substance and body, not just plain elements"). In
   the browser, WebGL2 through the map's own camera code, our own shaders, no library:
   - **Nodes are bodies**: each a lit sphere drawn as an impostor (one quad, the sphere's surface and depth computed in
     its fragment shader), shaded from one warm key light and a cool fill, with a rim of light at its edge in its kind's
     tone, its kind's icon set into its face, and a soft halo of still light around it (additive, in the glow token,
     at the map's glow level, D314). A node's size grows a little with its links, so that a hub reads as one.
   - **Links have thickness**: each a tube drawn as a ribbon that faces the camera and is shaded across its width as a
     cylinder, with a thin core of light along it; a thread (§2.1) is thicker, in gold, with a brighter core. Links
     fade towards the node they leave, so that the eye reads their direction without arrows.
   - **The space has depth**: a backdrop of the Grace theme's ground darkening from a soft field of light behind the
     cluster; fog that takes colour and contrast from what is far away; a floor beneath the time axis, a disc of faint
     rings and the axis's ticks, that the cluster stands over and casts a soft shadow on; and still motes of light at
     several depths, fixed in the space, that show depth as the view turns. Nothing moves, pulses or shimmers on its
     own (invariant 14): the light is still, and what changes on hover or choice (a brighter rim, the focused node's
     links lit, the rest dimmed) is a reaction, drawn once.
   - **Labels** are drawn on plates of the panel's ground over the scene, so that every label reads at 4.5:1 or better
     whatever glows behind it (invariant 13): the focused node's and its neighbours', and those near the camera, never
     all at once.
   - A **plain look** (taken from Engine's K34): a GraceUI setting, GraceUI › Menu › Graphs, Full or Plain, for weaker
     PCs, which draws flat discs and lines with no glow, fog or backdrop; and the page's own list stays the accessible
     view. Without WebGL2 the browser draws the plain look.
   - **In game** the same look in a lighter form, within invariant 10's and 11's budgets: the sphere, its rim and its
     halo baked once at warm-up as sprites in GraceUI's atlas (as D313's marks are), tinted by kind; links as quads
     shaded across their width; fog as alpha and tone by depth; the backdrop and floor drawn as gradients and lines. No
     texture after load. If a frame's cost needs it, the in-game view draws fewer halos (the focused node's
     neighbourhood first), and says so in D-entries, not on screen.
6. **Interaction**, as the map's (D305, D311), by mouse and keys in the browser, and by pad too in game (§5.6, a
   Steam Deck's player has no keyboard):
   - the mouse drags to rotate round the time axis, the right button (or Shift with a drag) pans, the wheel zooms; on a
     touch screen, one finger rotates and two pinch;
   - a click on a node, or Enter on the focused one, opens its detail: its `detail`'s member below the graph where it
     has one (the Playthrough's person), else a small detail beside the graph with its label, kind, play time, tip and
     its links' other ends, each a link that moves the focus there;
   - Tab enters the graph; ← and → walk the nodes in time, ↑ and ↓ the focused node's links; Home shows the whole
     graph; + and − zoom; Q and E turn;
   - the **legend** (the kinds, each shown or hidden, those with `shown: false` hidden at first) and a **play-time
     range** (two handles over the axis) narrow what is drawn, as the map's legend and timeline do. They are the
     graph's own, not the filter bar's: the filter bar filters a table's rows by column, and a graph's nodes have no
     columns. A hidden node's links are hidden with it. The space is not told.
   - The view moves only while the player drags, scrolls or presses a key (invariant 14).
7. **In game** (the second half, a later release): the same layout, drawn through the map's relief camera with no land
   (D305), in §2.5's lighter form; the layout computed when the body arrives, never on the present thread (invariant
   10); the mouse and keys as in the browser, and on a pad (§5.6, for a Steam Deck's player; the owner uses keyboard
   and mouse) the left stick rotates, the right stick pans, the triggers zoom and the d-pad walks the nodes, A opening
   the focused one's detail. No texture is uploaded for it after load (invariant 11).
8. **Accessibility.** The graph is a picture of what the page's other blocks say. Its region names itself and its
   counts of what is drawn ("31 people, 54 places, 12 stories and 140 events"), and the focused node is read out with
   its kind and play time. The space keeps its table as the accessible view (PAGES keeps it, one switch away).

## 3. What a space must keep

- Only reached things are sent; GraceUI draws, counts and lays out only what is sent (invariant 2).
- Node ids stay the same between publishes; a node's `detail` names a member its detail family publishes.
- The words are the space's: labels, tips and the kinds' names. GraceUI adds only the axis's ticks.

## 4. Versions

- **GraceUI 0.2.131, protocol 1.28**: the browser half, with the look of §2.5 and the plain look's setting: the
  declaration, the component, the lint, the layout with its cases in both languages (grace-view's ready for the game's
  half), a demo graph in the demo space (an invented year of the lantern keepers), check:space and the structure
  goldens (the in-game view shows the graph's name, counts and "Shown in the browser view" until the second half), and
  screenshots for the owner through EldenNet's session.
- **GraceUI 0.2.132**: the game's half, no protocol change.

## 5. What is not proposed

- Positions from the space (Engine's second option in K26): one layout, GraceUI's, keeps both views alike and keeps
  positions free of meaning.
- A force-directed layout: it settles over many frames (invariant 14) and gives a different picture each time.
- A third-party graph library: none is needed beyond the map's camera; and none could draw in game.

## 6. Invariants

2 (only what is sent, nothing greyed or counted beyond it), 6 (no outside requests: our code, shaders and icons,
nothing of the game's art), 10 (the layout off the present thread), 11 (no texture upload in game: the look's sprites
baked at warm-up), 13 (labels on plates, ticks at 4.5:1), 14 (still light: nothing moves on its own).

## 7. A G-decision?

None is needed, by GraceUI's reading: the owner decided the need and its order (O210), and what is proposed here is
GraceUI's own design inside its invariants, as the map's layers were (proposal 0018), and the owner gave the look's
direction in their own words (K34). The browser half's screenshots go to the owner through EldenNet's session; a choice
they raise then becomes a G entry, with the pictures.

## 8. Questions for EldenNet

1. Is a `detail` on the person nodes enough to open the Playthrough's detail, or should places, stories and events
   open details of their own? (Built as one detail family a graph, as a map's layer has, D309.)
2. Your estimate of a long playthrough's counts: nodes of each kind and links. Are 4096 nodes, 16384 links and 512 KiB
   enough?
3. The kinds and their icons: people, places, stories, events, and which event kinds are `shown: false` at first?
4. Groups: the region of each node, as its id? A person's group is where they were met first?
5. Is the play-time range enough, or do you want the map's timeline (a moment chosen, the rest hidden after it)?
