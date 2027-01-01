// SPDX-License-Identifier: MIT
// The built browser view in Chromium (DESIGN §9.1's web app layer, §9.3, §7.2, §7.4, §5.9): dist/ behind the tests'
// fake host, which sends grace-serve's CSP and checks the cookie, the ticket, Host and Origin. Every page of both
// built-in spaces renders with no console error and no CSP violation, its readable text at 4.5:1 or better in both
// themes (invariant 13), its rows in grace-view's order (the parity golden); nothing is requested outside the origin
// (invariant 6); the keyboard map works; a destructive action needs its confirmation; a secret never reaches the DOM
// or storage (invariant 5); a refusal puts its reason under the row and focus back on it; the rail collapses under
// 1100 px; the space switcher and the status lamp appear only when there is something to show (invariant 2).
import { after, before, describe, test } from "node:test";
import assert from "node:assert/strict";
import { createHash } from "node:crypto";
import { existsSync, readFileSync, writeFileSync } from "node:fs";
import { readFile } from "node:fs/promises";
import { join } from "node:path";
import type { FakeHost } from "../support/fake-host.ts";
import { startHost } from "../support/fake-host.ts";
import type { PwBrowser, PwPage } from "../support/browser.ts";
import { accessibilityProblems, DIST, launch, lowContrast, openFromRail, openPage, unfoldAll,
         violations } from "../support/browser.ts";
import { builtinSpaces, forgetful, goldenLines, space } from "../support/fixtures.ts";
import { railIs, sideways } from "../support/narrow.ts";
import { readStructure, structureLine, walkStructure } from "../support/structure.ts";
import type { FixtureSpaceData } from "../../src/transport/fixture-space.ts";

const built = existsSync(join(DIST, "index.html"));


function allPages(): { space: string; category: string; page: string; name: string; tabs: number; steps: string[] }[] {
  // Every page in game too: a browser-only one (D258) has no line in grace-view's golden, and opens behind its gate.
  // A flow (D278) is outside the rail: its steps, which its space chooses, in place of tabs.
  return builtinSpaces().flatMap((s) => s.pages.pages.filter((p) => p.browser_only !== true).map((p) => ({
    space: s.pages.space, category: p.category, page: p.id, name: p.name, tabs: p.flow ? 0 : p.tabs?.length ?? 0,
    steps: p.flow ? (p.tabs ?? []).map((t) => t.id) : [],
  })));
}

/** The demo's setup flow (D278), outside the rail: opened by Overview's Set up again, which the fake host answers;
 * back once the page has asked for its state, which the fake host pushes only to a page that has. */
async function openFlow(page: PwPage, host: FakeHost): Promise<void> {
  const subs = () => host.received.filter((f) => f.t === "sub" && f.topic === "lantern.setup").length;
  await openFromRail(page, "lanterns", "demo.overview");
  const before = subs();
  await page.locator(".page__actions [data-action='setup']").click();
  await page.locator("main.page[data-page='demo.setup']").waitFor();
  for (let i = 0; i < 100 && subs() === before; ++i) {
    await page.waitForTimeout(20);
  }
}

/** A flow's step, as its space publishes it, drawn. */
/** A screenshot's pixels at these places, each a fraction across and down: read on a page of their own. */
async function pixelsOf(page: PwPage, shot: Buffer, places: number[][]): Promise<number[][]> {
  const reader = await page.context().newPage();
  try {
    return await reader.evaluate(async ({ png, places }) => {
      const image = new Image();
      image.src = `data:image/png;base64,${png}`;
      await image.decode();
      const canvas = document.createElement("canvas");
      [canvas.width, canvas.height] = [image.width, image.height];
      const ctx = canvas.getContext("2d")!;
      ctx.drawImage(image, 0, 0);
      return places.map(([x, y]) => [...ctx.getImageData(Math.floor(x! * image.width), Math.floor(y! * image.height),
                                                         1, 1).data.slice(0, 3)]);
    }, { png: shot.toString("base64"), places });
  } finally {
    await reader.close();
  }
}

async function stepTo(page: PwPage, host: FakeHost, step: string, body: { [key: string]: unknown } = {}): Promise<void> {
  host.push("demo", "lantern.setup", { step, ...body } as never);
  await page.locator(`.flow-step.is-current[data-step="${step}"]`).waitFor();
}

/** Both spaces as an increment would show them in which every page has shipped (0.6), for the tests that visit every
 * page; the default, 0.2, leaves the later ones out (§4.2.2, D173). */
function everyPage(): FixtureSpaceData[] {
  return builtinSpaces().map((s) => ({ ...s, increment: "0.6" }));
}

