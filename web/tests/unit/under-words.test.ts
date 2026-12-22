// SPDX-License-Identifier: MIT
// under-words.test.ts: what a table's row says under its first column, the others in its drawer (D397).
import { test } from "node:test";
import assert from "node:assert/strict";
import { underWords } from "../../src/model/under-words.ts";

const plain = (words: string | null) => words?.replaceAll("\u00a0", " ") ?? null;

test("a row's other words in the columns' order, a time or a number after its label", () => {
  const columns = [{ id: "what", label: "What" }, { id: "when", label: "Play time" }, { id: "lamps", label: "Lamps", numeric: true },
                   { id: "who", label: "Who else" }];
  assert.equal(plain(underWords({ what: "Lit the lamp", when: "41:12", lamps: 3, who: "Orla" }, columns)),
               "Lit the lamp \u00b7 Play time 41:12 \u00b7 Lamps 3 \u00b7 Orla");
  assert.equal(plain(underWords({ what: "Lit", when: "-" }, columns)), "Lit \u00b7 Play time -");
  assert.equal(plain(underWords({ lamps: "0.12 ms" }, columns)), "Lamps 0.12 ms");  // a number's column, words and all
  assert.equal(underWords({ when: "41:12", what: "\u706f" }, columns), "\u706f\u00a0\u00b7 Play\u00a0time\u00a041:12");
});

test("nothing for what the row does not say, and never a hint of it (invariant 2)", () => {
  const columns = [{ id: "what", label: "What" }, { id: "when", label: "When" }, { id: "light", label: "Light", tag: "state" }];
  assert.equal(underWords({ what: "", when: "  " }, columns), null);
  assert.equal(underWords({ what: null, when: true, light: ["x"] }, columns), null);
  assert.equal(underWords({}, []), null);
  assert.equal(plain(underWords({ light: "Low", state: "Kept" }, columns)), "Low Kept");  // a cell's tag after it
  assert.equal(underWords({ x: "?" }, [{ label: "No id" }]), null);
});
