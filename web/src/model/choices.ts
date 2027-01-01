// SPDX-License-Identifier: MIT
// choices.ts: the choices a topic publishes for an action's window (1.41, D502), read as grace-view reads them.
import type { JsonObject } from "../protocol.ts";
import { plain, typedWords } from "./fold.ts";

const CHOICES_MAX = 256;

export interface LiveChoice { value: string; label: string; note: string }

/** A topic's choices, as the window lists them: what is not whole is left out, as in game. */
export function liveChoices(body: JsonObject | undefined): LiveChoice[] {
  const raw = body !== undefined && Array.isArray(body.choices) ? body.choices : [];
  const out: LiveChoice[] = [];
  for (const c of raw) {
    if (typeof c === "object" && c !== null && !Array.isArray(c) && typeof c.value === "string" && c.value !== "" &&
        c.value.length <= 200 && out.length < CHOICES_MAX) {
      out.push({
        value: c.value, label: typeof c.label === "string" && c.label !== "" ? c.label : c.value,
        note: typeof c.note === "string" && [...c.note].length <= 120 ? c.note : "",
      });
    }
  }
  return out;
}

/** Those whose words or note hold each word that was typed. */
export function foundChoices(all: readonly LiveChoice[], query: string): LiveChoice[] {
  const wanted = typedWords(query, plain);
  return all.filter((c) => {
    const held = wanted.length > 0 ? plain(`${c.label}\n${c.note}`) : "";
    return wanted.every((word) => held.includes(word));
  });
}
