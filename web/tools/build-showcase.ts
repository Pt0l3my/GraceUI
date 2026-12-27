// SPDX-License-Identifier: MIT
// build-showcase.ts: a showcase build of the browser view (D359): the real view, its styles and faces, played in the
// page by the fixture transport over GraceUI's own space and one space folder (pages.json and settings.json, and
// optionally topics.json and paged.json, as check:space takes them), into a folder of its own: static files with
// relative paths, a strict CSP of their own as a meta element, nothing outside the page's origin, and the bundle's
// licence file. It is never dist/, the release bundle, whose scan finds nothing of it.
//
// With --check it then serves the folder on loopback, as a static host would (no header of GraceUI's), opens it in
// headless Chromium at two widths, 1280 by 800 and 390 by 844, in both themes, opens every page the rail lists, and
// fails, naming each, on a console error, a CSP violation, a request outside the page's origin, a text under 4.5:1 or
// a finding of the browser view's accessibility audit (D287). Nothing it prints names the folder or any path (PV3).
//
//   npm run -s build:showcase -- <space folder> --out <dir> [--increment X.Y] [--check]
//
// What a showcase build does not do that the real view does is in web/README.md ("A showcase build").
import { spawnSync } from "node:child_process";
import {
  existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, rmSync, statSync, writeFileSync,
} from "node:fs";
import { createServer } from "node:http";
import type { AddressInfo } from "node:net";
import { tmpdir } from "node:os";
import { dirname, extname, join, relative, resolve, sep } from "node:path";
import process from "node:process";
import { fileURLToPath } from "node:url";
import { build } from "vite";
import type { FixtureSpaceData } from "../src/transport/fixture-space.ts";
import { withinIncrement, withShown } from "../src/model/layout.ts";
import type { PwBrowser, PwPage } from "../tests/support/browser.ts";
import { DIST, accessibilityProblems, launch, lowContrast, openPage, violations } from "../tests/support/browser.ts";
import { CSP } from "../tests/support/fake-host.ts";
import { space as builtin } from "../tests/support/fixtures.ts";
import { missingFaces } from "./fonts.ts";
import { load } from "./space-folder.ts";

const WEB = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const INCREMENT = /^\d{1,7}\.\d{1,7}$/;
const USAGE = "usage: build:showcase -- <space folder> --out <dir> [--increment X.Y] [--check]";
/** The file that marks a folder as a showcase build, so that a later build may empty it and nothing else. */
const NOTE = "showcase.txt";
const NOTE_TEXT = "A showcase build of GraceUI's browser view (npm run build:showcase, D359): GraceUI's pages and " +
  "one space's, played in the page from invented sample data, with no game and no server behind them.\n";
/** The page's own CSP: the fake host's policy, which grace-serve sends, but frame-ancestors, which a meta cannot
 * carry. */
const META_CSP = CSP.split("; ").filter((d) => !d.startsWith("frame-ancestors")).join("; ");
const WIDTHS: [number, number][] = [[1280, 800], [390, 844]];

interface Options {
  folder: string;
  out: string;
  increment: string;
  check: boolean;
}

function options(argv: string[]): Options {
  const out: Options = { folder: "", out: "", increment: "0.2", check: false };
  for (let i = 0; i < argv.length; ++i) {
    const arg = argv[i]!;
    if (arg === "--out") {
      out.out = argv[++i] ?? "";
    } else if (arg === "--increment") {
      const increment = argv[++i] ?? "";
      if (!INCREMENT.test(increment)) {
        throw new Error("--increment is a version's major and minor, such as 0.2");
      }
      out.increment = increment;
    } else if (arg === "--check") {
      out.check = true;
    } else if (out.folder === "") {
      out.folder = arg;
    } else {
      throw new Error(`unknown argument: ${arg}`);
    }
  }
  if (out.folder === "" || out.out === "") {
    throw new Error(USAGE);
  }
  return out;
}

/** The folder a build may write: one that does not exist yet, an empty one, or an earlier showcase build. Never the
 * release bundle's, and never one that holds the view's own sources. */
function writable(out: string): void {
  const inside = (outer: string) => out === outer || out.startsWith(outer + sep);
  if (inside(DIST) || inside(resolve(WEB, "src")) || WEB.startsWith(out + sep) || out === WEB) {
    throw new Error("--out names a folder of the browser view's own: give a folder of the showcase's");
  }
  if (!existsSync(out)) {
    return;
  }
  if (!statSync(out).isDirectory()) {
    throw new Error("--out names a file: give a folder");
  }
  if (readdirSync(out).length > 0 && !existsSync(join(out, NOTE))) {
    throw new Error(`--out names a folder that holds other files and no ${NOTE}: give an empty or a new one`);
  }
}

