// The structure golden's elements as the browser view's DOM shows them (§9.3, U6, D333, D334): grace-view writes
// src/grace-view/tests/golden/structure.txt, and grace-dev --structure any space's, from its structure_dump(); these
// are the same lines read from the page. An element is one the view marks with `data-focus` (named as grace-view's
// focused() names it) or a rail item of the open space; its label is its `data-focus-named` words (a control named by
// its row or its field, as its aria-label is, D336), else the text of its `data-focus-label` part, else an input's
// placeholder, else its own text; its value its `data-focus-value` part or its control's (a switch's or a pressed
// button's On or Off, a range's words, a select's choice); and its state the closed set of words grace-view uses.
import type { PwPage } from "./browser.ts";

export interface Stop {
  name: string;
  label: string;
  value: string;
  state: string[];
}

/** The open space's rail and the top bar's stops (the frame), then the page's elements in document order. */
export async function readStructure(page: PwPage, space: string): Promise<{ frame: Stop[]; page: Stop[] }> {
  return page.evaluate((spaceId: string) => {
    const words = (el: Element | null): string => (el?.textContent ?? "").replace(/\s+/g, " ").trim();
    const rowValue = (row: HTMLElement): string => {
      const control = row.querySelector<HTMLElement>(".row__control");
      if (!control) {
        return "";
      }
      if (control.querySelector(".badge--later")) {
        return "Later version";
      }
      const none = control.querySelector(".picker--empty");
      if (none) {
        return none.getAttribute("data-says") ?? words(none);  // the words on it, in its box or its row, are a state (D447)
      }
      const sw = control.querySelector<HTMLElement>("[role=switch]");
      if (sw) {
        return sw.getAttribute("aria-checked") === "true" ? "On" : "Off";
      }
      const slider = control.querySelector<HTMLElement>("[role=slider]");
      if (slider) {
        return slider.getAttribute("aria-valuetext") ?? "";
      }
      if (control.querySelector("[role=radiogroup]")) {
        return words(control.querySelector("[role=radio][aria-checked=true]"));
      }
      const select = control.querySelector<HTMLSelectElement>("select");
      if (select) {
        return words(select.selectedOptions[0] ?? null);
      }
      const secret = control.querySelector(".secret .badge");
      if (secret) {
        return words(secret);
      }
      const key = control.querySelector(".keycap");
      if (key) {
        return words(key);
      }
      return control.querySelector<HTMLInputElement>("input")?.value ?? words(control);
    };
    const read = (el: HTMLElement, name: string, frame: boolean): Stop => {
      const labelPart = el.querySelector("[data-focus-label]");
      const field = el instanceof HTMLInputElement || el instanceof HTMLTextAreaElement ? el : null;
      const direction = el.getAttribute("data-direction");  // a sort's arrow, which grace-view names in words
      const named = el.getAttribute("data-focus-named");
      const label = named !== null ? named
        : labelPart ? words(labelPart)
        : field ? field.placeholder
        : direction !== null ? "Direction" : words(el);
      let value = "";
      const valuePart = el.querySelector("[data-focus-value]");
      const unknown = el.querySelector(".header-switch__unknown") !== null;
      if (direction !== null) {
        value = direction === "descending" ? "Descending" : "Ascending";
      } else if (valuePart) {
        value = words(valuePart);
      } else if (el.hasAttribute("data-row")) {
        value = rowValue(el);
      } else if (el.classList.contains("header-switch")) {
        value = unknown ? "" : el.getAttribute("aria-checked") === "true" ? "On" : "Off";
      } else if (el.getAttribute("role") === "switch") {
        value = el.getAttribute("aria-checked") === "true" ? "On" : "Off";
      } else if (el.hasAttribute("aria-pressed")) {
        value = el.getAttribute("aria-pressed") === "true" ? "On" : "Off";  // a map's legend entry
      } else if (el.hasAttribute("aria-valuetext")) {
        value = el.getAttribute("aria-valuetext") ?? "";  // a map's timeline
      } else if (el instanceof HTMLSelectElement) {
        value = words(el.selectedOptions[0] ?? null);
      } else if (field) {
        value = field.value;
      } else {
        const select = el.querySelector<HTMLSelectElement>("select");
        const input = el.querySelector<HTMLInputElement | HTMLTextAreaElement>("input, textarea");
        value = select ? words(select.selectedOptions[0] ?? null) : input ? input.value : "";
      }
      const state: string[] = [];
      const expanded = el.getAttribute("aria-expanded");
      if (el.getAttribute("aria-selected") === "true" || el.getAttribute("aria-current") === "page") {
        state.push("selected");
      }
      if (frame && name.startsWith("rail:category:") && expanded === "true") {
        state.push("open");
      }
      if (!frame && expanded === "false") {
        state.push("closed");
      }
      if (unknown) {
        state.push("unknown");
      }
      if (el.hasAttribute("data-row")) {
        if (el.querySelector(".row__changed")) {
          state.push("changed");
        }
        if (el.classList.contains("row--locked")) {
          state.push("locked");
        }
        const badge = el.querySelector(".badge--availability");
        if (badge) {
          state.push(`badge: ${words(badge)}`);
        }
        if (el.querySelector(".row__none")) {
          state.push("nothing to choose");
        }
        const effect = el.querySelector(".row__effect");
        if (effect) {
          state.push(`effect: ${words(effect)}`);
        }
        const home = el.querySelector(".lives-in");
        if (home) {
          state.push(`lives in: ${words(home).replace(/^Lives in /, "")}`);
        }
      }
      return { name, label, value, state };
    };
    const frame: Stop[] = [];
    for (const tree of document.querySelectorAll<HTMLElement>(".rail [role=tree]")) {
      if (tree.getAttribute("data-space") !== spaceId) {
        continue;
      }
      for (const item of tree.querySelectorAll<HTMLElement>("[data-rail]")) {
        frame.push(read(item, `rail:${item.getAttribute("data-rail") ?? ""}`, true));
      }
    }
    for (const el of document.querySelectorAll<HTMLElement>("[data-focus]")) {
      if (!el.closest("main") && !el.closest(".rail")) {
        frame.push(read(el, el.getAttribute("data-focus") ?? "", true));
      }
    }
    const inPage = [...document.querySelectorAll<HTMLElement>("main [data-focus]")]
      .map((el) => read(el, el.getAttribute("data-focus") ?? "", false));
    return { frame, page: inPage };
  }, space);
}