describe("the browser view, built", { skip: built ? false : "build dist/ first (npm run build)" }, () => {
  let browser: PwBrowser;
  let host: FakeHost;

  before(async () => {
    browser = await launch();
  });
  after(async () => {
    await browser?.close();
  });

  async function fresh(spaces: FixtureSpaceData[] = builtinSpaces(), viewport?: { width: number; height: number }) {
    host = await startHost(DIST, spaces);
    const opened = await openPage(browser, host, viewport);
    return { ...opened, close: async () => {
      await opened.close();
      await host.close();
    } };
  }

  test("every page of both spaces renders, in both themes, with no error, no CSP violation and every text 4.5:1", async () => {
    const { page, problems, requests, close } = await fresh(everyPage());
    try {
      // The check itself finds a text too faint: ink.off, which the theme keeps for what is disabled, never for text.
      await page.evaluate(() => {
        const probe = document.createElement("span");
        probe.id = "contrast-probe";
        probe.textContent = "probe";
        probe.style.setProperty("color", "var(--ink-off)");
        document.querySelector("main")?.append(probe);
      });
      assert.equal((await lowContrast(page)).length, 1, "the contrast check sees a faint text");
      await page.evaluate(() => document.getElementById("contrast-probe")?.remove());
      assert.equal(await page.locator(".lamp").count(), 0, "no status topic: no lamp");
      assert.equal(await page.locator(".switcher").count(), 0, "one content space: no switcher");
      for (const theme of ["grace", "clear"]) {
        if (theme === "clear") {
          await page.locator("[data-shortcut='ui.menu.theme']").click();
          await page.waitForFunction(() => document.documentElement.dataset.theme === "clear");
        }
        for (const p of allPages()) {
          if (p.steps.length > 0) {
            await openFlow(page, host);
            for (const step of p.steps) {
              await stepTo(page, host, step);
              await unfoldAll(page);
              assert.deepEqual(await lowContrast(page), [], `${theme} ${p.page} step ${step}`);
            }
            continue;
          }
          await openFromRail(page, p.category, p.page);
          assert.equal((await page.locator("#page-title").textContent())?.trim(), p.name);
          for (let tab = 0; tab < Math.max(p.tabs, 1); ++tab) {
            if (p.tabs > 0) {
              await page.locator("[role=tab]").nth(tab).click();
            }
            await unfoldAll(page);
            assert.deepEqual(await lowContrast(page), [], `${theme} ${p.page} tab ${tab}`);
          }
        }
      }
      assert.deepEqual(problems, []);
      assert.deepEqual(await violations(page), []);
      const origin = host.origin;
      const outside = requests.filter((url) => !url.startsWith(origin + "/") && !url.startsWith(origin.replace("http:", "ws:") + "/") &&
                                                !url.startsWith("data:"));
      assert.deepEqual(outside, [], "nothing is requested outside the origin");
      assert.ok(requests.some((url) => url.endsWith("/api/ws")), "the socket is on the origin");
    } finally {
      await close();
    }
  });

  test("the page's own faces: all nine loaded from this origin before it draws, and its text set in them (§3.4, D341)",
       async () => {
    const { page, problems, requests, close } = await fresh();
    try {
      const faces = await page.evaluate(() => [...document.fonts]
        .map((f) => `${f.family} ${f.weight} ${f.style} ${f.status}`));
      assert.equal(faces.length, 9, faces.join("; "));
      for (const face of faces) {
        assert.match(face, / loaded$/, face);  // Chromium's font sanitiser took the WOFF2 (tools/woff2.ts)
      }
      const families = [...new Set(faces.map((f) => (f.split(/ \d/)[0] ?? "").replace(/"/g, "")))].sort();
      assert.deepEqual(families, ["Cinzel", "EB Garamond", "Noto Sans", "Noto Sans Mono"]);
      // Each family ready for Latin text, as Chromium resolves it, and the page drawn after them (D341).
      const ready = await page.evaluate(() => ({
        status: document.fonts.status,
        families: ["Cinzel", "EB Garamond", "Noto Sans", "Noto Sans Mono"]
          .map((family) => [family, document.fonts.check(`16px "${family}"`, "Grace Ł → ‘ā’")] as const),
      }));
      assert.equal(ready.status, "loaded");
      assert.deepEqual(ready.families.filter(([, ok]) => !ok), []);
      const fontRequests = requests.filter((url) => url.endsWith(".woff2"));
      assert.equal(fontRequests.length, 9, fontRequests.join("\n"));
      for (const url of fontRequests) {
        assert.ok(url.startsWith(`${host.origin}/assets/`), url);  // invariant 6: no remote font
      }
      assert.deepEqual(problems, []);
    } finally {
      await close();
    }
  });

  test("a letter and the sign after it stand apart: an f and its hook, a Q and its tail, in every weight of the serif " +
       "(D493)", async () => {
    const { page, problems, close } = await fresh();
    try {
      const meeting = await page.evaluate(() => {
        const canvas = document.createElement("canvas");
        canvas.width = 160;
        canvas.height = 120;
        const g = canvas.getContext("2d", { willReadFrequently: true })!;
        const found: string[] = [];
        for (const font of ["400 60px", "500 60px", "600 60px", "italic 400 60px"]) {
          g.font = `${font} "EB Garamond"`;
          for (const pair of ["f!", "f?", "f)", "f]", "f'", 'f"', "f’", "f”", "fb", "fk", "Q)", "Q]"]) {
            const [first, second] = [...pair] as [string, string];
            // Each drawn alone where the pair puts it, the first in red and the second in blue: no pixel has both.
            const at = g.measureText(pair).width - g.measureText(second).width;
            g.globalCompositeOperation = "source-over";
            g.fillStyle = "#000";
            g.fillRect(0, 0, canvas.width, canvas.height);
            g.globalCompositeOperation = "lighter";
            g.fillStyle = "#f00";
            g.fillText(first, 20, 80);
            g.fillStyle = "#00f";
            g.fillText(second, 20 + at, 80);
            const pixels = g.getImageData(0, 0, canvas.width, canvas.height).data;
            for (let i = 0; i < pixels.length; i += 4) {
              if (pixels[i]! > 60 && pixels[i + 2]! > 60) {
                found.push(`${pair} in ${font}`);
                break;
              }
            }
          }
        }
        return found;
      });
      assert.deepEqual(meeting, []);
      assert.deepEqual(problems, []);
    } finally {
      await close();
    }
  });

  test("§8's browser budgets: first paint within 1 s, and a page switch within 100 ms at the median (D344)",
       async (t) => {
    const { page, problems, close } = await fresh();
    try {
      // First paint on loopback, the faces loaded before it (D341): Chromium's first contentful paint.
      // The entry is recorded a moment after the paint it times, so it is waited for; its time is the paint's own.
      const firstPaint = await page.evaluate(() => new Promise<number>((done) => {
        new PerformanceObserver((list) => {
          for (const entry of list.getEntriesByName("first-contentful-paint")) {
            done(entry.startTime);
          }
        }).observe({ type: "paint", buffered: true });
        setTimeout(() => done(-1), 5000);
      }));
      assert.ok(firstPaint > 0 && firstPaint <= 1000, `first contentful paint at ${firstPaint} ms (budget 1000 ms)`);
      // Every page of both spaces, opened from the rail: from the click to the frame after its page is drawn.
      const categories = await page.locator("[data-rail^='category:']").evaluateAll((els) =>
        [...new Set(els.map((e) => e.getAttribute("data-rail") ?? ""))]);
      const times: number[] = [];
      for (const category of categories) {
        await page.locator(`[data-rail="${category}"]`).first().click();
        const pages = await page.locator("[data-rail^='page:']").evaluateAll((els) =>
          els.map((e) => (e.getAttribute("data-rail") ?? "").slice("page:".length)));
        for (const pageId of pages) {
          times.push(await page.evaluate(async (id) => {
            const item = document.querySelector(`[data-rail="page:${id}"]`) as HTMLElement | null;
            if (item === null) {
              return -1;
            }
            const start = performance.now();
            item.click();
            return new Promise<number>((resolve) => {
              const drawn = () => {
                if (document.querySelector(`main.page[data-page="${id}"]`)) {
                  requestAnimationFrame(() => resolve(performance.now() - start));
                } else {
                  requestAnimationFrame(drawn);
                }
              };
              drawn();
            });
          }, pageId));
        }
      }
      const measured = times.filter((t) => t >= 0).sort((a, b) => a - b);
      const median = measured[Math.floor(measured.length / 2)] ?? Infinity;
      t.diagnostic(`first paint ${firstPaint.toFixed(0)} ms; page switches: median ${median.toFixed(0)} ms, slowest ` +
        `${measured.at(-1)?.toFixed(0)} ms, over ${measured.length}`);
      assert.ok(measured.length >= 10, `${measured.length} page switches measured`);
      assert.ok(median <= 100, `page switches: median ${median.toFixed(0)} ms over ${measured.length} ` +
        `(budget 100 ms); slowest ${measured.at(-1)?.toFixed(0)} ms`);
      assert.deepEqual(problems, []);
    } finally {
      await close();
    }
  });

  test("Table rows: compact rows are 36 px tall in every space's tables, comfortable ones 44 (§3.6, D290)", async () => {
    const { page, close } = await fresh();
    try {
      const rowHeight = async () => {
        await page.locator(".table td").first().waitFor({ timeout: 5000 });
        return page.evaluate(() => getComputedStyle(document.querySelector(".table td") as Element).height);
      };
      await openFromRail(page, "lanterns", "demo.keepers");
      assert.equal(await rowHeight(), "36px");  // compact unless the player says otherwise (D419)
      await openFromRail(page, "graceui", "graceui.menu");
      await page.locator("[data-row='setting:ui.menu.table_rows'] [role=radio]", { hasText: "Comfortable" }).click();
      await page.waitForFunction(() => !document.documentElement.hasAttribute("data-compact-rows"));
      await openFromRail(page, "lanterns", "demo.keepers");
      assert.equal(await rowHeight(), "44px");
      await openFromRail(page, "graceui", "graceui.menu");
      await page.locator("[data-row='setting:ui.menu.table_rows'] [role=radio]", { hasText: "Compact" }).click();
      await page.waitForFunction(() => document.documentElement.hasAttribute("data-compact-rows"));
      await openFromRail(page, "lanterns", "demo.keepers");
      assert.equal(await rowHeight(), "36px");
      assert.deepEqual(await violations(page), []);
    } finally {
      await close();
    }
  });

  test("components draw their topics: tiles, a sentence, a live feed newest first, a log tail; nothing published, an empty state",
       async () => {
    const spaces = builtinSpaces();
    delete spaces[0]?.topics?.["graceui.about"];  // a topic its space has published nothing on
    const { page, close } = await fresh(spaces);
    try {
      await page.locator(".tile").first().waitFor();
      assert.deepEqual(await page.locator(".tile__value").evaluateAll((els) => els.map((e) => e.textContent)),
                       ["Steady", "62%", "14 min"]);
      assert.match((await page.locator(".sentence").textContent()) ?? "", /burns steady amber/);
      await openFromRail(page, "records", "demo.log");
      await page.locator("[role=log] .feed__row").first().waitFor();
      assert.deepEqual(await page.locator("[role=log] .feed__line").evaluateAll((els) => els.map((e) => e.textContent)),
                       ["The flame guttered in a draught, then steadied.", "The wick was trimmed.", "The lantern was lit."]);
      assert.equal(await page.locator("[data-section='journal'] .feed__row").count(), 0, "the journal starts folded");
      await unfoldAll(page);
      await page.locator("[data-section='journal'] .feed__row").first().waitFor();
      assert.equal(await page.locator("[data-section='journal'] .feed__row").count(), 2);
      await openFromRail(page, "graceui", "graceui.about");
      assert.match((await page.locator("main .empty__line").textContent()) ?? "", /Nothing to show\./);
      await openFromRail(page, "records", "demo.festival");
      assert.match((await page.locator(".statement").textContent()) ?? "", /later version strings small lights/);
      assert.equal((await page.locator("#page-title + .tag").textContent())?.trim().startsWith("Later"), true);
    } finally {
      await close();
    }
  });

  test("each page's rows in grace-view's order (the parity golden, §9.3)", async () => {
    const { page, close } = await fresh(everyPage());
    try {
      const golden = goldenLines("rows-order.txt");
      const ours: string[] = [];
      for (const p of allPages()) {
        if (p.steps.length > 0) {
          await openFlow(page, host);
          for (const step of p.steps) {
            await stepTo(page, host, step);
            await unfoldAll(page);
            const rows = await page.locator("main [data-row]").evaluateAll((els) => els.map((e) => e.getAttribute("data-row")));
            ours.push(`${p.space} ${p.page}#${step}:${rows.map((r) => ` ${r}`).join("")}`);
          }
          continue;
        }
        await openFromRail(page, p.category, p.page);
        if (await page.locator(".master").count() > 0) {
          // A master page's detail, its tabs among it, once its first row is chosen (D215).
          await page.locator(".master__row[aria-selected=true]").waitFor();
        }
        const tabsOf = space(p.space).pages.pages.find((one) => one.id === p.page)?.tabs ?? [];
        for (const t of tabsOf) {
          if (t.shown_with !== undefined) {
            await page.locator(`[role=tab][data-focus="tab:${t.id}"]`).waitFor();  // it comes with its topic (D432)
          }
        }
        const tabs = await page.locator("[role=tab]").count();
        for (let tab = 0; tab < Math.max(tabs, 1); ++tab) {
          if (tabs > 0) {
            await page.locator("[role=tab]").nth(tab).click();
          }
          await unfoldAll(page);
          const tabId = tabs > 0 ? "#" + ((await page.locator("[role=tab]").nth(tab).getAttribute("id"))?.split("-").pop() ?? "") : "";
          const rows = await page.locator("main [data-row]").evaluateAll((els) => els.map((e) => e.getAttribute("data-row")));
          ours.push(`${p.space} ${p.page}${tabId}:${rows.map((r) => ` ${r}`).join("")}`);
        }
      }
      assert.deepEqual(ours.map((l) => l.trimEnd()), golden.map((l) => l.trimEnd()));
    } finally {
      await close();
    }
  });

  /** Every page of both spaces walked, each tab or a flow's step: its block of the structure golden's lines. */
  async function walkEveryPage(page: PwPage, published = false): Promise<string[]> {
    const browserOnly = new Set(builtinSpaces().flatMap((s) => s.pages.pages.filter((p) => p.browser_only === true)
      .map((p) => `rail:page:${p.id}`)));  // the rail's alone (D258)
    const ours: string[] = [];
    const visits = builtinSpaces().flatMap((s) => s.pages.pages.filter((p) => p.browser_only !== true).map((p) => ({
      space: s.pages.space, page: p, tabs: (p.tabs ?? []).map((t) => t.id),
      comes: new Set((p.tabs ?? []).filter((t) => t.shown_with !== undefined).map((t) => t.id)),
    })));
    for (const v of visits) {
      const flow = v.page.flow !== undefined;
      for (let t = 0; t < Math.max(v.tabs.length, 1); ++t) {
        if (flow) {
          if (t === 0) {
            await openFlow(page, host);
          }
          await stepTo(page, host, v.tabs[t]!);
        } else {
          await openFromRail(page, v.page.category, v.page.id);
          const tab = page.locator(`[role=tab][data-focus="tab:${v.tabs[t] ?? ""}"]`);
          if (v.comes.has(v.tabs[t] ?? "")) {
            // One shown with a topic (D432): there once the space published it, for the list's first row in the demo.
            if (!published) {
              assert.equal(await tab.count(), 0);
              continue;
            }
            await tab.waitFor();
          }
          if (v.tabs.length > 0 && (await tab.count()) > 0) {
            await tab.click();
            await page.locator("[role=tab][aria-selected=true]").nth(0).waitFor();
          }
        }
        const where = `${v.space} ${v.page.id}${v.tabs.length > 0 ? `#${v.tabs[t]}` : ""}`;
        // With what the spaces published, until the page has asked for all it shows and been answered.
        ours.push(...await walkStructure(page, v.space, where, browserOnly,
                                         published ? () => host.received.length : undefined));
      }
    }
    return ours;
  }

  test("each page's structure with what its space published, as grace-view's (§9.3, U6, D336)", async () => {
    // The fixtures' topics and the demo's paged rows published, as grace_view_tests writes structure-published.txt:
    // tables' rows and their controls, master lists, editors, documents' links, reports' parts and buttons, and maps'
    // legends, each named, labelled and valued as in game.
    const { page, close } = await fresh(everyPage());
    try {
      const ours = await walkEveryPage(page, true);
      if (process.env.GRACE_STRUCTURE_DUMP) {
        writeFileSync(process.env.GRACE_STRUCTURE_DUMP, `${ours.join("\n")}\n`);  // the browser's lines, to compare
      }
      const golden = goldenLines("structure-published.txt");
      const first = ours.findIndex((line, i) => line !== golden[i]);
      assert.equal(first, -1, first < 0 ? "" : `first difference at line ${first}:\n  browser: ${ours[first]}\n` +
        `  game:    ${golden[first]}\n  (${ours.length} lines, ${golden.length} in the golden)`);
      assert.equal(ours.length, golden.length);
    } finally {
      await close();
    }
  });

  test("each page's structure and the frame as grace-view's (the structure golden, §9.3, U6, D333)", async () => {
    // Nothing published, as grace_view_tests writes it: every page of both spaces, each tab or a flow's step, its frame
    // and its elements, each element's state as it first showed, every section and Advanced then opened one by one.
    const { page, close } = await fresh(everyPage().map((s) => ({ ...s, topics: {}, paged: {} })));
    try {
      assert.deepEqual(await walkEveryPage(page), goldenLines("structure.txt"));
    } finally {
      await close();
    }
  });

  test("the keyboard map: / and Ctrl+F, Q and E, Page Up and Page Down, Esc; Tab from the rail to the top bar to the page", async () => {
    const { page, close } = await fresh();
    try {
      const active = () => page.evaluate(() => {
        const el = document.activeElement;
        return el ? (el.id || el.getAttribute("data-rail") || el.getAttribute("role") || el.tagName) : "";
      });
      await page.locator("#page-title").focus();
      await page.keyboard.press("/");
      assert.equal(await active(), "search");
      await page.keyboard.press("Escape");
      await page.locator("[data-rail='page:demo.overview']").focus();
      await page.keyboard.press("Control+f");
      assert.equal(await active(), "search");
      // The rail as a tree: ↓ to the next page, Enter opens it.
      await page.locator("[data-rail='page:demo.overview']").focus();
      await page.keyboard.press("ArrowDown");
      assert.equal(await active(), "page:demo.behaviour");
      await page.keyboard.press("Enter");
      await page.locator("main[data-page='demo.behaviour']").waitFor();
      await page.waitForFunction(() => document.activeElement?.id === "page-title");
      await page.keyboard.press("e");
      await page.waitForFunction(() => document.activeElement?.getAttribute("role") === "tab");
      assert.equal((await page.locator("[role=tab][aria-selected=true]").textContent())?.trim(), "Timing");
      await page.keyboard.press("q");
      assert.equal((await page.locator("[role=tab][aria-selected=true]").textContent())?.trim(), "Light");
      await page.keyboard.press("PageDown");
      await page.locator("main[data-page='demo.keepers']").waitFor();
      await page.keyboard.press("PageUp");
      await page.locator("main[data-page='demo.behaviour']").waitFor();
      // The help dialog: opened from its mark, closed by Esc, focus back on the mark.
      await page.locator(".help-mark").focus();
      await page.keyboard.press("Enter");
      await page.locator("dialog[open]").waitFor();
      assert.equal(await page.locator("dialog[open] .steps li").count(), 3);
      await page.keyboard.press("Escape");
      await page.waitForFunction(() => document.querySelector("dialog[open]") === null);
      assert.equal(await page.evaluate(() => document.activeElement?.classList.contains("help-mark")), true);
      // Tab order follows the visual order, from the page's start: the rail, then the top bar, then the page.
      await page.goto(host.origin + "/");
      await page.locator("main.page h1").waitFor();
      const regions: string[] = [];
      for (let i = 0; i < 14; ++i) {
        await page.keyboard.press("Tab");
        regions.push(await page.evaluate(() => {
          const el = document.activeElement;
          return el?.closest(".rail") ? "rail" : el?.closest(".topbar") ? "top" : el?.closest("main") ? "page" : "other";
        }));
      }
      const order = regions.filter((r, i) => i === 0 || r !== regions[i - 1]);
      assert.deepEqual(order.slice(0, 3), ["rail", "top", "page"], regions.join(" "));
    } finally {
      await close();
    }
  });

  test("search: a result opens its row's home, on its tab, behind Advanced if it must, focused and tinted", async () => {
    const { page, close } = await fresh();
    try {
      await page.keyboard.press("/");
      await page.keyboard.type("sundial");
      await page.locator("#search-results [role=option]").first().waitFor();
      assert.match((await page.locator("#search-results .result__crumbs").first().textContent()) ?? "",
                   /Lanterns › Behaviour › Only at night/);
      await page.keyboard.press("Enter");
      await page.locator("main[data-page='demo.behaviour']").waitFor();
      assert.equal((await page.locator("[role=tab][aria-selected=true]").textContent())?.trim(), "Timing");
      await page.waitForFunction(() => document.activeElement?.closest("[data-row='setting:lantern.night_only']") !== null);
      assert.equal(await page.locator("[data-row='setting:lantern.night_only'].row--found").count(), 1);
      // A shortcut opens its setting's home with the row focused.
      await openFromRail(page, "lanterns", "demo.overview");
      await page.locator("[data-row='shortcut:lantern.brightness'] .lives-in").click();
      await page.locator("main[data-page='demo.behaviour']").waitFor();
      await page.waitForFunction(() => document.activeElement?.closest("[data-row='setting:lantern.brightness']") !== null);
    } finally {
      await close();
    }
  });

  test("a destructive action needs its confirmation; Cancel sends nothing", async () => {
    const { page, close } = await fresh();
    try {
      await openFromRail(page, "graceui", "graceui.browser");
      const sent = () => host.received.filter((f) => f.t === "cmd" && f.name === "dashboard.disconnect");
      await page.locator("[data-action='disconnect']").click();
      await page.locator("dialog[open]").waitFor();
      assert.match((await page.locator("dialog[open] .prose").textContent()) ?? "", /must load the page again/);
      await page.waitForTimeout(100);
      assert.equal(sent().length, 0);
      await page.locator("dialog[open] .button--secondary").click();
      await page.waitForTimeout(100);
      assert.equal(sent().length, 0);
      await page.locator("[data-action='disconnect']").click();
      await page.locator("dialog[open] [data-confirm='disconnect']").click();
      await page.waitForFunction(() => document.querySelector("dialog[open]") === null);
      for (let i = 0; i < 20 && sent().length === 0; ++i) {
        await page.waitForTimeout(50);
      }
      assert.equal(sent().length, 1);
      assert.deepEqual(sent()[0]?.args, { confirm: true });  // its confirmation, which the server requires (D173)
    } finally {
      await close();
    }
  });

  test("a table's switch shows what the space published and sends its command; a refusal shows its reason (D181)",
       async () => {
    const { page, close } = await fresh();
    try {
      await openFromRail(page, "graceui", "graceui.mods");
      const tide = page.locator("[role=switch][aria-label='Notices: Tide Charts']");
      const camp = page.locator("[role=switch][aria-label='Notices: Quiet Camp']");
      assert.equal(await tide.getAttribute("aria-checked"), "true");
      assert.equal(await camp.getAttribute("aria-checked"), "false");
      assert.match((await camp.locator("xpath=..").textContent()) ?? "", /Quiet/);
      const sent = () => host.received.filter((f) => f.t === "cmd" && f.name === "mods.notices");
      await tide.click();
      for (let i = 0; i < 20 && sent().length === 0; ++i) {
        await page.waitForTimeout(50);
      }
      assert.equal(sent().length, 1);
      assert.deepEqual(sent()[0]?.args, { id: "tide-charts", on: false });
      await page.waitForTimeout(100);
      // Accepted, but the space published nothing new: the switch is never flipped by the view (invariant 1).
      assert.equal(await tide.getAttribute("aria-checked"), "true");
      assert.equal(await page.locator(".table__notice").count(), 0);
      host.refuse.set("mods.notices", "not_now");
      await camp.press("ArrowRight");
      await page.locator(".table__notice[role=alert]").waitFor();
      assert.match((await page.locator(".table__notice").textContent()) ?? "", /Not possible right now/);
      assert.deepEqual(sent()[1]?.args, { id: "quiet-camp", on: true });
    } finally {
      host.refuse.delete("mods.notices");
      await close();
    }
  });

  test("G37 in the browser: a row's key captured, a taken one asked about then moved, a chord from two pickers; the " +
       "menu's row takes no actions (D208, D209)", async () => {
    const { page, close } = await fresh();
    try {
      await openFromRail(page, "graceui", "graceui.hotkeys");
      const rows = page.locator("main table.table tbody tr");
      assert.equal(await rows.nth(0).locator("[data-row-action]").count(), 0, "the menu's own row: no id, no actions");
      const sent = () => host.received.filter((f) => f.t === "cmd" && f.name === "hotkeys.key");
      // A free key: sent with the row's id, and nothing asked.
      await rows.nth(2).locator("[data-row-action='key']").click();
      const field = page.locator("dialog.modal[open] [data-capture='key']");
      await field.waitFor();
      assert.match((await page.locator("dialog.modal[open] .modal__title").textContent()) ?? "",
                   /Change key: Tide Charts, Show the tide table/);
      await field.press("F9");
      for (let i = 0; i < 20 && sent().length === 0; ++i) {
        await page.waitForTimeout(50);
      }
      assert.deepEqual(sent()[0]?.args, { id: "tide-charts/tide-table", value: "F9" });
      await page.waitForFunction(() => document.querySelector("dialog.modal[open]") === null);
      // A key another row has: the space's question, then the same again with its confirmation.
      await rows.nth(2).locator("[data-row-action='key']").click();
      await field.waitFor();
      await field.press("Control+T");  // its own key: nothing to ask
      await page.waitForFunction(() => document.querySelector("dialog.modal[open]") === null);
      await rows.nth(2).locator("[data-row-action='key']").click();
      await field.waitFor();
      await field.press("T");
      const yes = page.locator("dialog.modal[open] [data-capture-yes]");
      await yes.waitFor();
      assert.match((await page.locator("dialog.modal[open] [data-said]").textContent()) ?? "",
                   /T is Demo space's Trim the wick\. Use it here/);
      assert.equal(await field.textContent(), "T");
      assert.equal(await page.evaluate(() => document.activeElement?.hasAttribute("data-capture-yes")), true);
      await yes.click();
      for (let i = 0; i < 20 && sent().length < 4; ++i) {
        await page.waitForTimeout(50);
      }
      assert.deepEqual(sent()[1]?.args, { id: "tide-charts/tide-table", value: "Ctrl+T" });
      assert.deepEqual(sent()[2]?.args, { id: "tide-charts/tide-table", value: "T" });
      assert.deepEqual(sent()[3]?.args, { id: "tide-charts/tide-table", value: "T", confirm: true });
      await page.waitForFunction(() => document.querySelector("dialog.modal[open]") === null);
      // A key refused is told in the window, which waits for another (D531).
      host.refuse.set("hotkeys.key", "not_now");
      await rows.nth(2).locator("[data-row-action='key']").click();
      await field.waitFor();
      await field.press("F8");
      await page.locator("dialog.modal[open] .row__refusal[data-said]").waitFor();
      assert.deepEqual(await accessibilityProblems(page), []);
      host.refuse.delete("hotkeys.key");
      await page.keyboard.press("F7");  // the field has the keys again
      await page.waitForFunction(() => document.querySelector("dialog.modal[open]") === null);
      assert.deepEqual(sent().slice(4).map((f) => (f.args as { value: string }).value), ["F8", "F7"]);
      // A pad chord from two pickers; the same button twice is refused in words; no pad chord sends 0.
      const chords = () => host.received.filter((f) => f.t === "cmd" && f.name === "hotkeys.chord");
      await rows.nth(3).locator("[data-row-action='chord']").click();
      await page.locator("dialog.modal[open] [data-capture='anchor']").waitFor();
      await page.locator("dialog.modal[open] [data-capture='anchor']").selectOption("12");
      await page.locator("dialog.modal[open] [data-capture-use]").click();
      await page.locator("dialog.modal[open] .row__note[role=status]").waitFor();
      assert.equal(chords().length, 0);
      await page.locator("dialog.modal[open] [data-capture='anchor']").selectOption("1");
      await page.locator("dialog.modal[open] [data-capture-use]").click();
      for (let i = 0; i < 20 && chords().length === 0; ++i) {
        await page.waitForTimeout(50);
      }
      assert.deepEqual(chords()[0]?.args, { id: "quiet-camp/pitch-tent", value: 0x0002 * 0x10000 + 0x0020 });
      await rows.nth(3).locator("[data-row-action='chord']").click();
      await page.locator("dialog.modal[open] [data-capture-none]").click();
      for (let i = 0; i < 20 && chords().length < 2; ++i) {
        await page.waitForTimeout(50);
      }
      assert.deepEqual(chords()[1]?.args, { id: "quiet-camp/pitch-tent", value: 0 });
    } finally {
      await close();
    }
  });

  test("master and detail in the browser: the first row chosen, its member watched and drawn, ↓ the next, Enter into " +
       "the detail, no key in the address (D215)", async () => {
    const { page, close } = await fresh();
    const subs = () => host.received.filter((f) => f.t === "sub" && typeof f.topic === "string" &&
                                                   f.topic.startsWith("lantern.lamp/")).map((f) => f.topic);
    const unsubs = () => host.received.filter((f) => f.t === "unsub" && typeof f.topic === "string" &&
                                                     f.topic.startsWith("lantern.lamp/")).map((f) => f.topic);
    try {
      await openFromRail(page, "records", "demo.lamps");
      await page.locator(".master__row[aria-selected=true]").waitFor();
      assert.equal(await page.locator(".master__row").count(), 3);
      assert.equal(await page.locator(".master__row[aria-selected=true]").getAttribute("data-key"), "harbour-mouth");
      await page.locator(".tile__value", { hasText: "Tall" }).waitFor();
      assert.deepEqual(subs(), ["lantern.lamp/harbour-mouth"]);
      // ↓ chooses the next row: its member watched, the last one let go, its tiles drawn.
      await page.locator(".master__row[aria-selected=true]").focus();
      await page.keyboard.press("ArrowDown");
      await page.locator(".master__row[data-key='fish-steps'][aria-selected=true]").waitFor();
      await page.locator(".tile__value", { hasText: "Low" }).waitFor();
      for (let i = 0; i < 20 && unsubs().length === 0; ++i) {
        await page.waitForTimeout(50);
      }
      assert.deepEqual(subs(), ["lantern.lamp/harbour-mouth", "lantern.lamp/fish-steps"]);
      assert.deepEqual(unsubs(), ["lantern.lamp/harbour-mouth"]);
      // Enter goes into the detail; nothing of the row's key is in the address or the title.
      await page.keyboard.press("Enter");
      const inDetail = await page.evaluate(() => document.getElementById(document.activeElement?.closest(".detail")?.id ?? "") !== null);
      assert.equal(inDetail, true);
      const where = await page.evaluate(() => location.href + " " + document.title);
      assert.equal(where.includes("fish-steps"), false);
      // The Notes tab draws the same member's sentence.
      await page.getByRole("tab", { name: "Notes", exact: true }).click();
      await page.locator(".sentence", { hasText: "trimmed short on purpose" }).waitFor();
    } finally {
      await close();
    }
  });

  test("a long list in the browser scrolls in a frame of its own beside its detail, which stays in sight; another " +
       "row's detail is read from its top (D382)", async () => {
    const spaces = builtinSpaces();
    const demo = spaces.find((s) => s.pages.space === "demo")!;
    demo.topics = { ...demo.topics, "lantern.lamps": {
      columns: [{ id: "name", label: "Lamp" }, { id: "place", label: "Where" }],
      rows: Array.from({ length: 500 }, (_, i) => ({ id: `lamp-${i}`, name: `Lamp ${i}`, place: "The wall" })),
    } };
    const { page, close } = await fresh(spaces, { width: 1280, height: 600 });
    const at = (selector: string) => page.evaluate((s) => {
      const r = document.querySelector(s)!.getBoundingClientRect();
      return { top: r.top, bottom: r.bottom };
    }, selector);
    try {
      await openFromRail(page, "records", "demo.lamps");
      await page.locator(".master__row[aria-selected=true]").waitFor();
      assert.equal(await page.locator(".master__row").count(), 500);
      assert.ok(await page.evaluate(() => document.documentElement.scrollHeight) < 1200, "the page isn't as long as its list");
      // End: the last row in sight, the page and the detail where they were.
      await page.locator(".master__row[aria-selected=true]").focus();
      const detail = (await at(".detail")).top;
      await page.keyboard.press("End");
      await page.locator(".master__row[data-key='lamp-499'][aria-selected=true]").waitFor();
      const frame = await at(".master__list");
      const last = await at(".master__row[data-key='lamp-499']");
      assert.ok(last.top >= frame.top - 1 && last.bottom <= frame.bottom + 1, "the last row is in its frame");
      assert.equal((await at(".detail")).top, detail);
      assert.equal(await page.evaluate(() => scrollY), 0);
      // The page scrolled down its detail: the list still beside it, and another row's detail read from its top.
      await page.evaluate(() => {
        (document.querySelector(".detail") as HTMLElement).style.minHeight = "2000px";
        scrollTo(0, 900);
      });
      assert.ok((await at(".detail")).top < 0);
      const kept = await at(".master__row[data-key='lamp-498']");
      assert.ok(kept.top > 0 && kept.bottom < 600, "the list is in sight still");
      await page.locator(".master__row[data-key='lamp-498']").click();
      await page.locator(".master__row[data-key='lamp-498'][aria-selected=true]").waitFor();
      assert.ok((await at(".detail")).top >= 0, "its detail from its top");
      assert.ok(Math.abs((await at(".master__row[data-key='lamp-498']")).top - kept.top) <= 1, "the list hasn't moved");
      // The page left and opened again: the row chosen last, in its frame.
      await openFromRail(page, "records", "demo.log");
      await openFromRail(page, "records", "demo.lamps");
      await page.locator(".master__row[data-key='lamp-498'][aria-selected=true]").waitFor();
      const again = await at(".master__row[data-key='lamp-498']");
      const held = await at(".master__list");
      assert.ok(again.top >= held.top - 1 && again.bottom <= held.bottom + 1, "the chosen row is in sight");
    } finally {
      await close();
    }
  });

  test("a table's column labels stay at the window's top while its rows go by, and what takes focus in a row comes in " +
       "sight below them (D384)", async () => {
    const spaces = builtinSpaces();
    const demo = spaces.find((s) => s.pages.space === "demo")!;
    const keepers = (demo.topics ?? {})["lantern.keepers"] as { rows: { [key: string]: unknown }[] };
    demo.topics = { ...demo.topics, "lantern.keepers": { ...keepers, rows: Array.from({ length: 80 }, (_, i) => (
      { ...keepers.rows[0], id: `k${i}`, name: `Keeper ${i}` })) } as never };
    const { page, close } = await fresh(spaces, { width: 1280, height: 600 });
    try {
      await openFromRail(page, "lanterns", "demo.keepers");
      const table = page.locator(".table").first();
      await table.locator("tbody tr").nth(79).waitFor();
      await page.evaluate(() => {
        const row = document.querySelectorAll(".table tbody tr")[60] as HTMLElement;
        scrollTo(0, row.getBoundingClientRect().top + scrollY);
      });
      const head = await table.locator("thead th").first().boundingBox();
      assert.ok(head !== null && Math.abs(head.y) <= 1, "the labels are at the window's top");
      assert.equal(await page.evaluate(() => document.elementFromPoint(400, 10)?.tagName), "TH", "over the rows");
      // Focus going up along the rows' buttons: each comes in sight below the labels.
      await table.locator("tbody tr").nth(62).locator("button").first().focus();
      for (let i = 0; i < 12; ++i) {
        await page.keyboard.press("Shift+Tab");
        const at = await page.evaluate(() => {
          const r = document.activeElement!.getBoundingClientRect();
          return { top: r.top, bottom: r.bottom, row: document.activeElement!.closest("tbody") !== null };
        });
        assert.ok(at.row && at.top >= head.height && at.bottom <= 600, `focus in sight: ${JSON.stringify(at)}`);
      }
    } finally {
      await close();
    }
  });

  test("an editor's document with no fields is its words alone in the browser: no buttons and no draft (D385)", async () => {
    const { page, close } = await fresh();
    try {
      await openFromRail(page, "records", "demo.lamps");
      await page.locator(".master__row[aria-selected=true]").waitFor();
      await page.locator("[role=tab]", { hasText: "Your notes" }).click();
      const editor = page.locator(".editor[data-editor='lantern.note/harbour-mouth']");
      await editor.locator("[data-editor-part=save]").waitFor();
      host.push("demo", "lantern.note/harbour-mouth", {
        target: "harbour-mouth", rev: 9, fields: [],
        state: { word: "No notes here", tone: "mute", line: "This lamp is the harbour's own." },
      });
      await editor.locator(".editor__state-line", { hasText: "This lamp is the harbour's own." }).waitFor();
      assert.equal(await editor.locator(".editor__state").textContent().then((s) => s?.trim()), "No notes here");
      assert.equal(await editor.locator("button, input, textarea, select").count(), 0);
    } finally {
      await close();
    }
  });

  test("a locked choice says why under its name, beside its control (D452)", async () => {
    const { page, close } = await fresh(undefined, { width: 1280, height: 900 });
    try {
      await openFromRail(page, "records", "demo.lamps");
      await page.locator(".master__row[aria-selected=true]").waitFor();
      await page.locator("[role=tab]", { hasText: "Your notes" }).click();
      host.push("demo", "lantern.note/harbour-mouth", {
        target: "harbour-mouth", rev: 9, fields: [{ id: "bell", label: "Rings the bell", kind: "choice", nullable: true,
          value: "on", reference: "Off", reference_label: "As shipped", locked: "the bell waits for spring.",
          choices: [{ value: "on", label: "On" }, { value: "off", label: "Off" }] }],
      } as never);
      const field = page.locator(".editor__field[data-field=bell]");
      await field.waitFor();
      assert.deepEqual(await field.locator(".editor__words > p").allTextContents(),
                       ["Locked: the bell waits for spring.", "As shipped: Off"]);
      const [words, control] = [await field.locator(".editor__words").boundingBox(), await field.locator("select").boundingBox()];
      assert.ok(words !== null && control !== null && control.x >= words.x + words.width &&
                control.y >= words.y && control.y + control.height <= words.y + words.height, JSON.stringify([words, control]));
      assert.deepEqual(await accessibilityProblems(page), []);
    } finally {
      await close();
    }
  });

  test("the editor in the browser: fields drawn, an edit Unsaved and kept per row, check's messages under their " +
       "fields, a save, a draft's Use this, prose one paragraph (D217)", async () => {
    const { page, close } = await fresh();
    const cmds = (name: string) => host.received.filter((f) => f.t === "cmd" && f.name === name);
    try {
      await openFromRail(page, "records", "demo.lamps");
      await page.locator(".master__row[aria-selected=true]").waitFor();
      await page.locator("[role=tab]", { hasText: "Your notes" }).click();
      const editor = page.locator(".editor[data-editor='lantern.note/harbour-mouth']");
      await editor.waitFor();
      const brief = editor.locator(".editor__field[data-field=brief] input");
      assert.equal(await brief.inputValue(), "Mouth lamp");
      assert.equal(await editor.locator(".editor__field[data-field='public.summary'] .editor__count").textContent(),
                   "19 / 35 words");
      assert.equal(await editor.locator(".editor__field[data-field=sayings] .editor__item").count(), 3);
      assert.equal(await editor.locator(".editor__field[data-field=sayings] .editor__locked").textContent(),
                   "Locked: Written by hand: change it in the file.");
      await editor.locator(".editor__field[data-field=oil] option", { hasText: "Olive oil" }).waitFor({ state: "attached" });
      assert.equal(await editor.locator(".editor__field[data-field=met] .editor__shown").textContent(),
                   "Harbour mouth, on the first evening");
      // An edit: Unsaved, its count live, held to its 24 characters.
      await brief.fill("Mouth lamp of the harbour wall, the far one");
      assert.equal(await brief.inputValue(), "Mouth lamp of the harbou");
      await editor.locator(".editor__head .editor__unsaved", { hasText: "Unsaved changes" }).waitFor();
      // Prose is one paragraph: Enter types nothing, a pasted line break is a space.
      const summary = editor.locator(".editor__field[data-field='public.summary'] textarea");
      await summary.focus();
      await page.keyboard.press("End");
      await page.keyboard.press("Enter");
      await page.keyboard.type(" Green.");
      assert.equal((await summary.inputValue()).includes("\n"), false);
      // The edit is kept per row: another lamp, then back.
      await page.locator(".master__row[data-key='fish-steps']").click();
      await page.locator(".editor[data-editor='lantern.note/fish-steps']").waitFor();
      await page.locator(".editor__why", { hasText: "The drafter is resting" }).waitFor();
      await page.locator(".master__row[data-key='harbour-mouth']").click();
      await editor.waitFor();
      assert.equal(await brief.inputValue(), "Mouth lamp of the harbou");
      // Check: the space's messages under their fields, in its words.
      await editor.locator("[data-editor-part=check]").click();
      await editor.locator(".editor__top, .editor__message").first().waitFor();
      assert.equal(cmds("note.check").length, 1);
      assert.equal((cmds("note.check")[0]?.args as { rev: number }).rev, 1);
      // Save: sent with its revision; the space publishes it again, and Unsaved goes.
      await editor.locator("[data-editor-part=save]").click();
      await editor.locator(".editor__state", { hasText: "Saved" }).waitFor();
      for (let i = 0; i < 20 && await editor.locator(".editor__head .editor__unsaved").count() > 0; ++i) {
        await page.waitForTimeout(50);
      }
      assert.equal(await editor.locator(".editor__head .editor__unsaved").count(), 0);
      assert.equal(await brief.inputValue(), "Mouth lamp of the harbou");
      const saved = cmds("note.save")[0]?.args as { rev: number; doc: { [k: string]: unknown } };
      assert.equal(saved.rev, 1);
      assert.equal("met" in saved.doc, false);
      // A draft: the notes sent, its proposal beside the field; Use this makes it an unsaved edit.
      await editor.locator(".editor__draft textarea").fill("tall and green");
      await editor.locator("[data-editor-part=draft]").click();
      await editor.locator("[data-proposal=brief]").waitFor();
      assert.equal(await editor.locator("[data-proposal=brief] .editor__proposal-words").textContent(), "tall and green");
      await editor.locator("[data-use=brief]").click();
      assert.equal(await brief.inputValue(), "tall and green");
      await editor.locator(".editor__head .editor__unsaved").waitFor();
      assert.equal(await editor.locator("[data-proposal=brief]").count(), 0);
      await editor.locator("[data-keep='public.summary']").click();
      assert.equal(await editor.locator(".editor__proposal").count(), 0);
      // A save whose answer names another row (D218): the list chooses it, and Save keeps focus once its note comes.
      host.bodies.set("note.save", { chosen: "old-crane" });
      await editor.locator("[data-editor-part=save]").click();
      await page.locator(".master__row[data-key='old-crane'][aria-selected=true]").waitFor();
      await page.locator(".editor[data-editor='lantern.note/old-crane']").waitFor();
      for (let i = 0; i < 20 && await page.evaluate(() => document.activeElement?.getAttribute("data-editor-part")) !== "save"; ++i) {
        await page.waitForTimeout(50);
      }
      assert.equal(await page.evaluate(() => document.activeElement?.closest(".editor")?.getAttribute("data-editor")),
                   "lantern.note/old-crane");
      host.bodies.delete("note.save");
    } finally {
      await close();
    }
  });

  test("proposal 0007 in the browser: a row's action asks first, a row's secret is sent once and kept nowhere, a " +
       "form sends its fields, a picker offers the space's choices (D192 to D195)", async () => {
    const { page, close } = await fresh();
    const named = (name: string) => () => host.received.filter((f) => f.t === "cmd" && f.name === name);
    const settle = async (got: () => unknown[], n: number) => {
      for (let i = 0; i < 40 && got().length < n; ++i) {
        await page.waitForTimeout(50);
      }
    };
    try {
      await openFromRail(page, "demo", "demo.keepers");
      // A row action: a destructive one opens the confirmation; Cancel sends nothing; its button sends the row's key.
      const dismiss = named("keepers.dismiss");
      const first = page.locator("[data-row-action='dismiss']").first();
      assert.equal(await first.getAttribute("aria-label"), "Dismiss: Orla Venn");
      await first.click();
      await page.locator("dialog[open]").waitFor();
      assert.match((await page.locator("dialog[open] .prose").textContent()) ?? "", /leaves the roster/);
      await page.locator("dialog[open] .button--secondary").click();
      await page.waitForTimeout(100);
      assert.equal(dismiss().length, 0);
      await first.click();
      await page.locator("dialog[open] [data-confirm='dismiss']").click();
      await settle(dismiss, 1);
      assert.deepEqual(dismiss()[0]?.args, { id: "k1", confirm: true });
      // A row secret: its status in words, the value sent once, the field cleared, nothing kept (invariant 5).
      const ward = named("keepers.ward");
      const cells = page.locator(".table__secret");
      assert.match((await cells.nth(0).textContent()) ?? "", /Set/);
      assert.match((await cells.nth(1).textContent()) ?? "", /Missing/);
      assert.match((await cells.nth(2).textContent()) ?? "", /Not needed/);  // a row that needs none (D197)
      assert.equal(await cells.nth(2).locator("input").count(), 0);
      const field = cells.nth(1).locator("input");
      await field.fill("an-invented-word");
      await field.press("Enter");
      await settle(ward, 1);
      assert.deepEqual(ward()[0]?.args, { id: "k2", value: "an-invented-word" });
      assert.equal(await field.inputValue(), "");
      assert.equal((await page.content()).includes("an-invented-word"), false);
      const stored = await page.evaluate(() => JSON.stringify({ ...localStorage }) + JSON.stringify({ ...sessionStorage }));
      assert.equal(stored.includes("an-invented-word"), false);
      // A form: its fields sent together, cleared once accepted; a refusal's words under it, the fields kept.
      const hire = named("keepers.hire");
      const inputs = page.locator(".form input");
      await inputs.nth(0).fill("Wren Halloway");
      await inputs.nth(1).fill("South jetty");
      // Its prose field (D251): several lines in a textarea, sent with the rest.
      await page.locator(".form textarea[data-prose]").fill("Knows the tide.\nSteady in wind.");
      await page.locator("[data-form='keepers.hire']").click();
      await settle(hire, 1);
      assert.deepEqual(hire()[0]?.args, { name: "Wren Halloway", post: "South jetty",
                                          notes: "Knows the tide.\nSteady in wind." });
      await page.waitForFunction(() => (document.querySelector<HTMLInputElement>(".form input")?.value ?? "x") === "");
      host.refuse.set("keepers.hire", "invalid_value");
      await inputs.nth(0).fill("Wren Halloway");
      await page.locator("[data-form='keepers.hire']").click();
      await page.locator(".form .row__refusal[role=alert]").waitFor();
      assert.equal(await inputs.nth(0).inputValue(), "Wren Halloway");
      // A picker: the space's choices, its value one of them; a choice sends settings.set.
      const picker = page.locator("[data-row='setting:lantern.oil_kind'] select.picker");
      assert.deepEqual(await picker.locator("option").allTextContents(), ["Rapeseed oil", "Olive oil", "Tallow"]);
      assert.equal(await picker.inputValue(), "rapeseed");
      await picker.selectOption("olive");
      const set = () => host.received.filter((f) => f.t === "cmd" && f.name === "settings.set" &&
                                                (f.args as { key?: string } | undefined)?.key === "lantern.oil_kind");
      await settle(set, 1);
      assert.deepEqual(set()[0]?.args, { key: "lantern.oil_kind", value: "olive" });
      assert.deepEqual(await violations(page), []);
    } finally {
      host.refuse.delete("keepers.hire");
      await close();
    }
  });

  test("an upload in the browser: a roster file chosen or dropped is sent once with its ticket, its bytes and hash " +
       "checked, its name never sent; a wrong kind, the space's refusal and a paired device in words (G28)", async () => {
    const { page, problems, close } = await fresh();
    const frames = () => host.received.filter((f) => f.t === "upload");
    const posts = () => host.requests.filter((r) => r === "POST /upload");
    const settle = async (got: () => unknown[], n: number) => {
      for (let i = 0; i < 60 && got().length < n; ++i) {
        await page.waitForTimeout(50);
      }
    };
    const shows = (selector: string, words: string) => page.waitForFunction(
      (a: { selector: string; words: string }) => (document.querySelector(a.selector)?.textContent ?? "").includes(a.words),
      { selector, words }, { timeout: 5000 });
    const zoneOf = "[data-upload='keepers.import']";
    const roster = Buffer.from("[[keeper]]\nname = \"Maren Holt\"\n\n[[keeper]]\nname = \"Tobin Reed\"\n", "utf8");
    try {
      await openFromRail(page, "demo", "demo.keepers");
      const zone = page.locator(zoneOf);
      await zone.waitFor();
      assert.match((await zone.locator(".upload__hint").textContent()) ?? "", /Drop a \.toml or \.txt file here/);
      assert.equal(await zone.locator("button").textContent(), "Add a roster file");
      // Chosen with its button's input: one upload frame, its ticket, one POST, the space's answer in words.
      await zone.locator("input[type=file]").setInputFiles({ name: "harbour-roster.toml", mimeType: "text/plain",
                                                              buffer: roster });
      await shows(`${zoneOf} .upload__status`, "Accepted");
      assert.equal(await zone.locator(".upload__status").textContent(), "Accepted: harbour-roster.toml.");
      assert.equal(frames().length, 1);
      const sent = frames()[0];
      assert.equal(sent?.size, roster.length);
      assert.equal(sent?.sha256, createHash("sha256").update(roster).digest("hex"));
      assert.deepEqual(sent?.args, {});
      assert.deepEqual(host.uploads.map((u) => [u.name, u.bytes.equals(roster)]), [["keepers.import", true]]);
      assert.equal(posts().length, 1);
      assert.ok(!JSON.stringify(host.received).includes("harbour-roster"), "the file's name stays in the page");
      // A wrong kind is refused here, before anything is sent.
      await zone.locator("input[type=file]").setInputFiles({ name: "harbour.png", mimeType: "image/png",
                                                              buffer: Buffer.from([1, 2, 3]) });
      await shows(`${zoneOf} .row__refusal`, "Choose a .toml or .txt file.");
      assert.equal(frames().length, 1);
      // Dropped on the zone: the space's own refusal in its words (no keeper in it).
      await page.evaluate((selector: string) => {
        const target = document.querySelector(selector);
        const data = new DataTransfer();
        data.items.add(new File(["# nothing here\n"], "empty-roster.txt", { type: "text/plain" }));
        target?.dispatchEvent(new DragEvent("dragover", { dataTransfer: data, bubbles: true, cancelable: true }));
        target?.dispatchEvent(new DragEvent("drop", { dataTransfer: data, bubbles: true, cancelable: true }));
      }, zoneOf);
      await shows(`${zoneOf} .row__refusal`, "No keeper in that file.");
      assert.equal(frames().length, 2);
      assert.equal(host.uploads.length, 2);
      // Refused by the space before its ticket: nothing is posted.
      host.refuse.set("keepers.import", "not_now");
      await zone.locator("input[type=file]").setInputFiles({ name: "harbour-roster.toml", mimeType: "text/plain",
                                                              buffer: roster });
      await settle(frames, 3);
      await shows(`${zoneOf} .row__refusal`, "Not possible right now.");
      assert.equal(posts().length, 2);
      assert.equal(host.uploads.length, 2);
      assert.deepEqual(problems, []);
      assert.deepEqual(await violations(page), []);
    } finally {
      await close();
    }
    // A paired device is told where to add the file, and offered nothing to send.
    host = await startHost(DIST, builtinSpaces());
    host.setView("device");
    const device = await openPage(browser, host);
    try {
      await openFromRail(device.page, "demo", "demo.keepers");
      const zone = device.page.locator(zoneOf);
      await zone.waitFor();
      assert.match((await zone.textContent()) ?? "", /only on the PC the game runs on/);
      assert.equal(await zone.locator("input, button").count(), 0);
    } finally {
      await device.close();
      await host.close();
    }
  });

  test("a file a space gives is saved by the browser under its name, its action reading Working while it is made; one " +
       "let go before it was fetched, in words (D464, D466)", async () => {
    const { page, problems, close } = await fresh();
    const asked = () => host.received.filter((f) => f.t === "cmd" && f.name === "keepers.roster");
    const fetched = () => host.requests.filter((r) => r === "GET /file");
    const button = page.locator("[data-section-action='roster']");
    try {
      await openFromRail(page, "demo", "demo.keepers");
      await button.waitFor();
      assert.equal(await button.textContent(), "Save the roster");
      // At work: the button says so, and another press sends nothing.
      let done = () => {};
      host.working.set("keepers.roster", new Promise<void>((resolve) => {
        done = resolve;
      }));
      await button.click();
      await page.waitForFunction(() => document.querySelector("[data-section-action='roster']")?.textContent === "Working…");
      assert.equal(await button.getAttribute("aria-busy"), "true");
      assert.equal(await button.getAttribute("aria-disabled"), "true");
      await button.click({ force: true });
      assert.equal(asked().length, 1);
      const saved = page.waitForEvent("download");
      done();
      const download = await saved;
      assert.equal(download.suggestedFilename(), "demo-keepers-roster.txt");
      assert.equal(await readFile(await download.path(), "utf8"), "Ada Wickward, the north wall\n");
      await page.waitForFunction(() => document.querySelector("[data-section-action='roster']")?.textContent === "Save the roster");
      assert.equal(await button.getAttribute("aria-busy"), null);
      assert.equal(asked().length, 1);
      assert.equal(fetched().length, 1);
      assert.equal(await page.locator("[data-section='roster_file'] .row__refusal").count(), 0);
      // Let go before it was fetched: the page says so, and the browser saves nothing.
      host.working.delete("keepers.roster");
      host.keepsFiles = false;
      await button.click();
      const refusal = page.locator("[data-section='roster_file'] .row__refusal");
      await refusal.waitFor();
      assert.match((await refusal.textContent()) ?? "", /The file did not arrive\. Try again\./);
      host.keepsFiles = true;
      assert.deepEqual(problems.filter((p) => !p.includes("403")), []);  // the browser's own line for the refused fetch
      assert.deepEqual(await violations(page), []);
    } finally {
      host.working.clear();
      host.keepsFiles = true;
      await close();
    }
  });

  test("proposal 0008 in the browser: a section's chip, live status and own actions, a destructive one asking " +
       "first (D202)", async () => {
    const { page, close } = await fresh();
    const named = (name: string) => () => host.received.filter((f) => f.t === "cmd" && f.name === name);
    const settle = async (got: () => unknown[], n: number) => {
      for (let i = 0; i < 40 && got().length < n; ++i) {
        await page.waitForTimeout(50);
      }
    };
    try {
      await openFromRail(page, "demo", "demo.keepers");
      const oil = page.locator("[data-section='oil']");
      assert.equal((await oil.locator(".card__chip").textContent())?.trim(), "store");
      await oil.locator(".card__status").waitFor();
      assert.match((await oil.locator(".card__status").textContent()) ?? "", /Low/);
      assert.equal(await oil.locator(".card__status .lamp__dot--ember").count(), 1);
      // Not destructive: at once, with no confirmation.
      const order = named("oil.order");
      await oil.locator("[data-section-action='order']").click();
      await settle(order, 1);
      assert.deepEqual(order()[0]?.args, {});
      // Destructive: its confirmation first; Cancel sends nothing; its button sends "confirm": true.
      const all = named("keepers.dismiss_all");
      const roster = page.locator("[data-section='roster']");
      await roster.locator("[data-section-action='dismiss_all']").click();
      await page.locator("dialog[open]").waitFor();
      assert.match((await page.locator("dialog[open] .prose").textContent()) ?? "", /Every keeper leaves/);
      await page.locator("dialog[open] .button--secondary").click();
      await page.waitForTimeout(100);
      assert.equal(all().length, 0);
      // Its button waits 1 s before it counts (D274): greyed at first, its words there at once.
      await roster.locator("[data-section-action='dismiss_all']").click();
      const confirm = page.locator("dialog[open] [data-confirm='dismiss_all']");
      await confirm.waitFor();
      assert.equal(await confirm.isDisabled(), true);
      assert.equal((await confirm.textContent())?.trim(), "Dismiss all");
      const opacity = () => confirm.evaluate((el) => getComputedStyle(el).opacity);
      assert.equal(await opacity(), "0.5");  // greyed, as in game
      await confirm.click({ force: true, timeout: 200 }).catch(() => undefined);  // too soon: nothing sent
      await page.waitForTimeout(100);
      assert.equal(all().length, 0);
      await page.waitForFunction(() => {
        const button = document.querySelector<HTMLButtonElement>("dialog[open] [data-confirm='dismiss_all']");
        return button !== null && !button.disabled;
      }, undefined, { timeout: 3000 });
      assert.equal(await opacity(), "1");
      await confirm.click();
      await settle(all, 1);
      assert.deepEqual(all()[0]?.args, { confirm: true });
      assert.deepEqual(await violations(page), []);
    } finally {
      await close();
    }
  });

  test("proposal 0006 in the browser: a block's field and empty words, a newest-first log tail, a greyed page, a " +
       "shortcut's control (D185 to D189)", async () => {
    // The demo space with the five: its overview's tiles from a member, its sentence's own empty words; its log tail
    // newest first; a space.state greying Behaviour.
    const demo = space("demo");
    const pages = JSON.parse(JSON.stringify(demo.pages)) as typeof demo.pages;
    const overview = pages.pages.find((p) => p.id === "demo.overview");
    const blocks = overview?.sections?.[0]?.blocks ?? [];
    blocks[0] = { ...blocks[0], kind: "component", props: { field: "now" } } as (typeof blocks)[number];
    blocks[1] = { ...blocks[1], kind: "component", props: { empty: "All quiet by the lantern." } } as (typeof blocks)[number];
    const log = pages.pages.find((p) => p.id === "demo.log");
    const journal = log?.sections?.[1]?.blocks?.[0];
    if (journal) {
      journal.props = { newest_first: true };
    }
    pages.topics.push({ id: "space.state", shape: "state" });
    const status = (demo.topics ?? {})["lantern.status"] as { tiles: unknown; sentence?: string };
    const data = {
      ...demo,
      pages,
      topics: {
        ...demo.topics,
        "lantern.status": { now: { tiles: status.tiles } },
        "space.state": { greyed: { "demo.behaviour": "Light the lantern first." } },
      },
    };
    const { page, close } = await fresh([space("graceui"), data]);
    try {
      await openFromRail(page, "lanterns", "demo.overview");
      await page.locator(".tile").first().waitFor();
      assert.ok((await page.locator(".tile").count()) >= 1);  // the tiles from the member `now`
      assert.match((await page.locator(".empty__line").first().textContent()) ?? "", /All quiet by the lantern\./);
      // The shortcut: its home's control and its link; Behaviour being greyed, the control is inert.
      const shortcut = page.locator("[data-row='shortcut:lantern.brightness']");
      assert.equal(await shortcut.locator("[role=slider]").count(), 1);
      assert.equal(await shortcut.locator("[role=slider]").getAttribute("aria-disabled"), "true");
      assert.equal(await shortcut.locator(".lives-in").count(), 1);
      await openFromRail(page, "lanterns", "demo.behaviour");
      assert.match((await page.locator("[data-greyed]").textContent()) ?? "", /Light the lantern first\./);
      assert.equal(await page.locator("[data-row='setting:lantern.enabled'] [role=switch]").getAttribute("aria-disabled"),
                   "true");
      const sent = host.received.filter((f) => f.t === "cmd").length;
      await page.locator("[data-row='setting:lantern.enabled'] [role=switch]").click({ force: true });
      await page.waitForTimeout(150);
      assert.equal(host.received.filter((f) => f.t === "cmd").length, sent);  // nothing sent from a greyed page
      // The journal, a log tail, newest first.
      const rows = (demo.topics ?? {})["lantern.journal"] as { line: string }[];
      await openFromRail(page, "records", "demo.log");
      await page.locator("[data-section='journal'] .card__toggle").click();
      await page.locator("[data-section='journal'] .feed__line").first().waitFor();
      assert.equal(await page.locator("[data-section='journal'] .feed__line").first().textContent(),
                   rows[rows.length - 1]?.line);
    } finally {
      await close();
    }
  });

  test("a secret's value never reaches the DOM or storage; the row shows only Set", async () => {
    const { page, close } = await fresh();
    const secret = "Zq7-wick-tallow-99";
    try {
      await openFromRail(page, "lanterns", "demo.behaviour");
      await page.locator("[role=tab]").nth(2).click();
      const row = page.locator("[data-row='setting:lantern.oil_token']");
      assert.equal(await page.locator("input[type=password]").count(), 0);
      assert.equal(await page.locator("form").count(), 0);
      await row.locator("input").fill(secret);
      await row.locator("input").press("Enter");
      await page.waitForFunction(() => document.querySelector("[data-row='setting:lantern.oil_token'] .badge--set") !== null);
      assert.equal((await row.locator(".badge").textContent())?.trim(), "Set");
      const leaks = await page.evaluate(async (s: string) => {
        const found: string[] = [];
        if (document.documentElement.outerHTML.includes(s)) found.push("markup");
        for (const input of document.querySelectorAll("input")) {
          if (input.value.includes(s)) found.push("an input's value");
        }
        if (localStorage.length > 0 || sessionStorage.length > 0) found.push("web storage");
        if (document.cookie.length > 0) found.push("a readable cookie");
        if ((await indexedDB.databases()).length > 0) found.push("IndexedDB");
        if (typeof caches !== "undefined" && (await caches.keys()).length > 0) found.push("caches");
        if (performance.getEntries().some((e) => e.name.includes(s))) found.push("a URL");
        return found;
      }, secret);
      assert.deepEqual(leaks, []);
      assert.equal(host.spaces.get("demo")?.value("lantern.oil_token"), "set", "the space keeps only that it is set");
    } finally {
      await close();
    }
  });

  test("a refusal: its reason under the row, the value unchanged, focus back on the control", async () => {
    const { page, close } = await fresh();
    try {
      await openFromRail(page, "lanterns", "demo.behaviour");
      host.refuse.set("settings.set", "not_now");
      const lit = page.locator("[data-row='setting:lantern.enabled'] [role=switch]");
      await lit.click();
      await page.locator("[data-row='setting:lantern.enabled'] .row__refusal").waitFor();
      assert.match((await page.locator("[data-row='setting:lantern.enabled'] .row__refusal").textContent()) ?? "",
                   /Not possible right now/);
      assert.equal(await lit.getAttribute("aria-checked"), "true");
      assert.equal(await page.evaluate(() => document.activeElement?.getAttribute("role")), "switch");
      host.refuse.clear();
      await page.locator("[role=tab]").nth(2).click();
      const keeper = page.locator("[data-row='setting:lantern.keeper'] input");
      await keeper.fill("x".repeat(300));
      await keeper.press("Enter");
      await page.locator("[data-row='setting:lantern.keeper'] .row__refusal").waitFor();
      assert.match((await page.locator("[data-row='setting:lantern.keeper'] .row__refusal").textContent()) ?? "",
                   /not allowed here/);
      assert.equal(await page.evaluate(() => document.activeElement?.closest("[data-row]")?.getAttribute("data-row")),
                   "setting:lantern.keeper");
      assert.equal(host.spaces.get("demo")?.value("lantern.keeper"), "The north keeper");
    } finally {
      await close();
    }
  });

  test("controls send grace-view's commands: a switch, a slider's arrows, a segmented choice, a key captured", async () => {
    const { page, close } = await fresh();
    try {
      await openFromRail(page, "lanterns", "demo.behaviour");
      const cmds = () => host.received.filter((f) => f.t === "cmd").map((f) => f.args);
      await page.locator("[data-row='setting:lantern.brightness'] [role=slider]").focus();
      await page.keyboard.press("ArrowRight");
      await page.waitForFunction(() => document.querySelector("[data-row='setting:lantern.brightness'] [role=slider]")
        ?.getAttribute("aria-valuetext") === "0.85");
      await page.locator("[data-row='setting:lantern.colour'] [role=radio]").first().focus();
      await page.keyboard.press("ArrowLeft");
      await page.waitForFunction(() => document.querySelector("[data-row='setting:lantern.colour'] [aria-checked=true]")
        ?.textContent === "Blue");
      await page.locator("[data-row='setting:lantern.enabled'] [role=switch]").click();
      await page.waitForFunction(() => document.querySelector("[data-row='setting:lantern.enabled'] [role=switch]")
        ?.getAttribute("aria-checked") === "false");
      await page.locator("[role=tab]").nth(2).click();
      const cap = page.locator("[data-row='setting:lantern.trim_key'] .keycap");
      await cap.click();
      await page.keyboard.press("F5");  // taken by the capture, not the browser
      await page.waitForFunction(() => document.querySelector("[data-row='setting:lantern.trim_key'] .keycap")
        ?.textContent?.trim() === "F5");
      for (let i = 0; i < 20 && cmds().length < 4; ++i) {
        await page.waitForTimeout(50);
      }
      assert.deepEqual(cmds(), [
        { key: "lantern.brightness", value: 0.85 },
        { key: "lantern.colour", value: "blue" },
        { key: "lantern.enabled", value: false },
        { key: "lantern.trim_key", value: "F5" },
      ]);
      // The changed row gains its lozenge and its reset, which sends settings.reset.
      await page.locator("[role=tab]").nth(0).click();
      await page.locator("[data-row='setting:lantern.enabled'] .reset").click();
      await page.waitForFunction(() => document.querySelector("[data-row='setting:lantern.enabled'] [role=switch]")
        ?.getAttribute("aria-checked") === "true");
      assert.deepEqual(host.received.filter((f) => f.t === "cmd").at(-1),
                       { v: 1, t: "cmd", space: "demo", id: 5, name: "settings.reset",
                         args: { scope: "key", target: "lantern.enabled" } });
    } finally {
      await close();
    }
  });

  test("the picture of a size stands under its slider, takes nothing from it, and goes with it (D543)", async () => {
    const { page, problems, close } = await fresh();
    try {
      await openFromRail(page, "lanterns", "demo.watch");
      for (const width of [1920, 900, 390]) {
        await page.setViewportSize({ width, height: 1000 });
        await railIs(page, width < 1000);
        for (const key of ["board.size", "slate.size"]) {
          const row = page.locator(`[data-row='setting:${key}']`);
          // Both read at once: the page may still be moving from the last slider to this one.
          const [track, picture] = await row.evaluate((el) => ["[role=slider]", ".size-picture"].map((sel) => {
            const { y, width, height } = el.querySelector(sel)!.getBoundingClientRect();
            return { y, width, height };
          })) as [{ y: number; width: number; height: number }, { y: number }];
          assert.ok(track.width >= 120, `${key} at ${width}: its slider is ${track.width} px wide`);
          assert.ok(picture.y >= track.y + track.height, `${key} at ${width}: the picture is under the slider`);
          const share = () => row.locator(".size-picture").getAttribute("data-share");
          const before = Number(await share());
          await row.locator("[role=slider]").press("ArrowRight");
          await page.waitForFunction(([sel, was]) => document.querySelector(sel as string)?.getAttribute("data-share") !== was,
                                     [`[data-row='setting:${key}'] .size-picture`, before.toFixed(2)]);
          assert.ok(Number(await share()) > before);
        }
      }
      assert.deepEqual(problems, []);
    } finally {
      await close();
    }
  });

  test("a slider's typed entry: Enter or its value opens a field; Enter sets, the bounds in words, Escape drops (D266)",
       async () => {
    const { page, close } = await fresh();
    try {
      await openFromRail(page, "lanterns", "demo.behaviour");
      const cmds = () => host.received.filter((f) => f.t === "cmd").map((f) => f.args);
      const row = "[data-row='setting:lantern.brightness']";
      const track = `${row} [role=slider]`;
      const entry = `${row} [data-entry='lantern.brightness']`;
      const valued = (text: string) => page.waitForFunction(([sel, want]) =>
        document.querySelector(sel!)?.getAttribute("aria-valuetext") === want, [track, text]);
      // Enter on the track: the field with the value at its step's decimals, all of it chosen, focused.
      await page.locator(track).focus();
      await page.keyboard.press("Enter");
      await page.locator(entry).waitFor();
      assert.equal(await page.locator(entry).inputValue(), "0.80");
      assert.equal(await page.evaluate((sel) => {
        const el = document.querySelector(sel) as HTMLInputElement;
        return document.activeElement === el && el.selectionStart === 0 && el.selectionEnd === el.value.length;
      }, entry), true);
      // What is typed replaces it, snapped to its step; focus goes back to the track.
      await page.keyboard.type("0.333");
      await page.keyboard.press("Enter");
      await valued("0.35");
      assert.equal(await page.evaluate(() => document.activeElement?.getAttribute("role")), "slider");
      // A click on the value opens it too. Outside the bounds: nothing sent, the bounds under the row in words.
      await page.locator(`${row} [data-value='lantern.brightness']`).click();
      await page.locator(entry).waitFor();
      await page.keyboard.type("2");
      await page.keyboard.press("Enter");
      await page.locator(`${row} .row__refusal`).waitFor();
      assert.match(await page.locator(`${row} .row__refusal`).innerText(), /Type a number from 0\.00 to 1\.00\./);
      // A new try clears the words; Escape drops what was typed.
      await page.keyboard.press("Enter");
      await page.locator(entry).waitFor();
      assert.equal(await page.locator(`${row} .row__refusal`).count(), 0);
      await page.keyboard.type("0.5");
      await page.keyboard.press("Escape");
      await page.locator(entry).waitFor({ state: "detached" });
      // Leaving the field keeps what was typed, as a click elsewhere does in game.
      await page.keyboard.press("Enter");
      await page.locator(entry).waitFor();
      await page.keyboard.type("0.6");
      await page.locator("[data-row='setting:lantern.enabled'] .row__label").click();
      await valued("0.60");
      // A press on the track while typing keeps what was typed and does only that, as in game.
      await page.locator(track).focus();
      await page.keyboard.press("Enter");
      await page.locator(entry).waitFor();
      await page.keyboard.type("0.7");
      const box = (await page.locator(track).boundingBox())!;
      await page.mouse.click(box.x + 4, box.y + box.height / 2);
      await valued("0.70");
      await page.locator(entry).waitFor({ state: "detached" });
      for (let i = 0; i < 20 && cmds().length < 3; ++i) {
        await page.waitForTimeout(50);
      }
      await page.waitForTimeout(200);
      assert.deepEqual(cmds(), [
        { key: "lantern.brightness", value: 0.35 },
        { key: "lantern.brightness", value: 0.6 },
        { key: "lantern.brightness", value: 0.7 },
      ]);
      // A shortcut row's slider has no typed entry, as grace-view's: Enter there opens nothing.
      await openFromRail(page, "lanterns", "demo.overview");
      const shortcut = "[data-row='shortcut:lantern.brightness']";
      await page.locator(`${shortcut} [role=slider]`).focus();
      await page.keyboard.press("Enter");
      await page.waitForTimeout(100);
      assert.equal(await page.locator(`${shortcut} [data-entry], ${shortcut} [data-value]`).count(), 0);
    } finally {
      await close();
    }
  });

  test("a page header's switch that is on looks as a setting's that is on: a gold pill, its knob at the right (D256)", async () => {
    const { page, close } = await fresh(undefined, { width: 1440, height: 900 });
    try {
      await openFromRail(page, "lanterns", "demo.behaviour");
      const look = (selector: string) => page.locator(selector).evaluate((e) => {
        const pill = getComputedStyle(e, "::before");
        const knob = e.querySelector(".switch__knob")!;
        return [pill.backgroundColor, pill.borderTopColor, getComputedStyle(knob).backgroundColor, getComputedStyle(knob).left,
                getComputedStyle(e).backgroundColor];
      });
      const own = await look("[data-row='setting:lantern.enabled'] .switch[aria-checked='true']");
      await openFromRail(page, "lanterns", "demo.overview");
      await page.locator("[data-action='hush'][aria-checked='false']").click();
      await page.locator("[data-action='hush'][aria-checked='true']").waitFor();
      await page.waitForTimeout(300);  // its colours have come
      assert.deepEqual(await look("[data-action='hush'] .header-switch__switch"), own);
    } finally {
      await close();
    }
  });

  test("every switch says On or Off before it, and its knob is a plain grey while it is off (D480)", async () => {
    const { page, close } = await fresh(undefined, { width: 1440, height: 900 });
    try {
      // What a switch looks like in `part`: its words, whether they stand before it on its line, and its knob's colour.
      const look = async (part: string) => {
        await page.waitForTimeout(300);  // its colours have come
        return page.locator(part).evaluate((e) => {
          const word = e.querySelector(".switch__word")!;
          const track = e.querySelector(".switch")!;
          const [w, t] = [word.getBoundingClientRect(), track.getBoundingClientRect()];
          return { says: word.textContent, before: w.right <= t.left && w.top < t.bottom && w.bottom > t.top,
                   knob: getComputedStyle(track.querySelector(".switch__knob")!).backgroundColor };
        });
      };
      const off = { says: "Off", before: true, knob: "rgb(118, 118, 118)" };
      const on = { ...off, says: "On", knob: "rgb(21, 18, 12)" };
      await openFromRail(page, "lanterns", "demo.behaviour");
      const lit = "[data-row='setting:lantern.enabled']";
      assert.deepEqual(await look(lit), on);
      await page.locator(`${lit} [role=switch]`).click();
      await page.locator(`${lit} [role=switch][aria-checked='false']`).waitFor();
      assert.deepEqual(await look(lit), off);
      // A page's header switch, and the top bar's Quick switches.
      await openFromRail(page, "lanterns", "demo.overview");
      await page.locator("[data-action='hush'][aria-checked='false']").waitFor();
      assert.deepEqual(await look("[data-action='hush']"), off);
      await page.locator("[data-action='hush']").click();
      await page.locator("[data-action='hush'][aria-checked='true']").waitFor();
      assert.deepEqual(await look("[data-action='hush']"), on);
      await page.locator(".quick .topbar__control").click();
      await page.locator("#quick-switches").waitFor();
      assert.deepEqual(await look(".quick__row:nth-child(1)"), off);
      assert.deepEqual(await look(".quick__row:nth-child(3)"), on);
      await page.keyboard.press("Escape");
      // And an editor's, on its field's own line.
      await openFromRail(page, "records", "demo.lamps");
      await page.getByRole("tab", { name: "Your notes" }).click();
      const field = page.locator(".editor__field:has([role=switch])").first();
      await field.waitFor();
      const is = await field.locator("[role=switch]").getAttribute("aria-checked");
      assert.deepEqual(await look(".editor__field:has([role=switch])"), is === "true" ? on : off);
      assert.equal(await page.locator(".editor").getByRole("switch", { name: "Lit at dawn too", exact: true }).count(), 1);
      assert.ok(await field.evaluate((e) => {
        const [words, wrap] = [".editor__words", ".switch-wrap"].map((c) => e.querySelector(c)!.getBoundingClientRect());
        return wrap!.left >= words!.right && wrap!.top < words!.bottom;
      }), "beside its label");
    } finally {
      await close();
    }
  });

  test("words as large as the menu's in game, larger on a phone; its controls, rows and heads drawn as there (G53, D482)",
       async () => {
    const { page, close } = await fresh(undefined, { width: 1440, height: 900 });
    try {
      const style = (selector: string, ...names: string[]) => page.locator(selector).first().evaluate((e, all) =>
        all.map((n) => getComputedStyle(e).getPropertyValue(n)), names);
      const px = async (selector: string) => Number.parseFloat((await style(selector, "font-size"))[0]!);
      await openFromRail(page, "lanterns", "demo.behaviour");
      // 15 px of ascent and descent in Noto Sans, and 17 in EB Garamond: 11.01 and 13.03 px of em.
      assert.ok(Math.abs(await px(".row__label") - 11.01) < 0.05, `a label at ${await px(".row__label")} px`);
      assert.ok(Math.abs(await px(".tree__category") - 13.03) < 0.05, `the rail at ${await px(".tree__category")} px`);
      assert.deepEqual(await style(".quick .topbar__control", "border-top-width"), ["0px"]);
      assert.equal(await page.locator(".quick .topbar__control .icon").isVisible(), false);
      assert.equal(await page.locator(".rail").first().evaluate((e) => (e as HTMLElement).offsetWidth), 240);
      // A table's heads in sentence case, its first column the larger, its numbers in the words' own face.
      await openFromRail(page, "lanterns", "demo.keepers");
      await page.locator("main .table tbody td").first().waitFor();
      assert.deepEqual(await style("main .table th", "text-transform", "font-weight"), ["none", "400"]);
      const cells = await page.locator("main .table tbody tr").first().locator("td:not(.table__mark)").evaluateAll((all) =>
        all.slice(0, 2).map((e) => Number.parseFloat(getComputedStyle(e).fontSize)));
      assert.ok(cells[0]! > cells[1]!, `the first column the larger: ${cells}`);
      // Under the finger the em is the token's.
      await page.setViewportSize({ width: 390, height: 800 });
      await page.waitForTimeout(100);
      assert.ok(Math.abs(await px("main .table tbody td:not(.table__mark)") - 15) < 0.05);
    } finally {
      await close();
    }
  });

  test("a section's fold mark stands at its head's end, after its buttons, and a press there folds it (G53, D482)", async () => {
    const { page, close } = await fresh(undefined, { width: 1440, height: 900 });
    try {
      let found = 0;
      for (const [category, id] of [["lanterns", "demo.behaviour"], ["lanterns", "demo.keepers"], ["records", "demo.log"]] as const) {
        await openFromRail(page, category, id);
        const head = page.locator(".card__headrow:has(button.card__toggle):has(.card__extras .button)").first();
        if (await head.count() === 0) {
          continue;
        }
        ++found;
        const at = await head.evaluate((e) => {
          const mark = e.querySelector(".card__toggle > .icon")!.getBoundingClientRect();
          const last = [...e.querySelectorAll(".card__extras .button")].at(-1)!.getBoundingClientRect();
          const middle = (r: DOMRect) => r.top + r.height / 2;
          return { after: mark.left >= last.right, line: Math.abs(middle(mark) - middle(last)) < 2,
                   x: mark.left + mark.width / 2, y: middle(mark) };
        });
        assert.ok(at.after && at.line, `${id}: ${JSON.stringify(at)}`);
        const toggle = head.locator(".card__toggle");
        const open = await toggle.getAttribute("aria-expanded");
        await page.mouse.click(at.x, at.y);
        assert.notEqual(await toggle.getAttribute("aria-expanded"), open);
        await page.mouse.click(at.x, at.y);
      }
      assert.ok(found > 0, "a section with buttons of its own");
    } finally {
      await close();
    }
  });

  test("the view grows with a window larger than a full-HD display's, to twice at most, and reflows in a smaller one " +
       "(G53, D483)", async () => {
    const { page, close } = await fresh(undefined, { width: 1920, height: 940 });
    try {
      const at = async (width: number, height: number) => {
        await page.setViewportSize({ width, height });
        await page.waitForTimeout(80);
        const drawn = Number.parseFloat(await page.evaluate(() =>  // before sideways, which narrows the window and back
          document.documentElement.style.getPropertyValue("--ui-scale")));
        assert.deepEqual(await sideways(page), []);
        return drawn;
      };
      const size = await at(1920, 940);
      assert.equal(await at(1280, 800), size);
      assert.ok(Math.abs(await at(2560, 1300) / size - 4 / 3) < 0.001);
      assert.ok(Math.abs(await at(3440, 1300) / size - 13 / 9) < 0.001, "an ultrawide one by its height");
      assert.ok(Math.abs(await at(3840, 2000) / size - 2) < 0.001);
      assert.equal(await at(5120, 2700), 2 * size);
    } finally {
      await close();
    }
  });

  test("the browser's own zoom makes a large window's page larger, as anywhere (D490)", async () => {
    const { page, close } = await fresh(undefined, { width: 2560, height: 1300 });
    try {
      const drawn = async (zoom: number) => {
        // As Chromium has it: the page's px grow, the window's inside holds fewer of them, its outside is as it was.
        await page.evaluate((z) => {
          Object.defineProperty(window, "outerWidth", { get: () => 2560, configurable: true });
          Object.defineProperty(window, "devicePixelRatio", { get: () => z, configurable: true });
        }, zoom);
        await page.setViewportSize({ width: Math.round(2560 / zoom), height: Math.round(1300 / zoom) });
        await page.waitForTimeout(80);
        const scale = Number.parseFloat(await page.evaluate(() =>
          document.documentElement.style.getPropertyValue("--ui-scale")));
        assert.deepEqual(await sideways(page), []);
        return zoom * scale;
      };
      const size = await drawn(1);
      for (const zoom of [0.8, 1.1, 1.25, 1.5, 2]) {
        const now = await drawn(zoom);
        assert.ok(Math.abs(now / size - zoom) < 0.01, `${zoom}: ${now} beside ${size}`);
      }
    } finally {
      await close();
    }
  });

  test("a press on a control below a row whose help is open lands on it, though the help closes with the press (D428)",
       async () => {
    const { page, close } = await fresh(undefined, { width: 1440, height: 900 });
    try {
      await openFromRail(page, "lanterns", "demo.behaviour");
      const help = page.locator("[data-row='setting:lantern.brightness'] .row__help");
      const last = page.locator("[data-row='setting:lantern.colour'] [role=radio]").last();
      for (const below of [last, page.locator("[data-row='setting:lantern.colour'] [role=radio]").first()]) {
        await page.locator("[data-row='setting:lantern.brightness'] [role=slider]").focus();
        await help.waitFor();
        await below.hover();
        await page.mouse.down();
        await page.waitForTimeout(90);  // as long as a hand takes
        await page.mouse.up();
        await page.waitForFunction((e) => e!.getAttribute("aria-checked") === "true", await below.elementHandle());
        await help.waitFor({ state: "hidden" });
      }
    } finally {
      await close();
    }
  });

  test("a held key: a slider steps on, a switch turns once, a choice moves once, Enter presses once (D270)", async () => {
    const { page, close } = await fresh();
    try {
      await openFromRail(page, "lanterns", "demo.behaviour");
      const sent = (key: string) =>
        host.received.filter((f) => f.t === "cmd" && f.args?.key === key).map((f) => f.args.value);
      const attr = (sel: string, name: string, want: string) => page.waitForFunction(([s, n, w]) =>
        document.querySelector(s!)?.getAttribute(n!) === w, [sel, name, want]);
      // A slider: its press, then each repeat (a key pressed again before its release), a step.
      const track = "[data-row='setting:lantern.brightness'] [role=slider]";
      await page.locator(track).focus();
      for (const want of ["0.85", "0.90", "0.95"]) {
        await page.keyboard.down("ArrowRight");
        await attr(track, "aria-valuetext", want);
      }
      await page.keyboard.up("ArrowRight");
      // A switch: → turns it, its repeats do not; Enter presses it once however long it is held.
      const lit = "[data-row='setting:lantern.enabled'] [role=switch]";
      await page.locator(lit).focus();
      await page.keyboard.down("ArrowRight");
      await attr(lit, "aria-checked", "false");
      await page.keyboard.down("ArrowRight");
      await page.keyboard.down("ArrowRight");
      await page.keyboard.up("ArrowRight");
      await page.keyboard.down("Enter");
      await attr(lit, "aria-checked", "true");
      await page.keyboard.down("Enter");
      await page.keyboard.down("Enter");
      await page.keyboard.up("Enter");
      // A choice: → moves it to the next, its repeats do not go round.
      await page.locator("[data-row='setting:lantern.colour'] [role=radio][aria-checked=true]").focus();
      await page.keyboard.down("ArrowRight");
      await page.keyboard.down("ArrowRight");
      await page.keyboard.down("ArrowRight");
      await page.keyboard.up("ArrowRight");
      await page.waitForTimeout(300);
      assert.equal(await page.locator(lit).getAttribute("aria-checked"), "true");
      assert.deepEqual(sent("lantern.enabled"), [false, true]);
      assert.deepEqual(sent("lantern.colour"), ["white"]);
      // Each step is sent, or passed over for the next while the one before it is on its way.
      const steps = sent("lantern.brightness");
      assert.deepEqual([steps[0], steps.at(-1)], [0.85, 0.95]);
      assert.deepEqual(steps, [0.85, 0.9, 0.95].filter((v) => steps.includes(v)));
      // `/` held: its press opens search, and its repeats, now in the field, type nothing there.
      await page.locator(track).focus();
      await page.keyboard.down("/");
      await page.waitForFunction(() => document.activeElement?.id === "search");
      await page.keyboard.down("/");
      await page.keyboard.down("/");
      await page.keyboard.up("/");
      assert.equal(await page.locator("#search").inputValue(), "");
      await page.keyboard.press("Escape");
      // A repeat whose press took focus out of the list it was on (a list's row into its detail), or that a press of
      // the mouse has come since, does nothing; on the element its press was on, it acts.
      const prevented = await page.evaluate(() => {
        const list = document.createElement("div");
        list.setAttribute("role", "listbox");
        const row = document.createElement("div");
        row.setAttribute("role", "option");
        list.append(row);
        const slider = document.createElement("span");
        slider.setAttribute("role", "slider");
        document.body.append(list, slider);
        const key = (on: Element, repeat: boolean) => {
          const e = new KeyboardEvent("keydown", { key: "ArrowRight", repeat, bubbles: true, cancelable: true });
          on.dispatchEvent(e);
          return e.defaultPrevented;
        };
        const out: boolean[] = [];
        key(row, false);
        out.push(key(slider, true));   // the row's press, the slider's repeat: dropped
        key(slider, false);
        out.push(key(slider, true));   // the slider's own press: its repeat steps
        slider.dispatchEvent(new PointerEvent("pointerdown", { bubbles: true }));
        out.push(key(slider, true));   // after a press of the mouse: dropped
        list.remove();
        slider.remove();
        return out;
      });
      assert.deepEqual(prevented, [true, false, true]);
    } finally {
      await close();
    }
  });

  test("a page of a later increment is absent from the rail (§4.2.2, D173)", async () => {
    // No page of GraceUI's own is a later one since D472: Compatibility stands for one here.
    const spaces = structuredClone(builtinSpaces());
    spaces[0]!.pages.pages.find((p) => p.id === "graceui.compatibility")!.increment = "0.6";
    const { page, close } = await fresh(spaces);
    try {
      await openFromRail(page, "graceui", "graceui.menu");
      assert.equal(await page.locator("[data-rail='page:graceui.about']").count(), 1);
      assert.equal(await page.locator("[data-rail='page:graceui.hotkeys']").count(), 1);  // 0.2 since D206
      assert.equal(await page.locator("[data-rail='page:graceui.compatibility']").count(), 0);
    } finally {
      await close();
    }
  });

  test("a document: its blocks, links to a guide and to a heading, a link to none as text, its list's search (D251)", async () => {
    const { page, close } = await fresh();
    try {
      await openFromRail(page, "records", "demo.handbook");
      await page.locator("article.doc").waitFor();
      assert.equal(await page.locator(".doc__title").textContent(), "Lighting the lamp");
      assert.equal(await page.locator(".doc ol.doc__list li").count(), 3);
      // Its steps are numbered, as in game, and the numbers stand within the document (D397).
      assert.deepEqual(await page.locator(".doc ol.doc__list").evaluate((list) => {
        const style = getComputedStyle(list);
        return [style.listStyleType, parseFloat(style.paddingLeft) >= 16];
      }), ["decimal", true]);
      assert.equal(await page.locator(".doc strong").textContent(), "edge");
      assert.match((await page.locator(".doc__note").textContent()) ?? "", /Never leave a lit lamp alone/);
      // A link to another guide chooses its row; a link to a heading of a guide, likewise, to that heading.
      await page.locator(".doc__link[data-doc='oil']").click();
      await page.waitForFunction(() => document.querySelector(".doc__title")?.textContent === "Oil");
      // Focus on the chosen guide's row, where the reader now is, as in game.
      assert.equal(await page.evaluate(() => document.activeElement?.getAttribute("data-key")), "oil");
      assert.equal(await page.locator(".doc table.doc__table tbody tr").count(), 3);
      assert.match((await page.locator(".doc__code").textContent()) ?? "", /12 jars\n/);
      // A quotation (1.31, D372): its words in a blockquote, the one it is by in the caption below them.
      assert.equal(await page.locator(".doc figure.doc__quote blockquote p").textContent(),
                   "A cold store keeps oil sweet through a long winter.");
      assert.equal(await page.locator(".doc__quote figcaption").textContent(),
                   "— Orla Venn, keeper of the North light");
      await page.locator(".master__row[data-key='storms']").click();
      await page.waitForFunction(() => document.querySelector(".doc__title")?.textContent === "Keeping a lamp in a storm");
      // A guide the list does not hold: its link is plain words.
      assert.equal(await page.locator(".doc__link[data-doc='signals']").count(), 0);
      assert.match((await page.locator(".doc").textContent()) ?? "", /Signals/);
      await page.locator(".doc__link[data-doc='lighting'][data-heading='Trimming']").click();
      await page.waitForFunction(() => document.querySelector(".doc__title")?.textContent === "Lighting the lamp");
      // At its heading: brought into view.
      await page.waitForFunction(() => {
        const h = [...document.querySelectorAll(".doc__h2, .doc__h3")].find((e) => e.textContent === "Trimming");
        const r = h?.getBoundingClientRect();
        return r !== undefined && r.top >= 0 && r.top < window.innerHeight;
      });
      // The list's own search finds a guide by a heading, never by its body.
      await page.locator(".master .filter-bar__search").fill("shutter");
      assert.deepEqual(await page.locator(".master__row .master__name").allTextContents(), ["Keeping a lamp in a storm"]);
      await page.locator(".master .filter-bar__search").fill("seal");  // in a body only
      await page.locator(".master .filter-bar__none").waitFor();
      assert.deepEqual(await violations(page), []);
    } finally {
      await close();
    }
  });

  test("a list under headings, a filter on a member with several values, and a link to another page's row (1.34, D409)",
       async () => {
    const { page, close } = await fresh();
    try {
      await openFromRail(page, "records", "demo.handbook");
      await page.locator("article.doc").waitFor();
      const groups = () => page.locator(".master__group").evaluateAll((all) => all.map((g) =>
        [document.getElementById(g.getAttribute("aria-labelledby")!)?.textContent,
         [...g.querySelectorAll("[role='option']")].map((o) => (o as HTMLElement).dataset.key)]));
      assert.deepEqual(await groups(), [["Every evening", ["lighting", "oil"]], ["Bad weather", ["storms"]]]);
      // ↓ goes from one part's last row to the next one's first, and End to the list's last.
      await page.locator(".master__row[data-key='oil']").click();
      await page.keyboard.press("ArrowDown");
      assert.equal(await page.evaluate(() => (document.activeElement as HTMLElement).dataset.key), "storms");
      await page.keyboard.press("Home");
      assert.equal(await page.evaluate(() => (document.activeElement as HTMLElement).dataset.key), "lighting");
      // Each value once; the rows that hold the one chosen, and no heading over nothing.
      const about = page.locator(".master .filter-bar select").first();
      assert.deepEqual(await about.locator("option").allTextContents(), ["All", "Flame", "Glass", "Stores"]);
      await about.selectOption({ label: "Stores" });
      assert.deepEqual(await groups(), [["Every evening", ["oil"]]]);
      assert.deepEqual(await accessibilityProblems(page), []);
      // The link in Oil's document: the lamps' page, on its row, whatever that list was filtered by.
      await page.locator(".master__row[data-key='oil']").click();
      await openFromRail(page, "records", "demo.lamps");
      await page.locator(".master .filter-bar__search").fill("crane");
      await openFromRail(page, "records", "demo.handbook");
      await page.locator(".doc__link[data-page='demo.lamps']").click();
      await page.locator(".master__row[data-key='harbour-mouth'][aria-selected='true']").waitFor();
      assert.equal(await page.locator("#page").getAttribute("data-page"), "demo.lamps");
      assert.equal(await page.locator(".master .filter-bar__search").inputValue(), "");
      assert.deepEqual(await violations(page), []);
    } finally {
      await close();
    }
  });

  test("a document's code: each line wrapped to the block, what follows a break drawn in, never scrolled sideways, " +
       "its text whole (D332)", async () => {
    const { page, close } = await fresh();
    try {
      await openFromRail(page, "records", "demo.handbook");
      await page.locator("article.doc").waitFor();
      let prompt = "You are the keeper of the north light.";
      for (let i = 0; i < 12; ++i) {
        prompt += " Trim the wick at every bell and log each trim in the book kept by the door.";
      }
      const code = `system:\n${prompt}\n\tindented ${"w".repeat(140)}`;
      host.push("demo", "lantern.guide/lighting", { title: "Payload", blocks: [{ code }] });
      await page.waitForFunction(() => document.querySelector(".doc__title")?.textContent === "Payload");
      const block = page.locator(".doc__code");
      assert.equal(await block.textContent(), code);  // read and copied as the text itself
      const fits = await block.evaluate((e) => e.scrollWidth <= e.clientWidth);
      assert.equal(fits, true);  // wrapped, not scrolled sideways
      // The long line's boxes: more than one, and every one after the first starts further in.
      const lefts = await page.locator(".doc__code-line").nth(1).evaluate((e) => {
        const range = document.createRange();
        range.selectNodeContents(e);
        const tops = new Map<number, number>();
        for (const r of range.getClientRects()) {
          if (r.width > 0 && !tops.has(Math.round(r.top))) {
            tops.set(Math.round(r.top), r.left);
          }
        }
        return [...tops.values()];
      });
      assert.ok(lefts.length > 2, `${lefts.length} lines`);
      for (const left of lefts.slice(1)) {
        assert.ok(left > lefts[0], `a continuation at ${left}, the line at ${lefts[0]}`);
      }
      assert.deepEqual(await violations(page), []);
    } finally {
      await close();
    }
  });

  test("a report preview: each part's fields, a code field's lines, a left-out part dimmed, a switch sends (D251)", async () => {
    const { page, close } = await fresh();
    try {
      await openFromRail(page, "records", "demo.log");
      await page.locator(".preview").waitFor();
      assert.equal(await page.locator(".preview__part").count(), 3);
      assert.equal(await page.locator(".preview__part[data-part='notes'] .preview__fields").count(), 0);  // left out
      assert.equal(await page.locator(".preview__part.is-excluded").count(), 1);
      assert.match((await page.locator(".preview__part[data-part='log'] pre").textContent()) ?? "", /19:44.*\n19:48/s);
      assert.equal(await page.locator(".preview__part[data-part='summary'] [role=switch]").count(), 0);  // not optional
      // A field's own line breaks kept, its words wrapped, as in game.
      assert.equal(await page.locator(".preview__part[data-part='summary'] .kv__value").first()
        .evaluate((e) => getComputedStyle(e).whiteSpace), "pre-line");
      const sent = () => host.received.filter((f) => f.t === "cmd" && f.name === "report.part");
      await page.locator(".preview__part[data-part='log'] [role=switch]").click();
      await page.waitForFunction(() => true);
      for (let i = 0; i < 40 && sent().length === 0; ++i) {
        await page.waitForTimeout(50);
      }
      assert.deepEqual(sent()[0]?.args, { id: "log", on: false });
      assert.deepEqual(await violations(page), []);
    } finally {
      await close();
    }
  });

  test("quick switches: a panel under the top bar's button; a setting's switch and choice; a session switch (D252)", async () => {
    const { page, close } = await fresh();
    try {
      await openFromRail(page, "lanterns", "demo.keepers");
      const button = page.locator(".topbar .quick > button");
      assert.equal(await button.getAttribute("aria-expanded"), "false");
      await button.click();
      await page.locator("#quick-switches").waitFor();
      assert.deepEqual(await page.locator(".quick__label").allTextContents(),
                       ["Lantern lit", "Flame colour", "Hush the bell for this session"]);
      assert.deepEqual(await page.locator(".quick__home").allTextContents(),
                       ["Lives in Behaviour", "Lives in Behaviour", "Lives in Overview"]);
      const sent = (name: string) => host.received.filter((f) => f.t === "cmd" && f.name === name);
      const until = async (done: () => boolean) => {
        for (let i = 0; i < 40 && !done(); ++i) {
          await page.waitForTimeout(50);
        }
      };
      // The bell: its state as the space published it; a flip sends {on}, and the space's next state shows it.
      const hush = page.locator(".quick__row").nth(2).locator("[role=switch]");
      await page.waitForFunction(() =>
        document.querySelectorAll(".quick__row")[2]?.querySelector("[role=switch]")?.getAttribute("aria-disabled") === null);
      assert.equal(await hush.getAttribute("aria-checked"), "false");
      await hush.click();
      await page.waitForFunction(() =>
        document.querySelectorAll(".quick__row")[2]?.querySelector("[role=switch]")?.getAttribute("aria-checked") === "true");
      assert.deepEqual(sent("bell.hush")[0]?.args, { on: true });
      // A setting's switch and its choice, as their rows send them.
      const before = sent("settings.set").length;
      await page.locator(".quick__row").nth(0).locator("[role=switch]").click();
      await until(() => sent("settings.set").length > before);
      assert.deepEqual(sent("settings.set")[before]?.args, { key: "lantern.enabled", value: false });
      await page.locator(".quick__select").selectOption("white");
      await until(() => sent("settings.set").length > before + 1);
      assert.deepEqual(sent("settings.set")[before + 1]?.args, { key: "lantern.colour", value: "white" });
      assert.deepEqual(await violations(page), []);
      // Esc closes it, focus back on its button; "Lives in" opens the page it lives in.
      await page.keyboard.press("Escape");
      assert.equal(await page.locator("#quick-switches").count(), 0);
      // Focus is back on the button, which names no panel while none is shown (D287: no dangling reference).
      assert.deepEqual(await page.evaluate(() => {
        const at = document.activeElement;
        return [at?.matches(".quick .topbar__control"), at?.getAttribute("aria-expanded"), at?.hasAttribute("aria-controls")];
      }), [true, "false", false]);
      await button.click();
      await page.locator(".quick__home").nth(2).click();
      await page.waitForFunction(() => document.querySelector("#page")?.getAttribute("data-page") === "demo.overview");
      assert.equal(await page.locator("#quick-switches").count(), 0);
    } finally {
      await close();
    }
  });

  test("live updates: on a live page, Paused holds its topics and counts them; Live draws them (D252)", async () => {
    const { page, close } = await fresh();
    try {
      await openFromRail(page, "lanterns", "demo.overview");
      await page.locator(".sentence").waitFor();
      const first = await page.locator(".sentence").textContent();
      const control = page.locator(".topbar__control[data-live]");
      assert.equal(await control.textContent(), "Updates: Live");
      await control.click();
      assert.equal(await control.textContent(), "Updates: Every 5 s");
      await control.click();
      assert.equal(await control.getAttribute("data-live"), "paused");
      host.push("demo", "lantern.status", { sentence: "The wind rose.", hushed: false });
      await page.waitForFunction(() => document.querySelector(".topbar__control[data-live]")?.textContent ===
                                       "Updates: Paused \u00B7 1 new");
      assert.equal(await page.locator(".sentence").textContent(), first);  // held
      await control.click();  // Live again: what came is drawn
      await page.waitForFunction(() => document.querySelector(".sentence")?.textContent === "The wind rose.");
      assert.equal(await control.textContent(), "Updates: Live");
      assert.deepEqual(await violations(page), []);
      // A page that is not live has no such control.
      await openFromRail(page, "lanterns", "demo.keepers");
      assert.equal(await page.locator(".topbar__control[data-live]").count(), 0);
    } finally {
      await close();
    }
  });

  test("a table's filter bar: its selects, its sort and direction, its search, Clear filters (G43, D250)", async () => {
    const { page, close } = await fresh();
    try {
      await openFromRail(page, "lanterns", "demo.keepers");
      // The roster's first cell is its drawer's mark (D256), its second the keeper's name, then their tag (D360).
      const names = async () => page.locator(".table tbody tr:not(.table__drawer) td:nth-child(2)")
        .evaluateAll((cells) => cells.map((c) => c.firstChild?.textContent ?? ""));
      await page.locator(".filter-bar select[data-filter='post']").waitFor();
      // Time kept, longest first: the space's own order here. The Post filter offers All and the posts the rows hold.
      assert.deepEqual(await names(), ["Orla Venn", "Tamsin Reed", "Ada Marsh"]);
      assert.deepEqual(await page.locator("select[data-filter='post'] option").allTextContents(),
                       ["All", "North light", "Harbour wall", "Store room"]);
      await page.locator("select[data-filter='post']").selectOption("Harbour wall");
      assert.deepEqual(await names(), ["Tamsin Reed"]);
      assert.equal(await page.locator(".filter-bar__count").textContent(), "1 of 3 shown");
      await page.locator("select[data-filter='post']").selectOption("");
      assert.equal(await page.locator(".filter-bar__count").count(), 0);
      // By name, then reversed.
      await page.locator("select[data-sort]").selectOption("1");
      assert.deepEqual(await names(), ["Ada Marsh", "Orla Venn", "Tamsin Reed"]);
      await page.locator(".filter-bar__direction").click();
      assert.deepEqual(await names(), ["Tamsin Reed", "Orla Venn", "Ada Marsh"]);
      // The search: nothing matching says so, and Clear filters brings every row back. Nothing went to the space.
      await page.locator(".filter-bar__search").fill("zz");
      await page.locator(".filter-bar__none").waitFor();
      assert.equal(await page.locator(".table").count(), 0);
      await page.locator("[data-clear-filters]").click();
      assert.equal((await names()).length, 3);
      assert.equal(await page.locator(".filter-bar__search").inputValue(), "");
      // A row's action still names its own row, in whatever order the rows show.
      assert.equal(await page.locator("[data-row-action='dismiss']").first().getAttribute("aria-label"),
                   "Dismiss: Tamsin Reed");
    } finally {
      await close();
    }
  });

  test("a master list's filter bar: its rows along the wall, and its search (D250)", async () => {
    const { page, close } = await fresh();
    try {
      await openFromRail(page, "records", "demo.lamps");
      await page.locator(".master .filter-bar").waitFor();
      const lamps = async () => page.locator(".master__row .master__name").allTextContents();
      assert.deepEqual(await lamps(), ["Harbour mouth", "Fish steps", "Old crane"]);
      await page.locator(".master .filter-bar__search").fill("crane");
      assert.deepEqual(await lamps(), ["Old crane"]);
      assert.equal(await page.locator(".master .filter-bar__count").textContent(), "1 of 3 shown");
    } finally {
      await close();
    }
  });

  test("a scoped page: the season in the top bar, a list read a page at a time, Show more, a read-only season (D254)", async () => {
    const { page, close } = await fresh();
    const pages = () => host.received.filter((f) => f.t === "cmd" && f.name === "lightings.page")
      .map((f) => f.args as { [key: string]: unknown }).filter((a) => a.view === "list");
    try {
      await openFromRail(page, "records", "demo.lightings");
      const scope = page.locator("select[data-scope]");
      await scope.waitFor();
      assert.equal(await page.locator(".topbar__scope .topbar__label").textContent(), "Season");
      assert.deepEqual(await scope.locator("option").allTextContents(), ["This winter", "Last autumn"]);
      assert.equal(await scope.inputValue(), "winter");  // the space's current
      await page.locator(".master__row[aria-selected=true]").waitFor();
      const rows = page.locator(".master__row");
      assert.equal(await rows.count(), 25);
      assert.equal(await page.locator(".master__row[aria-selected=true] .master__name").textContent(), "Night 60, at dusk");
      assert.equal(await page.locator(".master .paging__total").textContent(), "40 in all");
      assert.deepEqual(pages()[0], { view: "list", sort: { key: "at_ms", direction: "descending" }, scope: "winter" });
      // The detail: the chosen lighting's member, and the season's (a family on a scoped page draws the scope's).
      await page.locator("[data-section='lighting'] .kv__value", { hasText: "Night 60, at dusk" }).waitFor();
      await page.locator("[data-section='season'] .kv__value", { hasText: "40" }).waitFor();
      // Show more: the next page below, then no more.
      await page.locator(".master [data-paging='more']").click();
      await page.waitForFunction(() => document.querySelectorAll(".master__row").length === 40);
      assert.equal(await page.locator(".master [data-paging='more']").count(), 0);
      assert.equal(pages().at(-1)?.cursor, "o25");
      // A filter goes to the space with the first page asked again: the North light's lightings alone.
      assert.deepEqual(await page.locator(".master select[data-filter='lamp'] option").allTextContents(),
                       ["All", "North light", "Harbour wall", "Store room"]);
      await page.locator(".master select[data-filter='lamp']").selectOption("North light");
      await page.waitForFunction(() => document.querySelectorAll(".master__row").length === 14);
      assert.deepEqual(pages().at(-1)?.filters, { lamp: "North light" });
      assert.equal(await page.locator(".master .filter-bar__count").count(), 0);  // the space filtered: no "of" line
      await page.locator(".master select[data-filter='lamp']").selectOption("");
      // Last autumn: its own lightings and season, and the page read only.
      await scope.selectOption("autumn");
      await page.locator("[data-greyed]").waitFor();
      assert.equal(await page.locator("[data-greyed]").textContent(), "Last autumn is read only.");
      await page.waitForFunction(() => document.querySelector(".master__row[aria-selected=true] .master__name")
        ?.textContent === "Night 20, at dusk");
      assert.equal(pages().at(-1)?.scope, "autumn");
      await page.locator("[data-section='season'] .kv__value", { hasText: "20" }).waitFor();
      assert.deepEqual(await violations(page), []);
      // A space's long choice (EldenNet's K432) is cut in the bar, not the page widened, on a phone and beside it.
      const size = page.viewportSize()!;
      await scope.evaluate((s: HTMLSelectElement) => {
        s.options[1]!.textContent = "Save slot 3, the second journey, forty-one hours, last lit on the twentieth of December";
      });
      for (const width of [390, 820, 1280]) {
        await page.setViewportSize({ width, height: 844 });
        // The page fits itself to the new width a frame or two later (its list and tables watch their own size).
        const wide = () => page.evaluate(() => document.documentElement.scrollWidth);
        for (let i = 0; i < 50 && await wide() !== width; ++i) {
          await page.waitForTimeout(20);
        }
        assert.equal(await wide(), width, `no page scrolls sideways at ${width}`);
        const right = await scope.evaluate((s) => s.closest(".topbar__scope")!.getBoundingClientRect().right);
        assert.ok(right! <= width, `the chooser ends within the window at ${width}: ${right}`);
      }
      await page.setViewportSize(size);
      // A page with no scope has no chooser.
      await openFromRail(page, "records", "demo.lamps");
      assert.equal(await page.locator("select[data-scope]").count(), 0);
    } finally {
      await close();
    }
  });

  test("a list page with a scope (1.36): members of the row, the scope and both (D429), tabs while they have something " +
       "(D432), the row's own notes open on a read-only season (D430), and the plain list with no season (D431)", async () => {
    const demo = forgetful();
    demo.pages = structuredClone(demo.pages);
    demo.pages.topics.push({ id: "space.state", shape: "state" });
    const { page, close, problems } = await fresh([space("graceui"), { ...demo,
      topics: { ...demo.topics, "space.state": {} } }]);
    const names = () => page.locator(".master__row .master__name").allTextContents();
    const strip = () => page.evaluate(() => [...document.querySelectorAll("main [role=tab]")]
      .map((t) => `${t.textContent?.trim()}${t.getAttribute("aria-selected") === "true" ? "*" : ""}`).join(" | "));
    const until = async (want: string, what = strip) => {
      for (let i = 0; i < 60 && await what() !== want; ++i) {
        await page.waitForTimeout(25);
      }
      assert.equal(await what(), want);
    };
    const row = (key: string) => page.locator(`.master__row[data-key='${key}']`);
    const watched = () => {
      const on = new Map<unknown, unknown>();
      for (const f of host.received) {
        if (f.t === "sub") {
          on.set(f.id, f.topic);
        } else if (f.t === "unsub") {
          on.delete(f.id);
        }
      }
      return [...on.values()].filter((t) => typeof t === "string" && /^lantern\.(met|note|folk)/.test(t)).sort();
    };
    // What the page no longer watches it says a moment after it is drawn.
    const watches = async (...want: string[]) => {
      for (let i = 0; i < 60 && watched().join() !== want.join(); ++i) {
        await page.waitForTimeout(25);
      }
      assert.deepEqual(watched(), want);
    };
    try {
      await openFromRail(page, "records", "demo.folk");
      await until("How they were* | What was said | Your notes");
      assert.deepEqual(await names(), ["Ivo Farrow", "Mabel Croft", "Wren Tolley"]);
      await page.locator("[data-section='met'] .kv__value", { hasText: "Glad of the light" }).waitFor();
      await watches("lantern.folk/winter", "lantern.met/winter.ivo", "lantern.note/ivo");
      // One tab alone: no strip, and nothing said of the others.
      await row("mabel").click();
      await page.locator("[data-section='met'] .kv__value", { hasText: "Short of sleep" }).waitFor();
      await until("");
      assert.equal(await page.locator("main [role=tabpanel]").count(), 0);
      await row("wren").click();
      await page.locator(".editor[data-editor='lantern.note/wren']").waitFor();
      await until("");
      // The tab chosen stays chosen, past someone who has it not; Q and E and the arrows go along those there.
      await row("ivo").click();
      await until("How they were* | What was said | Your notes");
      await page.keyboard.press("e");
      await until("How they were | What was said* | Your notes");
      await row("mabel").click();
      await until("");
      await page.locator("[data-section='met']").waitFor();
      await row("ivo").click();
      await until("How they were | What was said* | Your notes");
      await page.locator("[data-section='said']", { hasText: "Then keep them open for the rocks." }).waitFor();
      // The space takes the talk back while focus is on its tab: the tab goes, focus on the one shown.
      const ivo = (space("demo").topics ?? {})["lantern.met/winter.ivo"] as JsonObject;
      await page.locator("[role=tab]", { hasText: "What was said" }).focus();
      host.push("demo", "lantern.met/winter.ivo", { ...ivo, talk: {} });
      await until("How they were* | Your notes");
      assert.equal(await page.evaluate(() => document.activeElement?.textContent?.trim()), "How they were");
      await page.keyboard.press("ArrowRight");
      await until("How they were | Your notes*");
      assert.equal(await page.evaluate(() => document.activeElement?.textContent?.trim()), "Your notes");
      host.push("demo", "lantern.met/winter.ivo", ivo);
      await until("How they were | What was said | Your notes*");
      // Last autumn is read only, its words at the top; the notes are no season's, and are written there too.
      await page.locator("select[data-scope]").selectOption("autumn");
      await until("How they were | Your notes*");
      assert.deepEqual(await names(), ["Ivo Farrow", "Sib Harrow"]);
      assert.equal(await page.locator(".master__row[aria-selected=true]").getAttribute("data-key"), "ivo");
      assert.equal(await page.locator("[data-greyed]").textContent(), "Last autumn is read only.");
      const notes = page.locator(".editor[data-editor='lantern.note/ivo']");
      await notes.locator("[data-field=brief] input").fill("Ferries at dusk");
      await notes.locator("[data-editor-part=save]").click();
      await notes.locator(".editor__state", { hasText: "Saved" }).waitFor();
      for (let i = 0; i < 40 && !host.received.some((f) => f.t === "cmd" && f.name === "note.save"); ++i) {
        await page.waitForTimeout(25);
      }
      const saved = host.received.find((f) => f.t === "cmd" && f.name === "note.save")?.args as { target: string };
      assert.equal(saved?.target, "ivo");
      // The space's own words grey them as well.
      host.push("demo", "space.state", { greyed: { "demo.folk": "Not while the harbour sleeps." } });
      await page.locator("[data-greyed]", { hasText: "Not while the harbour sleeps." }).waitFor();
      assert.equal(await notes.locator("[data-editor-part=save]").getAttribute("aria-disabled"), "true");
      host.push("demo", "space.state", {});
      await page.locator("[data-greyed]", { hasText: "Last autumn is read only." }).waitFor();
      // No season in view: everyone, the same one chosen, and his notes.
      host.push("demo", "lantern.seasons", { choices: [] });
      await until("Ivo Farrow, Mabel Croft, Sib Harrow, Wren Tolley", async () => (await names()).join(", "));
      assert.equal(await page.locator(".master__row[aria-selected=true]").getAttribute("data-key"), "ivo");
      await until("");
      await notes.waitFor();
      assert.equal(await page.locator("[data-greyed]").count(), 0);
      await watches("lantern.folk_all", "lantern.note/ivo");
      assert.deepEqual(problems, []);
    } finally {
      await close();
    }
  });

  test("a form and files about the chosen row carry its id, several files go one after another, and each row keeps its " +
       "own answers (D499)", async () => {
    const demo = space("demo");
    demo.pages = structuredClone(demo.pages);
    demo.pages.pages.find((p) => p.id === "demo.lamps")!.tabs![0]!.sections[0]!.blocks.push(
      { kind: "form", command: "keepers.hire", submit: "Keep it", key: "id",
        fields: [{ id: "name", label: "What it says", max: 600, prose: true }] },
      { kind: "upload", command: "keepers.import", submit: "Add files", accept: ".toml, .txt", key: "id", several: true });
    const { page, problems, close } = await fresh([space("graceui"), demo]);
    const rows = (demo.topics!["lantern.lamps"] as { rows: { id: string }[] }).rows.map((r) => r.id);
    const zone = page.locator("[data-upload='keepers.import']");
    const file = (name: string, words: string) => ({ name, mimeType: "text/plain", buffer: Buffer.from(words, "utf8") });
    const choose = (id: string) => page.locator(`[data-focus='item:lantern.lamps/${id}']`).click();
    const uploads = () => host.received.filter((f) => f.t === "upload").map((f) => f.args);
    try {
      await openFromRail(page, "records", "demo.lamps");
      await choose(rows[0]!);
      await zone.waitFor();
      assert.equal(await zone.locator(".upload__hint").textContent(), "Drop .toml or .txt files here, or choose them.");
      // Five at once: three taken, one the space refuses, one of a wrong kind; none stops the rest.
      await zone.locator("input[type=file]").setInputFiles([
        file("one.toml", "[[keeper]]\nname = \"Maren Holt\"\n"), file("blank.txt", "# nothing here\n"),
        file("two.toml", "[[keeper]]\nname = \"Tobin Reed\"\n"), file("lamp.png", "x"),
        file("three.toml", "[[keeper]]\nname = \"Orla Venn\"\n")]);
      await zone.getByText("Accepted: one.toml, two.toml, three.toml.").waitFor();
      assert.deepEqual(await zone.locator(".row__refusal").allTextContents(),
                       [" blank.txt: No keeper in that file.", " lamp.png: not a .toml or .txt file."]);
      assert.deepEqual(uploads(), Array(4).fill({ id: rows[0] }));
      assert.equal(host.uploads.length, 4);
      assert.ok(!JSON.stringify(host.received).includes("three.toml"), "no file's name leaves the page");
      // Another row: nothing of the first one's, and its own words in the form.
      const says = page.locator(".form textarea");
      await says.fill("Lit by hand");
      await choose(rows[1]!);
      await page.waitForFunction(() => document.querySelector<HTMLTextAreaElement>(".form textarea")?.value === "");
      assert.equal(await zone.locator(".upload__status").textContent(), "");
      assert.equal(await zone.locator(".row__refusal").count(), 0);
      await says.fill("Burns low");
      await page.locator("[data-form='keepers.hire']").click();
      await page.waitForFunction(() => document.querySelector<HTMLTextAreaElement>(".form textarea")?.value === "");
      assert.deepEqual(host.received.filter((f) => f.t === "cmd" && f.name === "keepers.hire").map((f) => f.args),
                       [{ id: rows[1], name: "Burns low" }]);
      // Back at the first: its words and its files' answers, as they were.
      await choose(rows[0]!);
      await zone.getByText("Accepted: one.toml, two.toml, three.toml.").waitFor();
      assert.equal(await says.inputValue(), "Lit by hand");
      assert.deepEqual(problems, []);
      assert.deepEqual(await violations(page), []);
    } finally {
      await close();
    }
  });

  test("what is typed into a form stays for its own page until the space takes it, and a refusal stays with its " +
       "visit (D438)", async () => {
    // Two pages whose sections and forms have the same names, as EldenNet's First light and Providers have.
    const demo = space("demo");
    demo.pages = structuredClone(demo.pages);
    const at = (id: string) => demo.pages.pages.find((p) => p.id === id)!;
    const hire = structuredClone(at("demo.keepers").sections!.find((s) => s.id === "hire")!);
    at("demo.behaviour").tabs![0]!.sections.push(hire);
    const { page, close } = await fresh([space("graceui"), demo]);
    const name = page.locator(".form input").first();
    const send = page.locator("[data-form='keepers.hire']");
    const sent = () => host.received.filter((f) => f.t === "cmd" && f.name === "keepers.hire").length;
    try {
      await openFromRail(page, "demo", "demo.keepers");
      await name.fill("Orla Venn");
      await openFromRail(page, "demo", "demo.behaviour");
      assert.equal(await name.inputValue(), "");
      await name.fill("Wren Halloway");
      await openFromRail(page, "demo", "demo.keepers");
      assert.equal(await name.inputValue(), "Orla Venn");
      host.refuse.set("keepers.hire", "invalid_value");
      await send.click();
      await page.locator(".form .row__refusal").waitFor();
      await openFromRail(page, "demo", "demo.behaviour");
      assert.equal(await page.locator(".row__refusal").count(), 0);
      await openFromRail(page, "demo", "demo.keepers");
      assert.equal(await page.locator(".row__refusal").count(), 0);
      assert.equal(await name.inputValue(), "Orla Venn");
      host.refuse.delete("keepers.hire");
      const before = sent();
      await send.click();
      await page.waitForFunction(() => document.querySelector<HTMLInputElement>(".form input")?.value === "");
      assert.equal(sent(), before + 1);
      await openFromRail(page, "demo", "demo.behaviour");
      assert.equal(await name.inputValue(), "Wren Halloway");
      const stored = await page.evaluate(() => JSON.stringify({ ...localStorage }) + JSON.stringify({ ...sessionStorage }));
      assert.equal(stored.includes("Halloway"), false);
    } finally {
      host.refuse.delete("keepers.hire");
      await close();
    }
  });

  test("an answer that comes late lets go of what it answers, never of what was typed since (D475)", async () => {
    const demo = space("demo");
    const topics = structuredClone(demo.topics) as { [topic: string]: { rows: JsonObject[] } };
    const keepers = topics["lantern.keepers"]!.rows;
    keepers[1]!.ward = keepers[0]!.ward!;  // two rows whose secret is set
    const { page, close } = await fresh([space("graceui"), { ...demo, topics: topics as { [topic: string]: JsonObject } }]);
    // A command at work until told otherwise.
    const slow = (name: string) => {
      let done = () => {};
      host.working.set(name, new Promise<void>((resolve) => { done = resolve; }));
      return () => { host.working.delete(name); done(); };
    };
    const sent = (name: string) => host.received.filter((f) => f.t === "cmd" && f.name === name).length;
    const came = async (name: string, before: number) => {
      for (let i = 0; i < 100 && sent(name) === before; ++i) {
        await page.waitForTimeout(20);
      }
    };
    try {
      await openFromRail(page, "lanterns", "demo.keepers");
      // A form: the field changed since stays, the others are empty again.
      const [name, post] = [page.locator(".form input").nth(0), page.locator(".form input").nth(1)];
      await name.fill("Pell Harrow");
      await post.fill("The west stair");
      let before = sent("keepers.hire");
      let done = slow("keepers.hire");
      await page.locator("[data-form='keepers.hire']").click();
      await came("keepers.hire", before);
      await name.fill("Wren Halloway");
      done();
      await page.waitForFunction(() => document.querySelectorAll<HTMLInputElement>(".form input")[1]?.value === "");
      assert.equal(await name.inputValue(), "Wren Halloway");
      await name.fill("");
      // A row's secret: another row's field, opened meanwhile, keeps its words and the focus.
      const changes = page.locator(".table__secret").getByRole("button", { name: /^Change/ });
      await changes.first().waitFor();
      before = sent("keepers.ward");
      done = slow("keepers.ward");
      await changes.first().click();
      const field = page.locator(".table__keying input");
      await field.fill("a-first-word");
      await field.press("Enter");
      await came("keepers.ward", before);
      await changes.nth(1).click();
      await field.fill("half-a-word");
      done();
      await page.waitForTimeout(300);
      assert.equal(await field.count(), 1);
      assert.equal(await field.inputValue(), "half-a-word");
      assert.ok(await field.evaluate((e) => e === document.activeElement));
      await field.press("Escape");
    } finally {
      host.working.clear();
      await close();
    }
  });

  test("focus on what goes for a moment is back on it once it is here, unless the player has moved on (D430 to D432)",
       async () => {
    const demo = forgetful();
    demo.pages = structuredClone(demo.pages);
    const met = demo.pages.pages.find((p) => p.id === "demo.folk")!.tabs![0]!.sections[0]!;
    met.blocks[0] = { kind: "component", component: "table", topic: "lantern.met", props: { field: "kept" } };
    demo.pages.pages.find((p) => p.id === "demo.folk")!.tabs![1]!.sections[0]!.blocks.push(
      { kind: "form", command: "keepers.hire", fields: [{ id: "word", label: "A word", max: 32 }], submit: "Say" });
    const topics = demo.topics as { [topic: string]: JsonObject };
    const kept = { columns: [{ id: "what", label: "What" }, { id: "state", label: "Kept",
      switch: { on: "On", off: "Off", command: "lantern.trim", key: "id" } }],
      rows: [{ id: "word", what: "Their word", state: "Off" }] };
    const winter = { ...topics["lantern.met/winter.ivo"]!, kept };
    const { page, close } = await fresh([space("graceui"), { ...demo, topics: { ...topics,
      "lantern.met/winter.ivo": winter, "lantern.met/autumn.ivo": { kept } } as { [topic: string]: JsonObject } }]);
    const focused = () => page.evaluate(() => (document.activeElement as HTMLElement | null)?.dataset?.focus ??
      document.activeElement?.tagName ?? "");
    const until = async (want: string) => {
      for (let i = 0; i < 80 && await focused() !== want; ++i) {
        await page.waitForTimeout(25);
      }
      assert.equal(await focused(), want);
    };
    const shown = () => page.locator("main [role=tab][aria-selected=true]").textContent();
    try {
      await openFromRail(page, "records", "demo.folk");
      const sw = page.locator("main [data-focus^='cell:']");
      await sw.waitFor();
      // The space moves the season on under a focused switch: the same switch, in the season that comes.
      await sw.focus();
      const name = await focused();
      host.push("demo", "lantern.seasons", { ...topics["lantern.seasons"]!, current: "autumn" });
      await page.locator("[data-greyed]", { hasText: "Last autumn is read only." }).waitFor();
      await until(name);
      host.push("demo", "lantern.seasons", topics["lantern.seasons"]!);
      await page.locator("[role=tab]", { hasText: "What was said" }).waitFor();
      await until(name);
      // A tab gone into, and what it is shown with away for a moment: back in it, on the same stop.
      await page.locator("[role=tab]", { hasText: "What was said" }).click();
      await page.locator("[data-focus='section:said']").focus();
      host.push("demo", "lantern.met/winter.ivo", { ...winter, talk: {} });
      await until("tab:met");
      host.push("demo", "lantern.met/winter.ivo", winter);
      await until("section:said");
      assert.equal(await shown(), "What was said");
      // A form's field, whose stop is its row: the field itself again.
      const typing = () => page.evaluate(() => document.activeElement?.tagName === "INPUT" &&
        document.activeElement.closest("[data-focus^='field:']") !== null);
      await page.locator("[data-focus^='field:'] input").focus();
      host.push("demo", "lantern.met/winter.ivo", { ...winter, talk: {} });
      await until("tab:met");
      host.push("demo", "lantern.met/winter.ivo", winter);
      for (let i = 0; i < 80 && !await typing(); ++i) {
        await page.waitForTimeout(25);
      }
      assert.ok(await typing(), "in the field again");
      // Where the page stood focus it is the player's from their next key: it goes too, and focus is still somewhere.
      host.push("demo", "lantern.met/winter.ivo", { ...winter, talk: {} });
      await until("tab:met");
      await page.keyboard.press("Shift");
      host.push("demo", "lantern.met/winter.ivo", {});
      await page.locator("main [role=tab]").first().waitFor({ state: "detached" });
      await page.waitForTimeout(50);
      assert.notEqual(await focused(), "BODY");
      host.push("demo", "lantern.met/winter.ivo", winter);
      await page.locator("[role=tab]", { hasText: "What was said" }).click();
      await page.locator("[data-focus='section:said']").focus();
      // The player has moved on meanwhile: they stay where they went.
      host.push("demo", "lantern.met/winter.ivo", { ...winter, talk: {} });
      await until("tab:met");
      await page.keyboard.press("ArrowRight");
      await until("tab:notes");
      host.push("demo", "lantern.met/winter.ivo", winter);
      await page.locator("[role=tab]", { hasText: "What was said" }).waitFor();
      await page.waitForTimeout(100);
      assert.equal(await focused(), "tab:notes");
      assert.equal(await shown(), "Your notes");
      // A press on nothing while the season's list is away: focus is not put into the list when it comes.
      await page.locator(".master__row[data-key='ivo']").focus();
      host.hold("demo", "lantern.folk/autumn");
      host.push("demo", "lantern.seasons", { ...topics["lantern.seasons"]!, current: "autumn" });
      await page.locator("[data-greyed]", { hasText: "Last autumn is read only." }).waitFor();
      await page.locator(".page__desc").click();
      host.release("demo", "lantern.folk/autumn");
      await page.locator(".master__row[data-key='sib']").waitFor();
      await page.waitForTimeout(100);
      assert.equal(await focused(), "BODY");
      // Someone with nothing left once there is no season, before the list of all seasons is here: the heading
      // meanwhile, then the list's chosen row.
      await page.locator(".master__row[data-key='sib']").click();
      const last = page.locator("main .page__body [data-focus]").first();
      await last.waitFor();
      await last.focus();
      host.hold("demo", "lantern.folk_all");
      host.push("demo", "lantern.seasons", { choices: [] });
      await page.locator("main [role=tab]").first().waitFor({ state: "detached" });
      await until("H1");
      host.release("demo", "lantern.folk_all");
      await page.locator(".master__row[data-key='sib'][aria-selected=true]").waitFor();
      await until(await page.locator(".master__row[data-key='sib']").evaluate((e) => (e as HTMLElement).dataset.focus ?? e.tagName));
    } finally {
      await close();
    }
  });

  test("neither Restore nor Reset where nothing is saved, and focus on Save when they go (D436)", async () => {
    const demo = space("demo");
    const note = (demo.topics ?? {})["lantern.note/harbour-mouth"] as JsonObject;
    const { page, close } = await fresh([space("graceui"), demo]);
    const parts = () => page.locator("[data-editor-part]").evaluateAll((all) =>
      all.map((b) => (b as HTMLElement).dataset.editorPart).filter((p) => ["save", "check", "restore", "reset"].includes(p!)));
    try {
      await openFromRail(page, "records", "demo.lamps");
      await page.locator("[role=tab]", { hasText: "Your notes" }).click();
      await page.locator("[data-editor-part=reset]").focus();
      assert.deepEqual(await parts(), ["save", "check", "restore", "reset"]);
      // The player's file gone, by their own press or another's: the two buttons go, and focus stays in the bar.
      host.push("demo", "lantern.note/harbour-mouth", { ...note, saved: false });
      await page.locator("[data-editor-part=reset]").waitFor({ state: "detached" });
      assert.deepEqual(await parts(), ["save", "check"]);
      assert.equal(await page.evaluate(() => (document.activeElement as HTMLElement).dataset.editorPart), "save");
      // Something typed can be let go of all the same.
      await page.locator(".editor input.field").first().fill("Another name");
      await page.locator("[data-editor-part=reset]").waitFor();
      assert.deepEqual(await parts(), ["save", "check", "reset"]);
    } finally {
      await close();
    }
  });

  test("a page says nothing of what is on its way for a moment, and then does (D437)", async () => {
    const demo = space("demo");
    const topics = { ...demo.topics } as { [topic: string]: JsonObject };
    const { page, close } = await fresh([space("graceui"), { ...demo, topics }]);
    const seen = () => page.locator("main .empty__line").evaluateAll((all) =>
      all.filter((e) => getComputedStyle(e).visibility === "visible" && /Nothing to show/.test(e.textContent!)).length);
    try {
      await page.evaluate(() => {
        // Every "Nothing to show." drawn visible at a frame's end, from now on.
        const w = window as unknown as { __said: number };
        w.__said = 0;
        const look = () => {
          w.__said += [...document.querySelectorAll("main .empty__line")].filter((e) =>
            getComputedStyle(e).visibility === "visible" && /Nothing to show/.test(e.textContent!)).length;
          requestAnimationFrame(look);
        };
        look();
      });
      for (const [category, id] of [["records", "demo.log"], ["lanterns", "demo.overview"], ["lanterns", "demo.keepers"],
                                    ["lanterns", "demo.overview"]] as const) {
        await openFromRail(page, category, id);
        await page.waitForTimeout(400);
      }
      assert.equal(await page.evaluate(() => (window as unknown as { __said: number }).__said), 0);
      // One that does not come: said, after the moment.
      await openFromRail(page, "lanterns", "demo.keepers");
      host.hold("demo", "lantern.status");
      await openFromRail(page, "lanterns", "demo.overview");
      await page.waitForTimeout(500);
      assert.ok(await seen() > 0);
    } finally {
      await close();
    }
  });

  test("nor of what it has yet to ask for, when pages are turned faster than the pace lets it ask (D474)", async () => {
    const { page, close } = await fresh([space("graceui"), space("demo")]);
    try {
      await page.evaluate(() => {
        const w = window as unknown as { __said: number; __asking: number };
        w.__said = 0;
        w.__asking = 0;  // the longest the page waited with a topic to ask for, in ms
        let since = 0;
        const look = (now: number) => {
          w.__said += [...document.querySelectorAll("main .empty__line")].filter((e) =>
            getComputedStyle(e).visibility === "visible" && /Nothing to show/.test(e.textContent!)).length;
          since = document.documentElement.hasAttribute("data-asking") ? since || now : 0;
          w.__asking = Math.max(w.__asking, since ? now - since : 0);
          requestAnimationFrame(look);
        };
        requestAnimationFrame(look);
      });
      const waited = () => page.evaluate(() => (window as unknown as { __asking: number }).__asking);
      // A category's name opens its first page: turned by the page itself, one a frame, so that a slow machine turns
      // them as fast as a quick one.
      for (let i = 0; i < 20 && await waited() < 400; ++i) {
        await page.evaluate(async () => {
          for (let k = 0; k < 12 && !document.documentElement.hasAttribute("data-asking"); ++k) {
            document.querySelector<HTMLElement>(`[data-rail='category:${k % 2 === 0 ? "records" : "lanterns"}']`)?.click();
            await new Promise((done) => requestAnimationFrame(done));
          }
        });
        await page.waitForTimeout(500);
      }
      assert.ok(await waited() >= 400, "a page was turned to with the second's frames spent, and waited to ask");
      await openFromRail(page, "lanterns", "demo.overview");
      await page.locator("main .tiles").waitFor();
      await page.waitForFunction(() => !document.documentElement.hasAttribute("data-asking"));  // each asked for in its turn
      assert.equal(await page.evaluate(() => (window as unknown as { __said: number }).__said), 0);
    } finally {
      await close();
    }
  });

  test("tiles as wide as each other, as many a row as fit, and a line each on a phone; a figure and its unit never " +
       "broken (D433, D454)", async () => {
    const demo = space("demo");
    const status = (demo.topics ?? {})["lantern.status"] as JsonObject;
    const tiles = [["Calls", "31", ""], ["Tokens in", "21,480", ""], ["Tokens out", "1,322", ""], ["Failures", "3", ""],
                   ["Half the answers start within", "1.24 s", ""], ["Cost, in the provider\u2019s unit", "0.0187", "for 19 calls"]]
      .map(([label, value, unit]) => (unit === "" ? { label, value } : { label, value, unit }));
    const { page, close } = await fresh([space("graceui"), { ...demo,
      topics: { ...demo.topics, "lantern.status": { ...status, tiles } as JsonObject } }]);
    try {
      await openFromRail(page, "lanterns", "demo.overview");
      await page.locator(".tile").nth(5).waitFor();
      const boxes = () => page.locator(".tile").evaluateAll((all) => all.map((t) => {
        const r = t.getBoundingClientRect();
        return { top: Math.round(r.top), left: Math.round(r.left), width: Math.round(r.width), height: r.height };
      }));
      await page.setViewportSize({ width: 1600, height: 900 });
      await page.waitForTimeout(100);
      const wide = await boxes();
      assert.equal(new Set(wide.map((b) => b.top)).size, 1, "one row");
      assert.ok(Math.max(...wide.map((b) => b.width)) - Math.min(...wide.map((b) => b.width)) <= 1, "of one width");
      await page.setViewportSize({ width: 390, height: 844 });
      await page.waitForTimeout(100);
      const narrow = await boxes();
      assert.equal(new Set(narrow.map((b) => b.top)).size, 6, "a line each");
      assert.ok(narrow.slice(0, 4).every((b) => b.height < 56), `short lines: ${narrow.map((b) => Math.round(b.height))}`);
      // At every width round the change from tiles to lines: one column of lines below it, and nothing runs out.
      const wrong = await page.evaluate(async () => {
        const block = document.querySelector<HTMLElement>(".block--component:has(> .tiles)")!;
        const out: string[] = [];
        for (let w = 180; w <= 262; w += 1) {
          block.style.width = `${w}px`;
          await new Promise((r) => requestAnimationFrame(r));
          const tiles = [...block.querySelectorAll<HTMLElement>(".tile")];
          const right = block.getBoundingClientRect().right;
          const columns = new Set(tiles.map((t) => Math.round(t.getBoundingClientRect().left))).size;
          const lines = getComputedStyle(tiles[0]!).flexDirection === "row";
          const over = tiles.some((t) => t.scrollWidth > t.clientWidth + 1 || [t, ...t.children].some((e) =>
            e.getBoundingClientRect().right > right + 1));
          // A figure on one line, and its unit on one: that line or the next.
          const broken = [...block.querySelectorAll(".tile__value")].some((v) => [v.firstChild!, v.querySelector(".tile__unit")]
            .some((n) => {
              const range = document.createRange();
              return n !== null && (range.selectNodeContents(n), new Set([...range.getClientRects()].map((q) => q.top)).size > 1);
            }));
          if (over || broken || (lines && columns !== 1) || lines !== w < 236) {
            out.push(`${w}: ${lines ? "lines" : "tiles"}, ${columns} column(s)${over ? ", over" : ""}${broken ? ", broken" : ""}`);
          }
        }
        block.style.width = "";
        return out;
      });
      assert.deepEqual(wrong, []);
    } finally {
      await close();
    }
  });

  test("a list page with a scope (1.36): what comes and goes takes neither the tab nor the focus from the player (D431, " +
       "D432)", async () => {
    const demo = forgetful();
    const topics = demo.topics as { [topic: string]: JsonObject };
    const { page, close } = await fresh([space("graceui"), demo]);
    const strip = () => page.evaluate(() => [...document.querySelectorAll("main [role=tab]")]
      .map((t) => `${t.textContent?.trim()}${t.getAttribute("aria-selected") === "true" ? "*" : ""}`).join(" | "));
    const focused = () => page.evaluate(() => document.activeElement?.getAttribute("data-focus") ??
      document.activeElement?.getAttribute("data-key") ?? document.activeElement?.tagName ?? "");
    const until = async (want: string, what: () => Promise<string>) => {
      for (let i = 0; i < 60 && await what() !== want; ++i) {
        await page.waitForTimeout(25);
      }
      assert.equal(await what(), want);
    };
    const row = (key: string) => page.locator(`.master__row[data-key='${key}']`);
    try {
      await openFromRail(page, "records", "demo.folk");
      await until("How they were* | What was said | Your notes", strip);
      // Someone with notes alone, being written on, is met: the tab comes, and the words go on where they were typed.
      await row("wren").click();
      const brief = page.locator(".editor[data-editor='lantern.note/wren'] [data-field=brief] input");
      await brief.click();
      await page.keyboard.type("Counts ");
      host.push("demo", "lantern.met/winter.wren", topics["lantern.met/winter.mabel"]!);
      await until("How they were | Your notes*", strip);
      await page.keyboard.type("the carts");
      assert.equal(await brief.inputValue(), "Counts the carts");
      // The name of a tab that goes, and the strip with it: the first stop of the one shown.
      await row("ivo").click();
      await until("How they were | What was said | Your notes*", strip);
      await page.locator("[role=tab]", { hasText: "How they were" }).click();
      const quiet = { facts: topics["lantern.met/winter.ivo"]!.facts! };
      host.push("demo", "lantern.met/winter.ivo", quiet);
      await until("How they were* | Your notes", strip);
      assert.equal(await focused(), "tab:met");
      host.push("demo", "lantern.note/ivo", {});
      await until("", strip);
      await until("section:met", focused);
      host.push("demo", "lantern.note/ivo", topics["lantern.note/ivo"]!);
      host.push("demo", "lantern.met/winter.ivo", topics["lantern.met/winter.ivo"]!);
      await until("How they were* | What was said | Your notes", strip);
      // Up and down the list, again and again: the detail is never blank, nor the strip gone for a row that has one.
      await page.evaluate(() => {
        const w = globalThis as unknown as { blanks: number };
        w.blanks = 0;
        new MutationObserver(() => {
          const shown = document.querySelector("main .detail .card[data-section]") !== null;
          w.blanks += shown ? 0 : 1;
        }).observe(document.querySelector("main")!, { childList: true, subtree: true });
      });
      for (const key of ["mabel", "ivo", "mabel", "ivo", "wren", "ivo"]) {
        await row(key).click();
        await page.locator(`.master__row[data-key='${key}'][aria-selected=true]`).waitFor();
        await page.waitForTimeout(60);
      }
      assert.equal(await page.evaluate(() => (globalThis as unknown as { blanks: number }).blanks), 0);
      // The season taken away with focus in its list: on the same row of the plain one.
      await until("item:lantern.folk/ivo", focused);
      host.push("demo", "lantern.seasons", { choices: [] });
      await row("sib").waitFor();
      await until("item:lantern.folk/ivo", focused);
      assert.equal(await page.locator(".master__row[aria-selected=true]").getAttribute("data-key"), "ivo");
    } finally {
      await close();
    }
  });

  test("a list page with a scope before its scope comes (1.36, D431): the plain list after a moment, not at once, and " +
       "the season's when it does", async () => {
    host = await startHost(DIST, builtinSpaces());
    host.hold("demo", "lantern.seasons");
    const { page, close } = await openPage(browser, host);
    const names = async () => (await page.locator(".master__row .master__name").allTextContents()).join(", ");
    try {
      await openFromRail(page, "records", "demo.folk");
      await page.locator(".master__row").first().waitFor();
      assert.equal(await names(), "Ivo Farrow, Mabel Croft, Sib Harrow, Wren Tolley");
      await page.locator(".master__row[data-key='sib']").click();
      await page.locator(".master__row[data-key='mabel']").click();
      host.release("demo", "lantern.seasons");
      await page.locator("[data-section='met'] .kv__value", { hasText: "Short of sleep" }).waitFor();
      assert.equal(await names(), "Ivo Farrow, Mabel Croft, Wren Tolley");
      assert.equal(await page.locator(".master__row[aria-selected=true]").getAttribute("data-key"), "mabel");
    } finally {
      await close();
      await host.close();
    }
  });

  test("a section that comes and goes with its topic (1.37, D443): silent without, the page's end waiting for it a moment " +
       "alone, and focus kept through it", async () => {
    // The demo's own, moved over the roster, so that something stands under it.
    const spaces = builtinSpaces();
    const demo = spaces.find((s) => s.pages.space === "demo")!;
    demo.pages = structuredClone(demo.pages);
    const sections = demo.pages.pages.find((p) => p.id === "demo.keepers")!.sections!;
    sections.splice(1, 0, sections.pop()!);
    assert.equal(sections[1]!.id, "order");
    const oils = structuredClone((demo.topics ?? {})["lantern.oils"]) as JsonObject;
    host = await startHost(DIST, spaces);
    host.hold("demo", "lantern.oils");
    const { page, close } = await openPage(browser, host);
    const cards = () => page.locator("main [data-section]").evaluateAll((els) => els.map((e) => (e as HTMLElement).dataset.section).join());
    try {
      await openFromRail(page, "lanterns", "demo.keepers");
      const all = "roster,order,hire,oil,roster_file";
      const without = "roster,hire,oil,roster_file";
      await page.waitForFunction((want) =>
        [...document.querySelectorAll<HTMLElement>("main [data-section]")].map((e) => e.dataset.section).join() === want, without);
      host.release("demo", "lantern.oils");
      await page.locator("[data-section='order']").waitFor();
      assert.equal(await cards(), all);
      for (const nothing of [null, false, 0, "", [], {}]) {
        host.push("demo", "lantern.oils", { ...oils, order: nothing } as never);
        await page.locator("[data-section='order']").waitFor({ state: "detached" });
        assert.equal(await cards(), without);
        host.push("demo", "lantern.oils", oils as never);
        await page.locator("[data-section='order']").waitFor();
      }
      // A setting searched for is found under where the page ends, and focus waits in its list for the choices.
      await openFromRail(page, "lanterns", "demo.behaviour");
      host.hold("demo", "lantern.oils");
      await page.keyboard.press("/");
      await page.keyboard.type("oil");
      await page.locator("#search-results [role=option]").first().waitFor();
      await page.locator("#search-results [role=option]", { hasText: "Keepers › OilDemo" }).first().click();
      const at = () => page.evaluate(() => (document.activeElement?.closest<HTMLElement>("[data-focus]"))?.dataset.focus ?? "");
      const focusOn = (name: string) => page.waitForFunction((n) =>
        document.activeElement?.closest<HTMLElement>("[data-focus]")?.dataset.focus === n, name);
      await focusOn("setting:lantern.oil_kind");
      host.release("demo", "lantern.oils");
      await page.waitForFunction(() => document.querySelectorAll("[data-row='setting:lantern.oil_kind'] option").length === 3);
      assert.equal(await at(), "setting:lantern.oil_kind");
      // Known already, the page opens whole, and never without what it ends above.
      await openFromRail(page, "lanterns", "demo.behaviour");
      await page.evaluate(() => {
        const seen: string[] = [];
        (window as unknown as { seen: string[] }).seen = seen;
        new MutationObserver(() => {
          const page = document.querySelector<HTMLElement>("main[data-page='demo.keepers']");
          if (page !== null) {
            seen.push([...page.querySelectorAll<HTMLElement>("[data-section]")].map((e) => e.dataset.section).join());
          }
        }).observe(document.body, { childList: true, subtree: true });
      });
      await openFromRail(page, "lanterns", "demo.keepers");
      await page.locator("[data-section='order']").waitFor();
      const seen = await page.evaluate(() => (window as unknown as { seen: string[] }).seen);
      assert.ok(!seen.includes(without), `never drawn without it first: ${JSON.stringify([...new Set(seen)])}`);
      // Focus in one that goes, in a flow's step: the next stop of the page's own or the one before, and back in it.
      await openFlow(page, host);
      await stepTo(page, host, "flame");
      const grade = page.locator("[data-row='shortcut:lantern.oil_grade'] [data-control]");
      await grade.waitFor();
      await grade.focus();
      host.push("demo", "lantern.oils", { ...oils, stock: null } as never);
      await page.locator("[data-section='oil']").waitFor({ state: "detached" });
      const stood = await at();
      assert.ok(stood !== "" && !stood.startsWith("flow:"), `focus stands on the page's own: "${stood}"`);
      host.push("demo", "lantern.oils", oils as never);
      await grade.waitFor();
      await focusOn("shortcut:lantern.oil_grade");
      assert.deepEqual(await violations(page), []);
    } finally {
      await close();
      await host.close();
    }
  });

  test("a picker beside a picker, a picker's own words for no choices, and a field's example (1.37, D444, D445)", async () => {
    const { page, close } = await fresh(undefined, { width: 1440, height: 900 });
    const place = (selector: string) => page.locator(selector).evaluate((e) => {
      const r = e.getBoundingClientRect();
      return { top: Math.round(r.top), left: Math.round(r.left), right: Math.round(r.right), width: Math.round(r.width) };
    });
    const oils = structuredClone((space("demo").topics ?? {})["lantern.grades"]) as JsonObject;
    try {
      for (const kind of ["setting", "shortcut"]) {
        if (kind === "setting") {
          await openFromRail(page, "lanterns", "demo.keepers");
        } else {
          await openFlow(page, host);
          await stepTo(page, host, "flame");
        }
        const [first, second] = ["oil_kind", "oil_grade"].map((key) => `[data-row='${kind}:lantern.${key}']`) as [string, string];
        await page.locator(`${second} select`).waitFor();
        const [a, b] = [await place(first), await place(second)];
        assert.ok(a.top === b.top && b.left >= a.right, JSON.stringify([kind, a, b]));
        const [one, two] = [await place(`${first} select`), await place(`${second} select`)];
        assert.ok(one.top === two.top && one.width === two.width && one.width >= 160, JSON.stringify([kind, one, two]));
        assert.equal(await page.locator(`${second} .lives-in`).count(), 0);
        assert.equal(await page.getByRole("combobox", { name: "Grade The oil's grade" }).count(), 1);
        assert.deepEqual(await accessibilityProblems(page), []);
        await page.setViewportSize({ width: 390, height: 844 });
        // Once the page has laid itself out again for the phone: the pair one under the other, each its row's width.
        await page.waitForFunction(([one, two]) => {
          const [over, under] = [one, two].map((it) => document.querySelector(it!)?.getBoundingClientRect());
          return over !== undefined && under !== undefined && under.top >= over.bottom && over.left === under.left && over.width > 200;
        }, [first, second]);
        assert.equal(await page.getByRole("combobox", { name: "The oil's grade", exact: true }).count(), 1);
        await page.waitForFunction(() => document.documentElement.scrollWidth <= innerWidth);
        await page.setViewportSize({ width: 1440, height: 900 });
      }
      await openFromRail(page, "lanterns", "demo.keepers");
      const row = "[data-row='setting:lantern.oil_grade']";
      await page.locator(`${row} select`).selectOption("lamp");
      await page.waitForFunction((r) => document.querySelector<HTMLSelectElement>(`${r} select`)?.value === "lamp", row);
      host.push("demo", "lantern.grades", { ...oils, choices: [] } as never);
      await page.locator(`${row} .row__none`).waitFor();
      assert.equal(await page.locator(`${row} .row__none`).textContent(), "The store has no grades of this oil.");
      assert.equal(await page.locator(`${row} .picker--empty`).textContent(), "lamp");
      host.push("demo", "lantern.grades", { choices: [], empty: "x".repeat(121) } as never);
      await page.locator(`${row} .row__none`, { hasText: "Nothing to choose from yet" }).waitFor();
      assert.ok(await page.locator(`${row} .row__none`).isVisible(), "beside a value, the words are under it");
      // With nothing chosen the words stand in the box, in GraceUI's face, and once alone; too long for it, under the row
      // as before (D447).
      await page.locator(`${row} .reset`).click();
      await page.locator(`${row} select[data-says]`).waitFor();
      assert.equal(await page.locator(`${row} select`).textContent(), "Nothing to choose from yet");
      assert.equal(await page.locator(`${row} .row__none`).isVisible(), false);
      const own = await page.locator(`${row} .row__none`).getAttribute("id") ?? "";
      assert.ok(!(await page.locator(`${row} select`).getAttribute("aria-describedby"))?.split(" ").includes(own));
      assert.match(await page.locator(`${row} select`).evaluate((e) => getComputedStyle(e).fontFamily), /Noto Sans/);
      const wide = await place(`${row} select`);
      assert.ok(wide.width >= 280, `the boxes share what the words leave: ${wide.width}`);
      host.push("demo", "lantern.grades", { choices: [], empty: "Order some on the harbour's own page, and it lists them here." } as never);
      await page.locator(`${row} select:not([data-says])`).waitFor();
      assert.equal(await page.locator(`${row} select`).textContent(), "Default");
      assert.ok(await page.locator(`${row} .row__none`).isVisible());
      assert.ok((await page.locator(`${row} select`).getAttribute("aria-describedby"))?.split(" ").includes(own));
      host.push("demo", "lantern.grades", { choices: [], empty: "Order some first." } as never);
      await page.locator(`${row} select[data-says]`, { hasText: "Order some first." }).waitFor();
      // The example, and a long field as wide as in game on its label's line.
      const [name, post] = ["name", "post"].map((id) => `[data-focus='field:hire/0/${id}'] input`) as [string, string];
      assert.equal(await page.locator(name).getAttribute("placeholder"), "Ada Wickward");
      const [short, long, label] = [await place(name), await place(post), await place("[data-focus='field:hire/0/post'] label")];
      assert.ok(long.width > 1.5 * short.width && long.width <= 2 * short.width + 1 && label.right <= long.left && long.right === short.right,
                JSON.stringify([short, long, label]));
      await page.locator("[data-form='keepers.hire']").click();
      for (let i = 0; i < 100 && !host.received.some((f) => f.t === "cmd" && f.name === "keepers.hire"); ++i) {
        await page.waitForTimeout(20);
      }
      const sent = host.received.find((f) => f.t === "cmd" && f.name === "keepers.hire") as { args?: JsonObject } | undefined;
      assert.deepEqual(sent?.args, { name: "", post: "", notes: "" });
      assert.deepEqual(await lowContrast(page), []);
      assert.deepEqual(await violations(page), []);
    } finally {
      await close();
    }
  });

  test("a phone's window (G9, D390): no page of either space scrolls sideways, a setting's control under its label and " +
       "its help the row's whole width", async () => {
    const { page, close } = await fresh(everyPage());
    try {
      const wrong: string[] = [];
      const walked: string[] = [];
      for (const { pages } of builtinSpaces()) {
        for (const category of pages.categories) {
          await openFromRail(page, category.id, category.pages[0]!);
          for (const id of category.pages) {
            if ((await page.locator(`[data-rail="page:${id}"]`).count()) > 0) {  // not one of a later increment
              await openFromRail(page, category.id, id);
              wrong.push(...(await sideways(page)).map((words) => `${id}: ${words}`));
              walked.push(id);
            }
          }
        }
      }
      // A flow (D278) is outside the rail: each of its steps, its marks in one row and the current one's name under
      // them (D396), its buttons' words whole.
      await openFlow(page, host);
      const setup = everyPage().flatMap((s) => s.pages.pages).find((p) => p.id === "demo.setup");
      const steps = (setup?.tabs ?? []).map((t) => t.id);
      assert.ok(steps.length >= 3);
      for (const step of steps) {
        await stepTo(page, host, step);
        wrong.push(...(await sideways(page)).map((words) => `demo.setup#${step}: ${words}`));
      }
      await page.setViewportSize({ width: 390, height: 844 });
      const rows = await page.locator(".flow-step__mark").evaluateAll((marks) =>
        new Set(marks.map((mark) => Math.round(mark.getBoundingClientRect().top))).size);
      assert.equal(rows, 1, "the steps' marks in one row");
      const name = await page.locator(".flow-step.is-current .flow-step__name").boundingBox();
      const mark = await page.locator(".flow-step.is-current .flow-step__mark").boundingBox();
      assert.ok(name && mark && name.y >= mark.y + mark.height - 1 && name.width > 20);
      const beside = await page.locator(".page__line").evaluate((line) => {  // the help mark by its title, on two lines
        const [title, help] = [".page__title", ".help-mark"].map((s) => line.querySelector(s)?.getBoundingClientRect());
        return title !== undefined && help !== undefined && help.left >= title.right && help.top < title.bottom;
      });
      assert.ok(beside, "the help mark beside the title");
      assert.deepEqual(await accessibilityProblems(page), []);
      await page.setViewportSize({ width: 1920, height: 1080 });
      assert.deepEqual(wrong, []);
      assert.ok(walked.length >= 12, `every page walked: ${walked.join(" ")}`);
      await openFromRail(page, "lanterns", "demo.behaviour");
      const row = page.locator("[data-row='setting:lantern.brightness']");
      // All four read in one breath, once the rail has followed the window.
      const boxes = async () => {
        await row.hover();
        return row.evaluate((el) => {
          const of = (selector: string) => {
            const { x, y, width, height } = (el.querySelector(selector) ?? el).getBoundingClientRect();
            return { x, y, width, height };
          };
          return { row: of(":scope"), label: of(".row__label"), control: of(".row__control"), help: of(".row__help") };
        });
      };
      const wide = await boxes();
      assert.ok(wide.control.x > wide.label.x + wide.label.width && wide.control.y < wide.label.y + wide.label.height);
      assert.ok(wide.help.y >= wide.control.y + wide.control.height - 1 && wide.help.width >= wide.row.width - 2);
      await page.setViewportSize({ width: 390, height: 844 });
      await railIs(page, true);
      const narrow = await boxes();
      assert.ok(narrow.control.y >= narrow.label.y + narrow.label.height - 1);
      assert.ok(narrow.help.y >= narrow.control.y + narrow.control.height - 1);
      assert.ok(narrow.control.x + narrow.control.width <= narrow.row.x + narrow.row.width + 1);
    } finally {
      await close();
    }
  });

  test("a tablet's window (D398): the top bar in one row, its icons named, and a switch beside its label", async () => {
    const { page, close } = await fresh(builtinSpaces());
    try {
      await openFromRail(page, "lanterns", "demo.behaviour");
      for (const width of [820, 1100, 1200]) {
        await page.setViewportSize({ width, height: 900 });
        await page.locator(".rail[data-collapsed]").waitFor();
        const middles = await page.locator(".topbar .search, .topbar__right > *").evaluateAll((els) =>
          els.map((el) => { const r = el.getBoundingClientRect(); return (r.top + r.bottom) / 2; }));
        assert.ok(Math.max(...middles) - Math.min(...middles) < 4, `one row at ${width} px: ${middles.join(" ")}`);
        assert.match((await page.locator("[data-shortcut='ui.menu.theme']").getAttribute("aria-label")) ?? "", /^Theme: /);
        assert.equal(await page.locator(".quick .topbar__control").textContent(), "Quick switches");
        const apart = await page.locator("main .row").evaluateAll((rows) => rows
          .filter((row) => row.querySelector(".row__control > .switch-wrap") !== null)
          .map((row) => {
            const [label, control] = [".row__label", ".switch"].map((s) => row.querySelector(s)!.getBoundingClientRect());
            return control!.top >= label!.bottom;
          }));
        assert.ok(apart.length > 0 && apart.every((under) => !under), `switches beside their labels at ${width} px`);
        assert.deepEqual(await accessibilityProblems(page), []);
      }
    } finally {
      await close();
    }
  });

  test("the top bar stays as high as it is while the search has words (D514): nothing below it moves", async () => {
    const { page, close } = await fresh(builtinSpaces());
    try {
      for (const width of [1480, 820, 390]) {
        await page.setViewportSize({ width, height: 900 });
        const heights = () => page.evaluate(() => [".topbar", ".search"].map((s) =>
          document.querySelector(s)!.getBoundingClientRect().height));
        await page.locator(".search__field").fill("");
        await page.locator(".search__clear").waitFor({ state: "detached" });
        const empty = await heights();
        await page.locator(".search__field").fill("wick");
        await page.locator(".search__clear").waitFor();
        assert.deepEqual(await heights(), empty, `at ${width} px`);
        const clear = (await page.locator(".search__clear").boundingBox())!;
        assert.ok(clear.width >= 24 && clear.height >= 24, `a button to press at ${width} px: ${clear.width} by ${clear.height}`);
      }
    } finally {
      await close();
    }
  });

  test("long words give way (D414): a filter's choices to its list's width, a scope's to the top bar's one row", async () => {
    const spaces = builtinSpaces();
    const demo = spaces.find((s) => s.pages.space === "demo")!;
    const long = "Everything that burns behind glass, from the harbour wall to the far lights";
    const guides = structuredClone(demo.topics!["lantern.guides"]) as { rows: { about: string[] }[] };
    guides.rows[0]!.about = [long];
    demo.topics!["lantern.guides"] = guides as never;
    const seasons = structuredClone(demo.topics![demo.pages.scope!.topic]) as { choices: { label: string }[] };
    seasons.choices[0]!.label = "This winter, the longest that the lantern's keepers can remember";
    demo.topics![demo.pages.scope!.topic] = seasons as never;
    const { page, close } = await fresh(spaces);
    try {
      const box = (selector: string) => page.locator(selector).first().evaluate((el) => {
        const r = el.getBoundingClientRect();
        return { top: r.top, right: r.right, middle: (r.top + r.bottom) / 2, width: r.width };
      });
      const railOpen = async (open: boolean) => {
        // A new width closes or opens it by itself a moment later, so what it is counts once it has stayed so.
        for (let tries = 0, held = 0; held < 4; ++tries) {
          assert.ok(tries < 200, `the rail does not stay ${open ? "open" : "closed"}`);
          if ((await page.locator(".rail[data-collapsed]").count() === 0) === open) {
            ++held;
          } else {
            held = 0;
            await page.locator(".rail button[aria-label*='rail']").first().click();
          }
          await new Promise((done) => setTimeout(done, 50));
        }
      };
      const apart = async (where: string) => {
        const past = await page.locator("main .filter-bar__part").evaluateAll((parts) => parts.map((part) =>
          Math.round(part.lastElementChild!.getBoundingClientRect().right - part.getBoundingClientRect().right)));
        assert.ok(past.length > 0 && past.every((by) => by < 1), `${where}: ${past.join(" ")}`);
      };
      await openFromRail(page, "lanterns", "demo.keepers");  // short names, side by side
      await page.locator("main .filter-bar select").first().waitFor();
      for (const width of [1440, 390]) {
        await page.setViewportSize({ width, height: 900 });
        await railIs(page, width < 600);
        await apart(`the keepers' at ${width} px`);
      }
      await page.setViewportSize({ width: 1440, height: 900 });
      await railIs(page, false);  // open again by itself, before anything presses its button
      await openFromRail(page, "records", "demo.handbook");
      await page.locator(".master .filter-bar select").first().waitFor();
      for (const width of [1440, 1210, 1024, 390]) {
        await page.setViewportSize({ width, height: 900 });
        const list = await box(".master");
        // Each control within its own part, so that it runs into no neighbour's label (D416).
        await apart(`the handbook's at ${width} px`);
        for (const control of ["select", "input"]) {
          const { right } = await box(`.master .filter-bar ${control}`);
          assert.ok(right <= list.right, `${control} at ${width} px: ${right} past the list's ${list.right}`);
        }
      }
      await page.setViewportSize({ width: 1440, height: 900 });
      await railIs(page, false);
      await openFromRail(page, "records", "demo.lightings");
      await page.locator("select[data-scope]").waitFor();
      for (const [width, open] of [[1440, true], [1210, true], [1210, false], [1024, false], [820, false]] as const) {
        await page.setViewportSize({ width, height: 900 });
        await railOpen(open);
        const middles = await page.locator(".topbar .search, .topbar__right > *").evaluateAll((els) =>
          els.map((el) => { const r = el.getBoundingClientRect(); return (r.top + r.bottom) / 2; }));
        assert.ok(Math.max(...middles) - Math.min(...middles) < 4, `one row at ${width} px: ${middles.join(" ")}`);
        assert.ok((await box(".topbar__scope")).width >= 120 && (await box(".search")).width >= 120, `room at ${width}`);
      }
      // A phone's two rows keep the room a single one has above it.
      await page.setViewportSize({ width: 390, height: 844 });
      await railIs(page, true);
      assert.ok((await box(".search")).top >= 4);
      assert.equal(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth), true);
    } finally {
      await close();
    }
  });

  test("a table's row on a phone (D397): its other words under its first, then its key's field and its buttons, which " +
       "work as beside it, and back beside it in a wide window", async () => {
    const { page, close } = await fresh();
    try {
      await openFromRail(page, "demo", "demo.keepers");
      const table = page.locator("main .table").first();
      await table.locator("tbody tr").first().waitFor();
      const laid = () => table.evaluate((el) => ({
        heads: [...el.querySelectorAll("thead th")].map((th) => th.textContent),
        rows: [...el.querySelectorAll("tbody > tr")].map((tr) => ({
          cells: tr.children.length, under: tr.querySelector(".table__under")?.textContent ?? null,
          below: tr.querySelector(".table__below")?.textContent ?? null,
        })),
      }));
      const wide = await laid();
      assert.deepEqual(wide.heads, ["Details", "Keeper", "Post", "Ward word", "Actions"]);
      assert.ok(wide.rows.every((row) => row.cells === 5 && row.under === null && row.below === null));
      await page.setViewportSize({ width: 390, height: 844 });
      await railIs(page, true);
      await table.locator(".table__below").first().waitFor();
      const phone = await laid();
      assert.deepEqual(phone.heads, ["Details", "Keeper"]);
      assert.deepEqual(phone.rows.map((row) => row.under), ["North light", "Harbour wall", "Store room"]);
      assert.deepEqual(phone.rows.map((row) => row.below?.startsWith("Ward word") && row.below.endsWith("Dismiss")),
                       [true, true, true]);
      assert.match(phone.rows[2]?.below ?? "", /Not needed/);
      assert.deepEqual(await accessibilityProblems(page), []);
      // The field and the button within the card, named by their row, and sent as beside it (invariant 5).
      const sent = (name: string) => host.received.filter((f) => f.t === "cmd" && f.name === name);
      const field = table.getByRole("textbox", { name: "Ward word: Tamsin Reed" });
      const box = await field.boundingBox();
      assert.ok(box && box.x + box.width <= 390 && box.width > 120, `the field: ${JSON.stringify(box)}`);
      await field.fill("an-invented-word");
      await field.press("Enter");
      await table.getByRole("button", { name: "Dismiss: Tamsin Reed" }).click();
      await page.locator("dialog[open] [data-confirm='dismiss']").click();
      for (let i = 0; i < 40 && sent("keepers.dismiss").length < 1; ++i) {
        await page.waitForTimeout(50);
      }
      assert.deepEqual(sent("keepers.ward").map((f) => f.args), [{ id: "k2", value: "an-invented-word" }]);
      assert.deepEqual(sent("keepers.dismiss").map((f) => f.args), [{ id: "k2", confirm: true }]);
      assert.equal(await field.inputValue(), "");
      // Its drawer still says each with its label, whole.
      await table.locator("[data-drawer='k3']").click();
      assert.match((await table.locator(".table__drawer").textContent()) ?? "", /Post\s*Store room/);
      await table.locator("[data-drawer='k3']").click();
      await page.setViewportSize({ width: 1920, height: 1080 });
      await railIs(page, false);
      await table.locator("th.table__actions").waitFor({ state: "attached" });
      assert.deepEqual(await laid(), wide);
    } finally {
      await close();
    }
  });

  test("a table whose card has no width for a moment, as when a window narrows before the rail collapses, never " +
       "holds the page's thread (D395; 0.2.146 froze)", async () => {
    const { page, close } = await fresh(builtinSpaces());
    let answered = true;
    try {
      await openFromRail(page, "lanterns", "demo.keepers");
      await page.locator(".table-box > .table").first().waitFor();
      const width = async (px: string) => {
        // Asked in one breath and answered in another: a thread that never comes back answers nothing.
        const asked = page.evaluate((value) => {
          for (const box of document.querySelectorAll<HTMLElement>(".table-box")) {
            box.style.width = value;
          }
          return new Promise<boolean>((done) => setTimeout(() => done(true), 50));
        }, px);
        answered = await Promise.race([asked, new Promise<boolean>((done) => setTimeout(() => done(false), 8000))]);
        assert.ok(answered, `the page answers with its tables ${px === "" ? "as wide as their card" : px} wide`);
      };
      const moved = () => page.locator(".table-box > .table").first().getAttribute("data-moved");
      const before = await moved();
      for (const px of ["0px", "", "1px", "0px", "120px", "0px", ""]) {
        await width(px);
      }
      assert.equal(await moved(), before);  // and is laid out as it was
    } finally {
      if (answered) {
        await close();  // a page that never answers would hold its close too
      }
    }
  });

  test("a phone's window (D394): the top bar in two rows at 390 px, its icons named, and what opens over a page " +
       "within it", async () => {
    const { page, close } = await fresh(builtinSpaces());
    try {
      await openFromRail(page, "lanterns", "demo.overview");
      for (const width of [390, 320]) {
        await page.setViewportSize({ width, height: 700 });
        await page.locator(".rail[data-collapsed]").waitFor();
        const inside = async (what: string, selector: string) => {
          const box = await page.locator(selector).first().boundingBox();
          assert.ok(box && box.x >= -0.5 && box.x + box.width <= width + 0.5 && box.y >= -0.5 && box.y < 700,
                    `${what} at ${width} px: ${JSON.stringify(box)}`);
        };
        const rows = await page.locator(".topbar .search, .topbar__right > *").evaluateAll((els) =>
          [...new Set(els.map((el) => Math.round(el.getBoundingClientRect().bottom)))].length);
        assert.ok(rows <= (width === 390 ? 2 : 3), `the top bar's rows at ${width} px: ${rows}`);
        // Its icons alone still say what they are.
        const theme = page.locator("[data-shortcut='ui.menu.theme']");
        assert.match((await theme.getAttribute("aria-label")) ?? "", /^Theme: /);
        assert.equal(await page.locator(".quick .topbar__control").textContent(), "Quick switches");
        assert.deepEqual(await accessibilityProblems(page), []);
        await page.locator("#search").fill("lantern");
        await page.locator("#search-results [role=option]").first().waitFor();
        await inside("search's results", "#search-results");
        await inside("search's button to clear it", ".search__clear");
        await page.keyboard.press("Escape");
        await page.locator(".quick .topbar__control").click();
        await page.waitForFunction(() => document.activeElement?.closest("#quick-switches") != null);
        await inside("the quick switches", "#quick-switches");
        await page.keyboard.press("Escape");
        await page.locator(".help-mark").click();
        await inside("a page's help", "dialog[open]");
        await page.keyboard.press("Escape");
        await page.locator("[data-rail='category:records']").click();
        await page.locator(".flyout").waitFor();
        await inside("the rail's flyout", ".flyout");
        await page.keyboard.press("Escape");
        assert.ok(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth));
      }
    } finally {
      await close();
    }
  });

  test("a greyed page's link to the setting behind its words: its own row on its own page, and no link it cannot " +
       "follow (D389)", async () => {
    const demo = space("demo");
    const pages = JSON.parse(JSON.stringify(demo.pages)) as typeof demo.pages;
    pages.topics.push({ id: "space.state", shape: "state" });
    const longest = "The journal is off, on Lanterns, Behaviour, under Keeping: turn it on there and then light a " +
      "lantern, and what happens from then on is written here, a line for each thing, until you turn it off again.";
    const data = {
      ...demo, pages,
      topics: {
        ...demo.topics,
        "space.state": {
          greyed: { "demo.log": longest, "demo.behaviour": "Not now." },
          // The log's is on another page; Behaviour's is its own, as inert as the rest of it, so it has no link.
          settings: { "demo.log": "lantern.brightness", "demo.behaviour": "lantern.enabled",
                      "demo.overview": "lantern.enabled" },
        },
      },
    };
    const { page, close } = await fresh([space("graceui"), data]);
    try {
      await openFromRail(page, "records", "demo.log");
      const link = page.locator(".page__greyed button");
      await link.waitFor();
      assert.equal(await page.locator("[data-greyed]").textContent(), longest);  // the words, as the space wrote them
      assert.equal(await link.textContent(), "Open the setting");
      assert.equal(await link.getAttribute("aria-label"), "Open the setting: Brightness");
      const stop = (await readStructure(page, "demo")).page.find((e) => e.name.startsWith("greyed:"));
      assert.equal(stop && structureLine(stop).trimEnd(), "greyed:lantern.brightness\tOpen the setting");  // as in game
      assert.deepEqual(await violations(page), []);
      assert.deepEqual(await lowContrast(page), []);
      // These words are longer than a line, so the link is under them, at every width.
      const wide = page.viewportSize();
      for (const width of [wide?.width ?? 1280, 390]) {
        await page.setViewportSize({ width, height: 844 });
        await railIs(page, width === 390);
        const under = await page.locator(".page__greyed").evaluate((band) => {  // both read in one breath
          const [words, to] = [band.querySelector("[data-greyed]"), band.querySelector("button")]
            .map((el) => el!.getBoundingClientRect());
          return { bottom: words!.bottom, top: to!.top, height: to!.height };
        });
        assert.ok(under.top >= under.bottom - 8, `at ${width} px: ${JSON.stringify(under)}`);
        assert.ok(under.height >= 32);
        assert.ok(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth));
      }
      await page.setViewportSize(wide ?? { width: 1280, height: 800 });
      await link.click();
      const row = page.locator("[data-row='setting:lantern.brightness']");
      await row.waitFor();
      await page.waitForFunction(() =>
        document.activeElement?.closest("[data-row='setting:lantern.brightness']") != null);
      // Behaviour, greyed by a setting of its own: its words, no link. The overview is not greyed: neither.
      assert.equal(await page.locator("[data-greyed]").textContent(), "Not now.");
      assert.equal(await link.count(), 0);
      await openFromRail(page, "lanterns", "demo.overview");
      assert.equal(await page.locator("[data-greyed]").count(), 0);
      assert.equal(await link.count(), 0);
    } finally {
      await close();
    }
  });

  test("a table read a page at a time: its filter's choices from a topic, New rows past its first page (D254)", async () => {
    const { page, close } = await fresh();
    try {
      await openFromRail(page, "records", "demo.log");
      const history = page.locator("[data-section='history']");
      await history.locator(".table tbody tr").first().waitFor();
      assert.equal(await history.locator(".table tbody tr").count(), 25);
      assert.equal(await history.locator(".paging__total").textContent(), "60 in all");
      assert.deepEqual(await history.locator("select[data-filter='lamp'] option").allTextContents(),
                       ["All", "North light", "Harbour wall", "Store room"]);
      // New rows: showing only its first page, a change of its topic asks for it again; past it, it says so.
      await history.locator("[data-paging='more']").click();
      await page.waitForFunction(() => document.querySelectorAll("[data-section='history'] .table tbody tr").length === 50);
      host.push("demo", "lantern.status", { sentence: "A lamp was lit.", hushed: false,
                                            lamps: ["North light", "Harbour wall", "Store room"] });
      await history.locator("[data-paging='fresh']").waitFor();
      assert.equal(await history.locator(".table tbody tr").count(), 50);  // nothing moved until asked
      await history.locator("[data-paging='fresh']").click();
      await page.waitForFunction(() => document.querySelectorAll("[data-section='history'] .table tbody tr").length === 25);
      // A refusal's words stand in for the rows; when its topic moves the space is asked again (as in game).
      host.refuse.set("lightings.page", "not_now");
      await history.locator(".filter-bar__search").fill("Tam");
      await history.locator(".empty__line", { hasText: "Not possible right now." }).waitFor();
      host.refuse.delete("lightings.page");
      host.push("demo", "lantern.status", { sentence: "Another lamp was lit.", hushed: false,
                                            lamps: ["North light", "Harbour wall", "Store room"] });
      await page.waitForFunction(() => document.querySelectorAll("[data-section='history'] .table tbody tr").length > 0);
      // Its search goes to the space once the typing stops.
      await history.locator(".filter-bar__search").fill("Ada");
      const searched = () => (host.received.filter((f) => f.t === "cmd" && f.name === "lightings.page").at(-1)
        ?.args as { search?: string } | undefined)?.search;
      for (let i = 0; i < 200 && searched() !== "Ada"; i++) await page.waitForTimeout(25);  // however busy the machine
      assert.equal(searched(), "Ada");
      await page.waitForFunction(() => {
        const rows = [...document.querySelectorAll("[data-section='history'] .table tbody tr")];
        return rows.length > 0 && rows.every((tr) => tr.textContent?.includes("Ada Marsh"));
      });
    } finally {
      await close();
    }
  });

  test("a tab lives through the game's closing and its next start, again and again, and never loses what is typed " +
       "(D404)", async () => {
    let served = await startHost(DIST, builtinSpaces());
    const port = Number(new URL(served.origin).port);
    const { page, close } = await openPage(browser, served);
    const mark = () => page.evaluate(() => { (window as unknown as { kept?: boolean }).kept = true; });
    const loaded = () => page.waitForFunction(() => (window as unknown as { kept?: boolean }).kept === undefined &&
      document.querySelector("main.page h1") !== null && document.querySelector(".banner") === null, null,
      { timeout: 15000 });
    try {
      await openFromRail(page, "lanterns", "demo.keepers");
      for (const bye of ["shutdown", undefined, "shutdown"] as const) {
        await mark();
        await served.close(bye);
        await page.locator(".banner").waitFor();
        const said = await page.locator(".banner").textContent();
        assert.match(said ?? "", bye === undefined ? /^Reconnecting/
          : /^The browser view has closed\. This page goes on/);
        served = await startHost(DIST, builtinSpaces(), port);  // another server at the address, its cookie its own
        await loaded();
        assert.equal(await page.locator("main").getAttribute("data-page"), "demo.keepers");  // the same page again
      }
      // A page shown with a setting, whose space's settings come after its pages (D405).
      await openFromRail(page, "records", "demo.workbench");
      await mark();
      await served.close("shutdown");
      served = await startHost(DIST, builtinSpaces(), port);
      await loaded();
      assert.equal(await page.locator("main").getAttribute("data-page"), "demo.workbench");
      // Words in a form's field the player has left: they are held as well.
      await openFromRail(page, "lanterns", "demo.keepers");
      const hired = page.locator(".form input").first();
      await hired.fill("Pell Harrow");
      await hired.press("Tab");
      await mark();
      await served.close();
      served = await startHost(DIST, builtinSpaces(), port);
      await page.locator(".banner [data-reload]").waitFor({ timeout: 15000 });
      assert.equal(await hired.inputValue(), "Pell Harrow");
      // And from another page, whose form it is not (D475): a load would lose them all the same.
      await openFromRail(page, "lanterns", "demo.overview");
      await mark();
      await served.close();
      served = await startHost(DIST, builtinSpaces(), port);
      await page.locator(".banner [data-reload]").waitFor({ timeout: 15000 });
      await openFromRail(page, "lanterns", "demo.keepers");
      assert.equal(await hired.inputValue(), "Pell Harrow");
      await hired.fill("");
      await page.locator(".banner [data-reload]").click();
      await loaded();
      // Words in a field: the page waits for the player, and says what a load would lose.
      await openFromRail(page, "lanterns", "demo.behaviour");
      await page.locator("[role=tab]").nth(2).click();
      const field = page.locator("[data-row='setting:lantern.keeper'] input");
      await field.fill("The south keeper");
      await mark();
      await served.close();
      served = await startHost(DIST, builtinSpaces(), port);
      const button = page.locator(".banner [data-reload]");
      await button.waitFor({ timeout: 15000 });
      assert.match((await page.locator(".banner").textContent()) ?? "", /^The menu is back\./);
      assert.equal(await field.inputValue(), "The south keeper");
      assert.deepEqual(await violations(page), []);
      await button.click();
      await loaded();
      await field.waitFor();  // the same page on the same tab
      assert.equal(await field.inputValue(), "The north keeper");
      assert.equal(await page.evaluate(() => JSON.stringify(history.state)), "null");  // nothing left of where it was
      assert.equal(new URL(page.url()).pathname + new URL(page.url()).hash, "/");
    } finally {
      await close();
      await served.close();
    }
  });

  test("a header switch shows the space's state and sends {on}; a row's drawer opens under it (D256)", async () => {
    const { page, close } = await fresh();
    try {
      await openFromRail(page, "lanterns", "demo.overview");
      const hush = page.locator(".page__actions [data-action='hush']");
      await hush.waitFor();
      assert.equal(await hush.getAttribute("role"), "switch");
      assert.equal(await hush.getAttribute("aria-checked"), "false");  // the fixture's hushed: false
      await hush.click();
      await page.waitForFunction(() => document.querySelector(".page__actions [data-action='hush']")
        ?.getAttribute("aria-checked") === "true");  // the space published its new state
      const sent = host.received.filter((f) => f.t === "cmd" && f.name === "bell.hush").at(-1);
      assert.deepEqual(sent?.args, { on: true });
      // The keepers' roster: Notes is a drawer column, off the row until its drawer opens.
      await openFromRail(page, "lanterns", "demo.keepers");
      await page.locator("[data-drawer='k1']").waitFor();
      assert.equal(await page.locator(".table th", { hasText: "Notes" }).count(), 0);
      assert.equal(await page.locator(".drawer").count(), 0);
      // Each keeper's standing as a tag after their name (protocol 1.27, D360); Ada Marsh, with none, has no chip.
      assert.deepEqual(await page.locator(".table td .tag--cell").allTextContents(), ["Head keeper", "Apprentice"]);
      assert.equal(await page.locator(".table tr", { hasText: "Ada Marsh" }).locator(".tag").count(), 0);
      await page.locator("[data-drawer='k1']").click();
      assert.equal(await page.locator("[data-drawer='k1']").getAttribute("aria-expanded"), "true");
      assert.match((await page.locator(".drawer__value").first().textContent()) ?? "", /Keeps the north light/);
      await page.locator("[data-drawer='k2']").click();  // one drawer open a table
      assert.equal(await page.locator(".drawer").count(), 1);
      assert.match((await page.locator(".drawer__value").first().textContent()) ?? "", /learning the tides/);
      assert.deepEqual(await violations(page), []);
    } finally {
      await close();
    }
  });

  test("a header switch with words to confirm asks them before it is turned on, never before it is off (1.34, D410)",
       async () => {
    const spaces = builtinSpaces().map((s) => ({ ...s, pages: structuredClone(s.pages) }));
    const overview = spaces.flatMap((s) => s.pages.pages).find((p) => p.id === "demo.overview");
    const words = "The bell warns of fog. Hush it all the same?";
    overview!.actions!.find((a) => a.id === "hush")!.confirm = words;
    const served = await startHost(DIST, spaces);
    const { page, close } = await openPage(browser, served);
    try {
      await openFromRail(page, "lanterns", "demo.overview");
      const hush = page.locator(".page__actions [data-action='hush'][aria-checked='false']");
      const sent = () => served.received.filter((f) => f.t === "cmd" && f.name === "bell.hush").map((f) => f.args);
      await hush.click();
      const dialog = page.locator("dialog[open]");
      await dialog.getByText(words).waitFor();
      assert.deepEqual(await violations(page), []);
      await dialog.getByRole("button", { name: "Cancel" }).click();
      assert.deepEqual(sent(), []);
      await hush.click();
      await dialog.getByRole("button", { name: "Hush the bell" }).click();
      const on = page.locator(".page__actions [data-action='hush'][aria-checked='true']");
      await on.waitFor();
      await on.click();  // off at once, unasked
      await hush.waitFor();
      assert.deepEqual(sent(), [{ on: true }, { on: false }]);
    } finally {
      await close();
      await served.close();
    }
  });

  test("a live feed's new rows tinted for a moment, a row's drawer faded in; rows held at first are not (D325)",
       async () => {
    const spaces = builtinSpaces();
    const held = spaces.find((s) => s.pages.topics.some((t) => t.id === "lantern.log"))?.topics?.["lantern.log"];
    const last = Array.isArray(held) ? held[held.length - 1] : undefined;
    const next = typeof last === "object" && last !== null && !Array.isArray(last) && typeof last.seq === "number"
      ? last.seq + 1 : 0;
    const { page, close } = await fresh(spaces);
    try {
      await openFromRail(page, "records", "demo.log");
      const log = page.locator("[data-section='log']");
      await log.locator(".feed__row").first().waitFor();
      assert.equal(await log.locator(".feed__row--new").count(), 0, "what it held when first drawn is not new");
      host.pushRows("demo", "lantern.log", next, [{ time: "19:58", line: "The oil ran low.", level: "warning" }]);
      await log.locator(".feed__row--new").first().waitFor();
      assert.deepEqual(await log.locator(".feed__row--new .feed__line").allTextContents(), ["The oil ran low."]);
      assert.equal((await log.locator(".feed__line").allTextContents())[0], "The oil ran low.");  // newest first
      const tinted = log.locator(".feed__row--new").first();
      assert.equal(await tinted.evaluate((el) => getComputedStyle(el).animationName), "grace-row-tint");
      // A row's drawer fades in as it opens.
      const drawer = await page.evaluate(() => {
        for (const sheet of [...document.styleSheets]) {
          for (const rule of [...sheet.cssRules]) {
            if (rule instanceof CSSStyleRule && rule.selectorText === ".drawer") {
              return rule.style.getPropertyValue("animation");  // a shorthand with a var(): its longhands read empty
            }
          }
        }
        return "";
      });
      assert.match(drawer, /^grace-fade /);
    } finally {
      await close();
    }
  });

  test("on a phone, a row that starts with a number says its words as words under it: no wider than its card (D397)",
       async () => {
    const spaces = builtinSpaces();
    const keepers = spaces.map((sp) => sp.topics?.["lantern.keepers"] as JsonObject | undefined).find((t) => t !== undefined);
    assert.ok(keepers);
    keepers.columns = [{ id: "kept_days", label: "Days kept", numeric: true }, { id: "name", label: "Keeper" },
                       { id: "notes", label: "Notes" }, { id: "ward", label: "Ward word" }];
    const { page, close } = await fresh(spaces);
    try {
      await openFromRail(page, "lanterns", "demo.keepers");
      const table = page.locator("main .table").first();
      await table.locator("td.num").first().waitFor();
      assert.deepEqual(await sideways(page), []);
      await page.setViewportSize({ width: 390, height: 844 });
      await railIs(page, true);
      await table.locator("td.num > .table__under").first().waitFor();
      assert.match((await table.locator("td.num").first().textContent()) ?? "", /^40Orla Venn/);
      const under = await table.locator(".table__under").first().boundingBox();
      assert.ok(under && under.height > 25, `on two lines: ${JSON.stringify(under)}`);
    } finally {
      await close();
    }
  });

  test("a narrow table moves its last columns into each row's drawer; a wider one fewer (§4.2.5, D327)", async () => {
    const many = () => {
      const spaces = builtinSpaces();
      const topics = spaces.find((sp) => sp.pages.topics.some((t) => t.id === "lantern.keepers"))?.topics;
      const keepers = topics?.["lantern.keepers"] as JsonObject | undefined;
      const columns = keepers?.columns as JsonObject[];
      const rows = keepers?.rows as JsonObject[];
      for (let k = 1; k <= 8; ++k) {
        columns.splice(columns.length - 1, 0, { id: `c${k}`, label: `Col ${k}` });
        for (const row of rows) {
          row[`c${k}`] = `${k * 10}`;
        }
      }
      return spaces;
    };
    let movedNarrow = 0;
    for (const [width, narrow] of [[900, true], [2560, false]] as const) {
      const { page, close } = await fresh(many(), { width, height: 900 });
      try {
        await openFromRail(page, "lanterns", "demo.keepers");
        const table = page.locator("main .table").first();
        await table.locator("tbody tr").first().waitFor();
        await page.waitForTimeout(100);  // measured, then laid out again
        const heads = await table.locator("thead th").allTextContents();
        const moved = Number(await table.getAttribute("data-moved") ?? "0");
        if (!narrow) {
          assert.ok(moved < movedNarrow, `at ${width}: fewer moved (${moved} of ${movedNarrow}; ${heads.join(", ")})`);
          assert.ok(heads.includes("Col 5"));
          continue;
        }
        movedNarrow = moved;
        assert.ok(heads.includes("Keeper"), "the first column stays");
        assert.ok(!heads.includes("Col 8"), `the last moved (${heads.join(", ")})`);
        assert.ok(Number(await table.getAttribute("data-moved")) >= 1);
        await table.locator("[data-drawer='k3']").click();  // Ada Marsh, with no notes: her drawer holds the moved
        const drawer = page.locator(".table__drawer .drawer");
        await drawer.waitFor();
        assert.ok((await drawer.locator(".drawer__label").allTextContents()).includes("Col 8"));
        assert.ok((await drawer.locator(".drawer__value").allTextContents()).includes("80"));
      } finally {
        await close();
      }
    }
  });

  test("a row's secret that is set or refused has a Change button, and its field on a line of its own under the row once " +
       "it is pressed (D449)", async () => {
    const { page, close } = await fresh(undefined, { width: 1280, height: 900 });
    const wards = () => host.received.filter((f) => f.t === "cmd" && f.name === "keepers.ward");
    try {
      await openFromRail(page, "lanterns", "demo.keepers");
      const cell = page.locator(".table__secret").first();
      const change = cell.getByRole("button", { name: "Change: Ward word: Orla Venn" });
      await change.waitFor();
      assert.equal(await cell.locator("input").count(), 0);
      assert.equal(await change.getAttribute("aria-expanded"), "false");
      const heads = () => page.locator("main .table").first().locator("thead th").allTextContents();
      const before = await heads();
      const line = page.locator(".table__keying");
      const field = line.getByRole("textbox", { name: "Ward word: Orla Venn" });
      const focused = (name: string) => page.waitForFunction((n) => document.activeElement?.getAttribute("aria-label") === n, name);
      // Pressed, it opens the field, which has the focus; the row's columns stay as they were.
      await change.click();
      await focused("Ward word: Orla Venn");
      assert.deepEqual(await heads(), before);
      assert.deepEqual(await accessibilityProblems(page), []);
      // Escape and Cancel close it with nothing sent, and the focus is on its button again.
      await field.fill("half-typed-words");
      await page.keyboard.press("Escape");
      await focused("Change: Ward word: Orla Venn");
      assert.equal(await line.count(), 0);
      await change.click();
      assert.equal(await field.inputValue(), "");
      await line.getByRole("button", { name: "Cancel" }).click();
      await focused("Change: Ward word: Orla Venn");
      assert.equal(wards().length, 0);
      // A refused value keeps the line open, emptied, with the space's reason; an accepted one closes it.
      host.refuse.set("keepers.ward", "invalid_value");
      await change.click();
      await field.fill("an-invented-word");
      await field.press("Enter");
      await page.locator(".table__notice[role=alert]").waitFor();
      assert.equal(await field.inputValue(), "");
      host.refuse.delete("keepers.ward");
      await field.fill("another-invented-word");
      await line.getByRole("button", { name: "Save" }).click();
      await line.waitFor({ state: "detached" });
      await focused("Change: Ward word: Orla Venn");
      assert.deepEqual(wards().at(-1)?.args, { id: "k1", value: "another-invented-word" });
      assert.equal((await page.content()).includes("another-invented-word"), false);
      // One still missing has its field beside it, as before.
      assert.equal(await page.locator(".table__secret").nth(1).locator("input").count(), 1);
      await change.click();
      await page.setViewportSize({ width: 390, height: 844 });
      await page.waitForFunction(() => document.documentElement.scrollWidth <= innerWidth);
      const [box, card] = [await field.boundingBox(), await page.locator("[data-section='roster']").boundingBox()];
      assert.ok(box !== null && card !== null && box.x + box.width <= card.x + card.width - 8, JSON.stringify([box, card]));
    } finally {
      await close();
    }
  });

  test("a cell of a few letters is never two lines, and what stands under it is as before (D455)", async () => {
    const { page, close } = await fresh(undefined, { width: 1280, height: 900 });
    const long = "Asked which oil burns longest in a storm, and listened to the whole of the answer twice over.";
    const rows = [{ id: "k1", name: "41 min", post: long, ward: "set", more: "Line 12" }];
    const columns = [{ id: "name", label: "At" }, { id: "post", label: "Post" }, { id: "more", label: "In" }, { id: "ward", label: "Ward word" }];
    try {
      host.push("demo", "lantern.keepers", { columns, rows } as never);
      await openFromRail(page, "lanterns", "demo.keepers");
      const table = page.locator("main .table").first();
      await table.locator("td", { hasText: "41 min" }).waitFor();
      const lines = (words: string) => table.locator("td", { hasText: words }).first().evaluate((td, w) => {
        const walk = document.createTreeWalker(td, NodeFilter.SHOW_TEXT);
        for (let n = walk.nextNode(); n !== null; n = walk.nextNode()) {
          if (n.textContent!.includes(w)) {
            const range = document.createRange();
            range.selectNodeContents(n);
            return new Set([...range.getClientRects()].map((q) => Math.round(q.top))).size;
          }
        }
        return 0;
      }, words);
      for (const width of [1280, 1100, 1000]) {
        await page.setViewportSize({ width, height: 900 });
        await page.waitForTimeout(100);
        assert.equal(await lines("41 min"), 1, `at ${width} px`);
      }
      await page.setViewportSize({ width: 390, height: 844 });
      await page.waitForFunction(() => document.querySelector("main .table .table__under") !== null &&
                                 document.documentElement.scrollWidth <= innerWidth);
      assert.equal(await lines("41 min"), 1);
      assert.ok(await lines(long.slice(0, 20)) >= 2);
    } finally {
      await close();
    }
  });

  test("a key's cell is as wide as its words and its button, and no last line is one short word (D450, D451)", async () => {
    const { page, close } = await fresh(undefined, { width: 1280, height: 900 });
    const rows = [{ id: "k1", name: "Orla Venn", post: "Answers in 0.6 s", ward: "set" },
                  { id: "k2", name: "Tamsin Reed", post: "Harbour wall", ward: "refused" }];
    const columns = [{ id: "name", label: "Keeper" }, { id: "post", label: "Post" }, { id: "ward", label: "Ward word" }];
    try {
      host.push("demo", "lantern.keepers", { columns, rows } as never);
      await openFromRail(page, "lanterns", "demo.keepers");
      const cells = page.locator("main .table .table__secret");
      await page.waitForFunction(() => document.querySelectorAll("main .table .table__secret button").length === 2);
      // The wider of the two, "Refused" and its button, fills its cell; the buttons stand under each other.
      const spare = await cells.nth(1).evaluate((td) => {
        const [badge, button] = [td.querySelector(".badge")!, td.querySelector("button")!].map((e) => e.getBoundingClientRect());
        return button!.left - badge!.right;
      });
      assert.ok(spare > 0 && spare <= 16, `the key's cell keeps ${spare} px of nothing`);
      const lefts = await cells.locator("button").evaluateAll((all) => all.map((b) => Math.round(b.getBoundingClientRect().left)));
      assert.equal(lefts[0], lefts[1]);
      // Words that take two lines take the number and its unit to the second together.
      const lines = await page.locator("main .card").first().evaluate((card) => {
        const words = card.appendChild(document.createElement("span"));
        words.textContent = "Answers in 0.6 s";
        words.style.display = "inline-block";
        words.style.width = `${words.offsetWidth - 4}px`;  // not its rectangle, which the menu's size scales
        const top = (at: number) => {
          const range = document.createRange();
          range.setStart(words.firstChild!, at);
          range.setEnd(words.firstChild!, at + 1);
          return Math.round(range.getBoundingClientRect().top);
        };
        return { first: top(0), number: top(11), unit: top(15) };
      });
      assert.ok(lines.number > lines.first && lines.unit === lines.number, JSON.stringify(lines));
    } finally {
      await close();
    }
  });

  test("a list page with no row to choose has no tabs, and its body names none (D215, D397)", async () => {
    const { page, close } = await fresh();
    try {
      await openFromRail(page, "records", "demo.lamps");
      await page.locator("[role=tabpanel]").waitFor();
      assert.equal(await page.locator("main [role=tab]").count(), 3);
      assert.deepEqual(await accessibilityProblems(page), []);
      const lamps = (space("demo").topics ?? {})["lantern.lamps"] as JsonObject;
      host.push("demo", "lantern.lamps", { ...lamps, rows: [] } as never);
      await page.locator("main [role=tab]").first().waitFor({ state: "detached" });
      assert.equal(await page.locator("[role=tabpanel]").count(), 0);
      assert.deepEqual(await accessibilityProblems(page), []);
    } finally {
      await close();
    }
  });

  test("a table whose rows' buttons squeeze its words moves its last column rather than wrap them over three lines; a " +
       "form after a table has one rule between them (D446, D447)", async () => {
    const spaces = builtinSpaces();
    const demo = spaces.find((s) => s.pages.space === "demo")!;
    demo.pages = structuredClone(demo.pages);
    const sections = demo.pages.pages.find((p) => p.id === "demo.keepers")!.sections!;
    const table = sections.find((s) => s.id === "roster")!.blocks.find((b) => b.topic === "lantern.keepers")!;
    const act = (id: string, label: string) => ({ id, label, command: "keepers.dismiss", key: "id", tone: "secondary" as const });
    table.row_actions = [act("look", "Look again"), act("all", "Use for every lamp"), act("gone", "Dismiss them")];
    delete table.filter_bar;
    sections.find((s) => s.id === "roster")!.blocks = [table, ...sections.find((s) => s.id === "hire")!.blocks];
    sections.splice(sections.findIndex((s) => s.id === "hire"), 1);
    demo.topics = { ...demo.topics, "lantern.keepers": {
      columns: [{ id: "name", label: "Keeper" }, { id: "post", label: "Post" }, { id: "state", label: "How they are" },
                { id: "lamps", label: "Lamps" }],
      rows: [{ id: "k1", name: "Orla Venn of the north stair", post: "north-harbour-light/v1", state: "Answers at once, most days, though never before the second lamp is lit on the stair",
               lamps: "the great lamp lit, one more by the stair, and a third kept for the winter boats" }] } };
    for (const [width, moved] of [[1380, "1"], [1920, null]] as const) {
      const { page, close } = await fresh(spaces, { width, height: 900 });
      try {
        await openFromRail(page, "lanterns", "demo.keepers");
        const line = page.locator("main .table tbody tr").first();
        await line.waitFor();
        await page.waitForTimeout(200);  // measured, then laid out again
        assert.equal(await page.locator("main .table").first().getAttribute("data-moved"), moved);
        const tall = await line.evaluate((e) => (e as HTMLElement).offsetHeight);
        assert.ok(tall <= 72, `at ${width}: a row of two lines at most, ${tall} px`);
        assert.equal(await page.locator("main .table__drawer-toggle").count(), moved === null ? 0 : 1);
        assert.equal(await line.locator("td").last().evaluate((e) => getComputedStyle(e).borderBottomStyle), "none");
        assert.equal(await page.locator(".block--form .form__row").first().evaluate((e) => getComputedStyle(e).borderTopStyle),
                     "solid");
      } finally {
        await close();
      }
    }
  });

  test("a table's row opens its document under it: pressed anywhere on its line, watched while it is open, its halves " +
       "side by side; one after the other on a phone (protocol 1.33, D400)", async () => {
    const { page, close } = await fresh();
    try {
      const asked = (t: string) => host.received.filter((f) => f.t === t && typeof f.topic === "string" &&
        f.topic.startsWith("lantern.signal/")).map((f) => f.topic);
      await openFromRail(page, "records", "demo.log");
      const table = page.locator(".table--opens");
      const row = (key: string) => table.locator("tbody > tr", { has: page.locator(`[data-drawer='${key}']`) });
      await row("s2").waitFor();
      const [subs, unsubs] = [asked("sub").length, asked("unsub").length];
      // A line each, close together: every row as tall as the first, its words on one line.
      const lines = await table.locator("tbody > tr").evaluateAll((all) => ({
        heights: all.map((r) => r.getBoundingClientRect().height),
        scale: Number.parseFloat(getComputedStyle(document.documentElement).getPropertyValue("--ui-scale")) || 1,
      }));
      assert.equal(new Set(lines.heights.map(Math.round)).size, 1, `rows of one height: ${lines.heights}`);
      assert.ok(Math.abs(lines.heights[0]! / lines.scale - 36) <= 1, `a compact row, not ${lines.heights[0]} px`);
      // The colours its rows name: the words' own, the dot's, the chip's (web/src/model/tones.ts).
      const inks = await row("s2").evaluate((r) => ({
        first: getComputedStyle(r.querySelectorAll("td.num")[0]!.firstElementChild ?? r.querySelectorAll("td.num")[0]!).color,
        plain: getComputedStyle(r.querySelectorAll("td")[2]!).color,
        chip: getComputedStyle(r.querySelector(".tag--cell")!).color,
        dot: getComputedStyle(r.querySelector(".cell-dot")!).backgroundColor,
      }));
      assert.notEqual(inks.first, inks.plain, "2.9 s is toned");
      assert.notEqual(inks.chip, inks.dot, "the chip has its kind's tone, the dot the answer's");

      // Pressed on its words, not only its mark: its document comes, watched from then.
      await row("s2").locator("td", { hasText: "The Low Tide" }).click();
      const doc = table.locator(".table__drawer .drawer--document");
      await doc.locator(".doc").waitFor();
      assert.deepEqual(asked("sub").slice(subs), ["lantern.signal/s2"]);
      assert.equal(await row("s2").locator("[data-drawer]").getAttribute("aria-expanded"), "true");
      assert.match((await doc.textContent()) ?? "", /NAME YOURSELF AND YOUR CARGO\.[^]*THE LOW TIDE\. SALT AND ROPE\./);
      assert.equal(await doc.locator(".doc__title").count(), 0, "its row says its name");
      const halves = await doc.locator(".doc__column").evaluateAll((all) => all.map((c) => {
        const { x, y, width } = c.getBoundingClientRect();
        return { x, y, width };
      }));
      assert.equal(halves.length, 2);
      assert.ok(Math.abs(halves[0]!.y - halves[1]!.y) < 1 && halves[1]!.x >= halves[0]!.x + halves[0]!.width,
                `side by side: ${JSON.stringify(halves)}`);
      assert.deepEqual(await violations(page), []);

      // Another row, by its mark from the keyboard: one open a table, the first let go of; then closed.
      await row("s1").locator("[data-drawer]").focus();
      await page.keyboard.press("Enter");
      await doc.locator(".doc", { hasText: "STORM BY MORNING" }).waitFor();
      assert.equal(await table.locator(".table__drawer").count(), 1);
      assert.deepEqual(asked("sub").slice(subs), ["lantern.signal/s2", "lantern.signal/s1"]);
      assert.deepEqual(asked("unsub").slice(unsubs), ["lantern.signal/s2"]);
      await page.keyboard.press("Enter");
      await table.locator(".table__drawer").waitFor({ state: "detached" });
      for (let i = 0; i < 100 && asked("unsub").length < unsubs + 2; ++i) {
        await page.waitForTimeout(20);
      }
      assert.deepEqual(asked("unsub").slice(unsubs), ["lantern.signal/s2", "lantern.signal/s1"]);

      // On a phone its halves follow each other, and nothing is wider than the card.
      await page.setViewportSize({ width: 390, height: 844 });
      await row("s2").locator("[data-drawer]").click();
      await doc.locator(".doc").waitFor();
      const phone = await doc.evaluate((d) => {
        const [a, b] = [...d.querySelectorAll(".doc__column")].map((c) => c.getBoundingClientRect());
        const card = d.closest(".section, .card")!.getBoundingClientRect();
        const wide = [...d.querySelectorAll("*")].filter((e) => e.getBoundingClientRect().right > card.right + 1).length;
        return { under: b!.y >= a!.bottom, wide, page: document.documentElement.scrollWidth };
      });
      assert.deepEqual(phone, { under: true, wide: 0, page: 390 });
    } finally {
      await close();
    }
  });

  test("an open row's line stays under the labels while its document is read past it, and closes it (D407)", async () => {
    const spaces = JSON.parse(JSON.stringify(builtinSpaces())) as FixtureSpaceData[];
    const demo = spaces.find((s) => s.pages.space === "demo")!;
    demo.topics["lantern.signal/s2"] = { title: "Name yourself", blocks: [
      { heading: "Sent" }, { code: Array.from({ length: 300 }, (_, i) => `LINE ${i}`).join("\n") }] };
    const { page, close } = await fresh(spaces, { width: 1280, height: 900 });
    try {
      for (const width of [1280, 390]) {
        await page.setViewportSize({ width, height: 900 });
        await openFromRail(page, "records", "demo.log");
        const mark = page.locator("[data-drawer='s2']");
        const bar = page.locator(".open-line__bar");
        const labels = page.locator(".table--opens > thead th").first();  // they stick, not their row
        const top = async () => (await mark.boundingBox())!.y;
        const foot = async () => { const b = (await labels.boundingBox())!; return b.y + b.height; };
        for (const how of ["Enter", "press"]) {
          await mark.click();
          await page.locator(".drawer--document .doc", { hasText: "LINE 299" }).waitFor();
          assert.equal(await bar.count(), 0, "not while its own line is in sight");
          await page.evaluate(() => {
            const row = document.querySelector("[data-drawer='s2']")!.closest("tr")!;
            scrollTo(0, scrollY + row.getBoundingClientRect().top + 2000);
          });
          await bar.waitFor();
          const at = (await bar.boundingBox())!;
          assert.ok(at.y <= await foot() && at.y > await foot() - 3, `under the labels: ${at.y}, not ${await foot()}`);
          assert.match((await bar.textContent())!, /Name yourself/);
          assert.equal(await page.evaluate(() => document.documentElement.scrollWidth - innerWidth), 0);
          const close = bar.getByRole("button", { name: /^Close: / });
          if (how === "Enter") {
            await close.focus();
            await page.keyboard.press("Enter");
          } else {
            await bar.click();
          }
          await page.waitForFunction(() => document.activeElement?.getAttribute("data-drawer") === "s2");
          assert.equal(await page.locator(".table__drawer").count(), 0);
          assert.ok(await top() >= await foot() - 1, "its row in sight, below the labels");
          assert.ok(await top() < 860);
        }
        // Read past the document's end, the line has gone with it.
        await mark.click();
        await page.locator(".drawer--document .doc", { hasText: "LINE 299" }).waitFor();
        await page.evaluate(() => {
          const doc = document.querySelector(".table__drawer")!;
          scrollTo(0, scrollY + doc.getBoundingClientRect().bottom - 60);
        });
        await page.waitForTimeout(150);
        const end = await page.evaluate(() => {
          const line = document.querySelector(".open-line__bar");
          return line === null ? 0 : line.getBoundingClientRect().bottom
            - document.querySelector(".table__drawer")!.getBoundingClientRect().bottom;
        });
        assert.ok(end <= 1, `never past its document's end: ${end}`);
        await page.evaluate(() => scrollTo(0, 0));
        await mark.click();
      }
    } finally {
      await close();
    }
  });

  test("a tag's words are not cut in two on a phone, down to 340 px, and its table fits its card all the same (D407)",
       async () => {
    const spaces = JSON.parse(JSON.stringify(builtinSpaces())) as FixtureSpaceData[];
    const demo = spaces.find((s) => s.pages.space === "demo")!;
    for (const r of (demo.topics["lantern.signals"] as { rows: JsonObject[] }).rows) {
      r.kind = "Conversation";
    }
    const { page, close } = await fresh(spaces, { width: 430, height: 900 });
    try {
      await openFromRail(page, "records", "demo.log");
      await page.locator("[data-drawer='s2']").waitFor();
      for (let width = 430; width >= 320; width -= 10) {
        await page.setViewportSize({ width, height: 900 });
        await page.waitForTimeout(80);
        const lines = await page.evaluate(() => {
          const words = document.createRange();
          words.selectNodeContents(document.querySelector(".table--opens .tag--cell")!);
          return new Set([...words.getClientRects()].map((r) => Math.round(r.top))).size;
        });
        if (width >= 340) {  // narrower, a word this long has no room for itself
          assert.equal(lines, 1, `at ${width}`);
        }
        assert.ok(await page.evaluate(() => {
          const table = document.querySelector<HTMLElement>(".table--opens")!;
          return table.offsetWidth <= table.parentElement!.clientWidth;
        }), `the table in its card at ${width}`);
        assert.equal(await page.evaluate(() => document.documentElement.scrollWidth - innerWidth), 0, `at ${width}`);
      }
    } finally {
      await close();
    }
  });

  test("an open row's document never widens its table, and stays its own as rows come before it (D405)", async () => {
    const spaces = JSON.parse(JSON.stringify(builtinSpaces())) as FixtureSpaceData[];
    const demo = spaces.find((s) => s.pages.space === "demo")!;
    for (const s of demo.pages.pages.find((p) => p.id === "demo.log")!.sections ?? []) {
      for (const b of s.blocks) {
        if (b.row_detail) {
          b.row_detail.key = "call";  // the family's key in a member of another name, and the rows with no id
          delete b.filter_bar;
        }
      }
    }
    const signals = demo.topics["lantern.signals"] as { rows: JsonObject[] };
    for (const r of signals.rows) {
      r.call = r.id!;
      delete r.id;
    }
    const columns = Array.from({ length: 8 }, (_, i) => ({ id: `c${i}`, label: `Measurement ${i}` }));
    demo.topics["lantern.signal/s2"] = { title: "Name yourself", blocks: [
      { paragraph: `https://lamps.invalid/${"a".repeat(140)}` }, { code: "NAME YOURSELF" },
      { table: { columns, rows: [Object.fromEntries(columns.map((c) => [c.id, `Something-${c.id}`]))] } }] };
    const { page, close } = await fresh(spaces, { width: 1280, height: 900 });
    try {
      await openFromRail(page, "records", "demo.log");
      const table = page.locator(".table--opens");
      await table.locator("[data-drawer='s2']").waitFor();
      const state = () => page.evaluate(() => {
        const t = document.querySelector<HTMLElement>(".table--opens")!;
        return { moved: t.dataset.moved ?? "0", wider: t.offsetWidth > t.parentElement!.clientWidth,
                 page: document.documentElement.scrollWidth - innerWidth };
      });
      for (const width of [1920, 1280, 1000, 390]) {
        await page.setViewportSize({ width, height: 900 });
        await page.waitForTimeout(200);
        const before = await state();
        await table.locator("[data-drawer='s2']").click();
        await table.locator(".drawer--document .doc").waitFor();
        await page.waitForTimeout(200);
        assert.deepEqual(await state(), { ...before, wider: false, page: 0 }, `open at ${width}`);
        await table.locator("[data-drawer='s2']").click();
        await page.waitForTimeout(100);
        assert.deepEqual(await state(), before, `closed at ${width}`);
      }
      await page.setViewportSize({ width: 1280, height: 900 });
      await table.locator("[data-drawer='s2']").click();
      await table.locator(".drawer--document .doc", { hasText: "NAME YOURSELF" }).waitFor();
      const body = JSON.parse(JSON.stringify(signals)) as { rows: JsonObject[] };
      body.rows.unshift({ ...body.rows[0]!, signal: "A new one", call: "s9" });
      host.push("demo", "lantern.signals", body);
      await table.locator("[data-drawer='s9']").waitFor();
      assert.match((await table.locator("tr.is-open").textContent()) ?? "", /Name yourself/);
      assert.match((await table.locator(".drawer--document").textContent()) ?? "", /NAME YOURSELF/);
    } finally {
      await close();
    }
  });

  test("a stream's filter bar: its level filter and its search over the rows it holds, newest first (D257)", async () => {
    const { page, close } = await fresh();
    try {
      await openFromRail(page, "records", "demo.log");
      const log = page.locator("[data-section='log']");
      await log.locator(".feed__row").first().waitFor();
      const lines = async () => log.locator(".feed__line").allTextContents();
      assert.equal((await lines())[0], "The flame guttered in a draught, then steadied.");  // newest first
      assert.deepEqual(await log.locator("select[data-filter='level'] option").allTextContents(), ["All", "info", "warning"]);
      await log.locator("select[data-filter='level']").selectOption("warning");
      assert.deepEqual(await lines(), ["The flame guttered in a draught, then steadied."]);
      await log.locator("select[data-filter='level']").selectOption("");
      await log.locator(".filter-bar__search").fill("wick");
      assert.deepEqual(await lines(), ["The wick was trimmed."]);
      await log.locator(".filter-bar__search").fill("zz");
      await log.locator(".filter-bar__none").waitFor();
      assert.equal(await log.locator(".feed__row").count(), 0);
    } finally {
      await close();
    }
  });

  test("a filter's own choices on a stream's bar, in their order and words; no drawer on an empty row; a stream's bar " +
       "before its rows (D262)", async () => {
    const demo = space("demo");
    const pages = JSON.parse(JSON.stringify(demo.pages)) as typeof demo.pages;
    const tail = pages.pages.find((p) => p.id === "demo.log")?.sections?.[0]?.blocks?.[0];
    const level = tail?.filter_bar?.filters?.[0];
    assert.ok(level);
    level.choices = [{ value: "warning", label: "Warnings" }, { value: "info", label: "Notes" }];
    const rows = [
      { seq: 1, time: "19:02", line: "The lantern was lit.", level: "info" },
      { seq: 2, time: "19:16", line: "The glass cracked.", level: "error" },
      { seq: 3, time: "19:40", line: "The flame guttered in a draught.", level: "warning" },
    ];
    const { page, close } = await fresh([space("graceui"), { ...demo, pages, topics: { ...demo.topics, "lantern.log": rows } }]);
    try {
      await openFromRail(page, "records", "demo.log");
      const log = page.locator("[data-section='log']");
      await log.locator(".feed__row").first().waitFor();
      const lines = async () => log.locator(".feed__line").allTextContents();
      assert.deepEqual(await log.locator("select[data-filter='level'] option").allTextContents(), ["All", "Warnings", "Notes"]);
      assert.equal((await lines()).length, 3);  // All: the unlisted level's row too
      await log.locator("select[data-filter='level']").selectOption("info");
      assert.deepEqual(await lines(), ["The lantern was lit."]);
      // The keepers: Ada Marsh's notes are empty, so her row has no drawer, its mark's cell kept.
      await openFromRail(page, "lanterns", "demo.keepers");
      await page.locator("[data-drawer='k1']").waitFor();
      assert.equal(await page.locator("[data-drawer='k3']").count(), 0);
      assert.equal(await page.locator("tbody .table__mark").count(), 3);
      assert.deepEqual(await violations(page), []);
    } finally {
      await close();
    }
    // No rows yet: the stream's bar is there all the same, over its empty words.
    const { page: bare, close: closeBare } = await fresh([space("graceui"), { ...demo, topics: { ...demo.topics, "lantern.log": [] } }]);
    try {
      await openFromRail(bare, "records", "demo.log");
      const log = bare.locator("[data-section='log']");
      await log.locator("select[data-filter='level']").waitFor();
      assert.equal(await log.locator(".feed__row").count(), 0);
      assert.deepEqual(await log.locator("select[data-filter='level'] option").allTextContents(), ["All"]);
    } finally {
      await closeBare();
    }
  });

  test("a setting with no effect in this version says that alone, not when it would come (D379)", async () => {
    const demo = space("demo");
    const settings = JSON.parse(JSON.stringify(demo.settings)) as typeof demo.settings;
    const wicks = settings.settings.find((s) => s.key === "lantern.wicks");
    assert.ok(wicks);
    wicks.availability = "inert";
    const { page, close } = await fresh([space("graceui"), { ...demo, settings }]);
    try {
      await openFromRail(page, "lanterns", "demo.behaviour");
      await page.locator("[role=tab]", { hasText: "Timing" }).click();
      const row = page.locator("[data-row='setting:lantern.wicks']");
      await row.waitFor();
      assert.equal(await row.locator(".badge--availability").textContent(), "No effect in this version");
      assert.equal(await row.locator(".row__effect").count(), 0);
    } finally {
      await close();
    }
  });

  test("a choice whose labels need more than an equal part each: a wider part, then a second row, none cut (D380)", async () => {
    const demo = space("demo");
    const labelled = async (labels: string[], width = 1440) => {
      const settings = JSON.parse(JSON.stringify(demo.settings)) as typeof demo.settings;
      const colour = settings.settings.find((s) => s.key === "lantern.colour");
      assert.ok(colour?.choices);
      colour.choices.forEach((c, i) => { c.label = labels[i] ?? c.label; });
      const { page, close } = await fresh([space("graceui"), { ...demo, settings }], { width, height: 900 });
      try {
        await openFromRail(page, "lanterns", "demo.behaviour");
        const parts = page.locator("[data-row='setting:lantern.colour'] .segmented__part");
        await parts.first().waitFor();
        return await page.evaluate(() => [...document.querySelectorAll<HTMLElement>(
          "[data-row='setting:lantern.colour'] .segmented__part")].map((e) => {
            const r = e.getBoundingClientRect();
            return { top: Math.round(r.top), width: Math.round(r.width), cut: e.scrollWidth > e.clientWidth + 1 };
          }));
      } finally {
        await close();
      }
    };
    const even = await labelled(["Gold", "Red", "Blue"]);
    assert.equal(new Set(even.map((p) => p.top)).size, 1);
    assert.ok(Math.min(...even.map((p) => p.width)) >= 60, "what is left shared among them");
    const wide = await labelled(["A warm gold flame, rather tall", "Red", "Blue"]);
    assert.equal(new Set(wide.map((p) => p.top)).size, 1);
    assert.ok(wide[0]!.width > wide[1]!.width + 20, "the long label takes what it needs");
    // More than the settings' own column holds: the control takes the room its words need, all on one row (D421).
    const wider = await labelled(["A warm gold flame, rather tall", "A deep red flame, unsteady", "Blue"]);
    assert.equal(new Set(wider.map((p) => p.top)).size, 1);
    const rows = await labelled(["A warm gold flame, rather tall", "A deep red flame, unsteady", "Blue"], 390);
    assert.ok(new Set(rows.map((p) => p.top)).size > 1);
    assert.deepEqual([...even, ...wide, ...wider, ...rows].filter((p) => p.cut), []);
  });

  test("pages take the room they need (D419, D420, D423): facts in two columns, nothing in one line, no column without a " +
       "word, Related side by side, no word on what takes hold at once, no strip of one tab", async () => {
    const demo = structuredClone(space("demo"));
    const lamps = demo.pages.pages.find((p) => p.id === "demo.lamps")!;
    lamps.tabs = lamps.tabs!.slice(0, 1);
    const sentence = { kind: "component", component: "computed_sentence", topic: "lantern.lamp" };
    const sections = lamps.tabs[0]!.sections as unknown as JsonObject[];
    (sections[0]!.blocks as JsonObject[]).push({ ...sentence, props: { empty: "No note for this lamp yet." } });
    sections.push({ id: "now", title: "Just now", blocks: [sentence] });  // nothing now: not drawn at all
    const topics = demo.topics as { [topic: string]: JsonObject };
    const keepers = structuredClone(topics["lantern.keepers"]) as { rows: JsonObject[] };
    keepers.rows.forEach((row) => { row.post = ""; });
    topics["lantern.keepers"] = keepers as never;
    const member = Object.keys(topics).find((id) => id.startsWith("lantern.lamp/"))!;
    const facts = (n: number, value: string) => Array.from({ length: n }, (_, i) => ({ label: `Fact ${i}`, value }));
    for (const id of Object.keys(topics)) {
      if (id.startsWith("lantern.lamp/")) {
        topics[id] = { ...topics[id], facts: { items: facts(6, "Short") }, sentence: "" } as never;
      }
    }
    assert.ok(member);
    const { page, close } = await fresh([space("graceui"), demo], { width: 1920, height: 900 });
    try {
      await openFromRail(page, "records", "demo.lamps");
      const kv = page.locator("main .kv").first();
      await kv.waitFor();
      const columns = () => kv.evaluate((e) =>
        new Set([...e.children].map((row) => Math.round(row.getBoundingClientRect().left))).size);
      const shape = await kv.evaluate((e) => [e.classList.contains("kv--pair"), e.children.length]);
      assert.deepEqual(shape, [true, 6]);
      assert.equal(await columns(), (await kv.evaluate((e) => e.getBoundingClientRect().width / 1.25)) >= 864 ? 2 : 1);
      assert.equal(await page.locator("main [role=tablist]").count(), 0);
      assert.equal(await page.locator("main .card", { hasText: "Just now" }).count(), 0);
      const empty = await page.locator("main .empty").first().evaluate((e) => [e.getBoundingClientRect().height / 1.25,
        getComputedStyle(e).textAlign === "center"]);
      assert.ok((empty[0] as number) <= 26 && empty[1] === false, `one line: ${empty.join(" ")}`);
      // Its links on one line of the card, each name over what the page is for.
      const related = await page.locator(".related > li").evaluateAll((els) => els.map((e) => {
        const r = e.getBoundingClientRect();
        return { top: Math.round(r.top), left: Math.round(r.left) };
      }));
      if (related.length > 1) {
        assert.equal(new Set(related.map((r) => r.top)).size, 1);
        assert.equal(new Set(related.map((r) => r.left)).size, related.length);
      }
      await openFromRail(page, "lanterns", "demo.keepers");
      await page.locator("main .table tbody tr").first().waitFor();
      const heads = await page.locator("main .table").first().locator("th").allTextContents();
      assert.ok(heads.includes("Keeper") && !heads.includes("Post"), heads.join(" | "));
      // A tag is a word too.
      const tagged = structuredClone(keepers) as { columns: JsonObject[]; rows: JsonObject[] };
      tagged.columns.find((c) => c.id === "post")!.tag = "rank";
      tagged.rows.forEach((row) => { row.rank = "Warden"; });
      host.push("demo", "lantern.keepers", tagged as never);
      await page.locator("main .table th", { hasText: "Post" }).first().waitFor();
      host.push("demo", "lantern.keepers", keepers as never);
      await openFromRail(page, "lanterns", "demo.behaviour");
      await page.locator("[data-row='setting:lantern.colour']").waitFor();
      assert.equal(await page.locator(".row__effect", { hasText: "From the next" }).count(), 0);
      assert.deepEqual(await violations(page), []);
      assert.deepEqual(await accessibilityProblems(page), []);
    } finally {
      await close();
    }
  });

  test("what stands beside what (protocol 1.35): a number on its switch's row, sections in two columns, and a conversation " +
       "with each speaker named once (D425 to D427)", async () => {
    const { page, close } = await fresh(undefined, { width: 1440, height: 900 });
    try {
      await openFromRail(page, "lanterns", "demo.watch");
      const pair = page.locator("main .row-pair");
      await pair.first().waitFor();
      assert.equal(await pair.count(), 2);
      const tops = (locator: ReturnType<typeof page.locator>) => locator.evaluateAll((els) => els.map((e) => {
        const r = e.getBoundingClientRect();
        return { top: Math.round(r.top), left: Math.round(r.left), right: Math.round(r.right) };
      }));
      const [bell, gap] = await tops(pair.first().locator("> .row"));
      assert.ok(bell!.top === gap!.top && gap!.left >= bell!.right, JSON.stringify([bell, gap]));
      // Seen as "Every", called by its whole name; its own row's words elsewhere.
      const slider = page.locator("[data-row='setting:lantern.hour_gap_s'] [role=slider]");
      assert.equal(await page.getByRole("slider", { name: "Every Between two hour bells" }).count(), 1);
      assert.equal(await slider.getAttribute("aria-valuetext"), "1 h");
      // Quiet while its switch is off, and to be set all the same.
      const fog = page.locator("[data-row='setting:lantern.fog_gap_s']");
      assert.ok(await fog.evaluate((e) => e.classList.contains("row--idle")));
      await page.locator("[data-row='setting:lantern.fog_bell'] [role=switch]").click();
      await page.waitForFunction(() =>
        !document.querySelector("[data-row='setting:lantern.fog_gap_s']")!.classList.contains("row--idle"));
      // Its help under its own half: the switch stays where it was.
      const before = await tops(pair.first().locator("> .row"));
      await slider.focus();
      assert.equal((await tops(pair.first().locator("[role=switch]")))[0]!.top,
                   (await tops(pair.first().locator("[role=switch]")))[0]!.top);
      assert.equal((await tops(pair.first().locator("> .row")))[0]!.top, before[0]!.top);
      // The two sides: the wall over the tide, and what was said beside them.
      const cards = () => page.evaluate(() => ["roster", "tide", "talk"].map((id) => {
        const r = document.querySelector(`[data-section='${id}']`)!.getBoundingClientRect();
        return { left: Math.round(r.left), top: Math.round(r.top) };
      }));
      const [roster, tide, talk] = await cards();
      assert.ok(roster!.top === talk!.top && talk!.left > roster!.left && tide!.left === roster!.left &&
                tide!.top > roster!.top, JSON.stringify([roster, tide, talk]));
      const turns = page.locator("main .transcript > li");
      assert.equal(await turns.count(), 5);
      assert.deepEqual(await page.locator("main .transcript__name").allTextContents(),
                       ["Orla Venn", "You", "Orla Venn", "Tamsin Reed"]);
      assert.equal(await page.locator("main .transcript__turn--own").count(), 1);
      assert.equal(await turns.first().locator(".transcript__line").count(), 2);
      assert.equal(await turns.first().locator(".transcript__when").count(), 1);  // the same minute, said once
      assert.deepEqual(await violations(page), []);
      assert.deepEqual(await accessibilityProblems(page), []);
      assert.deepEqual(await lowContrast(page), []);
      // One under the other, in their order, where there is no room.
      await page.setViewportSize({ width: 390, height: 844 });
      const narrow = await cards();
      assert.ok(narrow[0]!.top < narrow[1]!.top && narrow[1]!.top < narrow[2]!.top &&
                new Set(narrow.map((c) => c.left)).size === 1, JSON.stringify(narrow));
      const [over, under] = await tops(pair.first().locator("> .row"));
      assert.ok(under!.top > over!.top && under!.left === over!.left);
      await page.waitForFunction(() => document.documentElement.scrollWidth <= innerWidth);  // once its table has fitted
      // Its number under its whole name there, and a time of many words leaves the line its own.
      assert.deepEqual(await page.locator(".row--beside .row__label").evaluateAll((els) => els.map((e) =>
        [...e.children].filter((c) => c.getBoundingClientRect().width > 1).map((c) => c.textContent).join("|"))),
      ["Between two hour bells", "Between two fog bells"]);
      const badge = page.locator("[data-row='setting:lantern.fog_gap_s'] .badge--availability");
      await page.locator("[data-row='setting:lantern.fog_bell'] [role=switch]").click();  // off again
      await badge.waitFor();
      assert.ok(await badge.evaluate((e) => e.getBoundingClientRect().width > 40), "why it is quiet is said there");
      assert.equal(await page.getByRole("slider", { name: "Between two hour bells", exact: true }).count(), 1);
      const talked = structuredClone((space("demo").topics ?? {})["lantern.talk"]) as { lines: JsonObject[] };
      talked.lines[0]!.when = "On the second evening of the great fog, a little after the harbour bell had rung";
      host.push("demo", "lantern.talk", talked as never);
      for (const width of [390, 760, 1440]) {
        await page.setViewportSize({ width, height: 844 });
        await page.locator(".transcript__when", { hasText: "On the second evening" }).waitFor();
        const line = await turns.first().locator(".transcript__line").first().evaluate((e) => {
          const [text, when] = [...e.children].map((c) => c.getBoundingClientRect().width);
          return { text: text!, when: when!, whole: e.getBoundingClientRect().width };
        });
        assert.ok(line.when <= line.whole / 3 + 1 && line.text > line.whole / 2, `${width}: ${JSON.stringify(line)}`);
        await page.waitForFunction(() => document.documentElement.scrollWidth <= innerWidth);
      }
      // Nothing said: the space's words for that; and a side with nothing to draw gives the other the whole width.
      host.push("demo", "lantern.talk", { lines: [] } as never);
      await page.locator("[data-section='talk'] .empty").waitFor();
    } finally {
      await close();
    }
  });

  test("a flow's step is read from its top down (D422): nothing folds, a section's button under its words, no link out " +
       "of it but on its last step; opened by itself, no ring round its title", async () => {
    const demo = structuredClone(space("demo"));
    const setup = (demo.topics ?? {})["lantern.setup"] as JsonObject;
    const { page, close } = await fresh([space("graceui"),
      { ...demo, topics: { ...demo.topics, "lantern.setup": { ...setup, step: "trim", start: true } } }]);
    try {
      await page.locator("main[data-page='demo.setup'] [data-step='trim'][aria-current='step']").waitFor();
      await page.waitForFunction(() => document.activeElement?.id === "page-title");
      assert.equal(await page.locator("#page-title").evaluate((e) => getComputedStyle(e).outlineStyle), "none");
      assert.equal(await page.locator("main .card__toggle").count(), 0);
      assert.equal(await page.locator("main .card--related").count(), 0);
      const order = await page.evaluate(() => {
        const y = (s: string) => document.querySelector(s)!.getBoundingClientRect().top;
        return [y("main .tiles"), y("[data-section-action='trim']"), y("[data-flow-go='next']")];
      });
      assert.deepEqual([...order].sort((a, b) => a - b), order);
      host.refuse.set("lantern.trim", "not_now");  // the space's no, under the button and not up at the title
      await page.locator("[data-section-action='trim']").click();
      await page.locator("main .card .row__refusal").waitFor();
      host.refuse.delete("lantern.trim");
      assert.ok(await page.evaluate(() => {
        const y = (s: string) => document.querySelector(s)!.getBoundingClientRect();
        return y("main .card .row__refusal").top >= y("[data-section-action='trim']").bottom;
      }));
      host.push("demo", "lantern.setup", { ...setup, step: "flame" } as never);
      await page.locator("[data-row='shortcut:lantern.colour']").waitFor();
      assert.equal(await page.locator("main .lives-in").count(), 0);
      host.push("demo", "lantern.setup", { ...setup, step: "ready" } as never);
      await page.locator("main .card--related").waitFor();
      assert.deepEqual(await accessibilityProblems(page), []);
    } finally {
      await close();
    }
  });

  test("an editor's choices on their fields' own lines, the shipped one in the choice itself, and Save in reach as its " +
       "fields are read past (D424)", async () => {
    const { page, close } = await fresh(undefined, { width: 1440, height: 600 });
    try {
      await openFromRail(page, "records", "demo.lamps");
      await page.getByRole("tab", { name: "Your notes" }).click();
      const editor = page.locator(".editor").first();
      await editor.locator("[data-editor-part=save]").waitFor();
      const line = await editor.locator(".editor__field--line").first().evaluate((e) => {
        const label = e.querySelector(".editor__label")!.getBoundingClientRect();
        const control = e.querySelector(".field, .switch")!.getBoundingClientRect();
        return { beside: control.left > label.right, over: control.top < label.bottom + 30 };
      });
      assert.deepEqual(line, { beside: true, over: true });
      await editor.locator(".editor__field").last().evaluate((e) => e.scrollIntoView({ block: "center" }));
      const save = editor.locator("[data-editor-part=save]");
      const at = await save.evaluate((e) => {
        const r = e.getBoundingClientRect();
        const hit = document.elementFromPoint(r.x + r.width / 2, r.y + r.height / 2);
        return { top: r.top, reached: hit === e, scrolled: scrollY > 100 };
      });
      assert.ok(at.top >= 0 && at.top < 60 && at.reached && at.scrolled, JSON.stringify(at));
      // What the space answers a press here is read here.
      host.refuse.set("note.save", "not_now");
      await save.click();
      const said = editor.locator(".editor__top");
      await said.waitFor();
      const words = await said.evaluate((e) => e.getBoundingClientRect());
      assert.ok(words.top >= 0 && words.bottom < 200, `its answer in sight: ${words.top}`);
      host.refuse.set("note.save", "conflict");
      await save.click();
      const reload = editor.locator("[data-editor-part=reload]");
      await reload.waitFor();
      const band = await reload.evaluate((e) => e.getBoundingClientRect());
      assert.ok(band.top >= 0 && band.bottom < 200, `Reload in sight: ${band.top}`);
      // Back through the fields by Shift+Tab, none of them under the bar, in a window where the bar takes two rows.
      for (const width of [1440, 1024, 760]) {
        await page.setViewportSize({ width, height: 600 });
        // The page is laid out for the new width, and the room its bar takes with it, within a frame or two.
        await page.evaluate(() => new Promise<void>((done) => {
          requestAnimationFrame(() => requestAnimationFrame(() => setTimeout(done, 50)));
        }));
        await editor.locator(".editor__field").locator("input, select, textarea, button").last().focus();
        const under = await (async () => {
          const found: string[] = [];
          let count = 0;
          for (let i = 0; i < 24; ++i) {
            await page.keyboard.press("Shift+Tab");
            const seen = await page.evaluate(() => {
              const on = document.activeElement as HTMLElement;
              const field = on.closest(".editor__field");
              const bar = document.querySelector(".editor__bar")!.getBoundingClientRect();
              const at = on.getBoundingClientRect();
              // A browser brings a tall text's caret in sight, not all of its box.
              const spared = on.tagName === "TEXTAREA" ? at.height / 2 : 0.5;
              return field ? { name: on.dataset.focus ?? on.id, over: bar.bottom - at.top - spared } : null;
            });
            if (seen === null) {
              break;
            }
            count += 1;
            if (seen.over > 0) {
              found.push(`${seen.name} by ${seen.over}`);
            }
          }
          assert.ok(count >= 4, `fields gone through: ${count}`);
          return found;
        })();
        assert.deepEqual(under, [], `at ${width}`);
      }
      // The narrowest phones have less for a choice than it would like: it is as wide as they have (400 px at the Menu
      // size's 1.25 are a page of 320).
      await page.setViewportSize({ width: 400, height: 640 });
      assert.equal(await page.evaluate(() => document.documentElement.scrollWidth > innerWidth), false);
    } finally {
      host.refuse.delete("note.save");
      await close();
    }
  });

  test("a long report's Copy and Save stay at the page's foot while it is read, and rest at its end; a form's words " +
       "have its whole width (D417, D418)", async () => {
    const demo = space("demo");
    const report = structuredClone((demo.topics ?? {})["lantern.report"]) as { parts: JsonObject[]; share: JsonObject };
    const lines = Array.from({ length: 220 }, (_, i) => `19:44  Line ${i} of the lamp's own log.`).join("\n");
    for (const part of report.parts) {
      if (part.optional === true) {
        Object.assign(part, { included: true, fields: [{ label: "Lines", value: lines, code: true }] });
      }
    }
    for (const [width, height] of [[1440, 900], [390, 844]] as const) {
      const { page, close } = await fresh([space("graceui"), { ...demo, topics: { ...demo.topics, "lantern.report": report } }],
                                          { width, height });
      try {
        await openFromRail(page, "records", "demo.log");
        const bar = page.locator("[data-section='report'] [data-share]");
        await bar.waitFor();
        // Where the bar is on the screen, and whether a press on Copy's middle would reach Copy.
        const seen = () => page.evaluate(() => {
          const at = document.querySelector("[data-share]")!.getBoundingClientRect();
          const parts = [...document.querySelectorAll("[data-section='report'] [data-part]")];
          const end = parts.at(-1)!.getBoundingClientRect().bottom;
          const copy = document.querySelector("[data-share-part='copy']")!.getBoundingClientRect();
          const hit = document.elementFromPoint(copy.x + copy.width / 2, copy.y + copy.height / 2);
          return { top: at.top, bottom: at.bottom, end, room: innerHeight,
                   pressed: hit?.closest("[data-share-part='copy']") != null };
        });
        const part = page.locator("[data-section='report'] [data-part]").nth(1);
        await part.evaluate((e) => e.scrollIntoView({ block: "start" }));
        const reading = await seen();
        assert.ok(reading.end > reading.room * 2, "the report goes on well past the page's foot");
        assert.ok(Math.abs(reading.bottom - reading.room) <= 1, `held at the foot: ${JSON.stringify(reading)}`);
        assert.equal(reading.pressed, true);
        assert.deepEqual(await violations(page), []);
        assert.deepEqual(await lowContrast(page), []);
        await bar.evaluate((e) => e.parentElement!.scrollIntoView({ block: "end" }));
        await page.evaluate(() => scrollBy(0, 40));
        const ended = await seen();
        assert.ok(ended.top >= ended.end && ended.top - ended.end < 24, `at rest at its end: ${JSON.stringify(ended)}`);
        assert.equal(ended.pressed, true);
        // A switch come to by Tab is above the bar, never under it.
        await page.locator("[data-section='report'] [role='switch']").first().focus();
        await page.evaluate(() => scrollTo(0, 0));
        await page.locator("[data-section='report'] [role='switch']").first().evaluate((e) =>
          e.scrollIntoView({ block: "nearest" }));
        const clear = await page.evaluate(() => document.activeElement!.getBoundingClientRect().bottom <=
          document.querySelector("[data-share]")!.getBoundingClientRect().top);
        assert.equal(clear, true);
        // The words of a form: under their label, as wide as the form.
        await openFromRail(page, "lanterns", "demo.keepers");
        const prose = page.locator(".form textarea[data-prose]").first();
        await prose.waitFor();
        const wide = await prose.evaluate((e) => [e.getBoundingClientRect().width,
                                                  e.closest(".form")!.getBoundingClientRect().width]);
        assert.ok(wide[0]! > wide[1]! - 40, `as wide as the form: ${wide.map(Math.round).join(" of ")}`);
      } finally {
        await close();
      }
    }
  });

  test("a report's Copy and Save: the space's text on the clipboard, a download of it, nothing sent; greyed while " +
       "blocked; neither on a paired device (D263)", async () => {
    const demo = space("demo");
    const share = (demo.topics ?? {})["lantern.report"] as { share: { text: string; file: string } };
    const { page, requests, close } = await fresh();
    try {
      await page.context().grantPermissions(["clipboard-read", "clipboard-write"]);
      await openFromRail(page, "records", "demo.log");
      const bar = page.locator("[data-section='report'] [data-share]");
      await bar.waitFor();
      const copy = bar.locator("[data-share-part='copy']");
      const save = bar.locator("[data-share-part='save']");
      assert.equal(await copy.isDisabled(), false);
      await copy.click();
      await page.waitForFunction(() =>
        document.querySelector("[data-share-part='copy']")?.textContent === "Copied");
      assert.equal(await page.evaluate(() => navigator.clipboard.readText()), share.share.text);
      const before = requests.length;
      const [download] = await Promise.all([page.waitForEvent("download"), save.click()]);
      assert.equal(download.suggestedFilename(), share.share.file);
      const path = await download.path();
      assert.equal(readFileSync(path, "utf8"), share.share.text);
      assert.equal(host.received.filter((f) => f.t === "cmd" && f.name === "report.save").length, 0);  // no request
      assert.deepEqual(requests.slice(before).filter((u) => !u.startsWith("blob:")), []);
      assert.deepEqual(await violations(page), []);
      await page.waitForFunction(() =>
        document.querySelector("[data-share-part='copy']")?.textContent === "Copy");  // its two seconds over
    } finally {
      await close();
    }
    // Blocked: greyed, with the space's words.
    const blocked = { ...demo, topics: { ...demo.topics,
      "lantern.report": { ...(demo.topics ?? {})["lantern.report"] as object,
                          share: { blocked: "Remove the path in Your notes before sharing." } } } };
    const { page: greyedPage, close: closeGreyed } = await fresh([space("graceui"), blocked]);
    try {
      await openFromRail(greyedPage, "records", "demo.log");
      const bar = greyedPage.locator("[data-section='report'] [data-share]");
      await bar.waitFor();
      assert.equal(await bar.locator("[data-share-part='copy']").isDisabled(), true);
      assert.equal(await bar.locator("[data-share-part='save']").isDisabled(), true);
      assert.equal(await bar.locator(".preview__share-words").textContent(), "Remove the path in Your notes before sharing.");
      assert.deepEqual(await lowContrast(greyedPage), []);
    } finally {
      await closeGreyed();
    }
    // A paired device: the preview's parts, and neither button.
    host = await startHost(DIST, builtinSpaces());
    host.setView("device");
    const device = await openPage(browser, host);
    try {
      await openFromRail(device.page, "records", "demo.log");
      await device.page.locator("[data-section='report'] [data-part='summary']").waitFor();
      assert.equal(await device.page.locator("[data-share]").count(), 0);
    } finally {
      await device.close();
      await host.close();
    }
  });

  test("a page on this PC alone: absent from a paired device's view, present on this PC (D264)", async () => {
    host = await startHost(DIST, builtinSpaces());
    host.setView("device");
    const device = await openPage(browser, host);
    try {
      await openFromRail(device.page, "records", "demo.log");  // its category open, its pages listed
      if ((await device.page.locator("[data-rail='page:demo.log']").count()) === 0) {
        await device.page.locator("[data-rail='category:records']").first().click();
      }
      await device.page.locator("[data-rail='page:demo.log']").first().waitFor({ state: "attached" });
      assert.equal(await device.page.locator("[data-rail='page:demo.workbench']").count(), 0);
      assert.equal(await device.page.locator(".related a, .related button", { hasText: "Workbench" }).count(), 0);
      // Nor does search find it there (EldenNet's point 4): the same shown pages as the rail.
      await device.page.locator("#search").fill("Workbench");
      await device.page.locator(".search__count", { hasText: "No results" }).waitFor({ state: "attached" });
      assert.equal(await device.page.locator("#search-results [role=option]", { hasText: "Workbench" }).count(), 0);
      await device.page.locator("#search").fill("Lamps");  // the same search finds a page the device has
      await device.page.locator("#search-results [role=option]", { hasText: "Lamps" }).first().waitFor();
    } finally {
      await device.close();
      await host.close();
    }
    const { page, close } = await fresh();
    try {
      await page.locator("#search").fill("Workbench");  // on this PC, search finds it
      await page.locator("#search-results [role=option]", { hasText: "Workbench" }).first().waitFor();
      await page.keyboard.press("Escape");
      await openFromRail(page, "records", "demo.workbench");
      await page.locator("[data-gate='open']").waitFor();
    } finally {
      await close();
    }
  });

  test("a page shown with a setting: absent until the settings come, then there at once (D258; EldenNet's point 5)",
       async () => {
    host = await startHost(DIST, builtinSpaces());
    host.hold("demo", "settings");
    const held = await openPage(browser, host);
    try {
      const { page } = held;
      await page.locator("[data-rail='category:records']").first().waitFor();
      if ((await page.locator("[data-rail='page:demo.log']").count()) === 0) {
        await page.locator("[data-rail='category:records']").first().click();
      }
      await page.locator("[data-rail='page:demo.log']").first().waitFor({ state: "attached" });
      await page.waitForTimeout(300);
      assert.equal(await page.locator("[data-rail='page:demo.workbench']").count(), 0);  // its switch not yet known
      host.release("demo", "settings");  // lantern.enabled is on by default: the page comes at once
      await page.locator("[data-rail='page:demo.workbench']").first().waitFor({ state: "attached" });
    } finally {
      await held.close();
      await host.close();
    }
  });

  test("a gated page asks for nothing until its gate is opened: its master list's rows wait with it (D258, D291)", async () => {
    // The Workbench given the Lightings' master list, read a page at a time by its own command.
    const spaces = builtinSpaces();
    const demo = spaces.find((s) => s.pages.space === "demo");
    const lightings = demo?.pages.pages.find((p) => p.id === "demo.lightings");
    const bench = demo?.pages.pages.find((p) => p.id === "demo.workbench");
    assert.ok(lightings?.master !== undefined && bench !== undefined);
    bench.master = lightings.master;
    const { page, close } = await fresh(spaces);
    try {
      // The master list's own ask: its command with its args, apart from another page's use of the same command.
      const asked = () => host.received.filter((f) => f.t === "cmd" && f.name === "lightings.page" &&
        JSON.stringify((f as { args?: unknown }).args ?? null).includes('"view":"list"')).length;
      await page.waitForTimeout(600);  // the landing page's own asks, made and counted first
      const before = asked();
      await openFromRail(page, "records", "demo.workbench");
      await page.locator("[data-gate='open']").waitFor();
      await page.waitForTimeout(600);
      assert.equal(asked(), before, "nothing of the page asked for before its gate is opened");
      await page.locator("[data-gate='open']").click();
      for (let i = 0; i < 100 && asked() === before; ++i) {
        await page.waitForTimeout(50);
      }
      assert.ok(asked() > before, "its rows asked for once the gate is opened");
    } finally {
      await close();
    }
  });

  test("a gated page: its words once a session before anything shows, its ribbon, and present only with its setting (D258)", async () => {
    const { page, close } = await fresh();
    try {
      await openFromRail(page, "records", "demo.workbench");
      await page.locator("[data-gate='open']").waitFor();
      assert.match((await page.locator(".gate").textContent()) ?? "", /raw readings, unworded/);
      assert.equal(await page.locator(".tiles, .kv, [data-ribbon]").count(), 0);  // nothing of it until opened
      assert.equal(host.received.filter((f) => f.t === "sub" && f.topic === "lantern.status").length > 0, true);  // (the lamp's)
      await page.locator("[data-gate='open']").click();
      await page.locator("[data-ribbon]").waitFor();
      assert.equal(await page.locator("[data-ribbon]").textContent(), "Raw readings");
      await page.locator(".kv__value", { hasText: "412 °C" }).waitFor();
      // Once a session: away and back, no gate.
      await openFromRail(page, "records", "demo.log");
      await openFromRail(page, "records", "demo.workbench");
      assert.equal(await page.locator("[data-gate]").count(), 0);
      assert.deepEqual(await violations(page), []);
      // Its setting off: the page goes from the rail, and the view leaves it.
      await openFromRail(page, "lanterns", "demo.behaviour");
      await page.locator("[data-row='setting:lantern.enabled'] [role=switch]").click();
      await page.waitForFunction(() => document.querySelector("[data-rail='page:demo.workbench']") === null);
    } finally {
      await close();
    }
  });

  test("a flow: its steps, the space's step, Back, Skip, Next and Done, one press at a time; an action opens it (D278)",
       async () => {
    const { page, close } = await fresh();
    try {
      await openFlow(page, host);
      assert.equal(await page.locator("[data-rail='page:demo.setup']").count(), 0, "outside the rail");
      assert.equal(await page.locator("[data-rail='category:lanterns'][aria-expanded='true']").count(), 1,
                   "its category open on the rail");
      assert.deepEqual(await page.locator(".flow-step__name").evaluateAll((els) => els.map((e) => e.textContent)),
                       ["Welcome", "The flame", "A first trim", "Ready"]);
      assert.equal(await page.locator(".flow-step[aria-current='step']").getAttribute("data-step"), "welcome");
      assert.equal(await page.locator("[role=tab]").count(), 0, "no tabs: its steps are its space's");
      assert.equal(await page.locator("[data-flow-go='back']").count(), 0, "no Back on the first step");
      await page.locator("[data-flow-go='next']").click();
      await page.waitForFunction(() => document.querySelector("[data-flow-go='next']")?.textContent === "Next");
      let sent = host.received.filter((f) => f.t === "cmd" && f.name === "setup.step").at(-1);
      assert.deepEqual(sent?.args, { step: "welcome", go: "next" });
      // The space moves it: its step drawn, the one before checked, Back now.
      await stepTo(page, host, "flame", { done: ["welcome"] });
      assert.equal(await page.locator(".flow-step.is-done").getAttribute("data-step"), "welcome");
      assert.match((await page.locator(".flow-step.is-done").textContent()) ?? "", /\(done\)/);
      await page.locator("[data-section='oil']").waitFor();  // it comes with its topic (D443)
      assert.deepEqual(await page.locator("main [data-row]").evaluateAll((els) => els.map((e) => e.getAttribute("data-row"))),
                       ["colour", "brightness", "oil_kind", "oil_grade"].map((key) => `shortcut:lantern.${key}`));
      assert.equal(await page.locator("[data-flow-go='back']").count(), 1);
      // An optional step: Skip; what Next waits for, in the space's words, and Next sends nothing.
      await stepTo(page, host, "trim", { blocked: "Trim the wick first." });
      assert.equal(await page.locator("[data-flow-go='skip']").count(), 1);
      assert.equal(await page.locator("[data-flow-go='next']").getAttribute("aria-disabled"), "true");
      assert.match((await page.locator(".flow-foot__note").textContent()) ?? "", /Trim the wick first\./);
      const before = host.received.length;
      await page.locator("[data-flow-go='next']").click({ force: true });  // aria-disabled: a press does nothing
      await page.waitForTimeout(100);
      assert.equal(host.received.filter((f, i) => i >= before && f.t === "cmd").length, 0, "Next waits");
      // A refusal: its words above the buttons.
      host.refuse.set("setup.step", "not_now");
      await page.locator("[data-flow-go='skip']").click();
      await page.locator(".flow-foot__note--refused").waitFor();
      assert.match((await page.locator(".flow-foot__note--refused").textContent()) ?? "", /Not possible right now\./);
      sent = host.received.filter((f) => f.t === "cmd" && f.name === "setup.step").at(-1);
      assert.deepEqual(sent?.args, { step: "trim", go: "skip" });
      host.refuse.delete("setup.step");
      // Page Up and Down leave a flow alone: outside the rail's order.
      await page.locator("#page-title").focus();
      await page.keyboard.press("PageDown");
      assert.equal(await page.locator("main.page").getAttribute("data-page"), "demo.setup");
      // The last step: Done, by the flow's own label; answered, the flow's then.
      await stepTo(page, host, "ready");
      assert.equal((await page.locator("[data-flow-go='done']").textContent())?.trim(), "Light it");
      await page.locator("[data-flow-go='done']").click();
      await page.locator("main.page[data-page='demo.overview']").waitFor();
      sent = host.received.filter((f) => f.t === "cmd" && f.name === "setup.step").at(-1);
      assert.deepEqual(sent?.args, { step: "ready", go: "done" });
      // Set up again, refused: its words under the header, and nothing opens.
      host.refuse.set("setup.restart", "not_now");
      await page.locator(".page__actions [data-action='setup']").click();
      await page.locator(".page__notice").waitFor();
      assert.equal(await page.locator("main.page").getAttribute("data-page"), "demo.overview");
      assert.deepEqual(await violations(page), []);
    } finally {
      await close();
    }
  });

  test("a flow whose state says start lands the dashboard on it at load, once; the player's move first, never (D278)",
       async () => {
    const asking = () => builtinSpaces().map((s) => s.pages.space !== "demo" ? s : {
      ...s, topics: { ...s.topics, "lantern.setup": { ...(s.topics?.["lantern.setup"] as object), start: true } },
    });
    const first = await fresh(asking());
    try {
      await first.page.locator("main.page[data-page='demo.setup']").waitFor();
      assert.equal(await first.page.locator(".flow-step[aria-current='step']").getAttribute("data-step"), "welcome");
      // Once a page load: the player leaves it, and it stays left though its state still asks.
      await openFromRail(first.page, "lanterns", "demo.behaviour");
      await first.page.waitForTimeout(300);
      assert.equal(await first.page.locator("main.page").getAttribute("data-page"), "demo.behaviour");
    } finally {
      await first.close();
    }
    // A state that does not ask: the dashboard starts where it always does.
    const second = await fresh();
    try {
      await second.page.locator("main.page[data-page='demo.overview']").waitFor();
      await second.page.waitForTimeout(300);
      assert.equal(await second.page.locator("main.page").getAttribute("data-page"), "demo.overview");
    } finally {
      await second.close();
    }
  });

  test("the isle's map: its tiles asked for at its revision, drawn, turned and tilted with the keys (D296, D300)",
       async () => {
    const { page, problems, close } = await fresh();
    try {
      await page.locator(".rail__foot [data-rail='category:records']").click();
      await page.locator(".rail__foot [data-rail='page:demo.map']").click();
      await page.locator("main[data-page='demo.map']").waitFor();
      const canvas = page.locator("canvas.map__canvas");
      await canvas.waitFor();
      assert.equal(await canvas.getAttribute("aria-label"), "The isle, a 3D map");
      // Its tiles: the coarsest level whole and the heights, at the revision the topic published, within the grids.
      await page.waitForFunction(() => document.querySelector(".map__status")?.textContent?.startsWith("Facing"));
      for (let i = 0; i < 100 && !host.tiles.some((t) => t.startsWith("/tiles/demo/isle/image/1/2/")); ++i) {
        await page.waitForTimeout(50);
      }
      assert.ok(host.tiles.some((t) => t.startsWith("/tiles/demo/isle/image/1/2/")), host.tiles.join(" "));
      assert.ok(host.tiles.some((t) => t.startsWith("/tiles/demo/isle/height/1/2/")), host.tiles.join(" "));
      for (const t of host.tiles) {
        const [, , , , , rev, level, x, y] = t.split("/").map((p) => Number(p));
        assert.equal(rev, 1, t);
        const grid = t.includes("/image/") ? [16, 8, 4][level ?? 0] : [8, 4, 2][level ?? 0];
        assert.ok(grid !== undefined && (x ?? 99) < grid && (y ?? 99) < grid, t);
      }
      // Drawn: the canvas holds the land, not one flat colour (a flat canvas's image is a few kilobytes).
      await page.waitForTimeout(500);
      const shot = await canvas.screenshot({}) as Buffer;
      assert.ok(shot.length > 20000, `the map's canvas looks empty (${shot.length} bytes)`);
      // The isle's image ends in a round edge though its heights go on (D402): past it there is only the ground behind.
      // Seen whole from above, the map's square is a little over nine tenths of the canvas's height; two fifths of it
      // from the middle each way is inside the square's corner and outside the round edge.
      const box = await canvas.boundingBox();
      assert.ok(box !== null);
      const aside = (0.4 * box.height) / box.width;
      const [middle, frame, ...corners] = await pixelsOf(page, shot,
        [[0.5, 0.5], [0.01, 0.01], [0.5 - aside, 0.1], [0.5 + aside, 0.1], [0.5 - aside, 0.9], [0.5 + aside, 0.9]]);
      assert.notDeepEqual(middle, frame, "the middle is land");
      for (const corner of corners) {
        assert.deepEqual(corner, frame, `the ground alone past the edge: ${JSON.stringify(corners)}`);
      }
      // The keys, on the focused map: turn, tilt, then back to the whole map.
      await canvas.focus();
      await page.keyboard.press("e");
      await page.keyboard.press("e");
      assert.equal(await page.locator(".map__status").textContent(), "Facing north-east, from straight above.");
      await page.keyboard.press("PageUp");
      await page.keyboard.press("PageUp");
      assert.equal(await page.locator(".map__status").textContent(), "Facing north-east, tilted 20°.");
      await page.keyboard.press("Home");
      assert.equal(await page.locator(".map__status").textContent(), "Facing north, from straight above.");
      assert.deepEqual(problems, []);
    } finally {
      await close();
    }
  });

  test("the isle's layers: the legend, the focus walk, a lantern's detail, the timeline, the seen command (D307–D311)",
       async () => {
    const { page, problems, close } = await fresh();
    try {
      await page.locator(".rail__foot [data-rail='category:records']").click();
      await page.locator(".rail__foot [data-rail='page:demo.map']").click();
      await page.locator("main[data-page='demo.map']").waitFor();
      const canvas = page.locator("canvas.map__canvas");
      await page.waitForFunction(() => document.querySelector(".map__status")?.textContent?.startsWith("Facing"));
      // The legend: every published layer, bottom to top; the walk hidden, as its setting opens it (D307). Its rows
      // come as the layers' topics do, so the check waits for all four.
      await page.waitForFunction(() => document.querySelectorAll(".map__key").length === 4);
      assert.deepEqual(await page.locator(".map__key").evaluateAll((els) => els.map((e) =>
        [e.textContent, e.getAttribute("aria-pressed")])),
      [["The harbour", "true"], ["The keepers' walk", "false"], ["Lanterns", "true"], ["Names", "true"]]);
      // No lamp is chosen yet: the section that draws the chosen one waits, as a master page's detail does (D215).
      assert.equal(await page.locator("text=The lamp chosen").count(), 0);
      // The focus walk: F to the item nearest the middle, the arrows on to a lantern, Enter for its detail.
      await page.waitForTimeout(800);
      await canvas.focus();
      await page.keyboard.press("f");
      const status = () => page.locator(".map__status").textContent();
      assert.equal(await status(), "Names: The high moor");
      assert.equal(await page.locator(".map__tip").textContent(), "Names: The high moor");
      for (let i = 0; i < 6 && !(await status())?.startsWith("Lanterns: The harbour-mouth"); ++i) {
        await page.keyboard.press("ArrowDown");
      }
      assert.equal(await status(), "Lanterns: The harbour-mouth lamp, behind its green glass");
      await page.keyboard.press("Enter");
      await page.locator("text=The lamp chosen").waitFor();
      await page.locator("text=Green, for the harbour mouth").waitFor();
      // Escape leaves the walk for moving the map, and the page stays.
      await page.keyboard.press("Escape");
      assert.ok((await status())?.startsWith("Facing"));
      assert.equal(await page.locator("main[data-page='demo.map']").count(), 1);
      // The legend shows the walk for the moment; the space is not told (no command).
      const before = host.received.filter((f) => f.t === "cmd").length;
      await page.locator(".map__key[data-layer='walk']").click();
      assert.equal(await page.locator(".map__key[data-layer='walk']").getAttribute("aria-pressed"), "true");
      assert.equal(host.received.filter((f) => f.t === "cmd").length, before);
      // The timeline: now at first; dragged back, it says how far into play.
      assert.equal(await page.locator(".map__timeline-words").textContent(), "Now");
      await page.locator(".map__timeline-range").evaluate((el) => {
        (el as HTMLInputElement).value = "1500";
        el.dispatchEvent(new Event("input", { bubbles: true }));
      });
      assert.equal(await page.locator(".map__timeline-words").textContent(), "25 min of play");
      // Closing the map (another page): the space's seen command with the map and how long it was shown (D310).
      await page.locator(".related a, .related [data-related], [data-rail='page:demo.overview']").first().click();
      await page.locator("main[data-page='demo.overview']").waitFor();
      await page.waitForTimeout(200);
      const seen = host.received.filter((f) => f.t === "cmd" && f.name === "isle.seen");
      assert.equal(seen.length, 1);
      const args = seen[0]?.args as { map?: string; shown_ms?: number };
      assert.equal(args.map, "isle");
      assert.ok(typeof args.shown_ms === "number" && args.shown_ms > 500, JSON.stringify(args));
      assert.deepEqual(problems, []);
    } finally {
      await close();
    }
  });

  test("a graph's chains (1.30, proposal 0021): a row each, its steps lit in turn, the chain framed, a step "
       + "opened", async () => {
    const { page, problems, close } = await fresh();
    try {
      await page.locator(".rail__foot [data-rail='category:records']").click();
      await page.locator(".rail__foot [data-rail='page:demo.year']").click();
      await page.locator("main[data-page='demo.year']").waitFor();
      await page.locator("canvas.graph__canvas[data-graph='year']").waitFor();
      // A row a keeper, in the order of their first steps, as grace-view's; its title and its count of shown steps.
      const titles = page.locator(".graph__chain-title");
      assert.equal(await titles.count(), 12);
      // The nodes' pictures (1.31, D370): asked for of the page's own origin, each once, and a step's drawn in its row.
      for (let i = 0; i < 100 && !host.pictures.includes("/api/picture/demo/spring.event-01"); ++i) {
        await page.waitForTimeout(50);
      }
      assert.ok(host.pictures.includes("/api/picture/demo/spring.event-01"), host.pictures.join(" "));
      assert.equal(new Set(host.pictures).size, host.pictures.length, host.pictures.join(" "));
      await page.locator(".graph__chain:has([data-chain='keeper.person-07']) .graph__step-picture").first().waitFor();
      const orla = page.locator(".graph__chain-title[data-chain='keeper.person-00']");
      assert.equal(await orla.getAttribute("aria-pressed"), "false");
      assert.match((await orla.textContent()) ?? "", /^Orla Venn\d+ steps$/);
      const steps = page.locator(".graph__chain:has([data-chain='keeper.person-00']) .graph__step");
      assert.ok(await steps.count() > 1);
      assert.equal(await steps.first().locator(".graph__step-n").textContent(), "1");
      // → on its title lights its first step, in the row and the graph's status.
      const status = () => page.locator(".graph__status").textContent();
      await orla.focus();
      await page.keyboard.press("ArrowRight");
      const first = await steps.first().locator(".graph__step-label").textContent();
      assert.equal(await steps.first().getAttribute("aria-current"), "true");
      assert.ok((await status())?.startsWith(`${first},`), await status() ?? "");
      await page.keyboard.press("ArrowRight");
      assert.equal(await steps.nth(1).getAttribute("aria-current"), "true");
      await page.keyboard.press("ArrowLeft");
      assert.equal(await steps.first().getAttribute("aria-current"), "true");
      // Enter frames the chain (pressed); again, with one of its steps lit, opens that step.
      await page.keyboard.press("Enter");
      assert.equal(await orla.getAttribute("aria-pressed"), "true");
      assert.equal(await page.locator(".graph__chain--framed").count(), 1);
      await page.keyboard.press("Enter");
      await page.locator(".graph__detail").waitFor();
      assert.equal(await page.locator(".graph__detail").getAttribute("aria-label"), first);
      // Escape closes the card first, then lets the framing go.
      await page.keyboard.press("Escape");
      assert.equal(await page.locator(".graph__detail").count(), 0);
      assert.equal(await orla.getAttribute("aria-pressed"), "true");
      await page.keyboard.press("Escape");
      assert.equal(await orla.getAttribute("aria-pressed"), "false");
      // A click on a step lights and opens it; a click on another row's title frames that chain alone.
      await steps.nth(1).click();
      const second = await steps.nth(1).locator(".graph__step-label").textContent();
      assert.equal(await steps.nth(1).getAttribute("aria-current"), "true");
      await page.locator(".graph__detail").waitFor();
      assert.equal(await page.locator(".graph__detail").getAttribute("aria-label"), second);
      await titles.nth(1).click();
      assert.equal(await titles.nth(1).getAttribute("aria-pressed"), "true");
      assert.equal(await orla.getAttribute("aria-pressed"), "false");
      // The legend's kinds rule the rows too: the talks, hidden at first, join them when shown.
      const before = await steps.count();
      await page.locator(".graph__key[data-kind='talk']").click();
      assert.ok(await steps.count() > before);
      assert.deepEqual(problems, []);
    } finally {
      await close();
    }
  });

  test("the year's graph: drawn, its legend, the keys' walk, a node's card, a place's lamp, another season (D361, "
       + "D365)", async () => {
    const { page, problems, close } = await fresh();
    try {
      await page.locator(".rail__foot [data-rail='category:records']").click();
      await page.locator(".rail__foot [data-rail='page:demo.year']").click();
      await page.locator("main[data-page='demo.year']").waitFor();
      const canvas = page.locator("canvas.graph__canvas[data-graph='year']");
      await canvas.waitFor();
      assert.equal(await canvas.getAttribute("aria-label"),
                   "The keepers' year, a 3D graph: 34 Events, 12 People, 4 Stories, 12 Places, 12 Talks");
      // Drawn: lit bodies and links, not one flat colour.
      await page.waitForTimeout(500);
      const shot = await canvas.screenshot({}) as Buffer;
      assert.ok(shot.length > 20000, `the graph's canvas looks empty (${shot.length} bytes)`);
      // The legend: every kind the graph declares, the talks left out until the player adds them.
      assert.deepEqual(await page.locator(".graph__key").evaluateAll((els) => els.map((e) =>
        [e.getAttribute("data-kind"), e.getAttribute("aria-pressed")])),
      [["event", "true"], ["person", "true"], ["story", "true"], ["place", "true"], ["talk", "false"]]);
      // No place is chosen yet: the section that draws its lamp waits, as on the isle (D312).
      assert.equal(await page.locator("text=The lamp chosen").count(), 0);
      // The keys: → through the shown things in time (the talks skipped), Enter for a node's own card.
      await canvas.focus();
      const status = () => page.locator(".graph__status").textContent();
      await page.keyboard.press("ArrowRight");
      assert.ok((await status())?.startsWith("North light, Places,"), await status() ?? "");
      await page.keyboard.press("ArrowRight");
      assert.ok((await status())?.startsWith("Orla Venn, People,"), await status() ?? "");
      // The focus follows its thing by id across a new body (D366): spring's first falls out, Orla Venn stays focused.
      const spring = builtinSpaces().find((sp) => sp.pages.space === "demo")!.topics["lantern.year_part/spring"] as
        { nodes: { id: string }[]; links: { from: string; to: string }[] };
      host.push("demo", "lantern.year_part/spring", {
        nodes: spring.nodes.filter((n) => n.id !== "place-00"),
        links: spring.links.filter((l) => l.from !== "place-00" && l.to !== "place-00"),
      } as never);
      await page.waitForFunction(() => document.querySelector("canvas.graph__canvas[data-graph='year']")
        ?.getAttribute("aria-label")?.includes("11 Places") === true);
      assert.ok((await status())?.startsWith("Orla Venn, People,"), await status() ?? "");
      host.push("demo", "lantern.year_part/spring", spring as never);
      await page.waitForFunction(() => document.querySelector("canvas.graph__canvas[data-graph='year']")
        ?.getAttribute("aria-label")?.includes("12 Places") === true);
      assert.ok((await status())?.startsWith("Orla Venn, People,"), await status() ?? "");
      await page.keyboard.press("Enter");
      await page.locator(".graph__detail[aria-label='Orla Venn']").waitFor();
      assert.equal(await page.locator(".graph__detail-tip").textContent(), "Met at North light");
      assert.ok(await page.locator(".graph__detail-links li").count() > 0);
      await page.keyboard.press("Escape");
      assert.equal(await page.locator(".graph__detail").count(), 0);
      // ↓ walks the chosen one's links, and the next → goes on in time from where the focus is.
      await page.keyboard.press("ArrowDown");
      assert.ok(!(await status())?.startsWith("Orla Venn,"), await status() ?? "");
      // Escape lets the focus go; → starts again at the first. A place with a lamp: Enter opens its member below the
      // graph, as a map's mark does.
      await page.keyboard.press("Escape");
      assert.equal(await status(), "");
      for (let i = 0; i < 3; ++i) await page.keyboard.press("ArrowRight");
      assert.ok((await status())?.startsWith("Harbour wall, Places,"), await status() ?? "");
      await page.keyboard.press("Enter");
      await page.locator("text=The lamp chosen").waitFor();
      await page.locator("text=Green, for the harbour mouth").waitFor();
      // The legend adds the talks for the moment; the space is not told (no command).
      const before = host.received.filter((f) => f.t === "cmd").length;
      await page.locator(".graph__key[data-kind='talk']").click();
      assert.equal(await page.locator(".graph__key[data-kind='talk']").getAttribute("aria-pressed"), "true");
      assert.equal(host.received.filter((f) => f.t === "cmd").length, before);
      // The range: from a later time, the counts are of what falls within it.
      await page.locator(".graph__range-input").first().evaluate((el) => {
        (el as HTMLInputElement).value = "3600";
        el.dispatchEvent(new Event("input", { bubbles: true }));
      });
      assert.ok((await page.locator(".graph__range-words").textContent())?.startsWith("1 h 00 min to "));
      assert.notEqual(await page.locator(".graph__key[data-kind='event'] .graph__count").textContent(), "34");
      // Another season (D365): its own year, the legend and range begun afresh, the lamp chosen in winter let go.
      const scope = page.locator("select[data-scope]");
      assert.equal(await scope.inputValue(), "winter");
      await scope.selectOption("autumn");
      const autumn = "The keepers' year, a 3D graph: 1 Events, 1 People, 2 Places";
      await page.waitForFunction((words) => document.querySelector("canvas.graph__canvas[data-graph='year']")
        ?.getAttribute("aria-label") === words, autumn);
      // Of the kinds there is none of that season, no word (D423).
      assert.deepEqual(await page.locator(".graph__key").evaluateAll((els) => els.map((e) => e.getAttribute("data-kind"))),
                       ["event", "person", "place"]);
      assert.equal(await page.locator("text=Green, for the harbour mouth").count(), 0);
      assert.equal(await status(), "");
      // Back to winter: its year as it opens, nothing chosen.
      await scope.selectOption("winter");
      await page.waitForFunction(() => document.querySelector("canvas.graph__canvas[data-graph='year']")
        ?.getAttribute("aria-label")?.includes("34 Events") === true);
      assert.equal(await page.locator("text=Green, for the harbour mouth").count(), 0);
      assert.deepEqual(problems, []);
    } finally {
      await close();
    }
  });

  test("a map with its chosen item's detail in the other column stays the same map when one is chosen (D426, D312)", async () => {
    const demo = structuredClone(space("demo"));
    const sections = demo.pages.pages.find((p) => p.id === "demo.map")!.sections!;
    sections[0]!.column = 1;
    sections[1]!.column = 2;
    const { page, close } = await fresh([space("graceui"), demo], { width: 1600, height: 900 });
    try {
      await openFromRail(page, "records", "demo.map");
      const canvas = page.locator("canvas.map__canvas");
      await page.waitForFunction(() => document.querySelector(".map__status")?.textContent?.startsWith("Facing"));
      await page.waitForFunction(() => document.querySelectorAll(".map__key").length === 4);
      const wide = await canvas.evaluate((e) => (e.dataset.first = "yes", e.getBoundingClientRect().width));
      await page.waitForTimeout(800);
      await canvas.focus();
      await page.keyboard.press("f");
      const status = () => page.locator(".map__status").textContent();
      for (let i = 0; i < 6 && !(await status())?.startsWith("Lanterns: The harbour-mouth"); ++i) {
        await page.keyboard.press("ArrowDown");
      }
      await page.keyboard.press("Enter");
      await page.locator("text=The lamp chosen").waitFor();
      const after = await canvas.evaluate((e) => ({ first: e.dataset.first, focused: document.activeElement === e,
                                                    width: e.getBoundingClientRect().width }));
      assert.deepEqual([after.first, after.focused], ["yes", true]);
      assert.ok(after.width < wide * 0.7, `it gives its detail room: ${after.width} of ${wide}`);
    } finally {
      await close();
    }
  });

  test("a map whose revision is not published shows nothing at all (invariant 2, D296)", async () => {
    const spaces = builtinSpaces().map((s) => s.pages.space !== "demo" ? s : {
      ...s, topics: Object.fromEntries(Object.entries(s.topics).filter(([k]) => k !== "isle.revision")) });
    const { page, close } = await fresh(spaces);
    try {
      await page.locator(".rail__foot [data-rail='category:records']").click();
      await page.locator(".rail__foot [data-rail='page:demo.map']").click();
      await page.locator("main[data-page='demo.map']").waitFor();
      await page.waitForTimeout(400);
      assert.equal(await page.locator(".map, canvas").count(), 0);
      assert.equal(host.tiles.length, 0);
    } finally {
      await close();
    }
  });

  test("a space's foot categories sit at the rail's foot, under its rule, above GraceUI's own (D248)", async () => {
    const { page, close } = await fresh();
    try {
      await page.locator(".rail__foot [data-rail='category:records']").waitFor();
      assert.equal(await page.locator(".rail__body [data-rail='category:records']").count(), 0);
      assert.equal(await page.locator(".rail__body [data-rail='category:lanterns']").count(), 1);
      // The space's foot first, then GraceUI's tree, each a tree of its own with one tab stop.
      const labels = await page.locator(".rail__foot [role='tree']").evaluateAll(
        (trees) => trees.map((t) => t.getAttribute("aria-label")));
      assert.deepEqual(labels, ["Demo space, at the foot", "GraceUI"]);
      assert.equal(await page.locator(".rail__foot [role='tree'] [tabindex='0']").count(), 2);
      const body = await page.locator(".rail__body").boundingBox();
      const foot = await page.locator(".rail__foot [data-rail='category:records']").boundingBox();
      assert.ok(body && foot && foot.y >= body.y + body.height);
      await page.locator(".rail__foot [data-rail='category:records']").click();
      await page.locator("main[data-page='demo.log']").waitFor();
      assert.equal(await page.locator(".rail__foot [data-rail='page:demo.lamps']").count(), 1);
    } finally {
      await close();
    }
  });

  test("under 1100 px the rail collapses to its marks, each opening a flyout of its pages", async () => {
    const { page, close } = await fresh(builtinSpaces(), { width: 1000, height: 760 });
    try {
      assert.equal(await page.locator(".rail[data-collapsed]").count(), 1);
      assert.equal(await page.locator(".mark").count(), 3);
      // Each mark is its category's line icon (D277): the lamp, the book and GraceUI's mark, no initial left.
      assert.deepEqual(await page.locator(".mark svg[data-icon]").evaluateAll((all) => all.map((e) => e.getAttribute("data-icon"))),
                       ["lamp", "book", "grace"]);
      assert.equal(await page.locator(".mark__glyph").count(), 0);
      await page.locator("[data-rail='category:records']").click();
      await page.locator(".flyout").waitFor();
      // Log, Festival, Lamps, Lightings, Folk, Handbook, Workbench, The isle, The year
      assert.equal(await page.locator(".flyout .flyout__page").count(), 9);
      await page.waitForFunction(() => document.activeElement?.classList.contains("flyout__page") === true);
      await page.keyboard.press("Escape");
      await page.waitForFunction(() => document.querySelector(".flyout") === null);
      assert.equal(await page.evaluate(() => document.activeElement?.getAttribute("data-rail")), "category:records");
      await page.keyboard.press("Enter");
      await page.locator(".flyout [data-rail='page:demo.log']").click();
      await page.locator("main[data-page='demo.log']").waitFor();
    } finally {
      await close();
    }
  });

  test("the collapsed rail's marks all show in a short window, or with the page scrolled; its flyout stands at the " +
       "window's foot when it must be lifted (D477)", async () => {
    // As many categories as EldenNet has: each of Records' pages in one of its own, three of them at the rail's foot.
    const spaces = builtinSpaces();
    const demo = spaces.find((s) => s.pages.space === "demo")!;
    const pages = structuredClone(demo.pages);
    const records = pages.categories.pop()!;
    records.pages.forEach((id, i) => {
      pages.categories.push({ id: `shelf-${i}`, name: `Shelf ${i}`, pages: [id], icon: "book",
                              ...(i > 5 ? { foot: true } : {}) } as never);
      pages.pages.find((p) => p.id === id)!.category = `shelf-${i}`;
    });
    demo.pages = pages;
    const marks = (page: PwPage) => page.locator(".mark").evaluateAll((all) => all.map((e) => {
      const box = e.getBoundingClientRect();
      return { top: box.top, bottom: box.bottom, room: (e as HTMLElement).offsetHeight, height: innerHeight };
    }));
    for (const [width, height] of [[1280, 800], [390, 844], [1000, 700]] as const) {
      const { page, close } = await fresh(spaces, { width, height });
      try {
        await railIs(page, true);
        const all = await marks(page);
        assert.equal(all.length, pages.categories.length + 1);
        assert.ok(all.every((m) => m.top >= 0 && m.bottom <= m.height && m.room >= 24), JSON.stringify([width, height, all]));
        assert.ok(all.every((m, i) => i === 0 || m.top >= all[i - 1]!.bottom), "none over another");
      } finally {
        await close();
      }
    }
    // Shorter than its marks at their least: the last is there once the page is scrolled, on the longest page too.
    const { page, close } = await fresh(spaces, { width: 1000, height: 420 });
    try {
      await railIs(page, true);
      assert.ok((await marks(page)).at(-1)!.bottom > 420);
      const past = (await marks(page)).at(-1)!.bottom - 420;
      await page.evaluate((by) => window.scrollBy(0, by + 24), past);
      await page.waitForFunction(() => {
        const last = [...document.querySelectorAll(".mark")].at(-1)!.getBoundingClientRect();
        return last.bottom <= innerHeight && last.top > innerHeight / 2;
      });
      await page.locator("[data-rail='category:graceui']").click();
      await page.locator(".flyout").waitFor();
    } finally {
      await close();
    }
    // Lifted by the window's own pixels, whatever the Menu size draws them at.
    const short = await fresh(builtinSpaces(), { width: 1000, height: 560 });
    try {
      await short.page.locator("[data-rail='category:records']").click();
      await short.page.locator(".flyout").waitFor();
      const box = await short.page.locator(".flyout").evaluate((e) => {
        const at = e.getBoundingClientRect();
        return { top: at.top, below: innerHeight - at.bottom, lift: (e as HTMLElement).style.getPropertyValue("--flyout-lift") };
      });
      assert.ok(Number.parseFloat(box.lift) > 0 && box.top >= 8 && Math.abs(box.below - 8) <= 1, JSON.stringify(box));
    } finally {
      await short.close();
    }
  });

  test("a table's row of two lines has room over and under them, one of one line its least height; a time is never " +
       "broken (D478)", async () => {
    const spaces = builtinSpaces();
    const demo = spaces.find((s) => s.pages.space === "demo")!;
    const topics = structuredClone(demo.topics) as { [topic: string]: JsonObject };
    const columns = [["when", "Watch"], ["who", "Keeper"], ["what", "What came"], ["kind", "Kind"], ["knows", "Who else knows"]]
      .map(([id, label]) => ({ id: id!, label: label! }));
    topics["lantern.keepers"] = { columns, rows: [
      { id: "a", when: "41 h 12 min", who: "Wren Halloway of the Causeway", what: "Carried the lamp down the north stair",
        kind: "Storms and lamps that failed", knows: "Orla Venn and Pell Harrow" },
      { id: "b", when: "7 min", who: "Orla", what: "Slept", kind: "Rest", knows: "" },
    ] };
    const { page, close } = await fresh([space("graceui"), { ...demo, topics }], { width: 900, height: 900 });
    try {
      await openFromRail(page, "lanterns", "demo.keepers");
      const rows = await page.locator("main .table tbody > tr:not(.table__drawer)").evaluateAll((all) => all.map((row) =>
        [...row.querySelectorAll("td:not(.table__actions)")].filter((td) => (td.textContent ?? "") !== "").map((td) => {
          const range = document.createRange();
          range.selectNodeContents(td);
          const [cell, words] = [td.getBoundingClientRect(), range.getBoundingClientRect()];
          const lines = new Set([...range.getClientRects()].map((r) => Math.round(r.top))).size;
          return { words: td.textContent, lines, over: words.top - cell.top, under: cell.bottom - words.bottom,
                   row: (td as HTMLElement).offsetHeight };
        })));
      const [two, one] = [rows[0]!, rows[1]!];
      assert.equal(two.find((c) => c.words === "41 h 12 min")!.lines, 1);
      assert.ok(two.some((c) => c.lines >= 2), JSON.stringify(two));
      assert.ok(two.every((c) => c.over >= 3.5 && c.under >= 3.5), JSON.stringify(two));
      assert.ok(one.every((c) => c.lines === 1 && c.row === 36), JSON.stringify(one));  // compact rows' least height
    } finally {
      await close();
    }
  });

  // In a large window too, whose page is drawn larger (D483): a line is told by its own px, not the window's (D490).
  for (const [width, height, times] of [[860, 900, 1], [3840, 2000, 5]] as const) {
  test("a table's narrow last column stays beside long words, and their lines stand under each other beside a dot " +
       `(D479), ${width} by ${height}`, async () => {
    const demo = space("demo");
    const topics = structuredClone(demo.topics) as { [topic: string]: JsonObject };
    const words = ("I had a sister once who could name every light along this shore, and she never once got them in the " +
      "wrong order. If you look for the north stair, it went into the sea. ").repeat(times).trim();
    topics["lantern.keepers"] = {
      columns: [{ id: "words", label: "What is said", dot: "dot", tag: "mark" }, { id: "length", label: "Length", numeric: true }],
      rows: [{ id: "a", words, length: "9.4 s", dot: "gold", mark: "In use" }, { id: "b", words: `Hm. ${words}`, length: "10.1 s" }],
    };
    const { page, close } = await fresh([space("graceui"), { ...demo, topics }], { width, height });
    try {
      await openFromRail(page, "lanterns", "demo.keepers");
      const table = page.locator("main .table").first();
      await table.locator("tbody tr").nth(1).waitFor();
      await page.waitForTimeout(200);
      assert.deepEqual(await table.locator("thead th:not(.table__actions)").allTextContents(), ["What is said", "Length"]);
      assert.equal(await table.locator(".table__mark").count(), 0);
      const lefts = await table.locator("tbody tr").evaluateAll((rows) => rows.map((row) => {
        const cell = row.querySelector("td")!;
        const text = [...cell.childNodes].find((n) => n.nodeType === Node.TEXT_NODE && (n.textContent ?? "").length > 20)!;
        const range = document.createRange();
        range.selectNodeContents(text);
        return [...new Set([...range.getClientRects()].map((r) => Math.round(r.left)))];
      }));
      assert.ok(lefts.every((l) => l.length === 1) && lefts[0]![0] === lefts[1]![0], JSON.stringify(lefts));
    } finally {
      await close();
    }
  });
  }

  test("a word longer than its line breaks, and never widens the page (D477)", async () => {
    const spaces = builtinSpaces();
    const demo = spaces.find((s) => s.pages.space === "demo")!;
    demo.pages = structuredClone(demo.pages);
    const page0 = demo.pages.pages.find((p) => p.id === "demo.keepers")!;
    page0.sections![0]!.description = "In %HARBOUR%\\lamps\\north-stair\\wardens\\of-the-long-watch: one file a keeper.";
    const { page, close } = await fresh(spaces);
    try {
      await openFromRail(page, "lanterns", "demo.keepers");
      assert.deepEqual(await sideways(page), []);
    } finally {
      await close();
    }
  });

  test("a category whose only page has its own name is one row, and one mark that opens it (D387)", async () => {
    const spaces = builtinSpaces();
    const demo = spaces.find((s) => s.pages.space === "demo")!;
    const pages = structuredClone(demo.pages);
    const records = pages.categories.find((c) => c.id === "records")!;
    records.pages = records.pages.filter((id) => id !== "demo.log");
    pages.categories.splice(1, 0, { id: "logs", name: "Log", pages: ["demo.log"], icon: "book" } as never);
    pages.pages.find((p) => p.id === "demo.log")!.category = "logs";
    demo.pages = pages;
    const rows = (page: PwPage) => page.locator(".rail [data-space='demo'] [data-rail]").evaluateAll((all) =>
      all.map((e) => `${e.getAttribute("data-rail")}${e.getAttribute("aria-current") === "page" ? " current" : ""}`));
    const { page, problems, close } = await fresh(spaces);
    try {
      const log = page.locator("[data-rail='page:demo.log']");
      await log.waitFor();
      assert.equal(await page.locator("[data-rail='category:logs']").count(), 0);
      assert.equal(await log.getAttribute("aria-level"), "1");
      assert.equal(await log.getAttribute("aria-expanded"), null);
      assert.equal(await log.locator("svg[data-icon='book']").count(), 1);
      // Enter opens it and goes to its heading, as any page's row; Lanterns folds.
      await log.focus();
      await page.keyboard.press("Enter");
      await page.locator("main[data-page='demo.log']").waitFor();
      await page.waitForFunction(() => document.activeElement?.id === "page-title");
      assert.deepEqual(await rows(page), ["category:lanterns", "page:demo.log current", "category:records"]);
      // ↑ and ↓ pass it as a row, and ← and → stay on it: it has nothing to open or fold.
      await log.focus();
      for (const [key, at] of [["ArrowRight", "page:demo.log"], ["ArrowLeft", "page:demo.log"],
                               ["ArrowUp", "category:lanterns"], ["ArrowDown", "page:demo.log"]] as const) {
        await page.keyboard.press(key);
        assert.equal(await page.evaluate(() => document.activeElement?.getAttribute("data-rail")), at, key);
      }
      assert.deepEqual(problems, []);
    } finally {
      await close();
    }
    const narrow = await fresh(spaces, { width: 900, height: 700 });
    try {
      await narrow.page.locator(".mark[data-rail='page:demo.log']").click();
      await narrow.page.locator("main[data-page='demo.log']").waitFor();
      assert.equal(await narrow.page.locator(".flyout").count(), 0);
      assert.equal(await narrow.page.locator(".mark[data-rail='page:demo.log']").getAttribute("aria-current"), "page");
    } finally {
      await narrow.close();
    }
  });

  test("a category's line icon before its name, gold on the open page's; none given, its initial and a kept place (D277)",
       async () => {
    const { page, close } = await fresh(builtinSpaces());
    try {
      const icons = () => page.locator(".tree__category .tree__icon svg[data-icon]")
        .evaluateAll((all) => all.map((e) => e.getAttribute("data-icon")));
      assert.deepEqual(await icons(), ["lamp", "book", "grace"]);
      assert.equal(await page.locator(".tree__category .tree__icon svg line").count() > 0, true);
      const colour = (id: string) => page.locator(`[data-rail='category:${id}'] .tree__icon`)
        .evaluate((e) => getComputedStyle(e).color);
      await page.locator("[data-rail='category:records']").click();
      await page.locator("[data-rail='page:demo.log']").click();
      await page.locator("main[data-page='demo.log']").waitFor();
      assert.notEqual(await colour("records"), await colour("lanterns"));  // gold.hi on the open page's, ink.faint else
    } finally {
      await close();
    }
    // A space whose category has no icon: its initial in the collapsed rail, and an empty place in the tree beside
    // another with one, so that the names line up.
    const plain = space("demo");
    plain.pages = { ...plain.pages, categories: plain.pages.categories.map((c, i) => i === 0 ? { ...c, icon: undefined } : c) };
    const narrow = await fresh([plain, space("graceui")], { width: 1000, height: 760 });
    try {
      assert.equal(await narrow.page.locator(".mark__glyph").count(), 1);
      assert.equal((await narrow.page.locator(".mark__glyph").textContent())?.trim(), "L");
    } finally {
      await narrow.close();
    }
    const wide = await fresh([plain, space("graceui")]);
    try {
      assert.equal(await wide.page.locator("[data-rail='category:lanterns'] .tree__icon").count(), 1);
      assert.equal(await wide.page.locator("[data-rail='category:lanterns'] .tree__icon svg").count(), 0);
    } finally {
      await wide.close();
    }
  });

  test("from two content spaces a switcher heads the rail; a space's status topic lights the lamp", async () => {
    const second = space("demo");
    second.pages = { ...second.pages, space: "demo-b", name: "Second demo",
                     topics: [...second.pages.topics, { id: "status", shape: "state" }] };
    second.topics = { ...second.topics, status: { word: "Ready", tone: "moss", reason: "The lantern is lit." } };
    const { page, problems, close } = await fresh([...builtinSpaces(), second]);
    try {
      assert.equal(await page.locator(".switcher [role=radio]").count(), 2);
      assert.equal(await page.locator(".lamp").count(), 0, "the demo space publishes no status");
      await page.locator("[data-space-switch='demo-b']").click();
      await page.locator("main[data-space='demo-b']").waitFor();
      assert.equal((await page.locator(".wordmark").textContent())?.trim(), "Second demo");
      await page.locator(".lamp").waitFor();
      assert.match((await page.locator(".lamp").textContent()) ?? "", /Ready/);
      await page.locator("#page-title").focus();
      await page.keyboard.press("Control+PageDown");
      await page.locator("main[data-space='demo']").waitFor();
      await page.keyboard.press("/");
      await page.keyboard.type("brightness");
      await page.locator("#search-results .result__space").first().waitFor();
      assert.ok((await page.locator("#search-results .result__space").count()) >= 2, "each result badged with its space");
      assert.deepEqual(problems, []);
    } finally {
      await close();
    }
  });
});
