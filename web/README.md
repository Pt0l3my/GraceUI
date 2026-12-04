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
python3 -I ../tools/web/licences.py --check
```

The space check (D265, `tools/check-space.ts`) is for a mod's own space: it takes the folder grace-dev takes
(`pages.json`, `settings.json`, and optionally `topics.json` and `paged.json`), opens the built browser view over the
fake host with those fixtures, and prints what the view shows. The dump covers this PC's browser, a paired device,
each switch a page is shown with turned the other way, and each flow (D278) as a player meets it, step by step. It holds
the rail (each category with the icon it draws, by its name in GraceUI's set), and each page's text, its gate's words first. The space is welcomed at increment 0.2, or the one
`--increment X.Y` names, as grace-dev's option does: a page of a later increment is absent (D173).
It fails on a console error, a CSP violation, a request outside the page's origin, a text under 4.5:1 or a finding of
the accessibility audit (D287: `accessibilityProblems`, on each page and step as it first shows), in either theme, each
named once; `--golden` compares the dump with a file of the mod's, and `--update` writes it. It names no path. CTest runs it
over the demo space (`web_space_check`, its golden `tests/golden/space-demo.txt`). Each page is read once the page has
sent nothing for 1.2 s (its subscriptions go a batch a second, so a page watching many topics sends them over several
seconds), then once its text has held still for 400 ms; the dump goes whole through a pipe, the process ending only
once it has been handed on (D269).

With `--structure` (D334, §9.3) it prints instead every page's structure as the browser view shows it with nothing
published (each focus stop's name, label, value and state, the rail and the top bar first: `tests/support/structure.ts`),
the lines `grace-dev --structure` writes from the in-game view; `--golden` over grace-dev's output then checks that the
two views agree on the space's pages, and names the first line where they differ. CTest runs it over the demo space
against `tools/grace-dev/tests/golden/demo-structure.txt` (`web_space_structure`), which grace-dev must equal too.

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
  ranges with HarfBuzz's subsetter (harfbuzzjs's WebAssembly module, which imports nothing) and writes it as WOFF2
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
