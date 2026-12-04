// SPDX-License-Identifier: MIT
// A table's row drawer's member (protocol 1.27, D330): fixtures/parts-cases.json, which grace-view's parts tests run
// too, and the size limits.
import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import type { Json } from "../../src/protocol.ts";
import { MAX_FIELDS, MAX_PARTS, MAX_RUNS, MAX_TEXT, parseMember, partText } from "../../src/model/parts.ts";
import { ROOT } from "../support/fixtures.ts";

const shared = JSON.parse(readFileSync(join(ROOT, "fixtures", "parts-cases.json"), "utf8")) as
  { cases: { name: string; body: Json; expect: Json }[] };

for (const c of shared.cases) {
  test(`shared case: ${c.name}`, () => {
    assert.deepEqual(JSON.parse(JSON.stringify(parseMember(c.body))), c.expect);
  });
}

test("the limits: 32 parts, 16 fields, 512 runs, 64 KiB a text or a part's runs", () => {
  const many = { parts: Array.from({ length: MAX_PARTS + 8 }, (_, i) => ({ label: `Part ${i}`, text: "a" })) };
  const parsed = parseMember(many);
  assert.equal(parsed.state === "parts" && parsed.parts.length, MAX_PARTS);
  const kind = (body: Json) => {
    const m = parseMember(body);
    return m.state === "parts" ? m.parts[0]?.kind : m.state;
  };
  const fields = Array.from({ length: MAX_FIELDS + 1 }, () => ({ label: "F", value: "v" }));
  assert.equal(kind({ parts: [{ label: "Too many", fields }] }), "invalid");
  assert.equal(kind({ parts: [{ label: "Enough", fields: fields.slice(1) }] }), "fields");
  assert.equal(kind({ parts: [{ label: "Big", text: "x".repeat(MAX_TEXT) }] }), "text");
  assert.equal(kind({ parts: [{ label: "Bigger", text: "x".repeat(MAX_TEXT + 1) }] }), "invalid");
  assert.equal(kind({ parts: [{ label: "Bytes", text: "é".repeat(MAX_TEXT / 2 + 1) }] }), "invalid");  // bytes, not characters
  const halves = [{ text: "a".repeat(MAX_TEXT / 2) }, { text: "b".repeat(MAX_TEXT / 2), mark: "muted", note: "Aside" }];
  const fits = parseMember({ parts: [{ label: "Runs", runs: halves }] });
  assert.ok(fits.state === "parts" && fits.parts[0] !== undefined);
  assert.equal(partText(fits.parts[0]).length, MAX_TEXT);
  assert.equal(kind({ parts: [{ label: "Runs", runs: [...halves, { text: "c" }] }] }), "invalid");
  assert.equal(kind({ parts: [{ label: "Runs", runs: Array.from({ length: MAX_RUNS + 1 }, () => ({ text: "a" })) }] }),
               "invalid");
});
