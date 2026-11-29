// SPDX-License-Identifier: MIT
// mesh.ts: the relief's ground, pure. A height field gathers one height level's tiles into one grid of samples in metres
// (D296, D297): NaN where the space showed none or nothing has come, and a sample with no ground read filled within its
// tile from the ground around it, so that a lake is drawn level with its shores rather than as a hole. A patch is the
// mesh under one part of the map, its heights sampled from a field, with normals for the light and a hole mark where
// there is no ground. One index list serves every patch.
import { EXAGGERATION } from "./camera.ts";
import { HEIGHT_SAMPLES, NOT_SHOWN, NO_GROUND, heightGrid, mapMetres, type MapDescription } from "./tiles.ts";

export const PATCH = 33;                 // vertices a side of a patch
export const FLOATS_PER_VERTEX = 9;      // position (3), normal (3), uv (2), hole (1)

/** A part of the map, as fractions of level 0's grid, and how much of its texture's uv it takes. */
export interface Extent {
  u0: number;
  v0: number;
  u1: number;
  v1: number;
  uMax: number;
  vMax: number;
}

/** A height tile's samples in metres: not shown is NaN; no ground is filled from the known samples beside it, a pass
 * at a time, up to 64 passes, and NaN if still out of reach. */
export function fillTile(tile: Int16Array): Float32Array {
  const n = HEIGHT_SAMPLES;
  const out = new Float32Array(n * n);
  let open: number[] = [];
  for (let i = 0; i < n * n; ++i) {
    const s = tile[i] ?? NOT_SHOWN;
    if (s === NOT_SHOWN) {
      out[i] = Number.NaN;
    } else if (s === NO_GROUND) {
      out[i] = Number.NaN;
      open.push(i);
    } else {
      out[i] = s / 10;
    }
  }
  const known = new Uint8Array(n * n);
  for (let i = 0; i < n * n; ++i) {
    known[i] = Number.isNaN(out[i] ?? Number.NaN) ? 0 : 1;
  }
  for (let pass = 0; pass < 64 && open.length > 0; ++pass) {
    const filled: [number, number][] = [];
    const still: number[] = [];
    for (const i of open) {
      const x = i % n;
      const y = (i - x) / n;
      let sum = 0;
      let count = 0;
      for (const [dx, dy] of [[-1, 0], [1, 0], [0, -1], [0, 1]] as const) {
        const nx = x + dx;
        const ny = y + dy;
        if (nx < 0 || ny < 0 || nx >= n || ny >= n) continue;
        const j = ny * n + nx;
        if (known[j] === 1) {
          sum += out[j] ?? 0;
          count += 1;
        }
      }
      if (count > 0) {
        filled.push([i, sum / count]);
      } else {
        still.push(i);
      }
    }
    if (filled.length === 0) break;
    for (const [i, h] of filled) {
      out[i] = h;
      known[i] = 1;
    }
    open = still;
  }
  return out;
}

export class HeightField {
  readonly level: number;
  readonly columns: number;              // samples across
  readonly rows: number;                 // samples down
  readonly span: [number, number];       // the fraction of level 0's grid this level's grid covers (1 or more)
  readonly metres: [number, number];     // the ground level 0's grid covers
  readonly samples: Float32Array;        // metres, NaN for not shown or not come
  readonly flat: boolean;
  private readonly come = new Set<string>();
  revisionOfTiles = 0;                   // raised whenever a tile comes, so that patches built before it are rebuilt

  constructor(map: MapDescription, level = 0) {
    const grid = heightGrid(map, level);
    this.level = level;
    this.flat = grid === undefined;
    const g = grid ?? [1, 1];
    const step = 2 ** level;
    const h0 = map.heights?.tiles ?? [1, 1];
    this.columns = g[0] * (HEIGHT_SAMPLES - 1) + 1;
    this.rows = g[1] * (HEIGHT_SAMPLES - 1) + 1;
    this.span = this.flat ? [1, 1] : [(g[0] * step) / (h0[0] ?? 1), (g[1] * step) / (h0[1] ?? 1)];
    this.metres = mapMetres(map);
    this.samples = new Float32Array(this.columns * this.rows).fill(this.flat ? 0 : Number.NaN);
  }

  get hasHeights(): boolean {
    return !this.flat;
  }

  /** Whether the tile (x, y) of this level has come, with ground or as "none". */
  hasCome(x: number, y: number): boolean {
    return this.flat || this.come.has(`${x},${y}`);
  }

  /** A tile answered "none": nothing of it is shown, and it counts as come. */
  none(x: number, y: number): void {
    this.come.add(`${x},${y}`);
    this.revisionOfTiles += 1;
  }

  /** Puts a height tile's samples in (D297). */
  put(x: number, y: number, tile: Int16Array): void {
    const n = HEIGHT_SAMPLES;
    const metres = fillTile(tile);
    for (let j = 0; j < n; ++j) {
      const row = (y * (n - 1) + j) * this.columns + x * (n - 1);
      for (let i = 0; i < n; ++i) {
        this.samples[row + i] = metres[j * n + i] ?? Number.NaN;
      }
    }
    this.come.add(`${x},${y}`);
    this.revisionOfTiles += 1;
  }

