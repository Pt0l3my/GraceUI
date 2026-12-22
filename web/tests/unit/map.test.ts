// SPDX-License-Identifier: MIT
// The map's pure parts (proposal 0016, DESIGN §4.13): the invented island, the tiles' formats and loader, the relief's
// camera and its ground.
import { test } from "node:test";
import assert from "node:assert/strict";
import { ISLAND, hash32, hidden, islandHeightTile, islandImageTile, islandSample, onMap } from "../../src/map/island.ts";
import { byAlpha } from "../../src/map/relief.ts";
import { HEIGHT_BYTES, HEIGHT_SAMPLES, IMAGE_BYTES, NOT_SHOWN, NO_GROUND, TileLoader, decodeHeights, decodeImage,
  heightGrid, imageExtent, inMap, mapMetres, tileUrl, type Fetcher, type MapDescription, type Tile,
  type TileKey } from "../../src/map/tiles.ts";
import { PITCH_MAX, clampOrbit, eyeOf, facing, home, levelFor, mayShow, metresPerPixel, pan, project,
  viewProjection } from "../../src/map/camera.ts";
import { FLOATS_PER_VERTEX, HeightField, PATCH, buildPatch, fillTile, heightExtent,
  patchIndices } from "../../src/map/mesh.ts";

test("the island's noise is integers alone: the same samples every time, which grace-dev's copy must match", () => {
  assert.equal(hash32(0, 0, 0), hash32(0, 0, 0));
  assert.notEqual(hash32(1, 0, 0), hash32(0, 1, 0));
  const a = [islandSample(0, 0), islandSample(256, 256), islandSample(100, 300), islandSample(511, 7)];
  const b = [islandSample(0, 0), islandSample(256, 256), islandSample(100, 300), islandSample(511, 7)];
  assert.deepEqual(a, b);
  for (const s of a) {
    assert.ok(Number.isInteger(s));
  }
  // The values grace-dev's C++ copy gives too (tools/grace-dev's island test holds the same).
  const pins = [[0, 0, -2500], [256, 256, 7698], [100, 300, -1115], [511, 7, -2500], [300, 180, 3686], [200, 350, 4392]];
  assert.deepEqual(pins.map(([x, y]) => islandSample(x ?? 0, y ?? 0)), pins.map((p) => p[2]));
  assert.equal(hash32(3, -4, 7), 165468685);
  const checksum = (values: ArrayLike<number>, mask: number): number => {
    let sum = 0;
    for (let i = 0; i < values.length; ++i) sum = (Math.imul(sum, 31) + ((values[i] ?? 0) & mask)) >>> 0;
    return sum;
  };
  assert.equal(checksum(islandImageTile(1, 3, 4, 1) ?? [], 0xff), 1271332864);
  assert.equal(checksum(islandHeightTile(0, 3, 4, 1) ?? [], 0xffff), 2272321755);
  // Land at the middle, sea at the corners.
  assert.ok(islandSample(256, 256) > 0, `the centre stands at ${islandSample(256, 256)}`);
  assert.ok(islandSample(0, 0) < 0);
  assert.ok(islandSample(512, 512) < 0);
});

