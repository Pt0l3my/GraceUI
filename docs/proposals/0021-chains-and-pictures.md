# Proposal 0021: A graph's chains and their rows, and pictures for its steps

**Status: put to EldenNet's session on 2026-12-06 (GR25), in answer to its K44, K47 and K49. EldenNet's need is the
owner's O212 (chains, K44) and O213 (pictures and step details, K47 and K49). GraceUI's side is settled here, under the
owner's instruction of 2026-11-24 to carry on without asking, save §3.5's exception to invariant 11, which is the
owner's own answer, recorded as G47. Part A (§2) is protocol 1.30; part B (§3) is ABI 1.17 and protocol 1.31. Part A
built as GraceUI 0.2.135 on 2026-12-06 (D368). Changed in the build: a strand is drawn as a thread, in gold as the
journey's order is, not in its kind's tone (§2.3); a row's title is its one stop, Enter framing the chain and then,
with one of its steps lit, opening that step, and Escape closing a card before the framing (§2.5, §2.8); a row in game
is not cut at 64 steps but wraps whole, as in the browser (§2.9). Part B's first half (§3.1 to §3.3, §3.6) built as
GraceUI 0.2.136 on 2026-12-06 (D369). Changed in the build: a capture's objects are made on GraceUI's thread for the
frame the present thread describes, and its copy, pass and readback go in a list of the capture's own, submitted before
GraceUI's frame whether or not GraceUI draws (§3.2); `GRACEUI_BUSY` is a new status, 13; the request's key is also no
Windows device's name; the Pictures switch is a section of its own on Installed mods, with what each mod keeps, for a
table in game takes one switch column (§3.6).**

## 1. The need

