// SPDX-License-Identifier: MIT
// woff2.ts: a TrueType font written as WOFF2 (W3C WOFF File Format 2.0), for the browser view's faces (D341). Every
// table is stored as it is, with the null transform (glyf and loca at transformation version 3, every other table at
// version 0), each named by its own tag (the arbitrary-tag form, flags 63), and all of them, in the sfnt's tag order
// and without padding, in one Brotli stream in the font mode. Node's own Brotli does the compression; no package is
// needed.
// The glyf transform the format allows would save a little more; the subset faces are well within §8's budget without.
import { brotliCompressSync, constants } from "node:zlib";

export interface SfntTable {
  tag: string;
  data: Uint8Array;
}

export interface Sfnt {
  flavor: number;
  tables: SfntTable[];
}

const round4 = (n: number) => (n + 3) & ~3;

// The tables of a TrueType font (an sfnt with a 'glyf' table; a collection or a CFF font is refused).
export function readSfnt(font: Uint8Array): Sfnt {
  const view = new DataView(font.buffer, font.byteOffset, font.byteLength);
  if (font.byteLength < 12) {
    throw new Error("not a font: too short");
  }
  const flavor = view.getUint32(0);
  if (flavor !== 0x00010000 && flavor !== 0x74727565) {  // 1.0, or 'true'
    throw new Error("not a TrueType font");
  }
  const count = view.getUint16(4);
  if (12 + count * 16 > font.byteLength) {
    throw new Error("not a font: its table directory is cut short");
  }
  const tables: SfntTable[] = [];
  for (let i = 0; i < count; ++i) {
    const at = 12 + i * 16;
    const tag = String.fromCharCode(font[at]!, font[at + 1]!, font[at + 2]!, font[at + 3]!);
    const offset = view.getUint32(at + 8);
    const length = view.getUint32(at + 12);
    if (offset + length > font.byteLength) {
      throw new Error(`not a font: table ${tag} runs past its end`);
    }
    tables.push({ tag, data: font.subarray(offset, offset + length) });
  }
  if (!tables.some((t) => t.tag === "glyf")) {
    throw new Error("not a TrueType font: no glyf table");
  }
  tables.sort((a, b) => (a.tag < b.tag ? -1 : a.tag > b.tag ? 1 : 0));
  return { flavor, tables };
}

// UIntBase128: big-endian groups of seven bits, the high bit set on every byte but the last, no leading zero group.
export function base128(value: number): number[] {
  if (!Number.isInteger(value) || value < 0 || value > 0xffffffff) {
    throw new Error(`no UIntBase128 for ${value}`);
  }
  const out: number[] = [];
  let rest = value;
  do {
    out.unshift(rest % 128);
    rest = Math.floor(rest / 128);
  } while (rest > 0);
  for (let i = 0; i < out.length - 1; ++i) {
    out[i] = out[i]! | 0x80;
  }
  return out;
}

export function writeWoff2(sfnt: Sfnt): Uint8Array {
  const directory: number[] = [];
  for (const table of sfnt.tables) {
    const nullTransform = table.tag === "glyf" || table.tag === "loca" ? 3 : 0;
    directory.push(63 | (nullTransform << 6));
    for (let i = 0; i < 4; ++i) {
      directory.push(table.tag.charCodeAt(i));
    }
    directory.push(...base128(table.data.byteLength));  // no transformLength: no table is transformed
  }
  const stream = new Uint8Array(sfnt.tables.reduce((sum, t) => sum + t.data.byteLength, 0));
  let at = 0;
  for (const table of sfnt.tables) {
    stream.set(table.data, at);
    at += table.data.byteLength;
  }
  const compressed = brotliCompressSync(stream, {
    params: {
      [constants.BROTLI_PARAM_MODE]: constants.BROTLI_MODE_FONT,
      [constants.BROTLI_PARAM_QUALITY]: constants.BROTLI_MAX_QUALITY,
      [constants.BROTLI_PARAM_SIZE_HINT]: stream.byteLength,
    },
  });
  const headerSize = 48;
  const length = round4(headerSize + directory.length + compressed.byteLength);
  const sfntSize = 12 + 16 * sfnt.tables.length + sfnt.tables.reduce((sum, t) => sum + round4(t.data.byteLength), 0);
  const out = new Uint8Array(length);
  const view = new DataView(out.buffer);
  view.setUint32(0, 0x774f4632);  // 'wOF2'
  view.setUint32(4, sfnt.flavor);
  view.setUint32(8, length);
  view.setUint16(12, sfnt.tables.length);
  view.setUint16(14, 0);  // reserved
  view.setUint32(16, sfntSize);  // the decoded font's size, header, directory and padded tables
  view.setUint32(20, compressed.byteLength);
  view.setUint16(24, 1);  // majorVersion and minorVersion: the font's own version is in its head table
  view.setUint16(26, 0);
  // metaOffset, metaLength, metaOrigLength, privOffset, privLength: no metadata, no private data (zeros).
  out.set(directory, headerSize);
  out.set(compressed, headerSize + directory.length);
  return out;
}
