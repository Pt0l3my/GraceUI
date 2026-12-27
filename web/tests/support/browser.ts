// SPDX-License-Identifier: MIT
// browser.ts: Chromium through the Playwright already installed on the machine (never a dependency of the web app:
// it is found the way Node finds a global module), a page that records every request, console message, page error and
// CSP violation, and the helpers the DOM tests share.
import { createRequire } from "node:module";
import { join } from "node:path";
import type { FakeHost } from "./fake-host.ts";
import { WEB } from "./fixtures.ts";

export const DIST = join(WEB, "dist");

// Playwright's own types are not installed with the app: the tests use the little they need through these.
export interface PwLocator {
  click(options?: object): Promise<void>;
  press(key: string): Promise<void>;
  fill(text: string): Promise<void>;
  focus(): Promise<void>;
  count(): Promise<number>;
  first(): PwLocator;
  nth(i: number): PwLocator;
  textContent(): Promise<string | null>;
  innerText(): Promise<string>;
  inputValue(): Promise<string>;
  getAttribute(name: string): Promise<string | null>;
  isVisible(): Promise<boolean>;
  waitFor(options?: object): Promise<void>;
  evaluateAll<T>(fn: (elements: Element[]) => T): Promise<T>;
  locator(selector: string): PwLocator;
  setInputFiles(files: { name: string; mimeType: string; buffer: Buffer }): Promise<void>;
}
export interface PwPage {
  goto(url: string): Promise<unknown>;
  locator(selector: string): PwLocator;
  keyboard: { press(key: string): Promise<void>; type(text: string): Promise<void> };
  evaluate<T>(fn: () => T | Promise<T>): Promise<T>;
  evaluate<T, A>(fn: (arg: A) => T | Promise<T>, arg: A): Promise<T>;
  waitForFunction(fn: () => unknown, arg?: unknown, options?: object): Promise<unknown>;
  waitForFunction<A>(fn: (arg: A) => unknown, arg: A, options?: object): Promise<unknown>;
  waitForTimeout(ms: number): Promise<void>;
  setViewportSize(size: { width: number; height: number }): Promise<void>;
  screenshot(options: object): Promise<unknown>;
  on(event: string, handler: (arg: never) => void): void;
  addInitScript(fn: () => void): Promise<void>;
  content(): Promise<string>;
}
export interface PwBrowser {
  newContext(options?: object): Promise<{ newPage(): Promise<PwPage>; close(): Promise<void> }>;
  close(): Promise<void>;
}

export async function launch(): Promise<PwBrowser> {
  const require = createRequire(import.meta.url);
  const { chromium } = require("playwright") as { chromium: { launch(options?: object): Promise<PwBrowser> } };
  return chromium.launch({ headless: true });
}

export interface Recorded {
  page: PwPage;
  requests: string[];
  problems: string[];
  close(): Promise<void>;
}

/** A fresh context (its own cookies) and page, recording everything the page asks for and everything it complains of;
 * `host` is the fake host, or anything else that serves the view at an origin (a showcase build's folder, D359). */
export async function openPage(browser: PwBrowser, host: Pick<FakeHost, "origin">,
                               viewport = { width: 1920, height: 1080 }, scale = 1): Promise<Recorded> {
  const context = await browser.newContext({ viewport, deviceScaleFactor: scale, bypassCSP: false });
  const page = await context.newPage();
  const requests: string[] = [];
  const problems: string[] = [];
  page.on("request", (request: { url(): string }) => requests.push(request.url()));
  page.on("websocket", (socket: { url(): string }) => requests.push(socket.url()));
  page.on("console", (message: { type(): string; text(): string }) => {
    // Chromium's own notes on its software WebGL (a GPU stall when the page is read back for a screenshot) are the
    // test browser's, not the page's.
    if (/^\[\.WebGL-[0-9a-fx]+\]GL Driver Message/.test(message.text())) {
      return;
    }
    if (message.type() === "error" || message.type() === "warning") {
      problems.push(`console ${message.type()}: ${message.text()}`);
    }
  });
  page.on("pageerror", (error: Error) => problems.push(`page error: ${error.message}`));
  // CSP violations, as the page itself sees them (the init script is the browser's, not the page's, so the CSP
  // does not apply to it).
  await page.addInitScript(() => {
    document.addEventListener("securitypolicyviolation", (e) => {
      const list = ((window as unknown as { __violations?: string[] }).__violations ??= []);
      list.push(`${e.violatedDirective} ${e.blockedURI}`);
    });
  });
  await page.goto(host.origin + "/");
  await page.locator("main.page h1").waitFor();
  return { page, requests, problems, close: () => context.close() };
}

