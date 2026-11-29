// SPDX-License-Identifier: MIT
// mesh.ts: the relief's ground, pure. A height field gathers a map's height tiles into one grid of samples, in metres
// (holes and tiles not come yet are NaN); a patch is the mesh under one image tile, its heights sampled from the field,
// with normals for the light and a hole mark where there is no ground (proposal 0016 §4). One index list serves every
// patch.
import { EXAGGERATION } from "./camera.ts";
import { HEIGHT_SAMPLES, NO_GROUND, type MapDescription } from "./tiles.ts";

export const PATCH = 33;                 // vertices a side of a patch
export const FLOATS_PER_VERTEX = 9;      // position (3), normal (3), uv (2), hole (1)

export class HeightField {
  readonly columns: number;              // samples across
  readonly rows: number;                 // samples down
  readonly metres: [number, number];
  readonly samples: Float32Array;        // metres, NaN for no ground or not come
  private readonly flat: boolean;
  revisionOfTiles = 0;                   // raised whenever a tile comes, so that patches built before it are rebuilt

  constructor(map: MapDescription) {
    const [cols, rows] = map.heights ?? [1, 1];
    this.flat = map.heights === undefined;
    this.columns = cols * (HEIGHT_SAMPLES - 1) + 1;
    this.rows = rows * (HEIGHT_SAMPLES - 1) + 1;
    // A map without heights is flat, and its ground the size of its finest level's pixels, a metre each.
    const finest = map.levels[0] ?? [1, 1];
    this.metres = map.metres ?? [finest[0] * 256, finest[1] * 256];
    this.samples = new Float32Array(this.columns * this.rows).fill(this.flat ? 0 : Number.NaN);
  }

  get hasHeights(): boolean {
    return !this.flat;
  }

  /** Puts a height tile's samples in, decimetres to metres; −32768 is no ground. */
  put(x: number, y: number, tile: Int16Array): void {
    const n = HEIGHT_SAMPLES;
    for (let j = 0; j < n; ++j) {
      const row = (y * (n - 1) + j) * this.columns + x * (n - 1);
      for (let i = 0; i < n; ++i) {
        const s = tile[j * n + i] ?? NO_GROUND;
        this.samples[row + i] = s === NO_GROUND ? Number.NaN : s / 10;
      }
    }
    this.revisionOfTiles += 1;
  }

  /** The height at a fraction of the map, (u, v) in [0, 1], bilinear between samples; NaN where any is missing. */
  at(u: number, v: number): number {
    const fx = Math.min(1, Math.max(0, u)) * (this.columns - 1);
    const fy = Math.min(1, Math.max(0, v)) * (this.rows - 1);
    const x0 = Math.min(this.columns - 2, Math.floor(fx));
    const y0 = Math.min(this.rows - 2, Math.floor(fy));
    if (this.columns < 2 || this.rows < 2) {
      return this.samples[0] ?? Number.NaN;
    }
    const tx = fx - x0;
    const ty = fy - y0;
    const s = (i: number, j: number): number => this.samples[(y0 + j) * this.columns + x0 + i] ?? Number.NaN;
    return (s(0, 0) * (1 - tx) + s(1, 0) * tx) * (1 - ty) + (s(0, 1) * (1 - tx) + s(1, 1) * tx) * ty;
  }

  /** The highest known sample, for the camera's far plane and the boxes it culls. */
  highest(): number {
    let top = 0;
    for (const s of this.samples) {
      if (s > top) top = s;
    }
    return top;
  }
}

/** One index list for every patch: two triangles a cell, counter-clockwise seen from above. */
export function patchIndices(): Uint16Array {
  const cells = PATCH - 1;
  const out = new Uint16Array(cells * cells * 6);
  let k = 0;
  for (let j = 0; j < cells; ++j) {
    for (let i = 0; i < cells; ++i) {
      const a = j * PATCH + i;
      const b = a + 1;
      const c = a + PATCH;
      const d = c + 1;
      out[k++] = a; out[k++] = c; out[k++] = b;
      out[k++] = b; out[k++] = c; out[k++] = d;
    }
  }
  return out;
}

/**
 * The mesh under the image tile (x, y) of a level with `cols` × `rows` tiles: positions in world metres (Y up, the
 * heights exaggerated), normals from the field's slopes, uv across the tile, and a hole mark (1) where the ground is
 * missing, which the fragment shader discards.
 */
export function buildPatch(field: HeightField, cols: number, rows: number, x: number, y: number): Float32Array {
  const out = new Float32Array(PATCH * PATCH * FLOATS_PER_VERTEX);
  const [width, depth] = field.metres;
  const du = 1 / (cols * (PATCH - 1));
  const dv = 1 / (rows * (PATCH - 1));
  const height = (u: number, v: number): number => field.at(u, v) * EXAGGERATION;
  for (let j = 0; j < PATCH; ++j) {
    for (let i = 0; i < PATCH; ++i) {
      const u = (x + i / (PATCH - 1)) / cols;
      const v = (y + j / (PATCH - 1)) / rows;
      const h = height(u, v);
      const hole = Number.isNaN(h);
      // Central differences over one vertex step each way, clamped at the map's edge.
      const hl = height(Math.max(0, u - du), v);
      const hr = height(Math.min(1, u + du), v);
      const hu = height(u, Math.max(0, v - dv));
      const hd = height(u, Math.min(1, v + dv));
      const sx = (Number.isNaN(hr) || Number.isNaN(hl) ? 0 : hr - hl) / (2 * du * width);
      const sz = (Number.isNaN(hd) || Number.isNaN(hu) ? 0 : hd - hu) / (2 * dv * depth);
      const nl = Math.hypot(sx, 1, sz);
      const k = (j * PATCH + i) * FLOATS_PER_VERTEX;
      out[k] = u * width;
      out[k + 1] = hole ? 0 : h;
      out[k + 2] = v * depth;
      out[k + 3] = -sx / nl;
      out[k + 4] = 1 / nl;
      out[k + 5] = -sz / nl;
      out[k + 6] = i / (PATCH - 1);
      out[k + 7] = j / (PATCH - 1);
      out[k + 8] = hole ? 1 : 0;
    }
  }
  return out;
}

/** Whether every sample under an image tile has come or is a hole on purpose: a patch built before then is rebuilt. */
export function heightsReady(field: HeightField, map: MapDescription, cols: number, rows: number, x: number, y: number,
                             come: (hx: number, hy: number) => boolean): boolean {
  if (!field.hasHeights) {
    return true;
  }
  const [hc, hr] = map.heights ?? [1, 1];
  const x0 = Math.floor((x / cols) * hc);
  const x1 = Math.min(hc - 1, Math.ceil(((x + 1) / cols) * hc) - 1);
  const y0 = Math.floor((y / rows) * hr);
  const y1 = Math.min(hr - 1, Math.ceil(((y + 1) / rows) * hr) - 1);
  for (let j = y0; j <= y1; ++j) {
    for (let i = x0; i <= x1; ++i) {
      if (!come(i, j)) return false;
    }
  }
  return true;
}
