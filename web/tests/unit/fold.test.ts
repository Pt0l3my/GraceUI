// SPDX-License-Identifier: MIT
// Words as a search compares them (D505): fixtures/fold-cases.json, which grace-view's fold tests run too, so that both
// views find the same.
import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { foundChoices } from "../../src/model/choices.ts";
import { fold, plain, typedWords } from "../../src/model/fold.ts";
import { search } from "../../src/model/search.ts";
import { ROOT, builtinSpaces } from "../support/fixtures.ts";

interface Cases { letters: Record<string, string>; words: [string, string][]; typed: [string, string[]][] }

const shared = JSON.parse(readFileSync(join(ROOT, "fixtures", "fold-cases.json"), "utf8")) as Cases;

test("every letter of Latin-1 and Latin Extended-A folds to its plain form", () => {
  let letters = 0;
  for (const [to, all] of Object.entries(shared.letters)) {
    assert.equal(fold(to), to);
    for (const letter of all) {
      assert.equal(fold(letter), to, letter);
      ++letters;
    }
  }
  assert.equal(letters, 190);
});

test("whole words fold as the game's do, and a word folded once is folded", () => {
  for (const [words, to] of shared.words) {
    assert.equal(fold(words), to);
    assert.equal(fold(to), to);
  }
});

test("what is typed is looked for word by word, as in the game (D537)", () => {
  for (const [typed, words] of shared.typed) {
    assert.deepEqual(typedWords(typed), words, JSON.stringify(typed));
    assert.deepEqual(typedWords(typed, plain), words, JSON.stringify(typed));
  }
  const choices = [{ value: "a", label: "Harbour mouth", note: "north end" }, { value: "b", label: "Old crane", note: "" }];
  assert.deepEqual(foundChoices(choices, "north harb").map((c) => c.value), ["a"]);
  assert.deepEqual(foundChoices(choices, "old north"), []);
  assert.equal(foundChoices(choices, "  ").length, 2);
});

test("the browser's own searches have every other script's small letters too", () => {
  assert.equal(plain("ΩMEGA Имя Kestré"), "ωmega имя kestre");
  for (const [words] of shared.words) {
    assert.equal(plain(words), fold(words).toLowerCase(), words);  // what the game finds is found here too
  }
});

test("a page or a setting is found without its accent, and with one it has not", () => {
  const demo = builtinSpaces().map((s) => ({
    id: s.pages.space, name: s.pages.name, settings: s.settings.settings,
    pages: { ...s.pages, pages: s.pages.pages.map((p) => (p.id === "demo.keepers" ? { ...p, name: "Kéepers’ hall" } : p)) },
  }));
  for (const query of ["keepers' hall", "KÉEPERS’", "kèepers"]) {
    assert.equal(search(demo, query)[0]?.page, "demo.keepers", query);
  }
  assert.ok(search(demo, "brightnéss").some((r) => r.key === "lantern.brightness"));
});

test("the window to choose from finds as the lists do", () => {
  const all = [{ value: "a", label: "Vérre", note: "of the ísle" }, { value: "b", label: "Amber", note: "" }];
  assert.deepEqual(foundChoices(all, "verre").map((c) => c.value), ["a"]);
  assert.deepEqual(foundChoices(all, "ISLE").map((c) => c.value), ["a"]);
  assert.deepEqual(foundChoices(all, "ämber").map((c) => c.value), ["b"]);
});
