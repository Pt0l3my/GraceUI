# The in-game spikes S0-E and S4: GraceUI's part (D175)

What GraceUI brings to the spike runs on the owner's PC: S0-E (GraceUI's hooks beside
EldenNet and beside another overlay, in both load orders) and S4 (input: nothing reaches the game while GraceUI's
panel holds the controls). EldenNet's spike package carries these files and its own README gives each run's launcher
command; this page says what each run is for and what to do in the game.

## What the package carries of GraceUI's

- `GraceUI\graceui.dll`: GraceUI's **test build** (the same code as a release, with read-only counters for the
  observer), with its `graceui.toml`.
- `grace-spike.dll`: the observer. In a spike run it shows the notice "GraceUI spike: recording. F9 opens the typing
  test." (from GraceUI 0.2.129: "... F9 opens the typing test, F8 the window test.") and writes `graceui-spike.jsonl`
  into the run's folder (the launcher names it in `ELDENNET_SPIKE_DIR`,
  `%APPDATA%\EldenNet\spikes\<run>`). Outside a spike run it does nothing. Its report holds numbers and fixed words
  only: no path, no name, nothing you type (only how many characters).
- `grace-standin.dll`: a stand-in for another overlay, of our own, that counts the game's frames on their way to the
  screen. It is never part of a release.

Neither reads the game's memory or calls the game's code. EldenNet makes no call into the game in these runs: its
banner, EldenNet's own and not GraceUI's, says "EldenNet test run: it makes no call into the game", in the normal tone,
whatever stopped its reading (from EldenNet's spike package after 0.1.0-spikes.6; the reason is in its log).

## The runs, in order

Each run stands alone: stop after any of them and send what you have.

### A1 to A4: S0-E with EldenNet (about 4 minutes each)

| Run | GraceUI loaded | Injected |
|---|---|---|
| A1 | by the launcher, before EldenNet | early (`suspended`) |
| A2 | by the launcher, before EldenNet | late (`window`) |
| A3 | by EldenNet itself, after the window | early (`suspended`) |
| A4 | by EldenNet itself, after the window | late (`window`) |

In the game:

1. At the title screen, check that GraceUI's notice "GraceUI spike: recording" and EldenNet's banner both show.
2. Load a save.
3. Press F5: GraceUI's menu opens. Look round it for a few seconds, then leave it open, without touching anything, for
   20 seconds (GraceUI 0.2.117 and later measure its frames' cost while it is open, U4), and press F5 again to close
   it.
4. Press F11: EldenNet's view opens. Leave it open, without touching anything, for 20 seconds (GraceUI 0.2.119 and
   later measure the cost of mods' panels with the menu closed, U4), then press F11 again to close it.
5. If the Steam overlay shows in this game (Shift+Tab), open it and close it again, and note whether GraceUI's notice
   is still drawn afterwards.
6. Play for two minutes, then quit from the game's own menu.
7. In A1 only, and only if your display has HDR (Windows' HDR switched on): before you quit, open the game's display
   settings, turn its HDR option on, and return to the game. Press F5 and look at the menu for a few seconds: is it
   as easy to read as before, neither glaring nor washed out? Close it, turn the game's HDR option off again, and
   quit. GraceUI's log and the report then say which buffer format the game uses with HDR on and off (D322).

### A0: S0-E with GraceUI alone (about 4 minutes)

GraceUI, the observer and the stand-in, without EldenNet, injected early. The same steps, without F11. This tells a
fault of GraceUI's own from one that comes only with EldenNet beside it.

### B: S4, input (about 10 minutes)

With EldenNet, injected early.

1. Load a save and stand somewhere safe, away from enemies.
2. Press F9: the typing test opens in the middle of the screen and takes the keyboard and the pad. The mouse stays
   the game's, as it does while EldenNet's chat box is open, so moving it turns the camera.
3. For 60 seconds, type anything (W, A, S and D among it, and some held down). What you type
   shows in the test's own field (GraceUI 0.2.1 and later), on screen only: the report counts it and never keeps it.
   The test closes by itself after 60 seconds; holding Esc for a second stops it early.
4. Note whether the Tarnished moved or the camera turned at any time while the test was open.
5. Hold W so the Tarnished walks, press F5 while still holding it, let W go, then press F5 again: the Tarnished must
   stand still once the menu is open, and must not start walking again when it closes.
6. If you have a pad: open GraceUI's menu with F5, then press B twice (the first goes back to the list on the left, the
   second closes the menu): the Tarnished must not dodge or roll.
7. Once: in GraceUI's menu, on the Menu page, set Menu size to 1.50, close the menu and open it again. Then set
   it back to 1.25, its default (or press R on it).
8. The ways out (GraceUI 0.2.118 and later count each, U3). Open GraceUI's menu with F5 and close it with F5. Open it
   and press Esc twice (the first goes back to the list on the left, the second closes it). Open it, Alt+Tab to another
   window and back: the menu must still be open where it was (skip this on a Steam Deck); close it with F5. Then press
   F9 for the typing test and press F5 twice quickly: the first only says the test has the controls, the second ends
   the test, and the menu does not open. Press F9 again and hold Esc for a second: the test ends again. Throughout, the
   Tarnished must not move, dodge or open the game's own menu.
9. The window test (GraceUI 0.2.129 and later, G46). Press F8: GraceUI's menu opens with the observer's window in front
   of it. With the mouse, drag the window's title bar to move it, drag its bottom-right corner to make it larger, press
   its "Press me" button, and close it with the X at its top right. Press F8 again: it opens where you left it; close
   it with Esc. On GraceUI › Menu, set **Layout in game** to Windowed: the menu sits in a frame of its own with the game
   around it. Press F8: the window opens inside that frame. Drag the window, and the menu's frame by its "GraceUI" title
   bar, then close the window with Esc, set Layout in game back to Full screen and close the menu with F5. Throughout,
   the camera must not turn and the Tarnished must not move.
   If you have a pad: press F8, hold View and press RB: the focus goes to the menu (the d-pad moves through its rows),
   and View with RB again gives it back to the window. Then turn **Pad pointer** on (GraceUI › Menu), press F8, move
   the pointer onto the window's button with the left stick and press A: its count goes up. Close the window by its X
   (the pointer and A) or Esc, and turn Pad pointer off again.
10. Quit from the game's own menu.

If you have them, the Steam floating keyboard and Proton are rows of their own: tell us what happened.

### C: GraceUI's folder, half-copied (U9; about 3 minutes; if you like)

With any run's launch (A1's will do), after the others, as GraceUI 0.2.114 and later check their own folder (D335).

1. In the package's `GraceUI` folder, rename `NOTICE.txt` to `NOTICE.old`.
2. Start the run. At the title screen GraceUI's own notice must say "GraceUI's folder is damaged or half-copied:
   NOTICE.txt does not match its graceui.toml, so GraceUI does not use it. Install GraceUI again." (it names the file
   by its name in the folder, never a path).