async function buildInto(data: FixtureSpaceData, out: string): Promise<void> {
  const scratch = mkdtempSync(join(tmpdir(), "graceui-showcase-"));
  try {
    const file = join(scratch, "space.json");
    writeFileSync(file, JSON.stringify(data));
    process.env.GRACEUI_SHOWCASE_DATA = file;
    process.env.GRACEUI_SHOWCASE_OUT = out;
    await build({ configFile: join(WEB, "vite.config.mjs"), mode: "showcase", logLevel: "warn" });
  } finally {
    rmSync(scratch, { recursive: true, force: true });
  }
  // The CSP as the page's own first element, before anything it could govern.
  const index = join(out, "index.html");
  const html = readFileSync(index, "utf8");
  const meta = `<meta http-equiv="Content-Security-Policy" content="${META_CSP}">`;
  if (!html.includes('<meta charset="utf-8">')) {
    throw new Error("the built index.html has no charset element to put the CSP after");
  }
  writeFileSync(index, html.replace('<meta charset="utf-8">', `<meta charset="utf-8">\n    ${meta}`));
  writeFileSync(join(out, NOTE), NOTE_TEXT);
  // The bundle's licence file, as the release's is written (D166), from this build's own record of its packages.
  const licences = spawnSync("python3", ["-I", join(WEB, "..", "tools", "web", "licences.py"), "--bundle", out,
                                         "--record", "bundled-showcase.json"], { encoding: "utf8" });
  if (licences.status !== 0) {
    throw new Error(`the licence file: ${(licences.stderr || licences.stdout).trim()}`);
  }
}

const TYPES: { [ext: string]: string } = {
  ".html": "text/html; charset=utf-8", ".js": "text/javascript; charset=utf-8", ".css": "text/css; charset=utf-8",
  ".txt": "text/plain; charset=utf-8", ".woff2": "font/woff2",
};

/** The folder served on loopback as a plain static host serves it: its files, and none of GraceUI's headers. */
async function serve(out: string): Promise<{ origin: string; close(): Promise<void> }> {
  const server = createServer((request, response) => {
    const path = decodeURIComponent(new URL(request.url ?? "/", "http://127.0.0.1").pathname);
    const file = resolve(out, "." + (path.endsWith("/") ? path + "index.html" : path));
    if (relative(out, file).startsWith("..") || !existsSync(file) || !statSync(file).isFile()) {
      response.writeHead(404, { "Content-Type": "text/plain; charset=utf-8" });
      response.end("not found");
      return;
    }
    response.writeHead(200, { "Content-Type": TYPES[extname(file)] ?? "application/octet-stream",
                              "X-Content-Type-Options": "nosniff" });
    response.end(readFileSync(file));
  });
  await new Promise<void>((done) => server.listen(0, "127.0.0.1", done));
  const port = (server.address() as AddressInfo).port;
  return { origin: `http://127.0.0.1:${port}`,
           close: () => new Promise<void>((done) => server.close(() => done())) };
}

/** The pages each space shows: in its increment, and with its shown_with switches at their defaults (D173, D258). */
function pagesOf(space: FixtureSpaceData): { category: string; id: string }[] {
  const defaults = Object.fromEntries(space.settings.settings.map((s) => [s.key, s.default]));
  const present = new Set(withShown(withinIncrement(space.pages, space.increment ?? "0.2"), defaults).pages
    .map((p) => p.id));
  return space.pages.categories.flatMap((c) => c.pages.filter((id) => present.has(id))
    .map((id) => ({ category: c.id, id })));
}

/** Until the page's text has held still for 400 ms (at most 10 s): its topics in, a batch a second (D203). */
async function still(page: PwPage): Promise<void> {
  const main = page.locator("main.page").first();
  let text = "";
  for (let held = 0, waited = 0; held < 4 && waited < 10000; waited += 100) {
    await page.waitForTimeout(100);
    const now = (await main.count()) > 0 ? (await main.innerText()) ?? "" : "";
    held = now === text ? held + 1 : 0;
    text = now;
  }
}

/** Opens a page through the rail, its category first if it is folded, then its gate if it has one; false if the rail
 * does not offer it. */
