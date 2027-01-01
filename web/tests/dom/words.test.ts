// SPDX-License-Identifier: MIT
// A list page's table whose rows are read whole, changed in a window and deleted (D400, D511), in the built browser view.
import { after, before, describe, test } from "node:test";
import assert from "node:assert/strict";
import { existsSync } from "node:fs";
import { join } from "node:path";
import type { FakeHost } from "../support/fake-host.ts";
import { startHost } from "../support/fake-host.ts";
import type { PwBrowser, PwPage } from "../support/browser.ts";
import { accessibilityProblems, DIST, launch, lowContrast, openFromRail, openPage, violations } from "../support/browser.ts";
import { builtinSpaces } from "../support/fixtures.ts";

const built = existsSync(join(DIST, "index.html"));
const WAS = "The lamp was dark for an hour in the autumn gale, and Orla rowed out to say she was sorry.";

describe("a row's words changed in a window (D511)", { skip: built ? false : "build dist/ first (npm run build)" }, () => {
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
    await openFromRail(opened.page, "records", "demo.folk");
    await opened.page.locator("[role='tab']", { hasText: "What they remember" }).click();
    await opened.page.locator("[data-focus='row:lantern.recalled/ivo-3/change']").waitFor();
    return { ...opened, close: async () => {
      await opened.close();
      await host.close();
    } };
  }
  const sent = () => host.received.filter((f) => f.t === "cmd" && String(f.name).startsWith("recall."))
    .map((f) => [f.name, f.args]);
  const watched = () => host.received.filter((f) => (f.t === "sub" || f.t === "unsub") && f.topic === "lantern.recall/ivo-3")
    .map((f) => f.t);
  const field = (page: PwPage) => page.locator("[data-words]");
  const edit = async (page: PwPage) => {
    await page.locator("[data-focus='row:lantern.recalled/ivo-3/change']").click();
    await field(page).waitFor();
  };
  const closed = (page: PwPage) => page.waitForFunction(() => document.querySelector("dialog[open]") === null);

  test("a press on a row reads it whole under it, on a page with a list at its side; its Edit sends what was typed", async () => {
    const { page, problems, close } = await fresh();
    try {
      assert.deepEqual(watched(), []);
      await page.locator("[data-focus='drawer:lantern.recalled/ivo-3']").click();
      await page.locator("text=Stays: for good").waitFor();
      assert.deepEqual(watched(), ["sub"]);
      await page.locator("[data-focus='drawer:lantern.recalled/ivo-3']").click();
      await page.locator("text=Stays: for good").waitFor({ state: "detached" });
      for (let i = 0; i < 100 && watched().length < 2; ++i) {  // it is on its way to the host
        await page.waitForTimeout(20);
      }
      assert.deepEqual(watched(), ["sub", "unsub"]);
      // The window: the words as they are, the keys in the field, its caret after them.
      await edit(page);
      assert.equal(await page.locator("dialog[open] .modal__title").textContent(), "Edit");
      assert.equal(await field(page).inputValue(), WAS);
      assert.deepEqual(await lowContrast(page), []);
      assert.deepEqual(await accessibilityProblems(page), []);
      await page.keyboard.press("Enter");  // as it was: closed, and nothing sent
      await closed(page);
      assert.deepEqual(sent(), []);
      await edit(page);
      await page.keyboard.type(" Twice.");
      await page.keyboard.press("Enter");
      await closed(page);
      assert.deepEqual(sent(), [["recall.edit", { id: "ivo-3", value: `${WAS} Twice.` }]]);
      assert.deepEqual(problems, []);
      assert.deepEqual(await violations(page), []);
    } finally {
      await close();
    }
  });

  test("refused, it stays with what was typed and the space's words; empty waits; Escape changes nothing", async () => {
    const { page, close } = await fresh();
    try {
      host.refuse.set("recall.edit", "not_now");
      await edit(page);
      await field(page).fill("One line");
      await page.locator("[data-words-ok]").click();
      await page.locator("dialog[open] .row__refusal").waitFor();
      assert.equal(await field(page).inputValue(), "One line");
      await page.keyboard.type(" more");  // the keys are the field's again, and the refusal goes
      assert.equal(await page.locator("dialog[open] .row__refusal").count(), 0);
      host.refuse.delete("recall.edit");
      await page.keyboard.press("Enter");
      await closed(page);
      assert.deepEqual(sent().at(-1), ["recall.edit", { id: "ivo-3", value: "One line more" }]);
      // Asked first: the field holds still, and Yes sends the same with its confirmation (D531).
      host.refuse.set("recall.edit", "confirm_required");
      await edit(page);
      await field(page).fill("Another line");
      await page.keyboard.press("Enter");
      await page.waitForFunction(() => document.querySelector("dialog[open] [data-words-ok]")?.textContent === "Yes");
      await page.keyboard.type(" and more");
      assert.equal(await field(page).inputValue(), "Another line");
      host.refuse.delete("recall.edit");
      await page.locator("[data-words-ok]").click();
      await closed(page);
      assert.deepEqual(sent().at(-1), ["recall.edit", { id: "ivo-3", value: "Another line", confirm: true }]);
      // Left while it is at work, and refused after: told over the table.
      let done = () => {};
      host.working.set("recall.edit", new Promise<void>((r) => {
        done = r;
      }));
      host.refuse.set("recall.edit", "not_now");
      await edit(page);
      await field(page).fill("A third");
      await page.keyboard.press("Enter");
      await page.waitForFunction(() =>
        document.querySelector("dialog[open] [data-words-ok]")?.textContent === "One moment…");
      await page.keyboard.press("Escape");
      await closed(page);
      assert.equal(await page.locator(".table__notice").count(), 0);
      done();
      await page.locator(".table__notice[role=alert]").waitFor();
      host.working.delete("recall.edit");
      host.refuse.delete("recall.edit");
      const before = sent().length;
      await edit(page);
      await field(page).fill("  ");
      assert.equal(await page.locator("[data-words-ok]").getAttribute("aria-disabled"), "true");
      await page.keyboard.press("Enter");
      assert.equal(await page.locator("dialog[open]").count(), 1);
      await field(page).fill("n".repeat(900));
      assert.equal((await field(page).inputValue()).length, 400);  // no more than the space takes
      await page.keyboard.press("Escape");
      await closed(page);
      assert.equal(sent().length, before);
    } finally {
      await close();
    }
  });

  test("a memory too long for a line is read whole in its row at every width, its buttons in reach; short ones keep a " +
       "line each (D518)", async () => {
    const { page, close } = await fresh();
    const LONG = `${WAS} They sat on the wall until the second bell, and nobody asked for the oil that was owed.`;
    const shown = (text: string) => {
      const body = JSON.parse(JSON.stringify(builtinSpaces().find((s) => s.pages.space === "demo")!
        .topics["lantern.recalled/ivo"])) as { rows: { id: string; text: string }[] };
      body.rows.find((r) => r.id === "ivo-3")!.text = text;
      host.push("demo", "lantern.recalled/ivo", body);
      return page.locator("tr", { hasText: text }).first().waitFor();
    };
    const measured = () => page.evaluate(() => {
      const box = document.querySelector<HTMLElement>(".table-box:has(.table--opens)")!;
      const edge = box.getBoundingClientRect().right + 1;
      const rows = [...box.querySelectorAll<HTMLElement>("tbody > tr:not(.table__drawer)")];
      const ends = (row: HTMLElement) => [...row.querySelectorAll("td")].flatMap((cell) => {
        const words = document.createRange();
        words.selectNodeContents(cell);
        return [...words.getClientRects()].map((r) => r.right);
      });
      const line = parseFloat(getComputedStyle(rows[0]!).getPropertyValue("--size-row-compact"));
      return {
        sideways: box.scrollWidth > box.clientWidth + 1 || document.documentElement.scrollWidth > innerWidth,
        past: rows.filter((row) => ends(row).some((right) => right > edge)).length,
        touching: rows.filter((row) => [...row.querySelectorAll("button:not(.table__drawer-toggle)")]
          .some((b) => row.getBoundingClientRect().bottom - b.getBoundingClientRect().bottom < 3)).length,
        lines: rows.map((row) => Math.round(row.offsetHeight / line)),
      };
    });
    try {
      await page.setViewportSize({ width: 1920, height: 900 });
      await shown("The lamp was dark.");
      await page.waitForTimeout(200);
      assert.deepEqual(await measured(), { sideways: false, past: 0, touching: 0, lines: [1, 1, 1] });
      await shown(LONG);
      for (const width of [1920, 1480, 1280, 1000, 820, 390, 320]) {
        await page.setViewportSize({ width, height: 900 });
        await page.waitForTimeout(200);
        const { lines, ...rest } = await measured();
        assert.deepEqual(rest, { sideways: false, past: 0, touching: 0 }, `at ${width}: ${lines.join(", ")}`);
      }
    } finally {
      await close();
    }
  });
});
