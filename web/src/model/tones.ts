// SPDX-License-Identifier: MIT
// tones.ts: a cell's tones (protocol 1.33, D400). A table's column may name, as its `tag` does, members of the row that
// hold a tone's name: `tone` for the cell's words, `dot` for a dot before them, `tag_tone` for its chip. A row without
// the member, or with a name that is none of these, has no tone. The words say it all without them (§3.12).
// grace-view's cell_tone reads them alike.
import type { JsonObject } from "../protocol.ts";

export const TONES = ["moss", "ember", "rot", "glint", "gold", "kind1", "kind2", "kind3", "kind4", "kind5",
                      "kind6"] as const;
export type Tone = (typeof TONES)[number];

/** The tone `column` gives this row's cell in `part`, or null. */
export function toneOf(row: JsonObject, column: JsonObject, part: "tone" | "dot" | "tag_tone"): Tone | null {
  const member = column[part];
  const held = typeof member === "string" ? row[member] : undefined;
  return TONES.find((tone) => tone === held) ?? null;
}