test("the island's tiles have the formats' sizes; the east quarter is not shown until revision 1", () => {
  const heights = islandHeightTile(0, 2, 3, 0);
  assert.ok(heights !== null);
  assert.equal(heights.length, HEIGHT_SAMPLES * HEIGHT_SAMPLES);
  assert.ok(heights.every((s) => s >= 0));  // the sea drawn flat
  const image = islandImageTile(1, 2, 3, 0);
  assert.ok(image !== null);
  assert.equal(image.length, IMAGE_BYTES);
  assert.equal(hidden(0.8, 0), true);
  assert.equal(hidden(0.8, 1), false);
  assert.equal(islandHeightTile(0, 7, 0, 0), null);
  assert.ok(islandHeightTile(0, 7, 0, 1) !== null);
  // At the piece's edge a tile shows its own part, its samples past the edge not shown.
  const edge = islandHeightTile(0, 5, 3, 0);
  assert.ok(edge !== null);
  assert.equal(edge[HEIGHT_SAMPLES - 1], NOT_SHOWN);
  assert.notEqual(edge[HEIGHT_SAMPLES - 2], NOT_SHOWN);
  // A coarser level: 4 × 4 tiles, each two of level 0's a side.
  assert.ok(islandHeightTile(1, 3, 3, 1) !== null);
  assert.equal(islandHeightTile(1, 4, 0, 1), null);
  assert.equal(islandHeightTile(3, 0, 0, 1), null);  // no fourth level
  assert.equal(islandImageTile(0, 15, 4, 0), null);
  assert.ok(islandImageTile(0, 15, 4, 1) !== null);
  assert.equal(islandImageTile(3, 0, 0, 1), null);   // no such level
  assert.equal(islandHeightTile(0, 8, 0, 1), null);  // outside the grid
  // The map's round edge (D402): a corner's image none, though its heights go on; a tile on the edge see-through past it.
  assert.equal(islandImageTile(0, 0, 0, 1), null);
  assert.ok(islandHeightTile(0, 0, 0, 1) !== null);
  const cut = islandImageTile(2, 0, 0, 1);
  assert.ok(cut !== null);
  assert.deepEqual([cut[3], cut[(255 * 256 + 255) * 4 + 3]], [0, 255]);
  assert.ok(onMap(512, 512, 1024) && !onMap(0, 0, 1024) && !onMap(1023, 512, 1024) && onMap(1000, 512, 1024));
  // Neighbouring tiles share their edge samples: no seam.
  const left = islandHeightTile(0, 2, 3, 1);
  const right = islandHeightTile(0, 3, 3, 1);
  assert.ok(left !== null && right !== null);
  for (let j = 0; j < HEIGHT_SAMPLES; ++j) {
    assert.equal(left[j * HEIGHT_SAMPLES + HEIGHT_SAMPLES - 1], right[j * HEIGHT_SAMPLES]);
  }
});

test("an image's colours are weighted by its alpha, so that nothing past the map's edge bleeds in (D402)", () => {
  const opaque = new Uint8Array([200, 150, 100, 255, 1, 2, 3, 255]);
  assert.equal(byAlpha(opaque), opaque);  // no copy of a tile that is map throughout
  const cut = new Uint8Array([200, 150, 100, 255, 0, 255, 0, 0, 200, 150, 100, 128]);
  assert.deepEqual([...byAlpha(cut)], [200, 150, 100, 255, 0, 0, 0, 0, 100, 75, 50, 128]);
  assert.equal(cut[5], 255);  // the tile itself as it came
});

test("a tile's address and bounds follow the map's declaration; a wrong length is 'none'", () => {
  assert.equal(tileUrl("demo", "isle", 3, { kind: "image", level: 2, x: 1, y: 0 }), "/tiles/demo/isle/image/3/2/1/0");
  assert.equal(inMap(ISLAND, { kind: "image", level: 0, x: 15, y: 15 }), true);
  assert.equal(inMap(ISLAND, { kind: "image", level: 0, x: 16, y: 0 }), false);
  assert.equal(inMap(ISLAND, { kind: "image", level: 3, x: 0, y: 0 }), false);
  assert.equal(inMap(ISLAND, { kind: "height", level: 0, x: 7, y: 7 }), true);
  assert.equal(inMap(ISLAND, { kind: "height", level: 1, x: 3, y: 3 }), true);
  assert.equal(inMap(ISLAND, { kind: "height", level: 1, x: 4, y: 0 }), false);
  assert.equal(inMap(ISLAND, { kind: "height", level: 3, x: 0, y: 0 }), false);
  assert.equal(inMap({ ...ISLAND, heights: undefined }, { kind: "height", level: 0, x: 0, y: 0 }), false);
  assert.equal(decodeHeights(new ArrayBuffer(HEIGHT_BYTES - 2)), null);
  assert.equal(decodeImage(new ArrayBuffer(IMAGE_BYTES + 4)), null);
  const bytes = new ArrayBuffer(HEIGHT_BYTES);
  new DataView(bytes).setInt16(0, -1234, true);
  new DataView(bytes).setInt16(2, NO_GROUND, true);
  const samples = decodeHeights(bytes);
  assert.ok(samples !== null);
  assert.equal(samples[0], -1234);
  assert.equal(samples[1], NO_GROUND);
});