/** An element's line in structure.txt: name, label, value and state, tab-separated, its state's words joined by
 * "; ". */
export function structureLine(e: Stop, state: string[] = e.state): string {
  return `${e.name}\t${e.label}\t${e.value}\t${state.join("; ")}`;
}

/** The page's elements once they hold still: read every 100 ms until four reads in a row agree. Given `activity`, the
 * frames the page has sent its host so far, also until it has sent nothing for 1.2 s, as the space check waits: its
 * subscriptions go a batch a second (D203), and a master list's chosen row asks for its detail after its list has come,
 * so what a space publishes can still be on its way after a quiet 400 ms (at most 15 s). */
async function settled(page: PwPage, space: string, activity?: () => number): Promise<{ frame: Stop[]; page: Stop[] }> {
  let last = JSON.stringify(await readStructure(page, space));
  let same = 1;
  let sent = activity?.() ?? 0;
  let quiet = 0;
  for (let waited = 0; waited < 15000 && (same < 4 || (activity !== undefined && quiet < 1200)); waited += 100) {
    await page.waitForTimeout(100);
    const now = JSON.stringify(await readStructure(page, space));
    const waits = (await page.locator("[data-waits]").count()) > 0;  // a section not known of yet, and all below it (D443)
    same = now === last && !waits ? same + 1 : 1;
    last = now;
    const at = activity?.() ?? 0;
    quiet = at === sent ? quiet + 100 : 0;
    sent = at;
  }
  return JSON.parse(last) as { frame: Stop[]; page: Stop[] };
}

/** One block of the structure dump for the page now shown: its heading, the frame (a browser-only page's rail entry
 * left out, the rail's alone, D258), then its elements, each with its state as it first showed, every folded section
 * and Advanced then opened one by one, as grace-view's walk opens them. */
export async function walkStructure(page: PwPage, space: string, where: string,
                                    browserOnly: ReadonlySet<string>, activity?: () => number): Promise<string[]> {
  const first = new Map<string, string[]>();
  let now = await settled(page, space, activity);
  const frame = now.frame;
  const note = () => now.page.forEach((e) => {
    if (!first.has(e.name)) {
      first.set(e.name, e.state);
    }
  });
  note();
  // Each closed element opened once, in the page's order: a row's drawer closes the one open before (D256), as the
  // walk in game opens each as it reaches it.
  const opened = new Set<string>();
  for (let guard = 0; guard < 200; ++guard) {
    const names = await page.locator("main [data-focus][aria-expanded=false]").evaluateAll(
      (els) => els.map((el) => el.getAttribute("data-focus") ?? ""));
    const next = names.find((name) => !opened.has(name));
    if (next === undefined) {
      break;
    }
    opened.add(next);
    await page.locator(`main [data-focus="${next.replace(/["\\]/g, "\\$&")}"]`).first().click();
    now = await settled(page, space, activity);
    note();
  }
  return [
    `== ${where}`,
    ...frame.filter((e) => !browserOnly.has(e.name)).map((e) => structureLine(e)),
    ...now.page.map((e) => structureLine(e, first.get(e.name) ?? e.state)),
  ];
}
