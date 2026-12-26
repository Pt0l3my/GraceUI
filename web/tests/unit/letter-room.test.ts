// SPDX-License-Identifier: MIT
// The room between characters added to the browser view's faces (D493): a kerning lookup beside a font's own, on an
// invented GPOS table, and the committed numbers' shape. What a browser draws with it is the DOM tests'.
import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import { FACES } from "../../src/faces.ts";
import { glyphsOf, withLookup, withRoom, type Room } from "../../tools/letter-room.ts";

const words = (...values: number[]): Uint8Array =>
  Uint8Array.from(values.flatMap((value) => [(value >> 8) & 0xff, value & 0xff]));
const KERN = [0x6b65, 0x726e];
const MARK = [0x6d61, 0x726b];

// A GPOS table: a script list of one word, features kern, kern (sharing one table) and mark, and two lookups.
function gpos(): Uint8Array {
  return words(
    1, 0, 10, 12, 44,                                       // the header: scripts at 10, features at 12, lookups at 44
    0,                                                      // 10: no scripts
    3, ...KERN, 20, ...KERN, 20, ...MARK, 26,               // 12: the features' records
    0, 1, 0,                                                // 32: kern's one lookup, the first
    0, 1, 1,                                                // 38: mark's, the second
    2, 6, 12,                                               // 44: two lookups, at 50 and at 56
    2, 0, 0,                                                // 50
    4, 0, 0,                                                // 56
  );
}

function at(table: Uint8Array, offset: number): number {
  return (table[offset]! << 8) | table[offset + 1]!;
}

// A character map of one format 4 subtable: A to C by delta, f by its glyph array.
function cmap(): Uint8Array {
  return words(
    0, 1, 3, 1, 0, 12,
    4, 42, 0, 6, 0, 0, 0,
    0x43, 0x66, 0xffff, 0,
    0x41, 0x66, 0xffff,
    (5 - 0x41) & 0xffff, 0, 1,
    0, 4, 0,
    9,
  );
}

function head(unitsPerEm: number): Uint8Array {
  const table = new Uint8Array(54);
  table[18] = unitsPerEm >> 8;
  table[19] = unitsPerEm & 0xff;
  return table;
}

test("a lookup more: the font's own stay as they were, and every kerning feature names it after its own", () => {
  const lookup = words(2, 0, 1, 8, 0xabcd);
  const out = withLookup(gpos(), lookup);
  const lookups = at(out, 8);
  assert.equal(lookups, 44);
  assert.equal(at(out, lookups), 3);
  assert.equal(at(out, lookups + at(out, lookups + 2)), 2);      // the first and the second, two bytes further on
  assert.equal(at(out, lookups + at(out, lookups + 4)), 4);
  const added = lookups + at(out, lookups + 6);
  assert.deepEqual(out.subarray(added, added + lookup.byteLength), lookup);
  const feature = (i: number) => 12 + at(out, 12 + 2 + i * 6 + 4);
  const names = (i: number) => {
    const where = feature(i);
    return Array.from({ length: at(out, where + 2) }, (_, k) => at(out, where + 4 + k * 2));
  };
  assert.deepEqual(names(0), [0, 2]);
  assert.deepEqual(names(1), [0, 2]);
  assert.equal(feature(0), feature(1), "one table still serves both");
  assert.deepEqual(names(2), [1], "a feature that is no kerning is left alone");
});

test("a table laid out otherwise, or without kerning, is refused", () => {
  const late = gpos();
  late.set(words(100), 6);  // its features after its lookups
  assert.throws(() => withLookup(late, words(2)), /laid out otherwise/);
  const none = gpos();
  none.set(words(...MARK), 14);
  none.set(words(...MARK), 20);
  assert.throws(() => withLookup(none, words(2)), /without kerning/);
});

test("the pairs by glyph, in the font's own units; a character it lacks is passed over", () => {
  const glyph = glyphsOf(cmap());
  assert.deepEqual([0x40, 0x41, 0x43, 0x44, 0x66, 0x67].map(glyph), [0, 5, 7, 0, 9, 0]);
  const font = { flavor: 0x10000, tables: [
    { tag: "GPOS", data: gpos() }, { tag: "cmap", data: cmap() }, { tag: "head", data: head(2000) },
  ] };
  const room: Room = { f: { C: 50, A: 20, Z: 90 }, B: { f: 10 }, Z: { A: 5 } };
  const out = withRoom(font, room);
  const table = out.tables.find((t) => t.tag === "GPOS")!.data;
  const lookups = at(table, 8);
  const lookup = lookups + at(table, lookups + 6);
  assert.deepEqual([at(table, lookup), at(table, lookup + 4), at(table, lookup + 6)], [2, 1, 8]);
  const pairs = lookup + 8;
  assert.deepEqual([at(table, pairs), at(table, pairs + 4), at(table, pairs + 6), at(table, pairs + 8)], [1, 4, 0, 2]);
  const coverage = pairs + at(table, pairs + 2);
  assert.deepEqual([0, 2, 4, 6].map((k) => at(table, coverage + k)), [1, 2, 6, 9]);  // B, then f
  const set = (i: number) => {
    const where = pairs + at(table, pairs + 10 + i * 2);
    return Array.from({ length: at(table, where) }, (_, k) => [at(table, where + 2 + k * 4), at(table, where + 4 + k * 4)]);
  };
  assert.deepEqual(set(0), [[9, 20]]);
  assert.deepEqual(set(1), [[5, 40], [7, 100]]);  // by glyph, 20 and 50 thousandths of 2,000 units
  assert.equal(withRoom(font, { Z: { A: 5 } }), font, "nothing to add, nothing changed");
});

test("the committed numbers: of faces the page has, one character and the next, a small part of the height", () => {
  const web = join(dirname(fileURLToPath(import.meta.url)), "..", "..");
  const rooms = JSON.parse(readFileSync(join(web, "tools", "letter-room.json"), "utf8")) as Record<string, Room>;
  const files = new Set(FACES.map((face) => face.file));
  for (const [file, room] of Object.entries(rooms)) {
    assert.ok(files.has(file), file);
    for (const [first, seconds] of Object.entries(room)) {
      assert.equal([...first].length, 1);
      for (const [second, thousandths] of Object.entries(seconds)) {
        assert.equal([...second].length, 1);
        assert.ok(Number.isInteger(thousandths) && thousandths > 0 && thousandths < 300, `${file} ${first}${second}`);
      }
    }
  }
  assert.ok(rooms["EBGaramond-Regular.ttf"]!["f"]!["!"]! > 0);
});