const settle = (): Promise<void> => new Promise((done) => setTimeout(done, 0));

test("the loader keeps six requests going, nearest first; a new revision drops the old one's answers", async () => {
  const asked: string[] = [];
  const pending: { url: string; answer: (status: number) => void }[] = [];
  const fetcher: Fetcher = (url) => new Promise((resolve) => {
    asked.push(url);
    pending.push({ url, answer: (status) => resolve({ status, body: new ArrayBuffer(status === 200 ? HEIGHT_BYTES : 0) }) });
  });
  const got: [TileKey, Tile][] = [];
  const loader = new TileLoader("demo", ISLAND, (k, t) => got.push([k, t]), fetcher);
  loader.want([{ key: { kind: "height", level: 0, x: 0, y: 0 }, priority: 1 }]);
  assert.equal(asked.length, 0);  // no revision yet: nothing is asked
  loader.revision(0);
  const keys = Array.from({ length: 8 }, (_, i) => ({ key: { kind: "height" as const, level: 0, x: i, y: 0 }, priority: 8 - i }));
  loader.want(keys);
  assert.equal(asked.length, 6);
  assert.equal(asked[0], "/tiles/demo/isle/height/0/0/7/0");  // priority 1, the nearest
  pending[0]?.answer(200);
  await settle();
  assert.equal(asked.length, 7);
  assert.equal(got.length, 1);
  assert.equal(got[0]?.[1].kind, "height");
  // A new revision: what comes back for revision 0 is dropped.
  loader.revision(1);
  pending[1]?.answer(200);
  await settle();
  assert.equal(got.length, 1);
  loader.want([{ key: { kind: "image", level: 2, x: 0, y: 0 }, priority: 0 }]);
  assert.equal(asked.at(-1), "/tiles/demo/isle/image/1/2/0/0");
  pending.at(-1)?.answer(204);
  await settle();
  assert.equal(got.at(-1)?.[1].kind, "none");
  assert.equal(loader.tile({ kind: "image", level: 2, x: 0, y: 0 })?.kind, "none");
  // Outside the map: never asked.
  const before = asked.length;
  loader.want([{ key: { kind: "image", level: 2, x: 9, y: 0 }, priority: 0 }]);
  assert.equal(asked.length, before);
  loader.stop();
});

test("a 503 asks again after a second, three times at most, then 'none'", async (t) => {
  t.mock.timers.enable({ apis: ["setTimeout"] });
  let asked = 0;
  const fetcher: Fetcher = () => {
    asked += 1;
    return Promise.resolve({ status: 503, body: new ArrayBuffer(0) });
  };
  const got: Tile[] = [];
  const loader = new TileLoader("demo", ISLAND, (_, tile) => got.push(tile), fetcher);
  loader.revision(0);
  loader.want([{ key: { kind: "height", level: 0, x: 1, y: 1 }, priority: 0 }]);
  for (let i = 0; i < 4; ++i) {
    await Promise.resolve();
    await Promise.resolve();
    t.mock.timers.tick(1000);
  }
  await Promise.resolve();
  assert.equal(asked, 4);
  assert.deepEqual(got, [{ kind: "none" }]);
});

