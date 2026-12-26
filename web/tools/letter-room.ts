// SPDX-License-Identifier: MIT
// letter-room.ts: the room two characters need beside each other, added to the browser view's faces (D493). A font
// spaces such pairs itself (its GPOS table's kerning, which a browser applies), but EB Garamond leaves some out: in its
// Regular nothing keeps an f's hook from the sign after it ("f!", "f)"), and in none of its weights from a straight
// apostrophe. In game GraceUI measures the room as it bakes a face (grace-abi's glyph_pairs); here it is added to the
// font, as one more kerning lookup, which works beside those it has.
//
// letter-room.json holds the pairs of printable ASCII and the curly quotes and dashes whose outlines still touch once
// the font's own rules have been applied, by glyph_pairs's rule and distances, in thousandths of the font's height. The
// fonts are pinned by their SHA-256 (cmake/fonts.cmake), so the numbers stay true; a DOM test looks at the drawn letters.
import type { Sfnt } from "./woff2.ts";

export type Room = Readonly<Record<string, Readonly<Record<string, number>>>>;  // first, then second: thousandths

const X_ADVANCE = 0x0004;

// The glyphs a font's character map gives the code points of the basic plane: its Unicode subtable of format 4.
export function glyphsOf(cmap: Uint8Array): (code: number) => number {
  const view = new DataView(cmap.buffer, cmap.byteOffset, cmap.byteLength);
  const count = view.getUint16(2);
  for (let i = 0; i < count; ++i) {
    const platform = view.getUint16(4 + i * 8);
    const at = view.getUint32(4 + i * 8 + 4);
    if ((platform !== 0 && platform !== 3) || view.getUint16(at) !== 4) {
      continue;
    }
    const segments = view.getUint16(at + 6) / 2;
    const ends = at + 14;
    const starts = ends + segments * 2 + 2;
    const deltas = starts + segments * 2;
    const offsets = deltas + segments * 2;
    return (code) => {
      for (let s = 0; s < segments; ++s) {
        if (code > view.getUint16(ends + s * 2)) {
          continue;
        }
        const start = view.getUint16(starts + s * 2);
        if (code < start) {
          return 0;
        }
        const delta = view.getUint16(deltas + s * 2);
        const offset = view.getUint16(offsets + s * 2);
        if (offset === 0) {
          return (code + delta) & 0xffff;
        }
        const glyph = view.getUint16(offsets + s * 2 + offset + (code - start) * 2);
        return glyph === 0 ? 0 : (glyph + delta) & 0xffff;
      }
      return 0;
    };
  }
  throw new Error("no character map of format 4");
}

// 16-bit words in the font's order.
class Words {
  readonly values: number[] = [];
  push(...values: number[]): void {
    for (const value of values) {
      if (!Number.isInteger(value) || value < -0x8000 || value > 0xffff) {
        throw new Error(`no 16-bit word: ${value}`);
      }
      this.values.push(value & 0xffff);
    }
  }
  bytes(): Uint8Array {
    const out = new Uint8Array(this.values.length * 2);
    this.values.forEach((value, i) => {
      out[i * 2] = value >> 8;
      out[i * 2 + 1] = value & 0xff;
    });
    return out;
  }
}

// A lookup of pairs by glyph (GPOS type 2, format 1): `pairs` sorted by first glyph, each one's by second.
function pairLookup(pairs: readonly (readonly [number, readonly (readonly [number, number])[]])[]): Uint8Array {
  const out = new Words();
  out.push(2, 0, 1, 8);  // its type, no flags, one subtable, 8 bytes on
  const header = 10 + pairs.length * 2;
  let next = header + pairs.reduce((sum, [, seconds]) => sum + 2 + seconds.length * 4, 0);
  out.push(1, next, X_ADVANCE, 0, pairs.length);  // format 1, its coverage last, the first glyph's advance alone
  next = header;
  for (const [, seconds] of pairs) {
    out.push(next);
    next += 2 + seconds.length * 4;
  }
  for (const [, seconds] of pairs) {
    out.push(seconds.length);
    for (const [glyph, units] of seconds) {
      out.push(glyph, units);
    }
  }
  out.push(1, pairs.length, ...pairs.map(([glyph]) => glyph));
  return out.bytes();
}

