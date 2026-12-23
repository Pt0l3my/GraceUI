// SPDX-License-Identifier: MIT
// transcript.ts: who said what (protocol 1.35, D427), from a transcript's body, {lines: [{who, to, text, when, own}]}:
// each run of one speaker's lines a turn, their name said once; a line of nobody's a note between turns. As grace-view's
// transcript.cpp reads it: both follow fixtures/transcript-cases.json.
import type { Json, JsonObject } from "../protocol.ts";

export interface Line { text: string; when: string }  // `when` empty: as the line before it, or not said
export interface Turn { who: string; to: string; own: boolean; lines: Line[] }  // `who` empty: a note

const words = (v: Json | undefined): string => (typeof v === "string" ? v.replace(/[\r\n\t ]+/g, " ").replace(/^ | $/g, "") : "");

export function turnsOf(body: JsonObject): Turn[] {
  const turns: Turn[] = [];
  let when = "";  // the last time said in the turn
  for (const line of Array.isArray(body.lines) ? body.lines : []) {
    if (typeof line !== "object" || line === null || Array.isArray(line)) {
      continue;
    }
    const said = words(line.text);
    if (said === "") {
      continue;
    }
    const who = words(line.who);
    const to = who === "" ? "" : words(line.to);
    const own = who !== "" && line.own === true;
    const at = words(line.when);
    const last = turns.at(-1);
    if (last !== undefined && who !== "" && last.who === who && last.to === to && last.own === own) {
      last.lines.push({ text: said, when: at === when ? "" : at });
    } else {
      turns.push({ who, to, own, lines: [{ text: said, when: at }] });
      when = "";
    }
    when = at === "" ? when : at;
  }
  return turns;
}
