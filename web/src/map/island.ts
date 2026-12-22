// SPDX-License-Identifier: MIT
// island.ts: the invented island the map's tests are drawn on (proposal 0016 §8, DESIGN §4.13: "documents, fixtures and
// goldens use invented land"). Its heights come from our own value noise with a fixed seed, in integers alone, so that
// grace-dev's C++ copy of it gives the same samples to the bit. Its image tiles are a parchment look of our own. The east
// quarter is the one map piece not held at revision 0: every tile there answers "none" until the revision is 1 or more,
// as a space masks what the player's own map does not show (D90).
import { HEIGHT_SAMPLES, NOT_SHOWN, TILE_PX, type MapDescription } from "./tiles.ts";

/** The island's map, as a space declares it in its page data (protocol 1.24's `maps`). */
export const ISLAND: MapDescription = {
  id: "isle",
  name: "The isle",
  levels: [{ tiles: [16, 16], scale: 1 }, { tiles: [8, 8], scale: 0.5 }, { tiles: [4, 4], scale: 0.25 }],
  heights: { tiles: [8, 8], levels: 3 },
  metres: [8000, 8000],
  revision: "isle.revision",
};

const SAMPLES_ACROSS = 8 * (HEIGHT_SAMPLES - 1);  // level 0's height samples across the whole map

const SEED = 0x47726163;  // "Grac"
const OCTAVES = [{ shift: 8, weight: 16 }, { shift: 7, weight: 8 }, { shift: 6, weight: 4 }, { shift: 5, weight: 2 },
  { shift: 4, weight: 1 }];
const WEIGHTS = 31;

/** A 32-bit hash of a lattice point (lowbias32 over the coordinates mixed with the seed). */
export function hash32(x: number, y: number, seed: number): number {
  let h = (Math.imul(x, 0x9e3779b1) + Math.imul(y, 0x85ebca77) + seed) >>> 0;
  h ^= h >>> 16;
  h = Math.imul(h, 0x7feb352d) >>> 0;
  h ^= h >>> 15;
  h = Math.imul(h, 0x846ca68b) >>> 0;
  h ^= h >>> 16;
  return h >>> 0;
}

// One octave of value noise at a sample, in Q16 (0 to 65535): the lattice's corners every 2^shift samples, eased by a
// smoothstep in integers. Every product stays below 2^53, so a double holds it exactly, as an int64 does in C++.
function octave(gx: number, gy: number, shift: number, seed: number): number {
  const ix = gx >> shift;
  const iy = gy >> shift;
  const mask = (1 << shift) - 1;
  const ease = (f: number): number => {
    const t = Math.floor((f * 65536) / (1 << shift));
    return Math.floor((t * t * (196608 - 2 * t)) / 4294967296);
  };
  const sx = ease(gx & mask);
  const sy = ease(gy & mask);
  const corner = (cx: number, cy: number): number => hash32(cx, cy, seed) >>> 16;
  const lerp = (a: number, b: number, s: number): number => a + Math.floor(((b - a) * s) / 65536);
  const top = lerp(corner(ix, iy), corner(ix + 1, iy), sx);
  const bottom = lerp(corner(ix, iy + 1), corner(ix + 1, iy + 1), sx);
  return lerp(top, bottom, sy);
}

/** The island's height at a global sample, in decimetres above its datum (the sea), from −2500 to about 8000. */
export function islandSample(gx: number, gy: number): number {
  const width = SAMPLES_ACROSS;
  const height = SAMPLES_ACROSS;
  let sum = 0;
  OCTAVES.forEach((o, i) => {
    sum += octave(gx, gy, o.shift, SEED + i) * o.weight;
  });
  const noise = Math.floor(sum / WEIGHTS);
  // The squared distance from the centre, in Q16 of the half-width: 0 at the centre, 65536 at an edge's middle.
  const dx = 2 * gx - width;
  const dy = 2 * gy - height;
  const d2 = Math.floor((dx * dx * 65536) / (width * width)) + Math.floor((dy * dy * 65536) / (height * height));
  const e = noise - Math.floor((d2 * 3) / 4) - 20000;
  if (e >= 0) {
    // Ridges inland: one octave folded about its middle, rising with the distance from the shore.
    const fold = octave(gx, gy, 6, SEED + 7);
    const ridge = 65535 - Math.abs(2 * fold - 65535);
    const inland = Math.min(e, 12000);
    return Math.floor((e * 9000) / 45535) + Math.floor((ridge * inland) / 65535 / 3);
  }
  return Math.max(-2500, Math.floor(e / 8));
}

