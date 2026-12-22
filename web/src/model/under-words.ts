// SPDX-License-Identifier: MIT
// under-words.ts: what a table's row says under its first column when that is the only one left beside its details
// (D397): the values that went into the row's drawer, in the columns' order, on one muted line.
import type { Json, JsonObject } from "../protocol.ts";
import { tagWords } from "./tag.ts";

function words(value: Json | undefined): string {
  return typeof value === "string" ? value.trim() : typeof value === "number" ? String(value) : "";
}

/** The row's words, joined by " \u00b7 ", or null with none. A number, or a value with no letter in it (a time, a count),
 * says nothing without its column's label, so it stands after it, on the same line; no line starts with a dot. */
export function underWords(row: JsonObject, columns: readonly JsonObject[]): string | null {
  const parts: string[] = [];
  for (const c of columns) {
    const value = words(typeof c.id === "string" ? row[c.id] : undefined);
    if (value === "") {
      continue;
    }
    const tag = tagWords(row, c);
    const said = tag !== null ? `${value} ${tag}` : value;
    parts.push(c.numeric === true || !/\p{L}/u.test(value)
      ? `${words(c.label)} ${said}`.trim().replaceAll(" ", "\u00a0") : said);
  }
  return parts.length > 0 ? parts.join("\u00a0\u00b7 ") : null;
}
