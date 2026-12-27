// SPDX-License-Identifier: MIT
// A graph and a map moved with the mouse's wheel held (D509), in the built browser view; and what lies under the pointer
// where the page is drawn larger, as in a large window (D483, D510): here by a quarter.
import { after, before, describe, test } from "node:test";
import assert from "node:assert/strict";
import { existsSync } from "node:fs";
import { join } from "node:path";
import type { FakeHost } from "../support/fake-host.ts";
import { startHost } from "../support/fake-host.ts";
import type { PwBrowser, PwPage } from "../support/browser.ts";
import { DIST, launch, openFromRail, openPage } from "../support/browser.ts";
import { builtinSpaces } from "../support/fixtures.ts";

const built = existsSync(join(DIST, "index.html"));

describe("a drag with the wheel held (D509)", { skip: built ? false : "build dist/ first (npm run build)" }, () => {
  let browser: PwBrowser;
  let host: FakeHost;

  before(async () => {
    browser = await launch();
  });
  after(async () => {
    await browser?.close();
  });

  const LARGE = { width: 1400, height: 1300 };
  async function fresh(window = LARGE) {
    host = await startHost(DIST, builtinSpaces());
    const opened = await openPage(browser, host, window);
    return { ...opened, close: async () => {
      await opened.close();
      await host.close();
    } };
  }

  // Whether every press on the page had its own use of the wheel's button kept from the browser.
  const watchPresses = (page: PwPage) => page.evaluate(() => {
    document.addEventListener("mousedown", (e) => {
      if (e.button === 1) document.body.dataset.wheel = (document.body.dataset.wheel ?? "") + (e.defaultPrevented ? "k" : "x");
    });
  });
  const presses = (page: PwPage) => page.evaluate(() => document.body.dataset.wheel ?? "");

  async function drag(page: PwPage, x: number, y: number, dx: number, dy: number, button: "left" | "middle" | "right") {
    await page.mouse.move(x, y);
    await page.mouse.down({ button });
    await page.mouse.move(x + dx / 2, y + dy / 2);
    await page.mouse.move(x + dx, y + dy);
    await page.mouse.up({ button });
    await page.waitForTimeout(120);
  }

  for (const [window, zoom] of [[LARGE, 1.25], [{ width: 2400, height: 1500 }, 1.5625]] as const) {
    test("a small graph opens in the middle of its view, and follows the pointer any way with the wheel held, the page "
         + `drawn ${zoom} times`, () => small(window, zoom));
  }

  async function small(window: { width: number; height: number }, zoom: number): Promise<void> {
    const { page, problems, close } = await fresh(window);
    try {
      const drawn = await page.evaluate(() => {
        const r = document.querySelector("main") as HTMLElement;
        return r.getBoundingClientRect().width / r.offsetWidth;
      }
      assert.ok(Math.abs(drawn - zoom) < 0.01, `the page is drawn ${drawn} times`);
      await openFromRail(page, "records", "demo.year");
      const canvas = page.locator("canvas.graph__canvas[data-graph='year']");
      await canvas.waitFor();
      // Autumn: four things, all to one side of the axis.
      await page.locator("select[data-scope]").selectOption("autumn");
      await page.waitForFunction(() => document.querySelector("canvas.graph__canvas[data-graph='year']")
        ?.getAttribute("aria-label") === "The keepers' year, a 3D graph: 1 Events, 1 People, 2 Places");
      await page.waitForTimeout(300);
      await watchPresses(page);
      // One of them alone, whole again: its body in the very middle, where a click opens it.
      for (const kind of ["event", "place"]) await page.locator(`.graph__key[data-kind='${kind}']`).click();
      await page.locator("button", { hasText: "Whole graph" }).click();
      await page.waitForTimeout(200);  // drawn, for a click finds a thing where it was last drawn
      const box = (await canvas.boundingBox())!;
      const [cx, cy] = [box.x + box.width / 2, box.y + box.height / 2];
      const card = page.locator(".graph__detail");
      const at = async (x: number, y: number): Promise<boolean> => {
        await page.mouse.click(x, y);
        await page.waitForTimeout(120);
        const open = (await card.count()) > 0;
        if (open) await page.keyboard.press("Escape");  // the card let go, and then its focus
        if (open) await page.keyboard.press("Escape");
        await page.waitForTimeout(60);
        return open;
      };
      assert.ok(await at(cx, cy), "the one thing shown is not in the middle of the first view");
      // Under the pointer it stays, whichever way that goes.
      let [x, y] = [cx, cy];
      for (const [dx, dy] of [[150, 0], [0, 100], [-150, -100], [-120, 90], [120, -90]] as const) {
        await drag(page, x, y, dx, dy, "middle");
        assert.equal(await card.count(), 0);  // the wheel's press opens nothing
        assert.ok(!(await at(x, y)), `${dx} by ${dy}: it has not left where it was`);
        [x, y] = [x + dx, y + dy];
        assert.ok(await at(x, y), `${dx} by ${dy}: it is not under the pointer`);
      }
      assert.equal(await presses(page), "kkkkk");  // the browser's own scrolling never began
      assert.deepEqual(problems, []);
    } finally {
      await close();
    }
  });

  test("a map's land moves with the wheel held, neither turned nor tilted, and a press on a mark chooses nothing", async () => {
    const { page, problems, close } = await fresh();
    try {
      await openFromRail(page, "records", "demo.map");
      const canvas = page.locator("canvas.map__canvas");
      await page.waitForFunction(() => document.querySelector(".map__status")?.textContent?.startsWith("Facing"));
      await page.waitForFunction(() => document.querySelectorAll(".map__key").length === 4);
      await page.waitForTimeout(800);
      await watchPresses(page);
      const status = () => page.locator(".map__status").textContent();
      const facing = await status();
      const box = (await canvas.boundingBox())!;
      const [cx, cy] = [box.x + box.width / 2, box.y + box.height / 2];
      const before = await canvas.screenshot({}) as Buffer;
      await drag(page, cx, cy, 80, 50, "middle");
      assert.equal(await status(), facing);
      assert.ok(!before.equals(await canvas.screenshot({}) as Buffer), "the land did not move");
      // A press and release in one place, all over the map: nothing is chosen, as a click of the left button would.
      for (let y = box.y + 20; y < box.y + box.height; y += 90) {
        for (let x = box.x + 20; x < box.x + box.width; x += 120) {
          await page.mouse.move(x, y);
          await page.mouse.down({ button: "middle" });
          await page.mouse.up({ button: "middle" });
        }
      }
      assert.equal(await page.locator("text=The lamp chosen").count(), 0);
      assert.match(await presses(page), /^k+$/);
      assert.deepEqual(problems, []);
    } finally {
      await close();
    }
  });

  test("a map's mark is read under the pointer where the page is drawn larger, and its words are beside it", async () => {
    const { page, problems, close } = await fresh();
    try {
      await openFromRail(page, "records", "demo.map");
      const canvas = page.locator("canvas.map__canvas");
      await page.waitForFunction(() => document.querySelectorAll(".map__key").length === 4);
      await page.waitForTimeout(800);
      // The keys say where one is (F: the one nearest the middle); the pointer finds it there and nowhere much else.
      const tip = page.locator(".map__tip");
      await canvas.focus();
      await page.keyboard.press("f");
      await tip.waitFor();
      const words = await tip.textContent();
      const near = (await tip.boundingBox())!;
      await page.keyboard.press("Escape");
      await tip.waitFor({ state: "detached" });
      let read = false;
      for (let y = near.y - 24; y <= near.y + near.height + 24 && !read; y += 8) {
        for (let x = near.x - 24; x <= near.x + near.width + 24 && !read; x += 16) {
          await page.mouse.move(x, y);
          read = (await tip.count()) > 0 && (await tip.textContent()) === words;
        }
      }
      assert.ok(read, `the mark whose words are at ${near.x}, ${near.y} is not under the pointer near them`);
      assert.deepEqual(problems, []);
    } finally {
      await close();
    }
  });

  test("why a button takes no press is said beside it where the page is drawn larger", async () => {
    const { page, problems, close } = await fresh();
    try {
      await openFromRail(page, "lanterns", "demo.watch");
      await page.locator("[data-row='setting:dial.shown'] [role='switch']").click();
      const button = page.locator("[data-section-action='move_dial'][aria-disabled='true']");
      await button.waitFor();
      const at = (await button.boundingBox())!;
      await page.mouse.move(at.x + at.width / 2, at.y + at.height / 2);
      const why = page.locator(".why:not([hidden])");
      await why.waitFor();
      const words = (await why.boundingBox())!;
      const below = Math.abs(words.y - at.y - at.height - 6) < 2;
      const above = Math.abs(words.y + words.height + 6 - at.y) < 2;
      assert.ok(Math.abs(words.x - at.x) < 2 && (below || above),
                `the button is at ${at.x}, ${at.y} by ${at.width}, ${at.height}; its words at ${words.x}, ${words.y}`);
      assert.deepEqual(problems, []);
    } finally {
      await close();
    }
  });
});