export async function violations(page: PwPage): Promise<string[]> {
  return page.evaluate(() => (window as unknown as { __violations?: string[] }).__violations ?? []);
}

/** Opens a page through the rail as a player would: its category, then the page. */
export async function openFromRail(page: PwPage, category: string, pageId: string): Promise<void> {
  const item = page.locator(`[data-rail="page:${pageId}"]`);
  if ((await item.count()) === 0) {
    await page.locator(`[data-rail="category:${category}"]`).first().click();
  }
  await page.locator(`[data-rail="page:${pageId}"]`).first().click();
  await page.locator(`main.page[data-page="${pageId}"]`).waitFor();
}

/** Opens every folded section and every Advanced disclosure of the page as it is drawn now, once each section shown with
 * a topic is known to be there or not (D443): until then the page ends above it. */
export async function unfoldAll(page: PwPage): Promise<void> {
  await page.locator("[data-waits]").first().waitFor({ state: "detached" });
  for (const selector of [".card__toggle[aria-expanded=false]", ".advanced__toggle[aria-expanded=false]"]) {
    for (let guard = 0; guard < 20 && (await page.locator(selector).count()) > 0; ++guard) {
      await page.locator(selector).first().click();
    }
  }
}

/** Every visible text below 4.5:1 against the grounds composited under it (WCAG 2.x). */
export async function lowContrast(page: PwPage): Promise<string[]> {
  return page.evaluate(() => {
    const parse = (c: string): number[] | null => {
      const m = /rgba?\(([^)]+)\)/.exec(c);
      if (!m || m[1] === undefined) {
        return null;
      }
      const p = m[1].split(/[\s,/]+/).filter((x) => x.length > 0).map((x) => (x.endsWith("%") ? parseFloat(x) / 100 : Number(x)));
      return [p[0] ?? 0, p[1] ?? 0, p[2] ?? 0, p[3] ?? 1];
    };
    const lum = (rgb: number[]) => {
      const ch = (v: number) => {
        const s = v / 255;
        return s <= 0.04045 ? s / 12.92 : Math.pow((s + 0.055) / 1.055, 2.4);
      };
      return 0.2126 * ch(rgb[0] ?? 0) + 0.7152 * ch(rgb[1] ?? 0) + 0.0722 * ch(rgb[2] ?? 0);
    };
    const over = (top: number[], under: number[]) => {
      const a = top[3] ?? 1;
      return [0, 1, 2].map((i) => (top[i] ?? 0) * a + (under[i] ?? 0) * (1 - a));
    };
    const failures: string[] = [];
    const all = document.querySelectorAll<HTMLElement>("body *");
    for (const el of all) {
      const own = [...el.childNodes].some((n) => n.nodeType === 3 && (n.textContent ?? "").trim().length > 0);
      if (!own || el.closest(".visually-hidden") || el.getClientRects().length === 0) {
        continue;
      }
      if (el.closest(".button[data-answer='work'], .button[data-answer='taken']")) {
        continue;  // three dots or a check mark stand where its words were, for a moment (D501)
      }
      const style = getComputedStyle(el);
      if (style.visibility === "hidden" || style.display === "none") {
        continue;
      }
      const chain: HTMLElement[] = [];
      for (let at: HTMLElement | null = el; at; at = at.parentElement) {
        chain.push(at);
      }
      let ground = parse(getComputedStyle(document.documentElement).backgroundColor) ?? [0, 0, 0, 1];
      for (const at of chain.reverse()) {
        const bg = parse(getComputedStyle(at).backgroundColor);
        if (bg && (bg[3] ?? 0) > 0) {
          ground = [...over(bg, ground), 1];
        }
      }
      const ink = parse(style.color);
      if (!ink) {
        continue;
      }
      const fg = over(ink, ground);
      const a = lum(fg);
      const b = lum(ground);
      const ratio = (Math.max(a, b) + 0.05) / (Math.min(a, b) + 0.05);
      if (ratio < 4.5) {
        failures.push(`${ratio.toFixed(2)}:1 "${(el.textContent ?? "").trim().slice(0, 40)}" (${el.className})`);
      }
    }
    return failures;
  });
}

