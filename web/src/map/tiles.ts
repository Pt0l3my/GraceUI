// SPDX-License-Identifier: MIT
// tiles.ts: a map's tiles as the browser view asks for them (proposal 0016): a map's description from page data, the
// two raw formats, the route's address, and a loader that keeps a few requests in flight, nearest first, and asks again
// after a 503. A tile is the space's answer, masked by it (D90): "none" draws nothing, and nothing is kept on disk (the
// server sends no-store; the loader keeps tiles in memory only, for one revision).

import type { MapInfo } from "../protocol.ts";

/** A map, as a space declares it in its page data (protocol 1.24's `maps`, D296). */
export type MapDescription = MapInfo;

export const TILE_PX = 256;
export const IMAGE_BYTES = TILE_PX * TILE_PX * 4;
export const HEIGHT_SAMPLES = 65;
export const HEIGHT_BYTES = HEIGHT_SAMPLES * HEIGHT_SAMPLES * 2;
export const NOT_SHOWN = -32768;  // outside the pieces the player holds: never drawn (D297)
export const NO_GROUND = -32767;  // no ground read (water): drawn level with the ground around it

export type TileKind = "image" | "height";

export interface TileKey {
  kind: TileKind;
  level: number;  // 0 for a height tile
  x: number;
  y: number;
}

export function keyText(k: TileKey): string {
  return `${k.kind}/${k.level}/${k.x}/${k.y}`;
}

/** The route's address for a tile (proposal 0016 §6). */
export function tileUrl(space: string, map: string, rev: number, k: TileKey): string {
  return `/tiles/${encodeURIComponent(space)}/${encodeURIComponent(map)}/${k.kind}/${rev}/${k.level}/${k.x}/${k.y}`;
}

/** An image level's grid, [columns, rows]. */
export function levelGrid(map: MapDescription, level: number): [number, number] | undefined {
  const l = map.levels[level];
  return l === undefined ? undefined : [l.tiles[0] ?? 1, l.tiles[1] ?? 1];
}

/** A height level's grid (D296): level k is ceil(level 0's / 2^k) a side. */
export function heightGrid(map: MapDescription, level: number): [number, number] | undefined {
  const h = map.heights;
  if (h === undefined || level < 0 || level >= h.levels) return undefined;
  const step = 2 ** level;
  return [Math.ceil((h.tiles[0] ?? 1) / step), Math.ceil((h.tiles[1] ?? 1) / step)];
}

/** Whether a key is inside the map as declared: a level it has, and x and y inside that level's grid. */
export function inMap(map: MapDescription, k: TileKey): boolean {
  const grid = k.kind === "image" ? levelGrid(map, k.level) : heightGrid(map, k.level);
  return grid !== undefined && Number.isInteger(k.x) && Number.isInteger(k.y) && k.x >= 0 && k.y >= 0 &&
    k.x < grid[0] && k.y < grid[1];
}

/** The ground level 0's whole grid covers, in metres: the map's own, or a metre a pixel. */
export function mapMetres(map: MapDescription): [number, number] {
  const g = levelGrid(map, 0) ?? [1, 1];
  return [map.metres?.[0] ?? g[0] * TILE_PX, map.metres?.[1] ?? g[1] * TILE_PX];
}

/** The part of the map an image tile covers (D296), as fractions of level 0's grid, clipped to it, and how much of the
 * tile's own uv that is; null for a tile wholly past level 0's grid (margin). */
export function imageExtent(map: MapDescription, level: number, x: number, y: number):
  { u0: number; v0: number; u1: number; v1: number; uMax: number; vMax: number } | null {
  const g0 = levelGrid(map, 0);
  const l = map.levels[level];
  if (g0 === undefined || l === undefined || !(l.scale > 0)) return null;
  const across = TILE_PX / l.scale;  // level 0's pixels one tile covers
  const u0 = (x * across) / (g0[0] * TILE_PX);
  const v0 = (y * across) / (g0[1] * TILE_PX);
  const u1 = ((x + 1) * across) / (g0[0] * TILE_PX);
  const v1 = ((y + 1) * across) / (g0[1] * TILE_PX);
  if (u0 >= 1 || v0 >= 1) return null;
  return { u0, v0, u1: Math.min(1, u1), v1: Math.min(1, v1),
    uMax: (Math.min(1, u1) - u0) / (u1 - u0), vMax: (Math.min(1, v1) - v0) / (v1 - v0) };
}

/** A height tile's samples from its bytes (little-endian int16, the top row first), or null for any other length. */
export function decodeHeights(bytes: ArrayBuffer): Int16Array | null {
  if (bytes.byteLength !== HEIGHT_BYTES) {
    return null;
  }
  const view = new DataView(bytes);
  const out = new Int16Array(HEIGHT_SAMPLES * HEIGHT_SAMPLES);
  for (let i = 0; i < out.length; ++i) {
    out[i] = view.getInt16(i * 2, true);
  }
  return out;
}

/** An image tile's pixels from its bytes, or null for any other length. */
export function decodeImage(bytes: ArrayBuffer): Uint8Array | null {
  return bytes.byteLength === IMAGE_BYTES ? new Uint8Array(bytes) : null;
}

