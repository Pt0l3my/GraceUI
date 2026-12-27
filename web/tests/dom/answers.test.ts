// SPDX-License-Identifier: MIT
// Everything that can be pressed answers the player (DESIGN §3.9, D501), in the built browser view: on every page of
// both built-in spaces, whatever can be pressed looks other than at rest under the pointer, and other again as it is
// pressed; a button whose command is under way says so and sends nothing more, then says how it was answered; one that
// takes no press now is drawn so and says why.
import { after, before, describe, test } from "node:test";
import assert from "node:assert/strict";
import { existsSync } from "node:fs";
import { join } from "node:path";
import type { FakeHost } from "../support/fake-host.ts";
import { startHost } from "../support/fake-host.ts";
import type { PwBrowser, PwPage } from "../support/browser.ts";
import { DIST, launch, openFromRail, openPage, unfoldAll, violations } from "../support/browser.ts";
import { builtinSpaces } from "../support/fixtures.ts";

const built = existsSync(join(DIST, "index.html"));

interface Cdp { send(method: string, args?: object): Promise<never> }

/** No look fades into the next (ui.menu.reduce_motion's own rule). */
const atOnce = (page: PwPage) =>
  page.evaluate(() => void document.documentElement.toggleAttribute("data-reduce-motion", true));

/** What can be pressed on the page now and shows no answer: under the pointer (Chromium's own forced :hover, so that
 * nothing has to be scrolled to or uncovered), or as it is pressed. And how many were looked at. */
async function silentOnes(page: PwPage): Promise<{ silent: string[]; seen: number }> {
  const context = (page as unknown as { context(): { newCDPSession(p: PwPage): Promise<Cdp & { detach(): Promise<void> }> } })
    .context();
  const cdp = await context.newCDPSession(page);
  await page.locator("#page-title").hover();  // off whatever was pressed to come here
  await atOnce(page);
  await page.waitForFunction(() => document.querySelector("[data-pressed]") === null);  // seen 140 ms at least
  try {
    const seen = await page.evaluate(() => {
      const look = (at: Element) => [at, ...at.querySelectorAll("*")].flatMap((e) => ["", "::before", "::after"].map((part) => {
        const s = getComputedStyle(e, part || null);
        return [s.color, s.backgroundColor, s.backgroundImage, s.borderTopColor, s.boxShadow].join("|");
      })).join("\n");
      (window as unknown as { look: typeof look }).look = look;
      const all = [...document.querySelectorAll("button, a[href], select, input.field, textarea, [role='option'], " +
        ".slider__track, .table--opens > tbody > tr:not(.table__drawer)")]
        .filter((e) => (e as HTMLElement).offsetParent !== null && !e.matches(":disabled, [aria-disabled='true']"));
      all.forEach((e, i) => e.setAttribute("data-probe", String(i)));
      return all.map((e) => ({ rest: look(e), field: e.matches("input, textarea"),
                               name: `${e.tagName} .${e.getAttribute("class")} ${(e.textContent ?? "").slice(0, 30)}` }));
    });
    await cdp.send("DOM.enable");
    await cdp.send("CSS.enable");
    const { root } = await cdp.send("DOM.getDocument", { depth: 0 }) as { root: { nodeId: number } };
    const { nodeIds } = await cdp.send("DOM.querySelectorAll", { nodeId: root.nodeId, selector: "[data-probe]" }) as
      { nodeIds: number[] };
    await Promise.all(nodeIds.map((nodeId) => cdp.send("CSS.forcePseudoState", { nodeId, forcedPseudoClasses: ["hover"] })));
    const lookAll = () => page.evaluate(() => {
      const { look } = window as unknown as { look: (at: Element) => string };
      return [...document.querySelectorAll("[data-probe]")].map((e) => [Number(e.getAttribute("data-probe")), look(e)] as const);
    });
    const over = new Map(await lookAll());
    await page.evaluate(() => document.querySelectorAll("[data-probe]").forEach((e) => e.setAttribute("data-pressed", "")));
    const down = new Map(await lookAll());
    const silent = seen.flatMap((at, i) => [
      ...(over.get(i) === at.rest ? [`hover ${at.name}`] : []),
      ...(!at.field && down.get(i) === over.get(i) ? [`press ${at.name}`] : []),  // a field shows its caret and its edge
    ]);
    await Promise.all(nodeIds.map((nodeId) => cdp.send("CSS.forcePseudoState", { nodeId, forcedPseudoClasses: [] })));
    await page.evaluate(() => document.querySelectorAll("[data-probe]").forEach((e) => {
      e.removeAttribute("data-probe");
      e.removeAttribute("data-pressed");
    }));
    return { silent, seen: seen.length };
  } finally {
    await cdp.detach();
  }
}