/** The page's accessibility as §3.12 asks it of the browser view, the accessible surface: every control named, every
 * ARIA role a known one with the states it needs, every id unique and every reference to one resolving, every image
 * named or hidden, one main landmark and headings in order, the document's language set, and every control's target
 * at least 32 by 32 px at the default Menu size (D287; a link inside running text excepted, as WCAG excepts it). Each
 * problem in words. */
export async function accessibilityProblems(page: PwPage): Promise<string[]> {
  return page.evaluate(() => {
    const problems: string[] = [];
    const where = (el: Element) => {
      const h = el as HTMLElement;
      const bits = [el.tagName.toLowerCase()];
      if (h.id) bits.push(`#${h.id}`);
      if (h.className && typeof h.className === "string") bits.push(`.${h.className.trim().split(/\s+/).join(".")}`);
      for (const a of ["data-action", "data-rail", "data-setting", "data-shortcut", "role"]) {
        const v = el.getAttribute(a);
        if (v) bits.push(`[${a}=${v}]`);
      }
      return bits.join("");
    };
    const shown = (el: Element) => {
      if (el.closest("[hidden], [aria-hidden=true], .visually-hidden")) return false;
      const h = el as HTMLElement;
      if (h.getClientRects().length === 0) return false;
      const style = getComputedStyle(h);
      return style.visibility !== "hidden" && style.display !== "none";
    };
    const textOf = (el: Element | null): string => (el?.textContent ?? "").replace(/\s+/g, " ").trim();
    const nameOf = (el: Element): string => {
      const labelledby = el.getAttribute("aria-labelledby");
      if (labelledby) {
        const t = labelledby.split(/\s+/).map((id) => textOf(document.getElementById(id))).join(" ").trim();
        if (t) return t;
      }
      const label = el.getAttribute("aria-label");
      if (label && label.trim()) return label.trim();
      const id = el.getAttribute("id");
      if (id) {
        const forLabel = document.querySelector(`label[for="${CSS.escape(id)}"]`);
        if (forLabel && textOf(forLabel)) return textOf(forLabel);
      }
      const wrapping = el.closest("label");
      if (wrapping && textOf(wrapping)) return textOf(wrapping);
      const tag = el.tagName.toLowerCase();
      const role = el.getAttribute("role") ?? "";
      const fromContent = ["button", "a", "summary", "option"].includes(tag) ||
                          ["button", "link", "tab", "option", "menuitem", "switch", "checkbox", "radio", "treeitem", "row", "cell",
                           "gridcell", "columnheader", "rowheader", "heading"].includes(role);
      if (fromContent && textOf(el)) return textOf(el);
      if (tag === "input" && ["button", "submit", "reset"].includes((el as HTMLInputElement).type)) {
        return (el as HTMLInputElement).value.trim();
      }
      const title = el.getAttribute("title");
      return title ? title.trim() : "";
    };

    if (!document.documentElement.lang) problems.push("the document has no lang");

    // Ids unique, and every reference to one resolving.
    const ids = new Map<string, number>();
    for (const el of document.querySelectorAll("[id]")) ids.set(el.id, (ids.get(el.id) ?? 0) + 1);
    for (const [id, count] of ids) if (count > 1) problems.push(`the id ${id} is on ${count} elements`);
    for (const attr of ["aria-labelledby", "aria-describedby", "aria-controls", "aria-owns", "aria-activedescendant"]) {
      for (const el of document.querySelectorAll(`[${attr}]`)) {
        for (const id of (el.getAttribute(attr) ?? "").split(/\s+/).filter((x) => x)) {
          if (!document.getElementById(id)) problems.push(`${where(el)}'s ${attr} names ${id}, which is no element`);
        }
      }
    }
    for (const label of document.querySelectorAll("label[for]")) {
      const target = document.getElementById(label.getAttribute("for") ?? "");
      if (!target) problems.push(`a label for ${label.getAttribute("for")}, which is no element`);
    }

    // Roles: known ones, each with the states it needs and the parent it belongs in.
    const known = new Set(["alert", "alertdialog", "banner", "button", "checkbox", "combobox", "complementary",
      "contentinfo", "dialog", "document", "feed", "figure", "form", "grid", "gridcell", "group", "heading", "img",
      "link", "list", "listbox", "listitem", "log", "main", "marquee", "math", "menu", "menubar", "menuitem",
      "menuitemcheckbox", "menuitemradio", "meter", "navigation", "none", "note", "option", "presentation",
      "progressbar", "radio", "radiogroup", "region", "row", "rowgroup", "rowheader", "columnheader", "scrollbar",
      "search", "searchbox", "separator", "slider", "spinbutton", "status", "switch", "tab", "table", "tablist",
      "tabpanel", "term", "definition", "textbox", "timer", "toolbar", "tooltip", "tree", "treegrid", "treeitem",
      "cell", "article", "application", "caption", "code", "emphasis", "strong", "paragraph", "time"]);
    const needs: { [role: string]: string[] } = {
      switch: ["aria-checked"], checkbox: ["aria-checked"], radio: ["aria-checked"], menuitemcheckbox: ["aria-checked"],
      menuitemradio: ["aria-checked"], slider: ["aria-valuenow"], tab: ["aria-selected"], option: ["aria-selected"],
      heading: ["aria-level"], scrollbar: ["aria-controls", "aria-valuenow"], combobox: ["aria-expanded"],
    };
    const parents: { [role: string]: string[] } = {
      tab: ["tablist"], option: ["listbox", "group"], listitem: ["list", "group"], row: ["grid", "table", "treegrid", "rowgroup"],
      gridcell: ["row"], cell: ["row"], columnheader: ["row"], rowheader: ["row"], menuitem: ["menu", "menubar", "group"],
      treeitem: ["tree", "group"],
    };
    const roleOf = (el: Element): string => {
      const explicit = el.getAttribute("role");
      if (explicit) return explicit.split(/\s+/)[0] ?? "";
      const tag = el.tagName.toLowerCase();
      const implicit: { [tag: string]: string } = { ul: "list", ol: "list", li: "listitem", table: "table", tr: "row",
        td: "cell", th: "columnheader", nav: "navigation", main: "main", button: "button", select: "combobox" };
      return implicit[tag] ?? "";
    };
    for (const el of document.querySelectorAll("[role]")) {
      const role = el.getAttribute("role") ?? "";
      for (const one of role.split(/\s+/).filter((x) => x)) {
        if (!known.has(one)) problems.push(`${where(el)} has the role ${one}, which ARIA does not know`);
      }
      const first = role.split(/\s+/)[0] ?? "";
      const native = el.tagName.toLowerCase() === "input" && ["checkbox", "radio", "range"].includes((el as HTMLInputElement).type);
      for (const attr of needs[first] ?? []) {
        if (!el.hasAttribute(attr) && !native) problems.push(`${where(el)} has the role ${first} but no ${attr}`);
      }
      const wanted = parents[first];
      if (wanted) {
        let at = el.parentElement;
        while (at && ["none", "presentation", ""].includes(roleOf(at)) && at !== document.body) at = at.parentElement;
        if (!at || !wanted.includes(roleOf(at))) problems.push(`${where(el)} has the role ${first} outside a ${wanted.join(" or ")}`);
      }
    }
    for (const dialog of document.querySelectorAll("[role=dialog], [role=alertdialog], dialog")) {
      if (shown(dialog) && !nameOf(dialog)) problems.push(`${where(dialog)} is a dialog with no name`);
    }

    // Controls: each shown one named, and its target big enough at the default Menu size (D287): the root's zoom is
    // the player's Menu size (§3.13), and §3.12's 32 px is measured at its default, 1.25 (D177), whatever it is now.
    const zoom = parseFloat(getComputedStyle(document.documentElement).zoom) || 1;
    const atDefault = 1.25 / zoom;
    const controls = document.querySelectorAll(
      "button, a[href], input:not([type=hidden]), select, textarea, summary, [tabindex]:not([tabindex='-1']), " +
      "[role=button], [role=link], [role=switch], [role=checkbox], [role=radio], [role=slider], [role=tab], " +
      "[role=option], [role=menuitem], [role=combobox], [role=textbox], [role=searchbox], [role=spinbutton]");
    for (const el of controls) {
      if (!shown(el)) continue;
      if (!nameOf(el)) problems.push(`${where(el)} has no accessible name`);
      const inline = el.tagName.toLowerCase() === "a" && el.closest("p, li, td, .prose, .doc") !== null;
      const tabbable = el.getAttribute("tabindex") !== null && !el.matches("button, a, input, select, textarea, summary, [role]");
      if (inline || tabbable) continue;
      // The target is the control, or the label it is wrapped in or named by, whichever is larger.
      let rect = (el as HTMLElement).getBoundingClientRect();
      const label = el.closest("label") ?? (el.id ? document.querySelector(`label[for="${CSS.escape(el.id)}"]`) : null);
      if (label) {
        const l = label.getBoundingClientRect();
        if (l.width * l.height > rect.width * rect.height) rect = l;
      }
      const width = rect.width * atDefault;
      const height = rect.height * atDefault;
      if (width + 0.5 < 32 || height + 0.5 < 32) {
        problems.push(`${where(el)}'s target is ${width.toFixed(0)} by ${height.toFixed(0)} px, under 32 by 32`);
      }
    }

    // Images named or hidden.
    for (const img of document.querySelectorAll("img")) {
      if (!img.hasAttribute("alt")) problems.push(`${where(img)} has no alt`);
    }
    for (const svg of document.querySelectorAll("svg")) {
      if (svg.closest("[aria-hidden=true]")) continue;
      const named = svg.getAttribute("role") === "img" && (svg.getAttribute("aria-label") || svg.querySelector("title"));
      if (!named) problems.push(`${where(svg)} is an svg neither hidden nor named`);
    }

    // One main landmark, and headings that do not skip a level.
    const mains = document.querySelectorAll("main, [role=main]");
    if (mains.length !== 1) problems.push(`${mains.length} main landmarks, not one`);
    let last = 0;
    for (const h of document.querySelectorAll("h1, h2, h3, h4, h5, h6")) {
      if (!shown(h)) continue;
      const level = Number(h.tagName.slice(1));
      if (last !== 0 && level > last + 1) problems.push(`the heading "${textOf(h).slice(0, 40)}" (h${level}) skips from h${last}`);
      last = level;
    }
    return [...new Set(problems)];
  });
}