  /** The height at a fraction of level 0's grid, (u, v) in [0, 1], bilinear between samples; NaN where any is missing. */
  at(u: number, v: number): number {
    if (this.columns < 2 || this.rows < 2) {
      return this.samples[0] ?? Number.NaN;
    }
    const fx = (Math.min(1, Math.max(0, u)) / this.span[0]) * (this.columns - 1);
    const fy = (Math.min(1, Math.max(0, v)) / this.span[1]) * (this.rows - 1);
    const x0 = Math.min(this.columns - 2, Math.floor(fx));
    const y0 = Math.min(this.rows - 2, Math.floor(fy));
    const tx = fx - x0;
    const ty = fy - y0;
    const s = (i: number, j: number): number => this.samples[(y0 + j) * this.columns + x0 + i] ?? Number.NaN;
    return (s(0, 0) * (1 - tx) + s(1, 0) * tx) * (1 - ty) + (s(0, 1) * (1 - tx) + s(1, 1) * tx) * ty;
  }

  /** Whether every tile of this level under a part of the map has come. */
  ready(e: Extent): boolean {
    if (this.flat) return true;
    const gx = (this.columns - 1) / (HEIGHT_SAMPLES - 1);
    const gy = (this.rows - 1) / (HEIGHT_SAMPLES - 1);
    const x0 = Math.floor((e.u0 / this.span[0]) * gx);
    const x1 = Math.min(gx - 1, Math.ceil((e.u1 / this.span[0]) * gx) - 1);
    const y0 = Math.floor((e.v0 / this.span[1]) * gy);
    const y1 = Math.min(gy - 1, Math.ceil((e.v1 / this.span[1]) * gy) - 1);
    for (let y = y0; y <= y1; ++y) {
      for (let x = x0; x <= x1; ++x) {
        if (!this.hasCome(x, y)) return false;
      }
    }
    return true;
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

/** One index list for every patch: two triangles a cell. */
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
 * The mesh under a part of the map: positions in world metres (Y up, the heights exaggerated), normals from the field's
 * slopes, uv across the part's texture, and a hole mark (1) where the ground is missing, which the fragment shader
 * discards.
 */
export function buildPatch(field: HeightField, e: Extent): Float32Array {
  const out = new Float32Array(PATCH * PATCH * FLOATS_PER_VERTEX);
  const [width, depth] = field.metres;
  const du = (e.u1 - e.u0) / (PATCH - 1);
  const dv = (e.v1 - e.v0) / (PATCH - 1);
  const height = (u: number, v: number): number => field.at(u, v) * EXAGGERATION;
  for (let j = 0; j < PATCH; ++j) {
    for (let i = 0; i < PATCH; ++i) {
      const u = e.u0 + i * du;
      const v = e.v0 + j * dv;
      const h = height(u, v);
      const hole = Number.isNaN(h);
      // Central differences over one vertex step each way, clamped at the map's edge.
      const hl = height(Math.max(0, u - du), v);
      const hr = height(Math.min(1, u + du), v);
      const hu = height(u, Math.max(0, v - dv));
      const hd = height(u, Math.min(1, v + dv));
      const sx = (Number.isNaN(hr) || Number.isNaN(hl) ? 0 : hr - hl) / Math.max(1e-9, 2 * du * width);
      const sz = (Number.isNaN(hd) || Number.isNaN(hu) ? 0 : hd - hu) / Math.max(1e-9, 2 * dv * depth);
      const nl = Math.hypot(sx, 1, sz);
      const k = (j * PATCH + i) * FLOATS_PER_VERTEX;
      out[k] = u * width;
      out[k + 1] = hole ? 0 : h;
      out[k + 2] = v * depth;
      out[k + 3] = -sx / nl;
      out[k + 4] = 1 / nl;
      out[k + 5] = -sz / nl;
      out[k + 6] = (i / (PATCH - 1)) * e.uMax;
      out[k + 7] = (j / (PATCH - 1)) * e.vMax;
      out[k + 8] = hole ? 1 : 0;
    }
  }
  return out;
}

/** The part of the map a height tile of a field covers, clipped to level 0's grid; null past it. */
export function heightExtent(field: HeightField, x: number, y: number): Extent | null {
  const gx = (field.columns - 1) / (HEIGHT_SAMPLES - 1);
  const gy = (field.rows - 1) / (HEIGHT_SAMPLES - 1);
  const u0 = (x / gx) * field.span[0];
  const v0 = (y / gy) * field.span[1];
  if (u0 >= 1 || v0 >= 1) return null;
  return { u0, v0, u1: Math.min(1, ((x + 1) / gx) * field.span[0]), v1: Math.min(1, ((y + 1) / gy) * field.span[1]),
    uMax: 1, vMax: 1 };
}