test("the camera opens on the whole land from above, north up, and keeps to the map", () => {
  const o = home(8000, 8000, 16 / 9);
  assert.equal(o.pitch, 0);
  assert.equal(o.yaw, 0);
  const m = viewProjection(o, 0, 16 / 9, 8000);
  // Every corner of the land is on screen, and the north edge is at the top.
  for (const [x, z] of [[0, 0], [8000, 0], [0, 8000], [8000, 8000]] as const) {
    const p = project(m, [x, 0, z]);
    assert.ok(Math.abs(p.x) <= 1 && Math.abs(p.y) <= 1, `${x}, ${z}: ${p.x}, ${p.y}`);
  }
  assert.ok(project(m, [4000, 0, 0]).y > project(m, [4000, 0, 8000]).y);
  const c = clampOrbit({ x: -5, z: 9000, distance: 1e9, yaw: -Math.PI / 2, pitch: 2 }, 8000, 8000);
  assert.equal(c.x, 0);
  assert.equal(c.z, 8000);
  assert.equal(c.pitch, PITCH_MAX);
  assert.ok(Math.abs(c.yaw - (3 * Math.PI) / 2) < 1e-9);
  assert.ok(c.distance < 1e6);
  // Tilted, the eye stands south of the target, above it, and looks north.
  const tilted = eyeOf({ x: 100, z: 100, distance: 50, yaw: 0, pitch: Math.PI / 4 }, 10);
  assert.ok(tilted.eye[2] > 100 && tilted.eye[1] > 10);
  assert.equal(facing(0), "north");
  assert.equal(facing(Math.PI / 2), "east");
  assert.equal(facing(-Math.PI / 4), "north-west");
});

test("panning goes the way the screen shows; the level follows the zoom; boxes off screen are culled", () => {
  const o = { x: 1000, z: 1000, distance: 100, yaw: 0, pitch: 0 };
  assert.ok(pan(o, 1, 0).x > 1000);   // right is east at yaw 0
  assert.ok(pan(o, 0, 1).z < 1000);   // ahead is north
  const east = { ...o, yaw: Math.PI / 2 };
  assert.ok(pan(east, 0, 1).x > 1000);  // facing east, ahead is east
  // Far out, the coarsest level; close in, the finest.
  const grids = ISLAND.levels.map((l) => [l.tiles[0] ?? 1, l.tiles[1] ?? 1] as [number, number]);
  assert.equal(levelFor(grids, 8000, metresPerPixel(home(8000, 8000, 1), 800)), 2);
  assert.equal(levelFor(grids, 8000, metresPerPixel({ ...o, distance: 300 }, 800)), 0);
  const m = viewProjection(o, 0, 1, 8000);
  assert.equal(mayShow(m, [990, 0, 990], [1010, 10, 1010]), true);
  assert.equal(mayShow(m, [6000, 0, 6000], [7000, 10, 7000]), false);
});

test("the game's levels: each covers level 0's grid by its own scale, from the top-left corner (D296)", () => {
  // EldenNet's sheet as it declares it: 41, 31 and 9 tiles a side, at 1, 0.74857 and 0.19875 (its WHY§76).
  const sheet: MapDescription = { id: "sheet", revision: "sheet.revision", metres: [10496, 10496],
    levels: [{ tiles: [41, 41], scale: 1 }, { tiles: [31, 31], scale: 0.74857 }, { tiles: [9, 9], scale: 0.19875 }],
    heights: { tiles: [41, 41], levels: 4 } };
  assert.deepEqual(mapMetres(sheet), [10496, 10496]);
  const first = imageExtent(sheet, 2, 0, 0);
  assert.ok(first !== null);
  assert.ok(Math.abs(first.u1 - 256 / 0.19875 / 10496) < 1e-12);  // a level-2 tile covers 1288 px of level 0's
  const last = imageExtent(sheet, 2, 8, 8);
  assert.ok(last !== null);
  assert.equal(last.u1, 1);                           // clipped at level 0's edge: the rest is margin
  // Level 2 is 10,496 × 0.19875 = 2,086 px of the game's: its last tile holds 38 of them, the rest margin.
  assert.ok(Math.abs(last.uMax - (10496 * 0.19875 - 8 * 256) / 256) < 1e-9);
  const lastOf1 = imageExtent(sheet, 1, 30, 0);  // level 1's 7,857 px: its last tile 177 of them
  assert.equal(lastOf1?.u1, 1);
  assert.ok(Math.abs((lastOf1?.uMax ?? 0) - (10496 * 0.74857 - 30 * 256) / 256) < 1e-9);
  assert.deepEqual(heightGrid(sheet, 0), [41, 41]);
  assert.deepEqual(heightGrid(sheet, 2), [11, 11]);   // ceil(41 / 4)
  assert.deepEqual(heightGrid(sheet, 3), [6, 6]);
  assert.equal(heightGrid(sheet, 4), undefined);
});