/** Whether a fraction of the map, (u, v) in [0, 1), is in the piece not held at revision 0: the east quarter. */
export function hidden(u: number, rev: number): boolean {
  return rev < 1 && u >= 0.75;
}

/** Whether a pixel of an image level lies on the map: inside its round edge. Past it the image is see-through and a tile
 * with none of the map in it is "none", though the heights go on, as a game's tiles do once cut to their map (D402). A
 * level `across` pixels wide; integers alone, each product under 2^53. */
export function onMap(px: number, py: number, across: number): boolean {
  const dx = 2 * px + 1 - across;
  const dy = 2 * py + 1 - across;
  return (dx * dx + dy * dy) * 65536 <= 62000 * across * across;
}

/**
 * A height tile of the island at a level and revision, as a space answers one (D296, D297): 65 × 65 samples, level k's
 * tile covering 2^k × 2^k of level 0's (here sampled, not averaged), a sample in the piece not held "not shown"
 * (−32768); or null for "none", when nothing of the tile is shown.
 */
export function islandHeightTile(level: number, x: number, y: number, rev: number): Int16Array | null {
  const levels = ISLAND.heights?.levels ?? 1;
  const step = 2 ** level;
  const across = Math.ceil(8 / step);
  if (level < 0 || level >= levels || x < 0 || y < 0 || x >= across || y >= across) {
    return null;
  }
  const n = HEIGHT_SAMPLES;
  const out = new Int16Array(n * n);
  let shown = false;
  for (let j = 0; j < n; ++j) {
    for (let i = 0; i < n; ++i) {
      const gx = (x * (n - 1) + i) * step;
      const gy = (y * (n - 1) + j) * step;
      if (gx > SAMPLES_ACROSS || gy > SAMPLES_ACROSS || hidden(gx / SAMPLES_ACROSS, rev)) {
        out[j * n + i] = NOT_SHOWN;
        continue;
      }
      // The sea's surface is the datum: what lies under it is drawn flat.
      out[j * n + i] = Math.max(0, islandSample(gx, gy));
      shown = true;
    }
  }
  return shown ? out : null;
}

// The parchment's colours: a fixture's own, not tokens (the relief's styling is the tokens').
const PARCHMENT = { sea: [74, 96, 108], shallow: [104, 128, 134], sand: [214, 199, 160], land: [196, 178, 138],
  hill: [158, 136, 98], ink: [60, 48, 34] } as const;

/** An image tile of the island at a level and revision: 256 × 256 RGBA8, see-through past the map's edge, or null for
 * "none", when none of the map is in it. */
export function islandImageTile(level: number, x: number, y: number, rev: number): Uint8Array | null {
  const grid = ISLAND.levels[level];
  if (grid === undefined) {
    return null;
  }
  const cols = grid.tiles[0] ?? 1;
  const rows = grid.tiles[1] ?? 1;
  if (x < 0 || y < 0 || x >= cols || y >= rows || hidden(x / cols, rev)) {
    return null;
  }
  const sw = SAMPLES_ACROSS;
  const sh = SAMPLES_ACROSS;
  const out = new Uint8Array(TILE_PX * TILE_PX * 4);
  let shown = false;
  for (let py = 0; py < TILE_PX; ++py) {
    for (let px = 0; px < TILE_PX; ++px) {
      if (!onMap(x * TILE_PX + px, y * TILE_PX + py, cols * TILE_PX)) {
        continue;
      }
      shown = true;
      const u = (x + (px + 0.5) / TILE_PX) / cols;
      const v = (y + (py + 0.5) / TILE_PX) / rows;
      const h = islandSample(Math.min(sw, Math.round(u * sw)), Math.min(sh, Math.round(v * sh)));
      const colour = h < -300 ? PARCHMENT.sea : h < 0 ? PARCHMENT.shallow : h < 60 ? PARCHMENT.sand
        : h < 2500 ? PARCHMENT.land : PARCHMENT.hill;
      // The coast inked: a pixel of land beside the sea.
      const east = islandSample(Math.min(sw, Math.round(u * sw) + 1), Math.min(sh, Math.round(v * sh)));
      const coast = (h >= 0) !== (east >= 0);
      const c = coast ? PARCHMENT.ink : colour;
      const k = (py * TILE_PX + px) * 4;
      out[k] = c[0];
      out[k + 1] = c[1];
      out[k + 2] = c[2];
      out[k + 3] = 255;
    }
  }
  return shown ? out : null;
}