// GPOS with one lookup more, the last, which every kerning feature runs after its own. Its scripts and features stand
// before its lookups, as HarfBuzz's subsetter writes them: the list of lookups grows by one place, the features that
// name the new one are written anew at the end.
export function withLookup(gpos: Uint8Array, lookup: Uint8Array): Uint8Array {
  const old = new DataView(gpos.buffer, gpos.byteOffset, gpos.byteLength);
  const scripts = old.getUint16(4);
  const features = old.getUint16(6);
  const lookups = old.getUint16(8);
  if (old.getUint16(0) !== 1 || old.getUint16(2) !== 0 || scripts >= lookups || features >= lookups) {
    throw new Error("a GPOS table laid out otherwise than HarfBuzz's subsetter does");
  }
  const count = old.getUint16(lookups);
  const listEnd = lookups + 2 + count * 2;
  const tail: Uint8Array[] = [];
  let size = gpos.byteLength + 2;
  const add = (bytes: Uint8Array): number => {
    const at = size;
    tail.push(bytes);
    size += bytes.byteLength;
    return at;
  };
  const lookupAt = add(lookup);
  const written = new Map<number, number>();  // a kerning feature's old place to its new one
  const records: [number, number][] = [];
  const featureCount = old.getUint16(features);
  for (let i = 0; i < featureCount; ++i) {
    const record = features + 2 + i * 6;
    const at = features + old.getUint16(record + 4);
    if (old.getUint32(record) !== 0x6b65726e) {  // 'kern'
      continue;
    }
    if (!written.has(at)) {
      const own = old.getUint16(at + 2);
      const words = new Words();
      words.push(0, own + 1);
      for (let k = 0; k < own; ++k) {
        words.push(old.getUint16(at + 4 + k * 2));
      }
      words.push(count);
      written.set(at, add(words.bytes()));
    }
    records.push([record + 4, written.get(at)! - features]);
  }
  if (records.length === 0) {
    throw new Error("a GPOS table without kerning");
  }
  const out = new Uint8Array(size);
  out.set(gpos.subarray(0, listEnd));
  out.set(gpos.subarray(listEnd), listEnd + 2);
  let at = gpos.byteLength + 2;
  for (const bytes of tail) {
    out.set(bytes, at);
    at += bytes.byteLength;
  }
  const view = new DataView(out.buffer);
  const word = (where: number, value: number) => {
    if (value > 0xffff) {
      throw new Error("a GPOS table too large for one lookup more");
    }
    view.setUint16(where, value);
  };
  word(lookups, count + 1);
  for (let i = 0; i < count; ++i) {
    word(lookups + 2 + i * 2, old.getUint16(lookups + 2 + i * 2) + 2);
  }
  word(listEnd, lookupAt - lookups);
  for (const [where, value] of records) {
    word(where, value);
  }
  return out;
}

/** The font with `room` between its pairs; a character it lacks is passed over. */
export function withRoom(font: Sfnt, room: Room): Sfnt {
  const table = (tag: string): Uint8Array => {
    const found = font.tables.find((t) => t.tag === tag);
    if (found === undefined) {
      throw new Error(`no ${tag} table`);
    }
    return found.data;
  };
  const head = table("head");
  const units = new DataView(head.buffer, head.byteOffset, head.byteLength).getUint16(18);
  const glyph = glyphsOf(table("cmap"));
  const pairs: [number, [number, number][]][] = [];
  for (const [first, seconds] of Object.entries(room)) {
    const from = glyph(first.codePointAt(0)!);
    const to = Object.entries(seconds)
      .map(([second, thousandths]): [number, number] =>
        [glyph(second.codePointAt(0)!), Math.round((thousandths * units) / 1000)])
      .filter(([second]) => second !== 0)
      .sort((a, b) => a[0] - b[0]);
    if (from !== 0 && to.length !== 0) {
      pairs.push([from, to]);
    }
  }
  pairs.sort((a, b) => a[0] - b[0]);
  if (pairs.length === 0) {
    return font;
  }
  const gpos = withLookup(table("GPOS"), pairLookup(pairs));
  return { flavor: font.flavor, tables: font.tables.map((t) => (t.tag === "GPOS" ? { tag: t.tag, data: gpos } : t)) };
}
