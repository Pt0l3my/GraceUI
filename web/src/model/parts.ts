// SPDX-License-Identifier: MIT
// parts.ts: a table's row drawer's member (protocol 1.27, D330), checked and put in one shape: {parts} or {gone}. Each
// part has a label, starts open or folded, and holds short fields, one long text, or marked runs: a text whose spans the
// space marks muted or struck, each mark with its note, the space's words, so that no mark is told by colour or a line
// alone. A text is a run of its own, unmarked. Pure. grace-view's parts.cpp does the same, and both run
// fixtures/parts-cases.json. A part without a label is left out; a part whose content breaks a rule keeps its label and
// says why.
import type { Json, JsonObject } from "../protocol.ts";

export type RunMark = "none" | "muted" | "struck";
export interface PartRun { text: string; mark: RunMark; note?: string }
export type DrawerPart =
  | { label: string; folded: boolean; kind: "fields"; fields: { label: string; value: string }[] }
  | { label: string; folded: boolean; kind: "text"; runs: PartRun[] }
  | { label: string; folded: boolean; kind: "invalid"; fault: string };
export type DrawerMember =
  | { state: "parts"; parts: DrawerPart[] }
  | { state: "gone"; gone: string }
  | { state: "invalid" };

export const MAX_PARTS = 32;          // EST: parts drawn; the rest are left out
export const MAX_LABEL = 64;          // characters: a part's label, a field's label, a run's note
export const MAX_FIELDS = 16;         // EST
export const MAX_VALUE = 1024;        // characters
export const MAX_TEXT = 64 * 1024;    // bytes: a text, or a part's runs together
export const MAX_RUNS = 512;          // EST
export const MAX_GONE = 256;          // characters

const FAULT_CONTENT = "a part has one of fields, text or runs";
const FAULT_FOLDED = "folded is true or false";
const FAULT_FIELDS = "fields are 1 to 16, each a label of 1 to 64 characters and a value of at most 1024";
const FAULT_TEXT = "a text is words, at most 64 KiB";
const FAULT_RUNS = "runs are 1 to 512, each a text, at most 64 KiB in all";
const FAULT_MARK = "a run's mark is muted or struck, with a note of 1 to 64 characters";

const encoder = new TextEncoder();

function isObject(v: Json | undefined): v is JsonObject {
  return typeof v === "object" && v !== null && !Array.isArray(v);
}

function words(v: Json | undefined, min: number, max: number): v is string {
  if (typeof v !== "string") {
    return false;
  }
  const n = [...v].length;
  return n >= min && n <= max;
}

function content(input: JsonObject, label: string, folded: boolean): DrawerPart {
  const invalid = (fault: string): DrawerPart => ({ label, folded, kind: "invalid", fault });
  const kinds = ["fields", "text", "runs"].filter((k) => k in input).length;
  if (kinds !== 1) {
    return invalid(FAULT_CONTENT);
  }
  if ("fields" in input) {
    const fields = input.fields;
    if (!Array.isArray(fields) || fields.length === 0 || fields.length > MAX_FIELDS) {
      return invalid(FAULT_FIELDS);
    }
    const out: { label: string; value: string }[] = [];
    for (const f of fields) {
      if (!isObject(f) || !words(f.label, 1, MAX_LABEL) || !words(f.value, 0, MAX_VALUE)) {
        return invalid(FAULT_FIELDS);
      }
      out.push({ label: f.label, value: f.value });
    }
    return { label, folded, kind: "fields", fields: out };
  }
  if ("text" in input) {
    const text = input.text;
    if (typeof text !== "string" || encoder.encode(text).length > MAX_TEXT) {
      return invalid(FAULT_TEXT);
    }
    return { label, folded, kind: "text", runs: text === "" ? [] : [{ text, mark: "none" }] };
  }
  const runs = input.runs;
  if (!Array.isArray(runs) || runs.length === 0 || runs.length > MAX_RUNS) {
    return invalid(FAULT_RUNS);
  }
  const out: PartRun[] = [];
  let total = 0;
  for (const r of runs) {
    if (!isObject(r) || typeof r.text !== "string") {
      return invalid(FAULT_RUNS);
    }
    total += encoder.encode(r.text).length;
    let run: PartRun = { text: r.text, mark: "none" };
    if ("mark" in r || "note" in r) {
      if ((r.mark !== "muted" && r.mark !== "struck") || !words(r.note, 1, MAX_LABEL)) {
        return invalid(FAULT_MARK);
      }
      run = { text: r.text, mark: r.mark, note: r.note };
    }
    if (run.text !== "") {
      out.push(run);
    }
  }
  if (total > MAX_TEXT) {
    return invalid(FAULT_RUNS);
  }
  return { label, folded, kind: "text", runs: out };
}

export function parseMember(body: Json | undefined): DrawerMember {
  if (!isObject(body)) {
    return { state: "invalid" };
  }
  if ("gone" in body) {
    return words(body.gone, 1, MAX_GONE) ? { state: "gone", gone: body.gone } : { state: "invalid" };
  }
  if (!Array.isArray(body.parts)) {
    return { state: "invalid" };
  }
  const parts: DrawerPart[] = [];
  for (const input of body.parts) {
    if (parts.length === MAX_PARTS) {
      break;
    }
    if (!isObject(input) || !words(input.label, 1, MAX_LABEL)) {
      continue;  // no label to show it under
    }
    if ("folded" in input && typeof input.folded !== "boolean") {
      parts.push({ label: input.label, folded: false, kind: "invalid", fault: FAULT_FOLDED });
      continue;
    }
    parts.push(content(input, input.label, input.folded === true));
  }
  return { state: "parts", parts };
}

// The text a part holds, its runs joined: what a reader reads, marks aside.
export function partText(part: DrawerPart): string {
  return part.kind === "text" ? part.runs.map((r) => r.text).join("") : "";
}

const MEMBER_KEY = /^[a-z0-9._-]+$/;

/** The member a table row's drawer draws (D330): `<drawer_family>/<row id>`, where the block names a drawer family and
 * the row's id is a member's key (a-z, 0-9, '.', '_', '-'; the member's whole id at most 64 bytes, D215); else null. */
export function drawerMember(block: { drawer_family?: string }, row: JsonObject): string | null {
  if (block.drawer_family === undefined || typeof row.id !== "string" || !MEMBER_KEY.test(row.id)) {
    return null;
  }
  const member = `${block.drawer_family}/${row.id}`;
  return encoder.encode(member).length <= 64 ? member : null;
}