3. Load a save, press F5 and open GraceUI › Compatibility: the folder's line must say failed, with the same words, and
   EldenNet's line its ABI minor and the GraceUI it asks for. Close the menu and quit.
4. Rename `NOTICE.old` back to `NOTICE.txt`. Start the run once more: no notice about the folder, and the folder's line
   says passed.

## After the runs

Send the files in `%APPDATA%\EldenNet\spikes\` as EldenNet's README says, with your answers to:

- Did the Tarnished stay still during the typing test (run B)? (yes or no; the camera may turn if you moved the mouse)
- If the Steam overlay showed: was GraceUI still drawing after it closed? (yes or no)
- If you did A1's HDR step: did the menu read well with the game's HDR on? (yes or no)
- If you did run C: did the notice and the Compatibility page say what step 2 and step 3 say? (yes or no)
- If you did run B's window test with a pad: did View with RB move the focus, and did the pad's pointer press the
  window's button? (yes or no)

We read the reports with `python3 -I tools/grace-spike/report.py <the spikes folder> --by-hand movement=yes` (and
`steam_overlay=`, `steam_keyboard=`, `proton=`, `hdr_menu=`, `folder_notice=`, `window_pad=` as you answer). Every run's
files are also scanned for anything personal (U8; `nothing_personal`): a path, a user's folder, an e-mail address, a
SteamID, a key or a network address (IPv4 or IPv6, D346) that is not loopback's, in the report, `graceui-log.txt` or
`graceui-faults.txt`, fails the run, named by its kind, file and line and never by its text; a run with no
`graceui-log.txt` beside it leaves the rule unmeasured, never incomplete. With the menu open in step 3 (GraceUI 0.2.117
and later, D338), `menu_cost` judges GraceUI's own work on the present thread at p99 over the frames that drew the menu,
once 300 have: within 800 us, or 1500 us on a Steam Deck (U4); a run whose menu was open too briefly leaves it
unmeasured, never incomplete. With EldenNet's view open in step 4, or the typing test in run B (GraceUI 0.2.119 and
later, D340), `panel_cost` judges GraceUI's own work at p99 over the frames that drew a mod's panel with the menu
closed, once 300 have: within 1000 us, all panels together (U4). Every opening of the menu in any run (GraceUI 0.2.121
and later, D342) is judged by `menu_opening`: GraceUI's own work at its worst over the first five frames of each, within
1.5 times the menu's budget (1200 us, or 2250 us on a Steam Deck; §8's first frame after F5); a reopen while the menu
still fades out counts as an opening (D346). Run B's step 8 (GraceUI 0.2.118 and later, D339) is judged by `exit_paths`
from the closes the test build counts for each holder by its way out: the menu closed by its key and by Esc, an Alt+Tab
that ended its hold while it stayed open, the typing test ended twice by the player's exit, and no press, character,
mouse or raw input of theirs reaching the game (D346); a run without the step, or without the Alt+Tab away from a Steam
Deck, leaves it unmeasured, never incomplete. Run B's step 9 (GraceUI 0.2.129 and later, G46) is judged by `window_test`
from the observer's `window` line, one for each time its window closed: it passes once the window has been moved,
resized, its button pressed and closed by its X or Esc, and fails if a press, character, mouse or raw input reached the
game while it was open or if it was ever seen outside GraceUI's area; a test build with windows and no window test
leaves the run incomplete, and one before 0.2.129 leaves the rule unmeasured, never incomplete. `window_windowed` (the
window open in the windowed menu) and `window_pad` (your answer) are rows "if you have one". A run passes when every
rule it needs passes, is incomplete when one is not measured, and fails otherwise; a row "if you have one" never makes a
run incomplete. Until EldenNet's recording can measure movement (once EldenNet's start is ready, S10.1.m; R1 is retired,
O106), the movement row is your answer. Since GraceUI 0.2.24 (D220) each state line also says how far GraceUI's start
got (`init_step`), and a run whose hooks never went in names that step in its hooks row. Since GraceUI 0.2.27 (D230)
each state line also says how far GraceUI's first frames got (`frame_step`, 1 to 11: a Present through GraceUI's detour,
the swap chain bound, the queue found, the atlas asked, baked, the renderer's objects made, Dear ImGui's backends begun,
the atlas's upload submitted, the atlas on the GPU, GraceUI's first frame submitted, the game's Present returned after
it), the observer writes a state line at once whenever that step changes, and a run that drew nothing names the step in
its drawing row. The observer also copies GraceUI's own log lines into `graceui-log.txt` beside the report, never into
it (the report keeps to numbers and its own words): it is GraceUI's text, with no path and no name in it, so read it
before you send it if you like. To place a crash more closely, set `GRACE_SPIKE_STATE_MS=200` in the run's environment
(200 to 60000 ms between state lines; 5000 by default). Since GraceUI 0.2.28 (D231) the observer also records faults,
never handling one: a `fault` line in the report for each access violation, illegal instruction, the heap's corruption
or the like, with the faulting thread's frames as fixed words and offsets, and `graceui-faults.txt` beside it with the
modules' file names; a run that fell has its last fault there. The game's own routine faults show up too, once each:
`report.py` lists them and judges none.

Since GraceUI 0.2.32 (D235) a test build guards its own heap blocks: every block graceui.dll's own code makes has
guard bytes before and after it and is kept a while after its free, and each is checked when freed, when it leaves
that quarantine, and every 5 s on GraceUI's thread (`GRACEUI_TEST_HEAP_CHECK_MS`, 100 to 600000, changes it). Each
state line carries the guard's counts (`heap`: live blocks, their bytes, blocks kept after their free, damaged blocks,
whole checks, breaches; `heap_breach`). A breach ends the run with `0xE0475548`, the guard's own code (Wine shows a
fail-fast's code instead): its `fault` line carries `heap_guard`, the breach (`before_start`, `past_end`,
`after_free`, `freed_twice` or `not_ours`), the block's size and number, and `made_at`, the code that made the block,
as offsets; the frames above it say where the breach was found. An offset in graceui.dll is placed with the build's
own `graceui.pdb` (`llvm-symbolizer --obj=graceui.dll --relative-address 0x5161`): keep the PDB of the build you ship.
A quit's crash with no `heap_guard` line means no block of GraceUI's own was found damaged. The guard slows GraceUI's
warm-up a little (each block costs a few times malloc's time); `GRACEUI_TEST_HEAP_GUARD=off` in the run's environment
turns it off.

Since GraceUI 0.2.34 (D238) each state line also carries `window_focus`: whether the game's window is the foreground
window, its thread's active window and the keyboard's focus at that moment, then its focus messages so far (gained,
lost, the game activated, deactivated); and `free_downs`: the presses that reached the game while no one held input,
as DirectInput read them (keys, buttons) and as window messages (keys, buttons). `report.py` lists the state lines on
which the window was not in front or had no focus, and the counts. If a press did not register, note roughly when: a
state line near it says whether the window was in front and whether the game read the press. Also since 0.2.34
(D239): `stall_max_us` and `stalls_over`, each input detour's longest call and its calls over 2 ms and 8 ms;
`poll_gaps`, the longest gaps between the game's DirectInput reads of the keyboard and of the mouse and the gaps over
100 ms (a press shorter than such a gap can be lost; loading screens make long gaps too); `guard_in_detour_us`; and
`heap_check_us`, the heap guard's last and longest whole check.

Since GraceUI 0.2.99 (D322) each state line also names the back buffer's format (`buffer_format`, DXGI's number), the
display's colour space as Windows reports it (`display`), and the path GraceUI draws by (`hdr`: direct, scRGB or
HDR10, D321), and the observer writes a line at once whenever the format or the path changes. The report's `buffers`
row lists them in order, judging nothing; GraceUI's log names the format at the first Present and after each
ResizeBuffers.

## What the runs answer of GraceUI's success criteria

DESIGN §1.4's criteria that only the game can answer, and where each stands with these runs (the others are answered
in CI: U1 by EldenNet's goldens, U5 by the server suite, U6 by the structure goldens, U7 by the contrast check).

| Criterion | Answered by | Still needs |
|---|---|---|
| U2, no input leak | Run B: the typing test's counts, the W held across F5, B twice on a pad, the window test's counts (`window_test`); `free_downs` on every state line | Proton and the Steam Deck, as rows of their own |
| U3, every exit path closes cleanly | `exit_paths` (D339): run B's step 8, each holder's closes counted by its way out (the menu by its key, by Esc and at an Alt+Tab; the typing test by the player's exit, both forms); run B's B twice; the harness's close matrix under Wine (D240) | A modal's ways out, and Alt+Tab with a mod's panel holding, in game |
| U4, frame cost | `menu_cost` (D338): with the menu open (step 3 of A0 to A4), GraceUI's own work at p99 over the frames that drew it, within 800 us, or 1500 us on a Steam Deck; `panel_cost` (D340): with the menu closed and a mod's panel drawn (EldenNet's view in step 4, the typing test in run B), within 1000 us; every state line's `own_p99_us` over all frames, recorded | The same at 1440p and on a Steam Deck; EldenNet's own panel time on its thread, within its C3 (EldenNet's to measure) |
| U7, legible | A1's HDR step, by hand (`hdr_menu`) | The same on a Steam Deck's screen |
| U8, nothing personal leaves | `nothing_personal` on every run | The browser view's titles and URLs with EldenNet's pages, which EldenNet's own checks read |
| U9, a mismatched GraceUI is explained | Run C, the half-copied folder; the harness's ABI, copies and folder scenarios | A patch dropped over the bundled copy and an older copy, with EldenNet's launcher (D88) |

