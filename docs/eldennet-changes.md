# Changes EldenNet's design needs for GraceUI

A short list for EldenNet's design (branch `design/v1-proposal`), from [GraceUI's design](DESIGN.md). EldenNet's codes
(DESIGN, ARCH, NPC, MEM, ER02) refer to its documents; "GraceUI §n", G1–G30 and D1–D136 to GraceUI's. Nothing in §1 to
§10 is changed in EldenNet yet, apart from the roster, which EldenNet's design now records (its O43 as updated, O45 and
O46; §9 item 1); §11, the framework's changes, was folded into EldenNet's design on 2026-11-15 (roadmap S7.8.c), and
where it and an earlier item disagree, §11 holds. Items marked **(G*n*)** come from that entry of GraceUI's
[DECISIONS.md](DECISIONS.md) (indexed in GraceUI §12), every one of which the owner has decided (G3 and G10 on
2026-11-07, as recommended; G10 superseded by G15 on 2026-11-08). All of it stays minimal: one overlay, GraceUI's since
G15, and read-only towards the game; EldenNet starts no new thread for the UI, while GraceUI starts its own init thread
and the server's (GraceUI D71, D81). *Later (2026-11-16): both designs were re-based on C++ (EldenNet O60, roadmap
S8.1.e), and the owner put Dear ImGui 1.93.0 and MinHook 1.3.4 in hudhook's place (EldenNet O25, GraceUI G15); the
notes of that date below say what this changes in each item that names hudhook or Rust, and GraceUI D106 to D110 hold
the rest.* *Later (2026-11-16): by G20 (a), what GraceUI §4.1, §4.2.1, §4.4 to §4.6 and §4.8 to §4.12 held, with
SP1–SP9, PV1, PV2, PV4, PV5, PV8 and D61 and the fixture states and goldens, is EldenNet's `docs/design/pages.md`
(PAGES), under the same numbers; references to them below resolve there through GraceUI's pointers. §13 lists what
G18–G20 and G29 change in EldenNet, folded the same day.*

## 1. The main UI on F5 through GraceUI

1. **DESIGN §12 and NPC §10.1**: replace "settings (F10, safe moments only)" with "the main menu (F5, GraceUI; safe
   moments and the title screen)". The menu is drawn in EldenNet's one hudhook overlay with Dear ImGui and the Grace
   theme **(G1)**, after the world surfaces and below the toasts and the banner: GraceUI's `graceui.dll` lays it out
   and tessellates it, and EldenNet's overlay copies the vertex lists into ImGui's draw list **(G10 (b))**.
   *Later (2026-11-15): G15 (a) supersedes G10 (b); the one overlay is GraceUI's own, and the menu draws in it (§11).*
   *Later (2026-11-16): that overlay is Dear ImGui 1.93.0 with its DX12 and Win32 backends and MinHook 1.3.4, in
   hudhook's place (EldenNet O25 as the owner changed it).*
2. **NPC §10.6** (the F10 panel) is superseded by GraceUI §4 (information architecture): a framework's categories,
   Home, AI, Voice, Characters, History, Behaviour, System and Tools, with Settings, Docs and Content packs at the foot
   (GraceUI D38), which replace the first proposal's flavour-named sections. Point NPC §10.6 and DESIGN §12's
   "Settings" bullet to GraceUI §4.2 and §4.5, and drop NPC §10.6's out-of-date "ambient lines" and bark-density
   rows.
3. **Settings schema** (ARCH §11.5): add `hotkeys.menu = "F5"` and remove `hotkeys.settings`, with a migration (schema
   3, or an amendment to schema 2 before v0.6, because `deny_unknown_fields` refuses unknown keys). Add
   `ui.menu.{theme, plain_text, reduce_motion, key_hints, pad_glyphs, backdrop, compact_rows, show_world,
   home_cards}`, `dashboard.{enabled = true, port = 8642}` **(G4)** and `dashboard.lan = false` **(G9)** in the
   same amendment. `ui.menu.show_unseen_types` is not needed: the owner lists every type from the start **(G5)**. The
   first proposal's `ui.menu.names` is dropped: names are plain only (GraceUI D39). *Later (2026-11-15): under D84
   these keys (and `ui.scale`) are GraceUI's own settings, in its `user\` folder; EldenNet's schema does not add them,
   and a migration moves any it already holds (§11 item 7).* *Later (2026-11-16): `deny_unknown_fields` is Rust's
   name; in C++, ARCH §11.5's strict parsing refuses unknown keys in the same way, so the reason stands.*
4. **S4** (DESIGN §16.1) adds: F5 is free in the default layout; one Grace settings page drawn in game, with its frame
   cost at 1440p and on the Deck, the atlas size, and screenshots for the owner's look review **(G1)**; buffered
   DirectInput reads; the `WM_CHAR` panic reproduced; the Steam overlay browser reaching 127.0.0.1 (a hand test,
   D30); opening a URL from the game under Proton; the ABI round trip with `graceui.dll` and the cost of copying its
   vertex lists, and a menu page of more than 65,536 vertices drawing correctly through hudhook 0.9.3's per-command
   vertex offsets **(G10 (b))**. *Later (2026-11-15): the same checks run on GraceUI's host, which draws S4's page
   itself; EldenNet's part is its panels and the connect (§11).* *Later (2026-11-16): with hudhook gone there is no
   `WM_CHAR` panic to reproduce, and S4 checks the host's surrogate pairing instead; the large page draws through the
   per-command vertex offsets of Dear ImGui's DX12 backend (GraceUI §2.9, §5.6).*
5. **The wizard** (DESIGN §11.5) becomes GraceUI's First light in v0.6 (D16); the rollback modal and F11's debug view
   stay in EldenNet's overlay. *Later (2026-11-15): they stay EldenNet's own, drawn as its panels through GraceUI's
   host (§11 item 2).*
6. **The v0.6 increment** (DESIGN §16.2): "F10 pages" becomes "the GraceUI menu on F5 (every page but Workshop)".

## 2. The bridge (a `UiPort` in the core)

1. A **player-safe projection layer** in `en-core` (GraceUI §4.8, SP1–SP9): topics built only while watched, at most
   4 Hz each, display strings formatted in the core, published with `arc-swap`. *Later (2026-11-16): in C++, through
   `std::atomic<std::shared_ptr<const T>>`.*
2. **One validating command entry point** for both views (a new bounded channel into T6; `try_send` from T3 and from
   the server). *Later (2026-11-15): EldenNet pulls its commands from GraceUI with `poll` on T6 (§11 items 4 and 7).*
   *Later (2026-11-16): in C++ a channel is a bounded queue of EldenNet's own, and `try_send` its non-blocking push
   (ARCH §1.3).*
3. A **settings description export** from EldenNet's own settings types: key, type, default, bounds, unit, choices,
   label, help (ending with the default in words), synonyms, home, effect timing, availability, locked (GraceUI §6.9,
   D8). Each `home` is one of GraceUI §4.5's page ids (`ai.models`, `voice.text`, `characters.types`,
   `history.memories`, `behaviour.conversation`, `behaviour.speaking`, `behaviour.awareness`, `behaviour.reactions`,
   `behaviour.pacing`, `settings.general`, `settings.hotkeys`, `settings.menu`, `settings.browser`,
   `settings.developer`, and `home` for Home's own key).
4. New views: a bounded **decision ring** (256 admission results with the refusing rule, topic `monitor.decisions`),
   a bounded **event tap** on Augur's bus (500, topic `monitor.events`),
   the **model call log** as a projection, a session-only **Pause AI** command (D15), a **subtitle preview** command.
   For GraceUI's framework categories (GraceUI §6.5): projections `selftest` (the self-test's state and figures),
   `usage` (this session's calls, tokens and own-initiative calls against the bound), `shortlived` (perceived TTL
   events with time left), `errors` (the last 20 failures in words, scrubbed), `memories` (met NPCs per journey) and
   `conversation/<id>` (displayed lines); `tidings` renamed `world`; the diagnostics view split into
   `system.status`, `system.performance`, `traces` and `content`; `health` also carries the prepared-line pools'
   state, and `named` each met persona's quest-business readiness word (none for unmet personas, SP5). `kinds`
   carries near-now counts of perceived characters only (SP7): a hidden character, a boss before its bar or an
   unannounced invader changes no count. For Characters › Playthrough, a `playthrough` projection (§9 item 4 below)
   **(G8)**.
5. **Crate rules** (ARCH §2.3): `en-core` may depend on `grace-protocol`; `en-overlay` on `grace-abi` and
   `grace-host` (which takes `imgui` only through `hudhook::imgui`, as O25 requires); `eldennet` on `grace-serve`. No
   EldenNet crate links `grace-view` or `grace-draw`: they are inside `graceui.dll`. `cargo deny` allows GraceUI's git
   source, pinned by tag and commit **(G2)**. *Later (2026-11-15), G15 (a): `en-overlay` links `grace-abi` through
   `graceui-sys`, and `grace-draw` and `grace-view` for its panels; no EldenNet crate links `grace-host` or
   `grace-serve` (§11 items 1, 2 and 7).* *Later (2026-11-16): crates are C++ modules of the same names (GraceUI D106);
   EldenNet fetches GraceUI's consumer modules at configure time, pinned by tag, commit and SHA-256 and listed in its
   `THIRD_PARTY.md`, which its dependency check allows in place of `cargo deny`; `grace-host` compiles Dear ImGui's
   backends and MinHook itself, so `hudhook::imgui` lapses (EldenNet O25 as changed).*
6. **The scheduler**: while the menu is open, lines addressed to the Tarnished wait as they do while the chat box is
   open; barks and NPC-to-NPC lines continue (D34).
7. **A `seen` bit on stored events** (MEM's `events` table): set when the Tarnished perceived the event, by the live
   tap's SP7 rule, so History › Events can list a journey's record without the events the player never saw. The event
   log's retention is unchanged. If EldenNet declines it, History › Events shows only this session's tap.
8. **A read-only, paged `history.page` query** over a journey's events and conversations (100 rows a page, journeys
   of the loaded playthrough only, refused at the title screen), built in the projection layer with SP2, SP3 and
   SP7 applied, on T6 and never on the present thread (GraceUI §6.6).
9. **The bridge in process** **(G2)**: the core encodes each watched topic's revision once as a bridge frame
   (GraceUI §6.3, UTF-8 JSON) and gives the same bytes to the server and, through `grace-host`, to `graceui.dll`'s
   `ingest` on T6; it drains a bounded command ring (32 frames of at most 16 KiB) that `graceui.dll` fills from T3
   without blocking. Budget: encoding and parsing ≤ 0.5 ms each for the largest payload (GraceUI §8). *Later
   (2026-11-15): the frames cross with `publish`, once for both views, and commands come back through `poll`
   (GraceUI §2.9, D55 as amended).*

## 3. The local server (always on, G4)

*Later (2026-11-15): under G17 (a) GraceUI runs the server (D81), so item 1's tasks on EldenNet's Net runtime and item
7's serving fall away, and `devices.toml` (item 8) lives in GraceUI's user folder (D84); the rules themselves stand,
in GraceUI. §11 item 7 lists what EldenNet keeps.* *Later (2026-11-16): `grace-serve` is our own small C++ server, on
two threads of GraceUI's own (G30, decided by the owner that day, as recommended; GraceUI §7.6), and the rules stand,
with more of them for its own code (GraceUI §7.2 items 19 to 25).* *Later (2026-11-16): G29 (a), decided that day:
`grace-serve` is also one library for hosts outside the game, under the same rules, and EldenNet's launcher serves the
dashboard off game through it (§13 item 4).*

1. `grace-serve` runs as tasks on the Net runtime (T7–T8) from the end of init's gate and safety steps to exit, at the
   title screen and after a later L1 trip, never when the gate or the safety step fails (an unknown build or
   anti-cheat), and stopped by T10's anti-cheat re-check (ARCH channel C14). ARCH §1.2 starts T7–T8 at Ready, so they
   start earlier for the server alone, which makes no model request (C4). "No other thread is created" still holds.
   ARCH §1.4's "An L1 session never opens a database or a socket" becomes "never opens a database, and opens the
   dashboard's socket only once the gate and safety steps pass". `dashboard.enabled = false` means no socket.
2. **C4 wording** (DESIGN §1.3): serving 127.0.0.1 is not a model request; the dashboard keeps serving while EldenNet
   is dormant, with live views paused.
3. **Privacy** (DESIGN §14): the server's session cookie (and G9's device cookies) never reaches a log, a report or
   a recording; request lines are logged without fragments or query strings; PV1–PV8 join the bug-report scan's
   rules, and with `dashboard.lan` (G9) the scrub also covers the PC's network addresses and the paired devices'
   names (GraceUI PV5). The paired devices live in `devices.toml`, never in `settings.toml`, so Copy settings, the
   report's settings part and recordings never carry them.
4. **F11** gains "Copy dashboard address" and "Open in browser" from v0.2 **(G4)**.
5. **The launcher's first screen** (DESIGN §3.2) names the dashboard's address, reading the port from
   `settings.toml` **(G4)**.
6. **Keys bound to their address** (GraceUI D61): a `providers.update` that changes a provider's base URL or kind
   clears its key and extra header values, from either view.
7. **Only listed files**: `grace-serve` serves `GraceUI\web\` as `graceui.toml` lists it, read and checked once at
   start, and a plain notice page built into EldenNet when the folder is missing or fails its check (GraceUI §2.9)
   **(G2)**.
8. **Other devices on the home network** **(G9)**: `dashboard.lan` (off by default); when on, the server also binds
   the PC's private network addresses only, a device must enter a six-digit pairing code shown in game (two minutes,
   one use, void after five wrong tries), and paired devices are kept as hashed device cookies, with their names and
   pairing dates, in a file of their own in EldenNet's config folder (`devices.toml`, never `settings.toml`) until
   forgotten; add `devices.toml` to the config-folder row of DESIGN §11.4. The network listener accepts only device
   cookies and never sets or accepts the session cookie; a loopback Host on it gets 421; "this PC's browser", from which
   `dashboard.forget_device` and `dashboard.disconnect` are allowed, means a connection on the loopback listener, and
   `dashboard.pair` works in game only. Paired devices are refused `secrets.set`, `secrets.clear` and
   `providers.update`; loopback use never needs a code (GraceUI §7.2 items 3, 5 and 16, D66).

## 4. The overlay (en-overlay)

*Later (2026-11-15): under G15 (a) the overlay is GraceUI's. Items 1 to 3 and 5 move to GraceUI's host, item 7's host
kit falls away (EldenNet connects through `GraceUI_RequestApi` instead), and items 4 and 6 become GraceUI's own rules
(D29, D76); §11 lists what EldenNet keeps.* *Later (2026-11-16): hudhook gave way to Dear ImGui 1.93.0's DX12 and
Win32 backends and MinHook 1.3.4 in GraceUI's host (EldenNet O25 as changed). Item 1's reason, hudhook's panic on a
lone surrogate, lapses with it, and the host still pairs surrogates for its holders (GraceUI §5.6); item 7's "hudhook's
initialisation" is the host's own, and the panics of items 6 and 7 are exceptions caught at the boundary (GraceUI §2.9,
D110).*

1. **`WM_CHAR` fix, before v0.2** (it affects the chat box too): hudhook 0.9.3 panics on a lone surrogate. Take
   `WM_CHAR` and `WM_UNICHAR` in `before_wnd_proc`, pair surrogates, pass the characters to `graceui.dll` in `frame`'s
   input, and to ImGui for the chat box.
2. **Pad input**: pass XInput state to `graceui.dll` while the menu holds input.
3. **IME**: position the OS composition window, through IMM, at the caret rectangle `graceui.dll` reports.
4. **Atlas**: rebuild on a scale change only while the menu is closed, at most four times a session, logged (D29).
5. **Capture**: one close routine shared with the chat box; neutralise buffered DirectInput reads; confine the OS
   cursor and restore its previous clip; never force the OS cursor's visibility; a lost-keys fallback that logs where
   focus was; log the present layers recognised at startup, by module name.
6. **Menu fault isolation**: a panic, an error code or a failed vertex check from `graceui.dll` turns off the menu
   alone for the session.
7. **`grace-host`** (GraceUI §2.9) **(G2, G10 (b))**: on T1, after the settings step and before T1 installs the
   overlay's hooks (add this step to ARCH §1.4's sequence), find `GraceUI\` beside `eldenring.exe`, check
   `graceui.toml`, load `graceui.dll` by full path with only the DLL-folder and System32 search flags, call
   `graceui_entry(1)` and `init`, and never unload it. In hudhook's initialisation, bake GraceUI's faces (at most ten,
   from its `fonts\`) into the one atlas and upload its two textures once. On T3, call `frame`, check its vertex list
   (counts, indices, clip rectangles, texture ids) and copy it into ImGui's draw list; pass input, the IME caret and the
   cursor shape; hand its requests (close, clipboard after a click, open the dashboard's own address) to `en-overlay`'s
   own code (§8 item 4). If the handshake has not finished when hudhook initialises, the menu stays off for the session
   rather than rebuilding the atlas. `GraceHost`'s `send` and `log` each start with `ffi_guard` and are covered by R3's
   grep (run over `grace-host` at the pinned tag); calls into `graceui.dll` rely on its own caught panics and error
   codes, and a tripped flag stops further calls.

## 5. Criteria and presentation

1. **C3** (DESIGN §1.3): menu open ≤ 0.8 ms p99 on the present thread at 1440p and ≤ 1.5 ms on the Deck; menu
   closed adds nothing.
2. **Input-leak tests** (the "no input leaks" exit check from v0.2, DESIGN §16.2, and the matrix's input-leak axis,
   ARCH §12.4) cover F5, Esc and B and every exit path of GraceUI §5.1.
3. **A server criterion**: GraceUI's security suite passes with zero failures (GraceUI U5).
4. **Fades** (DESIGN §12): the menu has its own timings (120 ms in, 200 ms out, 0 ms on danger; D24).
5. **Type minimum** (NPC §10.7): the 16 px minimum applies to prose and in-world surfaces; the menu's UI text is 15 px
   and its eyebrows 12 (D23).
6. **Warning colour** (NPC §10.1): proposed `#DB9550` for toasts too, always with an icon, because `#D2A24C` is as
   light as the gold (D25).
7. **Deck scale (G6, decided by the owner)**: the first run on a Steam Deck writes `ui.scale = 1.35`. *Later
   (2026-11-15): `ui.scale` is GraceUI's setting (D84), and EldenNet's text follows it through the host's
   display-changed event.*

## 6. Compatibility matrix (ARCH §12.4)

Add to "Other mods", each run with the menu open and closed and the dashboard on and off:

| Entry | Expected |
|---|---|
| ReShade, with and without its own overlay open | The menu draws and takes input; no input reaches ReShade's overlay while the menu holds it; any conflict documented |
| RTSS / MSI Afterburner on-screen display | The menu draws; any conflict documented (the practice tool lists RTSS as unsupported, ER02 §7.1) |
| A frame-generation or upscaler mod (DLSS or FSR frame generation) | The menu is not dropped or blacked out on generated frames (Magelight's field reports, ML §5 A); otherwise documented, with capture released after 2 s without a render |
| Driver-level frame generation (NVIDIA Smooth Motion, AMD Fluid Motion Frames) | As above |
| Another hudhook-based overlay (for example the practice tool) | Two MinHook copies in one process (ER02 §7.1): GraceUI detects the module, logs it and documents the pair as incompatible (D86) |
| Discord, Xbox Game Bar and NVIDIA app overlays | No input leak, no lost capture |
| The Steam overlay (already listed) | Shift+Tab with the menu open releases capture cleanly; the hand test of D30 |
| GraceUI missing, half-copied, older or newer than the one EldenNet came with, or for another ABI or protocol major | EldenNet's launcher installs or explains; in the process, GraceUI §2.9's rows (D88) |
| `graceui.dll` listed as a native by another loader | Nothing starts until a mod asks; then the same module serves every consumer |

*Later (2026-11-15):* §11 item 12 adds the framework's rows (another consumer, GraceUI without EldenNet, two copies,
an older major in and out of its window, another hooking overlay, a second world-state provider).

And: Proton × the menu × IME × the Steam keyboard; the Deck in game mode (menu only) and desktop mode (the dashboard
too); HDR × the menu (the ceiling and the opaque backdrop, D26); a non-ASCII install folder and Windows user name;
binding 127.0.0.1 raises no firewall prompt on Windows, and binding the network address raises one, once, when the
player switches `dashboard.lan` on (G9).

## 7. Small fixes found on the way

1. ARCH §11.5's example sets `greet_npc = false` under `[allow."card:vulgar_militia"]`, but `greet_npc` is a reaction
   id; the allowance keys are `npc_to_npc` and `reactions = { greet_npc = false }` (IA §12.1).
2. DESIGN §7.6's page lists every type and every persona slot, met or not; the owner kept that (G5, G8), each
   shown by its general profile only, and widened it to every named NPC and named boss with a bio (EldenNet O43 as
   updated; D67; §9 below).
3. DESIGN §7.6's page line ("named slots first, then kinds and their types") gains each kind's own row ahead of its
   slots or types, the `named` kind's included (`[allow."named"]`, also `merchant` and `summon`), so every inherited
   source an allowance names has a row of its own to open (GraceUI §4.6.4). G8's answer does not change this.
4. Record in EldenNet's `docs/DECISIONS.md` (indexed in its DESIGN §19), when EldenNet takes these changes up: G1, G2,
   G4–G6, G8, G9 and G10 as decided by the owner (2026-11-07), in the owner's words as GraceUI's DECISIONS.md gives
   them (G10: "approved", (b)). G3 (the browser app's framework:
   Preact, "yes") and G7 (the WIP tag) are GraceUI's alone and change nothing in EldenNet. *Later (2026-11-15):* also
   G15–G17 (2026-11-08; G10 superseded) and the map's G21–G27; EldenNet's O25 already records G15.

## 8. GraceUI as its own mod (G2)

1. **Install layout** (DESIGN §11.4): add `<game>\Game\GraceUI\` (GraceUI's folder: `graceui.dll`, `graceui.toml`,
   `web\`, `fonts\`), which EldenNet reads and never writes. *Later (2026-11-15): GraceUI writes its own `user\` there
   (D84), and EldenNet's launcher installs the folder where none or an older one is (D83).*
2. **Release** (DESIGN §16; ARCH §6.10): each EldenNet release zip carries the `GraceUI` folder of the GraceUI release
   current at its release date, byte for byte; the release job checks it against GraceUI's published `graceui.toml`
   and runs the handshake; the release notes name its version; a build constant records it, for the "older than the
   one this EldenNet came with" notice (GraceUI §2.7, D53).
3. **Failure contract** (DESIGN §2.7): add GraceUI §2.9's rows (GraceUI missing, mixed or for another EldenNet: the
   menu off with a notice), with EldenNet's own surfaces unaffected. *Later (2026-11-15): replaced by D88 (§11 item
   13): EldenNet's surfaces draw through GraceUI, so a failed connect leaves EldenNet headless.*
4. **Safety rules** (DESIGN §2.6) *(Later, 2026-11-15: under G15 (a) R12 becomes "EldenNet hooks nothing", and
   `grace-host`'s `unsafe` is GraceUI's own, inside `graceui.dll`; EldenNet's R9 list keeps only its consumer glue; §11
   items 1 and 4)*: R12 unchanged, since `graceui.dll` hooks nothing; R3 for `GraceHost`'s `send` and `log`; R14, it is
   never unloaded. **R9 and ARCH §2.4**: `grace-host` needs `unsafe` in the game process (loading the DLL by full path,
   `GetProcAddress`, calls through `GraceUiApi`'s pointers, slices over borrowed vertex buffers, the `extern "C"`
   `GraceHost` callbacks, writes into ImGui's draw list), and so does `graceui::abi`. R9's in-process list gains
   `grace_host::{abi, draw}` and `graceui::abi`; `grace-host` takes `en-overlay`'s row of ARCH §2.4
   (`#![deny(unsafe_code)]`, `#[allow]` only on those two modules, the same lint list and the eject path's
   `disallowed_methods`); the IME, cursor-clip, clipboard and open-address calls go in EldenNet's existing allowed
   modules (`en-overlay::hooks` or `en-gal::sys`; the IME, the cursor clip and opening the address are new there, §3
   item 4 and §4 items 3, 5 and 7), and ARCH §2.4's last column gains them, so `grace-host` needs no third one; and
   EldenNet's clippy-win job, its "`unsafe` outside the allowed modules" grep and R12's backstop greps (the eject path,
   `use hudhook::*`) run over `grace-host` at the pinned tag, since it is the second crate in the process that depends
   on hudhook. *Later (2026-11-16): in C++, `unsafe` and its lints become the CI check that confines raw addresses,
   `reinterpret_cast` and hook code to named files (ARCH §2.4), with `clang-tidy` for clippy; GraceUI's own are its
   DLL's `abi` files and `grace-host`'s `abi`, `hooks` and `draw` files, checked in GraceUI's CI (D110), and the
   eject-path and `use hudhook::*` greps lapse with hudhook (EldenNet O25 as changed).*
5. **Bug report** (DESIGN §14): names GraceUI's installed and expected versions and which file failed its check, by
   relative name only.

## 9. The roster and the Playthrough page (G5, G8)

1. **The content plan (decided by the owner, 2026-11-07; EldenNet O43 as updated, O45; O46 Open).** EldenNet v1.0 ships
   our own character profile, holding a general, stage-independent bio, for every named NPC and every named boss of the
   base game, beside the six personas and the seven kind profiles; every NPC with a profile holds a free conversation
   and keeps memories, matched to the speaker by ID (O45). The bio's structure and the DLC's timing are EldenNet O46
   (Open; recommended: one bio for every named NPC, the DLC's roster in v1.1). Stages stay a separate feature:
   Characters › Playthrough and the personas' stage tracks. The bios are generated after a game scan and research, once
   Min's engine blueprint has arrived and O46 is decided, and land in batches from EldenNet v0.5 to v1.0 (EldenNet
   DESIGN §7.8).
2. **A first-meeting field, reviewed for spoilers.** Personas have `public.summary` (NPC §3.1: ≤ 60 words, public, the
   Stranger Test). GraceUI now shows it before any meeting, so the release review confirms it holds at a first meeting
   (the earliest fixture state, before any stage). Character profiles, cards and types gain the same public field (≤ 60
   words for a character, ≤ 30 for a card or type; EldenNet O46 recommends `public.summary` ≤ 60 words in every bio,
   named as the persona's), checked by PL11 at the opening fixture state and by PL7 at every state (EldenNet NPC §4.8),
   and reviewed like shipped content: never a stage, fate, later form, reveal, quest step or relation the story
   discloses later.
3. **The roster in `named`**: every named NPC and every named boss with a shipped general profile, in name order, by the
   name the player's install gives, or `display_name_fallback` until the game shows another name, at the title screen
   too, a boss the game never shows calm before its fight marked, per entry in the index, for the "Boss" tag (D67);
   bosses and invaders without a bio only once the game names them (SP4).
4. **A `playthrough` projection** (GraceUI §6.5): for each journey of the loaded playthrough, the named NPCs met; status
   from perception only (here now; alive when last met; away, when the Tarnished came within speaking range of where
   they were last met and did not perceive them, a small new record per profiled NPC (EldenNet O45); fell, from a stored
   death event with the `seen` bit, §2 item 7); where and when last met (MEM §2.2's facts); the disposition word; the
   public line of the stage in `stage_seen` (MEM §2.2), never of a later stage; related people only if met and named by
   that stage's `public.links`; up to three notes since the last conversation, from records, with the since-line's
   comparison (MEM §12.6); the world-now line (the highest-ranked world stage that holds, SP6).
5. **Per-stage public lines**: each persona stage may carry `public.line` (≤ 25 words: what the Tarnished has seen of
   the story by that stage, in our words) and `public.links` (the related personas that line may name), linted
   against the Tarnished's lock set at that stage and reviewed like content; a stage without a line shows nothing.
   *Later (2026-11-16): EldenNet's O86.* There is no lock set: each line is reviewed when written, at its stage, and
   nothing lints it against a set of terms (EldenNet MEM §7.5; SP2 as re-cut).
6. **The prompt**: "the framework will inject correct NPC profile into the request payload prompt" (the owner, G8) is
   EldenNet DESIGN §7.8's match by profile id (O45); GraceUI shows only the public fields.
7. **Memories and conversations for every profiled NPC (O45)**: the `memories`, `journal/<id>` and `conversation/<id>`
   projections cover every NPC with a profile, keyed by its profile id; a keepsake about another NPC is projected only
   when every event it cites had the Tarnished in its audience (SP7, D68).

## 10. The map (proposal 0002; G21–G26 decided 2026-11-15)

What EldenNet must add if the owner accepts [proposal 0002](proposals/0002-map.md) as recommended. Nothing is built
before the design fold (EldenNet roadmap S7.8.c) and the map spike (S7.9.c).
*Later (2026-11-15): decided and folded.* The owner answered G21–G26 on 2026-11-15 (G27 on 2026-11-14); the map ships
in 1.1, after EldenNet v1.0 (G24 (a)), drawn in the framework's map panel (D91, under G16 (a)); GraceUI §4.13 holds the
design and D89–D98 its decisions. The items below stand with their Later notes.

1. **The map image reader** (G21 (a)): the player's own map, read from their game at run time by a route the spike
   finds (the game's memory, or its archives with keys read from the player's game and never shipped); a fit check
   against the vanilla map's size and aspect (D93); a cache in EldenNet's user folder, never uploaded, logged or
   reported (D94); masking in the core (D90): tiles that touch a reached area for the browser, and the in-game texture
   as G26 decides. If no route works, the drawn base is the map.
   **Exact in every base** (the owner, 2026-11-14; D97): the drawn base is built on the player's PC from their own
   game, its shape traced from their map image (or from the game's own map and terrain data where a map mod does not
   fit), its areas from the game's map data and its placements by the game's own conversion tables; it is cached
   locally, and no shape is shipped or committed.
   *Later (2026-11-15), from the research (proposal 0002 §14):* the reader composes the game's own tiles for the map
   pieces the player holds (the game's own masks say which variant), at each zoom level, so the base needs no masking;
   the fit check becomes a check of the tile set's structure; the run-time read of the game's archives is what the
   spike has left. *G26 decided (a), as put again:* the in-game texture is composed at start from the tiles for the
   pieces held, and composed and uploaded once more when a piece is gained (GraceUI invariant 11's one exception).
2. **World positions to map positions**: the open world's tile grid; the legacy dungeons' own frames (a conversion
   table is likely in the game's parameters, to be verified, O48); the underground and the expansion as separate
   sheets. The numbers may be read for research by a DataPiler job; EldenNet verifies them in game.
   *Later (2026-11-15):* found (EldenNet WHY§78): one transform per open-world sheet, about 20 units; the underground
   and the dungeons through the game's own conversion table, about 40; the game's area image gives the area under a
   point at 4 m (WHY§80, §82). EldenNet still verifies them in game.
3. **The sightings store** (D89): for each profiled NPC, each place and time the Tarnished perceived them, with the
   stage then; it extends §9 item 4's "where and when last met".
4. **Map overlays by world stage** (O51): a table of our own drawings keyed by the world stages that hold (a flood, a
   beacon gone dark, a city in ash), shown only where the area is reached.
5. **The `map` projection**: marks, lines, areas, labels, tooltip and detail text, timeline events; public fields only
   (SP1), names as the game shows them (SP3), no counts of anything unreached (SP5), verified flags only (SP6).
6. **Lore-note proposals** (G23 (a)): from two or more memories tied to one place or person, citing them, batched on a
   light slot under pacing, through the lock filter (SP2); kept, edited or dropped by the player; stored per
   playthrough.
   *Later (2026-11-15): G23 decided (c).* The notes are added to the map by the model itself, by the same rules; the
   player edits or removes them, a removed note is not written again from the same memories, and a setting (Lore notes
   by AI, on by default) turns it off.
   *Later (2026-11-16): EldenNet's O86.* There is no lock filter: a note is written from the player's memories, which
   hold only what each NPC could know (EldenNet MEM §3.3, §7), and SP2 as re-cut shows only what the game showed or
   EldenNet wrote from the same grounded inputs.
7. **Terrain** (G27 (a), decided 2026-11-14): the terrain's heights read from the player's install (the source to be
   found by S7.9.c: map pieces, collision or a height texture, each structure verified, O48), built once on the PC
   with the drawn base and cached; projected for the browser's 3D relief and rendered once as the in-game relief
   image; masked to what is reached.
   *Later (2026-11-15):* the relief is part of the base, so it shows only what the player's own game map shows for the
   pieces held (D90), and in game it is composed with the map's texture (D98).
   *Later (2026-11-15):* the source is found: the ground models at the 1 km level, placed by the tile numbers in
   their names alone (WHY§90, roadmap S7.9.g). The run-time read of them and a rule for their gaps stay with S7.9.c.
   *Later (2026-11-15):* the expansion and the underground read too (WHY§92, S7.9.h): the run-time read also takes
   the far-view models, to fill where the expansion's land is made of other models, and each underground map's
   pieces with its placement file. Which of the underground's stacked floors to show stays with S7.9.c.
   *Later (2026-11-15):* the underground's floor rule (WHY§94, S7.9.i): the topmost walkable floor reachable from where
   each map's characters and resting places stand, so the run-time read also takes the placement files' characters
   as seeds; where levels stack, the in-game relief shows the upper one.
8. **The map key** (G25 (a)): a setting, off by default; with it on, GraceUI catches the press and the game never sees
   it; pressed again or held, it opens the game's map. Checked with the spike's input items and S4.

## 11. GraceUI as the host (G15–G17, decided 2026-11-08)

What G15 (a), G16 (a) and G17 (a) change in EldenNet ([proposal 0001](proposals/0001-ui-framework.md) §5, D69–D88).
Folded into EldenNet's design on 2026-11-15 (roadmap S7.8.c), ahead of S7.1, so that nothing is folded twice: where an
item above and one here disagree, this one holds. It replaces §1 item 1's "EldenNet's one hudhook overlay" and the G10
(b) parts of §1 items 4 and 5, §3 items 1, 5, 7 and 8 where they name EldenNet's server, and §4 items 1 to 3, 5 and 7;
§4 items 4 and 6 become GraceUI's own (D29, D76).

1. **O25 amended by the owner** (G15 (a)): the pin and every rule move to GraceUI's `grace-host` in `graceui.dll`;
   EldenNet's `licences` CI stage denies hudhook, MinHook and any other hook library, and allows `imgui` only without
   a renderer backend; its greps check that no hook library is linked. *Later (2026-11-16): the owner put Dear ImGui
   1.93.0's DX12 and Win32 backends and MinHook 1.3.4, pinned, in hudhook's place in `grace-host` (O25 as changed);
   EldenNet's `licences` stage, its C++ dependency check now (ARCH §12.1), refuses MinHook and every other hook library
   and allows Dear ImGui's core only, at the host's version, with no backend.*
2. **`en-overlay` becomes EldenNet's display layer**: its surfaces (subtitles, the chat box, the call-out box, toasts,
   world labels) are panels, built with GraceUI's `grace-draw` and `grace-view` crates (pinned by tag) and drawn
   through an `on_present` callback within its budget; its faces are registered with `register_face` before warm-up,
   and it follows the atlas's generation; its HDR handling is GraceUI's. The F11 debug view keeps its imgui-rs code on
   a headless context of EldenNet's own (`imgui` 0.12, the Dear ImGui 1.89.2 that hudhook 0.9.3 bundles, with no
   backend), its draw data submitted as a panel while it is open, its font atlas registered once as a texture and its
   input taken through `request_input`; only F11's frame glue is designed anew for v0.1. *Later (2026-11-16):
   `grace-draw` and `grace-view` are C++ modules, fetched pinned by tag; F11's view is C++ on Dear ImGui 1.93.0's core
   with no backend, the host's version, in place of imgui-rs on `imgui` 0.12 (O25 as changed).*
3. **Input**: the DInput and XInput detours, the window-procedure filter, the `WM_CHAR` fix and IME placement move to
   GraceUI, which finds the XInput DLLs by module name, not through the game's import table; the chat box and call-out
   box take input through `request_input`; EldenNet's keys (the chat key, F11, the talk gesture's chord) are
   registered hotkeys; the Steam on-screen keyboard is opened by GraceUI for its own fields and by EldenNet for its chat
   box, as now. *Later (2026-11-16, GraceUI's 0.1 host, its input half, D124 to D130): a key held as a holder takes
   input does nothing in it until released, its characters included, so NPC §5.1's rule of swallowing the first
   `WM_CHAR` that matches the hotkey within 100 ms is GraceUI's general rule now, and the chat box needs none of its
   own; NPC §5.5's packet number "bumped once" becomes one more for each grant and each close (D128); `GetDeviceData`
   stays unhooked unless S4 finds the game reads it (D127, as NPC §5.5 has it).*
4. **ARCH**: threads T3, T4 and T5 become GraceUI's (EldenNet's T3 work is its `on_present` callback, under the same
   rules); C12's capture statics become GraceUI's state, read through events; R12 becomes "EldenNet hooks nothing";
   §1.4's and §3.2's Hooks step becomes "connect to GraceUI" on T1 after the safety step; §10.3's "Overlay failed to
   install" row covers a failed connect.
5. **The banner and toasts** use GraceUI's notice layer. On an anti-cheat hit GraceUI is notice-only (D88), `connect`
   answers `inactive (anti-cheat)` and EldenNet's banner goes through `notice`, so ARCH §5.3's "a hit at init → L1
   banner" becomes "a hit at init → the banner through GraceUI's notice-only mode", and ARCH §10.3's banner and toast
   rows name GraceUI's notice layer. An unknown build or another L1 trip: EldenNet connects as usual and shows its
   banner through `notice`.
6. **The launcher** checks `Game\GraceUI\graceui.toml` (present, hashes, major, floor) before start, installs its
   bundled GraceUI only where none or an older one is, and over an older major only while the bundled release still
   serves it (D83), and explains a failure in E08's manner (D88).
7. **The server** (G17 (a)): EldenNet links no `grace-serve`; it publishes each revision once to GraceUI, registers its
   space with `browser = "always"` (G4) only once its gate and safety steps pass, withdrawing it on T10's anti-cheat
   hit (D81), and marks its sensitive commands (G9). `dashboard.*`, `hotkeys.menu` and `ui.menu.*` leave
   `settings.toml` by migration for GraceUI's own settings, and `devices.toml` moves to GraceUI's user folder (D84); the
   launcher's first screen names the address GraceUI serves. "No other thread is created" holds for EldenNet again:
   the server's threads are GraceUI's. *Later (2026-11-16): the launcher's first screen, and F11's Copy dashboard
   address and Open in browser (§3 item 4), show `http://127.0.0.1:PORT` only, the one address GraceUI shows, with the
   port read from GraceUI's settings; `localhost` and `[::1]` are redirected to it (GraceUI §7.2 items 14 and 23, D84,
   D112).* *Later (2026-11-16): `eldennet.dll` still links no `grace-serve`; EldenNet's launcher links it as the library
   for hosts outside the game (G29 (a), §13 item 4).*
8. **The world-state provider**: EldenNet publishes danger, loading, a game menu or text entry open, the title screen,
   multiplayer and an anti-cheat hit from `safe_context`, its `ui` group and T10 (D78), as one provider among any
   others, and keeps gating its own space.
9. **EldenNet's pages** wait for G20 (Open). Under its recommended answer, (a), its page data, fixtures and goldens,
   SP1–SP9, its PV rules and D61 join EldenNet's documents and CI, and GraceUI's page lint runs there (D82). *Later
   (2026-11-16): G20 decided (a), and folded the same day (§13 item 1).*
10. **D34 widened**: lines addressed to the player wait while any input holder is active, from GraceUI's "input held
    by" event.
11. **DESIGN §12 and §13**: the presentation row names GraceUI as the host; §13's seams name the `UiPort`, with GraceUI
    as its implementation.
12. **The compatibility matrix** (ARCH §12.4) gains rows: another GraceUI consumer loaded; GraceUI without EldenNet;
    two copies of GraceUI at two paths; GraceUI listed as a native in a loader; an older GraceUI over a newer one; an
    installed older major, inside and outside the bundled release's support window; another mod's hooking overlay
    beside GraceUI's; another mod as a second world-state provider.
13. **Failure contract**: GraceUI U9 and D54's "EldenNet keeps playing" are replaced by D88; EldenNet's v0.1 exit
    checks gain "one hook library in the process: GraceUI's".
14. **Unchanged**: the `UiPort`'s core side (projections, one command entry point, the settings export), the
    scheduler's other rules, R14, R16 (EldenNet keeps its own single-instance mutex), the read-only rule.

## 12. EldenNet's plugins (EldenNet O65–O69, decided 2026-11-15)

GraceUI's part of EldenNet's own decisions (EldenNet's proposal 0001); EldenNet's design holds the rest.

1. **The hook list** (D102): GraceUI publishes the functions it hooks, and EldenNet's CI checks its own hook targets
   against it once EldenNet has a hook of its own (EldenNet O65, R12).
2. **The Plugins page** (D104, which superseded D103's place on Content packs) lists EldenNet's plugins in rows, with
   EldenNet's commands `plugins.enable`, `plugins.mode` (Cluster or Detached, EldenNet O70), `plugins.order`,
   `plugins.remove`, `plugins.restart`, and `plugins.install`, which EldenNet marks sensitive (D81); EldenNet publishes
   the `plugins` topic.
3. **The upload route** for the browser's drop zone (G28, decided 2026-11-15, as recommended): EldenNet's
   `plugins.install` takes its file through GraceUI §7.2 item 18, as a command marked sensitive and taking a file.
4. **The plugins-stopped pop-up** (D105, EldenNet O70): EldenNet asks GraceUI for it when a plugin host stops, with
   the plugin, the cause and how sure it is; the choice comes back as `plugins.restart`. In game GraceUI shows a
   notice first and the modal only at a safe moment.

## 13. EldenNet's pages, the framework's opening and the server off game (G18–G20, G29; decided 2026-11-16)

What G18 (a), G19 (a), G20 (a) and G29 (a), decided by the owner on 2026-11-16, as recommended, change in EldenNet.
Folded into both designs the same day (EldenNet's roadmap S7.8.d and S7.12.e).

1. **EldenNet's pages** (G20 (a), D82; proposal 0001 §5 item 9): its page data, fixtures and goldens, SP1–SP9, its PV
   rules and D61 join EldenNet's documents and CI, and GraceUI's page lint runs there. Done: EldenNet's
   `docs/design/pages.md` (PAGES) holds GraceUI's §4 content under its numbers, SP1–SP9 (PAGES §4.8), PV1, PV2, PV4, PV5
   and PV8 (PAGES §4.9), the fixture states and the spoiler, roster and Playthrough goldens (PAGES §5) and D61 (PAGES
   §6), with invariants 1 and 2 in their EldenNet form (PAGES §3); EldenNet's DESIGN §12 points to it. EldenNet's pages
   are compiled into `eldennet.dll` and registered at its start; they run GraceUI's page lint and parity tests in
   EldenNet's CI against a pinned GraceUI.
2. **The framework opens after EldenNet v1.0** (G18 (a)): GraceUI 1.1 publishes the guide, the examples and a frozen
   ABI 1; until then ABI 1 is a preview, which EldenNet pins by tag as it does now. Nothing else changes in EldenNet.
3. **SkyrimNet-derived material** (G19 (a)): none in GraceUI; whatever EldenNet takes from SkyrimNet lives in
   EldenNet's own pages, under EldenNet's own licence rules (its O53, O84).
4. **The server off game** (G29 (a)): GraceUI publishes `grace-serve` as one library for hosts outside the game, with
   every rule of GraceUI §7.2 and invariant 4 (GraceUI §7.2 item 26). EldenNet's launcher links it, and serves the
   dashboard with the game closed through it once EldenNet's engine runs there (O76); `eldennet.dll` links none. The
   home-network switch and pairing (G9) stay in the game at first, so the launcher serves on loopback only. In EldenNet:
   DESIGN §3.2, ARCH §4.13 and ARCH §2.3's launcher row; the rest of O76 to O79 is folded with S7.12.c.

*Later (2026-11-16, D115):* GraceUI's own settings (`hotkeys.menu`, `ui.scale`, `ui.menu.*`, `dashboard.*`) are homed on
GraceUI's own pages (Menu, Hotkeys, Browser view), and EldenNet's pages carry only links to them. EldenNet keeps two
keys of its own instead of GraceUI's: `ui.home_cards` (was `ui.menu.home_cards`) and `ui.show_world` (was
`ui.menu.show_world`), in its `settings.toml`; its Settings page keeps General, Hotkeys (its own: talk, skip page,
debug) and Developer.

## 14. ABI 1, the anti-cheat check and two copies (S10.4.b, 2026-11-16)

What GraceUI's 0.1 host settled on 2026-11-16 (D131 to D136; EldenNet's roadmap S10.4.b) asks of EldenNet. None of it
is folded into EldenNet's design yet.

1. **Connecting** (D131, D136; ARCH §3.2's Connect and ConnectB): T1 finds GraceUI with `graceui-sys` (`graceui_sys.h`,
   or its C++ wrapper `graceui::Api::find`), on T1 and never in `DllMain`, allowing the load from `Game\GraceUI\`
   (`GRACEUI_SYS_LOAD`), for at most 30 s, then connects as `eldennet` (its id, `[a-z0-9-]{3,32}`, also its space's
   id), its display name, its version, its GraceUI floor (0.1.0 for v0.1) and the caps it uses (`notices` for v0.1).
   The answers: ok, as designed; inactive with `GRACEUI_INACTIVE_ANTI_CHEAT`, the banner through `notice` (item 2);
   inactive with another reason (the overlay could not start, or turned itself off), too_old (GraceUI has already
   shown a notice naming EldenNet and both versions), duplicate_id (another mod took the id) or refused: a failed
   connect, EldenNet headless at L2 with one log line, as ARCH §10.3's "Overlay failed to install" row has it.
2. **The banner and toasts as notices** (D134): a notice is a tone (normal, warning or danger: gold, ember or rot), a
   key, a duration and 1 to 512 bytes of UTF-8 text. The banner is one notice under a key of EldenNet's with a duration
   of 0, shown until EldenNet withdraws it with an empty text under the same key, or replaces its text in place; the
   pause badge likewise under its own key; a toast is a timed notice. At most four of a mod's notices show at once, a
   fifth answering full: the banner, the pause badge and DESIGN §12's two toasts fit. GraceUI 0.1 draws notices plainly
   at the top right, three lines at most, until S10.4.c gives them the Grace look.
3. **ARCH §5.3** (D133): "GraceUI makes the same check before it hooks" becomes "GraceUI makes the same check in its
   first `GraceUI_RequestApi`, before it returns its table and before it hooks". Both use the same two clauses; where
   EldenNet's own check hits and GraceUI's did not (an anti-cheat module loaded between the two), `connect` answers ok
   and EldenNet shows its banner through `notice` all the same: its gate stays its own.
4. **ABI 1 is a preview** (D131, D132; §13 item 2): EldenNet pins GraceUI by its release and compiles against that
   release's `graceui.h`. In S10.4.b only `has_cap`, `connect`, `disconnect` and `notice` work, which is all the
   banner needs; F11's view waits on S10.4.c and d (`create_panel`, `submit`, `request_input`, `register_hotkey`),
   whose slots answer not_yet until then. A slot is called only if the table's size covers it
   (`GRACEUI_API1_COVERS`), and a feature used only if `has_cap` names it.
5. **Two copies** (D135): ARCH §12.4's row "two copies of GraceUI at two paths" expects the second to idle and the
   active one to name it in a notice, by its name relative to the game's folder.

## 15. Panels, draw lists, textures, faces, input and providers (S10.4.c, 2026-11-16)

What GraceUI's 0.1 host settled on 2026-11-16 (D137 to D144; EldenNet's roadmap S10.4.c) asks of EldenNet. None of it
is folded into EldenNet's design yet.

1. **The order at T1** (D138, D139): connect with the caps EldenNet uses (`notices panels textures faces input
   world-state`, each checked with `has_cap`), then, before anything is submitted, register every face (at most eight
   for `eldennet`, EST) and every texture (at most 8 textures and 8 MiB, EST); then create the panels (at most 16,
   EST) and submit. The first `submit` closes EldenNet's registration window (a later texture answers `too_late`), and
   the overlay's warm-up, at the game's first frames after the hooks, seals the faces: EldenNet connects on T1 before
   the game draws, so its faces are in time; a face that comes too late answers `too_late`, and EldenNet then draws its
   text from GraceUI's own face 1 (Noto Sans 15) or its own atlas texture.
2. **Text in panels** (D139): `glyph_table` answers `not_ready` until warm-up; then each face's glyphs, sorted by code
   point, the pen at the top of the line as Dear ImGui's, with the atlas's texture id and generation 1 for the session.
   A list that draws glyphs names that generation in `atlas_generation`. EldenNet's subtitles, call-out box and feed
   lay their text out from these tables (its NPC §10's sizes as faces of its own) or, for F11, from its own Dear ImGui's
   atlas registered as a texture.
3. **Draw lists in the panel's own pixels** (D137): a list's origin is the panel's top-left corner, whatever the
   anchor; clip rectangles within the panel; at most 256 KiB of vertices and of indices and 64 commands. A refused list
   leaves the panel its last one, with one log line for the connection. EldenNet's F11 view on a headless Dear ImGui of
   its own sets the display size to the panel's, sets `ImGuiBackendFlags_RendererHasVtxOffset`, and appends its
   ImDrawLists into one list, each command keeping its vertex offset, as `examples/hello-panel` does.
4. **Layers** (D76, D137): the subtitles, labels and feed on the hud layer; the chat box and call-out box on the panel
   layer; the rollback modal on the modal layer; toasts, the banner and the pause badge as notices, which draw above
   every layer in the Grace look (D141), in Noto Sans 15 from GraceUI's own `fonts\` folder.
5. **Input** (D142): the chat box asks `request_input` for its own shown panel made with `GRACEUI_PANEL_TAKES_INPUT`
   (a modal holder for the rollback modal, on the modal layer); the answer is at once, and a refusal names the
   holder's mod id. Hiding the panel ends the holder; the player's exit always does. What the holder types reaches it
   through `poll`, with §6's protocol (GraceUI 0.2): until then the chat box can take the controls from the game but
   receives no characters, so EldenNet's v0.1 has no chat box in game, as its increments plan.
6. **EldenNet as a world-state provider** (D143): `set_world_state` with its claims (danger from `safe_context`,
   loading, a game menu or text entry, the title screen, multiplayer, its own anti-cheat finding), replaced whole at
   each call; danger and loading end any holder at once, and a game menu keeps `request_input` at not now. EldenNet's
   hud panels are its own to hide on danger: GraceUI ends only the view that holds input.

## 16. The host review's fixes (2026-11-16, D145 to D153)

An independent review of GraceUI's in-game host found three Medium and fourteen Low issues, all fixed the same day.
What EldenNet must know or change; none of it is folded into EldenNet's design yet:

1. **Faces within the atlas's room** (D148): each face counts its estimated area against the shared atlas's room when
   it is registered: the glyphs its font has in its ranges, each as a box of (2 × size + 2) by (size + 2) pixels. The
   mods' faces share 8192 × 4096 estimated pixels; the mods other than EldenNet use at most half of it, so EldenNet's
   faces always have the other half, and all of it when no other mod registers faces. A face past the room answers
   `full` (and leaves the face's count as it was). EldenNet registers only the ranges each face needs: a CJK face of
   the whole unified block at 24 px is about 27 million estimated pixels on its own, which fits only while the other
   mods use little; its language's own kana and common kanji are a fraction of that. Should Dear ImGui still run out of
   room, the bake is made again without the later faces, and their `glyph_table` answers refused: EldenNet's text then
   falls back to GraceUI's face 1 or its own atlas texture, as for a face that came too late.
2. **The bake takes a few frames** (D147, D148): warm-up bakes on GraceUI's own thread, so `glyph_table` answers
   `not_ready` for some frames after the seal rather than for none; EldenNet already asks until it is ready.
3. **A command stride of at most 256 bytes** (D152, `GRACEUI_DRAW_COMMAND_SIZE_MAX`): EldenNet's lists use ABI 1.0's
   40-byte command, well within it.
4. **World-state claims** (D145): nothing changes in what EldenNet calls; a request made just as a provider claims
   danger is now answered not now (danger) rather than granted, and the last claim any provider made decides.
5. **The first request** (D153): a request made while another thread's first request is still running waits 2 s at
   most, then answers null; EldenNet asks from a thread of its own (D70), never from `DllMain`, and `graceui-sys`'s
   look every 250 ms asks again.
6. **The game's window** (D146): GraceUI now filters the bound swap chain's window, whatever window appeared first in
   the game's process (a mod loader's console is never taken for it); nothing for EldenNet to change.
7. **When the overlay is off** (D149, D150): a removed or replaced device, or a fault, turns the render path off for
   the session, and input with it; `connect` and the slots then answer inactive (render dead), and F5 reaches the game.
   EldenNet shows its own fallback (its launcher's notice, its log) as for any inactive session.

## 17. Hotkeys and a first `poll` for F11 (S10.4.d, 2026-11-17, D155)

Agreed with EldenNet's session on 2026-11-17: F11's toggle goes through GraceUI's hotkeys, brought forward into 0.1.
None of it is folded into EldenNet's design yet.

1. **Registering F11** (D155): after `connect` with the cap `hotkeys` among its caps (checked with `has_cap`), T1 calls
   `register_hotkey` once: action `debug-view` (1 to 32 of a-z, 0-9 and '-'), a display name of its own, key `VK_F11`
   (0x7A), modifiers 0, pad chord 0. The answer is `ok` with the hotkey's id, bound or, if another mod or GraceUI's
   menu key took F11 first, unbound (GraceUI logs which); `refused` for Escape, a modifier, Alt+F4 or a bad action;
   `not_yet` for a pad chord; `full` past 8 a mod. With `graceui_sys.hpp`: `api.register_hotkey(me, "debug-view",
   name, VK_F11, 0, id)`.
2. **Taking its presses** (D155): `poll(me, &event)` on EldenNet's own thread (T6, or T1's loop until T6 exists),
   called until its kind is `GRACEUI_EVENT_NONE`; each `GRACEUI_EVENT_HOTKEY` names the hotkey's id and its presses
   since the last event (1 as a rule); an odd count toggles the view. `poll` never waits; once per frame of EldenNet's
   loop is enough. With `graceui_sys.hpp`: `api.poll(me, event)`.
3. **What the game sees**: nothing of F11 while EldenNet's hotkey binds it, through DirectInput or as messages, as for
   the menu key; while a holder (the menu, the chat box, a modal) has input, F11 fires nothing. EldenNet reads no key
   itself and hooks nothing for it (invariants 8 and 16).
4. **ARCH**: F11's row moves from EldenNet's own input to GraceUI's hotkey (`hotkeys.debug_view`'s home is GraceUI's
   Hotkeys page from GraceUI 0.6, D115); EldenNet's §14 item 4 above (F11 waiting on `register_hotkey`) is settled by
   this.

## 18. The banner and the F11 view as part 12 builds them (S10.4.d, 2026-11-20, D156)

What S10.4.d gives EldenNet's part 12; none of it is folded into EldenNet's design yet. `examples/hello-debug-view` is
the whole of it in miniature, with invented content, and the harness runs it beside a second mod, each loaded before and
after GraceUI.

1. **The banner** (D134): one notice under EldenNet's own key with a duration of 0, its text replaced in place by a
   later `notice` under the same key and withdrawn by an empty text. It needs only the cap `notices`, and it works in
   the anti-cheat's notice-only mode, after `connect` answered inactive (anti-cheat) with a handle.
2. **The F11 view on Dear ImGui's core** (D156): EldenNet compiles Dear ImGui 1.93.0's core with no backend (as
   `gu_imgui_core` does) and includes `graceui_imgui.hpp` from `graceui-sys`. On T1, after `connect` with the caps
   `notices panels textures hotkeys`: `ImGui::CreateContext()`, `graceui::imgui::prepare(io)`, its fonts added, then
   `graceui::imgui::register_atlas(api, me, io)` before its first `submit` (its registration window); a panel of its
   own, hidden, made with `create_panel`; F11 registered (§17). Each frame of its own, on its own thread: build the
   view with `io.DisplaySize` set to the panel's size, `ImGui::Render()`, then `list.build(*ImGui::GetDrawData(),
   width, height)` and, if it answered true, `api.submit(me, panel, list.view())`. A frame past ABI 1's bounds (256 KiB
   of vertices or indices, 64 commands) is not built; the view then keeps its last list.
3. **Opening and closing**: on each `GRACEUI_EVENT_HOTKEY` for F11 with an odd count, the view toggles: to open, one
   list submitted and then `show_panel`, so it never shows empty; to close, `hide_panel`. The F11 view takes no input
   in 0.1 (no `request_input`): its keys and pointer reach a holder only with §6's protocol (D142).

## 19. EldenNet's pages in GraceUI's page format (S11.2.h, 2026-11-20, D160)

What S11.2.h settles for EldenNet's pages, which are EldenNet's since G20 (S11.4.a builds them). None of it is folded
into EldenNet's design yet.

1. **One file per space**: EldenNet's page data is a TOML file in GraceUI's format, as GraceUI's own space and the demo
   space are (`src/grace-pages/spaces/*/space.toml` in GraceUI): `[space]` (its id `eldennet`, name, settings schema
   number, commands), `[[topic]]` (each topic of §6.5 with its shape, a stream with its ring), `[[category]]`,
   `[[setting]]` (§6.9's fields) and `[[page]]` with its sections or tabs, blocks and actions. GraceUI's demo space shows
   every part of it.
2. **The lint**: EldenNet's CI runs `python3 -I tools/pages/build.py --lint <EldenNet's space.toml>` from a pinned
   GraceUI. It checks, among the rest, that every setting appears on exactly one settings block on its home page
   (invariant 12), that a secret's default is empty, that each component draws a declared topic of its shape, and that
   each action's command is one EldenNet declares. A link to one of GraceUI's own pages is written `graceui/<page id>`
   (`graceui/graceui.menu`, D115).
3. **Into the DLL**: EldenNet turns its TOML into the protocol's JSON (`space_pages` and `settings_description`), as the
   tool does for GraceUI's built-in spaces, and hands both over at `register_pages` (S11.2.b types the slot). Its
   settings description's hash is the first 16 hex digits of the SHA-256 of its canonical JSON.
4. **Availability and tri-states**: a setting's availability is `live`, `later`, `inert`, `check:<id>`,
   `version:<x.y>` or `requires:<key>`, a later one locked; a tri-state's values are `on`, `off` and `auto`. *Later
   (2026-11-20, D163, at EldenNet's request):* a tri-state names its third value, `third = "auto"` or
   `third = "inherit"`; EldenNet's allowances and per-reaction switches are `inherit` tri-states (on, off, inherit).
   For each one on `inherit`, EldenNet's `settings` topic body lists in `inherited` the key, whether it resolves on or
   off, its source in words (the chain's link that decides: the named slot, the type, the live kind, the base kind or
   the shipped default) and, if it has one, the page that sets it. Both views show it faint beside the row, the
   browser with the source as a link.

## 20. From part 12's run (2026-11-20, D164)

What GraceUI changed after EldenNet's part 12 ran end to end against f51bcc7. None of it is folded into EldenNet's design
yet.

1. **An unbound hotkey answers so**: `register_hotkey` answers `GRACEUI_UNBOUND` (11) with the hotkey's id when the
   hotkey is registered but unbound (its default taken, or none), and `GRACEUI_OK` only when it is bound. EldenNet's
   launcher keeps its own Pause key while EldenNet's GraceUI Pause is unbound; F11 likewise. With `graceui_sys.hpp`, the
   wrapper returns the status as it comes. §17 item 1 reads accordingly.
2. **Not installed, stop at once**: `GraceUiSysFound` has `installed` (1 if a module named `graceui.dll` was loaded or
   `GraceUI\graceui.dll` was in the game's folder at the last look, else 0), and `graceui_sys_find` takes the flag
   `GRACEUI_SYS_STOP_IF_ABSENT`, which ends the looking at the first look that finds GraceUI not installed. EldenNet's
   own rule for this can go, using the flag instead.
3. **The vendored headers**: EldenNet's copy of `graceui-sys` (with `graceui_test.h`) is updated to the commit that
   brings these; every struct keeps its size field.
4. **Imports of a consumer's Dear ImGui core**: built with `/Zc:threadSafeInit-`, the core does not import the
   runtime's thread-safe statics; `ReadConsoleW` comes with `sscanf` either way.
5. **GraceUI's build writes `graceui.toml`** (D165): every Windows build of GraceUI lays out `GraceUI/` beside `bin/`
   (`graceui.dll`, `LICENSE.txt`, `NOTICE.txt` and the `graceui.toml` listing them), so EldenNet's harness installs
   that folder and drops its own writer. The format is D52's: `graceui`, `abi`, `protocol`, `caps` (empty for now),
   `released` and `[files]`, names relative with `/`. EldenNet's release job checks the carried folder with
   `python3 -I tools/release/manifest.py check FOLDER` from GraceUI's tag, or its own reader of the same subset.

## 21. The in-game menu (2026-11-20, D167, S11.2.b)

GraceUI's menu now opens on F5, drawn by the host: GraceUI's own space, with GraceUI › Menu (`ui.scale`,
`ui.menu.theme`) as S4's page. What it means for EldenNet:

1. **F5 is GraceUI's.** With no holder, F5 opens GraceUI's menu (the holder of kind menu that GraceUI asks for, owner
   0). EldenNet's launcher, harness and documentation should expect that: a test that presses F5 with no holder now
   finds the menu holding input until a second F5 or Esc from the rail.
2. **The fonts folder holds eight faces** (`Game\GraceUI\fonts\`): Noto Sans Regular and SemiBold, Noto Sans Mono
   Regular, Cinzel Regular and Bold, EB Garamond Regular, Medium and SemiBold, with `OFL.txt` (Noto's),
   `Cinzel-OFL.txt` and `EBGaramond-OFL.txt`. GraceUI's build lays them out in `GraceUI/fonts/`, listed in
   `graceui.toml` (D165): install that folder as it is.
3. **The atlas is larger**: GraceUI's own faces take more of it (1024 × 2048 at 1080p with no mod's faces, measured
   under Wine). EldenNet's eight faces (D139) still fit; should a bake run out of room, the mods' faces go first, then
   the menu's, so notices keep their face.
4. **S4's measurements** (EldenNet's roadmap S11.2.c) come from the harness's "menu" scenario until the game: frame cost,
   atlas size and screenshots (with `GRACE_SHOTS` set). The owner's look review (S11.2.d) has the two screenshots.

## 22. grace-serve for EldenNet's launcher (2026-11-20, D161, G29 (a))

The server library is built (S11.2.i). What EldenNet's launcher does with it, off game:

1. It links `grace_serve` and makes its own `Server`, from ordinary code, never DllMain; `start` and `stop` are plain
   calls, and `stop` joins both of the server's threads.
2. It hands EldenNet's space over with `add_space(describe_space(pages, settings, version, increment))`, from EldenNet's
   page data and settings description (GraceUI's format, D160), and serves the web files of GraceUI's folder
   (`graceui.toml`, checked, D165) or files it hands in from memory.
3. On its `SpacePort` it answers each command exactly once (ok or an error); on `watched` it publishes the state, or a
   stream from its oldest row, since the server keeps nothing for a topic nobody watches.
4. It uses only the routes `/api/ticket` and `/api/ws`, and loopback only (§7.2 item 26).
5. The page paces bursts: every message counts against 20 a second before it is parsed, subscriptions included.

## 23. The ABI's protocol slots (2026-11-20, D169, agreed with EldenNet's session)

GraceUI 0.2's table provides `register_pages`, `publish` and `answer`, and `poll` gives the space's events
(`GRACEUI_CAP_PAGES`). What EldenNet does with them, on T6:

1. **Register once**, after `connect`: `register_pages` with `GRACEUI_VIEW_GAME | GRACEUI_VIEW_BROWSER`, its version,
   its increment, and its page data and settings description as JSON (GraceUI's format, D160), its `space` "eldennet".
   GraceUI's server starts for it (the browser view, G4), on `dashboard.port`, only while `dashboard.enabled` is on and
   never in the notice-only mode. With `graceui_sys.hpp`: `api.register_pages(consumer, views, version, pages,
   settings, increment)`.
2. **Poll with a buffer**: `api.poll(consumer, event, buffer, GRACEUI_FRAME_FROM_PAGE_MAX)`. Hotkeys come first, then
   `GRACEUI_EVENT_WATCHED` / `_UNWATCHED` (a sub or unsub frame: start or stop building that topic) and
   `GRACEUI_EVENT_COMMAND` (a cmd frame and `event.reply`). The old `poll(consumer, event)` still gives hotkeys alone.
3. **Publish** state and rows frames of its own declared topics (at most 256 KiB each; EldenNet's kinds go as pages of
   rows); a topic nobody watches is dropped.
4. **Answer** every command exactly once with `api.answer(consumer, event.reply, result_frame)`: ok, or an error with
   `body.detail` in words. A command left 10 s is answered `internal` by GraceUI with a log line naming the space: slow
   work (self-test, finding servers, preparing lines) answers at once and publishes its progress.
5. **The vendored headers** (graceui.h, graceui_sys.hpp, graceui_test.h) move to the commit that brings these; the
   event's struct grew at its end, so code built against 0.1's headers keeps working, with hotkeys alone.
6. **In game**, EldenNet's pages appear in GraceUI's menu once the menu shows a mod's space (D169's "not yet"), through
   the same events: nothing more to do on EldenNet's side.

## 24. The browser view's web shell (2026-11-20, D166)

1. **The status lamp** shows only when a space publishes a state topic `status`, whose body is
   `{"word": …, "tone": …, "reason": …, "page": …}` (the word in the top bar, its tone, the reason on hover and focus,
   the page a click opens). EldenNet's L1 to L4 words and its Paused and Dormant (§4.2.3) map onto it.
2. **Its pages and settings** reach the browser as registered (D169): GraceUI's server answers each space's `pages`
   topic itself; EldenNet publishes its `settings` topic (a settings body: description, values, changed, inherited)
   and answers `settings.set` and `settings.reset` at its one entry point.
3. **Destructive commands** will carry `confirm: true` from both views (§7.3), and GraceUI will refuse one without it
   `confirm_required`: EldenNet's destructive commands need not check it themselves, but may.

## 25. From part 12's second run (2026-11-20, D170)

1. **installed on the by-name path**: graceui-sys's find sets `installed` to 1 when it finds a loaded graceui.dll by
   name (D164's rule; the branch returned before it). EldenNet's work-around (installed, or a find by name) can go once
   it vendors graceui-sys from the commit that brings this.
2. **No Direct3D DLL at load**: graceui.dll no longer imports dxgi.dll, d3d12.dll or d3dcompiler_47.dll; it binds the
   three functions it needs on its init thread, after the game's window, from System32 alone. A mod (or EldenNet's
   launcher with --also) that loads graceui.dll early no longer meets Wine's loader hang through GraceUI. Nothing for
   EldenNet to change.

## 26. grace-dev, for EldenNet's pages (2026-11-20, D168)

EldenNet's pages can be previewed without the game: `grace-dev --space-dir DIR --web web/dist`, with DIR holding the
pages.json and settings.json EldenNet's page build writes (and, if it likes, a topics.json of fixture states and a
scenario.json of timed steps, invented content only). grace-dev checks them as `register_pages` does, and
`grace-dev --dump eldennet <page> --size 1920x1080` prints a page's in-game structure.


## 27. The menu shows mods' spaces (2026-11-20, D171)

1. **EldenNet's pages in game, through GraceUI's menu**: a space registered with `GRACEUI_VIEW_GAME` is shown by F5's
   menu, first on the session's first open, with GraceUI's own categories at its rail's foot. EldenNet's space needs
   nothing new for it: the same `register_pages`, `poll`, `publish` and `answer` as for the browser.
2. **The menu is a view of the `settings` topic**: while it shows EldenNet's space it watches `settings`, so EldenNet
   hears WATCHED when the menu or a browser starts watching and UNWATCHED when neither does (the menu's close included).
   Its state's `values` (and `inherited`, for tri-states that inherit) set the rows; publish every value, or the menu
   shows a value missing from it as its default.
3. **Commands from the menu** come as any view's do, with a reply handle and the same 10 s deadline; a refusal's words
   (the result's own `detail`, protocol 1.1, §28) are shown under the row, and the row shows the last published value
   again.
4. **Component blocks** (status tiles, feeds) read "Shown in the browser view." in game (G16); only their settings are
   drawn there in 0.2.

## 28. Protocol 1.1 (2026-11-20, D172)

1. **A refusal's words in `result.detail`**: optional, at most 256 bytes, a sentence a player reads ("Not now: the
   ritual is under way."), shown under the row in both views in place of the error code's words. Put EldenNet's in
   `detail`, not in `body`; nothing personal, no value, no path (PV rules, §6.7).
2. **Clearing a stream**: publish an empty `rows` batch whose `from_seq` is past the next row (skip one number), and
   every view clears that stream at once; the next rows follow on from that `from_seq`. A batch past a gap with rows in
   it starts the stream over there, as before.
3. **Nothing breaks**: 1.0 frames are still taken (GraceUI checks the major only); `hello` may say "1.1".

## 29. D166's follow-ups and GraceUI 0.2.0 (2026-11-20, D173, D174)

1. **Destructive commands arrive confirmed**: a command one of EldenNet's destructive actions sends (tone
   `destructive`) reaches EldenNet's space only with `"confirm": true` in its args; GraceUI refuses one without it
   `confirm_required`, from the browser and the in-game menu alike. EldenNet may rely on it, and keeps its own checks.
2. **Pages by increment**: a page whose `increment` is later than the increment EldenNet registers is absent from both
   views (rail, Page Up and Page Down, search, related links, shortcuts). Register the increment EldenNet's release
   is, and give each page the increment it ships in; a page with none (a later-version statement page) always shows.
3. **Words**: a secret reads Set or Missing; availability badges read "Waits on a game check", "Takes effect in
   v1.5", "Off because … is off" (for `requires:<key>` while that key is off) and "No effect in this version" (inert).
4. **GraceUI 0.2.0**: the `pages` capability and protocol 1.1 come with it; a floor of 0.2.0 asks for both.

## 30. GraceUI's side of the in-game spikes S0-E and S4 (2026-11-20, D175)

What we agreed, from GraceUI's side; the launcher and the DLL's side are EldenNet's (its message of 2026-11-20).

1. **The package**: from GraceUI's commit, graceui.dll's test build (its GraceUI folder with `graceui.toml`, which
   E12's pre-flight takes as it is), `grace-spike.dll` and `grace-standin.dll`, built with clang-cl;
   `tools/grace-spike/README.md` is the owner's part of the steps (runs A1 to A4, A0 and B), for EldenNet's README.
2. **The launcher**: `--also` with `grace-spike.dll` (and `grace-standin.dll` in the S0-E runs), before or without
   `graceui.dll` as the run says; `ELDENNET_SPIKE_DIR` naming `%APPDATA%\EldenNet\spikes\<word>-<run number>`, with
   the words `s0e`, `s0e_alone` and `s4`; unset outside a spike run, where grace-spike does nothing.
3. **The DLL**: no call into the game in these runs (EldenNet's "spike: no call"); the connect, the banner and F11's
   view as usual.
4. **The harness cases to run against the package on the fake game**: "spike" and "spike-after" (the observer and the
   stand-in before and after GraceUI, the typing test), "menu", "menu-space", "input" and "abi".
5. **The reader**: `python3 -I tools/grace-spike/report.py <spikes folder> --by-hand movement=yes|no`; `--json` for
   EldenNet's spike-report to fold in.

## 31. A holder's events, for the chat box (2026-11-20, D176; proposal 0003)

What EldenNet's chat box uses once GraceUI 0.2.1 is out (ABI 1.1):

1. **Connect** with floor 0.2.1 and check `has_cap("holder-events")`; without it the box cannot take typing.
2. **Ask with the flag**: `request_input` with `flags = GRACEUI_INPUT_EVENTS` (a field appended to
   `GraceUiInputRequest`, which is 32 bytes in ABI 1.1), for the box's own panel (made with
   `GRACEUI_PANEL_TAKES_INPUT`, shown), wanting the keyboard, the mouse and the pad.
3. **Poll** with ABI 1.1's event size (104 bytes; graceui-sys's `Api::poll` asks with it where GraceUI has the
   capability, with or without a buffer): `KEY`, `CHARACTER`, `POINTER` (in the panel's pixels; `button_event` 1 for a
   button, else a move or the wheel), `PAD` (B as cancel, A as send) and, once and last, `INPUT_ENDED` with its reason
   (released after the box's own `release_input`; danger, which keeps the draft; no render; the player's exit). Feed
   them to the box's headless Dear ImGui with `graceui::imgui::feed(io, event)` before its `ImGui::NewFrame()`; it
   sets `ImGuiBackendFlags_HasGamepad` at the first pad event, and the box sets `ImGuiConfigFlags_NavEnableGamepad`
   if it wants pad navigation.
4. **The caret**: `set_caret` with the caret's rectangle in the panel's pixels, whenever it moves, for the IME, while
   the box holds input: one set while it does not is ignored, and the caret ends with the holder.
5. **Yours, not GraceUI's**: opening the Steam floating keyboard, and the clipboard if Ctrl+V is to paste.
6. **Later, by D-entry**: the pad chord that opens the box (View + D-pad Up), as a hotkey with its masking.

## 32. The menu's default size is 1.25 (2026-11-20, D177)

From the owner's look review: `ui.scale` (Menu size) now defaults to 1.25 instead of 1.0, its bounds (0.75 to 1.5)
unchanged. The effective scale that GraceUI's display-changed event carries is `(H / 1080) × ui.scale`, so at the
default EldenNet's text that follows it (subtitles, the chat box, the call-out box: NPC §10.7) is a quarter larger than
its sizes at 1.0. Check those sizes against the new default; if any was tuned to look right at 1.0, divide it by 1.25
rather than ignore the scale. EldenNet's pages in the browser are a quarter larger by default too (one setting for both
views, §3.13). The Steam Deck's first-run 1.35 (G6) is unchanged.

## 33. The display, and GraceUI's settings kept (2026-11-20, D179, D180; proposal 0004)

In GraceUI 0.2.2 (ABI 1.2):

1. **Connect** with floor 0.2.2 and check `has_cap("display")`. The answer now says `ui_scale` (the player's, kept
   from the last session) and `ui_scale_default`, and the display's size once the game's swap chain is bound (usually
   0 at your connect).
2. **Faces**: register the subtitles', the chat box's and the call-out box's faces with `GRACEUI_FACE_SCALED` and
   their design size at 1080 lines and the default Menu size. GraceUI bakes each at warm-up at that size times the
   content scale, `(H / 1080) × ui.scale / its default`, rounded to a whole pixel: your O93 rule, with no constant.
   The glyph table gives the baked size.
3. **Poll** with ABI 1.2's event size: `GRACEUI_EVENT_DISPLAY` comes once after warm-up and after each change of the
   size or `ui.scale`, with `content_scale` (your NPC §10.7 scale) and `faces_scale` (what your scaled faces were baked
   at). Lay your text out at `content_scale`; after a change, draw your scaled faces' glyphs scaled by
   `content_scale / faces_scale` until the next session (the atlas is baked once, invariant 11). graceui-sys's
   `Api::poll` asks at the full size already.
4. **Settings**: Menu size, the theme and GraceUI's other settings are kept in `Game\GraceUI\user\settings.json`
   between sessions; nothing for EldenNet to do, but a release must not carry a `user\` folder (the manifest skips it).

## 34. A mod's notices may be quiet (2026-11-20, G32, D181)

In GraceUI 0.2.3 (no change of the ABI):

1. **The player may quiet EldenNet's notices** on GraceUI's Installed mods page, as any mod's. A quiet mod's notice is
   still answered `ok` (EldenNet learns nothing of the switch, by design) and is kept in a list on that page, not drawn
   over the game; a withdrawal goes on as usual. So never rely on a notice being seen: what the player must know (the
   banner of EldenNet's F11 view, a failed start) should also be in EldenNet's own pages or its log. Nothing to change
   in code.
2. **GraceUI's own notices always show** (the player's exit, why the menu cannot open, a too-old mod).
3. **The switch is kept** between sessions in `Game\GraceUI\user\settings.json` (`"quiet_mods"`, mods' ids only); a
   release must still not carry a `user\` folder.

## 35. The menu by mouse (2026-11-20, D182)

In GraceUI 0.2.4 (no change of the ABI): the in-game menu takes the mouse on every space's pages, EldenNet's included:
a click does what Enter does, a slider follows a held button, the wheel scrolls. Nothing for EldenNet to do; its
pages' settings and actions arrive as the same commands as from the keys.

## 36. The security review's fixes (2026-11-20, D183)

In GraceUI 0.2.5 (no change of the ABI's shape; `register_pages` and `publish` refuse more):

1. **A destructive action needs its `confirm` text**: `register_pages` refuses page data with an action of tone
   `destructive` and no `confirm` (its words are what the second press shows). Check EldenNet's pages before your slice
   registers them.
2. **The space id `graceui` is reserved**; and a space may not declare a topic named `pages` (the server's own).
3. **The `settings` topic is held to the registration**: if you publish `schema` or `description`, they must be the
   ones you registered (compared decoded), or the frame is refused; a secret's value is replaced by `"set"` or `""`,
   with one log line. Publish secrets' status only, as GraceUI's own store does.
4. **Your anti-cheat flag now works**: `set_world_state` with `GRACEUI_WORLD_ANTI_CHEAT` closes the browser view's
   server for the rest of the session, whatever any space asks; GraceUI also re-checks the process's modules every
   60 s while the server runs. The menu stays.
5. **Not yet: which view sent a command** (§7.3). Both views are this PC's until pairing; telling a space the view is
   an addition to ABI 1 (a field in the command's event), to agree with you before the home network comes, since your
   refusal of `secrets.set` and `providers.update` from paired devices (§7.2 item 16) needs it.

## 37. Your pages' components in game (2026-11-20, D184)

In GraceUI 0.2.6 (no change of the ABI or the page data), your first request:

1. **Drawn in game**: a key-value list, a check list, stat tiles and a computed sentence (besides D181's tables and a
   statement), from your topic's body as the browser view reads it. The live feed and the log tail stay the browser
   view's for now.
2. **Watched while the page is open**: the menu sends your space a sub for each such topic of the open page (beside
   `settings`), and an unsub when the page, the space or the menu closes; answer it as you do the browser's (publish
   the state on the sub, and on each change). A topic the browser already watches reaches the menu at once.
3. **Until you publish**, the block says "Nothing to show yet." in both views (it used to say "Shown in the browser
   view." in game). Your `grace-dev --dump` goldens change: the components now show your fixtures.
4. Your other five requests (a field prop for one topic feeding several blocks, an empty-state text, newest-first log
   tails, a greyed page state, shortcut rows drawn as their control) change the page data or add a framework feature:
   they go to the owner and you as one write-up.

## 38. Proposal 0006, built (2026-11-20, G33, D185 to D189)

In GraceUI 0.2.7 (no change of the ABI; additions to the page data, checked by `tools/pages/build.py`):

1. **`props.field`** on a state component: the block draws that member of its topic's body (`system.status` can feed
   Status and Compatibility at once). A name of 1 to 32 of `a-z`, `0-9`, `_`.
2. **`props.empty`**: your words (1 to 80 characters) for a block whose topic has published nothing for it, such as
   "No problems". Before the topic's first state the block still says "Nothing to show yet."
3. **`props.newest_first`** on a log tail, for Logs.
4. **`space.state`**: declare it (a state topic, drawn by no component; it needs a fixture like any topic) and
   publish `{"greyed": {"<page id>": "<words>"}, "inactive": "<words>"}`. A page in `greyed` shows its words over it
   and its controls go inert in both views; `inactive` greys every other page; a page with neither is usable. Each text
   1 to 200 bytes. At L1, list the pages PAGES §4.4 greys, each with "EldenNet is inactive: reason"; at the title
   screen, Playthrough, History and Event monitor with "Load a character to see this". Commands still reach you: keep
   refusing what you cannot do.
5. **Shortcut rows** show their home's control in both views; ← and → change it, Enter follows its link.

Your `grace-dev --dump` goldens change where a page has a shortcut row (its control is drawn now).

## 39. §6.6's commands as you built them (2026-11-21, D190; proposal 0007)

1. **Recorded**: EldenNet sets and clears keys with `settings.set` and `settings.reset` on its secret settings, and adds
   and removes providers with `providers.add` and `providers.remove`; it uses no `secrets.set`, `secrets.clear` or
   `providers.update`. DESIGN §6.6 keeps its rows with a dated note (D190). When pairing comes, these are the commands
   to refuse from a paired device.
2. **Your AI pages' four requests** (a row action, a picker from a topic, a secret a row, a small form) are proposal
   0007 (G34), for the owner and you.

## 40. Proposals 0005 and 0007 approved (2026-11-21, G34, G35)

1. **G34 (proposal 0007)**, all four, with the picker's choices supplied by you through `choices_from` and checked at
   your one entry point. GraceUI builds them as 0.2.8 and tells you its version and ABI (unchanged, 1.2, as the
   proposal expects); until then your stand-ins stay. Then: a Remove on each provider row (`providers.remove` with
   `{id}` and `"confirm": true`), a model picker per job from a state topic you publish, a key field on each provider
   row (status only in the cell, the value never echoed), and the add-your-own form (`providers.add` with `{name,
   base_url}`).
2. **G35 (proposal 0005)**, as proposed: GraceUI resolves your chord, D-pad Up then View, at ABI 1.3 behind
   `has_cap("pad-chords")`. It is built for S4's second round, after your R1; until then `register_hotkey` answers
   `not_yet` for a chord, as today.

## 41. G34 built: GraceUI 0.2.8, protocol 1.2 (2026-11-21, D192 to D196)

ABI 1.2, unchanged. What your AI pages can now use, all optional, each checked at registration (a refusal names it):

1. **A button on each row** (D192): on the table's component block in your page data, not in the topic's body as
   proposal 0007 sketched (so that registration and the server know them): `"row_actions": [{"id": "remove", "label":
   "Remove", "command": "providers.remove", "key": "id", "tone": "destructive", "confirm": "<the words its
   confirmation shows>"}]`, 1 to 3 of them. A press sends `{"id": <the row's id>}`, with `"confirm": true` for a
   destructive one; the server refuses a destructive row command without it. The command must be in your `commands`.
2. **A picker** (D193): on a `text` setting, `"choices_from": "<a state topic you declare>"`, whose body is
   `{"choices": [{"value": "...", "label": "..."}]}` (values 1 to 200 bytes). Both views watch it while the page shows
   the setting; check at your entry point that a value is one of your choices. No `choices` beside it.
3. **A key on each row** (D194): on the table's block, `"row_secret": {"column": "key", "command": "providers.key",
   "key": "id"}`. The column's cells are its status, `"set"` or `""`, never the value. Saving sends `{"id": ...,
   "value": "..."}` (empty clears it). The server drops any body from that command's result: answer ok, or refuse with
   words that do not echo the value.
4. **A small form** (D195): a block `{"kind": "form", "command": "providers.add", "fields": [{"id": "name", "label":
   "Name", "max": 32}, {"id": "base_url", "label": "Base URL", "max": 200}], "submit": "Add"}`, 1 to 4 fields. It
   sends every field as text; the browser clears them when you answer ok and keeps them under your words when you
   refuse.

In game: row buttons are focus stops after a row's switch (a destructive one asks for a second press); a row key's
cell reads "Key: Set" or "Missing" with one line saying it is set in the browser view; a form reads "Filled in the
browser view:" and its labels; a picker steps with ← and →. Your page data that uses them should say `"minor": 2`.
When pairing comes, the commands of 1, 3 and 4 are the candidates to refuse from a paired device (proposal 0007 §5).

## 42. Your three display gaps (2026-11-21, D197, D198; GraceUI 0.2.9)

No change of the protocol (1.2) or the ABI (1.2).

1. and 2. **A row secret's cell** may now also say `"refused"` (shown "Refused", in red, the field kept to type a new
   one) or `"none"` ("Not needed", no field: a local server), beside `"set"` and `""` (D197). Still the status only.
3. **The changed mark** follows your settings body's `changed` list in both views (D198): list a picker's key there only
   when the player picked a model that differs from the preset's. A default that formats to nothing is no longer
   printed ("Default: ." is gone); say "Default: the preset's model." in the setting's help if you want it said.

## 43. A picker's empty default (2026-11-21, D199; GraceUI 0.2.10)

Your per-job pickers default to `""` (the preset's model). Both views drew that blank; they now show it as "Default"
and offer it first, so choosing it sends `""` back to you. Say in the setting's help what Default means (D198). Nothing
to change on your side.

## 44. A row secret's line (2026-11-21, D200; GraceUI 0.2.11)

In game, the line under a table with a row secret ("Key: set in the browser view.") is now left out when every row's
cell is `"none"`. Nothing to change on your side.

## 45. Sections as cards (2026-11-21, G36, D202; GraceUI 0.2.12, protocol 1.3)

ABI 1.2, unchanged. For AI › Models' per-job cards, a section in your page data may now carry, all optional:

- `"chip": "dialogue"`: 1 to 24 characters after the title, faint.
- `"status": {"topic": "health", "field": "dialogue"}`: a state topic you declare (not `settings` or `space.state`),
  its body or the member `field` names holding `{"word": "Ready", "tone": "moss"}` (moss, ember, glint or rot; any
  other tone is drawn glint). Nothing is drawn until you publish it.
- `"actions": [{"id": "prebake", "label": "Prepare lines now", "command": "pools.prebake", "tone": "secondary"}]`: 1 or
  2, a header action's shape and rules (a declared command; a destructive one with `confirm` words, sent with
  `"confirm": true`). Refuse it in words at your entry point when it cannot run now, as you planned.

Page data that uses them should say `"minor": 3`. The browser draws the actions and the status at the head's right; in
game they sit in the head, the actions as focus stops after the section's head. When pairing comes, `pools.prebake`
joins the commands to refuse from a paired device (proposal 0008 §7).

## 46. The browser view paces its subs (2026-11-21, D203; GraceUI 0.2.13)

The web shell now sends subs, unsubs and commands through one queue at 16 a second (the server still allows 20 and
drops the rest), so AI › Models' 14 topics arrive in about a second after connecting and none is lost. No change of
the protocol or the ABI, nothing to change on your side; your preview's own browser may keep its 16 a second.

## 47. Pad chords (2026-11-22, G35, D204, D205; GraceUI 0.2.14, ABI 1.3)

Proposal 0005 is built, as decided. For the chat box's gesture (your NPC §5.6, O11):

- Check `has_cap("pad-chords")`, then register the talk hotkey with
  `pad_chord = GRACEUI_PAD_CHORD(XINPUT_GAMEPAD_DPAD_UP, XINPUT_GAMEPAD_BACK)` (the anchor in the high 16 bits, the key
  in the low). The hotkey may keep its key too: the key and the chord are bound each on its own and either fires it;
  `GRACEUI_UNBOUND` means a default you named is taken (the log line says which).
- A mod connected with an ABI minor below 3 still gets `GRACEUI_NOT_YET` for a chord, as before, so re-vendor
  `graceui.h` at 0.2.14 (`GRACEUI_ABI1_MINOR` 3) and raise your GraceUI floor to 0.2.14 to use it.
- On the chord: one `GRACEUI_EVENT_HOTKEY`, as for a key; you ask for input on it with D176's events as on your talk
  key. View never reaches the game when the chord completes, and both buttons stay hidden until each is released;
  a chord broken before 0.4 s gives the game View as one tap. Nothing fires, and View reaches the game at once,
  whenever `request_input` would answer `not_now` (your `safe_context` failing among them), and while any holder has
  input.
- The owner tests with keyboard and mouse only (2026-11-22: no pad, VR set or handheld). GraceUI checks chords with a
  simulated pad, in unit tests and the harness on both toolchains (D205). What only a real pad shows (the 150 ms, 0.4 s
  and tap estimates, that D-pad Up then View is free in the game, that the late View opens the map, Steam's floating
  keyboard on a Deck) is for testers' machines in S4's second round and your matrix, not for the owner.

## 48. The Hotkeys page lists every hotkey; rebinding asked (2026-11-22, D206, G37; GraceUI 0.2.15)

- GraceUI › Hotkeys ships in 0.2 now, its table live: the menu's key, then every mod's hotkeys with its mod, the name
  you register it with, its key, its pad chord and its state (who took a default first). Nothing to change on your
  side: the name in `GraceUiHotkeyDesc.name` is what it shows, so give each hotkey a player's name ("Talk").
- `hotkeys.menu` is shown locked ("Later version") until a rebinding is decided: GraceUI 0.2 reads F5 alone.
- [Proposal 0009](proposals/0009-rebinding-hotkeys.md) (G37) asks where a hotkey is rebound. Its recommendation moves
  every binding to GraceUI › Hotkeys, which would retire `hotkeys.talk`, `hotkeys.skip_page` and `hotkeys.debug` as
  EldenNet settings (they become the defaults you register) and turn your Settings › Hotkeys into a link or a
  read-only list; its §8 item 5 asks your view. With its §5 (a), an ABI 1.4 `describe_hotkey` gives your call-out
  the key as the player bound it.
- A fix you rely on (D207): when your box of a holder's events was full, the holder's end could, rarely, be lost, so
  your chat box would not hear that it lost input. Since 0.2.15 the end always comes. Nothing to change on your side.

## 49. Rebinding hotkeys (2026-11-22, G37, D208 to D210; GraceUI 0.2.16, protocol 1.4, ABI 1.4)

The owner approved proposal 0009 as recommended, and it is built:

- **Every hotkey is changed on GraceUI › Hotkeys**, yours among them: a key, a pad chord, a reset, a key another has
  asked about and moved. The player's choices are kept in GraceUI's settings file under your mod's id and the action's
  id, and applied whenever you register the hotkey, so keep your action ids stable across releases.
- **Your key settings** (`hotkeys.talk`, `hotkeys.skip_page`, `hotkeys.debug`) would become the defaults you register
  (T, your skip key, F11), and your Settings › Hotkeys a link to GraceUI › Hotkeys, or a read-only list of yours. That is
  proposal 0009's §8 item 5, still yours to answer; GraceUI changes nothing of yours until you do.
- **Your words for a key** ("Press T to talk"): read it with `describe_hotkey` (ABI 1.4, `has_cap("hotkey-bindings")`),
  `key_text` and `chord_text` ready to show, and read it again on `GRACEUI_EVENT_HOTKEY_CHANGED`, which GraceUI sends only
  to a mod connected with `GRACEUI_ABI1_MINOR` 4 or more. Re-vendor `graceui.h` at 0.2.16 and raise your floor to use
  it; nothing changes for you until then.
- **The menu's key** (`hotkeys.menu`) is live: a player may move it from F5. A hotkey of yours on the new key loses it.
- **Protocol 1.4** adds `capture` (`key` or `chord`) to a row action, for any space's tables: the view takes it first
  and sends it as `value`; answer `confirm_required` with words to ask before a change, and the view sends it again with
  `confirm`. A row whose key cell is empty takes no row actions.

## 50. A wait handle for your events (2026-11-22, D212; GraceUI 0.2.17, ABI 1.5)

As answered on 2026-11-22, for your chat box's opening within 50 ms (your NPC §5.1):

- `wake_event(consumer, &event)` (`has_cap("wake")`) gives you a Win32 handle of your own to an auto-reset event that
  GraceUI sets whenever something waits for your poll: a hotkey's press or change, a holder's event, a view's watch,
  unwatch or command, the display event; and once when you ask, so your first wait polls what may already be there.
- T6: wait on it (with your 100 ms as the fallback), poll until `GRACEUI_EVENT_NONE`, then wait again. A wake with
  nothing to poll can happen; it costs one poll. Close the handle when you are done with it; GraceUI keeps its event.
- Under Wine in the harness, the waiting thread woke 1 to 5 ms after a hotkey's key was posted. Re-vendor `graceui.h`
  at 0.2.17 (`GRACEUI_ABI1_MINOR` 5) and raise your floor to use it; nothing changes for you until then.


## 51. The profile editor's needs brought up to date (2026-11-22, D213, G38; your S7.2.a)

- **D2's exception is recorded** (D213): the profile editor is the one content editor in v1, by your O43. Content packs
  stays read-only. The editor's pages, fields, checks, commands and draft helper are yours (S7.2.b; your NPC §4.7), and so
  are the rules the needs list asked GraceUI to change: SP1's `subjects` and the player's own text, SP4's people met and
  PV4's draft text (PAGES §4.8, §4.9).
- **The needs list** (GraceUI's `docs/profile-editor-needs.md`) is brought up to date with G20, O46 and O86 in proposal
  0010 §2. It stays as your input for S7.2.b.
- **What GraceUI would add**, put to the owner as G38 with proposal 0010 (protocol 1.5; no change of the ABI):
  - Topic families: your `profiles/<target>`, and also `named/<id>`, `journal/<id>` and `conversation/<id>`.
  - Master–detail in both views.
  - An editor block: eight field kinds, with your limits read from the member's body; check, save with `rev` and a new
    `conflict` code, reset and restore; a draft shown beside the fields, unsaved.
  - Slow commands, answered within 90 s, for `profile.draft`.
  - GraceUI's own text field in game.
- **Its §6 asks you four things:** whether the field kinds cover your NPC §4.5 and O46 fields, the seeds per key
  included; `doc` as `{field id: value}`, with you writing the TOML; check messages as `{field, item, level, words}` in
  the answer's body; and the draft's answer as `{draft, notice}`.

## 52. GraceUI's own text field in game (2026-11-22, D214, G38 (1) (a); GraceUI 0.2.18)

The first part of proposal 0010. No change of the protocol (1.4) or of the ABI (1.5): your pages work in game as they
are.

- **Typed in game now:** your `text` settings with no `choices_from`, your `secret` settings (masked and write-only:
  the field starts empty, a value is sent once, and the menu keeps only whether it is set), your forms (D195) and your
  tables' row secrets (D194). Your page data needs nothing new for any of them. The "Filled in the browser view" and
  "set in the browser view" lines went.
- **Search** in game opens with `/` or Ctrl+F. It finds the open space's settings, and Enter opens the row on its tab,
  its section and Advanced disclosure opened.
- **A shortcut row's link fixed:** on a page with tabs it now opens the row's own tab. Before, it opened the first tab.
- **Your forms' commands** are answered as before. On `ok`, the menu empties the form. On a refusal, it keeps the text
  and shows your words under the form.
- **Not yet:** Steam's floating keyboard for a pad (testers, D205), and the IME's composition drawn inside the field.

## 53. Topic families and master–detail (2026-11-22, D215, G38 (1) (a); GraceUI 0.2.19, protocol 1.5)

The second part of proposal 0010. No change of the ABI.

- **A family** is a state topic you declare with `family = true` in your page data. Its members, `<family>/<key>`, are
  topics of their own: you hear each watched and unwatched through `GRACEUI_EVENT_WATCHED` and `_UNWATCHED`, with its
  own id, as for any topic. You publish a member while it is watched; a state for an unwatched member is taken and
  dropped. Publish a member, never the family itself, which is refused. A key is a-z, 0-9, '.', '_' and '-', and the
  member's whole id is at most 64 bytes. Your `named/<id>`, `journal/<id>` and `conversation/<id>` fit as families
  `named`, `journal` and `conversation`, and `profiles/<target>` for the editor.
- **A page's `master`**: `{topic, key, detail, label, empty?, none?}`. The `topic` is a state topic whose body is a
  table's (`columns`, `rows`), `key` is the column holding each row's key, and `detail` is the family. The list is
  drawn at the left, its rows by their first column's words and their second's. Your page's own tabs and sections are
  the detail, and a component block whose `topic` is the family draws the chosen row's member. This is the shape for
  Named NPCs (the roster, then Profile, Allowances and Reactions), NPC types and Playthrough.
- **The first row is chosen** as soon as the list has one, and a page keeps its chosen row for the session. A row's
  key never goes into an address, browser storage or a log. A row whose key is not a member's is not listed.
- **Where proposal 0010 differs:** its §3.2 had master–detail as a block. It is the page's, so that your tabs are the
  detail.

## 54. Slow commands (2026-11-22, D216, G38 (1) (a); GraceUI 0.2.20, protocol 1.6)

The third part of proposal 0010. No change of the ABI but a constant in `graceui.h`.

- **Name `profile.draft` in your page data's `slow_commands`** (at most 8 of your own commands; never `settings.set` or
  `settings.reset`). GraceUI then waits up to `GRACEUI_SLOW_ANSWER_DEADLINE_MS` (90 s) for your answer, not 10 s, from
  the browser and from the menu alike. Past that it answers `internal`, as for any command.
- **While it waits,** in game the control that sent it reads "Working…" and takes no press; in the browser a form's
  button and a row's actions wait as before. The editor's draft button (part d) will show its own words.
- **Your other commands keep their 10 s.** A slow one still counts in a view's 20 a second and your queue of 32.

## 55. The editor block (2026-11-22, D217, G38 (1) (a); GraceUI 0.2.21, protocol 1.7)

The fourth and last part of proposal 0010, with your five additions (its §7). No change of the ABI.

- **Your Profile tab is an editor block**: `{kind = "editor", topic = "profiles", editor = {save = "profile.save",
  check = "profile.check", reset = "profile.reset", restore = "profile.restore", draft = "profile.draft",
  notes_label = ..., notes_max = 400}}`, save alone required, every command one of your own, and `profile.draft` in your
  `slow_commands` (the lint refuses a draft that is not slow). On a master page a block bound to any family of yours
  draws that family's member for the chosen row's key, so `profiles` with `key = "id"` on Named NPCs' list draws
  `profiles/<id>`; if a profile's target is ever not the row's key, tell me and I'll add a column for it.
- **Publish the document on the member**: `{target, rev, state: {word, tone, line}, draft_blocked, draft_help,
  fields: [...]}`. A field is `{id, label, kind, help, value, reference, reference_label, max_words, max_chars,
  max_items, min, max, choices, choices_from, locked, nullable}`; dotted ids (`public.summary`) are fine. Kinds: `line`,
  `prose` (one paragraph), `list` (items of words, or `{text, choice, key, locked}`), `choice`, `pick` (choices from a
  topic of yours, as D193), `number`, `switch` and `shown` (never sent back). `null` is "not set here", which is not
  empty, where `nullable` is true. A field GraceUI can't read (no id or label, an unknown kind, a value of another kind,
  a second of one id) is left out, never guessed at: check your documents with the lint's fixture and both views.
- **What you receive**: check and save `{target, rev, doc}`, where `rev` is the revision the player's first unsaved edit
  was made on and `doc` is every field but the shown ones, locked fields and locked items as you published them and each
  item's `key` sent back; reset `{target, all: true, confirm: true}`, after the player confirms; restore `{target}`;
  draft `{target, notes}`. Check everything at your one entry point: GraceUI holds only the caps it shows (`max_chars`,
  `max_items`, `min`, `max`, the notes' `notes_max`) and counts words.
- **What you answer**: a body with `messages: [{field, item, level: "error" | "warning", words}]` (no `field` for the
  whole file), shown under the field or the item in your words, never the offending text; a stale save as the new
  error code `conflict` (the view offers Reload); a draft as `{draft: {field: value}, notice}`, each proposal shown beside
  its field with Use this and Keep mine (one for a shown or locked field, or of another kind, is dropped). After a save,
  reset or restore, publish the document again with its next revision.
- **Unsaved edits** stay in the view's memory for the session, by the document's topic, through the menu's close and
  across pages; nothing is written until Save. A draft lives while its page is open.

## 56. A save's chosen row (2026-11-22, D218, your WHY§387; GraceUI 0.2.22)

No change of the ABI or the protocol.

- **When a save turns a `named.<param>` row into `mine.<id>`,** put `chosen: "mine.<id>"` in the save's answer body
  (`{"ok": true, "body": {"chosen": "mine.<id>"}}`). The view that saved chooses that row as soon as your list has it,
  whether your list's new state comes before the answer or after it; if the player chooses a row by hand in between, their
  choice stands.
- **The key** is a member's key of the page's master family, as D215's: `a-z`, `0-9`, `.`, `_` and `-`, the member's
  whole id at most 64 bytes. Anything else is ignored, as is `chosen` on any answer but a save's that is ok.
- **Focus** stays on Save, in game and in the browser, once the new row's profile is drawn; publish it when its member is
  watched, as for any row.

## 57. No second Esc after the box closes (2026-11-23, G39 (c))

The owner declined proposal 0011. Nothing changes in GraceUI, and nothing is asked of you but this:

- **NPC §5.7's second Esc goes.** Esc and the pad act on the chat box only while it is open: Enter sends the line, Esc
  (or the pad's B, as NPC §5.6 has it) cancels and closes the box. Once the box has closed, or the reply is out, Esc and
  the pad are the game's again at once. A reply still pacing after its box has closed finishes; no press stops it.
- **S11.4.d needs nothing of GraceUI's**: it can be marked dropped (G39), and WHY§437's third point answered by it.
- **The pad while the box is open** may work as the keys do (the owner: "You can implement gamepad buttons to work as
  such too, but we only care about while the chatbox is open"). Your box already takes the pad as a holder (D176's PAD
  events), so this is yours to map.

## 58. Search across spaces in game (2026-11-23, D219; GraceUI 0.2.23)

Nothing to change on your side. The menu's search in game now finds every space's settings, as the browser view's
already did: from EldenNet's pages a player finds GraceUI's Menu size, and from GraceUI's pages your settings, each named
by its space ("EldenNet › Pacing") and opened on its home page with its row focused. Your settings are found by their
labels, synonyms and keys, on the pages present in your increment, as before; give them the synonyms players would type.

## 59. The init's step, readable from outside (2026-11-23, D220; GraceUI 0.2.24)

From your package case A2's stall (GraceUI injected late, `install_runs` 0 for 240 s under load). Nothing to change; two
things you can use:

- **`GraceUI_Test_InitStep()`** in the test build: 0 before the init thread starts; 1 its fonts, 2 waiting for the
  game's window, 3 binding Direct3D, 4 reading the hook targets from a swap chain of GraceUI's own, 5 the input targets,
  6 the install, 7 hooked. Read it from any thread. `GraceUiTestState` does not grow, so your vendored `graceui_test.h`
  needs only the new declaration, if you want to call it, for example in a harness case that times out.
- **The spike observer** writes it in each state line as `init_step`, and `report.py` names the step in the hooks row
  when the host never hooked. An older test build leaves it out.

Also: `report.py`'s movement row now reads "once EldenNet's start is ready (S10.1.m)", as you asked, since R1 is retired
(O106).


## 60. Other devices at home: mark your sensitive commands (2026-11-23, G9, D221–D223; GraceUI 0.2.25, protocol 1.8)

G9 is built: with GraceUI › Browser view's Other devices switched on, a phone at home pairs once with a code shown in
game, then opens every space's pages as this PC's browser does. GraceUI refuses a paired device, with `not_now` and
"Only on the PC the game runs on.", every command its space marks sensitive. What EldenNet should do:

- **Mark them in your pages** (protocol 1.8, D81): `sensitive_commands = ["secrets.set", "secrets.clear",
  "providers.update"]` beside `commands` in your space's page data, and `sensitive = true` on any setting a device must
  never change (a provider's address, for example). Your secret settings and row-secret commands are sensitive already,
  without a mark. The page lint checks that each listed command is one of your space's and not a settings command.
- **Nothing reaches you** for a refused command: it is answered before your space sees it, before any confirmation is
  asked. So your one validating entry point (invariant 3) needs no device check of its own.
- **A paired device's view is otherwise this PC's**: the same topics, the same pages, the same commands. If a page of
  yours should not be read on a phone (PAGES' privacy rules), say so and we can add a mark for topics later; nothing
  in G9 asks for it.
- **Which view sent a command** (§7.3, D224): the `cmd` frame you get in `GRACEUI_EVENT_COMMAND` now carries `view`,
  `"game"`, `"browser"` (this PC) or `"device"` (paired at home), set by GraceUI from the channel and never taken from
  the view. Use it for rules of your own if you need any; the refusals above need nothing from you.
- **Your launcher's host** (G29 (a)) serves loopback only, as before: the home network stays in game at first (§7.2
  item 26). `ServerConfig.network_addresses` exists for tests only; leave it empty.

The test build adds `GraceUI_Test_GetPairingCode` and `GraceUI_Test_SetNetworkAddresses` (a test listens on 127.0.0.2,
never on a real address); your vendored `graceui_test.h` needs them only if your harness pairs a device.

## 61. Taking a file: `plugins.install` (2026-11-23, G28, D226–D229; GraceUI 0.2.26, protocol 1.9, ABI 1.6)

G28 is built: a space may take one file from the browser view on this PC, by `POST /upload` on the loopback listener
alone, with a one-use ticket bound to the session, the command and the file's size and SHA-256 (§7.2 item 18). GraceUI
checks the bytes on arrival and hands them to your space with the command; it keeps nothing afterwards. What EldenNet
should do for item 3 of the Plugins list above:

- **Declare the command** in your space's page data (D226): `file_commands = ["plugins.install"]`, and the same name in
  `sensitive_commands`. The lint refuses a file command that is not one of your commands, not sensitive, slow, or a
  settings command, and more than four of them.
- **Put the drop zone on the Plugins page** (D227): a section's block `{ kind = "upload", command = "plugins.install",
  submit = "Add file", accept = "…" }`, `accept` listing the extensions your plugins come in (such as ".zip"). The
  browser view draws a drop zone with that button on this PC; a paired device and the in-game menu show a line saying
  where to add the file instead. The file's name never leaves the page, so if you need a name, read it from inside the
  package. *(Since 0.2.185 it does where the block asks for it, with `file_name`: §221.)*
- **Read the file through ABI 1.6** (D228): build against `graceui.h` with `GRACEUI_ABI1_MINOR` 6, and give `poll` a
  file buffer in the event's `file` and `file_capacity`, either `GRACEUI_UPLOAD_MAX` bytes (32 MiB) kept for it or one
  grown when `poll` answers `GRACEUI_FULL`: then `frame_length` and `file_length` say how much each buffer needs, the event is kept, and
  the next poll with buffers that large takes it whole. A command with a file arrives as `GRACEUI_EVENT_COMMAND` with
  `file_length` above zero; its args are those the page sent (`{}` from the upload block). A mod built before ABI 1.6
  may not register file commands, and if your event has no room for a file GraceUI answers the command `not_now` itself.
- **Answer as for any command**: your `result` (ok, or an error with its words in `detail`) is shown under the drop
  zone. Run your validator before anything installs (your O67): GraceUI checks only the size and the hash against the
  ticket, never what the file holds. Zero your buffer once you are done with it.
- **Your launcher's host** (G29 (a)) links `grace-serve`, which serves the same route on loopback: there a file
  command's `SpaceEvent` carries `file`, the bytes behind a shared pointer, zeroed when its last holder lets it go.
- **Nothing reaches you** from a paired device, or from a `cmd` that names `plugins.install` without a file: GraceUI
  refuses both before your space sees them. The menu never sends it either, so name it in no action, row action, form
  or editor (the lint refuses that, D229): the upload block alone sends it.
- **Take the file promptly** (D229): one file waits for your space at a time, so a second gets `busy` ("Another file is
  waiting for this mod") until you have polled the first; and an event left on `GRACEUI_FULL` past its answer's
  deadline is dropped with its file, the view told it failed, so poll again with room at once.

## 62. The spike package: the first frames' step and GraceUI's log (2026-11-23, D230; GraceUI 0.2.27, test build)

For A1's next run, after its two crashes between GraceUI binding the swap chain and its first frame:

- **Repack with 0.2.27's test build and its grace-spike.dll.** Each state line carries `frame_step` (1 to 11, the steps
  of GraceUI's first frames, D230), and the observer writes a state line at once whenever it changes. `report.py` names
  the step in the drawing row of a run that drew nothing.
- **A second file in the run's folder, `graceui-log.txt`**: GraceUI's own log lines, copied by the observer as they
  come, numbered, and kept apart from `graceui-spike.jsonl`, whose words stay the observer's own. It holds GraceUI's
  text, numbers and mods' ids, never a path or a name (PV3). Your README's "send the files in the spikes folder"
  already covers it; say that it is there and may be read first.
- **`GRACE_SPIKE_STATE_MS=200`** in the run's environment puts a state line every 200 ms (200 to 60000; 5000 by
  default), so the last one before a crash is close to it.
- Your vendored `graceui_test.h` gains `GraceUI_Test_FrameStep`, `GraceUI_Test_LogCount` and
  `GraceUI_Test_GetLogNumber`; it needs them only if your own harness reads them.

## 63. The spike package: the fault recorder (2026-11-23, D231; GraceUI 0.2.28, test-only)

A1's and A0's four crashes faulted at address 0 in no module (Windows' Application Error events), which names no
caller. 0.2.28's grace-spike.dll records each fault a run meets, without handling it, so the next crash names the call
that went to 0:

- **Repack with 0.2.28's test build and its grace-spike.dll** (graceui.dll itself is unchanged since 0.2.27 but for its
  version). Each fault gives a `fault` line in `graceui-spike.jsonl` (the code, the access, whether the target was the
  null page, `frame_step`, the thread and the frames as fixed words with offsets) and its frames by module file name in
  a third file beside the report, `graceui-faults.txt`. Your README's "send the files in the spikes folder" covers it;
  it names third-party modules by file name, so the owner may read it first.
- **Routine faults appear too**, once each site and at most 64 a run: the game, its anti-tamper or a driver may raise
  and handle their own. `report.py` lists them under each run and judges none; a run that fell has its last one there.

## 64. A free port for your test runs, and grace-dev's dump of a master's detail (2026-11-23, D234; GraceUI 0.2.31)

Two small things you asked for (your WHY§524 and §526):

- **`GRACEUI_TEST_PORT=free`** in the environment of a process that loads GraceUI's test build serves the browser view
  on a loopback port the system has free, instead of the settings' 8642; a number from 1024 to 65535 names one. The
  settings file is never changed, so your editor's case need not write a port into GraceUI's `settings.json` any more.
  Read the port in use from `GraceUI_Test_GetServer` (its `port`). A release build ignores the variable.
- **grace-dev `--dump`** now draws a master list's chosen row's detail: it gives the page each topic it asks for until
  none is new, so a block bound to the master's family shows the first row's member, as the menu does. Your Named
  NPCs goldens should lose their "Nothing to show yet." lines once regenerated with this grace-dev.

## 65. A heap guard in the test build, for the quit's crashes (2026-11-23, D235; GraceUI 0.2.32)

You asked for it for spikes.6 (your WHY§539). Nothing changes for EldenNet's code; for the spike package:

- **Ship `graceui.pdb` with the test build's `graceui.dll`**, or keep it beside the build you package: a breach names
  the code that made the damaged block as offsets in graceui.dll, and the PDB of that very build places them
  (`llvm-symbolizer --obj=graceui.dll --relative-address 0x…`). It holds no machine path (`/pdbaltpath`, sources under
  `/src`).
- **A breach ends the run** with `0xE0475548` (GraceUI's own fail-fast; the launcher's crash record shows that code or
  a fail-fast's). The observer's `graceui-spike.jsonl` then has a `fault` line with `heap_guard` (the breach, the
  block's size, `made_at`), and `graceui-faults.txt` the same with modules' file names. With no `heap_guard` line, a
  crash at the quit was not a block of GraceUI's own found damaged.
- `GRACEUI_TEST_HEAP_CHECK_MS` (100 to 600000; 5000 by default) sets how often GraceUI's thread checks every block.
  The guard costs memory (up to 64 MiB of freed blocks kept, and 96 bytes a block) and some time at each allocation;
  the present thread allocates nothing after warm-up, so frames are not slowed, but GraceUI's warm-up takes longer
  (under Wine a notice came 30 to 80 frames later). If one of your GraceUI cases counts warm-up frames, set
  `GRACEUI_TEST_HEAP_GUARD=off` in its environment (read at graceui.dll's first allocation); leave the guard on for the
  spike runs.

## 66. The owner's spikes.5 findings: the pointer, and the typing test's mouse (2026-11-23, D236; GraceUI 0.2.33)

From the three things the owner saw by hand in spikes.5 (your message of 2026-11-23):

- **The pointer no longer snaps back to the centre** a second after the mouse stops, in the menu and in a panel that
  holds the mouse. Nothing for EldenNet to change: a panel of yours that takes the mouse gets the same pointer.
- **The observer's typing test (F9) takes the keyboard and the pad only**, as your chat box does (O113); the mouse
  stays the game's, so the camera may turn during it. The owner's question in GraceUI's `tools/grace-spike/README.md`
  is now only whether the Tarnished stayed still. If EldenNet's spike package carries its own copy of that checklist,
  bring it into line.
- **The highlight border was the focus ring**, drawn from the menu's open and while the mouse was used. The owner
  decided (GraceUI's G42) that in game it shows only once a key or the pad is used and goes with the mouse, as in
  the browser view (D237). Your space's pages in GraceUI's menu follow it; nothing for EldenNet to change.

## 67. The window's focus and the presses that reach the game, in the spike report (2026-11-24, D238; GraceUI 0.2.34)

For A1's missed presses (your spikes.6 report): nothing in EldenNet changes. The test build's state lines gain
`window_focus` (foreground, active, focused; focus gained, lost; the game activated, deactivated) and `free_downs` (the
presses that reached the game with no holder: DirectInput keys and buttons, window keys and buttons), and `report.py`
lists them. If the launcher's run notes ask the owner what happened, asking roughly when a press did not register lets a
state line place it.

Then, from the owner's answers (a missed press worked when pressed again, so the window had the keyboard), D239 adds to
the same state lines each input detour's longest call and its calls over 2 ms and 8 ms (`stall_max_us`,
`stalls_over`), the longest gaps between the game's DirectInput reads and those over 100 ms (`poll_gaps`), the heap
guard's longest time in a detour and its longest check (`guard_in_detour_us`, `heap_check_us`). For the next A1, the
owner's rough time of a missed press, set against the state line near it, says whether a read came late.


## 68. One hook holder, shown at run time, and a mod beside a second copy (2026-11-24, D240; GraceUI 0.2.35)

For v0.1's exit check S10.3.d (your request of 2026-11-24): nothing in EldenNet's code changes; your harness's case
reads these from GraceUI's test build.

1. **A second copy** from another folder, asked as a mod carrying a private copy would ask it
   (`GraceUI_RequestApi(1)`), answers null every time. Its `GraceUI_Test_GetState` says `host` 4
   (`GRACEUI_TEST_HOST_IDLE_COPY`) with no init thread, install run or hook; the active copy's says `copies_named` 1,
   its hooks unchanged, and shows one notice of its own (owner 0, `GRACEUI_TONE_WARNING`): "A second copy of GraceUI was
   loaded from another folder and is idle: " and its name relative to the game's folder, never a path; its log has one
   line, "a second copy of GraceUI is loaded, and idle: " and the same name. A copy is named at the active copy's next
   request, or when it is asked first itself. The first `GraceUI_RequestApi` in the process takes the mutex: the copy
   asked second is the one that idles, whichever folder it is in.
2. **Where each hook leads**: `GraceUI_Test_GetHookLead(index, &lead)`, in `GraceUI_Test_GetHookName`'s order, says
   whether the hooked function's entry leads now to that copy's own detour (`leads_here`), the jumps followed
   (MinHook's are two), and the module it leads into (`module_base`, its `HMODULE`; `module`, its base name). Every
   function on D102's list leading into the active copy, and none read in the idle copy, is "one hook library in the
   process" at run time; a hook laid over one of GraceUI's shows as leading into its own module.
3. **GraceUI's harness** now runs a mod of your kind beside a second copy, each way round (copy-beside-mod and
   copy-beside-mod-reversed): its panel, hotkey, input holder and danger close carry on while the other copy idles, and
   `graceui_sys_find` asked afresh answers the active copy's table, as does its scan past an idle copy that holds the
   name graceui.dll. Under Wine `GetModuleHandleW(L"graceui.dll")` answered the active copy each time; Windows may
   answer the one loaded first, which is why the scan's case is checked by itself.

## 69. EB Garamond Italic in GraceUI's folder, for the Tarnished's lines (2026-11-24, D241; GraceUI 0.2.36)

For S11.4.c's italic lines: GraceUI 0.2.36 ships `fonts\EBGaramond-Italic.ttf` beside the Regular you read now, from
the same pinned commit and under the same `EBGaramond-OFL.txt`. Register it as a third `GRACEUI_FACE_SCALED` face (at
your lower third's size), read from GraceUI's folder in your registration window as you read Regular; you register two
of your eight faces, so nothing else changes. An older GraceUI has no such file: then register none and draw the
Tarnished's lines upright, or set your floor to 0.2.36. The panels' rounded corners need nothing of GraceUI's: the
checker takes any triangles on your own texture, so corners made as Dear ImGui makes them (a fan of points per corner
and a half-pixel fringe fading to nothing by vertex alpha, on your white texel) pass as they are.

## 70. The menu's pad mode (2026-11-24, D242; GraceUI 0.2.37)

Nothing for EldenNet to change. In game, GraceUI's menu now follows the last device used: after a pad press its key
hints are the pad's buttons, in GraceUI's own glyphs, for your space's pages as for GraceUI's; Y opens search, View
hides and shows the hints, and the right stick scrolls the page. Your own panels (the chat box, the lower third, F11)
draw their own hints, as before. For your harness: `GraceUiTestMenu` gains `pad_mode`, `hints_shown` and `footer` (the
footer's words as drawn), and `GraceUI_Test_GetMenu` now fills as far as your struct's size reaches, so a harness built
against an older `graceui_test.h` still reads the menu; `GraceUI_Test_PadState` gives a whole pad, sticks and triggers
included, should a case of yours need the right stick or a trigger.

## 71. What pressed a hotkey, and the notice when GraceUI's own copy idles (2026-11-24, D243, D244; GraceUI 0.2.38)

Your three points of 2026-11-24.

1. **What pressed a hotkey (ABI 1.7).** `GraceUiEvent.hotkey_by` (the word that was `reserved3`, so your event of 1.2's
   size or more holds it) says what made the presses a `GRACEUI_EVENT_HOTKEY` counts: `GRACEUI_HOTKEY_BY_KEY`,
   `GRACEUI_HOTKEY_BY_CHORD`, or both if both came before your poll. Check `has_cap("hotkey-by")`; an older GraceUI
   leaves it 0. Your chat box can log `via=pad_chord` for the chord and arm the swallow of T's character only when the
   key's bit is set. Re-vendor `graceui.h` (GRACEUI_ABI1_MINOR 7).
2. **Wine's lookup by name.** Your case's result is recorded in D240: Wine answered the copy loaded first there, the
   active copy in GraceUI's own scenarios; nothing relies on either, and graceui-sys's scan covers both.
3. **The notice's words.** When GraceUI's own copy (`GraceUI\graceui.dll`) is the one that idles, its notice now
   reads "GraceUI's own copy is idle: another copy was started first and is in use, <its name>. Remove that copy to use
   GraceUI's own.", naming the copy in use, the one to remove; the log line says the same. Your -second-copy-first case
   reads the new words there; the other order's are unchanged.

## 72. Your preview's three findings in the menu (2026-11-24, D245; GraceUI 0.2.39)

1. **The links back follow your increment.** On GraceUI's own pages, your categories at the rail's head now leave out
   a category with no page in your space's increment, as your own rail does, and each links to its first page present.
2. **The rail's ring shows whole**, inside the rail at the display's left edge.
3. **A related row's words clear its ring**: they start 12 px (at scale) inside the row, centred in its height.

For your goldens: any of your pages with a Related card moves by those rows' words alone (each label, description and
arrow), in grace-dev's dumps as in GraceUI's own; regenerate them at 0.2.39. Nothing else moves.

## 73. The menu's key hints as key caps (2026-11-24, D246; GraceUI 0.2.40)

GraceUI's menu now draws its keyboard hints as §3.8's key caps: each key in a cap, its label beside it. So:

1. **Your goldens' footers move** (grace-dev's dumps of your pages, and any of GraceUI's): regenerate them once, at
   0.2.40, rather than at 0.2.39; with 0.2.39's Related rows, nothing else moves.
2. **A test that looks for a whole hints line** on the screen (`GraceUI_Test_MenuShows("Enter  Save    Esc  Cancel")`)
   no longer finds it in one text: read `GraceUiTestMenu.footer` instead, which holds the line's words as before. A
   label alone ("Cancel") is still drawn as its own text.

## 74. The key caps' arrows drawn (2026-11-24, D247; GraceUI 0.2.41)

A key cap in the menu's footer now draws its arrows (← ↑ → ↓) as shapes, a shaft and a head centred in the cap,
instead of the mono face's small, low glyphs. So:

1. **Your goldens' footers move once more**, where a footer has an arrow in it ("← →  Change", "↑ ↓  Move"): each
   arrow is now a `fill` and a `tri` line instead of part of a `text` line, and those caps are wider. Pin 0.2.41
   rather than 0.2.40, and regenerate them once.
2. **Nothing else changes**: `GraceUiTestMenu.footer` and the view's `footer()` hold the keyboard's hints line as
   before, and the Related card's arrow and every other arrow in the menu's words stay text.

## 75. The rail's foot, and empty words without "yet" (2026-11-24, D248, D249; GraceUI 0.2.42)

Your two questions from Content packs. So:

1. **Your foot categories** (Settings, Docs, Content packs) can say `"foot": true` in their `[[category]]`, at
   protocol 1.10. They must come after every other category: the lint and registration refuse a foot category before
   one that is not. Both views then pin them to the rail's bottom under a rule, above GraceUI's own link, and with
   GraceUI's page open they are links at GraceUI's foot. Your goldens' rails move where you mark them.
2. **The default empty words** are now "Nothing to show.", without "yet", in both views. Your blocks with words of
   their own (`props.empty`) don't change.
3. **The protocol is 1.10**: the welcome and hello say "1.10". A space built for 1.9 runs unchanged.

## 76. A filter bar on a table or a master list (2026-11-24, G43, D250; GraceUI 0.2.43, protocol 1.11)

The owner chose G43 (a). So, for Requests (0.2), Named NPCs and Memories (0.3):

1. **Give the table block, or the page's `master`, a `filter_bar`**: `filters` (up to four, each `{column, label}`),
   `sort` (up to four, each `{key, label, direction}`, `direction` "descending" or left out for ascending; the first is
   the default), and `search` (`{columns, label}`, one to four columns; never one holding chat or story text). Column
   and key names are lowercase names (`a-z`, `0-9`, `_`). A `filter_bar` block of its own is refused.
2. **Put your hidden sort keys in each row** as numbers (`last_met_s`, `first_met_s`, `at_ms`, `first_token_ms`,
   `total_ms`, `tokens`, a memory's time and weight). A row without the key sorts last in either direction.
3. **Nothing comes to your space**: filtering and sorting happen in the view, so no command needs handling. Your row
   actions still receive their own row's key.
4. **Your goldens move only where a page carries a bar.** The protocol is 1.11.

## 77. Documents, a prose form field and the report preview (2026-11-24, G44, D251; GraceUI 0.2.44, protocol 1.12)

The owner chose G44 (a). So, for Docs and Tools › Bug report (0.2), both drawn in game too from now:

1. **Docs is a master page.** Its `master` topic's rows are `{id, title, headings}`, `headings` one string of the
   document's headings (joined as you like, such as " · "), and each document is the family member `<detail>/<id>`,
   `{"title": "...", "blocks": [...]}`. Its one section holds one block, `{ kind = "document", topic = "<detail>" }`,
   alone: the lint and registration refuse a document block anywhere else or beside another block.
2. **Blocks**: `{"heading": "...", "level": 2}` (or 3), `{"paragraph": spans}`, `{"list": [spans, ...], "ordered":
   false}`, `{"note": spans}`, `{"code": "..."}` and `{"table": {"columns": [{id, label}], "rows": [...]}}`. Spans are one
   string, or a list of `{"text": "..."}`, each with at most one of `"strong": true`, `"code": true`, or `"doc": "<id>"` with an optional
   `"heading": "<its words>"`. Never a URL. A link to a document your list does not hold is drawn as plain words; a
   heading the document lacks opens it at its top.
3. **Limits**: 64 KiB of JSON a document (beyond it the reader says the document is too large to show), 400 blocks,
   2000 characters a paragraph, item or note, 120 a heading, 16 KiB a code block (your licence texts fit), 100 items, 8
   columns, 200 rows. A block that breaks a rule is left out, the rest drawn.
4. **Search** is the list's own: give the master `filter_bar = { search = { columns = ["title", "headings"], label =
   "Find a page" } }` (D250), and a document is found by its title or a heading, never by its body. The global search
   (D219) is unchanged: it indexes page data and never a topic, so it does not reach documents.
5. **"What happened" is a form field with `prose = true`**, its `max` up to 2000; the caution goes in the section's
   `description`. A form sends every field, an empty one as `""`, in both views.
6. **The bundle's preview is `{ kind = "component", component = "report_preview", topic = "...", command = "..." }`.**
   Its topic's body is `{"parts": [{"id", "label", "optional", "included", "fields": [{"label", "value", "code"}]}]}`;
   `"code": true` draws a field in the mono face with its line breaks (your recent log lines). An optional part's switch
   sends your command with `{"id": "<part>", "on": true|false}`: declare it in your commands, never as a file command.
   The view changes nothing itself: publish the body again with the part's `included`, and a part left out is then drawn
   in the muted ink with its fields hidden. Your scan before copying or saving stays a check list beside it.
7. **Your goldens move only where a page carries these.** The protocol is 1.12; no change of the ABI.

## 78. Quick switches and Live updates (2026-11-24, G45, D252; GraceUI 0.2.45, protocol 1.13)

The owner chose G45 (a); this is its first step. So, for Home, Requests and Pause AI (0.2):

1. **List your quick switches in `[space]`**: `quick = [...]`, up to 12, in the order shown. A setting's is
   `{ key = "features.chat" }` alone: a switch or a choice of yours, shown with its own label and "Lives in" its home.
   Pause AI is a session switch: `{ id = "pause", label = "Pause AI for this session", command = "<yours>",
   state = { topic = "<a state topic of yours>", field = "<a boolean member>" }, home = "home" }`, all on one line in
   TOML. Its command is neither a settings, a file nor a slow command.
2. **Answer the switch's command** `{"on": true|false}` and publish the state topic with the field changed: the view
   shows only what you publish (invariant 1), and "Not known yet" until it has come. In game that topic is watched on
   every page, so publish it on watch.
3. **Say `live = true` on Home and Requests** (and later Events): pages whose topics move by themselves. The player may
   then pause them or slow them to once every 5 s; nothing changes on your side, and your settings, editors, choice
   lists and the answers to the player's own commands are never held.
4. **In game, Start opens the quick switches** from anywhere and never reaches the game; in the browser they are under
   the top bar's power button. Your goldens move where a page is live or your space has quick switches (the top bar's
   pills). The protocol is 1.13; no change of the ABI.

## 79. Two fixes your 0.2.44 pin found (2026-11-24, D253; GraceUI 0.2.46)

1. **In game, a document's member is watched now**: Docs shows each document. Your docs golden from grace-dev's dump
   follows; nothing in your page data changes.
2. **A report preview's fields wrap in game and keep their line breaks in both views**, so "What happened" shows whole.
   Nothing changes on your side. The protocol stays 1.13.


## 80. A space's scope, and tables read a page at a time (2026-11-24, G45, D254; GraceUI 0.2.47, protocol 1.14)

G45's second step, in the formats your session gave (proposal 0014 §7). So, for the Journey and History (0.3):

1. **Name your scope in `[space]`**: `scope = { label = "Journey", topic = "journeys" }`. With no `field` the topic's
   whole body is the scope: `{"choices": [{"id": "j1", "label": "<the character's name> · Journey 1"}, {"id": "j0",
   "label": "…", "read_only": true}], "current": "j1"}`. An id names a member: not empty, at most 64 bytes, no slash;
   at most 32 choices are read. Its labels show only in the chooser and in a read-only journey's line (below), never in
   a title, an address or a log, as PV2 wants.
2. **Say `scoped = true` on History's pages, Playthrough and Named NPCs.** On such a page a block bound to a family
   draws its member for the journey in view (`playthrough/<journey>`, `memories/<journey>`), watched like any member,
   so publish an earlier journey's only while it is watched. Named NPCs' master list may be the family itself
   (`topic = "characters.named"`): the view reads `characters.named/<journey>`, and leave Nearby out of an earlier
   journey's member, as you planned. The master's detail family still follows the chosen row.
3. **A choice marked `read_only`** greys the page, as your `space.state` words would, with "<its label> is read only."
   Your own `space.state` words, where you give them, come first.
4. **A paged table**: a table block with no topic and `page = { command = "history.page", args = { view = "events" },
   changes = "<a state topic of yours>" }`; or a page's master list with `page` in place of its `topic`. The command
   is declared as any of yours, not a settings, file or slow command. You receive your args and `filters` (each filter's
   value by its column), `sort` (`key`, `direction`), `search` (trimmed, only if it holds words), `scope` (the journey,
   on a scoped page) and `cursor` (Show more's, as you gave it in `next`). Answer in the result's body `{"columns",
   "rows", "next", "total"}`; the view reads at most 200 rows, shows "1,234 in all" from `total`, and offers Show more
   while there is a `next`. Refuse with your words in the detail ("Load a character to see this.") and they stand in for
   the rows.
5. **Nothing is asked before your scope's topic has come** on a scoped page, so publish `journeys` on watch. Any change
   of filter, sort, search or journey asks for the first page again; a late answer is dropped by the view. When the
   `changes` topic's body changes, a table showing its first page asks for it again; one showing more says "New rows ·
   Show". Live updates holds that topic while it holds (D252).
6. **A filter on a paged bar names its choices**: `choices = [{ value = "…", label = "…" }]`, or `choices_from =
   { topic = "<yours>", field = "<a list>" }` (strings, or `{value, label}`), for your regions entered. The bar shows no
   "N of M shown" line, since you filter. The browser sends a search 300 ms after the typing stops; the game when the
   field closes.
7. **grace-dev** can preview a paged page: a scenario reaction may answer `{"body": {...}}`, the same page whatever is
   asked. The protocol is 1.14; no change of the ABI. Your goldens move on scoped and paged pages (the chooser's pill,
   "Loading…" until a page comes).

## 81. Four fixes to the scope and paged tables (2026-11-24, D255; GraceUI 0.2.48)

Found by a review of 0.2.47's code; nothing changes on your side, and the protocol stays 1.14.

1. In game a late answer to a page asked before the menu closed is never drawn as the page asked now.
2. In the browser a refused page (History's "Load a character to see this.") asks again when your `changes` topic
   moves, as the game does, so publish that topic when a character loads.
3. A refused Show more shows your words at the list's foot, the rows kept.
4. `total` must be a whole number (at most 2^53 − 1) to show as "N in all"; anything else shows no count.

## 82. Your four points from the 0.2.46 pin (2026-11-24, D256; GraceUI 0.2.49, protocol 1.15)

1. **Docs within the limits.** What is out of view costs no vertex now, so grace-dev's dump of Docs passes its check;
   drop the exit you took for Docs. In game Docs drew already (the menu's own list is not checked as a mod's is), and
   now costs only what shows.
2. **A page opens at its top.** Requests and Home open on their first card's label, the header in view, rather than
   on Related; focus does not jump when the filter bar comes. Your goldens of ai.requests and home move by their focus.
3. **A row drawer**: mark a column of a table's body `"drawer": true` (Why, Text shown) and it leaves the row for the
   row's drawer, label above words, line breaks kept. In game the row is a stop; Enter opens its drawer, Esc closes it.
   In the browser a mark at the row's start opens it. Give each row an `id` so its drawer follows it. No minor: an
   older GraceUI shows the column on the row.
4. **A header switch**: in a page's `actions`, `{ id = "pause", label = "Pause AI", command = "ai.pause",
   tone = "secondary", state = { topic = "status", field = "ai_paused" } }` (TOML on one line). It shows your
   `status.ai_paused`, "Not known yet" until it comes, and sends `{"on": ...}` flipped; not destructive, not
   confirmed, and not on a section. Page data using it is minor 15.

## 83. Your streams in game, and a filter bar on a stream (2026-11-24, D257; GraceUI 0.2.50, protocol 1.16)

1. **Logs, and any live feed or log tail of yours, show in game now**, where they said "Shown in the browser view.": each
   row's `time` and `line`, the newest 200 rows. Nothing changes on your side: the topic is watched with its page, and
   a new watcher gets the rows you send it as now. Your goldens of pages with a stream move.
2. **A filter bar on a stream**: `filter_bar = { filters = [{ column = "level", label = "Level" }], search = { columns =
   ["line"], label = "Find in the log" } }` on Logs' `log_tail`, with a `level` field on each row (`error`, `warning`,
   `info`, `debug`, `trace`); no sort (the rows come in time's order). Both views filter what they hold. Page data with
   it is minor 16.

## 84. Workshop's gate: a page in the browser alone, shown with a setting, gated, with a ribbon (2026-11-24, D258; GraceUI 0.2.51, protocol 1.17)

For Tools › Workshop (PAGES §4.6.8, SP8), four fields on its page:

```toml
browser_only = true                 # absent in game: rail, search, Related
shown_with = "debug.panel"          # present in both views only while the switch is on
gate = { words = "Workshop shows unfiltered data and contains spoilers. Open it for this session?", confirm = "Open Workshop" }
ribbon = "Spoilers"                 # a band at the page's top while it is open
```

The gate stands in for the page once a browser session, and nothing of the page is drawn or watched until it is
confirmed. No setting and no quick switch may have a browser-only page as its home. Page data with these fields is
minor 17. The words above are only an example: they are yours to write.

## 85. A panel drawn in each frame: `on_present` (2026-11-24, D259; GraceUI 0.2.52, ABI 1.8)

Your subtitles' fades and world labels can now follow every frame, rather than your T6's ten submits a second (your
WHY§364 (3)). Opt in per panel, from your own thread, once `has_cap("on-present")` says yes:

```c
GraceUiPresentHook hook = {sizeof hook};
hook.vertex_capacity = 4096;  /* the most your per-frame list holds: 1 to a submission's bounds */
hook.index_capacity = 6144;
hook.command_capacity = 16;
hook.callback = &subtitles_on_present;  /* uint32_t (void* user, const GraceUiPresentFrame*, GraceUiDrawList*) */
hook.user = &subtitles;
api->set_on_present(me, subtitles_panel, &hook);
```

- **Each frame the panel is shown**, on the game's present thread, the callback is told the frame's number (it rises
  by one in each frame a callback can be called in), a steady time in µs, the delta (1/60 at first, at most 0.25 s
  after a pause; the time is the clock), the panel's place and size, the display's size, `flags`
  (`GRACEUI_PRESENT_MENU_OPEN` while GraceUI's menu is open), and `spent_us`: what your callbacks took together in the
  frame before, in microseconds on GraceUI's clock, as your budget weighs them (0 if none ran then). So you need not
  time yourselves: keep `spent_us` by `flags` for PAGES' frame cost with the menu open and closed, your own
  callbacks' alone. It answers `GRACEUI_PRESENT_KEEP` (your
  last submitted list is drawn) or `GRACEUI_PRESENT_DRAW`, having filled `list` with arrays of your own that hold until
  it returns. GraceUI copies that list into the room it reserved, checks it as `submit` does and draws it in that frame
  alone. A list that does not fit or fails the check is not drawn (your submitted one is), and is logged once.
- **What the callback must not do**: wait, lock, allocate per frame after its first frames, or let an exception out.
  It may not call GraceUI either: every slot but `has_cap` answers `GRACEUI_REFUSED` from inside it. So it reads only
  what your T6 has already left for it (your newest snapshot, by an atomic pointer), and lays out from glyph tables
  fetched beforehand.
- **Budget**: your callbacks together get 0.5 ms a frame (EST). Over that for 120 frames running, or an exception, and
  all of them are suspended for the session. GraceUI names EldenNet in one notice, your panels draw their submitted
  lists, and `set_on_present` answers refused for a callback, even after you connect again (clearing one is taken). So keep submitting a sensible list: it is
  what players see if the callback is ever suspended.
- **Clearing**: `set_on_present` with a null callback, and `disconnect`, return only once the callback is not running
  and can never be called again. After that you may free `user`. Each waits for the frame being drawn to end, however
  long it takes, so never call either from DllMain; GraceUI's present thread never waits for you.
- **Setting a callback closes your registration window**, as your first `submit` does: register your textures before.
  Up to 4 callbacks a mod and 8 in all (EST).
- **Nothing changes for a mod that does not opt in**, and nothing in your page data. A mod built against ABI 1.7 sees
  the same table, one slot shorter.

## 86. Your 0.2.46 build's in-game points: a table's columns, wrapped sentences, a tile's unit (2026-11-25, D260; GraceUI 0.2.53)

Points 1, 2 and 4 of your message of 2026-11-24; point 3 is §85's `spent_us` and `flags`. Nothing changes in your page
data or the ABI.

- **A table in game** now has one header line of its columns' labels. Each column after the first has a slot of its
  own, and a `numeric = true` column is right-aligned in it, as in the browser. A row missing a cell leaves that slot
  empty, so Traces' four times stay under their own labels. With too many columns for slots of a readable width (64 px
  at the effective scale), there is no header and each value follows its column's label: "First token 0.04 s  ·
  Reply 0.64 s". A row secret's status in its slot is its words alone; its label is in the header.
- **A `computed_sentence` and a section's description** wrap to their card, as the report preview's fields do.
- **A stat tile's `unit`** is drawn after its value in the small face, muted, as the browser's `tile__unit` draws it:
  "21 of 24" large, "shown" small.

## 87. The rest of the in-game texts wrap (2026-11-25, D261; GraceUI 0.2.54)

After §86, four texts were still cut at one line in game. Each now wraps: a page's description, a `statement`, a
`key_value_list`'s value (in its two thirds of the row, the row growing to hold it) and a focused setting's help line.
A check list's detail stays on its label's line. Nothing changes in your page data.

## 88. Your 0.2.53 pin's six points (2026-11-25, D262; GraceUI 0.2.55, protocol 1.18)

Each point as I answered it on 2026-11-25. Only point 2 adds anything to your page data. A space that uses it asks
for GraceUI 0.2.55 (protocol 1.18): an older GraceUI refuses `choices` on such a bar when you register.

1. **grace-dev's dump shows a stream as the game draws it.** A topic fixture that is a list goes to the view as the
   menu's copy, `{"rows": [...]}`, with its newest 200 rows alone, so your goldens of Logs show its rows.
2. **A filter's own choices on any bar.** A filter on a bar that GraceUI filters itself (a table or a master list
   read whole, a log tail, a live feed) may give `choices = [{ value = "warning", label = "Warnings" }, ...]`. It
   then offers those values in that order, in your words, and filters by value as before. A row whose value is not
   listed shows under All alone. GraceUI never words your levels itself. `choices_from`, a state topic's list, is
   still only for rows read a page at a time, where a filter names one or the other; the lint and registration
   refuse it on any other bar.
3. **No drawer on an empty row.** A row whose drawer columns are all empty or missing has no mark and no focus stop in
   game, and no Details button in the browser. The mark's room stays on every row, so the columns still line up.
4. **A stream's bar comes before its rows.** A log tail's or live feed's filter bar is drawn before any row has come,
   over its empty words, in both views, as a paged table's is. A page's first focus no longer depends on whether the
   browser has fed the stream.
5. **First focus goes to the page's body.** In game, a page's first focus is its body's first control, never a header
   action, so a stray Enter after F5 cannot pause AI. ↑ and the pointer reach the header's actions. On a page whose
   controls come with a topic, focus starts on its first section's label and stays there when they come (D256), so it
   never rests on a header action. A header action takes the first focus only on a page with no section or tab. This
   amends D256's (2). It also changes what I told you: I said a page whose only controls are its header actions would
   focus the first of them. But when a page opens, GraceUI cannot tell such a page from one whose controls have not
   come yet.
6. **Slots are sized by need.** Each column's slot in an in-game table is as wide as its widest words, label or cell,
   where the room allows. Narrow columns take what they need and the wide ones share the rest; the first column keeps
   its third. A cell still too long ends in "…". The slots follow the rows held, so in a live table a slot can widen
   when a wider value comes; I took that over cutting your addresses.

## 89. Your Bug report's Copy and Save (2026-11-25, D263; GraceUI 0.2.56, protocol 1.19)

This is proposal 0015, as you answered it. Your floor for it is GraceUI 0.2.56: an older GraceUI refuses `share` on a
block when you register.

- **Your block**: `{ kind = "component", component = "report_preview", topic = "report", command = "report.part",
  share = { copy = true, save = "report.save" } }`. `report.save` must be one of your declared
  `sensitive_commands`, and must not be a file command. The block's topic must be a topic of its own, not a family,
  since Save sends `{}`. It may draw a field of the topic's body with `props.field`. Drop `report.copy`: GraceUI copies in both views and sends
  you nothing after a copy.
- **Your body**: give `share` only once your first `report.build` has passed its scan. It is either
  `{"text": "<the whole report, LF line ends>", "file": "eldennet-report-2026-11-25.txt"}` or
  `{"blocked": "Remove the path in What happened before sharing."}`. The text is yours alone: GraceUI never composes,
  changes, stores or logs it. It may be at most 256 KiB. The file name is 1 to 64 of a-z, 0-9, -, _ and ., ending
  .txt. A share whose text or name breaks these rules is dropped whole. Without a share, or with a blocked one, Copy
  and Save are greyed, with your blocked words under them.
- **In game**: Copy puts your text on Windows' clipboard on the press alone and reads "Copied" for 2 s. Save sends
  `report.save` with `{}`. You write the file where you keep your reports and answer with a `detail` that names it
  relative to the game's folder, for example "Saved as EldenNet\Reports\eldennet-report-2026-11-25.txt." GraceUI shows
  those words under the button. A refusal's words show there instead and stay until Save is pressed again, even if you
  publish the report meanwhile; focus returns to Save. A click on Copy copies as Enter does.
- **In the browser on this PC**: Copy uses the browser's clipboard. Save downloads your text under your file name.
  Neither sends you anything, so you never see `report.save` from the browser.
- **On a paired device**: neither button is drawn. GraceUI's server leaves `share` out of every body it sends a device for
  any topic a report preview draws, at the field the block names, so your text never reaches one. The parts and their switches still go to a device, as now.

## 90. This-PC-only pages and topics, and page data for a newer GraceUI (2026-11-25, D264; GraceUI 0.2.57, protocol 1.20)

Your G-1 and G-6 from the Workshop survey. Workshop needs GraceUI 0.2.57 or later once it uses `pc_only`. A space that
gives `pc_only` to an older GraceUI is not refused; the mark is simply not read, so give the floor.

- **`pc_only = true` on a page** keeps it out of a paired device's view. GraceUI's server leaves the page out of the
  page data it sends a device, with every Related link to it and any category it leaves empty. In game, on this PC, the
  page is as any other.
- **`pc_only = true` on a topic** (beside its `shape`) makes the server refuse a device's sub to it, or to a member of a
  family so marked. The refusal is not_now with "Only on the PC the game runs on.". You never hear of the watch.
- **A pc_only page's own commands** (any command it alone names: an action, a form, an editor's, a page source, a
  report's Save) are refused from a device as sensitive ones are, so a device cannot ask for the data by a command.
  A command also named on a page a device sees stays a device's to send.
- **Settings homed on a pc_only page** are left out of your settings topic as a device gets it: its description,
  values, changed keys and inherited values. A device's page data names no pc_only topic.
- **The lint and registration check three things.** A pc_only topic may be drawn only on pc_only pages: not on a page
  a device sees, not in the scope, not by a quick switch, and not as a setting's choices homed elsewhere. A setting
  homed on a pc_only page may be shown on no page, and by no quick switch, that a device sees. It must be `sensitive`
  (or a secret), so a device cannot change it.
- **For Workshop**: mark the page `pc_only = true`, and mark every topic that only Workshop draws. A topic Workshop
  shares with another page stays readable by a device, as now.
- **Page data for a newer GraceUI**: register_pages now refuses page data whose minor is above the GraceUI's own, read
  before the rest is decoded. You get GRACEUI_REFUSED. GraceUI's log and one notice of its own name both minors:
  "EldenNet needs a newer GraceUI for its pages: page data for protocol 1.21; this GraceUI reads up to 1.20.". If you
  register again, that notice is replaced rather than repeated. GraceUIs before 0.2.57 do not check this.
- **So give your page data the minor of your floor**, the oldest GraceUI you support, not the newest GraceUI's.
  With Workshop's pc_only that is 20 (GraceUI 0.2.57).

## 91. A check of your pages in the browser view (2026-11-25, D265; GraceUI 0.2.58)

Your G-4. In GraceUI's `web/` folder, with the view built (`npm ci --ignore-scripts`, then `npm run build`), run:

```sh
npm run -s check:space -- <your space folder> --golden <your golden file>
```

- **The folder** is the one grace-dev takes: `pages.json` and `settings.json`, and optionally `topics.json` and
  `paged.json`.
- **What it does**: it opens GraceUI's real browser view in Chromium (the Playwright your machine has), over GraceUI's
  fake host with your fixtures and GraceUI's own space beside them.
- **What it prints** is a text dump for this PC's browser, for a paired device, and for each switch a page is shown
  with, turned the other way. Workshop's `shown_with` is one such switch. For each of these it lists:
  - the rail: each category's pages, in order;
  - each page's text as the view shows it. A gated page shows its gate's words and buttons first, then the page
    behind it. A page that is absent is named as absent, as Workshop is on a device.
- **It fails** on a console or page error, a CSP violation, a request outside the page's origin, or a text under 4.5:1
  in either theme. With `--golden` it also fails when the dump differs from your file; `--update` writes the file.
- **Exit codes**: 0 passes, 1 fails (each problem is named), 2 means the folder or the build is missing.
- It names no path, so its output can go in your logs.

## 92. A slider's typed entry (2026-11-25, D266; GraceUI 0.2.59)

Nothing to change on your side: every integer, number and duration setting on your pages gains it.

- **In game**: Enter on a focused slider, from the keyboard, or a press on its value, opens GraceUI's own field with
  the value at its step's decimals and no unit, all of it chosen. Enter sets what is typed, Escape drops it, and a
  press elsewhere keeps it. A pad's A opens nothing; Steam's floating keyboard is not built yet.
- **In the browser**: Enter on the track or a click on the value opens a text field in its place, and leaving it keeps
  what was typed.
- **What a text becomes**: spaces and the unit at the end are ignored ("×" also as x). A full stop or a comma is the
  decimal point, so "1,024" is 1.024. The value is snapped to the nearest step from your minimum (or 0), within your
  bounds. A text that is no number, or one outside your bounds, sends nothing: the bounds show under the row in words,
  as your refusals do: "Type a number from 0.75× to 1.50×." A number of 16 digits or more is refused too. Both views
  follow `fixtures/typed-cases.json`.
- **Rounding**: a value now rounds to the finer of your step's and your minimum's decimals, from the arrows and a
  drag too, so a minimum of 0.25 with a step of 0.5 keeps 0.75. The page lint now refuses a min, max or step of more
  than four decimals. Your settings on main hold no numbers yet, so nothing of yours moves.
- **Shortcut rows** keep a plain slider: no typed entry, in either view.
- **Your goldens**: a grace-dev dump with a slider focused gains "Enter  Type" in its footer, before "R  Reset". In the
  browser the value is now a button, `[data-value='<key>']`, and its field is `[data-entry='<key>']`; the value's text
  is as before.

## 93. Plain text in game (2026-11-27, D267; GraceUI 0.2.60)

Nothing to change on your side.

- **Your pages in game** now follow GraceUI's Plain text (GraceUI › Menu), as they did in the browser: titles and
  prose in Noto Sans in place of Cinzel and EB Garamond. Turned on in a session it applies at once, from GraceUI's
  nearest sans faces, scaled; from the next launch those faces are baked at their own sizes.
- **Your own panels** (the subtitles, the chat box, F11) draw with your own faces and are not changed. If you want
  them to follow Plain text, say so: GraceUI can publish it to mods as it publishes `ui.scale` (D180).
- **The shared atlas** grows while Plain text is on at launch (2048 by 2048 at 1080p and a scale of 1.3 with it;
  1024 by 2048 at 1.25 without), up to 4096 by 4096. Past that, or if it cannot hold everything, Plain text's faces
  are left out before any of yours.

## 94. Plain text for mods (2026-11-27, D268; GraceUI 0.2.61, ABI 1.9)

Your request after §93, for the subtitles and the chat box if your O134 decides they follow Plain text.

- **The value**: `GraceUiConnectAnswer.plain_text` at connect (1 or 0, the player's kept setting or its default, as
  `ui_scale` is), and `GraceUiEvent.plain_text` with `GRACEUI_EVENT_DISPLAY`. The display event now also comes after
  each change of Plain text. Both fields are appended; `has_cap("plain-text")` says a GraceUI has them. Build against
  ABI 1.9's header to read them, and zero `plain_text` before connect or check the cap: an older GraceUI leaves it as
  you set it. A mod built for 1.8 reads what it read, with one more display event, its values unchanged, when only
  Plain text changes.
- **The faces are yours**: GraceUI does not lend its menu's. Register `fonts\NotoSans-Regular.ttf` and
  `fonts\NotoSans-SemiBold.ttf` from GraceUI's folder (OFL, credited in its `NOTICE`) with `register_face` in your
  registration window, as you register EB Garamond Italic (§69, D241); `GRACEUI_FACE_SCALED` works on them as on any
  face.
- **A change in session** reaches you at once. With both your serif and your sans faces registered you can switch at
  once; with only those connect's `plain_text` asks for, you follow it from the next launch. Both keep invariant 11.
  For the subtitles and the chat box, the second is what we recommend: players set this once, and nobody pays atlas
  room for faces they do not use.

## 95. Your five points from the Workshop build (2026-11-27, D269; GraceUI 0.2.62)

Nothing to change on your side; three things you may take up.

1. **check:space's dump through a pipe** now arrives whole: it exits only once its output has been handed on. You can
   read stdout again rather than the `--golden` work file.
2. **Pages read before their topics came**: the check now waits until the page has sent nothing for 1.2 s, which
   covers the browser's paced subscriptions (a batch a second, D203), then for 400 ms of stillness. Home's and AI's
   dumps should hold still from run to run, so your golden can take their text again. Each page takes about 1.2 s
   more, so a long space takes some minutes.
3. **A page's presence in game**, in the test build: `GraceUI_Test_MenuPage("eldennet", "tools.workshop")` answers 1
   present, 0 absent, 2 no such space or page, from the menu's last layout. One rule decides the space's rail, its
   Related links and whether search finds the page's settings (the game's search finds settings, not page names), so
   one answer covers them, whatever another page's help says. A space's switches are as the menu last took its values,
   while it was the open space.
4. **pc_only and search**: a device's search does not find the page, nor any setting homed on it. A DOM test pins
   the page; the demo's pc_only page has no settings, so the settings half rests on the same shown pages.
5. **shown_with before the settings come**: the page is absent until the settings topic's values have come, then
   there at once. A DOM test now pins it.

## 96. A held direction repeats in the menu (2026-11-27, D270; GraceUI 0.2.63)

Nothing to change on your side.

1. **Your pages in game**: a held d-pad or left stick now repeats, as a held arrow key does: along the rail, a page's
   rows, a master's list or the top bar, and a slider's or an editor's number field steps on. A repeat never turns one
   of your switches, moves a choice on, follows a link, turns a tab or a page, or goes from the rail into a page; a held
   Enter or A acts once, and a step at a slider's bound sends nothing, so your space sees no stream of equal
   `settings.set`s while a stick is held at the end. The browser view drops the same repeats.
2. **Your own holders** (the chat box, the F11 view) are as before: their key events still carry `repeat`, and a pad's
   buttons come as changes, never repeated. A panel of yours that wants a held direction to repeat times it itself.

## 97. The in-game menu fades (2026-11-27, D271; GraceUI 0.2.64)

Nothing to change on your side.

1. **The menu** fades in over 120 ms when it opens and, when the player closes it (F5, Esc or B on the top level, the
   close button), fades out over 200 ms while input is already the game's again. Danger, a load, focus lost, the
   watchdog, a fault and the player's exit still take it away at once; Reduce motion turns both fades off.
2. **Your panels and notices** are drawn as before: the fade is the menu's alone. A panel of yours that opens as the
   menu closes is drawn at once above or below the fading menu by its layer.

## 98. A page's body fades in at a change of page (2026-11-27, D272; GraceUI 0.2.65)

Nothing to change on your side. In game, when the player goes to another page or space (the rail, LT and RT, Page Up
and Page Down, a link), the new page's body fades in over 120 ms; the rail, the top bar and the key hints stay still,
and Reduce motion turns it off. A test that reads a page's pixels right after a page change waits about 150 ms first.

## 99. Your question on Plain text before the menu opens (2026-11-27, D273; GraceUI 0.2.66)

Not intended, and fixed: GraceUI's thread now follows its own settings from the store at its first wake and at every
change, whether the menu is open or not. `GraceUI_Test_GetMenu`'s `plain_text` reads 1 with Plain text kept from the
last session before the menu has ever opened, and follows a browser's change with the menu closed at once, as the
mods' display event already did. Your case may read the field again rather than `menu_plain_baked` and the settings
topic, though both stay right.

## 100. A confirmation that waits, and private topics (2026-11-27, D274; GraceUI 0.2.67, protocol 1.21)

Built as you asked. **`confirm_after_ms`** (1 to 3000) on a header action, a section's own action or a row action that
asks first (destructive, or with confirm words): its second press counts only that long after the first. In game the
button reads "Press again to confirm" at once, greyed until the wait is over; a press before then does nothing and lets
nothing go, and moving away lets the confirmation go as before. In the browser the dialog shows your words at once and
its action's button is disabled for the wait. The command still carries `"confirm": true`. So Forget declares
`confirm_after_ms = 1000` on its row action. The lint refuses a value outside 1 to 3000, one on an action that does not
ask first, one on a header switch and one on a capture row action; both views draw a larger value as 3000.

**`private = true`** on a topic (a chat's lines, a model's text): the lint, run by your CI over your `space.toml`, then
refuses that topic as a section's status, a header switch's state, a filter's or a setting's choices, the scope's topic
and a quick switch's state, so that it is drawn in its own blocks alone. Neither view reads the mark: nothing of any
topic reaches search, a title, a URL or storage already. Your page data names minor 21 once it uses either.

## 101. Steam's floating keyboard for GraceUI's own fields (2026-11-27, D275; GraceUI 0.2.68)

GraceUI's menu now opens Steam's floating keyboard when a text field begins editing from a pad: search by Y, a
setting's text, a form's fields, a row secret, an editor's text or notes, a filter's search. It calls
`SteamAPI_ISteamUtils_ShowFloatingGamepadTextInput` through the newest `SteamAPI_SteamUtils_v0NN` accessor of the
`steam_api64.dll` the game has loaded, on GraceUI's thread, beside the field (one line), and dismisses it when the
field is let go or the menu closes by any exit. An edit that outlives an Alt+Tab does not reopen it on the return:
S4 may see whether Steam's keyboard takes the game window's focus, which would make GraceUI's menu let go of input as
an Alt+Tab does (G40), and that is worth a line in its round. It never loads Steam's library, links no SDK and calls
no game code. Without the library, the exports or Steam's yes (it opens on a Deck or in Big Picture) nothing shows,
and GraceUI's log says which in one line: "Steam's floating keyboard: ..." is the line for S4's round to read.

Nothing changes for EldenNet. If you would rather your chat box opened the keyboard through GraceUI than make the call
itself (R2's one third-party call), GraceUI can offer the input holder an ABI slot for it (a mode and the field's
rectangle in the mod's panel); say so and it is the next ABI minor.

## 102. Steam's floating keyboard for your chat box (2026-11-28, D276; GraceUI 0.2.69, ABI 1.10)

Built as you asked. While EldenNet holds input and the chat box's field begins editing from the pad (your holder's pad
events say so), call `pad_keyboard(consumer, &keyboard)` with a `GraceUiPadKeyboard`: `size`, `mode`
(`GRACEUI_PAD_KEYBOARD_LINE` for the chat line), `panel` (the box's panel) and the field's `x`, `y`, `width` and
`height` in the panel, as you give `set_caret`. It answers:
- `GRACEUI_OK`: shown.
- `GRACEUI_UNAVAILABLE` (12, new): no keyboard to show here, the log saying why. It opens on a Deck or in Big Picture only.
- `GRACEUI_REFUSED`: you do not hold input with the keyboard (the chat box's holder asks for
  `GRACEUI_WANT_KEYBOARD`, since Steam's keyboard types as keys do), a panel not yours, a mode not of the four, a field
  of no size, a call from inside a callback, or your holder ending during the call.

Call it from your own thread: Steam's call may take a moment. `pad_keyboard(consumer, NULL)` closes it, and GraceUI
closes it itself when your holder ends, whatever ends it. The keyboard types into the game's window as keys do, so
your field takes its characters as your holder's key and character events, as now. Check
`GRACEUI_API1_COVERS(api, pad_keyboard)` and `has_cap("pad-keyboard")`, and EldenNet then makes no Steam call of its
own: R2's one third-party call can go. A mod built for ABI 1.9 sees nothing new.

## 103. Your categories' icons on the rail (2026-11-28, D277; GraceUI 0.2.70, protocol 1.22)

A category may now name its line icon, drawn before its name on the rail in both views and alone in the browser's
collapsed rail (which shows the initial without one). Add `icon = "<name>"` to each `[[category]]` in your
`space.toml`, and name minor 22 in your page data. The set is GraceUI's own, in `tokens/icons.toml`. For your ten,
this is what I would choose:

| Category | Icon |
|---|---|
| Home | `home` |
| AI | `spark` |
| Voice | `voice` |
| Characters | `people` |
| Map | `map` |
| History | `history` |
| Behaviour | `sliders` |
| System | `pulse` |
| Tools | `tools` |
| Settings | `gear` |

The rest of the set: `grace` (GraceUI's own), `lamp`, `book`, `chat`, `cube` and `shield`. Give all ten or none: once
one category has an icon, every name moves after the icon's place, so that they line up. Without any, your rail stays
as it is in both views, GraceUI's own link at its foot included.

## 104. First light as a flow (2026-11-28, D278; GraceUI 0.2.71, protocol 1.23)

GraceUI now draws a setup flow for any space, in both views: a page with `flow`, outside the rail, its tabs its steps.
First light (your PAGES §4.6.10) is the first one it is for. What to do:

- **The page.** One page with `flow = { topic = "wizard", command = "wizard.step", optional = [...], done = "...",
  then = "home" }` and a tab per step: notices, status, provider, model preset, self-test, prepared lines, text size and
  the browser view, done. List it in no category (the lint refuses that); its `category` is the rail row left open while
  it shows, `home` say. It homes no setting: a step shows one of yours with a shortcut row, editable in place. No
  sections of its own, no master list, not live, not scoped.
- **Its state.** Publish `wizard` as `{step, done, blocked, start}`. `step` is the step shown; GraceUI shows the first
  while you publish none. `done` is the steps to check. `blocked` is your words for what Next waits for (at most 160
  characters), for example "Run the test first, or skip it."; Next is greyed and takes no press until you drop it.
  `start: true` asks for the flow to be shown.
- **Its command.** Back, Skip, Next and Done send `wizard.step` with `{step, go}`, `go` one of back, skip, next and done,
  and `step` the step the view showed. Answer `conflict` if that is not your current step, then publish the step you
  moved to. The view follows what you publish; Done, once answered, opens `then`. Skip appears only on the steps you
  list as optional, never the last.
- **The first run.** GraceUI never opens the menu for a flow. With `start: true` it lands the next menu opening on First
  light (within 2 s of it, before the player's first key) and the dashboard's first load, once a session each. So, to
  invite the player at the title screen, post a notice of your own (in words the owner approves), and clear `start` at
  Done. PAGES §4.6.10's "it opens at the title screen on first run" becomes "the menu opens on it".
- **Run setup again.** On Home › Setup and Settings, an action with `opens = "<First light's id>"`: its command (yours,
  a reset of the flow's state) is sent, and once you answer ok the page opens. A refusal's words show under the header
  in game now too.
- **GraceUI's own settings.** Text size and the browser view are GraceUI's settings, so a shortcut row cannot reach
  them; link those steps to `graceui/graceui.menu` and `graceui/graceui.browser` with Related.
- **Minor 23** in your page data. grace-dev moves your flow as you would, and the space check now opens it as a player
  meets it and dumps each step, so run `check:space` on your folder after you add it.

Roadmap line, if you take it: "First light as a flow (GraceUI 0.2.71, protocol 1.23, D278; eldennet-changes §104): its
steps as a flow page's tabs, its state and step command EldenNet's, start for the first run with a notice of its own,
Run setup again by an action's opens."

## 105. Pausing your own hotkeys (2026-11-28, D280; GraceUI 0.2.72, ABI 1.11)

What you asked for (your WHY§706): a hotkey of yours that does nothing for a while, such as the talk key while the
game's own menu is open, and comes back without losing the player's binding.

- **The call.** `table->set_hotkey_enabled(consumer, hotkey_id, 0)` pauses it; any other `enabled` resumes it.
  Check `GRACEUI_API1_COVERS(table, set_hotkey_enabled)` and the cap `"hotkey-pause"` first. It answers GRACEUI_OK, also
  when it was so already, and _REFUSED for an id that is not yours. It takes only the store's short lock and never
  waits on the game, so call it from any of your threads, never from inside an `on_present` callback.
- **Paused.** The hotkey neither fires nor keeps its key or pad chord from the game: V reaches the game's menu as
  typed. The player's binding stays and is still held against other hotkeys, and presses already counted stay for you
  to take. Nothing is kept across sessions and no HOTKEY_CHANGED is sent: it is your state, not the player's. A
  reconnect starts every hotkey live, so pause again after one. The Hotkeys page says "Paused by its mod for now".
- **A press under way stays whole on the side that saw it begin.** If the player holds V when you pause, that press is
  still yours: hidden from the game to its release, counted once. If the player holds V when you resume, that press is
  the game's to its release, by DirectInput and as messages, and fires nothing; the next press is yours. The same holds
  for a pad chord: one held back as you pause goes to the game as a tap.
- **What GraceUI does not do.** It does not read whether a game menu is open; you decide when to pause.

Roadmap line, if you take it: "Talk key paused while a game menu is open (GraceUI 0.2.72, ABI 1.11, D280;
eldennet-changes §105): set_hotkey_enabled on menu open and close, after each connect; a press under way stays whole."

*2026-12-25 (EldenNet's K805):* EldenNet calls it from play.7 on: its bare keys (B, Tab) are live only while the player
walks about in the world, and paused at the title, on the name screen, in the game's menus, on the map and on loading
screens.

## 106. The space check names your categories' icons (2026-11-28, D265 amended; GraceUI's tools after 0.2.72)

As you asked (your WHY§712): `check:space`'s rail lines now name the icon the browser view draws for each category, by its
name in GraceUI's set, as in `rail: Home (icon home): ...`. A category whose icon name the set lacks draws none, and its
line names none. Nothing else in the dump changed.

- **What to do.** At the pin that takes this, run `check:space` on your folder with `--update` once, and check that each
  of the rail's lines names the icon the owner chose (O149). Your browser goldens then guard the icons as the in-game
  goldens do.
- **No change to GraceUI's version, the protocol or the ABI**: it is the check's own dump, from GraceUI's `web/tools`.

## 107. The page tool compiles a mod's space (2026-11-28, D283; GraceUI 0.2.75)

`tools/pages/build.py --build <space.toml> --out <folder>` now compiles any mod's space as GraceUI's own are compiled,
once the page lint passes, with the `topics.json` beside the source as its fixtures: `pages.json` and `settings.json` in
the folder, and with `--header FILE` a C header holding both as char arrays of ASCII JSON. `--minor N` names your
floor's protocol minor in the page data (your `PROTOCOL_MINOR`), and `--check` fails on drift, as your CTest's does.
`examples/hello-space` is a fourth example mod built this way, and the modders' guide says how
(`docs/modders/pages.md`, "Compiling a mod's space").

- **What to do.** Nothing at once. Your own `tools/pages/build.py` keeps working, since GraceUI's format did not change.
  When it suits, it could call GraceUI's (from the pinned GraceUI) with `--minor 21` in place of its own conversion,
  keeping your `space_data.cpp` or taking the header instead: one compiler of the format, the lint's own. Its
  `settings.json` is as yours: the same schema hash, `synonyms` and `locked` filled in.
- **One thing it shows:** GraceUI's server refuses a destructive action's command without `"confirm": true` itself,
  from every view, before the space hears of it (it always has: serve::confirmed); a setting's type and bounds are the
  space's alone to check.
- **No change to the protocol or the ABI**; graceui.dll changes only in its version.

## 108. publish before register_pages answers not yet (2026-11-28, D286; GraceUI 0.2.76)

`publish` from a mod that has not registered its space now answers `GRACEUI_NOT_YET`, whatever the frame, as graceui.h
has always said; GraceUI 0.2.75 and earlier answered `GRACEUI_REFUSED`. Every other answer of `publish` is as before.

- **What to do.** Nothing, if eldennet.dll registers its space before it publishes, as it does. If anything of yours
  treats `REFUSED` from `publish` as a fault to log, a `NOT_YET` there now means only "register first".
- **No change to the protocol or the ABI's layout**; ABI 1.11 as before.

## 109. The browser view's accessibility audit, and the space check runs it (2026-11-28, D287; GraceUI 0.2.77)

The browser view passes an accessibility audit of GraceUI's own on every page: every control named, ARIA's roles and
their states, references to elements that are there, one main landmark, headings that skip no level, and targets of
32 by 32 px or more at the default Menu size. Its fixes change what EldenNet's pages look like in the browser in three
small ways: a switch is a 48 × 32 target around the same 40 × 22 track, a slider's track and value are 32 px tall, and
a setting's Lives in and a related link are 32 px tall.

- **What to do.** Run the space check over EldenNet's space folder with GraceUI 0.2.77's web app: it now also fails on
  an audit finding, each named once with the page, the theme and the element. A finding in GraceUI's own drawing is
  GraceUI's to fix: send it. One in the page data is EldenNet's: for example, a document heading of level 3 with no
  level 2 before it in its document, which skips a level as a screen reader reads the page.
- **The dump's text is unchanged**, so EldenNet's golden stays as it is.
- **No change to the protocol or the ABI**; graceui.dll changes only in its version and the web app it serves.

## 110. The menu's targets in game, and pad mode's 44 px rows (2026-11-28, D288; GraceUI 0.2.78)

The in-game half of v1.0's accessibility pass. A click within 32 px of a control drawn smaller (a switch, a tab, a
filter, a row action, a section's title) now takes it, while a click on whatever is drawn still takes that. Nothing
drawn moves. In pad mode the rail's rows and search's results are 44 px tall, back to 40 and 32 once a key or the
mouse is used.

- **What to do.** Nothing. EldenNet's pages in game gain the larger targets as they are.
- **EldenNet's goldens.** A dump of the menu in keyboard mode is unchanged. One taken in pad mode has its rail rows 44
  px tall at scale 1 (55 at Menu size 1.25); accept it if you keep one.
- **No change to the protocol or the ABI** (1.11); graceui.dll changes only in its version and its menu.

## 111. The first run's Menu size on a Steam Deck (2026-11-28, D289, G6; GraceUI 0.2.79)

On a Steam Deck's first run (no `user\settings.json` yet), GraceUI sets `ui.scale` to 1.35 once Steam says it is a
Deck. The player sees it as their own choice of Menu size, kept for later sessions. EldenNet's text follows it through
the display event (D180), as for any change of the size. Nothing changes on a PC, or once the player has chosen a size.

- **What to do.** Nothing for the scale itself. G6 asked that First light show it and let the player change it. That is
  First light's to do: GraceUI › Menu's Menu size, whose value on a Deck is already 1.35 when First light opens.
- **No change to the protocol or the ABI** (1.11). A mod that reads `ui.scale` at connect may, on a Deck's first run,
  see 1.25 and then 1.35 a moment later, in a display event.

## 112. Table rows: comfortable or compact (2026-11-28, D290; GraceUI 0.2.80)

GraceUI › Menu has a new setting, Table rows: Comfortable (the default) or Compact. Compact draws every space's table
rows 36 px tall, EldenNet's among them: in the browser, and in game except in pad mode. Nothing else on a page changes
height.

- **What to do.** Nothing. Your tables follow it as they are, and their controls stay their size, centred.
- **Your goldens** are unchanged while Table rows is comfortable, as it is by default. A dump of GraceUI › Menu itself,
  or of a page whose Related card shows that page's description, gains the new row and the new description.
- **No change to the protocol or the ABI** (1.11). A mod's page data says nothing of row heights.

## 113. The browser view's third security review (2026-11-29, D291; GraceUI 0.2.81)

An independent review of the browser view's changes since 0.2.26 found no high-severity fault. Its medium fault and its
three low ones are fixed:

1. A topic drawn only on `pc_only` pages is kept to this PC now, whether it is marked `pc_only` or not.
2. A gated page asks for nothing before its gate is opened: neither its master list's rows nor its flow's state.
3. A device's page data no longer names a `pc_only` page in an action's `opens` or a flow's `then`.
4. The log file's path guard catches more homes and mount points.

- **What to do.** Nothing is required. For the Workshop (SP8), point 2 means its gate now holds back the master list and
  paged rows too, not only the page's body.
- **Worth a look:** mark `pc_only` every topic that only the Workshop and other `pc_only` pages draw. GraceUI now keeps
  them off a phone either way, but the page data should say what is meant.
- **Your goldens:** a dump of a paired device shows no `pc_only` page, as before, so it is unchanged.
- **No change to the protocol or the ABI** (1.11).

## 114. The in-game rail collapsed where the menu is narrow (2026-11-29, D294; GraceUI 0.2.82)

Under 1100 px of menu width at the effective scale, the game's menu draws its rail as the browser's does: 56 px of
marks, a category's icon or its name's first letter, with the open category's pages in a flyout beside it while focus
is on them. On a 16:9 or 16:10 screen it never happens at any Menu size; on a 4:3 screen it does above a Menu size of
about 1.3, on a 5:4 one from its default 1.25, and in a narrow window.

- **What to do.** Nothing. A category with an icon (D277) shows it; one without shows its name's first letter, so
  give EldenNet's categories icons if a letter would read poorly.
- **Your goldens:** a dump laid out under 1100 px of menu width at its scale changes (the rail's marks, the flyout and
  a wider page); one at a wider viewport is unchanged.
- **No change to the protocol or the ABI** (1.11).

## 115. The map's tiles: how EldenNet hands GraceUI its three sheets (2026-11-29, D295 to D300; proposal 0016)

This is proposal 0016 as you answered it. Nothing of it is built yet; the protocol (1.24), the ABI (1.12) and the
server's route come in the next GraceUI versions, and this section will name the floor once they do.

*Built in GraceUI 0.2.83 (2026-11-29), your floor for maps: protocol 1.24, ABI 1.12, cap `tiles`.* As built, three
points differ from the proposal or add to it:

- **At most 8 of your requests wait at once**, not 16 (D298 as amended): each holds an HTTP connection of its own,
  and the loopback listener has 16. The ninth is told to come back (503, `Retry-After: 1`), and the view does.
- **The frame you poll** is `{"v":1,"t":"tile","space":"eldennet","map":…,"kind":"image" or "height","rev":…,
  "level":…,"x":…,"y":…}`. `answer_tile` refuses a length not of the request's kind, and bytes with none or stale,
  and the request still waits for a right answer within its 10 s; after them it answers `GRACEUI_TOO_LATE`.
- **Page data with `maps` needs a mod built for ABI 1.12**: `register_pages` refuses it from one connected with an
  older minor, and GraceUI's log names ABI 1.12. In game a map block says "Shown in the browser view." until the
  in-game map comes (D91's panel kind, a later version); the browser view draws the relief now.

*Later (2026-11-29, GraceUI 0.2.84, D301 to D304):* the game's menu draws the map too, from one texture of GraceUI's
own a sheet, composed from your tiles through the same `GRACEUI_EVENT_TILE` (its requests look like a view's) the first
time the player opens the sheet at a revision, and again at the first opening after each new rev; one upload each time,
counted (G26). For your sheets that is level 2's 81 image tiles, resampled from 2086 to 2048 pixels, and height level
1's 441 tiles (21 × 21), the finest no denser than the texture: about 522 requests a sheet a revision opened, at most 8
waiting at once. Answer `GRACEUI_TILE_STALE` for a revision no longer current and the menu waits for the new one. At
most three sheets keep a texture at once (48 MiB); a fourth opened lets the least recently shown one go.

*Later (2026-11-29, GraceUI 0.2.85, D305):* by the owner's word (G27's later note), the game's menu draws each sheet in
3D, its texture on the heights it was lit with, dragged, turned, tilted and zoomed by the player; nothing changes for
you: the same tiles, asked at the same times, and no upload at a change of view.

1. **Declare each sheet** in your page data's `maps`, with the game's three levels and their scales:
   `{"id": "...", "levels": [{"tiles": [41, 41], "scale": 1}, {"tiles": [31, 31], "scale": 0.74857},
   {"tiles": [9, 9], "scale": 0.19875}], "heights": {"tiles": [41, 41], "levels": N}, "metres": [10496, 10496],
   "revision": "<state topic>"}`. Leave `name` out, or give a generic word: the sheet's own name is game text.
2. **Publish the revision topic** as `{"rev": n, "name": "<the sheet's name from the player's game>"}` once the sheet
   may be shown. Until then GraceUI shows nothing of the map (invariant 2). Never reuse a rev within a session.
3. **Answer `GRACEUI_EVENT_TILE`** with `answer_tile`, from any thread of yours: an image tile as RGBA8 256 × 256, a
   height tile as 65 × 65 int16 decimetres, or `GRACEUI_TILE_NONE`. In a height tile, −32768 marks a sample outside the
   pieces held (never drawn) and −32767 one with no ground read (water: drawn level with the ground around it). Level k
   of the heights covers 2^k × 2^k of level 0's tiles, averaged by you.
4. **Raise the revision** when a piece is gained and when the cache is first built; answer "none" at once before then.

- **What GraceUI does for you:** it checks every request against what you declared before you hear of it, keeps tiles
  in memory only (no-store in the browser), empties a sheet's cache at its new revision and your space's when you
  register again, and draws the 3D relief in the browser and the map in game.
- **Your goldens:** unchanged until you declare a map.

## 116. The map key as a page key (2026-11-29, D306; GraceUI 0.2.87; proposal 0017)

This is proposal 0017 as you answered it, built in GraceUI 0.2.87 with ABI 1.13 (cap `page-keys`), your floor for the
map key once you register it.

- **Register it** as a hotkey with `opens` set to your Map page's id (in C++, `graceui::Api::register_page_key`), its
  default the game's own map key, G, provisional until the game's key assignments are read (your answer (a)); no pad
  chord: a page key with one is refused, and the pad keeps the game's own map button.
- **Pause it at connect** with `set_hotkey_enabled`, and resume or pause it whenever "The map key opens" changes:
  paused, G is the game's.
- **What GraceUI does**: G opens the menu on your Map page, focus on its map block once its revision is published
  (your answer (c)), the press masked, and you hear no event of it. Pressed again on that page, the menu closes and G
  reaches the game, which opens its own map. Where the menu cannot open, G goes to the game untouched. A key unmasked
  while held is not let through yet: the hold (your answer (b), 500 ms EST) waits on your check in game that the game
  reads such a key as a press; the second press is the way to the game's map until then.
- **Nothing else changes for you**: no event, no command, no change to your pages.


## 117. The map's layers (2026-11-29, D307 to D312; GraceUI 0.2.88; protocol 1.25; proposal 0018)

This is proposal 0018 as you answered it, built in GraceUI 0.2.88 with protocol 1.25, your floor for the Map page's
layers (1.1, your S17.1.d). Nothing changes for you until your page data names layers.

- **Page data.** Your `[[map]]` gains `layers` (at most 16, bottom to top), each `{id, name, kind, topic, icon?, tone?,
  shown?, detail_family?, family?}`, and `now_topic` and `seen_command`. The modders' guide's pages.md, "A map's
  layers", has every field and rule; the lint checks them, and every item in your fixtures.
- **Items** in each layer's topic, `{items}`: points in level 0's pixels, whole numbers as you send them (your answer
  (a)), inside level 0's grid, never a game coordinate.
- **The trail** in parts (your answer (b)): give the trails layer a `family`, and its topic's body `parts`, at most 64
  of the family's members, each under 256 KiB, the 4096 items counted across them; only the newest stretch changes as
  the trail grows. An id seen before in the layer is left out, so give each stretch's lines ids of their own.
- **The detail** (your answer (c)): an item's `detail` is a member's key in the layer's `detail_family`, asked for only
  once the item is chosen, and shown by your page's blocks bound to that family; a section of such blocks alone stays
  hidden until an item is chosen, so put the map in a section of its own.
- **The timeline** (your answer (d)): `t` in play seconds on an item or a line's point, and `now_topic`'s `{now}`.
  GraceUI filters what you published; republish every layer and `now` after an older save is loaded.
- **New things** (your answer (e)): `new: true` on an item; `seen_command` hears `{map, shown_ms}` when the map stops
  being shown, a danger close's included, and you clear `new` as you judge. Your "brighten new things once" off means
  no `new` at all. In the browser a new thing flares once; in game it keeps a still ring until the map is first moved.
- **Heights not shown** (your point (f)): a point over them sits at the datum, flat.
- **In game, for now**: a mark's line icon and its glow are drawn for the item the walk is on alone, every other mark
  as a disc of its tone on the halo, until marks are quads of the atlas baked at load; areas are not draped over the
  land, and draw an outline only up to 64 corners. Past the layers' budget (4,200 vertices) the items farthest from the
  frame's middle are left out, with no count shown.
- **Keys.** On the moving map, F or the pad's right stick press walks the items (the arrows, Enter for the detail, Esc
  back); Ctrl+F stays search.
- **A question for you: glow's level.** D95's "full, soft, off" is your setting; GraceUI draws one still glow. If you
  want the level to reach the map, say how you would name it in page data (a setting key on the map, as `shown` is on a
  layer, is GraceUI's suggestion).
- **Your goldens:** a page with a map but no layers is unchanged; one with layers gains a legend and, where items are
  timed, a timeline under the map.
- **No change to the ABI** (1.13).

## 118. Every mark with its icon in game (2026-11-29, D313; GraceUI 0.2.89)

The map's marks are baked into the shared atlas at warm-up, at the menu's scale: in game every mark is now drawn with
its layer's line icon and its still glow, as in the browser, rather than the walk's item alone (§117's "in game, for
now"). A mark costs four or five quads, so a map page keeps about ten times as many marks within the same budget.

- **What to do.** Nothing. Your marks layers' `icon` now shows on every mark in game.
- **Your goldens:** in-game shots of a map with marks change (each mark its icon and glow); a dump from a host without
  the baked atlas (your fake game's fonts) is unchanged.
- **No change to the protocol or the ABI** (1.25, 1.13).

## 119. The map's glow level (2026-11-29, D314; GraceUI 0.2.90; protocol 1.26)

This is your answer of 2026-11-29 on glow's level, built in GraceUI 0.2.90 with protocol 1.26.

- **Page data.** Your `[[map]]` names `glow = "map.glow"`, your setting, whose choices must be `full`, `soft` and `off`
  (in any order); the lint checks it.
- **What GraceUI draws.** full: the still glow as before. soft: the glow at half its alpha. off: no glow at all, under
  hover and at the walk too; the walk's focus ring stays, so the player still sees which item they are on. A map
  without `glow`, or a value that is neither soft nor off, draws full. A change of the setting redraws the map at once.
- **Your goldens:** unchanged until your map names `glow`; then an in-game shot at soft or off changes.
- **No change to the ABI** (1.13).

## 120. The test build's structs fill an older header's (2026-11-29, D315; GraceUI 0.2.91)

Your slice 9 note: since 0.2.84 `GraceUI_Test_GetState` refused a state smaller than its own, so a harness built
against an older `graceui_test.h` read nothing from a newer test DLL. From 0.2.91 every sized test export (the state,
the menu, input, a hook's lead, the server, the heap guard, a notice, a consumer) writes as far as your `size` reaches
and no further, and refuses only a size below the struct's first form.

- **What to do.** Nothing: you may keep taking the newest test header with each pin, or stay on an older one.
- **No change to the protocol or the ABI** (1.26, 1.13); the release build has no test exports, as before.

## 121. Long trails in game (2026-11-29, D316; GraceUI 0.2.92)

In 0.2.88 a line in game cost 24 vertices a draped point, so a part of your trail of a few hundred points could
overrun the layers' budget and be left out whole. From 0.2.92 a line is thinned on screen (points 3 pixels apart,
each run's ends kept), kept only where it comes near the frame (a lift where it left and came back, nothing drawn
across), and drawn as one stroke with its glow at eight vertices a point. Past the budget the lines are drawn coarser
before anything is left out. A trail of 10,240 points in forty parts at the whole view now draws every part.

- **What to do.** Nothing. Keep publishing your trail in parts (§117); its parts and their points are as before.
- **Your goldens:** in-game shots of a map with lines change a little (one smooth stroke, and its glow, as the
  browser draws); dumps name the shape `polyline` where they named segments.
- **No change to the protocol or the ABI** (1.26, 1.13).

## 122. Every area outlined in game (2026-11-29, D318; GraceUI 0.2.94)

In game an area's outline was drawn only up to 64 corners (§117's "in game, for now"); from 0.2.94 every area has
its outline, one stroke round its corners, as the browser draws it.

- **What to do.** Nothing.
- **Your goldens:** in-game shots of a map with areas of more than 64 corners change (their outline drawn).
- **No change to the protocol or the ABI** (1.26, 1.13).

## 123. The map's route after its review (2026-11-29, D320; GraceUI 0.2.96)

A security review of the map's route found three things, fixed in 0.2.96:

- **A map kept to this PC keeps its layers there.** With a map that only `pc_only` pages draw, its layers' topics and
  families, its time now, its revision topic and its seen command are kept to this PC too, as a topic or command such
  pages alone name is (D291): a paired device's sub of one is refused and its seen command is refused from it.
- **The tile cache's entries are bounded** as well as its bytes (8,192 at most, EST), so your "none" answers are
  evicted like any other.
- **A paired device holds half of your waiting tile requests at most** (4 of 8); its next is 503 while this PC's map
  still gets its tiles.
- **What to do.** Nothing: a map EldenNet draws on a page a device sees is unchanged. If you keep a map to this PC (a
  developer's view, say), its layers now follow it, with no field of yours to set.
- **No change to the protocol or the ABI** (1.26, 1.13).

## 124. The menu and panels in HDR (2026-11-29, D321; GraceUI 0.2.97)

GraceUI now composites everything it draws, EldenNet's panels and notices among it, into an HDR back buffer: in
scRGB for a 16-bit float buffer, in HDR10 for a 10-bit one on an HDR display. It scales the UI to the player's paper
white (`ui.paper_white_nits`, 203 by default) and keeps the menu's backdrop opaque in HDR (D26). Your NPC §10.7 rules
are GraceUI's, as G15 moved them: nothing is left for EldenNet to apply.

- **What to do.** Nothing in code. Draw your panels in sRGB as before; GraceUI linearises them. If EldenNet's own
  settings page named `ui.hdr` or `ui.paper_white_nits`, they are GraceUI's settings now, on GraceUI › Menu › Screen.
- **Your checks.** The compatibility matrix's HDR machine (DESIGN §1.3 C1) checks the menu and a panel in game, on
  a 10-bit and a 16-bit swap chain if Elden Ring offers both; a game that fills a 10-bit buffer in SDR on an HDR
  display needs `ui.hdr` off, since GraceUI cannot read the swap chain's colour space without a new hook.
- **No change to the protocol or the ABI** (1.26, 1.13).

## 125. Areas filled from triangles found once (2026-11-29, D317; GraceUI 0.2.93)

Recorded after the fact, at EldenNet's slice 10, so that no reader has to check: 0.2.93 fills a map's areas in game
from triangles found once, as an area is read, rather than in each frame.

- **What to do.** Nothing: the same areas are drawn, the same way, at less cost while the map moves.
- **No change to the protocol or the ABI** (1.26, 1.13).

## 126. Which buffers the game draws HDR in (2026-11-29, D322; GraceUI 0.2.99)

GraceUI's log names the back buffer's format and the display's colour space at the first Present and after every
ResizeBuffers. The spike report's new `buffers` row lists them in order for each run, as you asked on 0.2.97.

- **What to do.** When you next repack the spike package, take 0.2.99's test build and `tools/grace-spike/`. Run A1
  has an optional last step for an HDR display (the game's HDR option on, F5's menu looked at, the option off), with
  a by-hand answer, `hdr_menu=`. Please ask the owner whether their display has HDR before you plan it.
- **No change to the protocol or the ABI** (1.26, 1.13). The test header renames 0.2.97's `reserved3` in
  `GraceUiTestState` to `buffer_format`, at the same offset.

## 127. A mod's lines in GraceUI's log (2026-11-29, D323; GraceUI 0.2.100, ABI 1.14)

The `log` slot, declared since ABI 1.0 and answering `GRACEUI_NOT_YET`, now writes a mod's line into GraceUI's log
under its id and level, through GraceUI's own scrub: `has_cap("log")`.

- **What to do.** Nothing. EldenNet keeps its own log; where a line belongs beside GraceUI's own about EldenNet (a
  refused frame's context, a hotkey's binding), it may write it there too, within its budget of 32 lines at once and
  8 a second. A line names nothing personal and no player's or model's words (PV3, PV6).
- **Your tests:** a fake-game case that expected `log` to answer `GRACEUI_NOT_YET` now gets `GRACEUI_OK`; at your pin
  the mock answers `ok` from minor 14.
- **ABI 1.14.** No new slot and no struct changed: the cap and the slot's working. The protocol is unchanged (1.26).

## 128. The HDR path after its review (2026-11-29, D324; GraceUI 0.2.101)

- **On auto, a float buffer on a display not in HDR** is drawn at sRGB's 80 nits, as on an SDR screen. 0.2.97 drew it
  at paper white, which an SDR display clips: the menu came out too bright and washed out.
- **The display's colour space** is read from a fresh DXGI factory where the game's is no longer current, so Windows'
  HDR switched mid-game is seen at the next ResizeBuffers.
- **What to do.** Nothing. The spike report's `buffers` row (D322) now lists only pairs of a format and a path that
  were drawn.
- **No change to the protocol or the ABI** (1.26, 1.14).

## 129. What opens fades in, and a live feed's new rows (2026-11-29, D325; GraceUI 0.2.102)

- **In game**, a section's body, a table row's drawer, the Quick switches menu, the capture's modal and a sheet fade
  in over 100 ms when they open, and close at once; a live feed's new rows are tinted under them for a second, then
  the tint fades over 300 ms. With Reduce motion, neither. The browser does the same.
- **What to do.** Nothing: a live feed's rows are new by their seq, which GraceUI keeps. A mod that wants its rows
  tinted publishes them to a `live_feed`; a `log_tail` is never tinted.
- **No change to the protocol or the ABI** (1.26, 1.14). The test build's `GraceUiTestMenu` gains
  `reveal_fade_frames`, `tint_fade_frames` and `tints`, appended.

## 130. A slider's value typed from a pad (2026-11-29, D326; GraceUI 0.2.103)

- **In game**, where Steam's floating keyboard can be shown (a Steam Deck, or Big Picture), a pad's A on a focused
  slider opens its typed entry with Steam's keyboard in its numeric mode; the footer offers "A  Type". Where Steam
  declines, the entry closes at once and A does nothing on a slider for the rest of the session.
- **What to do.** Nothing for EldenNet's pages: every integer, number and duration setting gains it. It is checked by
  GraceUI's harness alone, against its Steam stand-in: the owner has no pad and no Deck, so no S4 run sees it until a
  tester with one does.
- **No change to the protocol or the ABI** (1.26, 1.14).

## 131. A narrow table's last columns in its rows' drawers (2026-11-29, D327; GraceUI 0.2.104)

- **In both views**, while a table's columns would be narrower than 96 px at the effective scale (a Steam Deck at
  1.35, a narrow browser window), its last plain columns move into each row's drawer, before its own drawer columns;
  the first column, a switch's and a row secret's stay. A row that fills a moved column gains the drawer's mark.
- **What to do.** Order a table's columns most important first, as its page data already does for the first one;
  nothing else. No new field.
- **No change to the protocol or the ABI** (1.26, 1.14).

## 132. GraceUI › Log, this session's log on this PC (2026-11-29, D328; GraceUI 0.2.105)

- **In both views**, GraceUI's own space gains a Log page, between Compatibility and About: the lines GraceUI and the
  mods that use it have written to GraceUI's log this session, newest first (the last 500), with a search on their
  words. A line that seemed to name a place on the PC is left out, as in the file; a paired device never sees it.
- **What to do.** Nothing. EldenNet's lines through `log` (D323) show there under its id and level; a report may point
  the player to the page instead of the file. EldenNet's own Workshop logs stay its own pages.
- **Fixed from a review of 0.2.102 to 0.2.104**, nothing to do: a live feed folded away, on another tab or under
  Reduce motion no longer tints what came meanwhile once it shows again, and no tint past a page's eighth is drawn; a
  slider entry dropped because Steam declined its keyboard takes no key after; a narrow table's regrouped layout keeps
  the focus in view; and the browser counts the drawer's mark column when it narrows a table.
- **No change to the protocol or the ABI** (1.26, 1.14).

## 133. The in-game map's review fixes (2026-11-30; GraceUI 0.2.106)

- **In game**, from an independent review of the map's code:
  - A layer published again before the next layout no longer lets a press or a click read past its items; this could
    crash.
  - A revision gained while the last is still being composed now asks for all of its tiles, rather than drawing as
    none every tile refused while the earlier revision's eight still wait. Before, the map lost its land exactly when
    a piece was gained with the map open. Two maps on one page are composed one at a time for the same reason.
  - A new texture's copy waits for the old one's release, rather than overwriting a texture still in use.
- **What to do.** Nothing. EldenNet's map is S17.1.d's; its floor for maps stays 0.2.83, and 0.2.106 is the one to
  pin when it is built.
- **No change to the protocol or the ABI** (1.26, 1.14).

## 134. The map's pad hint (2026-11-30; GraceUI 0.2.107)

- **In game**, with a pad, the moving map's footer now names X for the whole map, the button that does it, where it
  named the keyboard's R.
- **What to do.** Nothing. No change to the protocol or the ABI (1.26, 1.14).

## 135. The ABI's review fixes (2026-12-04, D329; GraceUI 0.2.108)

- **Notices.** Of the 24 notices that show at once, 8 are now kept for GraceUI's own; the mods share the other 16, each
  at most its 4 (`GRACEUI_NOTICES_PER_MOD`). GraceUI's own are drawn first. A mod's `notice` may answer
  `GRACEUI_FULL` sooner when many mods post at once; EldenNet already treats full as "not now".
- **Disconnect.** `disconnect` now waits, for at most a second, for EldenNet's calls still running on its other
  threads to return, so that nothing a late call registers is left behind. What to do: nothing, if EldenNet stops
  its own threads' calls before it disconnects, as its shutdown does; never disconnect from a thread one of those
  calls is waiting on.
- **A failed texture upload** now goes back to EldenNet's texture budget at the next sweep.
- **Faces.** `register_face` now checks the font file deep, for everything stb_truetype will read, before the atlas
  bakes it: TrueType outlines only (a CFF-flavoured OpenType face is refused), its tables, character map and every
  glyph within bounds. A face that fails answers `GRACEUI_REFUSED`, and GraceUI's log says why. A face's room in the
  atlas now counts a glyph larger than a cell as the cells its box takes. What to do: register TrueType faces, as
  EldenNet's are; nothing else. Every OFL font GraceUI ships, and 162 other TrueType fonts, pass.
- **No change to the protocol or the ABI** (1.26, 1.14).

## 137. The page lint refuses what arrived after the page data's minor (2026-12-04, D331; GraceUI 0.2.110)

(§136 and GraceUI 0.2.109 belong to the held drawer member, D330, never on main.)

- **What changed.** `tools/pages/build.py` now refuses any field, block kind or component that arrived after the
  page data's `minor`, naming each with the minor it needs. An older GraceUI ignores a field it does not know, so page
  data that names a floor below one of its fields lost that field there without a word. `protocol.toml` names each
  page-data field's minor with `since`.
- **EldenNet's page data.** EldenNet's current `src/en-overlay/pages/pages.json` and `settings.json` (minor 22,
  checked on design/v1-proposal and feat/engine as they stood today) use nothing newer than 1.22, and pass.
- **What to do.** Nothing, while EldenNet's own converter writes the page data. If it raises its floor or uses a
  newer field, a run of GraceUI's lint over its page data catches a minor named too low. Or, once it builds with
  GraceUI's `build.py --build ... --minor N`, the lint runs at every build.
- **No change to the protocol or the ABI** (1.26, 1.14).

## 138. Code wraps to its block in both views (2026-12-04, D332; GraceUI 0.2.111)

- **What changed.** A `document`'s code block, and a report preview's code field, now wrap each line to the block in
  both views. A break falls after a space, or between characters in a word too long for the line, and what follows a
  break is drawn two characters in. In game such a line used to end in an ellipsis at the block's edge (WHY§883); in
  the browser it scrolled sideways. A tab is four spaces in game and keeps its stop of four in the browser. In game
  only the lines in view are drawn, and a block's wrap is kept between layouts.
- **AI › Payloads.** A prompt's long lines and the whole answer can now be read in game. Nothing to change on
  EldenNet's side: the member and its caps stay as they are (code blocks of at most 15 KiB, the member within 60 KiB).
  A line of a code block is no longer cut, so drop anything that worked around the ellipsis, if anything did.
- **No change to the protocol or the ABI** (1.26, 1.14).

## 139. One structure golden for both views (2026-12-04, D333; GraceUI 0.2.112)

- **What changed.** U6 (§9.3): `grace_view_tests` writes `src/grace-view/tests/golden/structure.txt`, every page of
  GraceUI's and the demo's spaces with nothing published, each focus stop's name, label, value and state, and the
  frame (the rail's categories and pages, the top bar's stops); the browser view's DOM test reads the same from its
  elements (`data-focus`, `data-focus-label`, `data-focus-value`) and must equal it. Four differences it found are
  fixed: a setting's row in game now writes its effect timing ("At the next launch") after its badge, as the browser's
  did; the browser's Quick switches follow the open page's space, as in game, so none show on GraceUI's own pages; in
  game a table or master list read a page at a time shows its filter bar before its first page, as the browser did;
  and the search field reads "Search pages and settings" in both views.
- **For EldenNet.** Nothing to change. A setting with `effect` other than `now` now shows its timing in game: check
  that the words fit beside the label on EldenNet's rows (they are faint, after any badge, and stop at the control).
  EldenNet's own pages get no structure golden from this; `check:space` could write one over a space folder later, if
  wanted.
- **No change to the protocol or the ABI** (1.26, 1.14).

## 140. The structure check over any space folder (2026-12-04, D334; GraceUI 0.2.113)

- **What changed.** The walk behind §139's golden is `grace-view`'s `structure_dump` now, and both tools take a space
  folder: `grace-dev --structure eldennet --space-dir <folder> --increment X.Y` prints how the game's menu shows every
  page with nothing published, and `npm run -s check:space -- <folder> --increment X.Y --structure --golden <that
  file>` (in GraceUI's `web/`) fails where the browser view differs, naming the first line.
- **Run over EldenNet's pages.** `src/en-overlay/pages/` at `feat/engine`'s 382820f (19 pages, minor 22): the two views
  agree line for line at increments 0.2 (16 page states) and 1.0 (19): 426 lines, among them 24 settings, 44 sections,
  its form and its filters. Nothing to fix on either side.
- **For EldenNet.** Nothing to change. If you want U6 in your own CI, the two commands above over your space folder are
  the whole check; grace-dev's output can be your golden. It needs no fixtures (nothing published), so it adds no file
  of EldenNet's content.
- **No change to the protocol or the ABI** (1.26, 1.14).

## 141. GraceUI's folder checked in the process (2026-12-04, D335; GraceUI 0.2.114)

- **What changed.** U9's half-copied case, in the process: at start `graceui.dll` checks every file `graceui.toml`
  lists outside `web/` (itself, the fonts, the licence and notices) by size and SHA-256, before it reads its fonts. A
  font that fails is left out; one of GraceUI's own notices names what failed by its name in the folder ("GraceUI's
  folder is damaged or half-copied: NOTICE.txt and fonts/Cinzel-Bold.ttf do not match its graceui.toml, so GraceUI
  does not use them. Install GraceUI again."), and the log names each. A folder with no `graceui.toml` (a build's) is
  not checked. GraceUI's own space now publishes `graceui.compatibility`: its folder's line, then each connected mod,
  EldenNet among them, with the ABI minor it was built against and the GraceUI it asks for.
- **For EldenNet.** Nothing to change. Your launcher's check before start (D83) stays the first line; this one catches
  what happens after it, or without it. The staging folder you carry must keep `graceui.toml` beside `graceui.dll`, as
  the release has it, or nothing is checked. A spike package whose `GraceUI\` folder is a test build with a
  `graceui.toml` of its own is checked against it: repack from the build's `GraceUI\` folder whole.
- **No change to the protocol or the ABI** (1.26, 1.14).

## 142. The structure golden with what the spaces published (2026-12-04, D336; GraceUI 0.2.115)

- **What changed.** U6 for pages with data: `grace_view_tests` writes `structure-published.txt` over GraceUI's own and
  the demo's fixtures, and the browser view's DOM test must match it line for line. Every focus stop on published data
  now has its words in both views: a table row's control named by its row ("Dismiss: Ada Marsh"), with its switch's On
  or Off, a row secret's status or a drawer's closed; a master list's row by its first two columns, the chosen one
  selected; Show more; a document's links; a report's parts, Copy and Save; a map's legend and timeline; an editor's
  buttons, notes, fields and list items. The browser view marks each with grace-view's name (`data-focus`), and
  `structure_dump` takes a space's topics and paged rows (`StructureData`).
- **For EldenNet.** Nothing to change. `grace-dev --structure` and the space check's `--structure` (D334) still compare a
  space folder with nothing published; your pages with their data stay in your own goldens (G20). If you want the
  published walk over your space folder's `topics.json` and `paged.json`, say so and it can follow as an option of both.
- **No change to the protocol or the ABI** (1.26, 1.14).

## 143. The spike report reads a run's files for anything personal, and run C (2026-12-04, D337; GraceUI 0.2.116)

- **What changed.** `tools/grace-spike/report.py` scans each run's `graceui-spike.jsonl`, `graceui-log.txt` and
  `graceui-faults.txt` for a path, a user's folder, an e-mail address, a SteamID, a key or a non-loopback IPv4 address:
  a hit fails the run (`nothing_personal`), by kind, file and line, never by its text. A run without the log leaves the
  rule unmeasured and optional. The spike README (`tools/grace-spike/README.md`) gains run C, GraceUI's folder
  half-copied in game (about 3 minutes, optional, with any run's launch), answered by hand as `folder_notice=yes|no`,
  and a table of what the runs answer of GraceUI's criteria U2, U3, U4, U7, U8 and U9 and what each still needs.
- **For EldenNet.** At the next spike package: carry the README as it is, and, if you list GraceUI's runs in your own
  README, add run C after B (no launcher change: it uses any run's launch). `report.py`'s new rule needs nothing of the
  package. Nothing else to change.
- **No change to the test build, the observer, the protocol or the ABI** (1.26, 1.14).

## 144. U4 judged in game: the menu's frames' cost apart (2026-12-04, D338; GraceUI 0.2.117)

- **What changed.** The test build keeps the cost of the frames that drew GraceUI's menu apart from the others
  (`GraceUI_Test_GetMenuFrameCosts`), and its state names the back buffer's size and whether Steam says this is a Steam
  Deck. The observer writes `menu_cost_frames`, `menu_own_p50_us`, `menu_own_p99_us`, `buffer_size` and `steam_deck` on
  each state line, and `report.py`'s optional `menu_cost` judges U4: GraceUI's own work at p99 with the menu drawn,
  within 800 us, or 1500 us on a Steam Deck. Step 3 of A0 to A4 now keeps the menu open, untouched, for 20 s.
- **For EldenNet.** At the next spike package: carry 0.2.117's test build and `grace-spike.dll` together (an older
  observer ignores the new export; a newer observer beside an older test build leaves `menu_cost` unmeasured), and the
  README as it is. If your own README repeats GraceUI's steps, A0 to A4's step 3 gains the 20 s. Nothing else.
- **No change to the protocol or the ABI** (1.26, 1.14); the test build's state grows at its end.

## 145. U3 judged in game: each holder's closes by its way out (2026-12-04, D339; GraceUI 0.2.118)

- **What changed.** The test build counts each close of an input holder by its kind (the menu, a panel, a modal) and its
  way out, and its input report appends the three arrays. The observer writes `menu_closes` and `panel_closes` on each
  state line, and `report.py`'s optional `exit_paths` judges run B's new step 8: the menu closed by F5 and by Esc twice,
  an Alt+Tab that lets go of input while the menu stays open, and the typing test ended twice by the player's exit (F5
  twice within 2 s, then Esc held 1 s), with no press reaching the game. Run B's quit moves to step 9.
- **For EldenNet.** At the next spike package: carry 0.2.118's test build and `grace-spike.dll` together, as for
  0.2.117, and the README as it is. If your own README repeats GraceUI's run B, add step 8. EldenNet's F11 view and chat box are
  panels like the typing test, so their closes are counted too, but no rule reads them yet; say if you want one.
- **No change to the protocol or the ABI** (1.26, 1.14); the test build's input report grows at its end.

## 146. U4 judged in game with the menu closed: the panels' frames apart (2026-12-04, D340; GraceUI 0.2.119)

- **What changed.** The test build keeps the cost of the frames that drew a mod's panel with the menu closed apart from
  the others (`GraceUI_Test_GetPanelFrameCosts`). The observer writes `panel_cost_frames`, `panel_own_p50_us` and
  `panel_own_p99_us` on each state line, and `report.py`'s optional `panel_cost` judges U4's second half: GraceUI's own
  work at p99 with panels drawn, within 1000 us, all panels together. A0 to A4's step 4 keeps EldenNet's view open for
  20 s; run B's typing test counts too.
- **For EldenNet.** At the next spike package: carry 0.2.119's test build and `grace-spike.dll` together, and the README
  as it is. If your own README repeats GraceUI's steps, step 4 gains the 20 s. The ring times GraceUI's side alone (the
  lists lent, layered and submitted, and an `on_present` callback's time); your view's own build time on your thread
  stays your C3's to measure.
- **No change to the protocol or the ABI** (1.26, 1.14).

## 147. The browser view's own faces (2026-12-04, D341; GraceUI 0.2.120)

- **What changed.** The browser view's bundle now holds nine WOFF2 faces in `web\assets\` (Cinzel, EB Garamond, Noto
  Sans and Noto Sans Mono, 241 KiB in all), subsets of GraceUI's own fonts made at build time, and the page loads them
  before it first draws. Until now it drew in the system's fonts wherever those were not installed.
- **For EldenNet.** Nothing to change if you serve GraceUI's `web\` folder as released: `graceui.toml` lists the faces
  with the other files. If your launcher compiles the web app in (G29's `MemoryFile` route), carry every file of
  `web\dist\`, the faces among them, or its pages fall back to system fonts. Your pages need no change: they use the
  tokens' families, which are now these faces.
- **No change to the protocol or the ABI** (1.26, 1.14).

## 148. The menu's first frames after F5, measured in game (2026-12-04, D342; GraceUI 0.2.121)

- **What changed.** The test build counts each opening of the menu and keeps GraceUI's own work at its worst over the
  first five frames of each. The observer writes `menu_openings` and `menu_opening_max_us`, and `report.py`'s optional
  `menu_opening` judges them against 1.5 times the menu's budget (1200 us, or 2250 us on a Steam Deck), §8's first
  frame after F5. No step changes: every run opens the menu already.
- **For EldenNet.** At the next spike package, carry 0.2.121's test build and `grace-spike.dll` together, as before.
  Nothing else.
- **No change to the protocol or the ABI** (1.26, 1.14); the test build's state grows at its end.

## 149. The cursor read at the grant (2026-12-04, D343; GraceUI 0.2.122)

- **What changed.** At a new holder of the mouse (the menu, or your chat box or F11 view when they take the mouse),
  GraceUI reads where the cursor is on the thread that asked for input, just after the grant, rather than in the
  holder's first frame on the present thread. Under Wine and Proton those calls cost up to a millisecond each; the
  menu's first frame after F5 fell from about 1.5 ms to under 0.9 ms in the harness.
- **For EldenNet.** Nothing to change: `request_input` answers as before, and your holder's pointer starts where the
  cursor is, as before. If you call `request_input` on your own thread, that thread now makes the two cursor calls.
- **No change to the protocol or the ABI** (1.26, 1.14).

## 150. The idle server sleeps (2026-12-05, D345; GraceUI 0.2.123)

- **What changed.** grace-serve's I/O thread no longer wakes every second while nothing is due. With no connection, no
  live upload ticket and the home network off, it waits for a socket or its wake alone. `ServerStats` gains `wakes`.
- **For EldenNet.** Nothing to change. Your launcher, which hosts grace-serve outside the game (G29), gets the same
  quiet server when no page is open; `ServerStats::wakes` is there if your own tests want it.
- **No change to the protocol or the ABI** (1.26, 1.14).

## 151. An independent review's findings, fixed (2026-12-05, D346; GraceUI 0.2.124)

- **What changed.** A mouse holder's starting cursor is read after its confinement and never overwritten by an older
  grant's note (D343). The test build counts an opening of the menu by the holder whose list a frame draws, so a
  reopen during the fade out counts (D342). The spike observer writes `menu_openings` and `menu_opening_max_us` on
  every state line, and `report.py` tells a build before 0.2.121 by the header's version. Run B's `exit_paths` fails on
  characters, mouse and raw input reaching the game, not only presses, as `nothing_passed` does. The browser view draws
  even when the browser refuses a face. The report's privacy scan finds IPv6 addresses and no longer takes a version's
  four numbers for one.
- **For EldenNet.** Nothing to change. A spike package built with 0.2.124's test build and observer gives the
  corrected `exit_paths` and `menu_opening` verdicts; older packages read as before.
- **No change to the protocol or the ABI** (1.26, 1.14).

## 152. The browser view's fourth security review (2026-12-05, D348; GraceUI 0.2.125)

- **What changed.** GraceUI's log file and its Log page leave out a line that seems to name a network address other
  than loopback's, an e-mail address, a SteamID or a key, as they already left out one that names a path. The server
  and the host read `graceui.toml` by one rule: a name outside `web/` that breaks the naming rule makes both refuse the
  list. The spike report's privacy scan also finds an IPv4 address followed by a full stop.
- **For EldenNet.** Nothing to change. Lines EldenNet writes through the log slot (D323) that hold any of those
  shapes are now replaced in the file and on the Log page by one saying a line was left out; EldenNet's own lines name
  none by its PV rules. A launcher that writes `graceui.toml` keeps to the release tool's names.
- **No change to the protocol or the ABI** (1.26, 1.14).

## 153. The release tool writes no list grace-serve refuses (2026-12-05, D349; tools only, after GraceUI 0.2.125)

- **What changed.** `tools/release/manifest.py` now refuses, when it writes `graceui.toml` and when it checks one, what
  grace-serve refuses since D348. That covers a web file of a type the server does not serve, one over 16 MiB or all of
  them over 64 MiB, a name `api` or under `api/`, and a list over 64 KiB.
- **For EldenNet.** Your release job and launcher, if they run `manifest.py check` from GraceUI's tag, now fail early on
  such a folder instead of shipping one the game would refuse. GraceUI's own release folder passes as it is. Nothing to
  change unless you add files of your own to GraceUI's folder, which no release should.
- **No change to the protocol, the ABI or graceui.dll.**

## 154. A panel moved or resized in place (2026-12-05, D350; GraceUI 0.2.126, ABI 1.15)

- **What changed.** A new slot, `set_panel_bounds(consumer, panel_id, &bounds)` (cap `panel-bounds`), moves or
  resizes one of the mod's panels in place: anchor, `x`, `y`, `width` and `height`. Its layer and flags must be the
  panel's own. The panel keeps its id, its shown state, its last list (drawn clipped to the new bounds until you submit
  one) and any holder, and the move takes none of the mod's 16 panels. The C++ wrapper `graceui_sys.hpp` and the C mock
  have it.
- **For EldenNet.** This fixes the review's first point. `Surfaces::panels` and the choice panel (`chat.cpp`) can now
  keep one set of panels for the session. At each `GRACEUI_EVENT_DISPLAY` or change of the Menu size, call
  `set_panel_bounds` with the new `surfaces::*_panel` bounds and submit new lists, instead of making new panels. Keep
  the current path as the fallback where `has_cap("panel-bounds")` is false (a GraceUI before 0.2.126).
- **ABI 1.15**, appended: the table grows to 240 bytes. Protocol 1.26 is unchanged.

## 155. A mod's Dear ImGui drawn at its scale (2026-12-05, D351; GraceUI 0.2.127)

- **What changed.** `graceui_imgui.hpp`'s `DrawList::build` now puts every vertex and clip rectangle in the panel's
  pixels as Dear ImGui's own renderers do, (p − `DisplayPos`) × `FramebufferScale`. Before, it copied vertices as laid
  out and moved only the clips by `DisplayPos`. `feed` divides the pointer by `io.DisplayFramebufferScale`. With
  Dear ImGui's defaults (`DisplayPos` (0, 0) in a headless context, `DisplayFramebufferScale` (1, 1)) nothing changes:
  `build` still copies the vertices as they are.
- **For EldenNet.** Nothing is required. The F11 view and any panel on `graceui_imgui.hpp` can now follow the content
  scale. Lay out at the design size (`io.DisplaySize`), set `io.DisplayFramebufferScale` to the scale, pass the
  panel's pixel size to `build`, and give the panel its bounds with `set_panel_bounds` (§154) before submitting. If any
  of EldenNet's contexts sets `DisplayFramebufferScale` to something other than (1, 1) today, its lists are now drawn
  at that scale. `examples/hello-panel` shows the whole path.
- **ABI and protocol** unchanged (ABI 1.15, protocol 1.26); the header is the mod's side.

## 156. The in-game review's fixes (2026-12-05, D352; GraceUI 0.2.128)

- **The `log` slot** judges a mod's whole text before cutting it to one line. A text that seems to name a place on the
  PC, an address, an e-mail address, a SteamID or a key is replaced by one line saying so, in the debugger's output
  too. A key is now also known by its name: "API key:", `api_key`, a quoted JSON name, `OPENAI_API_KEY=`, and names
  ending in `token`, `secret` or `password`, followed by a value of 8 or more characters. The common providers' key
  shapes count too (`gsk_`, `xai-`, `hf_`, `ghp_`, `AIza`, besides `sk-`). A cut line now keeps its ellipsis.
- **For EldenNet.** Check that no ordinary line of EldenNet's ends a name in `token`, `secret` or `password` followed by
  `:` or `=` and 8 or more characters: such a line is now left out of GraceUI's log. `max_tokens=4096` and
  `tokens: 1234` still pass. A line that does name a key should not be written at all (PV3).
- **`request_input`** no longer answers `not_now` for a shown panel that another of the mod's threads is moving with
  `set_panel_bounds` at that moment.
- **The C mock** refuses panel offsets the host refuses: infinite, or beyond ±16384 pixels.
- ABI 1.15 and protocol 1.26 are unchanged.

## 157. Windows in GraceUI's desktop (2026-12-05, G46, D353 to D357; GraceUI 0.2.129)

- **What changed.** GraceUI's area, its menu, is now a desktop: mods' windows open inside it, over the menu, and the
  player clicks, drags, resizes and closes them as on a computer's desktop. The menu is full screen (the default) or
  windowed, by **Layout in game** on GraceUI › Menu; **Pad pointer** there lets the left stick move the Grace pointer.
  The desktop is one input holder, the menu's: while it is open no in-game panel takes input, and `request_input`
  is refused naming GraceUI, as while the menu is open today.
- **ABI 1.16**, appended: `create_window` and `open_window` (the table grows to 256 bytes); `GraceUiEvent` grows to 192
  bytes (`panel_id`, `window_event`, `window_why`, `window_width`, `window_height`) with a new kind,
  `GRACEUI_EVENT_WINDOW`; cap `windows`. A window's events reach only a poll whose event is 1.16's size. Protocol 1.26
  is unchanged.
- **For EldenNet.** Nothing is required: the chat box, the choices and the subtitles stay in-game panels on the game
  screen (G46), and work as before. Two things to know:
  - While the player has GraceUI's desktop open, a panel's `request_input` is refused naming "graceui" (it was
    already, while the menu was open), and so is an `open_window` while an in-game panel holds input.
  - The F11 view may become a window, if Engine wants it: made once with `create_window` (a key such as `debug-view`,
    resizable), opened on F11 with `open_window`, its events fed to its context by their `panel_id`
    (`graceui_imgui.hpp` takes them). The player could then keep it open beside GraceUI's pages and EldenNet's own,
    move it, and find it where they left it. `examples/hello-windows` shows the whole path. This is Engine's call.
- **The cursor** is now confined and freed by GraceUI's own thread alone, in the order holders came and went: the race
  §156 left open is gone. Nothing changes for a mod.
- **View on a pad** now hides or shows the menu's hints when it is let go, not pressed, so that View held with RB or LB
  (the desktop's cycle) never toggles them.

## 158. The spike observer's window test (2026-12-06, D358; GraceUI's tools, the test build unchanged at 0.2.129)

- **What changed.** GraceUI's observer, `grace-spike.dll`, opens a window test on F8 when the test build has windows
  (0.2.129 and later): a window in GraceUI's desktop that the player moves, resizes, presses and closes. Its notice now
  reads "GraceUI spike: recording. F9 opens the typing test, F8 the window test." At each close the report gets a
  `window` line (numbers and fixed words only), and `report.py` judges it: `window_test` (needed with such a build),
  `window_windowed` and `window_pad` (optional, the last by hand). `tools/grace-spike/README.md` gives run B a step 9
  for it, with a pad part.
- **For EldenNet.** Nothing in EldenNet's code. The next spike package carries `grace-spike.dll` and `report.py` from
  GraceUI's main at or after this change, with a 0.2.129 or later test build; its README's run B points to GraceUI's
  step 9, and the owner's answers may add `window_pad=` when they have a pad. EldenNet binds nothing to F8 today; if a
  later hotkey of EldenNet's takes it, the player moves one of them on GraceUI's Hotkeys page.

## 159. A showcase build of the browser view (2026-12-06, D359; GraceUI's tools, graceui.dll unchanged at 0.2.129)

- **What changed.** `npm run -s build:showcase -- <space folder> --out <dir> [--increment X.Y] [--check]`, in
  GraceUI's `web/`, builds the real browser view over GraceUI's own space and one space folder (the files check:space
  takes), played in the page with invented sample data: static files with relative paths, a strict CSP of their own,
  nothing outside the page's origin, and the bundle's licence file. `--check` opens every rail page at 1280 by 800 and
  390 by 844 in both themes and fails on a console error, a CSP violation, an off-origin request, text under 4.5:1 or a
  finding of the accessibility audit. What a showcase build does not do that the real view does is in GraceUI's
  `web/README.md` ("A showcase build").
- **The view itself**, for every build: the collapsed rail's flyout now stays inside the window, and on a narrow
  window (a phone paired over the home network, G9) the top bar's controls and a page's actions wrap below rather than
  running off the side.
- **For EldenNet.** The interactive showcase (S7.7.b) can be built from the space folder `en_pages_browser` already
  assembles, with no renderer of EldenNet's own: run the command from GraceUI's `web/` after `npm ci --ignore-scripts`
  (and `npm run fonts`, for the faces), with `--check`, then publish the folder. Nothing in EldenNet's code changes.

## 160. A table column's tag (2026-12-06, D360; GraceUI 0.2.130, protocol 1.27)

- **What changed.** A table column may name in `tag` another member of the row. Each row that holds it, as words or a
  number and not empty, shows it as a chip after the cell's words, in game and in the browser, cut to 24 characters
  (the 24th an ellipsis). A row without it shows nothing more and keeps no room for it. In a row's drawer the chip
  follows the value. In game, a name too narrow for its words and the chip keeps its words and leaves the chip out. A
  switch's and a row secret's column take none. It is a field of the topic's body, as `numeric` and `drawer` are: no
  page lint applies, and a GraceUI older than 0.2.130 leaves it out without a word.
- **For EldenNet** (K25, option 2): set `tag: "tag"` on the roster's Name column, and keep `tag` as a `drawer: true`
  column so that a filter can name it; option 1's Tag column can go once EldenNet pins 0.2.130. The row's name in a
  row action's label ("Dismiss: ‹name›") stays the first column's words alone, without the tag.

## 161. A graph component, the journey graph's browser half (2026-12-06, D361; GraceUI 0.2.131, protocol 1.28)

- **What changed.** Page data gains `graphs` (at most 4) and the `graph` component, as proposal 0020 describes, with
  the field names settled in the build: a node's `detail` (not `row`) opens the member `<detail_family>/<detail>` of
  the graph's `detail_family`, a family of the space's own, in the page's sections below the graph, as a map item's
  detail does (D312); `time` is the axis's words as a string ("Play time" if none). The body is `{nodes, links}`, at
  most 4096 nodes, 16384 links and 384 KiB as JSON (a topic is one frame, and a tab whose queue passes 512 KiB is
  closed). The browser draws it in 3D with the look the owner asked for in K34; the plain look is GraceUI's setting
  Graphs. In game, until 0.2.132, the section shows its title and "Shown in the browser view.", and a section that
  draws only the detail family waits unshown, in both views, until a node is chosen.
- **For EldenNet.** Declare the journey graph under `[[graph]]` in your space file (kinds with their icons from the
  category icons, link kinds, `time`, and `detail_family` for the Playthrough's detail) at `minor = 28`, put the block
  on the Playthrough page, and publish `{nodes, links}` with node ids that stay the same between publishes and only
  what the player has reached. GraceUI's demo space has a worked example (`year`, the page The year, its fixture
  `lantern.year`), and check:space and the lint check yours. Proposal 0020 §8's questions stay open: details beyond the
  people, your size estimate, kinds and icons, groups, and the range against a timeline.

## 162. The journey graph in game (2026-12-06, D362; GraceUI 0.2.132, no protocol change)

- **What changed.** The game's menu draws a `graph` block from the same page data as the browser, laid out the same:
  lit bodies with their kind's icon, links and threads of light over a floor of rings, with the browser's legend,
  range, walk, card and detail. Enter (A) explores it; the arrows (d-pad) walk it in time and along links; Enter opens
  a node; Esc (B) steps back; LB RB turn, the right stick tilts, the triggers zoom. Its stops are the browser's in the
  structure both views share. A graph larger than the menu's share of vertices is drawn coarser before anything is
  left out, the focus and its links first.
- **For EldenNet.** Nothing to change: the journey graph's page data at `minor = 28` draws in both views. Pin 0.2.132
  for the game's half; GraceUI's own Graphs setting (Full or Plain) now applies in game too.

## 163. A graph in parts, a scoped graph, and six icons (2026-12-06, D363 to D365; GraceUI 0.2.133, protocol 1.29)

Your K37 §8 answered: (1), (3), (4) and (5) taken as you gave them; for (2) a body in parts, as a map's trail is sent
(D308), rather than a thread GraceUI draws, which would save only the thread's third and still leave a long journey
past one frame. Your K39 is built too: the scoped graph.

- **A correction first.** D361's limit of 384 KiB a body was wrong: no frame to a page passes 256 KiB (§6.8), so a body
  of 384 KiB could never have reached a view. Each body, the topic's and each part's, is now held to 256 KiB as JSON
  by the lint (D361 amended by a dated note).
- **What changed: parts** (D364). A graph may declare `family`, a state family topic of the space's, not private and
  not its `detail_family`; its topic's body may then name `parts`, at most 64 keys of 1 to 32 of a-z, 0-9, '.', '_'
  and '-'. Each key is the member `<family>/<key>`, whose body is `{nodes, links}`. Both views read the parts in the
  order named and then the topic's own; a node id seen before is left out; a link may join nodes of two bodies (the
  thread runs across them); the limits (4096 nodes, 16384 links) count across them all. A view watches each member
  once the topic names it, and draws the graph once every one has come, laid out whole; while a part newly named is on
  its way it keeps the graph last drawn whole, so the player never sees it jump or open on a part of it.
- **What changed: icons** (D363). Six line icons of our own after 1.22's sixteen: `person` (one figure), `pin` (a
  place marker), `swords` (crossed blades), `candle`, `flame` and `broken` (a broken blade). With the ones already
  there, your kinds map as: person `person`, place `pin`, story `book`, talk `chat`, boss `swords`, beside `shield`,
  death `candle`, rest `flame`, fell `broken`. They are 1.29's, so the lint refuses them below `minor = 29`; any
  category may use them too.
- **What changed: a scoped graph** (D365, your K39 (a) to (c)). On a scoped page a graph block's topic may be a family
  of the space's own; it draws the scope's member, `<family>/<scope>`, as the page's other family blocks do. Still
  refused: a private topic, a family on a page that is not scoped, a scoped master page's detail family, and the
  graph's own `family` or `detail_family`. At a change of scope both views begin the graph afresh (camera, focus,
  exploring, legend and range), and the thing chosen in it, with its detail below, is let go and not brought back on a
  return. The lint checks every member's fixture (`journey.graph/1`, `journey.graph/2`, ...) as a body of its own, its
  parts with it. GraceUI's demo has the worked example: The year is scoped by season, `lantern.year/winter` (with its
  spring as a part) and `lantern.year/autumn`.
- **For EldenNet.** Build the journey graph's page data at `minor = 29`, its block on your scoped Journey page bound
  to the family `journey.graph`; add a second state family topic for the parts (for example `journey.graph_part`) and
  name it as the graph's `family`, its keys carrying the journey (`3.s1`, `3.s2`, ...), since a family's members are
  shared by every journey. Keep the closed stretches of a journey in parts and the
  newest stretch in the topic's own body, so that a change sends only the topic: with about 1,700 shown nodes and
  5,000 links at 400 to 530 KiB, three or four parts of a few hundred nodes each, under 256 KiB apiece, are enough.
  When the topic's own body grows past what you want in it, publish the new part first, then the topic naming it with
  its own body emptied; a view keeps the last whole graph for the moment between. Publish a part's member when a view
  watches it, as any family member; the lint and check:space check your fixtures' parts (each part a fixture
  `<family>/<key>`). GraceUI's demo has a worked example: the year's spring is `lantern.year_part/spring`.

## 164. A long journey's parts reach a tab, and the game's menu draws it to its end (2026-12-06, D366, D367; GraceUI 0.2.134, no protocol change)

- **Your K43 (2): a part republished under its key** is read again in both views, as any watched member is: the graph
  is laid out afresh with the new body once it has come, and what the player chose stays chosen (below). The view's
  parts test republishes the spring with a changed moment and checks that its new time is drawn, then that the focus
  on a person stays on that person when a place leaves the part.
- **Your K43 (4): the budgets.** In the browser, a tab subscribes to every part at once, and their states used to go
  to it in one pass: a burst past the tab's send queue of 512 KiB closed it (your 300-hour case of 809 KB; the
  120-hour case of about 450 KB was near it). Now a state waits while the tab's queue holds anything and the state
  would take it past half, and is sent as the tab reads (D366); a tab that reads nothing for 5 s while states wait is
  closed, with a line in GraceUI's log. The server suite sends a burst of twelve 40 KiB parts through a 128 KiB queue
  to a tab that reads them, and closes one that reads none. In the game's menu, the layout runs on GraceUI's thread:
  the harness's long journey (2,030 moments and 60 people in 11 parts, its largest 36,776 bytes, 4,059 links over 120
  hours) is laid out and drawn in under 2 ms a frame, and its parts are each watched once named.
- **What changed in game** (D367). The menu drew the nearest nodes whole and nothing past its share, so a long
  journey ended a third of the way along; it now draws every node at least as a dot, a node within a few pixels of a
  nearer one as that one, the nearest whole, and each thread as one line through its nodes in order, so that the
  journey is drawn from its start to its last moment, within a mod's 13,107 vertices with the page around it. Nothing
  for you to do: the page data are as before.
- **Your K43 (5): links faint at rest** (D366). A link is drawn whole when it is the hovered or focused node's, and the
  thread whole while nothing is focused; every other link at 35 %, in both views.
- **Found on the way** (D366). When a graph's body changed, the focus, the open card and the camera's anchor were
  kept by their place in the body, so a republished part could move them to another node; they are kept by the
  node's id now, in both views.
- **For EldenNet.** Keep stretches of a few hundred moments in each part (500 at most), as before; nothing else
  changes. A journey of 2,000 moments reads whole in both views.

## 165. A graph's chains and their rows (2026-12-06, D368; GraceUI 0.2.135, protocol 1.30)

- **Your K44, K47 and K49** (the owner's O212 and O213): the design is proposal 0021, and its part A is built. Part B
  (pictures: the capture service, ABI 1.17, then picture nodes, protocol 1.31, with G47's batch in game) comes next.
- **What changed: chains** (D368). A graph's body (its topic's or a part's) may hold `chains`, at most 256 across its
  bodies: `{id, title, kind, detail?}`, `id` of a node id's form, `title` one line of 1 to 80 characters, `kind` one of
  the graph's node kinds (so declare one for the foes' chain), `detail` a member of the graph's detail family. A node
  names its chain with `chain`. A chain's steps are its nodes by `t`, then `id`; the strand between them is implied,
  so send no link for it. Both views lay a chain's steps on one strand along play time, the chains apart across the
  axis in the order of their first steps, and draw each strand as a gold thread. Below the view, a row a chain: its
  title and count, then its steps numbered and wrapped. A row is one stop (`graph-chain:<graph>/<chain>`): ← and → light
  its steps, Enter frames the chain (the camera holds its steps, the rest at 35 %), Enter again opens the lit step;
  Escape closes the step's card, then the framing. The legend and the range rule the rows as they rule the view.
- **What changed: a private detail family.** From 1.30 a graph's `detail_family` may be private (D274): a step's
  conversation and memories are drawn in their blocks alone, never in search, a title, a URL or storage.
- **For EldenNet.** Build the journey graph at `minor = 30`: `chains` in the topic's own body, each person's chain
  first-step their meeting, the foes' chain with a kind of its own; steps in parts as now; drop the `thread` kind and
  the person-to-moment links; keep the links between chains that tell something (a fight beside someone to the foe
  felled in it). A step's `detail` names a member of a private step family that holds its conversation and the
  memories kept from it; a folded run is one node, named by its first talk with the tip "N talks", whose detail lists
  its talks. The lint names chains and a private detail family below 1.30. GraceUI's demo gives each keeper of its year
  a chain (`lantern.year/winter`).

## 166. Pictures of the game's screen (2026-12-06, D369; GraceUI 0.2.136, ABI 1.17)

- **Your K47, and the owner's O213 and K52**: proposal 0021's part B, its first half. Picture nodes in the graph and
  their routes (protocol 1.31, with G47's batch in game) come next, in 0.2.137.
- **What changed: the capture service** (D369, ABI 1.17, cap `pictures`). `capture(consumer, &request, &ticket)` asks
  for a picture of the game's frame, or a crop of it (`GRACEUI_CAPTURE_CROP`, the crop in fractions of the frame, at
  least a sixteenth each way), under a key of 1 to 64 of `a-z 0-9 . _ -`. It answers at once: `GRACEUI_OK` with a ticket,
  `GRACEUI_BUSY` (a new status, 13: three of the mod's waiting, in flight or ended and not yet polled), or
  `GRACEUI_REFUSED`. GraceUI takes it at a later frame, before its own overlay draws (no menu, panel, notice, chat box
  or window in it), and the end comes to `poll` as `GRACEUI_EVENT_CAPTURED` (14) in an event of 1.17's size (216
  bytes): `ticket`, `capture_status` (ok, overlaid, failed or off) and, taken, the picture's size (512 on its longer
  side at most). `forget_pictures(consumer, prefix, length)` deletes the mod's pictures under the prefix at once.
- **Where they are kept.** `Game\GraceUI\user\pictures\eldennet\<key>.jpg` and `<key>.thumb`, GraceUI's store, not
  EldenNet's folder: EldenNet reads none of them back. A mod's pictures are held to 256 MiB; past that `capture` is
  refused until it forgets some. On an HDR screen the picture is mapped to SDR at the player's paper white.
- **The player's switch.** GraceUI › Installed mods gains a Pictures section: each mod that asked for a picture this
  session, what it keeps, and a switch, on by default (the owner's word in K52). Off, captures end `off` and the
  pictures are not shown, though kept.
- **For EldenNet.** Build to ABI 1.17 where you take pictures (your connect's `abi_minor` 17, and an event of 1.17's
  size in your poll). Ask a capture when a step's event happens, with the speaking character's box as the crop where
  you have it, keyed by journey and step (`j3.s41`); keep the ticket with the step until its end comes, and treat
  `overlaid`, `failed` and `off` as a step without a picture. Forget a journey's pictures by its prefix (`j3.`) when
  the journey is forgotten. Name the key in the step's node as `image` once protocol 1.31 is out (0.2.137); until
  then the pictures are kept and not shown. The C mock keeps a capture waiting until a test ends it
  (`graceui_mock_end_capture`).

## 167. A step's picture in the graph, and a quotation (2026-12-06, D370 to D372; GraceUI 0.2.137, protocol 1.31)

- **Your K47 and K49 §3, the owner's O213 and G47**: proposal 0021's part B, its second half, after 0.2.136's
  capture service (§166).
- **A node's picture** (D370). A graph's node may name `image`, a picture key of your mod's (`j3.s41`, as you key your
  captures). In the browser on this PC the node wears the picture as its face, cut to a disc inside its rim, and its
  step shows it in its row; GraceUI fetches it from its own store by a route of its own on the page's origin
  (`/api/picture/eldennet/<key>`), behind the session cookie and the same-origin checks, and never to a device paired
  at home, where the node keeps its body. Nothing of the picture goes into the topic.
- **In the game's menu** (D371, G47). When the Journey page opens, GraceUI composes the newest 210 pictures its graph
  names (by the nodes' `t`) into one texture and uploads it once; it is composed again only at a later opening after
  one of them was captured again or forgotten. A picture taken while the page shows appears at its next opening; nodes
  past the 210 keep their bodies. The plain look (`ui.menu.graphs`) shows none.
- **A quotation** (D372). A document's block may be `{"quote": words, "by": who}`: plain words set in from the text in
  the serif's italic, and who said them below, one line of at most 64. For a line an NPC said, in a guide or a card's
  document; never searched.
- **For EldenNet.** Build to `minor = 31` where a node names `image`; the lint names it below 31. Name a step's key as
  its node's `image` once the capture's end is `ok`, and leave it out for a step whose capture was `overlaid`,
  `failed` or `off`: a node naming a key that is not kept shows its body, but costs a lookup at each opening. Your
  answer to K60 §3: a member's key may be as long as a topic allows (64 bytes for `journey.step/<key>` whole), so
  the 51 bytes you keep to are right; a picture key is 64 of its own.


## 168. A capture's bytes, for the mod that asked it (2026-12-07, D373; GraceUI 0.2.138, ABI 1.18)

- **Your K65**: the vision ask, (a) to (c). It fits under your O214 (proposal 0011 §3.9, §4.2, §6): GraceUI hands the
  picture to EldenNet alone and sends nothing anywhere; the consent before a picture leaves the PC, and where it goes,
  stay EldenNet's.
- **What changed** (D373, ABI 1.18, cap `picture-bytes`). `capture` takes a new flag, `GRACEUI_CAPTURE_BYTES` (2): the
  picture is taken as any capture, before GraceUI's overlay draws, the crop as before, its longer side the request's
  new `longest_side` (64 to 2,048; 0 asks 1,280; never more than the crop's own), and it is never kept, never counted
  in the 256 MiB and never shown in a view; the key is not read. Its end comes to `poll` as `GRACEUI_EVENT_CAPTURED`,
  with `picture_bytes`, new at the end of the event (224 bytes at 1.18), the JPEG's length (quality 85, SDR on an HDR
  screen as a kept picture is). `take_capture(consumer, ticket, buffer, capacity, &length)`, the table's new last slot,
  copies it and lets it go: `GRACEUI_OK`; `GRACEUI_FULL`, `length` its size, for a buffer too small (it is kept);
  `GRACEUI_REFUSED` for a ticket not held. GraceUI holds the bytes 10 s from the end, then lets them go, and at once
  at a disconnect. Bytes held and not taken count among the mod's three captures at a time.
- **The player's sight of it.** GraceUI › Installed mods' Pictures table gains a column, "Read by the mod": how many
  pictures each mod has taken as bytes this session. The player's Pictures switch turns bytes captures off too (`off`).
- **For EldenNet.** Build to ABI 1.18 where you take bytes (`abi_minor` 18, an event of 1.18's size in your poll, and
  the cap `picture-bytes` checked at connect). Ask with `GRACEUI_CAPTURE_BYTES` when the player's settings and consent
  allow a vision call, with the speaking character's box as the crop where you have it; when its end is `ok`, allocate
  `picture_bytes` and call `take_capture` from your own thread within 10 s. Treat `overlaid`, `failed`, `off` and a
  refused take as no picture for that call. Ask for the step's kept picture separately, under its key, if the journey
  should show it: a bytes capture is never shown. No protocol change: the page data stays at minor 31. The C mock ends
  a bytes capture with your test's own bytes (`graceui_mock_end_capture_bytes`) and lets them lapse with
  `graceui_mock_expire_bytes`.

## 169. The holder's pointer: its start, the mouse dropped and taken back, its shape (2026-12-11, D374; 0.2.139, ABI 1.19)

- **Your chat box** (EldenNet's proposal 0012, the owner's decisions of 2026-12-11, its §4): the pointer always shown
  while the box is open, starting over the box; Ctrl held for the camera; clicks, drags and corner resizes. The box is
  yours; these three are input's, so GraceUI's (invariant 16).
- **What changed** (D374, ABI 1.19, cap `pointer`).
  - `GraceUiInputRequest` gains `pointer_x` and `pointer_y` (40 bytes) and the flag `GRACEUI_INPUT_POINTER_AT` (2):
    with `GRACEUI_WANT_MOUSE`, the pointer starts there, in the panel's own pixels, within the panel. GraceUI puts the
    system cursor there too while the game is in front, and that holder's pointer follows the mouse's motion from the
    grant, so the game's recentred cursor never takes it back to the centre. Refused without the mouse, outside the
    panel, or from a request of 1.1's size.
  - `set_input_wants(consumer, wants)`, the table's 33rd slot: what your holder takes, changed while it holds, the hold
    kept (no new holder, no `INPUT_ENDED`, no notice). Dropping the mouse frees the cursor and hides the pointer, and
    anything held then stays hidden from the game until released; a press your box saw still ends in its events.
    Taking it back confines the cursor and shows the pointer where it was hidden, with its shape. `GRACEUI_OK`, also
    when nothing changes or you hold nothing; `GRACEUI_REFUSED` for 0 or another device.
  - `set_pointer_shape(consumer, shape)`, the 34th: `GRACEUI_POINTER_ARROW` (0), `_TEXT` (1), `_MOVE` (2),
    `_RESIZE_NWSE` (3), `_RESIZE_NESW` (4), in the Grace pointer's style; yours while you hold the mouse, until you set
    another or the holder ends; each holder starts with the arrow. Set it as the pointer moves over the box's parts
    (the events' `x` and `y` say where).
- **For EldenNet.** Build to ABI 1.19 for the box (`abi_minor` 19, the cap `pointer` checked at connect; without it,
  the box runs as now: no start, no Ctrl, the arrow).
  - Opened by the talk key: request keyboard and mouse (and the pad as now) with `GRACEUI_INPUT_EVENTS |
    GRACEUI_INPUT_POINTER_AT` and the start at the input row's right end, by the gear (0012 §3.7). Opened by the pad
    chord: no mouse, no start.
  - Ctrl's key event pressed: `set_input_wants` without the mouse; released: with it again. Ctrl comes to you as a key
    while you keep the keyboard; a drag under way when Ctrl goes down ends with its button's release in your events.
  - Shapes: the text beam over the input, the move shape while the box is dragged, NWSE over the top-left and
    bottom-right corners and NESW over the other two, the arrow elsewhere.
  - The C mock answers all three; `graceui_mock_input_pointer(&wants, &shape, &x, &y)` shows what your holder takes,
    its shape and its start. No protocol change: the page data stays at minor 31.

## 170. Your page opened in GraceUI's menu from a click (2026-12-12, D375; 0.2.140, ABI 1.20)

- **Your gear sheet's link** (proposal 0012 §3.6, part 3d; the Engine session's K183): "Kept in Settings › Interface ›
  Chat box" opens GraceUI's menu on `settings.interface`, the one home of the box's settings. Your shape, taken.
- **What changed** (D375, ABI 1.20, cap `open-page`).
  - `open_page(consumer, page, page_length, answer)`, the table's 35th slot: GraceUI's menu opened on one of your own
    pages that the game's menu shows, as its page key would (D306), answered at once in a `GraceUiInputAnswer`:
    granted, the menu open on the page (an open menu moves to it); refused naming the holder, when another mod holds
    input; not now with why (danger, loading, the game's menu, GraceUI not ready), nothing done and your holder kept.
    `GRACEUI_OK` with the answer; `GRACEUI_REFUSED` for a page not among yours in game (a `browser_only` one
    included), a mod built before 1.20, a null answer, an id empty or over 64 bytes, or a call from inside a callback.
  - Your box holding input: its holder hands input to the menu in one step and ends with `GRACEUI_CLOSED_OPEN_PAGE`
    (10) in your events, after your others. Anything held then reaches neither the game nor the menu until released
    (invariant 8), so the click's press or its release may call it.
- **For EldenNet.** Build to ABI 1.20 for the link (`abi_minor` 20, the cap `open-page` checked at connect; without
  it, the line is plain words). Call it at the link's click with `settings.interface`; granted, close the sheet as
  your holder's end says; refused or not now, keep the box as it is (its holder is yours still) and, if you like, say
  why in the box. The C mock answers it; `graceui_mock_menu_page()` shows the page it opened. No protocol change: the
  page data stays at minor 31.

## 171. Two reviews' and a fuzzer's fixes, and room for topics (2026-12-22, D376 to D379; 0.2.141, protocol 1.32, ABI 1.20 unchanged)

- **What changes for a mod, with no new slot:**
  - `request_input`, `open_window` and `open_page` are answered not now (`GRACEUI_NOT_NOW_NOT_READY`) while the game's
    window is not in front, as at an Alt+Tab. They were granted before, and the grant confined the cursor behind the
    other application.
  - A page key, as your map key, typed into a desktop's window, into the menu's search or while a key is being chosen
    on the Hotkeys page, is a letter there: the menu neither moves nor closes, and the letter never reaches the game.
  - `open_page`'s one odd end: where danger or loading comes in the very step of the handover, your holder ends with
    `GRACEUI_CLOSED_DANGER` or `_LOADING`, not `_OPEN_PAGE`, and the answer is not now.
  - A capture is read by the game's buffer and display, not by GraceUI's HDR setting: a player on an HDR display with
    GraceUI's HDR off gets a picture in the right colours. A capture request's `reserved118` must be 0.
  - A picture's key is never "." or "..".
- **For your journey graph:** the browser takes a graph of all 64 parts (a tab watches 96 topics, not 32), and asks for
  the newest 512 pictures a graph names. With Graphs on plain, a graph's page keeps the menu's opening and closing
  fades. Long labels now cost the graph some of its nodes' detail in game, a third of its share always kept.
- **Your three points (K309, D379).**
  - A space holds 128 topics. Past 64, build its page data with `--minor 32`; the lint names it otherwise, and your
    floor is then GraceUI 0.2.141. The model pickers' topics may stay as they are.
  - The lint holds a number's default and its most to its steps from its least, as the DLL does, so a default of 45 on
    steps of 10 from 0 fails in the build and no longer in the preview.
  - An `inert` setting shows "No effect in this version" alone, in both views.
- **For EldenNet.** Nothing else to build. If the chat box retries a not-now answer on its own, let it wait for the game's
  focus rather than ask each frame. The pin is yours to move when it suits.

## 172. Words the in-game menu cut short, shown whole, and Journey opened on its graph (2026-12-22, D380, D381; 0.2.142, protocol 1.32 and ABI 1.20 unchanged)

- **What was wrong.** An audit of your pages at 1ed907c7 with GraceUI's own faces' widths found 15 texts the menu
  ended in "…" at 1080p and 27 at a Menu size of 1.5, and 5 on GraceUI's own pages. Among yours: Memories' "Everything
  ... remembers of this journey", at 290 of its 721 pixels; the preset's choices on AI › Models and Providers ("Cloud
  budget, on OpenRouter"); the descriptions of Related links beside a list. The browser view cut only the choices.
- **What changed.** Nothing of yours needs changing: all of them are whole now at 1080p, on a Deck, at 1.5, on a wide
  screen and in Plain text. A table's cell wraps and its row grows (at most six lines); a table of one column has the
  row's whole width; a Related link's description wraps; a choice whose labels need more takes wider segments, then a
  second row of them; a refusal's words wrap. A paragraph no longer loses a full line's last letters.
- **Your Journey page opens on its graph** (D381). In game it opened scrolled down to Pictures per journey, for the
  graph's body comes a moment after the page: a page that starts with a graph or a map now waits at its top and lands
  on the picture as it comes, unless the player has moved.
- **For EldenNet.** Your in-game page goldens change where a cell, a link or a choice was cut in the fake face, which is
  wider than the real one: write them anew at the pin and read the difference. On 0.2.141 already, one golden differs:
  `characters.journey.world`, where grace-dev, which has no sprites, draws a node without its small icon (D376); the
  game draws it from the atlas as before.
- **For your own check.** `grace-dev --cut-words eldennet --space-dir <a state's folder> --increment 0.3 --fonts
  <GraceUI>/fonts [--size 1280x800 --scale 1.35] [--plain-text]` lists each text the menu would cut, with its page and
  its width, and exits with 1 if there are any.

## 173. Long lists and long tables (2026-12-22, D382 to D384; 0.2.143, protocol 1.32 and ABI 1.20 unchanged)

- **Why now.** Your History › Events is the first page near 500 rows, and a full roster will pass a hundred. GraceUI's
  views were tried with your own pages' data grown to 500 invented rows. Both were quick (at most 1.7 ms to lay a page
  out in game; 70 ms to open one in the browser, 45 ms a filter), but three things made such a page hard to use.
- **A list beside its detail** (D382). The list was as long as its rows, so a row chosen far down had its detail at the
  page's top, out of sight. The list now scrolls in a frame of its own, its label and filters above it, and stays
  beside the detail while the page scrolls. It holds for all your list pages: Payloads, Playthrough, Named NPCs, NPC
  types, Conversations, Memories and Docs.
- **Reading with the arrows, in game** (D383). ↑ and ↓ jumped over a plain table's rows, which are no stops. They now
  read on by half a page where the next stop is further away than the page's room, and to the page's end past the last
  one. While the focused control is out of sight, Enter brings it back and presses nothing.
- **Column labels** (D384). They stay at the page's top while their table's rows go by.
- **For EldenNet.** No page needs changing, and a page whose list and tables fit its room is drawn as before: your 29
  pages at 07297b9f draw the same as on 0.2.142. Two key scripts of your harness count ↓ presses past a table longer
  than the screen, which now takes presses to read:
  - `AI_KEYS`: 20 ↓ on Models, not 19. At 960 by 540 Prepared lines' table comes between its last setting and Memory.
  - `PAGES_KEYS`: Logs' tail comes between its search and Log detail, and how long it is varies. Press ↓ to the page's
    end, where it stays however many more come, then ↑ twice, past the two Related links, to Log detail's shortcut (30
    ↓ two frames apart from 1144, then ↑ at 1208 and 1212, was enough).
  With these two, all 40 of your GraceUI cases at 29741a5b pass on 0.2.143.

## 174. An editor with no fields, and the focus ring's air (2026-12-22, D385, D386; 0.2.144, protocol 1.32, ABI 1.20)

- **NPC types › Your notes.** For a type that takes no notes you publish no fields and a line saying why, yet both views
  drew Save, Check, Restore the previous version, Reset all and the draft's notes over it: seven of the eight types in
  your world fixture. They now show the word and the line, with nothing to press. The buttons are there whenever the
  document has a field.
- **The focus ring** (D386) stands 8 px clear of a section's label and of a tab at the sides, where it touched their
  letters.
- **For EldenNet.** Nothing to change in your pages. An in-game golden drawn with focus on a section's label or a tab
  has one line changed, its ring's `stroke gold.hi`: write them anew at the pin. A key script that goes ↓ through a tab
  of an editor with no fields meets no editor's stops there now.

## 175. One row for a category's only page, and pages in the menu's search (2026-12-22, D387, D388; 0.2.145)

- **What changed.** Home, Docs and Content packs each stood twice on the open rail, the category and its one page of the
  same name. Each is now one row in both views, the page's own, drawn where and as the category's was and marked as an
  open page's. Enter or a press opens the page and goes into it. In a narrow window its mark opens the page, with no
  flyout of one.
- **What did not.** Links, Related, Page Up and Page Down go to the page as before, and the space check lists the rail
  as it did. Protocol 1.32 and ABI 1.20 are unchanged. A category that gains a second page, or whose page has another
  name, has its own row again: nothing to declare.
- **Search in game finds pages** (D388). It found settings alone, though its field says "Search pages and settings":
  "memories" or "docs" found nothing. It now finds what the browser's search finds, in the same order: a page by its
  name first, then settings by label, synonym or key, then by help, and pages by description.
- **Its names.** In game its stop is `rail:<page id>`, as any page's: `rail:home`, `rail:docs` and `rail:content`, which
  your category ids share. In the structure dump it is `rail:page:home` alone, `selected` when open, where
  `rail:category:home` and `rail:page:home` were two lines.
- **For EldenNet.** No key script changes. Of your 40 GraceUI cases at 1a6e31d9 one walks the rail, `EDITOR_KEYS`: from
  System › Status past Docs and Content packs, closed, one row each before and now. All 40 pass, two of them with §173's
  edits. The in-game goldens of Home, Docs and Content packs change, their rail having one row fewer: write them anew
  at the pin. No other page's does.

## 176. A link to the setting behind a greyed page (2026-12-22, D389; 0.2.146)

- **What it is.** Your wish in K366. `space.state` may carry `settings`, beside `greyed` and `inactive`:
  `{"greyed": {"history.events": "They remember you is off, …"}, "settings": {"history.events": "<its key>"}}`. After
  the page's words both views draw a link, "Open the setting", which opens the setting's page on its row.
- **When it shows.** While the page is greyed by your words, `inactive`'s included. So `settings` may stay as it is and
  `greyed` alone change. There is no link for a key you have no setting of, a setting homed on that page itself, or one
  on a page of a later increment. Leave a page out of `settings` where its cause is something else, as at the title
  screen: a link to a setting that is on would mislead.
- **An older GraceUI** draws the words alone and still greys the page. Protocol 1.32 and ABI 1.20 are unchanged, and
  `greyed` and `inactive` are as they were.
- **In game** the link is the page's first control, `greyed:<setting key>` in the structure dump, and focus lands on it
  as the page opens. A key script that goes ↓ through a greyed page that has one needs one press more.
- **The words are whole.** In game a text longer than its one line was cut; it now wraps and the band grows. A text of
  one line is drawn as it was, so no golden of yours changes for it.
- **Your fixture is checked**: `greyed` names pages of yours, each text 1 to 200 bytes (a longer one greys nothing), and
  `settings` names settings of yours homed on another page.

## 177. The browser view in a phone's window (2026-12-22, D390; 0.2.146)

- **What changed.** In the browser a setting's help stands under its label and control, the row's whole width, and on a
  narrow window the control goes under its label. Your 106 rows at 390 px: 103 controls ran past their row, now none;
  18 of 30 pages scrolled sideways, now none, down to 320 px.
- **AI › Providers** was wider than its card at 1440 px: its key's field and addresses need more than a column's least
  width. Its last columns now go into each row's details while the table is wider than its card.
  *(0.2.146 could freeze the page doing it; mended in 0.2.147, §178.)*
- **For EldenNet.** Nothing to change in your pages or your data, and nothing in game changes. The space check now also
  opens each page at 390 and 320 px and fails one that scrolls sideways; yours at 00236723 pass. Its dump, taken at
  1920 px, has the words your golden has on every page it spells out.

## 178. A freeze mended, a browser beside the open menu, the menu's key in a notice (2026-12-22, D391 to D395; 0.2.147)

- **Pin 0.2.147, not 0.2.146** (D395). In 0.2.146 a page with a table in the browser could freeze for good as its window
  was narrowed quickly: §177's rule for a wide table never ended for a card with no width, which it has for a frame.
  Only the browser view, and only 0.2.146.
- **A browser beside the open menu** (your K386, D392). A browser that begins to watch a topic the menu in the game has
  open is given what the menu holds, at your next poll: a state, or a stream's newest 200 rows. Before, it waited for
  the topic's next change, the settings topic included. You are told nothing new: one watched and one unwatched,
  whichever view comes first. Your case need not wait for the menu to close.
- **The menu's key in a notice** (your K386, D393; ABI 1.21, cap `notice-keys`). Write `{menu_key}` in a notice's text:
  "Press {menu_key} to begin." shows the key as the player set it, F5 by default, and a banner follows a change with
  nothing posted again. An older GraceUI shows the braces, so ask `has_cap("notice-keys")` first and write F5 where it
  answers 0. The header is the only file of yours that changes: ABI 1.21's `graceui.h`.
- **The menu's own room** (your K380, D391). `grace-dev --dump` holds a page to the menu's bound, now 32,768 vertices,
  not to a mod's 13,107. At the smallest Menu size your Docs page came to 18,250, so there the menu opened with no fade;
  it now fades. A mod's own lists keep their bound.
- **The browser's top bar on a phone** (D394) takes two rows, its icons alone by their names; nothing for you to change.
- **For EldenNet.** Protocol 1.32 is unchanged. No golden or key script of yours changes for this release.

## 179. Every page on a phone, and on a tablet (2026-12-22, D396 to D398; 0.2.148)

- **The browser view alone.** Your 32 pages were read at 390 px, a phone's width, and what read badly there is fixed.
- **First light.** Its steps are one row of marks with the current step's name under them, not a list as long as half
  the window.
- **Your tables.** Events, Requests, Traces and the rest showed their first column alone: "You", "You", "Ysolde". Each
  row now says the rest under it, in your columns' order: "Left a great fight · Play time 41:12 · Fights and deaths".
  A value with no letter in it stands after its column's label. On Providers the key's field, Save and Remove are under
  the name; "Refused" was cut there, and the field was off the side.
- **Documents at any width.** Lists had no dots or numbers in the browser. They have them now, as in game: your guides'
  steps are numbered.
- **On a tablet**, or in a window half a screen wide, the top bar is one row, a switch stands beside its label, and
  "0.12 ms" keeps to one line.
- **Titles.** "Conversations", "Playthrough" and "Performance" broke inside the word; they are whole.
- **A button's words are whole.** Since 0.2.146 a row of buttons there could break inside a word: your setup's foot read
  "Bac" over "k". They now break at a space or a hyphen alone.
- **For EldenNet.** Nothing to change. ABI 1.21 and protocol 1.32 are unchanged, and nothing in game changes. The space
  check also names a button that breaks a word at 390 or 320 px, a title that does at 390, and a table wider than its
  card; it looks at a flow's steps too, and runs its parts side by side, so it takes less time.

## 180. Payloads as a list across the page (2026-12-22, D399 to D401; 0.2.149, protocol 1.33, ABI 1.21 unchanged)

- **The owner's wish** (2026-12-22): "the payloads page could be improved, it needs to be more compact and not wasting
  its own space. Can you display payloads as list with speeds, times, etc?" GraceUI now has what that page needs; the
  page and its data are yours.
- **The page.** `ai.payloads` loses its `master` and has one section, "Calls", with one block: a `table` on the calls'
  list topic with `row_detail = { family = "payload", key = "id" }` and a `filter_bar` (job, how it ended; sorted by
  time, in all or first words). A row opens its call under it. The family and its members stay as they are.
- **The list's body.** Columns: call (`tag` the job, `tag_tone`, `dot` how it ended), speaker, model, first words and in
  all (`numeric`, each with a `tone`), tokens (`numeric`), ended (`tone`), time. The tone's words are the row's own
  members, one of `moss`, `ember`, `rot`, `glint`, `gold` and `kind1` to `kind6`; what counts as slow is yours to say.
- **The call's document.** Put `{"column": true}` before the first "Received", and what was sent and what came back
  stand side by side. An older GraceUI ignores it.
- **The floor.** `row_detail` is protocol 1.33's, so the page data builds with `--minor 33`, and an older GraceUI
  refuses it (D331).
- **AI › Requests** could take the same tones for its times and its ended words, with nothing else changed.
- **The menu's marks in game** are drawn: your 58 stored layouts change in the lines of a section's fold, a row's
  mark, a filter's arrows, the switcher's and a related page's arrow, in the time sliders' tracks, and where a column of
  words follows a numeric one. No words are cut short by it.
- **Anti-cheat with no answer** (your K427, D401). GraceUI follows your rule: a module list Windows refuses is asked
  for again for up to 200 ms, and with none still GraceUI shows notices only that session. `connect` answers inactive
  (anti-cheat), the reason you already know. The refused snapshot of the processes and the 60 s re-check follow it too.
- ABI 1.21 is unchanged.

## 181. A map's edge, a held port, a tab that comes back (2026-12-23, D402 to D404; 0.2.150, protocol 1.33, ABI 1.21)

- **The owner's ruling** (your O231, K429). Your tiles cut to the map are drawn as you hand them over: see-through past
  the map's edge, with one even ground behind it in the block's frame, in both views. Before this release the game's
  menu would have filled what lies outside with land styled from the heights, and the browser with black.
- **No fringe.** Colours are weighted by their alpha wherever a tile is resampled or scaled, so the edge stays the map's
  own colour whatever colour your see-through pixels hold.
- **The relief.** Land, shade and what stands behind it follow the image: your heights may go on past the edge.
- **The base "none"** (D95). With no image anywhere the land is styled from its heights alone, so there answer the
  heights outside the map as not shown (`GRACEUI_HEIGHT_NOT_SHOWN`), or that land shows.
- GraceUI's demo space has such an edge: its isle ends in a round one, its corner tiles answered none.
- **The scope's chooser** (your K432). It gives way where the top bar has no room for its longest choice, so a long label
  no longer makes a phone's page scroll sideways; the list it opens says each choice whole.
- **A held port** (your K432 (d), D403). GraceUI asks for the port again every 5 s while a space wants the browser view.
  Your closed-game program can end as the game starts with no agreement between the two: whichever way they meet, the
  game's dashboard is there within seconds. The player reads nothing of it unless the port stays held for 15 s.
- **A tab across the change** (your K432 (c), D404). The page waits for the address and loads itself again when another
  server answers, on the page and tab it was on, any number of times. With something typed and unsaved it asks first.
  The scope's choice and a list's chosen row are not kept.
- The rest of your point 4 (serve only, a stop, the number of tabs, the settings file) follows the owner's O232.

## 182. The open call's line, a Deck's rail, two reviews (2026-12-23, D405 to D407; 0.2.151, protocol 1.33, ABI 1.21)

- **Payloads.** While a call is read, its own line stays under the columns' labels in both views and closes it. A tag's
  word is never cut in two on a phone while there is room for it (your K453, point 4). Nothing to change on your side.
- **A row's document.** It is let go of when it is no longer shown and asked for again when it is: publish it when it is
  watched, as before. Closed and opened again between two of your looks at the events, it now comes as unwatched and
  then watched, where nothing came and the page waited; answer the second as any other.
- **A press in game** acts on the row the player saw, though newer rows came in the same moment.
- **Your 58 stored layouts** change where a pad's hints are shown, by the top bar's "F5  Close", which a pad no longer
  sees. With the menu's key as it comes, nothing else moves; a rail with a long category open takes lower rows on a
  small display.
- **A list of small records** (your K453, point 5). The editor's `list` has it, where the second field is a choice: an
  item is `{text, choice, key, locked}`, the choices given in `choices` or by `choices_from`, `max_items` the limit,
  add and remove its own. A third field, or a second that is typed, it has not: put that to GraceUI as a proposal.
- **The dashboard's program** (your K453 and K454, the owner's answer to O232). GraceUI's part is §183's.
- ABI 1.21 and protocol 1.33 are unchanged.

## 183. The dashboard with the game closed (2026-12-23, D408; 0.2.152, protocol 1.33, ABI 1.22)

What your proposal 0014 §9 asks, after the owner's answer to O232, in the shape of your K454.

- **The program** calls one export, `GraceUI_ServeOnly`, after it has loaded `graceui.dll` by its full path and before
  it loads `eldennet.dll`. `GRACEUI_OK`; `GRACEUI_TOO_LATE` if a table was asked for already; `GRACEUI_REFUSED` in
  `eldenring.exe` and `start_protected_game.exe`. Its type is `GraceUiServeOnlyFn`, a function of no arguments that
  answers a `uint32_t`, if you would rather not carry the header there.
- **`eldennet.dll`** then connects and registers as in the game. `has_cap` names `pages`, `tiles`, `world-state`,
  `wake`, `log` and `browser-view`; every other slot answers `GRACEUI_INACTIVE`. Pictures already taken are served, and
  `forget_pictures` works.
- **`browser_view`** (cap `browser-view`), in the game too: `port`, `tabs`, `idle_ms` and `serve_only`. Ask it as often
  as you like; its numbers are at most a second old. A tab is one of this PC's: a phone on the home network could not
  follow to the program, which serves on loopback alone.
- **`stop_serving`**, from `eldennet.dll`'s last step: the port is free as it returns, and GraceUI writes no file and
  calls nothing after it. Then end the process; there is nothing to unload.
- **GraceUI's pages there** are without Hotkeys and Other devices. "Browser view" switched off for the game does not
  stop the program.
- **The settings file** is the game's. A setting changed in the closed dashboard as the game starts is taken by the game
  once it has the address, unless the player changed the same one in the game meanwhile.
- **The log** is `graceui-dashboard.log` beside the game's.
- A held port is tried every 5 s from the start, so four times in the 20 s your program waits.
- Protocol 1.33 is unchanged. An older GraceUI has no such export: `GetProcAddress` answers null, and your program says
  that GraceUI is too old.

## 184. The Encyclopedia's page format (2026-12-23, D409; 0.2.153, protocol 1.34, ABI 1.22)

What your proposal 0011 §5 needs of GraceUI, after the owner's approval of it.

- **Its place.** A row of its own in the rail, "Encyclopedia", after History: a category with one page of its own name
  is one row (D387).
- **The list.** `master = { topic = ..., key = "id", detail = ..., label = "Encyclopedia", group = "kind", filter_bar =
  { filters = [{ column = "themes", label = "Theme" }, { column = "regions", label = "Region" }], search = { columns =
  ["title", "words"], label = "Find a subject" } } }`. The rows stand under their kind's words, in the order you send
  the kinds, and rows with no kind come first, under none; `themes` and `regions` are lists of strings, in the words the player reads; `words` holds the open lines for
  the search and is drawn nowhere. The body stays under 256 KiB.
- **The record** is a `document`: its open lines as paragraphs, "Later in the story" as a heading when the whole book is
  shown, its themes and regions as one line, and "See also" as a list of links, each `{text, doc}`.
- **A person under Characters**: `{text, doc, page}`, `doc` the key of that page's row. Send it only when the player has
  that row; GraceUI opens the page and chooses it, whatever its list was filtered by.
- **"Show the whole book"** is a header switch (D256), its state the field `whole` of your `encyclopedia.state`, with
  `confirm` its words: asked once before it is turned on, and never before it is turned off (1.34, D410). Your command
  gets `{"on": true}` only after the player's yes. A GraceUI before 0.2.153 refuses a switch with `confirm`.
- **What a confirmation asks is read in game too** (D410): the words of every `confirm` you have, under the header, the
  section's head or the row, until the second press or another key. Nothing to change on your side.
- **On a phone** the list comes first and the record under it, as Docs has it.
- The page data builds with `--minor 34`, and an older GraceUI refuses it (D331).
- ABI 1.22 is unchanged.

## 185. The game closed: the wrapper's poll and the shared settings file (2026-12-23, D411 to D413; 0.2.154, protocol 1.34, ABI 1.22)

- Your K471 (2): `graceui_sys.hpp`'s `Api::poll` asked for hotkeys alone, and with no game there are none. It asks for
  hotkeys or pages now. Your own way, asking the table, does the same; keep it or go back to the wrapper. It is the
  header alone: a GraceUI from 0.2.152 needs nothing new for it.
- **A question under its button** (D412). In game what a `confirm` asks stands on the button's side, and in a page's
  header on the description's line where both fit. Only a stored layout with a question open would show it.
- **The settings file of both programs** (D413), from an independent review. While your closed-game program ran, it could
  write back the hotkeys of its own start over a key the player had changed in game since. In 0.2.154 it leaves them as
  the game wrote them, the two processes take turns at the file, and a write that failed is tried again. Pin 0.2.154
  before that program reaches players.
- **`GraceUI_ServeOnly`** is refused in the game's process under a short name (`ELDENR~1.EXE`) too.
- **A list's `group`** that is its rows' key, or on a list read a page at a time, is refused at registration, as your page
  build refuses it already.

## 186. A long filter choice, and the top bar in one row (2026-12-23, D414; 0.2.155, protocol 1.34, ABI 1.22)

- Your K476 (3). **A filter** with a long choice, such as a region, no longer runs past its list in the browser. In game
  a chosen value too long for its line stands under its label, wrapped.
- **The top bar** stays in one row with a saved character's name in it: the search box and the journey's chooser share
  what room there is, and the controls show their icons alone once the bar itself is narrow, whether the rail is open
  beside it or not. In two rows, on a phone, it keeps its room above the search box.
- Nothing to change on your side. Of your stored layouts only one with a filter's long value chosen could differ.

## 187. Copy and Save in reach, and a filter's own room (2026-12-23, D416 to D418; 0.2.156, protocol 1.34, ABI 1.22)

- **Pin 0.2.156, not 0.2.155.** In 0.2.155's browser view a filter's list could lie over the next filter's label, by
  14 px on your Encyclopedia at 1440 px (D416).
- Your K488 (4): **a report's Copy and Save** stay at the page's foot while the report is in sight, in both views, and
  come to rest at its end (D417). Neither the top of the block nor both places: the player chooses the parts first, then
  shares. In game ↓ from the last switch comes to Copy at once, and ↓ from Save reads on with the focus on it. Your
  `share` block and `report.save` are as D263 has them; nothing to change on your side.
- **A prose field in a form**, your What happened, is as wide as the form in the browser too (D418).
- Of your stored layouts only one with a `share` block could differ: a rule above the two buttons, and their place.

## 188. Compact pages (2026-12-23, D419 to D424; 0.2.157, protocol 1.34, ABI 1.22)

GraceUI's half of the pages' review (my list by page went to the Engine session the same day). Nothing for EldenNet to
change; what follows is what its pages gain, and what its stored layouts will show.

- **All of EldenNet's stored layouts change**: the Related card, facts, checks, empty lines and table rows are lower,
  segments are as wide as their words, and the words "From the next moment" and "From the next request" are gone.
- **A section that is a lone sentence** (`computed_sentence` with no `empty` words) is not there while the sentence is
  empty, title and all (D419). Leave the sentence empty, or its topic without one, when there is nothing to say; give it
  `empty` words where the player should read that there is nothing.
- **A table's column that no row has a word in** is not drawn: a column may be offered always and filled when it applies.
- **Table rows** are compact by default. A player who had chosen either keeps it.
- **First light** (D422): no card folds, each step's Test stands after what it tests, no "Lives in", Related on the last
  step only, and no ring round the title when it opens by itself. Its structure dump loses its `section:` and `related:`
  stops but the last step's.
- **Your editors** (D424): a choice, a pick, a number or a switch on its field's own line; the reference is the words of
  a choice that is not set ("As shipped: On"), with your `reference_label`; the state, Save and Check stay at the top
  while the fields are read, in both views. In the structure dump the editor's stops are in the same order as before.
- **Two of your fake-game cases** press one ↓ too many now: `launcher-eldennet-graceui-editor` (nine to the notes' field
  are eight, for the lone Profile tab has no stop) and `launcher-eldennet-graceui-ai` (twenty to Memory's provider are
  nineteen). With that both pass on 0.2.157, at 2f650c6d's pages.
- **A page's lone tab** has no stop (D423). **A time** from two minutes up is shown in minutes and typed in seconds
  (D421): your settings in `s` need no change.

## 189. A number on its switch's row, sections side by side, a transcript (2026-12-23, D425 to D428; 0.2.158, protocol 1.35, ABI 1.22)

Three things EldenNet's pages may use. A space that uses one builds with `--minor 35`, and names GraceUI 0.2.158 as its
least; one that uses none has nothing to do.

- **Reactions** (D425): give each `reactions.<id>.cooldown_s` its `with = { key = "reactions.<id>.on", label = "Wait" }`.
  The keys stand in the order that asks for already. Eight rows for sixteen; the labels ("Wait: enters a fight") stay as
  they are, for search and a screen reader.
- **Home** (D426): `column = 1` on Nearby and Happening now, `column = 2` on Recent events, in that order.
- **Conversations** (D427): the `conversation` family's body becomes `{lines: [{who, to, text, when, own}]}`, and its
  block's component `transcript`. `own` on the player's lines; `to` where the listener is known; a line without `who` for
  what ended it, if you wish ("You travelled").
  A time in many words has at most a third of the line.
- **A `cooldown_s` that is more than live** or waiting on its own switch keeps a row of its own: GraceUI pairs the two only
  while there is nothing else to say of the number.
- **A press in the browser** on a choice or a switch below an open help line did nothing, for the help closed under it
  (D428). It lands now; nothing to change on your side. Your Home's Pause AI, dark on dark while it was on, is gold.
- **Your stored layouts** change only where you use one of the three, or where a fact's label or a check's detail had been
  cut: both wrap now.

## 190. A list page that also has a journey to choose (2026-12-23, D429 to D433; 0.2.159, protocol 1.36, ABI 1.22)

For Named NPCs with Playthrough in it (your ESG6, the owner's O239), under the names you proposed. A space that uses one
of them builds with `--minor 36` and names GraceUI 0.2.159 as its least.

- **What a family follows** (D429): `of = "both"` on `met`, whose members are `met/<journey>.<name>`; `of = "row"` on
  `named` and on `profiles`. A journey's id has no dot.
- **An earlier journey** (D430) greys the page but not a block of the row's own: the profile's editor stays open. That
  needs `of = "row"` written out, for a list's detail without it is greyed as before.
- **No journey yet** (D431): `master.unscoped`, a plain state topic with the same keys. Publish the journeys' topic with
  no choices when there are none, rather than nothing: the plain list is there at once then, and after a quarter of a
  second otherwise.
- **A tab with nothing in it** (D432): `shown_with = { topic, field }`. `{}` for a member takes its tab away. Publish a
  watched member even when there is nothing of it, as `{}`: the strip stays as it was for a quarter of a second while it
  waits for one that never comes.
- **A switch in a table** drawn from a family's member did nothing in game (D429). It turns now; nothing to change on
  your side.
- **Your stored layouts** change once more, by a few px, wherever a sentence, a statement or an empty block's words stand
  (D433).
- **Tiles below 236 px** in the browser: 0.2.160 has them in one column with a long unit under its figure (your ESG12).
- **The hint "Not available now"** no longer stands on a read-only page's list rows, filters and links, which act as ever.

## 191. A kept picture in your own panel, for the portrait (2026-12-23, D434, G48; 0.2.161, protocol 1.36, ABI 1.23)

For your K536 and K547, under your O243. The whole of it, with a drawing for your side, is
[proposal 0022](proposals/0022-panel-picture.md); the calls are in the guide's
[Pictures](modders/pictures.md#in-your-own-panels).

- **What changed.** `capture` takes `GRACEUI_CAPTURE_PANEL`, which also keeps the picture's pixels for your panels.
  `show_picture` puts one of them in a texture that is yours for the session. `GRACEUI_EVENT_PICTURE` tells how it went.
  Behind `has_cap("panel-picture")` and an event of ABI 1.23's size (232 bytes).
- **What to do.** Ask her portrait's capture with the flag, under your key. When a talk with her opens, call
  `show_picture` once, with the side you draw it at; submit your panel with the id it answers when the event says ready,
  and let it go with an empty key when the talk ends. On not there, off and gone, draw the box as today and say nothing.
- **Good to know.** The id never changes, so a list you submitted before draws the new picture once it is there. A
  picture captured again under the key is drawn from your next ask. Ask again when the box's size changes the
  portrait's; not while a corner is dragged.
- **The mock** answers at once: `graceui_mock_keep_picture` puts a picture of an earlier session in the store,
  `graceui_mock_set_pictures_off` is the player's switch, `graceui_mock_shown_picture` says what is drawn.
- **Also in 0.2.161** (D435): in the game's menu a list's row with nothing under its name is one line high, as in the
  browser. Named NPCs' stored layouts change where somebody has no second word.

## 192. Restore and Reset only where they do something, and no flicker at an opening (2026-12-24, D436, D437; 0.2.162)

Protocol 1.36 and ABI 1.23, unchanged. From my reading of Named NPCs (GS8) and your answer (ESG15).

- **`"saved": false`** on an editor's document (`profiles/<key>`, and any other), while there is no file of the player's:
  Restore is left out in both views, and Reset too until the player types something, which it then lets go of. Send
  nothing where there is a file. An older GraceUI passes over the member.
- **"Nothing to show."** no longer flickers at an opening, in either view: a block whose topic is on its way says
  nothing for a quarter of a second. Nothing to change on your side; your stored layouts stay as they are.

## 193. A form's words and a refusal stay with their own page (2026-12-24, D438; 0.2.162)

Protocol 1.36 and ABI 1.23, unchanged. Nothing to change on your side; it mends what a player could see.

- **First light and Providers** each have a form in a section called `own`. In game, a name or an address typed into one
  stood in the other, and a refusal's words were said on both. Each page has its own now.
- **In the browser**, what is typed into a form is kept while the player looks at another tab or page, as in game, until
  your answer takes it. It is kept in the page's memory only.
- A key's field says "Type a new one", which fits it at every width.
- A switch turned in the browser just after a slider moved no longer jumps back for a moment before it stays (D439). A
  press in that moment turned it the wrong way.

## 194. A slider in game no longer slips back (2026-12-24, D440; 0.2.163)

Protocol 1.36 and ABI 1.23, unchanged. Nothing to change on your side.

- **A slider held or dragged in the menu** kept taking your settings state for an earlier step, and went on from there,
  wherever your answer took longer than its next step (40 ms at the fastest). It shows the player's choice now until the
  last change has its answer, then your value.
- **Where you make something else of a value** than was sent, publish the settings state after your answer, or with it,
  and it is shown at once; published before the answer, it is shown within a second.

## 195. The menu stays on the screen while the game is behind another window (2026-12-24, G49, D441; 0.2.164)

Protocol 1.36 and ABI 1.23, unchanged. The owner's word after their first play (your K659, point 2).

- **The menu and the desktop's windows stay drawn** at an Alt+Tab, live, with no pointer; the mouse and the keys are let go
  and taken again on the return. Your topics it shows stay watched meanwhile.
- **Your chat box is your own holder's**: it is told `GRACEUI_CLOSED_FOCUS_LOST` as before, and what it does then is
  yours to choose. To be in a picture of the screen it has to keep its panel shown, and ask for input again on the
  return (`request_input` answers `not_now`, not ready, until the game is in front).

## 196. The game's own cursor goes while GraceUI has the mouse (2026-12-24, D442; 0.2.164)

Your K659, point 1. Nothing to change on your side; it holds for the menu, its windows and every holder that takes the
mouse, your chat box and its sheet among them.

- **Windows' cursor** is off the game's window while a holder has the mouse, and back as it was at its end.
- **A cursor the game draws itself** at the cursor's position leaves the screen too, where the game lets its cursor go
  free, as on the title screen: the cursor waits in a corner and is back where the pointer stood at the end.
- **In play**, where the game keeps its cursor at its centre for the camera, nothing changes.
- The log says once a session which of the two it met. The first run in the real game is worth reading for it.

## 197. The provider pages: a section that comes and goes, a model beside its server (2026-12-24, D443 to D445; 0.2.165)

Protocol 1.37, ABI 1.23 unchanged. Engine Support's ESG19 and ESG20, for the owner's new provider pages. Every space may
use them; the page data's `minor` is 37 with `shown_with` on a section, `with` on a picker or an `example`.

- **A section `shown_with` a topic**, as a tab's (§190), in a flow's step too. It holds no `settings` block. Publish the
  topic with an empty body where there is nothing, for until it is known the page ends above that section, a quarter
  of a second at most.
- **A picker on another's row**: `with = { key = "slots.<job>.provider", label = "Model" }` on `slots.<job>.model`, right
  after it in a `settings` block, plain or `advanced`, and in a `shortcuts` block, First light's included.
- **`empty`** beside `choices` in a choices topic: 1 to 120 characters on what to do, such as "Connect the server to list
  its models.", in place of "Nothing to choose from yet". An older GraceUI passes over it.
- **A form field's `example`**: 1 to 60 characters, faint while the field is empty, never sent.
- **A field of more than 32 characters** in the browser is as wide as in game, up to 560 px on its label's line, so that an
  address is read whole.
- **A picker's help** no longer ends "Default: Default." where its default is empty (ESG21): your help says it, or nothing
  does (D198). Alike in both views.

## 198. Your new Models and servers, read in both views, and a setting's example (2026-12-24, D446 to D449; 0.2.166)

Protocol 1.38, ABI 1.23 unchanged. Read from `feat/support` at 6545a4c8 and `wip/title` at 51028377, over the title, world
and starting states: in game at 1920 × 1080 and 1280 × 800, in the browser from 390 to 1920 px.

- **`example` on a text setting** (your ESG22; page data's `minor` 38): one line of 1 to 60 characters, faint while the
  field is empty, never sent; for `slots.<job>.model`, the title the job has while its field is empty. Not on a picker.

The rest asks nothing of a page:

- **"How it stands" stays on a Steam Deck.** The table of services lost it and "Models" to the drawer there, though its
  first column stood mostly empty. A first column now gives way to the others before one of them goes (D446).
- **Before a key is set** each job showed "Default" and your sentence under it. The sentence now stands in the box, in
  place of "Default" (D447), up to about 30 characters; a longer one stands under its row as before. Yours fits.
- **A key that is set or refused has a Change button in the browser**, as in game, and its field opens on a line under
  the row (D449): at 1280 px each service has its state and its models in one line.
- **In the browser** paired lists are as wide as the row allows, and a long name ends in an ellipsis with the whole in its
  title; a table whose buttons squeeze a cell over two lines moves its last column into the drawer.
- **NPC types before any content is loaded**: the page's body named a tab that was not drawn, for a screen reader.

## 199. Your pages in narrow windows (2026-12-24, D450 to D456; 0.2.167)

Protocol 1.38 and ABI 1.23 unchanged; nothing asked of a page. Read from `feat/support` at 59b1c438 on 0.2.166.

- **At 1280 px in the browser** OpenRouter's row is one line: the key's column is as wide as its words and its button
  (D450). In a narrow window a server's address, state and models have the row to themselves, its buttons under them
  (D453), and on a phone Change stands beside the key's state.
- **A figure and its unit stay together**: Payloads' cost, Traces' times on a phone, Memories' "41 min" (D454, D455).
- **No line ends in a lone short word** in either view (D451): "Answers in" and "0.6 s", not "Answers in 0.6" and "s".
- **NPC types' locked rows** (Spoken voice, Acts, Gestures) say why under their names, beside the choice (D452). In the
  browser's structure dump the reason comes before the choice, so a reference that holds such a row changes there.
- **Your two `providers.add` forms** each have their own field ids (D456, your ESG25): a press on "Address" under Your
  own servers puts the cursor there.

## 200. GraceUI beside ERSS and mods like it (2026-12-24, G50, D457, D458; 0.2.168)

Protocol 1.38 and ABI 1.23 unchanged; nothing asked of EldenNet's code.

- **What it mends.** Up to 0.2.167 GraceUI made a Direct3D 12 device of its own at the game's window. Beside ERSS (6.3.0,
  frame generation), which stands in `D3D12CreateDevice`, that took the game down at its start (the owner's report).
  GraceUI now makes none beside such a mod and takes its hooks from the swap chain the game makes.
- **D102's list has two more names**, used there alone: the DXGI factory's `CreateSwapChain` and
  `CreateSwapChainForHwnd`. EldenNet's check of its own hook targets against the list gains them.
- **Start GraceUI early.** Beside such a mod GraceUI must be there before the game makes its swap chain, about 3.5 s
  after its window in the owner's logs. EldenNet's launcher starts it well before.
- **`graceui.log`** now says each step of the start before it is taken, which graphics and input DLLs are loaded, and
  who else has hooked what GraceUI hooks, each line with its time. For a crash at the start, ask for it first.
- **For the compatibility matrix**: ERSS with DLSS frame generation (to be tried), Streamline, ReShade loaded by another
  mod, RivaTuner's overlay.

## 201. The menu shown beside ERSS (2026-12-25, D459, D460; 0.2.169)

Protocol 1.38 and ABI 1.23 unchanged; nothing asked of EldenNet's code.

- **The owner's try with 0.2.168**: no crash at the start, and no menu. With frame generation the picture goes through a
  swap chain under the one the game has, and GraceUI drew for the other. It now hooks DXGI's own functions under the
  mod's and draws on the one shown, on every generated frame.
- **Where a mod hides DXGI's own swap chain**, GraceUI shows nothing in game and takes no input, and `graceui.log` says so:
  a menu opened on a stand-in would hold the player's keys unseen. The pages still open in the browser.
- **D102's list is the same.** The factory's two functions are DXGI's own now, and the mod's where they stand before them.
- **`on_present` and panels beside a frame generator**: a frame is each one shown, generated ones too, from two threads
  in turn, never at once. A count of frames is no measure of the game's; `time_us` and the frame's delta are the clock.
- **`graceui.log`** names each swap chain made at the start, with who asked and whether it is DXGI's own, and says once
  if no present queue is found.
- **For the compatibility matrix**: ERSS 6.3.0 with DLSS frame generation (Streamline 2.14.16), ReShade 6.8.0 loaded by
  it, Steam's overlay and RivaTuner, in HDR10. The owner's test build on the same swap chain works there; 0.2.169 is to
  be tried. FSR's and XeSS's frame generation are untried. *(2026-12-26: GraceUI 0.2.176 works there, the F5 menu too,
  D485; §213.)*

## 202. Every stop without a mouse (2026-12-25, D461, D462; 0.2.170)

Protocol 1.38 and ABI 1.23 unchanged; nothing asked of a page. From your ESG26 and ESG27.

- **A page's action above a master list** (your Memories' "Forget this journey") is reached in game: ↑ from the list's
  first row goes to what stands above it, ↓ comes back.
- **`grace-dev --reach SPACE --fonts DIR`**, with `--cut-words`' options and exit codes, lists the stops that the
  directions and Enter alone cannot come to. Your walk, written into the tool: run it beside `--cut-words`.

## 203. The right colours whether the game is in HDR or not (2026-12-25, G51, D463; 0.2.170)

Protocol 1.38 and ABI 1.23 unchanged; nothing asked of your colours: every panel stays in sRGB.

- **What the owner saw**: your chat box and subtitles faded, grey words on a milky ground. Windows' display was in HDR,
  the game was not, and on Automatic GraceUI drew for HDR. It now goes by the game's own word, so the setting
  (GraceUI's Menu page, Screen, HDR) can stay on Automatic in both.
- **D102's list has one more name**: `IDXGISwapChain3::SetColorSpace1`, which GraceUI only listens to. EldenNet's check
  of its own hook targets against the list gains it.
- **`graceui.log`** says "the game's picture: SDR", "HDR10" or "not known" where it says the display's.

## 204. A file for the browser: all the logs by a click (2026-12-25, D464, D466; 0.2.171)

ABI 1.24, protocol 1.39. For O258; from K808, K812 and ESG28.

- **`answer_file(consumer, reply, frame, frame_length, &file)`** (cap `files`, with no game too): your ordinary `ok`
  result, and `GraceUiFile` with a name and bytes. The page that asked saves it under that name as its answer comes.
- **Bytes, not a path**: they are copied before the call returns, so delete the archive then, or never write it. That
  takes the place of the event you asked for (gone, or never fetched). At most 64 MiB; held 60 s at the most.
- **The name**: 1 to 80 letters, digits, spaces, `.`, `_` and `-`, the first a letter or a digit, ending in .7z, .zip,
  .txt, .json or .toml: `EldenNet-logs-2026-12-25-0130.7z`.
- **In your page data**, name the command in `download_commands` and `sensitive_commands`, and in `slow_commands` for
  90 s. It goes on a page's, a section's or a row's action, and nowhere else (the lint says so).
- **In game** the menu sends the command as any other, its frame's `view` being `game`: open the folder, and answer with
  `answer`. `answer_file` is refused for it.
- **A slow action reads "Working…" in the browser** while your answer is on its way, as in game, and takes no second
  press: the packing needs no sign of its own.
- **The mock**: `GRACEUI_MOCK_ANSWER_FILE`, `graceui_mock_file_answer`.

## 205. The date in GraceUI's log, and more sensitive commands (2026-12-25, D465, D467; 0.2.171)

- **`sensitive_commands`**: 24 at the most, 16 before (your ESG29), from protocol 1.39.
- **`graceui.log`**: each line begins "[2026-12-25 01:29:10.685] ", your own form (K812). A tool that reads the old
  "19:46:37.174  " changes with it.
- **A feed's or a log's `time`** may hold a date in both views: in game its column is as wide as its widest time needs.

## 206. The colours again: the swap chain seen as it is made (2026-12-25, G52, D468; 0.2.171)

ABI and protocol as in §204; nothing asked of your colours.

- **0.2.170 would not have mended the owner's colours.** Their log of a start by your launcher shows the game's first
  frame 2.2 s after GraceUI's hooks, where §203's rule needed 3. 0.2.171 sees the swap chain being made and does not go
  by time.
- **D102's list is the same**, but the factory's `CreateSwapChain` and `CreateSwapChainForHwnd` are hooked in every start
  now, not only beside an upscaler. EldenNet hooks neither.
- **At a start, once**, the game's call that makes its swap chain may return some 0.1 to 0.3 s later than before, a second
  at the very most.
- **`graceui.log`** says "the game's swap chain was seen as it was made: … its colour space is followed from there", and
  "bound a Direct3D 12 swap chain: … the game's picture: SDR" or "HDR10".

## 207. The game's end, and grace-dev --reach (2026-12-25, D469, D470; 0.2.172)

ABI and protocol as in §204; nothing to change in your code.

- **`graceui.dll` leaves the C++ runtime out as the process ends** (your ESG33): with a thread opening files, 35 of 40
  processes in our harness ended with 0xC0000409 before, none after. An unload of the DLL alone goes through the runtime
  as before.
- **`grace-dev --reach`** no longer reads freed memory (your ESG32): a copied `PageView` shares the pages of the view it
  was made from. It can go back into your page tests.

## 208. The colours beside ERSS (2026-12-25, D471; 0.2.173)

ABI and protocol as in §204; nothing to change in your code.

- **Beside a mod in `D3D12CreateDevice`** the first swap chain made, and any made before GraceUI's `SetColorSpace1` hook
  was in, counted as "not known", and Automatic went by the display: with the game in SDR on a display in HDR, faded
  colours again. 0.2.171 and 0.2.172 have this fault beside ERSS, and are right without it.
- **0.2.173 holds the call that makes the first swap chain** until the hook is in: some milliseconds, a second at the
  very most, once in a start.
- **`graceui.log`** then says "the game's picture: SDR" or "HDR10" beside such a mod too, in the line "bound a Direct3D
  12 swap chain". "not known" remains for a swap chain older than GraceUI.

## 209. GraceUI › Compatibility (2026-12-25, D472; 0.2.174)

ABI and protocol as in §204; nothing to change in your code.

- **The page is open now** in both views, between Installed mods and Log; it was held back for GraceUI 0.6. A list of
  GraceUI's own pages in your docs or tests has one more.
- **It says whether the menu shows in the game**, and why not where it does not, and **how the menu's colours are
  taken**. Your guides can send a player there before asking for a log: "Open GraceUI › Compatibility in your browser".
- **GraceUI's part of your soak's growth** (your ESG35) is none that goes on: the harness plays a minute of the same
  rounds and holds GraceUI's blocks to the same number after each (D473). Its Log page fills up to 500 lines at first.

## 210. A page turned to in a hurry (2026-12-25, D474; 0.2.175)

ABI and protocol as in §204; nothing to change in your code.

- **In the browser, the page just opened is asked for first.** The view sends 16 frames a second at most, and a player
  going quickly from page to page spent them on letting go of the pages left. Your fuller pages (Voice, Logs,
  Connection) showed it most: up to a second or two empty, with "Nothing to show." meanwhile.
- **Your space sees a page's topics opened before the last page's are closed**, when that happens. A topic both pages
  show is not closed and opened again in between.
- **A picture of a page in your tests** taken right after its opening no longer says "Nothing to show." for data that
  has not been asked for yet. It still does, after a quarter of a second, for a topic your space never publishes.
- **From a review of everything since 0.2.150 (D475)**: `answer` and `answer_file` now answer "refused" where the
  browser view could not take the words or the file (past a frame's size, or too much waiting there), and the command
  still waits for your next answer; until now they said "ok" and the page waited in vain. Nothing typed into a form or
  an editor of yours is lost to an answer that comes late, or to the page loading itself anew after a restart.
- **A stress test for your pages** (D476): `GRACE_FUZZ_SPACE=<your space's folder> grace_pages_fuzz` plays random
  sessions over them, as BUILD.md says. 5,007 sessions over your pages at wip/b28 found nothing wrong.

## 211. The narrow rail, long words, and switches that say On or Off (2026-12-25, D477 to D481; 0.2.176)

ABI and protocol as in §204; nothing to change in your code.

- **Voice is your twelfth category**, and with it the last icons of the browser view's narrow rail (Content packs and
  GraceUI) were past the foot of a window 1280 by 800. They all show now, and in a shorter window yet they come with the
  page as it is scrolled.
- **A long path in a section's words** (`%APPDATA%\EldenNet\voices`, on Text-to-speech) no longer makes the page scroll
  sideways on a narrow phone: it breaks where the line ends.
- **Table rows of two lines have room** over and under their words in the browser, and a time such as "41 h 12 min"
  stays on one line (D478). Your Events in half a screen, beside the game, showed both.
- **Long words take the room there is** (D479): in a table of one long column and short ones beside it, such as Voice
  samples, the long one is no longer held to a third in game, and the short last one stays in sight in the browser.
- **Every switch says On or Off before it, and its knob is grey while it is off** (D480), at the owner's wish, in both
  views. Your pages need nothing for it. A help line that only says whether a switch is on can go.
- **A click made while typing is not lost** (D481): the words are sent, as before, and the switch or button clicked on
  does its work with the same click. You may therefore get two commands in one frame, `settings.set` first.

## 212. One look, the in-game menu's (2026-12-26, G53, D482, D483; 0.2.177)

ABI and protocol as in §204; nothing to change in your code or your pages.

- **The owner's decision G53**: the menu in game and the browser view both stay, and look alike, as the menu in game does.
  The browser's text is as large as the game's (it was a third larger), and its buttons, tables, lists, rail and top bar
  are drawn as there. A phone keeps its larger text.
- **The browser view grows with a large window** (D483), as the menu grows with the display: over a whole 1440-line
  display it is a third larger than over a full-HD one.
- **Your pictures of the browser view** are all out of date with this version, and those of the menu in game wherever a
  page has the WIP tag: it stands on the rail in game too now, and beside the page's name.
- **A page's words** (a statement, a computed sentence, a document) are in Noto Sans in the browser too, across their
  card. EB Garamond stays on the rail and in quotations.

## 213. A folder without its fonts, and ERSS confirmed (2026-12-26, D484, D485; 0.2.178)

ABI and protocol as in §204; nothing to change in your code.

- **The compatibility matrix has its row on ERSS**: ERSS 6.3.0 with DLSS frame generation, ReShade 6.8.0 loaded by it,
  Steam's overlay and RivaTuner, in HDR10. In the owner's game on 2026-12-26 GraceUI 0.2.176 drew on every
  frame but the first few, and F5 opened the menu. EldenNet was not loaded in those runs: its chat box and subtitles are
  still to be seen there, and so is EldenNet started by ModEngine2.
  *Later the same day:* your run of 0.1.0-prealpha.12 there, by your launcher, is in D485 too.
- **A package without `fonts/` has no menu.** Yours carries the whole folder and your launcher checks it, so your players
  do not meet this. When GraceUI is sent alone, make the package with `tools/release/manifest.py zip`, which refuses a
  folder that is not whole.
- **What a player sees with a broken folder**: the notice on it stays for a minute from the first frame, F5 says that the
  fonts are missing, Compatibility's line on the menu fails, and `graceui.log` tells of the press.
- **HDR's advice**: Off if the menu looks faded or washed out, On if it glares. If your guides or your test sheet name only
  one of the two, take both.
- **Before GraceUI 1.1, the launcher remembers the newest GraceUI it has seen** (D486, your question on the game's own
  folder). A zip unpacked by hand over a newer GraceUI puts an older one there before your launcher runs. Nothing is
  lost by that while EldenNet is GraceUI's only user; once other mods use it, the launcher is to say so, with both
  versions, and change nothing without the player's word. Nothing to do for v1.0.

## 214. What GraceUI costs a frame, in the player's log; how near the release is (2026-12-26, D487 to D489; 0.2.179)

ABI 1.24 and protocol 1.39 as before. The vendored headers are the same; nothing to change in your code.

- **`graceui.log` holds frame times in every build**, after 1, 3, 5 and 10 minutes, then every 10, and once more as the
  game's window closes. Your System › Logs packs that file already. Each line begins `frame times in N s: ` and counts from
  the first frame, so the last ones hold for the whole session; the forms are in `docs/release.md`, and they stay. If
  `tools/calls/play.py` is to read them: `the menu open` and `panels alone` are U4's halves, each with its frames, median,
  `p99`, worst, the count over the budget and the budget; `the mods' own drawing` is your `on_present` callbacks (F11, the
  chat box, subtitles, floating words) as GraceUI times them, for your C3.
- **`docs/release.md`** says of U1 to U9 what has been shown, where, and what is missing, as your `docs/ops/release.md`
  does of C1 to C14. Yours may point to it.
- **`tools/release/reproduce.py`** builds a commit's `GraceUI` folder at one place, /tmp/graceui-release, so that its
  bytes are the same on every PC (your WHY 1916). A package of yours that takes the folder it prints
  (`src/build-release/GraceUI` there) can be checked whole by anybody.
- **For the launcher's window** (your proposal 0020): `src/grace-tokens/include/grace/tokens.h` is the theme in one
  generated header without a dependency. Its text sizes are Dear ImGui's, a face's ascent and descent together; DirectWrite
  counts the em, as CSS does, so multiply by the face's `font_em` of `tokens/grace.toml` (D482).

## 215. An independent review's seven points (2026-12-26, D490; 0.2.180)

ABI 1.24 and protocol 1.39 as before. The vendored headers are the same; nothing to change in your code.

- **For the player**: the browser's own zoom (Ctrl + and −) works in a large window; a click made while a number or a text
  is being typed reaches what was clicked, also where a refusal moves the page; F5's "Not now" goes once the menu opens.
- **For your log reader**: the frame times' forms are as in §214. Where two swap chains are presented at once, the driver's
  part no longer slips into GraceUI's.
- **For the test steps in the game's picture** (your K985.3): a panel on the modal layer with flags 0 is drawn over the open
  menu; hotkeys of `register_hotkey` rest while the menu is open. Nothing new is needed for it.

## 216. A soft edge for words over the game (2026-12-26, D491; 0.2.181, ABI 1.25)

The owner, on the words over people's heads: "can you make the dark edge smoother and less pixelated?" GraceUI bakes the
edge; you draw it. Vendor `graceui.h`, `graceui_sys.hpp` and the mock again; protocol 1.39 as before. Nothing breaks
without it.

- **Register** the faces Floating Text draws from (the bold serif at 52 px, the smaller one of the same file, and Plain
  text's) with `GRACEUI_FACE_SCALED | GRACEUI_FACE_EDGE` where `has_cap(GRACEUI_CAP_FACE_EDGES)` answers 1. An older
  GraceUI refuses the flag, and the face with it. The edges count as none of your eight faces.
- **Read** a second glyph table after warm-up: `glyph_table` for `GRACEUI_FACE_EDGES_OF(face_id)`. The same code points,
  advances, `pixel_height` and `ascent`, in the same atlas and generation; each quad reaches 0.16 of the height further
  out, and an eighth more at the most. `GRACEUI_REFUSED` if the atlas had no room: paint today's shadows then.
- **Draw** a block's lines with the edges' table in black at an alpha of 0.8, all of them, then all of them again with
  the face in its ink, from the same pens. Two quads a glyph in place of three, so your vertex and index bounds stay. No
  rounding of either: they move together. `room` round the block has to be 0.29 of the text's size (0.16 and the
  eighth).
- **The edge fades with the words**: multiply its 0.8 by the block's alpha, as you do the shadow's.
- The words at the foot of the screen may use the same tables; the owner has asked for the words over heads alone.

## 217. Open in browser at the top of the menu (2026-12-26, D492; 0.2.181)

The owner's wish. GraceUI's alone: nothing to change in your code.

- **For the player**: while the browser view is served, the top bar in game has Open in browser after the search, and
  the address beside it, blurred. A press on the address shows it for a minute; another press, or the menu closing,
  blurs it.
- **For your guides**: where they tell how to reach the pages in a browser, name the button first: "press F5, then Open
  in browser at the top". The address and `eldennet-dashboard.exe` stay as they are.
- **For your picture tests**: pages drawn by `grace-dev` have no address, so they look as before. In the stand-in game
  the bar has two pills more on a page 1920 wide.

## 218. Letters that run into each other (2026-12-26, D493; 0.2.182, ABI 1.26)

The owner, on the words over people's heads: "I noticed that the exclamation mark overlaps into letters, can you take a
look at that? ensure that letters and symbols don't overlap into each other." Vendor `graceui.h`, `graceui_sys.hpp` and
the mock again; protocol 1.39 as before. Without it your words run together as they do today, wherever they are set by
advances alone: Floating Text, the chat box and the words at the foot of the screen.

- **Read** `pairs` and `pair_count` with each glyph table, behind `has_cap(GRACEUI_CAP_GLYPH_PAIRS)`; an older GraceUI
  leaves them null and 0. Your `Face` keeps the span beside its glyphs.
- **In `measure()` and in the painter's loop alike**, between a character and the next: `graceui::glyph_pair` finds the
  two, for most nothing. A pair with `joined` (fi, fl), in text without tracking, is drawn as that one character, which
  may have a pair with what follows. Any other adds `max(0, room * scale - tracking)` to the pen. The caret, the wrap and
  the chips' widths come from `measure()`, so they stay right.
- **Ranges**: a face registered with ranges of its own needs U+FB01 to U+FB02 for the joined letters. Without them the
  two stand apart by their room.
- **The soft edges' table** (§216) has the same pairs: the same pens for both, as before.
- **The menu, notices and the browser view** have it without you.
- **Your picture tests**: words in the serif move by a pixel or two after an f; a line may wrap one word sooner.
- **`tools/release/reproduce.py`** writes the commit it builds into /tmp/graceui-release/COMMIT, one line (your K1039).

## 219. The mouse where a window lies over the game, scroll bars, and Related (2026-12-26, D495 to D497; 0.2.183)

The owner on 0.1.0-prealpha.14: "scrolling stopped working properly in the UI", "I can't even click and drag the scroll
bar", "I can't click on the toggle switch for bold text". GraceUI's alone: ABI 1.26 and protocol 1.39 as in §218, and
nothing to change in your code.

- **The mouse** (D496): a window kept on top of the game's, as your launcher's steps, took the wheel and every press while
  the menu was open, wherever it lay over the hidden cursor. GraceUI now takes them from the mouse itself when the
  window's messages do not come. Your chat box, as any holder that takes the mouse, has the same.
- **Your launcher's window** may still stand aside while the menu is open, or let the mouse through (`WS_EX_TRANSPARENT`
  with `WS_EX_LAYERED`): a press meant for the menu is still heard by the window under the cursor, which may act on it.
- **In a player's log**, once a run: "the game's mouse goes to another program's window, …" with that window's size and
  place, or "… did not reach the game's window under the cursor". Neither is a fault; the second would say that the cause
  is not a window over the game's.
- **Scroll bars** (D495): a long page has one, and a long list's can be dragged. Your picture tests of a page longer than
  the display have a thumb at its right edge.
- **Related** (D497): your Interface page's link to GraceUI's own page has its name, and a press on it goes there.
- **What the file says of itself** (D498, your K1069): a version resource and the header's checksum. No import went:
  each has its use, the list of processes the anti-cheat check's. The sections `memcpy_` and `_RDATA` are the C++
  runtime's own, as in every program linked with it statically.

## 220. Voice files for the chosen character (2026-12-26, D499, D500; 0.2.184, protocol 1.40)

For the owner's O277, your K1079 and K1082. Vendor GraceUI, then build your pages with `--minor 40`; no change of the ABI.

- **`key = "id"`** on the upload block and on the form in the person's detail: the command comes with `{"id": "<row>"}`,
  the row the player had chosen as they dropped the files or pressed the button, with the form's fields beside it.
  Check it as any argument: a view is untrusted, and the person may have gone meanwhile.
- **`several = true`** on the upload block: up to 50 files at once, one command and one answer each, the next sent once the
  last is answered. Answer a refusal in words that stand after the file's name and a colon: "nobody's voice in it."
- **`accept`** is a hint: judge each file by its bytes. No name comes with it, so number the files yourself.
- **`slow_commands`** may name a file command. The 90 s begin when your poll has the bytes; until then GraceUI holds them
  10 s at the most, so poll as you do now.
- **What it says**: a prose field, `max = 600`; join its lines as you like.
- **`voice.remove`**, sensitive, a row action or a section's: a space has room for 32 such commands now.
- **In game** the upload block says that files are added in the browser view on this PC, as before.

## 221. Buttons that answer, a window to choose from, a file's name (2026-12-26, D501 to D504; 0.2.185, protocol 1.41)

For the owner's words in your K1125 and K1127. Vendor GraceUI, then build your pages with `--minor 41`; no change of the ABI.

- **Every button answers** (D501), in both views, with nothing to do in your code: lit under the mouse, changed as it is
  pressed, three dots while its command is under way, then a check mark for a second or a red edge. **Answer every command**,
  also one that changed nothing: the check mark is your `ok`, and a command never answered keeps its button at work for
  100 s. A button that takes no press says why with your greyed words: write them for a player.
- **A window to choose from** (D502): `choices_from = "voice.files"` on a row action or a section's action, a state topic
  `{"choices": [{"value", "label", "note"}], "empty": "…"}`; at most 256, a `note` of 1 to 120 characters ("12 s · 440 KB").
  The command comes with `value` beside the key. `chosen = { topic = "voice.sample", member = "file" }` says which is in use
  (on a row action `chosen` is a column's id): OK on that one sends nothing. Not destructive, and with no `confirm`,
  `capture`, `state` or `opens`: its OK is the second press. Refuse in words: they stand in the window in game.
- **`key = "id"`** on a section's or a header's action of a page with a master list (D503): the chosen row's id with the
  command, with or without a window. Remove under a chosen character is such an action.
- **`file_name = "name"`** on the upload block (D504): the file's own name, no folder, at most 120 bytes. Judge it as any
  argument: it may be empty, a name Windows keeps for a device, or one you have already. Never make a path of it: number
  the files yourself and keep the name as words. Your page should say that the name is kept.
- **The drop zone** stands out while a file is held over the page and glows under it; nothing to do.
- **Your picture tests**: a button under the pointer or focused on a greyed page is drawn otherwise; at rest nothing moved.

## 222. A name is found without its accents (2026-12-27, D505; 0.2.186)

For your K1176. Protocol and ABI stay as they are; vendoring GraceUI 0.2.186 is all it needs.

- **In both views** the search of a list, of pages and settings, and of the window to choose from finds a name typed
  without its accent, with it, or with a wrong one; a curled apostrophe is found by a straight one, and a long dash by a
  hyphen. Your published names stay as they are written.
- **A sort by words** follows the same rule, so a name that begins with É stands among the E's. A golden of yours that
  sorts such names changes.
- **Yours:** a list read a page at a time (Events, and any other with `page`) sends its search to you. Compare both sides
  by the same rule: `src/grace-view/fold.cpp` is short and MIT, and `fixtures/fold-cases.json` has every letter's plain
  form and whole words to test it with.

## 223. Two numbers moved on the screen, for the compass (2026-12-27, D506; 0.2.187, protocol 1.42)

For the owner's wish of 2026-12-27 and your K1211 (your O280). The ABI stays as it is.

- **The action**, on the section with the compass's settings:
  `{ id = "move_compass", label = "Move the compass", command = "settings.set", tone = "secondary", place = { x = "compass.x", y = "compass.y", shown_with = "compass.shown" } }`.
  Its two numbers are integer or number settings with a min and a max, homed on that page, with effect `now`; your page
  data is built with `--minor 42` or without it.
- **What comes**: `settings.set`, as from any row, for one of the two keys, the newest value alone and at most one of each
  unanswered. While the player moves it, it carries `"moving": true`: show it, and write no file. The last of each number
  they moved comes without it, whether they kept the place, put it back or closed the menu: write that one.
- **A refusal** gives back the last value you have, and your words stand on the card.
- **What GraceUI does not do**: it moves nothing of the game's, and knows nothing of the compass. Writing to the game, and
  what 0 and 0 mean, are yours and Lodestar's.

## 224. The search at the top finds people (2026-12-27, D508; 0.2.188, protocol 1.43)

For your K1222 and K1224. The ABI stays as it is.

- **In your page data**: `finds = { topic = "names", hint = "Search pages, settings and people" }`, the hint of at most 48
  characters; built with `--minor 43` or without it. The topic is a state topic of your own that no page draws, neither
  private nor `pc_only`.
- **Its body**: `{"rows": [{"id", "label", "note", "also", "page", "row"}]}`, at most 1000. A row for each page a person is
  on, each with its own id, the page's name as its `note`; two of one label stand together, in your order. `also` holds
  what is searched and never drawn, and reaches the browser: only what your lists give it already.
- **When**: it is watched while the player has the search open, and unwatched as it closes. Publish it once it is watched,
  and again when it changes meanwhile.
- **What opens** is your page with the row chosen; a row whose page is not shown is not found.

## 225. Journey moved with the mouse wheel held, and its first view (2026-12-27, D509, D510; 0.2.189)

For the owner's wish of 2026-12-27 on Journey. Protocol and ABI stay as 0.2.188 has them; vendoring is all it needs.

- **In both views** a drag with the wheel held moves a graph any way, and a map's land; the hint line in game says so.
- **A graph opens** on the nearest view that holds what it shows, so a journey of three steps stands in the middle. A
  golden of yours that holds a graph's drawn places changes.
- **Mended:** in game, once a graph had been opened, the pages after it took no press and no wheel where it had been; and in
  the browser a graph's and a map's things were lit and opened some way from the pointer.
- **Yours, if you wish:** a page's help that says how a graph is moved may name the wheel: "Drag the graph to turn it, with
  the mouse wheel held to move it any way, and roll the wheel to zoom."

## 226. A character's memories one by one: read, changed, deleted (2026-12-27, D511; 0.2.190, protocol 1.44)

For the owner's wish of 2026-12-27 and your K1242. The ABI stays as it is.

- **The page** keeps its characters as the master list. The detail has one table on a family `of = "row"`, a row for each
  memory: `props = { empty = "..." }`, short columns (what it says, its kind, when, how long it stays), and the whole text
  in a member of the row that no column needs to draw.
- **View** is the row itself: `row_detail = { family = "memory", key = "id" }`. A press anywhere on its line opens the
  member `memory/<id>`, `{title, blocks}`, under it, watched only while it is open. Nothing refused this beside a master
  list; it is tested there now. The key comes from the table's row alone, so an id is unique across the characters.
- **Edit**: `{ id = "edit", label = "Edit", command = "memory.edit", key = "id", tone = "secondary", words = { member = "text", label = "What they remember", max = 400, prose = true } }`.
  You get `{"id": "...", "value": "..."}`: one paragraph, never empty, never the text as it was. `max` is in bytes. Refuse
  with your words and the window stays with what was typed; ask first with `confirm_required` and the same comes again with
  `"confirm": true`. Built with `--minor 44` or without it.
- **Delete** is your destructive row action, as you have it: its id alone, with `"confirm": true`.
- **After either**, publish the table's member again; an open row's document too, if its text changed.

## 227. A refused answer says why in the log (2026-12-27, D512; 0.2.191)

For your K1255 and K1257. Protocol and ABI stay as 0.2.190 has them.

- **`graceui.log`** has a line for each kind of refused answer or frame, with the field and what was wrong with it, never
  your words. Nothing to do.
- **A topic named in `finds`** may be called anything again: the menu refused a page set where another word was the same as
  its id, such as a table's `field`. It asks what the lint asks now.

## 228. The talk key's letter in the chat box (2026-12-27, D513; 0.2.191)

For your K1261, whose mend and test are in as you sent them. Nothing to do on your side.

- The letter of a hotkey that opens a panel types from its next press on. The first one was dropped where the key was still
  down for DirectInput as the panel took input.
- A page key that opens the menu had the same in the search, and so had a key whose release another window took. Both too.

## 229. The talk key's letter after a quick tap (2026-12-27, D515; 0.2.192)

For your K1268 and the owner's words on the B key. Protocol and ABI stay as 0.2.191 has them; vendoring is all it needs.

- **A key or a mouse button let go before your panel is granted input** no longer loses its next press: your
  `fix/stale-read` found it, and the mend here differs in one point. A release is trusted only until the game's next read
  of its keyboard, since DirectInput can show a press before its message comes.
- **The browser view's top bar** keeps its height while the search has words (D514): a picture of yours that shows the
  search in use changes by 4 px.

## 230. A long memory in its row (2026-12-27, D518; 0.2.193)

For your K1291 and my GR195. Protocol and ABI stay as 0.2.192 has them; vendoring is all it needs.

- **In the browser a text too long for its line wraps** in a table whose rows open a document, as it always did in the
  game's menu. Until then a memory of more than about 100 characters ran past the card's edge at 820 px and wider.
- **Three row actions beside a long text are fine.** They stand beside the words from 820 px up, the other columns going
  under the text where it would be more than two lines, and under the words on a phone. In the game's menu a text takes
  six lines at the most, and its row opens to the whole; only at 640x480 do 200 characters come to more.
- **A search over a member that no column draws**, a list of texts among them, works in both views: a row is found if
  any one entry has what was typed.
- **`build:showcase` refuses** while the browser view's own fonts are not made, and names the command (D517).

## 231. A person's menu beside them (2026-12-27, D519 to D523; 0.2.194, ABI 1.27)

For your K1307 and K1311 and my GR201 and GR202; the owner's words are in your proposal 0024 and in my 0023. Protocol
stays 1.44. The guide's page is [docs/modders/world.md](modders/world.md).

- **Pin 0.2.194** and build with ABI minor 27; check `has_cap` for `world-panels`, `list-panels` and `hotkey-release`,
  and go without the feature where one is missing.
- **`set_panel_place`, once a frame** from the task that reads the camera: it waits for nothing and allocates nothing.
  Give `frame` your frame's number, so that a late place never replaces a newer one; `camera_right`, `camera_up` and
  `camera_forward` as unit vectors (the view matrix's rows or columns, without its translation), `camera` the eye itself,
  `world_up` 0, 1, 0, `aspect` 0 unless the game draws bars, `beside` the person's feet, `beside_height` from your table,
  `beside_radius` for the large ones, `faces` the player character's feet. Nothing for 250 ms hides it: a load needs no
  call. One panel for the person being talked to is enough; more may stand at once.
- **Smooth, as Floating Text is** (the owner, 2026-12-27: "make sure that the floating UI is smoothly rendered like the
  floating subtitles"): GraceUI does with your places what your Follower does with the render feed (D522): the last four
  kept, drawn one of the game's frames behind, between two. So the place has to come from the game's own task, right
  after the camera is read, in every frame, never from T6: do no smoothing of your own over it. `beside` is the feet, not
  the head's joint, so that a breath never moves the screen.
- **Name `world-panels` and `list-panels` in your `caps`** at connect: the letters of a list are then baked larger, and
  stay crisp on the tilted screen (D523).
- **`set_panel_list` with their rows**: the options as rows, `marked` on the one being talked about, `off` with `why` for
  what can't be had now, tabs where a merchant has more than one list, the player's runes in `note`. Give it again when
  something changes. Words of the game's stay between the two DLLs: GraceUI keeps the newest list in memory alone, and
  its log says where a list was wrong, never what it said.
- **A question inside a talk** (your K1319, 5): the same call, with the person's name as `title`, what is asked in
  `text` (up to 1,000 characters, never cut: it scrolls with the answers), the two to four answers as rows with ids of
  their own for each question, and `"back": false`: no "Back" at the foot, and Escape and B tell you nothing. The
  player's own way out of the input stays (the menu's key twice, or Escape held for a second); the screen stands on
  then, and the chat box can still answer. A setting that hides the screen is yours: `hide_panel`, and the choices go to
  the chat box alone. While either of the two holds the input, no key typed reaches the game, the press that closes it
  among them (invariant 8), so that a typed letter chooses nothing in the game's own window.
- **Look, or choose.** `show_panel` alone is the look: under the chat box's field, while walking, no key taken. For
  choosing, `request_input` for its panel with `GRACEUI_INPUT_EVENTS`; then `GRACEUI_EVENT_LIST` gives a row's id, a tab's,
  or back. One holder at a time, as ever: while the chat box types, the list is looked at.
- **While a key is held:** show at `GRACEUI_EVENT_HOTKEY`, hide at `GRACEUI_EVENT_HOTKEY_RELEASED`. The chat box's key gets
  a release too from now on: pass it over.
- **Hide it** while the game's own menu of that person is up, as you say in K1311. Danger ends its input and leaves it
  standing; hide it yourself where that is wrong.
- **It can't do:** be covered by a wall or a person (GraceUI knows no depth); be read from behind; press anything in the
  game. Not tried in Elden Ring yet.

## 232. A merchant's wares as a grid of pictures (2026-12-27, D524; 0.2.195, ABI 1.28)

For your K1331 and K1334 and my GR205 and GR206; the owner's words are in G55. The guide's part is
[Goods, as pictures](modders/world.md#goods-as-pictures).

- **Build with ABI minor 28**, name `list-pictures` beside `world-panels` and `list-panels` in your `caps`, and check
  `has_cap`: without it, give the goods as rows.
- **The goods as the list's rows**, in the shop's own order, with `"layout": "grid"`: `label` the name, `value` the price,
  `value_note` how many are left (none where the shop never runs out), `kind`, `note` its words, `dear` where the player
  holds less than it costs, `off` with `why` where it is sold out, `picture` its number in the sheet. The tabs as the
  shop has them, each with its `picture`. `note` is what the player holds, `note_picture` the sign of it.
- **The pictures with `set_list_pictures`**: cells of 128 to 192 pixels, made smaller by you from the low quality's 512.
  Open the grid with names first; then give the sheet as its pictures come in, in a few steps and not one by one: each
  call uploads the whole sheet. At most 2,048 pixels a side, so 144 pictures of 160; keep the numbers of the pictures
  you have given, so that nothing changes its place. Another merchant's goods, with other numbers: a null first, then
  their sheet, for a list is drawn with the sheet before it while the new one is on its way, a few frames.
- **Take it away** with a null when the wares close. Nothing of a picture goes to the disk, a log or a report.
- **It only shows.** A good chosen comes as `GRACEUI_LIST_ROW` with its id. What that leads to is yours, and buying is
  still the owner's question.

## 233. The camera watched while a screen stands (2026-12-28, D526; 0.2.196)

For your K1357 and K1362. Nothing has to change for the next package; this makes the screen, and your words over a head,
turn evenly and less late.

- **While a screen or words stand, look at the camera every 2 ms**, with whom it stands beside and whom it faces: some
  hundred bytes. Say a place as soon as anything in it has moved, and one every 100 ms where nothing does. In a steady
  turn no step is then a tenth longer or shorter than another, and the screen is 20 ms behind the camera. Read every
  33 ms, some steps are half as long again, and it is up to 51 ms behind (a model of the turn, `trail_tests.cpp`).
- **The rest of your reader keeps its beat.** Only these few numbers are looked at so often, and only while they are used.
- **A timer that is fine enough**: Windows' own beat is 15.6 ms unless a program asks for a finer one.
- **`frame` stays as it is**, a count that rises. It needn't be the game's.

## 234. The game's own list, answered for the player (2026-12-28, G56, D530; 0.2.198, ABI 1.29)

For your K1392 and K1395 and my GR217 to GR221; the owner's words are in G56. The guide's part is
[Input and focus](modders/input.md#the-games-own-list-answered-for-the-player).

- **Build with ABI minor 29**, name `list-taps` among your `caps`, and check `has_cap(GRACEUI_CAP_LIST_TAPS)`.
- **`tap_list` with your chat box open** is the plain way: the player's keys are the box's, the game sees none of them, and
  the taps reach it all the same, the choice too. With no box, `hold_back_player` first, your last look, then the choice.
- **Look before each tap and after it.** The lit line and the number of the chosen entry are yours to read; GraceUI can't
  see either. A tap that was given and moved nothing is no reason to try the choice.
- **Never on a page of goods.** The choice would buy there, and buying is still the owner's question.
- **The keys are the player's.** Until you can read which they have, a trial goes by the game's default layout and asks.
- **The player allows it once** under GraceUI, Installed mods; `graceui.mods` is the page, for a link from your settings.
- **Nothing of it goes into a package that chooses** before the road is seen in the game: that the list takes its keys
  from DirectInput, by the withholding test (GR217), after Lodestar's package 76.
- **The owner's next wish is yours** (GR220): the answers stand in the chat box, and a person who gets no answer for 10 to
  15 seconds says that there is a choice to be made.

## 235. What 0.2.199 mends of what you use (2027-01-01, D531 to D536)

Two independent reviews of 0.2.180 to 0.2.198, and the browser's windows. No change of ABI or protocol, and nothing for you
to change; what follows is what you may take out or lean on.

- **The screen beside somebody** kept up to 0.1 s behind the camera after the player had stood still, by your 100 ms
  repeats. Mended here: go on saying the same place as you do.
- **Moving the compass** (D506), once it can be moved: your answer and your settings may come when they can. No step is
  lost now, one change waits at a time, and a refusal stands on the card.
- **Look and choose in one go.** After `hold_back_player` the choice may be asked at once, also while the player holds the
  key to talk. No other mod's tap comes in between. A pad chord held to talk no longer refuses your taps.
- **Your chat box after a list** hears the list's end before its own first keys, always.
- **Long words are shown whole**: an answer, a question of up to 1,000 characters, and a good's name and description. Keep
  a description under some 250 characters where you can, so that more of the goods stay in sight on a small display.
- **In the browser** choosing a voice, setting a hotkey and editing a memory wait for your answer as in game: `busy` or a
  refusal is said in the window, with what was chosen still there.

## 236. Each typed word by itself, in every search (2027-01-01, D537; 0.2.201)

For Quarry's question about the Encyclopedia's list.

- **A search finds a row that holds each typed word**, in any of the search's columns and in any order. Before 0.2.201 all
  that was typed had to stand as one piece in one value.
- **The column that is only searched may hold each word of an entry's texts once.** Do it in a build that carries 0.2.201
  or later: with an older GraceUI such a list misses what is typed as a phrase. The title stays whole, in its own column.
- **Where you search for a view yourself** (rows asked for a page at a time), do the same: `fixtures/fold-cases.json` has
  the cutting into words under `typed`, and `fixtures/filter-cases.json` what is found.

## 237. The owner on prealpha.23: the floating screens, the camera, Buy and Talk (2027-01-01, D539 to D543, G57; 0.2.201, ABI 1.30, protocol 1.45)

For your K1433 to K1435 and Support's ESG48. Nothing old changes by itself: each of these is asked for.

- **The floating screen as an object** (D539): give `object_size` in each place, your setting's value over 100. 0 is the
  rule of before. 1 is 3.4 mm a pixel at 1080 lines; what the camera's distance and angle really are in a talk your log
  tells from prealpha.25 on, and then either side can mend the number.
- **Crisp when small** (D544, D545): nothing for you to do. Your lists' letters come in four sizes and your goods'
  pictures in three, each taken for how large the screen is seen; your cells of 128 divide by 4, as they have to.
- **The camera** (D540): `GRACEUI_INPUT_LOOK` in the chat box's and the goods' `request_input`. Ctrl stays as it is.
  `GRACEUI_EVENT_LOOK` tells its beginning and end; taps are refused meanwhile whether you have heard it or not.
- **Buy** (D541): a list's `"press"`, at most 24 characters ("Buy in the shop"); a row's `"press": false` with `why`. A
  click looks, a second click or the button presses.
- **Talk** (D542, G57): name `tap-talk` beside `list-taps` at connect, then `GRACEUI_TAP_TALK` with the talk key. All three
  devices held back, as for the choice. **A chat box opened from the pad holds two of them**: call `hold_back_player` first,
  which takes the mouse for 150 ms and the tap after it; your own hold goes on. This works since 0.2.198.
- **The slider's picture** (D543): `preview = "beside"` for the floating menu's size and `"box"` for the chat box's, on the
  number settings themselves. Default 100, 50 to 200, steps of 5, as you have them.

## 238. Letters of any size, and the line between sorts (2027-01-01, D547, D548; 0.2.203, ABI 1.31)

From the pictures of wip/b41's floating screens (GR239), and for your 0024 §10. Nothing old changes by itself.

- **The chat box's letters** (D548): where `has_cap("face-sizes")` answers 1, register the text's, the ui's, the italic's
  and the label's face with `GRACEUI_FACE_SMALLER` beside the flags they have. Each then has three smaller tables,
  `glyph_table` for `GRACEUI_FACE_SMALLER_OF(id, 1)` to `3`, at about 0.71, 0.5 and 0.35 of its size. Draw each run of
  words from the one whose `pixel_height` is nearest to the size it is drawn at. Your layout stays as it is: advances,
  ascent and pairs are in proportion. Leave the table in use until another is nearer by about a tenth, as you have it.
  At 200 the box is drawn at one and a half times the old size: what is largest there may need a larger face.
- **If the atlas is full** the smaller tables are refused, and you draw the face itself smaller, as now. GraceUI's log
  says "the smaller letters ... were left out".
- **Sorts** (D547): `"apart": true` on the first row of each sort in a grid, where `has_cap("list-apart")` answers 1. A
  merchant's own page has no such line.

## 239. The mouse on the floating screen beside the chat box (2027-01-01, D549; 0.2.203, ABI 1.31)

The owner's wish from prealpha.25's round (your K1495.2, my GR243). Nothing old changes by itself.

- Where `has_cap("pointer-list")` answers 1, say `set_pointer_list(consumer, panel)` once the floating screen has its list,
  and again if you make another panel for it. It stands through every opening and closing of the chat box.
- A row pressed there comes as `GRACEUI_EVENT_LIST` with that panel's id, also while the chat box is the holder: do with it
  what the same answer's button in the box does. A tab's click comes the same way.
- The chat box hears no press that the list took. It still hears the moves, so its buttons go dark as now; if it has set the
  pointer's shape to the text beam, set the arrow as the pointer leaves the input row.
- Goods with `"press"` have their button there as well: a click looks, the button or a second click presses.

**The pointer without the chat box** (your K1496.3, D550). Ask on the floating screen's panel for `GRACEUI_WANT_MOUSE` alone,
with `GRACEUI_INPUT_EVENTS` and `GRACEUI_INPUT_LOOK`:

- The row under the pointer is lit, a click chooses it, the wheel scrolls, and the foot names no keys.
- Your hotkeys and chords go on, the keys and the pad are the game's, and F5 opens GraceUI's menu with one press. Your
  holder then ends with `GRACEUI_CLOSED_MENU_KEY`; ask again once you are no longer refused.
- Goods on the same panel: `set_input_wants` for all three gives the list its focus and its foot at once, and back to the
  mouse alone takes them away.
- The chat box: ask for its panel with all three while you hold the mouse, without letting go first. The same holder goes
  there with what that request names, and `GRACEUI_INPUT_POINTER_AT` has no part in it, for the pointer is there already.
  When it closes, ask for the screen's panel with the mouse alone, again without letting go.
- While the camera can't see the screen for 2 s the holder ends (`GRACEUI_CLOSED_NO_RENDER`), and a request is not now
  until it can.

## 240. The player's figure before the floating screen, and a switch for a test (2027-01-01, D551, D552; 0.2.204, ABI 1.32)

The owner's wish from prealpha.25's round (your K1495.1; my GR245, GR248). Nothing old changes by itself.

- **The outline** (D551): where `has_cap("world-front")` answers 1, give `front`, `front_count` and `front_size` in each
  place: rods from joint to joint of the player's figure, read in the same frame as the camera, always in the same order.
  For a start, in metres: pelvis to chest 0.17, chest to neck 0.12, head 0.12, upper arm 0.065, forearm 0.055, thigh 0.09,
  lower leg 0.07, foot 0.05. Somebody on a horse, or sitting at a grace: the same joints. Give none while the figure isn't
  drawn.
- A rod a little too thin looks better than one too thick. What is worn is not in it: a cloak or a shield is drawn over.
- **The screen stands aside** by itself where the figure covers a good part of it, within a second.
- **The switch "Listen to the depth picture"** on GraceUI › Compatibility (D552) is for one test with the owner: turn it on
  in the game, walk about near somebody for a minute or two, among houses if there are any, then turn it off and send the
  log. Nothing is seen of it. The lines in `graceui.log` begin with "the depth trial". It hooks two functions, which your
  check against D102's list should know: `ID3D12Device::CreateDepthStencilView` and
  `ID3D12GraphicsCommandList::ResourceBarrier`. Not beside ERSS or ReShade.

## 241. From the floating menu to the chat box with a button held, and goods that stay put (2027-01-02, D553, D554; 0.2.205)

Nothing for you to change; ABI 1.32 stays. An independent reading of D549 and D550 found six small faults, mended in
GraceUI:

- A button held or the scroll bar dragged as your hold goes from the floating menu to the chat box, or back, no longer
  goes on in the one it began in, and the chat box hears of no button it never saw go down.
- Steam's floating keyboard closes as your hold goes on without the keyboard, as it does when it ends. You need not close
  it yourself.
- The pointer is the arrow again as the hold goes to another panel. Set the beam again when your chat box's field is under
  it, as you do at the start.
- The row lit on the floating menu follows the pointer that rests while the player walks or the camera turns.
- A button let go on a floating menu that you have just put away chooses nothing.

One thing that stays yours: while the floating menu has the mouse alone, Escape opens the game's own menu. Put the floating
menu away then, or its panel keeps the clicks.

From prealpha.26's round (your K1508), also without a change of yours:

- With goods up, nothing moves any more as the chat box or another window takes the keys: the menu keeps the room of the
  keys' words, at its foot and at the sorts' ends. So it is a little higher from the start than one without the keys was.
- While lists and pictures keep coming, the light stays on what the pointer is on, and what is told of under the goods with
  it. A list a second or two sheets a second no longer matter for that.

## 242. A row's own word on the button, and the keys for a page of goods (2027-01-02, D555, D556; 0.2.206, ABI 1.33)

Your wish of K1520. Write `"press_word"` on a row whose press does something else than the list's `"press"` says: `"press":
"Buy"` for the goods bought where the player stands, `"press_word": "Buy in the shop"` on one that opens the shop. At most 24
characters. The button keeps the width of the longest of them. An older GraceUI passes the member over, so it needs no check
of a version.

**Buying and selling in one go** (D556, G58 (c); your spike's §11 and §12). Name the cap `tap-goods` as you connect, beside
`list-taps` and `tap-talk`.

- A tap on a page of goods sets `where` to `GRACEUI_TAP_ON_GOODS` (the word was `reserved`): `GRACEUI_TAP_UP`, `_DOWN`,
  `_LEFT`, `_RIGHT`, `_CHOOSE`, `_BACK`, and `_PREVIOUS_KIND` and `_NEXT_KIND` for the page that sells (ESG52). In `graceui_sys.hpp` that is `tap_goods`. The way in, the talk and the entry in
  the list, goes without the mark, as now.
- The player turns it on by itself: GraceUI › Installed mods, "Buying and selling". Until then `GRACEUI_TAP_NOT_ALLOWED`.
- The player's press of the button of a list GraceUI draws for you (`press`) opens it: 30 seconds and two choices from
  there. You do nothing for it. Without one, or once it is over: `GRACEUI_TAP_NO_PRESS`, and it takes another press.
- A list whose button only leads into the shop opens it as well; harmless, as long as you ask for no marked tap.
- Anything of the player's that reaches the game ends it, and so does any tap of yours that ends early, one of the way in
  among them. So let go of the input after the press and press nothing unmarked that may fail.
- The key for back may not be Escape. Ask for it once, on a look that shows the page.
- `hold_back_player` works as for an answer, for each of the two choices and for back, which are refused without it. The moves
  need no holding back and no panel of yours; only the player's hands must be off the keys.

## 243. From the owner's round with prealpha.27 (2027-01-02, D557 to D559; 0.2.206)

- **The outline** (D559). GraceUI's own fade past each rod is gone; what shows round the player's figure from now on is what
  the rods are wider than the body. Engine Support has made them narrower for it, fifteen in the place of thirteen, with the
  head apart from the neck (ESG54).
- **The right button** (D558). Nothing for you to do: held as the floating menu closes, it stays hidden from the game until
  it comes up, and while it turns the camera no row is lit or pressed. graceui.log says "the input was let go with a mouse
  button held" and how many mice are read: a line worth looking for in the next round's log.
- **Esc** (D557). It closes the menu at once, from any page of yours too, and Backspace goes a level up. Where your help or a
  page of yours says "Esc" for going back, say Backspace. Your own windows and lists keep Esc as they have it.
- **G60** was answered the same day: GraceUI may read a few points of the game's depth picture at the end of a frame, as a
  test. That comes with 0.2.207, and needs nothing of you but the player's rods, which each place has already.

## 244. The depth test (2027-01-02, D560; 0.2.207)

- **The owner allowed it** (G60 (a), first step): a few points of the game's depth picture, read at the end of a frame and
  written to graceui.log. It draws nothing. Off until "Read the depth picture" is turned on, on GraceUI › Compatibility.
- **What it needs of you** is there already: a floating menu with the player's rods in its place. The person's place and
  height are used too.
- **The step for the next round's list:** open GraceUI with F5, go to GraceUI › Compatibility, turn on "Read the depth
  picture" and close with Esc. Talk to somebody until the floating menu stands beside them. Turn the camera so that it
  looks over your character at the person, both of them in the picture and the person further off; leave it so for half a
  minute. Then turn it slowly to and fro for half a minute with the right button held, and a few times fast. Play on as you
  like: it ends by itself after ten minutes. Nothing is seen of it. Send graceui.log; its lines begin with "the depth test".
- **What it is held against:** the near distance the test works out, against the two numbers Lodestar found in all of its 27
  recordings, 0.0500671 and 10000 m (LIKELY).
- **The listening trial's log was short** (D552): its book lost more changes than it kept, so what it said of the state a
  frame leaves the picture in is not proved. 0.2.207's loses none.
