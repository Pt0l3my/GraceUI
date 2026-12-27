// SPDX-License-Identifier: MIT
// The browser view's faces (D341): tools/woff2.ts's WOFF2 read back table by table, its UIntBase128 and its refusals;
// the faces' ranges the same as the in-game atlas's, and every face one that GraceUI's fonts folder holds.
import { test } from "node:test";
import assert from "node:assert/strict";
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import { brotliDecompressSync } from "node:zlib";
import { FACES, RANGES, loadFaces, unicodeRange, woff2Name } from "../../src/faces.ts";
import { missingFaces } from "../../tools/fonts.ts";
import { base128, readSfnt, writeWoff2 } from "../../tools/woff2.ts";

const ROOT = join(dirname(fileURLToPath(import.meta.url)), "..", "..", "..");

// An invented sfnt: its tables of uneven lengths, named in no order, so that padding and sorting are both exercised.
function sfnt(tables: Record<string, number[]>): Uint8Array {
  const tags = Object.keys(tables);
  let size = 12 + 16 * tags.length;
  const offsets = tags.map((tag) => {
    const at = size;
    size += (tables[tag]!.length + 3) & ~3;
    return at;
  });
  const out = new Uint8Array(size);
  const view = new DataView(out.buffer);
  view.setUint32(0, 0x00010000);
  view.setUint16(4, tags.length);
  tags.forEach((tag, i) => {
    for (let c = 0; c < 4; ++c) {
      out[12 + i * 16 + c] = tag.charCodeAt(c);
    }
    view.setUint32(12 + i * 16 + 8, offsets[i]!);
    view.setUint32(12 + i * 16 + 12, tables[tag]!.length);
    out.set(tables[tag]!, offsets[i]!);
  });
  return out;
}

function readBase128(bytes: Uint8Array, at: number): [number, number] {
  let value = 0;
  for (let i = 0; i < 5; ++i) {
    const byte = bytes[at + i]!;
    value = value * 128 + (byte & 0x7f);
    if ((byte & 0x80) === 0) {
      return [value, at + i + 1];
    }
  }
  throw new Error("UIntBase128 over five bytes");
}

test("a font written as WOFF2 reads back table by table, every table null-transformed under its own tag", () => {
  const tables = {
    loca: [0, 0, 0, 4, 0, 0, 0, 9],
    head: Array.from({ length: 54 }, (_, i) => i),
    glyf: Array.from({ length: 9 }, (_, i) => 200 + i),
    cmap: [0, 0, 0, 1, 7],
  };
  const font = sfnt(tables);
  const woff2 = writeWoff2(readSfnt(font));
  const view = new DataView(woff2.buffer, woff2.byteOffset, woff2.byteLength);
  assert.equal(view.getUint32(0), 0x774f4632);  // 'wOF2'
  assert.equal(view.getUint32(4), 0x00010000);
  assert.equal(view.getUint32(8), woff2.byteLength);
  assert.equal(woff2.byteLength % 4, 0);
  assert.equal(view.getUint16(12), 4);
  assert.equal(view.getUint32(16), 12 + 16 * 4 + 8 + 56 + 12 + 8);  // the decoded size, each table padded to four
  let at = 48;
  const read: { tag: string; transform: number; length: number }[] = [];
  for (let i = 0; i < 4; ++i) {
    const flags = woff2[at++]!;
    assert.equal(flags & 0x3f, 63, "every table by its own tag");
    const tag = String.fromCharCode(...woff2.subarray(at, at + 4));
    at += 4;
    const [length, next] = readBase128(woff2, at);
    at = next;
    read.push({ tag, transform: flags >> 6, length });
  }
  assert.deepEqual(read.map((t) => t.tag), ["cmap", "glyf", "head", "loca"]);
  assert.deepEqual(read.map((t) => t.transform), [0, 3, 0, 3]);  // glyf and loca at 3, their null transform
  const stream = brotliDecompressSync(woff2.subarray(at, at + view.getUint32(20)));
  let offset = 0;
  for (const table of read) {
    assert.deepEqual([...stream.subarray(offset, offset + table.length)], tables[table.tag as keyof typeof tables],
                     table.tag);
    offset += table.length;  // no padding between tables in the stream
  }
  assert.equal(offset, stream.byteLength);
});

