// SPDX-License-Identifier: MIT
// A cell's tones (protocol 1.33, D400): the row's member its column names, a tone's name and nothing else.
import assert from "node:assert/strict";
import { test } from "node:test";
import { TONES, toneOf } from "../../src/model/tones.ts";

test("a column's tone, dot and tag_tone each read the member they name; any other word is no tone", () => {
  const column = { id: "first", tone: "pace", dot: "state", tag_tone: "kind" };
  const row = { first: "2.9 s", pace: "rot", state: "ember", kind: "kind6" };
  assert.equal(toneOf(row, column, "tone"), "rot");
  assert.equal(toneOf(row, column, "dot"), "ember");
  assert.equal(toneOf(row, column, "tag_tone"), "kind6");
  for (const held of ["red", "#f00", "Moss", "kind7", "", 3, true, null, { moss: 1 }, "toString"]) {
    assert.equal(toneOf({ ...row, pace: held }, column, "tone"), null, String(held));
  }
  assert.equal(toneOf({ first: "2.9 s" }, column, "tone"), null);  // a row without the member
  assert.equal(toneOf(row, { id: "first" }, "tone"), null);  // a column that names none
  assert.equal(toneOf({ ...row, moss: "x" }, { id: "first", tone: "moss" }, "tone"), null);  // a member, never a value
  assert.equal(TONES.length, 11);
});
