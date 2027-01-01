// SPDX-License-Identifier: MIT
// The card on which an action moves two numbers of the space's on the screen (D506), in the built browser view.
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

describe("moving something on the screen (D506)", { skip: built ? false : "build dist/ first (npm run build)" }, () => {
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
    await openFromRail(opened.page, "lanterns", "demo.watch");
    return { ...opened, close: async () => {
      await opened.close();
      await host.close();
    } };
  }
  const sent = () => host.received.filter((f) => f.t === "cmd" && f.name === "settings.set")
    .map((f) => f.args as { key: string; value: number });
  const lastOf = (key: string) => sent().filter((a) => a.key === key).at(-1)?.value;
  const open = async (page: PwPage) => {
    await page.locator("[data-section-action='move_dial']").click();
    await page.locator("[data-place='done']").waitFor();
  };
  const closed = (page: PwPage) => page.waitForFunction(() => document.querySelector("dialog[open]") === null);
  const shown = (page: PwPage) => page.evaluate(() =>
    [...document.querySelectorAll("[data-place-value]")].map((e) => Number(e.textContent!.replace("−", "-"))));
  const until = async (is: () => boolean, what: string) => {
    for (let i = 0; i < 100 && !is(); ++i) {
      await new Promise((r) => setTimeout(r, 20));
    }
    assert.ok(is(), what);
  };

  test("a tap moves by 1, by the arrow keys and the buttons; Enter keeps it, and Escape puts it back", async () => {
    const { page, problems, close } = await fresh();
    try {
      await open(page);
      assert.deepEqual(await lowContrast(page), []);
      assert.deepEqual(await accessibilityProblems(page), []);
      assert.deepEqual(await shown(page), [0, 0]);
      await page.keyboard.press("ArrowRight");
      await page.keyboard.press("ArrowRight");
      await page.keyboard.press("ArrowUp");
      await page.locator("[data-place='right']").click();
      assert.deepEqual(await shown(page), [3, -1]);
      await page.keyboard.press("Enter");  // the button pressed last has the focus: Enter is Done all the same
      await closed(page);
      await until(() => lastOf("dial.x") === 3 && lastOf("dial.y") === -1, "both kept");
      await open(page);
      assert.deepEqual(await shown(page), [3, -1]);
      await page.keyboard.press("ArrowDown");
      await page.keyboard.press("ArrowLeft");
      assert.deepEqual(await shown(page), [2, 0]);
      await until(() => lastOf("dial.x") === 2 && lastOf("dial.y") === 0, "each step is seen in the game");
      await page.keyboard.press("Escape");
      await closed(page);
      await until(() => lastOf("dial.x") === 3 && lastOf("dial.y") === -1, "put back");
      await open(page);
      await page.keyboard.press("r");
      assert.deepEqual(await shown(page), [0, 0]);
      await page.locator("[data-place='back']").click();
      await closed(page);
      await until(() => lastOf("dial.x") === 3 && lastOf("dial.y") === -1, "put back by its button");
      assert.deepEqual(problems, []);
      assert.deepEqual(await violations(page), []);
    } finally {
      await close();
    }
  });

  test("held, an arrow goes faster and faster until it is let go, never past its bound, and never floods the space", async () => {
    const { page, close } = await fresh();
    try {
      await open(page);
      const before = sent().length;
      const at = (await page.locator("[data-place='left']").boundingBox())!;
      await page.mouse.move(at.x + at.width / 2, at.y + at.height / 2);
      await page.mouse.down();
      await page.waitForTimeout(1000);
      const [one] = await shown(page);
      await page.waitForTimeout(1000);
      const [two] = await shown(page);
      await page.mouse.up();
      assert.ok(one! < -3 && one! > -60, `after a second: ${one}`);
      assert.ok(two! - one! < 2 * one!, `faster in the next: ${one}, ${two}`);
      const [stopped] = await shown(page);
      await page.waitForTimeout(300);
      assert.deepEqual((await shown(page))[0], stopped);
      assert.ok(sent().length - before <= 26, `${sent().length - before} changes in 2.3 s`);
      await until(() => lastOf("dial.x") === stopped, "the last one is sent");
      // Up has 100 to go, and stops there.
      await page.evaluate(() => {
        const s = document.querySelector<HTMLElement>("form.place")!;
        s.dispatchEvent(new KeyboardEvent("keydown", { key: "ArrowUp", bubbles: true }));
        for (let i = 0; i < 150; ++i) {
          s.dispatchEvent(new KeyboardEvent("keydown", { key: "ArrowUp", bubbles: true }));
        }
      });
      assert.equal((await shown(page))[1], -100);
      assert.equal(await page.locator("[data-place='up']").getAttribute("aria-disabled"), "true");
    } finally {
      await close();
    }
  });

  test("from one arrow key to another without letting go: the one pressed last moves it (D535)", async () => {
    const { page, close } = await fresh();
    try {
      await open(page);
      await page.keyboard.down("ArrowRight");
      await page.keyboard.down("ArrowDown");
      await page.keyboard.up("ArrowRight");
      const [x, y] = await shown(page);
      await page.waitForTimeout(600);
      await page.keyboard.down("ArrowDown");  // its own repeat, as the keyboard sends it
      const now = await shown(page);
      assert.equal(now[0], x);
      assert.ok(now[1]! > y! + 1, `${y} to ${now[1]}`);
      await page.keyboard.up("ArrowDown");
      await page.waitForTimeout(50);
      await page.evaluate(() => document.querySelector("form.place")!.dispatchEvent(
        new KeyboardEvent("keydown", { key: "ArrowDown", bubbles: true, repeat: true })));
      assert.deepEqual(await shown(page), now);
    } finally {
      await close();
    }
  });

  test("a refusal is said on the card, which goes on from what the space has; and hidden, there is nothing to move", async () => {
    const { page, close } = await fresh();
    try {
      await open(page);
      host.refuse.set("settings.set", "not_now");
      await page.keyboard.press("ArrowRight");
      await page.locator(".place__words--refused").waitFor();
      assert.deepEqual(await shown(page), [0, 0]);
      host.refuse.delete("settings.set");
      await page.keyboard.press("ArrowRight");
      await page.locator("[data-place='done']").click();
      await closed(page);
      await until(() => lastOf("dial.x") === 1, "kept");
      await page.locator("[data-row='setting:dial.shown'] [role='switch']").click();
      const button = page.locator("[data-section-action='move_dial'][aria-disabled='true']");
      await button.waitFor();
      assert.equal(await button.getAttribute("data-why"), "Turn on “Show the hour dial” first.");
      await button.click({ force: true });
      assert.equal(await page.locator("dialog[open]").count(), 0);
    } finally {
      await close();
    }
  });
});