test("UIntBase128, and what the reader refuses", () => {
  assert.deepEqual(base128(0), [0]);
  assert.deepEqual(base128(127), [127]);
  assert.deepEqual(base128(128), [0x81, 0x00]);
  assert.deepEqual(base128(0xffffffff), [0x8f, 0xff, 0xff, 0xff, 0x7f]);
  assert.throws(() => base128(-1));
  assert.throws(() => readSfnt(new Uint8Array(8)), /too short/);
  const cff = sfnt({ head: [1, 2, 3, 4] });
  new DataView(cff.buffer).setUint32(0, 0x4f54544f);  // 'OTTO'
  assert.throws(() => readSfnt(cff), /not a TrueType font/);
  assert.throws(() => readSfnt(sfnt({ head: [1, 2, 3, 4] })), /no glyf table/);
});

test("the faces keep the in-game atlas's ranges (grace-view's faces.h, kMenuRanges)", () => {
  const atlas = readFileSync(join(ROOT, "src", "grace-view", "include", "grace", "view", "faces.h"), "utf8");
  const ranges = /kMenuRanges\[\]\s*=\s*\{([^}]*)\}/.exec(atlas)?.[1] ?? "";
  const numbers = [...ranges.matchAll(/0x[0-9A-Fa-f]+/g)].map((m) => Number.parseInt(m[0], 16));
  const pairs: number[][] = [];
  for (let i = 0; i + 1 < numbers.length; i += 2) {
    pairs.push([numbers[i]!, numbers[i + 1]!]);
  }
  assert.deepEqual(RANGES.map((r) => [...r]), pairs);
  assert.match(unicodeRange(), /^U\+20-7E, U\+A0-FF, .*U\+FFFD$/);
});

test("every face is one of GraceUI's fonts folder's, made once (cmake/fonts.cmake)", () => {
  const cmake = readFileSync(join(ROOT, "cmake", "fonts.cmake"), "utf8");
  const shipped = new Set<string>();
  for (const m of cmake.matchAll(/bin\/fonts\/([A-Za-z]+(?:-[A-Za-z]+)?)\.ttf/g)) {
    shipped.add(`${m[1]}.ttf`);
  }
  for (const block of cmake.matchAll(/foreach\(weight ([^)]*)\)([\s\S]*?)endforeach\(\)/g)) {
    const family = /bin\/fonts\/([A-Za-z]+)-\$\{weight\}\.ttf/.exec(block[2] ?? "")?.[1];
    for (const weight of (block[1] ?? "").split(/\s+/).filter(Boolean)) {
      if (family) {
        shipped.add(`${family}-${weight}.ttf`);
      }
    }
  }
  for (const face of FACES) {
    assert.ok(shipped.has(face.file), `${face.file} is not in GraceUI's fonts folder`);
  }
  assert.equal(new Set(FACES.map(woff2Name)).size, FACES.length);
});

test("a face the browser turns away, at once or at its load, is left out and the rest still load (D346)", async () => {
  const added: string[] = [];
  const scope = globalThis as unknown as Record<string, unknown>;
  const before = { FontFace: scope.FontFace, document: scope.document };
  let made = 0;
  scope.FontFace = class {
    constructor(family: string) {
      made += 1;
      if (made === 1) {
        throw new SyntaxError("refused at once");
      }
      this.family = family;
    }
    family: string;
    load() { return made === 2 ? Promise.reject(new Error("refused at load")) : Promise.resolve(this); }
  };
  scope.document = { fonts: { add: (face: { family: string }) => { added.push(face.family); } } };
  try {
    const urls = Object.fromEntries(FACES.map((face) => [woff2Name(face), `/fonts/${woff2Name(face)}`]));
    await loadFaces(urls, 50);
    assert.equal(made, FACES.length);
    assert.equal(added.length, FACES.length - 1);  // the one refused at once is never added
  } finally {
    scope.FontFace = before.FontFace;
    scope.document = before.document;
  }
});

test("a folder's missing faces are named: all of a fresh checkout's, an empty file, none once they are made (D517)",
     () => {
  const folder = mkdtempSync(join(tmpdir(), "graceui-faces-"));
  try {
    assert.deepEqual(missingFaces(join(folder, "not-made")), FACES.map(woff2Name));
    for (const face of FACES) {
      writeFileSync(join(folder, woff2Name(face)), "wOF2");
    }
    assert.deepEqual(missingFaces(folder), []);
    writeFileSync(join(folder, woff2Name(FACES[3]!)), "");
    rmSync(join(folder, woff2Name(FACES[7]!)));
    assert.deepEqual(missingFaces(folder), [woff2Name(FACES[3]!), woff2Name(FACES[7]!)]);
  } finally {
    rmSync(folder, { recursive: true, force: true });
  }
});