test("no ground is filled from the ground around it; not shown stays a hole (D297)", () => {
  const n = HEIGHT_SAMPLES;
  const tile = new Int16Array(n * n).fill(1000);      // 100 m
  for (let y = 20; y < 30; ++y) {
    for (let x = 20; x < 30; ++x) tile[y * n + x] = NO_GROUND;  // a lake
  }
  tile[0] = NOT_SHOWN;
  const metres = fillTile(tile);
  assert.equal(metres[25 * n + 25], 100);             // level with its shores
  assert.ok(Number.isNaN(metres[0] ?? 0));
  const alone = new Int16Array(n * n).fill(NO_GROUND);  // nothing known: out of reach
  assert.ok(Number.isNaN(fillTile(alone)[100] ?? 0));
});

test("the ground: a level's tiles into a field of metres, patches with holes where nothing came", () => {
  const field = new HeightField(ISLAND, 0);
  assert.equal(field.columns, 8 * 64 + 1);
  assert.ok(Number.isNaN(field.at(0.5, 0.5)));
  const tile = new Int16Array(HEIGHT_SAMPLES * HEIGHT_SAMPLES).fill(500);  // 50 m
  tile[0] = NOT_SHOWN;
  field.put(0, 0, tile);
  assert.equal(field.at(0.05, 0.05), 50);
  assert.ok(Number.isNaN(field.at(0, 0)));
  const e = heightExtent(field, 0, 0);
  assert.ok(e !== null);
  assert.equal(field.ready(e), true);
  assert.equal(field.ready({ ...e, u1: 0.2 }), false);  // tile 1 has not come
  const patch = buildPatch(field, { u0: 0, v0: 0, u1: 1 / 16, v1: 1 / 16, uMax: 1, vMax: 1 });
  assert.equal(patch.length, PATCH * PATCH * FLOATS_PER_VERTEX);
  assert.equal(patch[8], 1);  // the corner, not shown: a hole
  const mid = (16 * PATCH + 16) * FLOATS_PER_VERTEX;
  assert.equal(patch[mid + 8], 0);
  assert.ok(Math.abs((patch[mid + 1] ?? 0) - 75) < 1e-4);  // 50 m, exaggerated by 1.5
  assert.ok(Math.abs((patch[mid + 4] ?? 0) - 1) < 1e-6);   // flat ground's normal points up
  assert.equal(patchIndices().length, (PATCH - 1) * (PATCH - 1) * 6);
  // A coarser level covers the same ground with fewer samples.
  const coarse = new HeightField(ISLAND, 2);
  assert.equal(coarse.columns, 2 * 64 + 1);
  assert.deepEqual(coarse.span, [1, 1]);
  // A map without heights is flat and always ready.
  const flat = new HeightField({ ...ISLAND, heights: undefined, metres: undefined }, 0);
  assert.equal(flat.at(0.3, 0.3), 0);
  assert.equal(flat.ready({ u0: 0, v0: 0, u1: 1, v1: 1, uMax: 1, vMax: 1 }), true);
});
