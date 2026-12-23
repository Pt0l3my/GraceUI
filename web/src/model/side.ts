// SPDX-License-Identifier: MIT
// side.ts: what stands beside what on a page (protocol 1.35): a setting on its switch's row (D425) and sections in two
// columns (D426), as grace-view's page_view.cpp pairs them.
import type { PageSection, Setting } from "../protocol.ts";

/** A block's rows: each a setting's key, and the one that stands on its row, the next key where its `with` names it. */
export function rowsOf(keys: readonly string[], settingOf: (key: string) => Setting | undefined):
    { key: string; beside?: string }[] {
  const rows: { key: string; beside?: string }[] = [];
  for (let i = 0; i < keys.length; ++i) {
    const key = keys[i]!;
    const next = keys[i + 1];
    const beside = next !== undefined && settingOf(key)?.type === "bool" && settingOf(next)?.with?.key === key;
    rows.push(beside ? { key, beside: next } : { key });
    i += beside ? 1 : 0;
  }
  return rows;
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
