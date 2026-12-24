// SPDX-License-Identifier: MIT
// side.ts: what stands beside what on a page: a setting on its switch's row (protocol 1.35, D425), a picker on another's
// (1.37, D444) and sections in two columns (1.35, D426), as grace-view's page_view.cpp pairs them.
import type { PageSection, Setting } from "../protocol.ts";
import { isNumeric } from "./format.ts";

/** A picker (D193): a text setting whose choices a topic publishes. */
export const picks = (s: Setting | undefined): boolean => s?.type === "text" && s.choices_from !== undefined;

/** Whether `s` may stand on the row of `lead`: its `with` names it, a switch its number or a picker its picker, and there
 * is nothing to say of it but that the switch is off, which stands beside it. */
const standsWith = (s: Setting | undefined, lead: Setting | undefined, key: string, shortcuts: boolean): boolean =>
  s !== undefined && lead !== undefined && s.with?.key === key && s.home === lead.home &&
  (picks(lead) ? picks(s) : !shortcuts && lead.type === "bool" && isNumeric(s.type)) &&
  (s.availability === "live" || s.availability === `requires:${key}`) && s.effect !== "next_launch";

/** A block's rows: each a setting's key, and the one that stands on its row, the next key where its `with` names it; among
 * shortcuts only a picker on a picker's. */
export function rowsOf(keys: readonly string[], settingOf: (key: string) => Setting | undefined, shortcuts = false):
    { key: string; beside?: string }[] {
  const rows: { key: string; beside?: string }[] = [];
  for (let i = 0; i < keys.length; ++i) {
    const key = keys[i]!;
    const next = keys[i + 1];
    const beside = next !== undefined && standsWith(settingOf(next), settingOf(key), key, shortcuts);
    rows.push(beside ? { key, beside: next } : { key });
    i += beside ? 1 : 0;
  }
  return rows;
}

/** The longest words a block's paired pickers have beside them, in characters: the first ones' own, a shortcut's link to
 * its home (`after` its label) among them, and the second ones' for there. Their boxes share what these leave (D447). */
export function pairWords(rows: readonly { key: string; beside?: string }[], settingOf: (key: string) => Setting | undefined,
                          after: (s: Setting) => string): { lead: number; beside: number } | null {
  let lead = 0;
  let beside = 0;
  for (const row of rows) {
    const first = settingOf(row.key);
    if (row.beside !== undefined && first !== undefined && picks(first)) {
      lead = Math.max(lead, [...first.label].length + [...after(first)].length);
      beside = Math.max(beside, [...(settingOf(row.beside)?.with?.label ?? "")].length);
    }
  }
  return beside > 0 ? { lead, beside } : null;
}

export type Placed = { section: PageSection } | { left: PageSection[]; right: PageSection[] };

/** A page's sections in order, each run of column 1's then column 2's as the two sides of one place. A side with no
 * other beside it is as if it named none. */
export function placed(sections: readonly PageSection[]): Placed[] {
  const out: Placed[] = [];
  for (let i = 0; i < sections.length;) {
    const side = (column: number) => {
      const found: PageSection[] = [];
      while (i < sections.length && sections[i]!.column === column) {
        found.push(sections[i++]!);
      }
      return found;
    };
    const left = side(1);
    const right = side(2);
    if (left.length > 0 && right.length > 0) {
      out.push({ left, right });
    } else if (left.length + right.length > 0) {
      out.push(...[...left, ...right].map((section) => ({ section })));
    } else {
      out.push({ section: sections[i++]! });
    }
  }
  return out;
}