/** What a tile's request came to: its samples or pixels, "none", or nothing yet. */
export type Tile = { kind: "height"; samples: Int16Array } | { kind: "image"; pixels: Uint8Array } | { kind: "none" };

/** How a loader reaches the route: fetch in the page, a fake in the tests. */
export type Fetcher = (url: string) => Promise<{ status: number; body: ArrayBuffer }>;

export const fetchTile: Fetcher = async (url) => {
  // A showcase build (D359) is static files with no tile route behind them: every tile is "none", asked of no one, and
  // the map is drawn in GraceUI's own styling.
  if (typeof __GRACEUI_SHOWCASE__ !== "undefined" && __GRACEUI_SHOWCASE__) {  // undefined where Node runs the tests
    return { status: 204, body: new ArrayBuffer(0) };
  }
  const response = await fetch(url, { credentials: "same-origin", cache: "no-store" });
  return { status: response.status, body: response.status === 200 ? await response.arrayBuffer() : new ArrayBuffer(0) };
};

interface Wanted {
  key: TileKey;
  priority: number;  // lower first: the tile's distance from the view's centre
  tries: number;
}

/**
 * Keeps up to `inFlight` requests going, nearest first, for one map at one revision. A 503 asks again after a second,
 * three times at most; a 204, a 404, a wrong length or a failure is "none". A new revision drops what is wanted and
 * ignores what comes back for the old one.
 */
export class TileLoader {
  private wanted = new Map<string, Wanted>();
  private running = new Set<string>();
  private done = new Map<string, Tile>();
  private rev = -1;
  private timers = new Set<ReturnType<typeof setTimeout>>();

  private readonly space: string;
  private readonly map: MapDescription;
  private readonly onTile: (key: TileKey, tile: Tile) => void;
  private readonly fetcher: Fetcher;
  private readonly inFlight: number;

  constructor(space: string, map: MapDescription, onTile: (key: TileKey, tile: Tile) => void,
              fetcher: Fetcher = fetchTile, inFlight = 6) {
    this.space = space;
    this.map = map;
    this.onTile = onTile;
    this.fetcher = fetcher;
    this.inFlight = inFlight;
  }

  /** Moves to a revision: everything wanted or kept for the old one goes. */
  revision(rev: number): void {
    if (rev === this.rev) {
      return;
    }
    this.rev = rev;
    this.wanted.clear();
    this.done.clear();
    this.running.clear();
    for (const t of this.timers) {
      clearTimeout(t);
    }
    this.timers.clear();
  }

  get current(): number {
    return this.rev;
  }

  /** The tile if it has come, for this revision. */
  tile(key: TileKey): Tile | undefined {
    return this.done.get(keyText(key));
  }

  /** Asks for tiles, each with its priority; one already come, asked for or going is left as it is. */
  want(keys: { key: TileKey; priority: number }[]): void {
    if (this.rev < 0) {
      return;
    }
    for (const { key, priority } of keys) {
      if (!inMap(this.map, key)) {
        continue;
      }
      const text = keyText(key);
      if (this.done.has(text) || this.running.has(text)) {
        continue;
      }
      const had = this.wanted.get(text);
      this.wanted.set(text, { key, priority, tries: had?.tries ?? 0 });
    }
    this.pump();
  }

  /** Forgets every wanted tile not yet asked for (the view moved on); what is going keeps going. */
  forgetWanted(): void {
    this.wanted.clear();
  }

  stop(): void {
    this.revision(-1);
  }

  private pump(): void {
    while (this.running.size < this.inFlight && this.wanted.size > 0) {
      let best: [string, Wanted] | undefined;
      for (const entry of this.wanted) {
        if (best === undefined || entry[1].priority < best[1].priority) {
          best = entry;
        }
      }
      if (best === undefined) {
        return;
      }
      const [text, w] = best;
      this.wanted.delete(text);
      this.start(text, w);
    }
  }

  private start(text: string, w: Wanted): void {
    const rev = this.rev;
    this.running.add(text);
    const url = tileUrl(this.space, this.map.id, rev, w.key);
    const finish = (tile: Tile | "again"): void => {
      if (rev !== this.rev) {
        return;  // an old revision's answer
      }
      this.running.delete(text);
      if (tile === "again") {
        if (w.tries < 3) {
          const timer = setTimeout(() => {
            this.timers.delete(timer);
            if (rev === this.rev && !this.done.has(text)) {
              this.wanted.set(text, { ...w, tries: w.tries + 1 });
              this.pump();
            }
          }, 1000);
          this.timers.add(timer);
        } else {
          this.done.set(text, { kind: "none" });
          this.onTile(w.key, { kind: "none" });
        }
      } else {
        this.done.set(text, tile);
        this.onTile(w.key, tile);
      }
      this.pump();
    };
    this.fetcher(url).then((r) => {
      if (r.status === 503) {
        finish("again");
      } else if (r.status !== 200) {
        finish({ kind: "none" });
      } else if (w.key.kind === "height") {
        const samples = decodeHeights(r.body);
        finish(samples === null ? { kind: "none" } : { kind: "height", samples });
      } else {
        const pixels = decodeImage(r.body);
        finish(pixels === null ? { kind: "none" } : { kind: "image", pixels });
      }
    }, () => finish({ kind: "none" }));
  }
}
