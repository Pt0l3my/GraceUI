// SPDX-License-Identifier: MIT
import { test } from "node:test";
import assert from "node:assert/strict";
import { cutBytes, oneParagraph } from "../../src/model/words.ts";

test("a text changed in a window is one paragraph: a line break is a space, and none stands at an end (D511)", () => {
  assert.equal(oneParagraph("One line\nand\r\nanother "), "One line and another");
  assert.equal(oneParagraph("  \n \t"), "");
  assert.equal(oneParagraph("Two  spaces stay"), "Two  spaces stay");
  assert.equal(oneParagraph("a \n\nb"), "a b");
});

test("a text is cut by its bytes, no character of it in two (D511)", () => {
  assert.equal(cutBytes("lamp", 400), "lamp");
  assert.equal(cutBytes("n".repeat(900), 400).length, 400);
  assert.equal(cutBytes("éé", 3), "é");
  assert.equal(cutBytes("a€b", 3), "a");
  assert.equal(cutBytes("🕯️", 4), "🕯");
});
