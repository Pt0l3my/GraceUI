// SPDX-License-Identifier: MIT
// The browser view's accessibility pass (DESIGN §3.12, v1.0): the browser is the accessible surface, so every page of
// both built-in spaces, in both themes, with every section and Advanced disclosure unfolded, passes the audit of
// tests/support/browser.ts (accessibilityProblems): every control named, ARIA's roles and states, ids and references,
// images, landmarks and headings, the document's language, and targets of 32 by 32 px or more at the default Menu size
// (D287); and so does what opens over a page or is kept from the rail: search's results, the quick switches, a page's
// help, a confirmation, the browser-only Workbench behind its gate, a setup flow's steps and the collapsed rail's flyout.
import { after, before, describe, test } from "node:test";
import assert from "node:assert/strict";
import { existsSync } from "node:fs";
import { join } from "node:path";
import type { FakeHost } from "../support/fake-host.ts";
import { startHost } from "../support/fake-host.ts";
import type { PwBrowser } from "../support/browser.ts";
import { DIST, accessibilityProblems, launch, openFromRail, openPage, unfoldAll } from "../support/browser.ts";
import { builtinSpaces } from "../support/fixtures.ts";

const built = existsSync(join(DIST, "index.html"));

describe("the browser view's accessibility", { skip: built ? false : "build dist/ first (npm run build)" }, () => {
  let browser: PwBrowser;
  let host: FakeHost;

  before(async () => {
    browser = await launch();
  });
  after(async () => {
    await browser?.close();
  });

  test("every page of both spaces, in both themes, passes the audit", async () => {
    host = await startHost(DIST, builtinSpaces().map((s) => ({ ...s, increment: "0.6" })));
    const { page, close } = await openPage(browser, host);
    try {
      // The audit itself finds a control with no name.
      await page.evaluate(() => {
        const probe = document.createElement("button");
        probe.id = "a11y-probe";
        probe.style.setProperty("width", "40px");
        probe.style.setProperty("height", "40px");
        document.querySelector("main")?.append(probe);
      });
      assert.ok((await accessibilityProblems(page)).some((p) => p.includes("#a11y-probe") && p.includes("no accessible name")),
                "the audit sees a nameless button");
      await page.evaluate(() => document.getElementById("a11y-probe")?.remove());
      const found: string[] = [];
      for (const theme of ["grace", "clear"]) {
        if (theme === "clear") {
          await page.locator("[data-shortcut='ui.menu.theme']").click();
          await page.waitForFunction(() => document.documentElement.dataset.theme === "clear");
        }
        for (const s of builtinSpaces()) {
          // A gated page and a flow are reached by the second test, past the gate and step by step.
          for (const p of s.pages.pages.filter((p) => p.gate === undefined && !p.flow)) {
            await openFromRail(page, p.category, p.id);
            for (let tab = 0; tab < Math.max(p.tabs?.length ?? 0, 1); ++tab) {
              if ((p.tabs?.length ?? 0) > 0) {
                await page.locator("[role=tab]").nth(tab).click();
              }
              await unfoldAll(page);
              // With what the page shows here, however many pages were turned within a second before it (D474).
              await page.waitForFunction(() => !document.documentElement.hasAttribute("data-asking"));
              await page.waitForTimeout(50);
              for (const problem of await accessibilityProblems(page)) {
                found.push(`${theme} ${p.id} tab ${tab}: ${problem}`);
              }
            }
          }
        }
      }
      assert.deepEqual([...new Set(found)], []);
    } finally {
      await close();
      await host.close();
    }
  });

  test("two forms and two uploads of one command on one page: each field has its own id, and its label is its own (D456)",
       async () => {
    host = await startHost(DIST, builtinSpaces().map((s) => ({ ...s, pages: { ...s.pages, pages: s.pages.pages.map((p) =>
      p.id !== "demo.keepers" ? p : { ...p, sections: (p.sections ?? []).flatMap((x) =>
        x.id === "hire" || x.id === "roster_file" ? [x, { ...x, id: `${x.id}_too`, title: `${x.title}, too` }] : [x]) }) } })));
    const { page, close } = await openPage(browser, host);
    try {
      await openFromRail(page, "lanterns", "demo.keepers");
      await unfoldAll(page);
      assert.equal(await page.locator("main form.form").count(), 2);
      assert.equal(await page.locator("main .upload").count(), 2);
      assert.deepEqual(await accessibilityProblems(page), []);
      // A press on the second form's label is the second form's.
      const second = page.locator("main form.form").nth(1);
      await second.locator("label", { hasText: "Name" }).first().click();
      await page.keyboard.type("Orla");
      assert.equal(await second.locator("input").first().inputValue(), "Orla");
      assert.equal(await page.locator("main form.form").first().locator("input").first().inputValue(), "");
    } finally {
      await close();
      await host.close();
    }
  });

  test("what opens over a page passes it too: search, quick switches, help, a confirmation, a gate, a flow, a flyout",
       async () => {
    host = await startHost(DIST, builtinSpaces().map((s) => ({ ...s, increment: "0.6" })));
    const found: string[] = [];
    try {
      const { page, close } = await openPage(browser, host);
      const audit = async (what: string) => {
        for (const problem of await accessibilityProblems(page)) {
          found.push(`${what}: ${problem}`);
        }
      };
      try {
        await openFromRail(page, "lanterns", "demo.overview");
        await page.locator("#search").fill("lantern");
        await page.locator("#search-results [role=option]").first().waitFor({ timeout: 5000 });
        await audit("search's results");
        await page.keyboard.press("Escape");

        await page.locator(".quick .topbar__control").click();
        await page.locator("#quick-switches").waitFor({ timeout: 5000 });
        await audit("the quick switches");
        await page.keyboard.press("Escape");

        await page.locator(".help-mark").click();
        await page.locator("dialog[open]").waitFor({ timeout: 5000 });
        await audit("a page's help");
        await page.keyboard.press("Escape");

        await openFromRail(page, "records", "demo.log");
        await page.locator(".table--opens [data-drawer='s2']").click();
        await page.locator(".drawer--document .doc").waitFor({ timeout: 5000 });
        await audit("a row's document");
        await page.locator(".page__actions [data-action='clear']").click();
        await page.locator("dialog[open]").waitFor({ timeout: 5000 });
        await audit("a confirmation");
        await page.keyboard.press("Escape");

        // The browser-only Workbench (D258): its gate, then the page it opens, with its ribbon.
        await openFromRail(page, "records", "demo.workbench");
        await page.locator("[data-gate='open']").waitFor({ timeout: 5000 });
        await audit("the workbench's gate");
        await page.locator("[data-gate='open']").click();
        await page.locator("[data-ribbon]").waitFor({ timeout: 5000 });
        await unfoldAll(page);
        await audit("the workbench");

        await openFromRail(page, "lanterns", "demo.overview");
        const watched = () => host.received.filter((f) => f.t === "sub" && f.topic === "lantern.setup").length;
        const before = watched();
        await page.locator(".page__actions [data-action='setup']").click();
        await page.locator("main.page[data-page='demo.setup']").waitFor({ timeout: 5000 });
        for (let i = 0; i < 100 && watched() === before; ++i) {
          await page.waitForTimeout(20);  // a page's watches go a batch a second (D203): a step pushed before is lost
        }
        const setup = builtinSpaces().flatMap((s) => s.pages.pages).find((p) => p.id === "demo.setup");
        for (const step of (setup?.tabs ?? []).map((t) => t.id)) {
          host.push("demo", "lantern.setup", { step } as never);
          await page.locator(`.flow-step.is-current[data-step="${step}"]`).waitFor({ timeout: 5000 });
          await unfoldAll(page);
          await audit(`the setup flow's ${step}`);
        }
      } finally {
        await close();
      }
      const narrow = await openPage(browser, host, { width: 1000, height: 760 });
      try {
        await narrow.page.locator("[data-rail='category:records']").click();
        await narrow.page.locator(".flyout").waitFor({ timeout: 5000 });
        for (const problem of await accessibilityProblems(narrow.page)) {
          found.push(`the collapsed rail's flyout: ${problem}`);
        }
      } finally {
        await narrow.close();
      }
    } finally {
      await host.close();
    }
    assert.deepEqual([...new Set(found)], []);
  });
});
