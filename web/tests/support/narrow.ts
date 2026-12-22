// SPDX-License-Identifier: MIT
// narrow.ts: the open page in a phone's window (G9, D390), for the browser tests and the space check. A page may grow as
// tall as it needs there; it never scrolls sideways, and no control runs past its row.
import type { PwPage } from "./browser.ts";

/** Until the rail has its marks alone, or its names: by the clock, not by frames, which a page with a map drawn in
 * software may not produce for a while. */
export async function railIs(page: PwPage, collapsed: boolean): Promise<void> {
  for (let i = 0; i < 400; ++i) {
    const now = await page.evaluate(() => document.querySelector(".rail")?.hasAttribute("data-collapsed"));
    if (now === collapsed) {
      return;
    }
    await new Promise((done) => setTimeout(done, 50));
  }
  throw new Error(`the rail ${collapsed ? "did not collapse" : "stayed collapsed"} in 20 s`);
}

/** What runs past the window's side at 390 and at 320 px wide (WCAG 2.2's reflow width), a table that can only be read
 * by scrolling it sideways, and any button, or page title at 390 px, that breaks a word, named; the window put back. */
export async function sideways(page: PwPage): Promise<string[]> {
  const was = page.viewportSize();
  const open = (await page.locator(".rail:not([data-collapsed])").count()) > 0;
  const out: string[] = [];
  for (const width of [390, 320]) {
    await page.setViewportSize({ width, height: 844 });
    await railIs(page, true);
    out.push(...await page.evaluate(async () => {
      for (let i = 0; i < 3; ++i) {  // a table moves its columns in the frames after
        await new Promise((done) => {
          requestAnimationFrame(() => done(null));
          setTimeout(() => done(null), 500);
        });
      }
      const past = document.documentElement.scrollWidth - innerWidth;
      const right = (el: Element) => el.getBoundingClientRect().right;
      const named = (el: Element) => `${el.tagName.toLowerCase()}${el.classList.length > 0 ? `.${el.classList[0]}` : ""}`;
      const rows = [...document.querySelectorAll("main .row")].filter((row) =>
        [...row.querySelectorAll(".row__control, .row__control *")].some((el) => right(el) > right(row) + 1));
      const words = rows.map((row) => `at ${innerWidth} px the control of ${row.getAttribute("data-focus")} runs past its row`);
      // A button's words are whole: on two lines if it must be, never broken inside one but at a hyphen (0.2.147 drew
      // "Nex" over "t", D396). A page's title too, at a phone's own width ("Conversat" over "ions", D397).
      for (const button of document.querySelectorAll(innerWidth >= 390 ? "button, .page__title" : "button")) {
        const what = button.classList.contains("page__title") ? "the title" : "a button";
        const walk = document.createTreeWalker(button, NodeFilter.SHOW_TEXT);
        for (let text = walk.nextNode(); text !== null; text = walk.nextNode()) {
          for (const word of (text.textContent ?? "").matchAll(/[^\s-]+/g)) {
            const range = document.createRange();
            range.setStart(text, word.index);
            range.setEnd(text, word.index + word[0].length);
            const lines = new Set([...range.getClientRects()].map((rect) => Math.round(rect.top)));
            if (lines.size > 1) {
              words.push(`at ${innerWidth} px ${what} breaks its word "${word[0]}"`);
            }
          }
        }
      }
      for (const box of document.querySelectorAll<HTMLElement>("main .table-box")) {
        if (box.scrollWidth > box.clientWidth + 1) {
          words.push(`at ${innerWidth} px a table is ${box.scrollWidth - box.clientWidth} px wider than its card`);
        }
      }
      if (past > 0) {
        // The innermost elements past the side, but for one inside a box that scrolls or clips.
        const clipped = (el: Element) => {
          for (let a = el.parentElement; a !== null && a !== document.documentElement; a = a.parentElement) {
            if (getComputedStyle(a).overflowX !== "visible") {
              return true;
            }
          }
          return false;
        };
        const over = [...document.querySelectorAll("body *")].filter((el) => right(el) > innerWidth + 1 &&
          ![...el.children].some((c) => right(c) > innerWidth + 1) && !clipped(el));
        words.push(`at ${innerWidth} px it scrolls sideways by ${past} px: ${over.slice(0, 3).map(named).join(", ")}`);
      }
      return words;
    }));
  }
  if (was !== null) {
    await page.setViewportSize(was);
    if (open) {
      await railIs(page, false);
    }
  }
  return out;
}
