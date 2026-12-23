# Proposal 0022: A kept picture in a mod's own panel, and a portrait beside a chat box

**Status: written on 2026-12-23 for EldenNet's K536. The need is the owner's: EldenNet's O243 (2026-12-23), a portrait
beside the chat box while one character talks, in version 1 ("Picture beside chat"). Part A is GraceUI's, ABI 1.23, in
GraceUI 0.2.161. Part B is a proposal for EldenNet's own surface, which lives in EldenNet (G20); GraceUI ships nothing
of it.**

## 1. The need

A mod can keep pictures of the game's frame in GraceUI's store (D369), and GraceUI shows them on its own pages. A mod
cannot draw one in its own panel: a panel draws only textures registered before the mod's first submit (D76), and such a
picture is taken later, or lies on the disk from another day.

## 2. Part A: `show_picture`

### 2.1 The calls

- **Kept for a panel.** `capture` takes a new flag, `GRACEUI_CAPTURE_PANEL` (4): the picture is kept as every kept
  picture is, and also as plain pixels (`<key>.panel` beside `<key>.jpg`, in the thumbnail's own format, D369), which
  `show_picture` reads. A picture kept without the flag is not there for it. So GraceUI needs no decoder of JPEG in the
  game's process, for a file anyone can put in a folder.
- **Asked.** `show_picture(consumer, request, &texture)`, the request a key and the side it is to be drawn at (so that
  GraceUI scales it well, once, and the panel draws it one texel a pixel), answers at once: `GRACEUI_OK` with the
  texture's id, `_REFUSED` (a bad key, a mod built before 1.23), `_FULL` (four mods show one already). The id is the mod's for the
  whole session, whichever picture it shows, so a list never names a stale one. A list may name it from then on; its
  commands draw nothing until the picture is there.
- **Told.** An event of a new kind, `GRACEUI_EVENT_PICTURE` (15), says how it went: `ready` with the picture's size,
  `not there` (no such key, not kept for a panel, its file not whole), or `off` (the player's switch). One more comes if
  a picture that was ready goes: `gone`, when it is forgotten or the player turns the mod's pictures off.
- **Let go.** An empty key lets it go. Asking for another lets the one before go at once. A disconnect does too.

### 2.2 Within the invariants

- **One at a time for a mod**, four in the session, each at most 512 pixels on its longer side: 1 MiB on the GPU each.
- **Invariant 10.** GraceUI's thread reads the file, checks it and hands the pixels over on the maps' path (D304); the
  present thread copies them in the textures' batch, as it does a map's, and waits for nothing.
- **Invariant 11** says no texture is uploaded after load, but for the map's (G26) and a graph's batch (G47), each by
  the owner's decision. This is a third, needed by O243: one picture, uploaded once each time the mod asks, never by
  itself, and counted by the upload counter apart from the others. A graphics device lost and made again uploads the
  picture shown once more, as it does the maps'.
- **PV rules.** The picture stays on this PC, in GraceUI's store. Its key is never logged, and nothing of it goes into
  a report.

## 3. Part B: the portrait beside the chat box

![Four screens: the box as it opens, a tall one, a small one moved to the right, and the widest on 4:3, each with the
portrait beside it](0022-panel-picture/portrait.svg)

Sizes are pixels at 1080 lines and a content scale of 1, as the box's own are.

| What | Number |
|---|---|
| Shape | Square, as EldenNet's crop is (its K547). The kept picture is 256 to 512 on a side |
| Height | The box's, 240 at least and 360 at most: 294 beside the box as it opens |
| Place | Beside the box, 8 px from it, the two feet level |
| Side | The one with more room; the right when both are equal. The game's flasks and spells stand at the left foot of the screen, its runes at the far right |
| Narrow screens | 16 px kept free at the screen's edge. With less room it shrinks to 160; with less than that it is not shown. It never lies over the box or over its words |
| A moved box | It goes with the box as it is dragged, on the side it is on. It changes sides when the box is let go |
| The words above | The lower third stands 16 px above the box, or above the portrait where that is higher (a box of 2 or 3 rows) |
| Ground and edge | The box's: `#0B0A08`, a 1 px edge `#C8B27A` at 0.35, corners of 4 px. The picture lies 4 px inside, its corners square |
| Its foot | The lowest 48 px of the picture darken to the ground at 0.45, so that a bright floor does not pull the eye |
| Coming | With her first words in a talk: 240 ms, a fade alone |
| While others talk, or the player types | It stays, at 0.6 of its strength; 240 ms each way |
| Going | With the box, 160 ms. At once when danger closes the box |
| Without a box (a line of her own accord) | The same place it has beside the box, so that it does not jump when the box opens |
| No picture | No frame, nothing said, and the box is as it is today |

**No name on it.** The box's rows name who speaks.

**Taking it** is EldenNet's (K547): the camera and her place from one snapshot, the band above her feet that holds head
and shoulders, square, at least 256 pixels on a side, with the player's own character not before it. Once one is taken
well, no more are asked.

## 4. Settled here, and what stays open

- GraceUI: a decoder of JPEG was not taken (2.1); a texture id for each picture was not taken (a list would name one
  that has gone).
- Open, for a round in the game: whether the right side is clear of the game's own signs at every HUD setting, and
  whether 0.6 is dim enough.
