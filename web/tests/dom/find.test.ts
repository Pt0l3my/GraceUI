// SPDX-License-Identifier: MIT
// The search over every page finds a space's own things (1.43, D508), in the built browser view.
import { after, before, describe, test } from "node:test";
import assert from "node:assert/strict";
import { existsSync } from "node:fs";
import { join } from "node:path";
import type { FakeHost } from "../support/fake-host.ts";
import { startHost } from "../support/fake-host.ts";
import type { PwBrowser } from "../support/browser.ts";
import { accessibilityProblems, DIST, launch, lowContrast, openFromRail, openPage, violations } from "../support/browser.ts";
import { builtinSpaces } from "../support/fixtures.ts";

const built = existsSync(join(DIST, "index.html"));

describe("a space's own things in the search (§4.3, D508)", { skip: built ? false : "build dist/ first (npm run build)" }, () => {
  let browser: PwBrowser;
  let host: FakeHost;

  before(async () => {
    browser = await launch();
  });
  after(async () => {
    await browser?.close();
  });

  async function fresh() {
    host = await startHost(DIST, builtinSpaces());
    const opened = await openPage(browser, host);
    return { ...opened, close: async () => {
      await opened.close();
      await host.close();
    } };
  }
  const watches = () => host.received.filter((f) => (f.t === "sub" || f.t === "unsub") && f.topic === "lantern.finds").map((f) => f.t);

  test("found by name as its topic comes, opened with its row chosen, and watched while the search is open alone", async () => {
    const { page, problems, close } = await fresh();
    try {
      const box = page.locator("#search");
      await box.waitFor();
      assert.equal(await box.getAttribute("placeholder"), "Search pages, settings and people");
      assert.deepEqual(watches(), []);
      host.hold("demo", "lantern.finds");
      await box.click();
      await page.keyboard.type("wren");
      await page.waitForFunction(() => document.querySelector(".search__count")?.textContent === "No results");
      host.release("demo", "lantern.finds");
      const found = page.locator("[data-result='folk.wren']");
      await found.waitFor();
      assert.equal(await found.locator(".result__label").textContent(), "Wren Tolley");
      assert.deepEqual(await lowContrast(page), []);
      assert.deepEqual(await accessibilityProblems(page), []);
      await page.keyboard.press("Enter");
      await page.locator("main[data-page='demo.folk']").waitFor();
      await page.waitForFunction(() => document.querySelector(".master__row[aria-selected='true']")
        ?.textContent?.includes("Wren Tolley") === true);
      await page.waitForFunction(() => document.activeElement?.id !== "search");
      for (let i = 0; i < 100 && watches().length < 2; ++i) {  // it is on its way to the host
        await page.waitForTimeout(20);
      }
      assert.deepEqual(watches(), ["sub", "unsub"]);
      // By its other words, which are nowhere on the page.
      await box.click();
      await box.fill("mother croft");
      await page.locator("[data-result='folk.mabel']").waitFor();
      assert.equal(await page.evaluate(() => document.body.textContent!.includes("Mother Croft")), false);
      assert.deepEqual(problems, []);
      assert.deepEqual(await violations(page), []);
    } finally {
      await close();
    }
  });

  test("the result that is lit stays lit as others come before it (D535)", async () => {
    const { page, close } = await fresh();
    try {
      const box = page.locator("#search");
      await box.waitFor();
      host.hold("demo", "lantern.finds");
      await box.click();
      await page.keyboard.type("mo");
      const lit = () => page.evaluate(() => {
        const all = [...document.querySelectorAll<HTMLElement>("#search-results [role='option']")];
        const at = all.findIndex((r) => r.getAttribute("aria-selected") === "true");
        return { at, of: all.length, what: all[at]?.dataset.result };
      });
      await page.waitForFunction(() => document.querySelectorAll("#search-results [role='option']").length > 2);
      await page.keyboard.press("ArrowUp");  // the last of them: people are found before it
      const before = await lit();
      assert.equal(before.at, before.of - 1);
      host.release("demo", "lantern.finds");
      await page.waitForFunction((n) => document.querySelectorAll("#search-results [role='option']").length > (n as number),
                                 before.of);
      const after = await lit();
      assert.equal(after.what, before.what);
      assert.notEqual(after.at, before.at);
      assert.equal(await box.getAttribute("aria-activedescendant"), `search-result-${after.at}`);
    } finally {
      await close();
    }
  });

  test("with the page open already, and from GraceUI's own pages: the row chosen all the same", async () => {
    const { page, close } = await fresh();
    try {
      await openFromRail(page, "records", "demo.lamps");
      const box = page.locator("#search");
      await box.click();
      await box.fill("old crane");
      await page.locator("[data-result='lamp.old-crane']").click();
      const chosen = (name: string) => page.waitForFunction((n) =>
        document.querySelector(".master__row[aria-selected='true']")?.textContent?.includes(n as string) === true, name);
      await chosen("Old crane");
      await openFromRail(page, "graceui", "graceui.menu");
      assert.equal(await box.getAttribute("placeholder"), "Search pages, settings and people");
      await box.click();
      await box.fill("fish");
      await page.locator("[data-result='lamp.fish-steps']").click();
      await page.locator("main[data-page='demo.lamps']").waitFor();
      await chosen("Fish steps");
    } finally {
      await close();
    }
  });
});
