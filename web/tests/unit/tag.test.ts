// SPDX-License-Identifier: MIT
// A table cell's tag (protocol 1.27, D360): the words cut as grace-view's tag_words cuts them (its view test, "a cell's
// tag"), by character, not by UTF-16 unit; none without the member, or with an empty one (invariant 2).
import { test } from "node:test";
import assert from "node:assert/strict";
import { TAG_MAX, tagWords } from "../../src/model/tag.ts";

const column = { id: "name", label: "Keeper", tag: "standing" };

test("a tag is the row's member that the column names, a number as its words", () => {
  assert.equal(tagWords({ name: "Orla Venn", standing: "Head keeper" }, column), "Head keeper");
  assert.equal(tagWords({ post: "North light", since: 1990 }, { id: "post", tag: "since" }), "1990");
});

test("a tag is cut to 24 characters, the 24th an ellipsis", () => {
  assert.equal(TAG_MAX, 24);
  assert.equal(tagWords({ standing: "An apprentice of the harbour wall, still" }, column), "An apprentice of the ha…");
  assert.equal(tagWords({ standing: "x".repeat(24) }, column), "x".repeat(24));  // 24 whole
  assert.equal(tagWords({ standing: "x".repeat(25) }, column), `${"x".repeat(23)}…`);
  // By character: an accented letter or a symbol outside the BMP is one, as in game.
  assert.equal(tagWords({ standing: "é".repeat(24) }, column), "é".repeat(24));
  assert.equal(tagWords({ standing: "\u{1F56F}".repeat(25) }, column), `${"\u{1F56F}".repeat(23)}…`);
});

test("no tag without the column's tag, the row's member, or with an empty or other-typed member", () => {
  assert.equal(tagWords({ standing: "Head keeper" }, { id: "name", label: "Keeper" }), null);
  assert.equal(tagWords({ name: "Ada Marsh" }, column), null);
  assert.equal(tagWords({ standing: "" }, column), null);
  assert.equal(tagWords({ standing: true }, column), null);
  assert.equal(tagWords({ standing: ["a"] }, column), null);
  assert.equal(tagWords({ standing: "Head keeper" }, { id: "name", tag: 3 }), null);
});
