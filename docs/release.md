# How near the release is

[DESIGN](DESIGN.md) §1.4 names nine things that must be true of GraceUI, U1 to U9, and §10 says from which increment each
is checked. This page says for each what has been shown, where, and what is still missing. A criterion's state changes here
in the same commit as the record of what changed it. EldenNet has the same page for its own fourteen (`docs/ops/release.md`
there), and its compatibility matrix (`docs/ops/compatibility.md` there) holds the rows of machines, loaders and other mods
for both.

Written 2026-12-26 (D488). Three places count, and they are not worth the same:

- **Without the game**: unit tests, fuzzers, the server suite and the browser suite, on every whole check.
- **In the stand-in game**: the real `graceui.dll`, under Wine, in a program of our own (`tools/grace-harness`), and
  EldenNet's cases in its own.
- **In the game**: the owner's PC, and later testers'.

No criterion is met for 1.0 yet, for each asks for the release candidate itself. What is left is mostly time in the real
game, a pad, a Steam Deck and Proton.

| | What must be true | Shown so far | Still missing |
|---|---|---|---|
| U1 | Nothing in the pages that the player has not reached | Without: the demo space's goldens; the server suite with two spaces; EldenNet's goldens over its own pages, in its checks | EldenNet's own C9 and C14, on its release candidate |
| U2 | No press leaks: neither the menu's into the game nor the closing one | Stand-in: every holder and every way out, by keys, mouse and pad, on two builds. In the game (2026-11-24, WHY§566): a minute of typing passed nothing on | Proton; a pad in the real game; a Deck |
| U3 | Every way out closes cleanly | Stand-in: the close matrix (D240). In the game: F5 and an Alt+Tab, in the owner's play | The spike run's step for all of them (D339) has not been run in the game; a pad's B |
| U4 | At most 0.8 ms a frame with the menu open and 1.0 ms for all panels, in 99 frames of 100 | Stand-in: within both in every whole check. **In the game, within both by far**: an hour of the owner's play on 2026-12-26 with EldenNet 0.1.0-prealpha.13 (GraceUI 0.2.179, no other graphics mod): the menu open 0.10 ms in 99 of 100 (63,920 frames, 14 of them over 0.80, the worst 1.66), all panels 0.08 (84,180 frames, none over 1.00, the worst 0.38); the mods' own drawing in it 0.02; the game at 59.9 frames a second with the menu closed and 60.0 with it open. Before: 0.09 to 0.11 ms, menu and panels mixed (six runs of a test build, 0.2.33, WHY§566) | The same beside frame generation, whose second swap chain 0.2.180's figures keep apart (D490). 1.5 ms on a Deck. The GPU's part (0.2 ms, §8) is measured nowhere |
| U5 | The local server holds | Without: the server suite, fuzzers, and an independent review after each stretch of changes, the last ones of 0.2.204 (D551, D552), of the mouse on a list (D549, D550, mended in 0.2.205, D553) and of taps on a page of goods (D556, 0.2.206; both 2027-01-02), their findings mended | The suite and a review on the release candidate |
| U6 | The two views agree | Without: one golden for both, with nothing published and with data (D333, D336), over EldenNet's pages too (D334); since G53 they look alike as well | The same on the release candidate |
| U7 | Every word legible | Without: contrast checked from the token file, in both themes. In the game: the menu in HDR10 (D485) | A Deck's screen; HDR off and on in the game itself with 0.2.173 or later |
| U8 | Nothing personal leaves | Without: the scrubs of the log and the report, and their fuzzers; the spike report's own scan of a run's files (D337). In the game: the owner's logs that came back, read by eye | The same scan over a packed log of the release candidate |
| U9 | A GraceUI that does not fit says so | Stand-in: another version, two copies, a half-copied folder, a folder without fonts (D484); EldenNet's launcher puts an older or damaged one right. In the game: a folder without fonts, which said too little then | The three others in the game, once |

## What an evening of play gives by itself

From GraceUI 0.2.179 on `graceui.log` (in `Game\GraceUI\user\`, and in the file EldenNet's System › Logs packs) says what
GraceUI cost the game's frames, after 1, 3, 5 and 10 minutes, then every 10, and once more as the game's window closes.
Every line counts from the first frame on, so the last ones are the evening's:

```
frame times in 3600 s: the start: 4 frames, 212.40 ms worst
frame times in 3600 s: the menu open: 25810 frames, 0.21 ms median, 0.52 p99, 1.90 worst, 11 over 0.80; the driver 0.12 p99
frame times in 3600 s: panels alone: 180230 frames, 0.05 ms median, 0.11 p99, 1.10 worst, 1 over 1.00; the driver 0.06 p99
frame times in 3600 s: neither: 9120 frames, 0.01 ms median, 0.02 p99, 0.30 worst
frame times in 3600 s: the menu's openings: 14, 0.90 ms worst in their first 5 frames
frame times in 3600 s: the mods' own drawing: 180230 frames, 0.01 ms median, 0.03 p99, 0.40 worst
frame times in 3600 s: the game: 59.8 frames a second with the menu closed, 59.7 with it open
```

(The numbers above are invented.) **The menu open** and **panels alone** are U4's two halves: the criterion holds where
`p99` is at most the number after `over`. A time is GraceUI's own work on the thread that shows the game's frame, a mod's
own callbacks included; what the graphics driver took for GraceUI's part stands beside it. A `p99` or a median is told at
most a sixteenth too high, never too low; the frames over the budget and the worst are exact. **The start** is GraceUI
making its renderer and faces, before anything is shown. The last line leaves out pauses of a tenth of a second and more;
it is a hint alone, since a menu is opened in calmer places than the game is played in. With a frame generator its frames
count too.

## What each side can do next

- **The owner's PC**, in the clean copy of the game (EldenNet's O272): play as usual, open the menu now and then, and send
  the packed logs. That answers U4, and U8's scan runs over the same file.
- **Testers** (from the first public build): a pad, Proton, a Steam Deck, Windows 10, other overlays.
- **Without either**: the suites, a review of what changed since the last, and the goldens, on the release candidate; and
  that a release built from one commit on two machines is the same, byte for byte (D489; so it was for 0.2.179).

## The day itself

GraceUI 0.x is released inside EldenNet's package, by EldenNet's list (`docs/ops/release-day.md` there): GraceUI's part is a
commit on `main` whose whole check passed, built by EldenNet with its pin. GraceUI's own release page, its frozen ABI 1 and
its opening to other mods come with 1.1, after EldenNet v1.0 (G18).
