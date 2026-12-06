// SPDX-License-Identifier: MIT
// A table cell's tag (protocol 1.27, D360): the row's member that the column's `tag` names, shown as a chip after the
// cell's text in both views. Its words are cut to 24 characters, the 24th an ellipsis when cut, as grace-view's
// tag_words cuts them (by code point); none when the column names no member or the row holds none or an empty one,
// so that nothing is drawn (invariant 2).
import type { Json, JsonObject } from "../protocol.ts";

export const TAG_MAX = 24;

function words(value: Json | undefined): string | null {
  return typeof value === "string" ? value : typeof value === "number" ? String(value) : null;
}

export function tagWords(row: JsonObject, column: JsonObject): string | null {
  const member = column.tag;
  if (typeof member !== "string") {
    return null;
  }
  const tag = words(row[member]);
  if (tag === null || tag === "") {
    return null;
  }
  const chars = Array.from(tag);
  return chars.length > TAG_MAX ? `${chars.slice(0, TAG_MAX - 1).join("")}…` : tag;
}