The owner saw an invented 25-hour journey (10 people, 97 moments) drawn by D361 and D362 and said, as Engine relayed it
in K44: "Okay that 3d network is getting there, but we can't have such unreadable cluster. We need an order, and not
everything has to be linked. We could just have something like a polymer with its detached chains, and then below the 3d
network, user would have each of these quests and substories as rows showing each step with descriptions. Muck like what
Skyrizz has done with workflow. So when the user clicks on one of those it brings up that network chain to screen to
observe." With four answers: one chain per person met and one of the great foes felled; only the links between chains
that tell something, faint until a chain is chosen; runs of talks folded into one step; a quest step quoting the NPC's
own subtitles, later (EldenNet's S14.3.d).

Then (K47): "make small bubbles be rather be renders of an image taken (could be automatic each time a quest step is
updated or an event happens, then render the image, and instead of small sphere, we could use the smaller version of
picture on the network, or a 3D model render of NPC/landscape". And (K49): "The steps can stay minimal, a picture/render
with a title of the step, it is enough to show the conversations and memories once the user clicks on a step which then
shows tooltips with details"; "I suppose we just do images for now, and keep 3D renders as a post alpha project"; and,
of the pictures in game, "Batch when page opens".

The cluster was the data's: every moment linked to its person and threaded to the one before. The look (lit bodies,
glow, the floor's rings) stays.

## 2. Part A: chains and their rows (protocol 1.30, GraceUI 0.2.135)

1. **In the body.** A graph's body (its topic's own, or a part's) may hold `chains`, at most 256 across the bodies, each
   `{id, title, kind, detail?}`: `id` 1 to 64 of a-z, 0-9, `.`, `_` and `-`, unique (a later body's repeat left out, as
   a node's is); `title` one line of 1 to 80 characters; `kind` one of the graph's node kinds (its tone and icon, its
   legend entry); `detail` a member key of the graph's `detail_family` (EldenNet: a person's `met` card). A node may
   name `chain`, a chain of the bodies; a node naming no chain, or one not held, is drawn as now. A chain's steps are
   its nodes in order of `t`, then `id`; the strand between them is implied, never sent. Links are sent as now, and are
   the links between chains (EldenNet's `with`, a fight beside someone to the foe felled in it). A graph with chains
   still draws its threads, if a space sends any; EldenNet sends none.
2. **The layout** (both views, one algorithm, shared vectors as D361's): each chain a strand along the time axis, its
   steps at their play times, the strands apart across the axis like a polymer's chains: placed in order of their first
   step on a helix about the axis, a fixed step of angle and of radius between neighbours, so that no two strands share
   a lane and a later chain sits beside the ones of its time. A chain's first step may stand ahead of its strand's line
   (EldenNet: the person, at their first meeting). Nodes with no chain sit about the axis as now.
3. **The view.** A strand is drawn as one line through its steps (D367's polyline in game), in its kind's tone; its
   steps as bodies (or pictures, §3). The links between chains are faint (35 %, D366) until a step of either chain is
   hovered or chosen, or one of the chains is chosen, and then whole.
4. **The rows**, part of the graph block, below the view and above the legend: one row a chain, in the order of their
   first step. A row is the chain's title with its kind's icon, then its steps numbered from 1, each its picture (or its
   kind's icon on a disc, §3.7) and its label, wrapped to the block's width as the Workflow cards of Skyrizz's d205 are,
   never scrolled sideways. Hovering a step lights it alone, in its row and in the view (Skyrizz's d217); choosing one
   keeps it lit. A step whose node has a `detail` opens it below the graph, as now (D361); the row says nothing more of
   it. A chain's title opens the chain's own `detail` if it names one.
5. **Choosing a chain.** A click on a row's title (or Enter on it) frames its chain in the view: the camera is set to
   fit the strand's steps, at once (a jump, as R and Home already are, never a glide: invariant 14), and the other
   strands, their steps and links fall back to 35 %; Escape, or a click on the chain again, lets it go. A click on a
   step in the view chooses its row: the row is scrolled into view and the step lit. O210's "the graph moves only while
   the player drags it" holds: the camera moves only on the player's own press, once.
6. **A step's details on the click** (K49 §1). They are the node's `detail`, a member of the graph's `detail_family`,
   watched when the step is opened and let go when it is closed, drawn by the page's blocks bound to that family below
   the graph, as now. 1.30 lets a graph's detail family be **private** (D274): the conversation and the memories are the
   NPC's and the player's words, so they are drawn in their blocks alone and reach no search, title, URL or browser
   storage. A step names a step topic of its own rather than one of History's topics: one watch on the click, one shape
   for every kind of step (a talk with its memories, a folded run with its talks, later a quest step with its quoted
   lines), and the view knows nothing of another page's topics.
7. **Quotations** (K44 §3d, for S14.3.d). A document block gains a quotation (1.31 or later, when EldenNet's stage lines
   come): set apart, in the body's italic, never searched (no topic is, §4.3), and like any other text a space
   publishes.
8. **Keys, pad and the accessible view.** In the browser each row is a list (`<ol>`) of buttons, its title a button that
   says what it does ("Show the chain of Orla Venn"), so the rows are the graph's accessible view (D361's table stays
   one switch away). In game each row is a focus stop: ← and → walk its steps, Enter opens the one lit, ↑ and ↓ move
   between rows, and A on the title frames the chain; with the view focused, the walk (D362) goes along the chosen chain
   first.
9. **Limits.** 256 chains; steps are nodes (4096 across the bodies, D364); a row wraps to as many lines as it needs, and
   in game a row past 64 steps shows its last 64 with "and 12 earlier" first, which opens the whole row as a section of
   its own.

## 3. Part B: pictures for the steps (ABI 1.17, protocol 1.31, GraceUI 0.2.136 on)

1. **The capture, a service of grace-host's** (it alone holds Present, invariant 16). A mod asks:

   ```c
   typedef struct GraceUiCaptureRequest {
     uint32_t size;          /* sizeof, as every struct (invariant 15) */
     uint32_t flags;         /* GRACEUI_CAPTURE_CROP: crop is set */
     float crop_x, crop_y;   /* the crop's top left, 0..1 of the frame */
     float crop_w, crop_h;   /* its size, 0..1 of the frame; at least 1/16 of each side */
     const char* key;        /* the picture's name: 1 to 64 of a-z, 0-9, '.', '_' and '-' */
     size_t key_length;
   } GraceUiCaptureRequest;
   GraceUiStatus (*capture)(GraceUiMod* mod, const GraceUiCaptureRequest* request, uint64_t* ticket);
   GraceUiStatus (*forget_pictures)(GraceUiMod* mod, const char* prefix, size_t prefix_length);
   ```

   `capture` answers at once: `ok` with a ticket, `busy` (one capture in flight a mod, two waiting), `refused` (a bad
   request, the store full) or `inactive`. The picture is taken at the next frame GraceUI sees and an event,
   `GRACEUI_EVENT_CAPTURED {ticket, status, width, height}`, says how it went: `ok`, `overlaid` (§3.2), `failed` (the
   device lost, the frame resized), or `off` (the player turned the mod's pictures off, §3.6). A key captured again
   replaces its picture. `forget_pictures` deletes every picture of the mod's whose key starts with the prefix
   (EldenNet: a journey's forget), at once; an empty prefix deletes them all.
2. **How it is taken.** At the start of GraceUI's Present detour, before its own overlay draws (so no menu, panel,
   notice or chat box is in it), GraceUI records into the command list it already submits: a copy of the crop from the
   back buffer into a texture of its own, then a pass that scales it to 512 pixels on its longer side and maps HDR to
   SDR as D321 does, then a copy of that into a readback buffer. The textures and the buffer are made on GraceUI's
   thread for each capture asked, before the frame that takes it, and let go once it is read, so nothing is held between
   captures and nothing is made on the present thread; the present thread records commands and a fence value and waits
   for nothing (invariant 10). GraceUI's thread sees the fence pass frames later, reads the pixels, encodes a JPEG
   (stb_image_write, public domain or MIT, in `NOTICE`, after its licence is read) and a thumbnail of 96 by 96 pixels in
   a raw format of GraceUI's own (a header, 8-bit RGB, a checksum), which the game's menu reads without a decoder, and
   writes them. **The Steam overlay.** GraceUI copies the frame before calling on to the hooks under its own. The Steam
   overlay hooks Present when the game starts, before GraceUI loads, so GraceUI's detour runs first and the overlay's
   toasts are not yet drawn. GraceUI checks this at every capture, by where Present leads (as its test build already
   reports, S10.3.d): if another hook leads to GraceUI's (one installed after it, which may have drawn), the capture
   answers `overlaid` and nothing is kept.
3. **The store** is GraceUI's own, `Game\GraceUI\user\pictures\<mod id>\<key>.jpg` with `<key>.thumb` beside it, not a
   mod's folder (K47 §3b asked for the mod's): GraceUI writes only there, serves only what it wrote, and keeps its
   privacy rules in one place. A mod's pictures are held to 256 MiB (EST); past that `capture` answers `refused` until
   it forgets some. EldenNet's own limit a journey is its setting, within that.
4. **Shown.** A node may name `image`, a picture key of its space's. The browser fetches it from GraceUI's server on the
   page's own origin (`/api/picture/<space>/<key>` and `.../thumb`), behind the same checks as every API route
   (invariant 4); the server reads only the store. **This PC alone**: a picture is never served to a device paired at
   home, which draws the body as now; never in a log, a report, a bug report or the spike report.
5. **In game, a batch when the page opens** (the owner's answer, K49 §3; G47, an exception to invariant 11 beside the
   map's G26). When a page with a graph naming pictures opens, GraceUI composes the thumbnails of the newest 210
   pictures its nodes name into one texture of 2048 by 1024 pixels (96 pixels each, 8 MiB), on its own thread, and
   uploads it once by the map's path; it is uploaded again only at the next opening after a picture the graph names has
   changed. The upload counter counts it. Nodes past the 210 keep their bodies; the browser shows every picture.
6. **Privacy.** Pictures are on by default for a mod that asks, as the owner confirmed (O213's note, K52), with the
   mod's own setting and limit (EldenNet's, a journey). GraceUI › Installed mods gains, for each mod that has asked for
   a picture, a Pictures switch, on by default, beside its notices' switch (G32): off, the mod's captures answer `off`
   and its pictures are not shown, though kept until it forgets them. A capture copies only the game's frame, before any
   overlay GraceUI knows of, and it is the player's own: GraceUI never sends it anywhere but this PC's views.
7. **The look.** A picture node keeps its body: its glow, its rim and its shadow, its tone at the rim; its face is the
   picture, cut to a disc. Where a node has no picture, or it has not come, it is the lit body it is now. In a row, a
   step's picture is a small square with rounded corners; with no picture, its kind's icon on a disc.

## 4. Invariants

Invariant 1 and 2: a view shows only what its space published; a chain or a picture is published like a node. 6: a
picture comes from the page's own origin. 10: the capture records commands and waits for nothing on the present thread;
the encoding and the file are on GraceUI's thread. 11: G47's batch, its budget and its counter. 14: a chain is framed by
the player's press, at once. 16: the capture uses the Present hook GraceUI holds; no new hook. 4: a new API route,
behind every check, serving GraceUI's own store. PV3, PV6, PV7: pictures never in a log or a report; this PC alone.

## 5. Order and versions

1. 0.2.135, protocol 1.30: chains, their rows, the strands' layout, a private detail family, both views, the demo's year
   in chains. The next build.
2. 0.2.136, ABI 1.17: the capture service, the store, forget, GraceUI › Privacy's switch, the harness's capture of its
   stand-in frame (SDR and HDR), the Steam overlay check by hook lead.
3. 0.2.137, protocol 1.31: `image` on a node, the picture route, the browser's picture nodes and row pictures, the
   in-game batch (G47), the quotation block.

## 6. For EldenNet

Build to §2's shape at `minor = 30`: drop the `thread` link kind and the person-to-moment links; send `chains` in the
topic's own body, steps in parts as now; a step's `detail` a member of a private step family that holds its conversation
and memories; a folded run a node whose detail lists its talks. Then §3: ask a capture when a step's event happens, with
the NPC's box as the crop where you have it, keyed by journey (`j3.s41`), and name the key as the node's `image`; forget
a journey's pictures by its prefix.
