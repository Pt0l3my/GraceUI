// SPDX-License-Identifier: MIT
// The choices an action's window offers (D502), and a file's own name as an upload sends it (D504).
import { test } from "node:test";
import assert from "node:assert/strict";
import { foundChoices, liveChoices } from "../../src/model/choices.ts";
import { NAME_MAX, sentName } from "../../src/model/file-name.ts";

test("a topic's choices: what is not whole is left out, a long note too, and at most 256 are taken", () => {
  assert.deepEqual(liveChoices(undefined), []);
  assert.deepEqual(liveChoices({ choices: "all" }), []);
  assert.deepEqual(liveChoices({ choices: [
    { value: "a", label: "Amber", note: "kind" }, { value: "", label: "None" }, { label: "Nameless" }, 7,
    { value: "b" }, { value: "c", label: "Clear", note: "n".repeat(121) }, { value: "x".repeat(201), label: "Long" },
  ] }), [
    { value: "a", label: "Amber", note: "kind" }, { value: "b", label: "b", note: "" },
    { value: "c", label: "Clear", note: "" },
  ]);
  const many = liveChoices({ choices: Array.from({ length: 300 }, (_, i) => ({ value: `v${i}`, label: `V ${i}` })) });
  assert.equal(many.length, 256);
});

test("a search finds by the words and by the note, whatever the case", () => {
  const all = liveChoices({ choices: [{ value: "a", label: "Amber", note: "Kind to the eyes" }, { value: "b", label: "Blue" }] });
  assert.deepEqual(foundChoices(all, "").map((c) => c.value), ["a", "b"]);
  assert.deepEqual(foundChoices(all, "BLU").map((c) => c.value), ["b"]);
  assert.deepEqual(foundChoices(all, "eyes").map((c) => c.value), ["a"]);
  assert.deepEqual(foundChoices(all, "zz"), []);
});

test("a file's own name: never its folder, no control characters, at most 120 bytes and its ending kept", () => {
  const bytes = (words: string) => new TextEncoder().encode(words).length;
  assert.equal(sentName("keeper one.wav"), "keeper one.wav");
  assert.equal(sentName("C:\\voices\\mine\\keeper.wav"), "keeper.wav");
  assert.equal(sentName("voices/keeper.wav"), "keeper.wav");
  assert.equal(sentName("kee\u0000per\u202e\n.wav"), "keeper.wav");
  const long = sentName(`${"a".repeat(300)}.flac`);
  assert.equal(bytes(long), NAME_MAX);
  assert.ok(long.endsWith("a.flac"));
  const wide = sentName(`${"é".repeat(200)}.ogg`);
  assert.ok(bytes(wide) <= NAME_MAX && wide.endsWith("é.ogg"));
  assert.ok(bytes(sentName("x".repeat(400))) <= NAME_MAX);  // no ending at all
  assert.ok(bytes(sentName(`a.${"b".repeat(400)}`)) <= NAME_MAX);  // an ending that is no ending
});
