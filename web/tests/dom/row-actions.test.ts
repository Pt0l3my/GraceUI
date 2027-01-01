// SPDX-License-Identifier: MIT
// An action about the chosen row of a page's list (D503), in the built browser view: what it asks and what is said of it
// belong to the row it was pressed for, never to the next one chosen (D535).
import { after, before, describe, test } from "node:test";
import assert from "node:assert/strict";
import { existsSync } from "node:fs";
import { join } from "node:path";
import type { FakeHost } from "../support/fake-host.ts";
import { startHost } from "../support/fake-host.ts";
import type { PwBrowser, PwPage } from "../support/browser.ts";
import { DIST, launch, openFromRail, openPage } from "../support/browser.ts";
import { space } from "../support/fixtures.ts";
import type { PageAction } from "../../src/protocol.ts";

const built = existsSync(join(DIST, "index.html"));
const REMOVE: PageAction = { id: "remove", label: "Remove", command: "lantern.remove", key: "id", tone: "destructive",
                             confirm: "Take this lamp down for good?" };
const LEND: PageAction = { id: "lend", label: "Lend", command: "lantern.lend", key: "id", tone: "secondary" };

describe("an action about the chosen row (D503, D535)", { skip: built ? false : "build dist/ first (npm run build)" }, () => {
  let browser: PwBrowser;
  let host: FakeHost;

  before(async () => {
    browser = await launch();
  });
  after(async () => {
    await browser?.close();
  });

  const LIST = "lantern.lamps";
  async function fresh(header: boolean) {
    const demo = space("demo");
    const pages = structuredClone(demo.pages);
    const lamps = pages.pages.find((p) => p.id === "demo.lamps")!;
    if (header) {
      lamps.actions = [REMOVE, LEND];
    } else {
      const first = lamps.tabs![0]!.sections[0]!;
      first.actions = [...(first.actions ?? []), REMOVE, LEND];
    }
    host = await startHost(DIST, [space("graceui"), { ...demo, pages }]);
    const opened = await openPage(browser, host);
    await openFromRail(opened.page, "records", "demo.lamps");
    await chosen(opened.page, "Harbour mouth");
    return { ...opened, close: async () => {
      await opened.close();
      await host.close();
    } };
  }
  const chosen = (page: PwPage, name: string) => page.waitForFunction((n) =>
    document.querySelector(".master__row[aria-selected='true']")?.textContent?.includes(n as string) === true, name);
  const sent = () => host.received.filter((f) => f.t === "cmd" && /^lantern\.(remove|lend)$/.test(String(f.name)))
    .map((f) => [f.name, f.args]);
  const without = (id: string) => {
    const body = structuredClone(space("demo").topics[LIST]) as unknown as { rows: { id: string }[] };
    return { ...body, rows: body.rows.filter((r) => r.id !== id) };
  };

  for (const header of [false, true]) {
    const where = header ? "the page's" : "a section's";
    const at = (id: string) => (header ? `[data-action='${id}']` : `[data-section-action='${id}']`);
    const words = header ? ".page__notice" : ".row__refusal";

    test(`${where}: its question goes with its row, and the next one chosen is never acted on`, async () => {
      const { page, problems, close } = await fresh(header);
      try {
        await page.locator(at("remove")).click();
        await page.locator("dialog[open] [data-confirm='remove']").waitFor();
        host.push("demo", LIST, without("harbour-mouth") as never);
        await chosen(page, "Fish steps");
        await page.waitForFunction(() => document.querySelector("dialog[open]") === null);
        assert.deepEqual(sent(), []);
        // Asked anew, it is about the row that is chosen now.
        await page.locator(at("remove")).click();
        await page.locator("dialog[open] [data-confirm='remove']").click();
        for (let i = 0; i < 100 && sent().length === 0; ++i) {
          await page.waitForTimeout(20);
        }
        assert.deepEqual(sent(), [["lantern.remove", { confirm: true, id: "fish-steps" }]]);
        assert.deepEqual(problems, []);
      } finally {
        await close();
      }
    });

    test(`${where}: a refusal stands with the row it was about`, async () => {
      const { page, close } = await fresh(header);
      try {
        host.refuse.set("lantern.lend", "not_now");
        await page.locator(at("lend")).click();
        await page.locator(words).waitFor();
        await page.locator(".master__row", { hasText: "Old crane" }).click();
        await chosen(page, "Old crane");
        assert.equal(await page.locator(words).count(), 0);
        await page.locator(".master__row", { hasText: "Harbour mouth" }).click();
        await chosen(page, "Harbour mouth");
        assert.equal(await page.locator(words).count(), 1);
      } finally {
        await close();
      }
    });
  }
});