async function open(page: PwPage, category: string, id: string): Promise<boolean> {
  const item = page.locator(`[data-rail="page:${id}"]`);
  if ((await item.count()) === 0) {
    const row = page.locator(`[data-rail="category:${category}"]`);
    if ((await row.count()) === 0) {
      return false;
    }
    await row.first().click();
  }
  if ((await item.count()) === 0) {
    return false;
  }
  await item.first().click();
  try {
    await page.locator(`main.page[data-page="${id}"], [data-gate='open']`).first().waitFor({ timeout: 5000 });
  } catch {
    return false;
  }
  const gate = page.locator("[data-gate='open']");
  if ((await gate.count()) > 0) {
    await gate.first().click();
    await page.locator(`main.page[data-page="${id}"]`).waitFor({ timeout: 5000 });
  }
  await still(page);
  return true;
}

async function check(browser: PwBrowser, origin: string, spaces: FixtureSpaceData[], problems: string[]):
    Promise<number> {
  let walked = 0;
  for (const [width, height] of WIDTHS) {
    const label = `${width} by ${height}`;
    const opened = await openPage(browser, { origin }, { width, height });
    try {
      const { page } = opened;
      if ((await page.locator("html[data-build='graceui-showcase-build']").count()) === 0) {
        problems.push(`${label}: the page is not a showcase build`);
      }
      for (const theme of ["grace", "clear"]) {
        if (theme === "clear") {
          const toggle = page.locator("[data-shortcut='ui.menu.theme']");
          if ((await toggle.count()) === 0) {
            break;
          }
          await toggle.first().click();
          await page.waitForFunction(() => document.documentElement.dataset.theme === "clear");
        }
        for (const space of spaces) {
          for (const { category, id } of pagesOf(space)) {
            if (!(await open(page, category, id))) {
              problems.push(`${label}, ${theme} theme: ${space.pages.space}'s page ${id} is not on the rail`);
              continue;
            }
            ++walked;
            for (const faint of await lowContrast(page)) {
              problems.push(`${label}, ${theme} theme, page ${id}: under 4.5:1: ${faint}`);
            }
            for (const found of await accessibilityProblems(page)) {
              problems.push(`${label}, ${theme} theme, page ${id}: accessibility: ${found}`);
            }
          }
        }
      }
      for (const v of await violations(page)) {
        problems.push(`${label}: CSP violation: ${v}`);
      }
      for (const p of opened.problems) {
        problems.push(`${label}: ${p}`);
      }
      for (const url of opened.requests) {
        if (!url.startsWith(origin + "/") && !url.startsWith("data:") && !url.startsWith("blob:")) {
          problems.push(`${label}: a request outside the page's origin: ${url}`);
        }
      }
    } finally {
      await opened.close();
    }
  }
  return walked;
}

async function main(): Promise<number> {
  const opts = options(process.argv.slice(2));
  const out = resolve(opts.out);
  writable(out);
  // A fresh checkout has no faces (they are made, never committed), and the page draws without them in fonts that are
  // not its own (D346): a showcase would show that to whoever it is for, and no check of it would say so (D517).
  const missing = missingFaces(join(WEB, "src", "fonts"));
  if (missing.length > 0) {
    throw new Error(`the view's own fonts are not made (${missing.length} missing): ` +
                    "run npm run -s fonts -- <GraceUI's fonts folder> first");
  }
  mkdirSync(out, { recursive: true });
  const data: FixtureSpaceData = { ...load(resolve(opts.folder)), increment: opts.increment };
  if (data.pages.space === "graceui") {
    throw new Error("the folder is GraceUI's own space, which a showcase always has: give a consumer's");
  }
  await buildInto(data, out);
  const id = data.pages.space;
  process.stderr.write(`build:showcase: ${id} at increment ${opts.increment}, beside GraceUI's own space: built\n`);
  if (!opts.check) {
    return 0;
  }
  const graceui = builtin("graceui");  // as the showcase plays it (src/showcase/transport.ts)
  const server = await serve(out);
  const browser = await launch();
  const problems: string[] = [];
  let walked = 0;
  try {
    walked = await check(browser, server.origin, [graceui, data], problems);
  } finally {
    await browser.close();
    await server.close();
  }
  const named = [...new Set(problems)];
  for (const problem of named) {
    process.stderr.write(`build:showcase: ${problem}\n`);
  }
  process.stderr.write(`build:showcase: ${walked} page openings at ${WIDTHS.length} widths in both themes: ` +
                       `${named.length > 0 ? `${named.length} problem(s)` : "passes"}\n`);
  return named.length > 0 ? 1 : 0;
}

main().then((code) => process.exit(code), (error: unknown) => {
  process.stderr.write(`build:showcase: ${(error as Error).message}\n`);
  process.exit(2);
});
