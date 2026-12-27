# GraceUI's browser view

The web shell (DESIGN §2.5, §4.2, §4.3, §5.9, §6, §7.2; G3; D166): Preact with signals and TypeScript, built with Vite.
It draws every space's pages from their page data with GraceUI's own components, as the in-game view does
(`src/grace-view`), and reaches the spaces only through one `Transport`: the WebSocket transport to `grace-serve` in
release, the fixture transport in the tests and on the dev page.

## Install, build, check

Node 22.18 or later. Install only from the lockfile, with install scripts off (`.npmrc` keeps them off too):

```sh
cd web
npm ci --ignore-scripts
npm audit
npm run fonts -- ../build-linux/bin/fonts   # src/fonts/: the faces, from GraceUI's fonts folder as a build has it
npm run build                            # dist/: index.html and content-hashed scripts, styles and faces
python3 -I ../tools/web/licences.py      # the installed tree's licences; writes dist/licences.txt
npm run typecheck                        # tsc --strict over src/
npm test                                 # the logic tests (node:test)
npm run test:dom                         # the bundle scan, and Chromium against dist/ behind a fake host
```

The DOM tests use the Playwright and Chromium already installed on the machine, found as a global module; they are not
a dependency of the web app and are never installed by it. The Linux CTest build runs all of this (`web_*` tests) when
Node and `node_modules` are present: `cmake -S . -B build-linux -G Ninja`, then `ctest --test-dir build-linux`.

Other commands:

```sh
npm run dev                              # the dev page at http://127.0.0.1:5173, playing the fixtures
npm run screenshots -- <folder>          # the review shots, from dist/ (1920 × 1080 at device scale 2)
npm run -s check:space -- <space folder> [--increment X.Y] [--golden <file>] [--update]   # a space in the real browser view (D265)
npm run -s check:space -- <space folder> --structure --golden <file>   # both views agree on it (D334)
npm run -s build:showcase -- <space folder> --out <dir> [--increment X.Y] [--check]   # a showcase build (D359)
python3 -I ../tools/web/licences.py --check
```

The space check (D265, `tools/check-space.ts`) is for a mod's own space: it takes the folder grace-dev takes
(`pages.json`, `settings.json`, and optionally `topics.json` and `paged.json`), opens the built browser view over the
fake host with those fixtures, and prints what the view shows. The dump covers this PC's browser, a paired device,
each switch a page is shown with turned the other way, and each flow (D278) as a player meets it, step by step. It holds
the rail (each category with the icon it draws, by its name in GraceUI's set), and each page's text, its gate's words first. The space is welcomed at increment 0.2, or the one
`--increment X.Y` names, as grace-dev's option does: a page of a later increment is absent (D173).
It fails on a console error, a CSP violation, a request outside the page's origin, a text under 4.5:1 or a finding of
the accessibility audit (D287: `accessibilityProblems`, on each page and step as it first shows), in either theme,
each named once, and on what `tests/support/narrow.ts` finds of a page or a step in a phone's window (390 and 320 px
wide): a page that scrolls sideways, a control past its row, a table wider than its card, a word broken inside a
button or a title (D390, D396, D397); `--golden` compares the dump with a file of the mod's, and `--update` writes it.
It names no path. CTest runs it over the demo space (`web_space_check`, its golden `tests/golden/space-demo.txt`).
Each page is read once the page has sent nothing for 1.2 s (its subscriptions go a batch a second, so a page watching
many topics sends them over several seconds), then once its text has held still for 400 ms; the dump goes whole
through a pipe, the process ending only once it has been handed on (D269). Its views, each in a theme, and its flows
run side by side, four at once at most, each in a window and over a host of its own, and are printed in one order.

With `--structure` (D334, §9.3) it prints instead every page's structure as the browser view shows it with nothing
published (each focus stop's name, label, value and state, the rail and the top bar first: `tests/support/structure.ts`),
the lines `grace-dev --structure` writes from the in-game view; `--golden` over grace-dev's output then checks that the
two views agree on the space's pages, and names the first line where they differ. CTest runs it over the demo space
against `tools/grace-dev/tests/golden/demo-structure.txt` (`web_space_structure`), which grace-dev must equal too.

## A showcase build (D359)

`npm run -s build:showcase -- <space folder> --out <dir>` builds the real browser view (its components, styles and
faces as a release has them) into a folder of its own, played in the page by the fixture transport over GraceUI's own
space and the folder's (the files check:space takes). It is for a page someone clicks through in a browser with
invented sample data, such as EldenNet's interactive showcase (its S7.7.b, G13): static files with relative paths, so
it runs from any folder or private host; a strict CSP of its own as the page's first element (grace-serve's policy but
`frame-ancestors`, which a meta element cannot carry); nothing requested outside the page's origin; `licences.txt`
for what the bundle holds, written by `tools/web/licences.py --bundle`; and `showcase.txt`, which says what the folder
is. It writes only into a new folder, an empty one or an earlier showcase build, and never into `dist/`: the release
bundle has none of its code, and the bundle scan checks that. It refuses while the view's own fonts are not made
(`npm run -s fonts -- <GraceUI's fonts folder>`), since the page would show in others without a word (D517).

