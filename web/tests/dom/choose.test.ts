// SPDX-License-Identifier: MIT
// The window an action opens to ask for one of a topic's choices (D502), and a drop zone while files are held over the
// page (D504), in the built browser view.
import { after, before, describe, test } from "node:test";
import assert from "node:assert/strict";
import { existsSync } from "node:fs";
import { join } from "node:path";
import type { FakeHost } from "../support/fake-host.ts";
import { startHost } from "../support/fake-host.ts";
import type { PwBrowser, PwPage } from "../support/browser.ts";
import { accessibilityProblems, DIST, launch, lowContrast, openFromRail, openPage, violations } from "../support/browser.ts";
import { builtinSpaces, space } from "../support/fixtures.ts";
import type { FixtureSpaceData } from "../../src/transport/fixture-space.ts";

const built = existsSync(join(DIST, "index.html"));

describe("a window to choose from, and the drop zone (§3.8, D502, D504)",
         { skip: built ? false : "build dist/ first (npm run build)" }, () => {
  let browser: PwBrowser;
  let host: FakeHost;

  before(async () => {
    browser = await launch();
  });
  after(async () => {
    await browser?.close();
  });

  async function fresh(spaces: FixtureSpaceData[] = builtinSpaces()) {
    host = await startHost(DIST, spaces);
    const opened = await openPage(browser, host);
    return { ...opened, close: async () => {
      await opened.close();
      await host.close();
    } };
  }
  const glasses = () => host.received.filter((f) => f.t === "cmd" && f.name === "lantern.glass").map((f) => f.args);
  const closed = (page: PwPage) => page.waitForFunction(() => document.querySelector("dialog[open]") === null);

  test("its search has the keys, OK sends the choice with the row's id, and the one in use sends nothing", async () => {
    const { page, problems, close } = await fresh();
    try {
      await openFromRail(page, "records", "demo.lamps");
      const open = async () => {
        await page.locator("[data-section-action='glass']").click();
        await page.locator(".choose__row").first().waitFor();
      };
      await open();
      assert.deepEqual(await lowContrast(page), []);
      assert.deepEqual(await accessibilityProblems(page), []);
      assert.equal(await page.locator(".choose__row").count(), 14);
      assert.equal(await page.locator("[data-choice='green'] .choose__note").textContent(), "In use · for the harbour mouth");
      // The one in use, chosen already: OK closes and sends nothing. Escape and Cancel too.
      await page.locator("[data-choose='ok']").click();
      await closed(page);
      await open();
      await page.locator("[data-choice='clear']").click();
      await page.keyboard.press("Escape");
      await closed(page);
      assert.deepEqual(glasses(), []);
      // A press on one, then OK.
      await open();
      await page.locator("[data-choice='clear']").click();
      await page.locator("[data-choose='ok']").click();
      await closed(page);
      await page.waitForFunction(() =>
        document.querySelector<HTMLElement>("[data-section-action='glass']")?.dataset.answer === "taken");
      assert.deepEqual(glasses(), [{ id: "harbour-mouth", value: "clear" }]);
      // Typed: what it finds, the first of it chosen; ↓ to the next; Enter takes it.
      await open();
      await page.keyboard.type("for");
      const found = () => page.evaluate(() => [...document.querySelectorAll<HTMLElement>(".choose__row")]
        .map((r) => (r.querySelector("input")!.checked ? "*" : "") + r.dataset.choice));
      assert.deepEqual(await found(), ["*green", "red", "smoke", "storm"]);  // green, still in use, is among them
      await page.keyboard.press("ArrowDown");
      assert.deepEqual(await found(), ["green", "*red", "smoke", "storm"]);
      // The space asks first, in the window: its words, the list held still, then the same again with confirm; refused,
      // it says so there and the choice stands (D531).
      const ok = page.locator("dialog[open] [data-choose='ok']");
      const said = page.locator("dialog[open] [data-said]");
      host.refuse.set("lantern.glass", "confirm_required");
      await page.keyboard.press("Enter");
      await said.waitFor();
      assert.equal(await ok.textContent(), "Yes");
      await page.keyboard.press("ArrowDown");
      await page.locator("[data-choice='smoke']").click({ force: true });
      assert.deepEqual(await found(), ["green", "*red", "smoke", "storm"]);
      host.refuse.set("lantern.glass", "not_now");
      await ok.click();
      await page.locator("dialog[open] .row__refusal").waitFor();
      assert.match((await said.textContent()) ?? "", /Not possible right now/);
      assert.equal(await ok.textContent(), "OK");
      assert.deepEqual(await found(), ["green", "*red", "smoke", "storm"]);
      assert.deepEqual(await lowContrast(page), []);
      assert.deepEqual(await accessibilityProblems(page), []);
      assert.deepEqual(glasses().slice(1), [{ id: "harbour-mouth", value: "red" },
                                            { id: "harbour-mouth", value: "red", confirm: true }]);
      await page.locator("[data-choice='smoke']").click();  // another: what was said was of the one before it
      assert.equal(await said.count(), 0);
      await page.keyboard.press("Escape");
      await closed(page);
      host.refuse.delete("lantern.glass");
      // Nothing found: said so, and OK waits, which says why.
      await open();
      await page.keyboard.type("zz");
      assert.equal(await page.locator(".choose__none").textContent(), "Nothing found");
      await page.keyboard.press("Enter");
      assert.equal(await page.locator("dialog[open] [data-choose='ok']").getAttribute("aria-disabled"), "true");
      assert.equal(glasses().length, 3);
      assert.deepEqual(problems, []);
      assert.deepEqual(await violations(page), []);
    } finally {
      await close();
    }
  });

  test("the window stays while its space is at work; left meanwhile, a refusal is told at its button (D531)", async () => {
    const { page, problems, close } = await fresh();
    try {
      await openFromRail(page, "records", "demo.lamps");
      const choose = async (value: string) => {
        await page.locator("[data-section-action='glass']").click();
        await page.locator(`[data-choice='${value}']`).click();
        await page.locator("[data-choose='ok']").click();
        await page.waitForFunction(() => document.querySelector("dialog[open] [data-choose='ok']")?.textContent === "One moment…");
      };
      let done = () => {};
      const work = () => host.working.set("lantern.glass", new Promise<void>((r) => {
        done = r;
      }));
      work();
      await choose("clear");
      await page.locator("[data-choose='ok']").click({ force: true });  // once is enough
      await page.locator("[data-choice='red']").click({ force: true });
      assert.equal(await page.locator("[data-choice='clear'] input").evaluate((i: HTMLInputElement) => i.checked), true);
      done();
      await closed(page);
      assert.deepEqual(glasses(), [{ id: "harbour-mouth", value: "clear" }]);
      // Left while it is at work, and refused after: said where the action is, for the window is gone.
      work();
      host.refuse.set("lantern.glass", "not_now");
      await choose("red");
      await page.keyboard.press("Escape");
      await closed(page);
      assert.equal(await page.locator("[data-section='burning'] .row__refusal").count(), 0);
      done();
      await page.locator("[data-section='burning'] .row__refusal").waitFor();
      assert.equal(glasses().length, 2);
      assert.deepEqual(problems, []);
    } finally {
      await close();
    }
  });

  test("on a row, with a short list and none in use: no search, nothing chosen, the arrow keys; and none at all", async () => {
    const demo = space("demo");
    const pages = structuredClone(demo.pages);
    const table = pages.pages.find((p) => p.id === "demo.keepers")!.sections!.flatMap((s) => s.blocks)
      .find((b) => b.row_actions !== undefined)!;
    table.row_actions = [{ id: "glass", label: "Glass", command: "lantern.glass", key: "id", tone: "secondary",
                           choices_from: "lantern.glasses", chosen: "glass" }];
    const { page, close } = await fresh([space("graceui"), { ...demo, pages, topics: {
      ...demo.topics, "lantern.glasses": { choices: [{ value: "a", label: "Amber" }, { value: "b", label: "Blue" }] } } }]);
    try {
      await openFromRail(page, "lanterns", "demo.keepers");
      const button = page.locator("[data-row-action='glass']").first();
      await button.click();
      await page.locator(".choose__row").first().waitFor();
      assert.equal(await page.locator("[data-choose-search]").count(), 0);
      assert.equal(await page.locator(".choose input:checked").count(), 0);
      assert.equal(await page.locator("[data-choose='ok']").getAttribute("aria-disabled"), "true");
      await page.locator("[data-choose='ok']").click({ force: true });
      assert.equal(await page.locator("dialog[open]").count(), 1);
      await page.locator("[data-choice='a']").click();
      await page.keyboard.press("ArrowDown");
      await page.keyboard.press("Enter");
      await closed(page);
      const row = host.received.filter((f) => f.t === "cmd" && f.name === "lantern.glass").map((f) => f.args as { value: string });
      assert.deepEqual(row.map((a) => a.value), ["b"]);
      host.push("demo", "lantern.glasses", { choices: [], empty: "No glass on the shelf." });
      await button.click();
      await page.waitForFunction(() => document.querySelector(".choose__none")?.textContent === "No glass on the shelf.");
    } finally {
      await close();
    }
  });

  test("a drop zone stands out while files are over the page and glows under them; beside it a file does nothing; the " +
       "file's own name goes with it where the block asks", async () => {
    const demo = space("demo");
    const pages = structuredClone(demo.pages);
    const block = pages.pages.find((p) => p.id === "demo.keepers")!.sections!.flatMap((s) => s.blocks)
      .find((b) => b.kind === "upload")!;
    block.file_name = "name";
    const { page, problems, close } = await fresh([space("graceui"), { ...demo, pages }]);
    try {
      await openFromRail(page, "lanterns", "demo.keepers");
      await page.locator("[data-upload]").waitFor();
      // Drag events as the browser gives them, a file held; how the zone looks, and whether the page took the event.
      const drag = (type: string, at: string, holds = "Files") => page.evaluate(({ type, at, holds }) => {
        const data = new DataTransfer();
        if (holds === "Files") {
          data.items.add(new File(["[[keeper]]\nname = \"Ivo\"\n"], "harbour roster.toml", { type: "text/plain" }));
        } else {
          data.setData("text/plain", "words");
        }
        const e = new DragEvent(type, { bubbles: true, cancelable: true, dataTransfer: data });
        document.querySelector(at)!.dispatchEvent(e);
        const zone = document.querySelector<HTMLElement>("[data-upload]")!;
        const s = getComputedStyle(zone);
        return { taken: e.defaultPrevented, edge: s.borderTopColor, glow: s.boxShadow !== "none",
                 hint: zone.querySelector(".upload__hint")!.textContent };
      }, { type, at, holds });
      await page.evaluate(() => void document.documentElement.toggleAttribute("data-reduce-motion", true));
      const rest = await drag("dragover", "#page-title", "text");  // words dragged over the page are no files
      assert.equal(rest.taken, false);
      const near = await drag("dragover", "#page-title");
      assert.equal(near.taken, true);
      assert.notEqual(near.edge, rest.edge);
      assert.equal(near.glow, false);
      await drag("dragover", "[data-upload] .upload__hint");
      const over = await drag("dragover", "[data-upload]");
      assert.equal(over.glow, true);
      assert.equal(over.hint, "Let go to add it.");
      assert.equal((await drag("dragleave", "[data-upload]")).taken, false);
      assert.equal((await drag("drop", "#page-title")).taken, true, "the browser does not leave the page for the file");
      assert.equal((await drag("dragover", "#page-title", "text")).edge, rest.edge);
      assert.equal(host.uploads.length, 0);
      await drag("dragover", "[data-upload]");
      await drag("drop", "[data-upload]");
      await page.waitForFunction(() => document.querySelector(".upload__status")?.textContent?.startsWith("Accepted"));
      assert.deepEqual(host.received.filter((f) => f.t === "upload").map((f) => f.args), [{ name: "harbour roster.toml" }]);
      assert.equal(await page.evaluate(() => document.documentElement.hasAttribute("data-files-over")), false);
      assert.deepEqual(problems, []);
    } finally {
      await close();
    }
  });
});