describe("what can be pressed answers (§3.9, D501)", { skip: built ? false : "build dist/ first (npm run build)" }, () => {
  let browser: PwBrowser;
  let host: FakeHost;

  before(async () => {
    browser = await launch();
  });
  after(async () => {
    await browser?.close();
  });

  async function fresh() {
    // Every page shipped, and the demo with a space.state, which can grey a page.
    host = await startHost(DIST, builtinSpaces().map((s) => {
      if (s.pages.space !== "demo") {
        return { ...s, increment: "0.6" };
      }
      const pages = structuredClone(s.pages);
      pages.topics.push({ id: "space.state", shape: "state" });
      return { ...s, pages, topics: { ...s.topics, "space.state": {} }, increment: "0.6" };
    }));
    const opened = await openPage(browser, host);
    return { ...opened, close: async () => {
      await opened.close();
      await host.close();
    } };
  }

  test("on every page, everything changes under the pointer and changes again as it is pressed", async () => {
    const { page, problems, close } = await fresh();
    try {
      let seen = 0;
      const silent = new Set<string>();
      for (const p of builtinSpaces().flatMap((s) => s.pages.pages).filter((p) => p.flow === undefined && !p.browser_only)) {
        await openFromRail(page, p.category, p.id);
        for (let tab = 0; tab < Math.max(p.tabs?.length ?? 0, 1); ++tab) {
          if (p.tabs) {
            await page.locator("[role=tab]").nth(tab).click();
          }
          await unfoldAll(page);
          const now = await silentOnes(page);
          seen += now.seen;
          now.silent.forEach((s) => silent.add(`${p.id}: ${s}`));
        }
      }
      assert.deepEqual([...silent], []);
      assert.ok(seen > 400, `${seen} looked at`);
      assert.deepEqual(problems, []);
    } finally {
      await close();
    }
  });

  test("a command's button is at work, sends nothing more, then says that it was taken, or refused; and why it can't", async () => {
    const { page, problems, close } = await fresh();
    try {
      await openFromRail(page, "lanterns", "demo.overview");
      const button = page.locator("[data-action='trim']");
      await button.waitFor();
      await atOnce(page);
      const said = () => page.evaluate(() => document.querySelector<HTMLElement>("[data-action='trim']")?.dataset.answer);
      const words = () => page.evaluate(() => getComputedStyle(document.querySelector("[data-action='trim']")!).color);
      const wide = () => page.evaluate(() => document.querySelector("[data-action='trim']")!.getBoundingClientRect().width);
      const sent = () => host.received.filter((f) => f.t === "cmd" && f.name === "lantern.trim").length;
      const until = (answer: string | undefined) => page.waitForFunction(
        (want: string) => (document.querySelector<HTMLElement>("[data-action='trim']")?.dataset.answer ?? "") === want,
        answer ?? "");
      const [rest, width] = [await words(), await wide()];
      let done = () => {};
      host.working.set("lantern.trim", new Promise<void>((resolve) => {
        done = resolve;
      }));
      await button.click();
      await until("work");
      assert.equal(await words(), "rgba(0, 0, 0, 0)", "three dots where its words were");
      assert.equal(await wide(), width);
      await button.click();
      await page.keyboard.press("Enter");
      assert.equal(sent(), 1, "a second press sends nothing");
      done();
      await until("taken");
      await until(undefined);
      assert.equal(await words(), rest);

      host.working.delete("lantern.trim");
      host.refuse.set("lantern.trim", "not_now");
      await button.click();
      await until("refused");
      assert.equal(sent(), 2);
      await until(undefined);
      host.refuse.delete("lantern.trim");

      // Pressed by a key: seen for a moment, as the mouse's press is.
      await page.keyboard.press("Enter");
      await until("taken");
      assert.equal(sent(), 3);
      await until(undefined);
      assert.equal(await said(), undefined);

      // A greyed page's button: at half, sends nothing, and says why under the pointer and with the focus on it.
      host.push("demo", "space.state", { greyed: { "demo.overview": "The lantern is out at sea." } });
      await page.waitForFunction(() => document.querySelector("[data-action='trim'][aria-disabled='true']") !== null);
      assert.equal(await page.evaluate(() => getComputedStyle(document.querySelector("[data-action='trim']")!).opacity), "0.5");
      const why = () => page.evaluate(() => {
        const at = document.querySelector<HTMLElement>(".why");
        return at === null || at.hidden ? null : at.textContent;
      });
      await page.locator("#page-title").hover();
      assert.equal(await why(), null);
      await button.hover();
      assert.equal(await why(), "The lantern is out at sea.");
      await button.click({ force: true });
      assert.equal(sent(), 3);
      await page.locator("#page-title").hover();
      assert.equal(await why(), null);
      assert.deepEqual(problems, []);
      assert.deepEqual(await violations(page), []);
    } finally {
      await close();
    }
  });

  test("a row's action that asks first: the answer is on the row's button, not on the dialog's, which has gone", async () => {
    const { page, close } = await fresh();
    try {
      await openFromRail(page, "demo", "demo.keepers");
      const row = page.locator("[data-row-action='dismiss']").first();
      await row.click();
      await page.locator("[data-confirm='dismiss']").click();
      host.refuse.set("keepers.dismiss", "not_now");
      await page.locator("dialog[open]").waitFor({ state: "hidden" });
      await page.waitForFunction(() =>
        document.querySelector<HTMLElement>("[data-row-action='dismiss']")?.dataset.answer !== undefined);
      assert.equal(await page.evaluate(() => document.querySelectorAll("[data-answer]").length), 1);
    } finally {
      await close();
    }
  });
});