With `--check` it then serves the folder on loopback as a plain static host would, with none of GraceUI's headers,
and opens every page the rail lists at 1280 by 800 and 390 by 844, in both themes. It fails, naming each, on a console
error, a CSP violation, a request outside the page's origin, a text under 4.5:1 or a finding of the accessibility
audit (D287). CTest runs it over the demo space (`web_showcase`). The pages' text and structure are check:space's to
judge, over the same folder.

What a showcase build does not do that the real view does:

- **No space behind it.** A command is answered by the checks a space's one validating entry point makes (a known
  command, key and value, nothing locked, a confirmation where one is asked), as the fixture transport answers it
  (`src/transport/fixture-space.ts`), and does nothing else: a setting changes in the page alone and is back as the
  folder has it when the page is opened again; an action answers and changes only what the fixtures model.
- **Secrets** are kept as "set", never their value (invariant 5), as in the real view.
- **Uploads** are checked as the fixture transport checks them, and kept nowhere.
- **Topics and streams** show what the folder's `topics.json` holds, and nothing new arrives; a live page stays as it
  opened.
- **The map** draws its land in GraceUI's own styling: there is no tile route, so no tile is asked for.
- **No pairing, no devices.** The view is this PC's browser's; the home network, pairing and a paired device's view are
  not there, and nor is GraceUI's own state (its log, its mods, its hotkeys), which GraceUI's own space shows from its
  fixtures.

## What is where

- `src/protocol.ts` and `src/tokens.css` are generated (`tools/protocol/generate.py`, `tools/tokens/build.py`): never
  edit them. `tools/tokens/build.py --check` also checks the stylesheets here: colours, type sizes and durations only
  from the tokens, no `url()`, no looping animation, no inline style.
- `src/model/`: pure logic, tested in Node. `format.ts` is grace-view's formatting and each press's value; `layout.ts`
  a page's rows in grace-view's order; `search.ts` global search; `session.ts` the spaces' state as signals and the one
  command path (edits pending until the space answers; refusals with their reason and focus back on the row).
- `src/transport/`: the `Transport` interface, the fixture transport and the space it plays (`fixture-space.ts`,
  shared with the tests' fake host), and the WebSocket transport (ticket by `POST /api/ticket`, socket at `/ws`, hello
  first; its paths are options, for `grace-serve` and `grace-dev`).
- `src/ui/`: the frame (rail, top bar, page), the settings row and its controls, the components, and the keyboard map.
- `src/faces.ts` and `tools/fonts.ts` (D341): the page's own faces. `tools/fonts.ts` reads GraceUI's fonts folder (the
  publishers' files a build downloads and checks, `cmake/fonts.cmake`), subsets each face to the in-game atlas's
  ranges with HarfBuzz's subsetter (harfbuzzjs's WebAssembly module, which imports nothing), adds the room between
  characters that would touch (`tools/letter-room.ts`, its numbers in `letter-room.json`, D493) and writes it as WOFF2
  (`tools/woff2.ts`, our own, with Node's Brotli) into `src/fonts/`, never committed, with each family's OFL beside it.
  The build hashes them into `assets/`; the page loads every face before it first draws. Without them (a tree whose
  fonts were not made) the page draws in its stacks' fallbacks, and the bundle's budget test fails.
- `tests/unit/`: logic tests, including the parity goldens that `grace_view_tests` writes
  (`src/grace-view/tests/golden/rows-order.txt` and `formats.txt`). `tests/dom/`: the bundle scan, the DOM tests and
  the accessibility audit (`a11y.test.ts`, D287: every page of both spaces in both themes, each tab and every fold
  open, then what opens over a page, checked by `accessibilityProblems` in `tests/support/browser.ts` for names, roles
  and their states, references, landmarks, headings and 32 px targets at the default Menu size).
  `tests/support/fake-host.ts` stands in for `grace-serve` (its CSP, cookie, ticket and socket) until `grace-dev`.

## Rules the code keeps

- Only what a space published is shown, counted or searched (invariants 1 and 2); every string is text, never markup.
- Every change is a command to the space that owns the page (invariant 3); a secret goes from its field into one
  command and is cleared, never held in state, storage or the DOM (invariant 5); nothing leaves the page's origin
  (invariant 6); nothing is kept in browser storage (PV3).
- No inline script or style, no `eval`, no source maps in a release, no remote URL: the page runs under grace-serve's
  CSP as it is (§7.2 item 10).
