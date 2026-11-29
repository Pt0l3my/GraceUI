// SPDX-License-Identifier: MIT
// A map's layers over its relief (D311): where items land through the relief's camera, the rule that labels never meet,
// what lies under the pointer, and the focus walk's steps.
import { test } from "node:test";
import assert from "node:assert/strict";
import { home, viewProjection } from "../../src/map/camera.ts";
import { playTime, type MapItem, type MapPoint } from "../../src/map/layers.ts";
import { defaultTone, drawOverlay, glowAlpha, glowLevel, hit, nearest, overlayColours, place, stepFrom, type Ground,
  type ShownLayer } from "../../src/map/overlay.ts";

const W = 800;  // the canvas, in CSS pixels
const H = 800;
const METRES = 4096;  // a 4096-pixel map at a metre a pixel, seen whole from straight above
const orbit = home(METRES, METRES, W / H);
const m = viewProjection(orbit, 0, W / H, METRES);
const flat: Ground = { perPixel: [1, 1], heightAt: () => 0, step: 64 };
const measure = (text: string, px: number): number => text.length * px * 0.5;

function item(id: string, points: MapPoint[], more: Partial<MapItem> = {}): MapItem {
  return { id, points, text: "", tip: "", detail: "", fresh: false, fade: false, size: "normal", ...more };
}

function layer(id: string, kind: ShownLayer["kind"], items: MapItem[]): ShownLayer {
  return { id, name: id, kind, tone: defaultTone(kind), items };
}

test("a layer's tone, where its page data names none, is its kind's", () => {
  assert.deepEqual(["marks", "lines", "areas", "labels"].map((k) => defaultTone(k as ShownLayer["kind"])),
                   ["mark", "thread", "area", "label"]);
});

test("a mark at the map's middle lands at the canvas's middle; the map's corners inside it", () => {
  const placed = place([layer("m", "marks", [item("mid", [{ x: 2048, y: 2048 }]), item("nw", [{ x: 0, y: 0 }]),
    item("se", [{ x: 4096, y: 4096 }])])], m, flat, W, H, Infinity, measure);
  assert.equal(placed.length, 3);
  const [mid, nw, se] = placed.map((p) => p.anchor);
  assert.ok(Math.abs((mid?.x ?? 0) - W / 2) < 1 && Math.abs((mid?.y ?? 0) - H / 2) < 1, JSON.stringify(mid));
  assert.ok((nw?.x ?? 0) < W / 2 && (nw?.y ?? 0) < H / 2 && (nw?.x ?? -1) >= 0, "north-west is up and left");
  assert.ok((se?.x ?? 0) > W / 2 && (se?.y ?? 0) > H / 2 && (se?.x ?? W + 1) <= W, "south-east is down and right");
});

test("a point over land not shown sits at the datum, as a point at height 0 does (EldenNet's answer (f))", () => {
  const tilted = viewProjection({ ...orbit, pitch: 0.7 }, 0, W / H, METRES);
  const at = (heightAt: (x: number, z: number) => number) =>
    place([layer("m", "marks", [item("a", [{ x: 1500, y: 2600 }])])], tilted, { ...flat, heightAt }, W, H, Infinity,
          measure)[0]?.anchor;
  assert.deepEqual(at(() => Number.NaN), at(() => 0));
  assert.notDeepEqual(at(() => 300), at(() => 0));  // ground under it lifts it
});

test("the timeline: an item later than the time is not placed; a line only to its last point by then", () => {
  const layers = [layer("m", "marks", [item("early", [{ x: 1000, y: 1000 }], { t: 10 }),
    item("late", [{ x: 3000, y: 3000 }], { t: 50 })]),
  layer("l", "lines", [item("walk", [{ x: 1000, y: 1000, t: 10 }, { x: 2048, y: 1000, t: 20 },
    { x: 3000, y: 1000, t: 60 }])])];
  const at30 = place(layers, m, flat, W, H, 30, measure);
  assert.deepEqual(at30.map((p) => p.item.id), ["early", "walk"]);
  const walk30 = at30[1]?.points ?? [];
  const walkNow = place(layers, m, flat, W, H, Infinity, measure)[2]?.points ?? [];
  assert.ok(walk30.length > 2 && walkNow.length > walk30.length, "draped over the land, and longer by now");
  assert.ok(Math.abs((walk30[walk30.length - 1]?.x ?? 0) - W / 2) < 1, "it ends at its point of t 20");
});

test("labels never meet: the later one is left out, and so is one that would cover a mark", () => {
  const placed = place([layer("m", "marks", [item("lamp", [{ x: 2048, y: 2048 }], { text: "Lamp" })]),
    layer("n", "labels", [item("a", [{ x: 1000, y: 1000 }], { text: "First" }),
      item("b", [{ x: 1010, y: 1000 }], { text: "Second" }),
      item("c", [{ x: 2048, y: 2048 }], { text: "On the lamp" }),
      item("d", [{ x: 3000, y: 3000 }], { text: "Far" })])], m, flat, W, H, Infinity, measure);
  assert.deepEqual(placed.map((p) => p.item.id), ["lamp", "a", "d"]);
  assert.equal(placed[0]?.labelled, true);
});

test("a mark's own label is left out where a label placed before it is; the mark stays", () => {
  const placed = place([layer("n", "labels", [item("a", [{ x: 2150, y: 2048 }], { text: "Here first" })]),
    layer("m", "marks", [item("lamp", [{ x: 2048, y: 2048 }], { text: "Lamp" })])], m, flat, W, H, Infinity,
  measure);
  assert.deepEqual(placed.map((p) => [p.item.id, p.labelled ?? null]), [["a", null], ["lamp", false]]);
});

test("off the canvas: a mark is not placed", () => {
  const near = viewProjection({ ...orbit, distance: orbit.distance / 8 }, 0, W / H, METRES);
  const placed = place([layer("m", "marks", [item("mid", [{ x: 2048, y: 2048 }]), item("corner", [{ x: 0, y: 0 }])])],
                       near, flat, W, H, Infinity, measure);
  assert.deepEqual(placed.map((p) => p.item.id), ["mid"]);
});

test("what lies under the pointer: the topmost mark, then a line within 6 pixels, then an area around it", () => {
  const layers = [layer("a", "areas", [item("harbour", [{ x: 1500, y: 1500 }, { x: 2600, y: 1500 },
    { x: 2600, y: 2600 }, { x: 1500, y: 2600 }])]),
  layer("l", "lines", [item("road", [{ x: 1600, y: 2300 }, { x: 2500, y: 2300 }])]),
  layer("m", "marks", [item("lamp", [{ x: 2048, y: 2048 }])])];
  const placed = place(layers, m, flat, W, H, Infinity, measure);
  const lamp = placed[2]?.anchor ?? { x: 0, y: 0 };
  assert.equal(placed[hit(placed, layers, lamp.x + 3, lamp.y - 3)]?.item.id, "lamp");
  const road = placed[1]?.anchor ?? { x: 0, y: 0 };
  assert.equal(placed[hit(placed, layers, road.x, road.y + 4)]?.item.id, "road");
  assert.equal(placed[hit(placed, layers, lamp.x, lamp.y - 40)]?.item.id, "harbour");
  assert.equal(hit(placed, layers, 5, 5), -1);
});

test("the focus walk: the item nearest the middle first, then the nearest the way an arrow points", () => {
  const layers = [layer("m", "marks", [item("mid", [{ x: 2048, y: 2048 }]), item("east", [{ x: 3000, y: 2100 }]),
    item("far-east", [{ x: 3900, y: 2048 }]), item("north", [{ x: 2048, y: 800 }]),
    item("north-east", [{ x: 2248, y: 1598 }])])];
  const placed = place(layers, m, flat, W, H, Infinity, measure);
  const id = (i: number): string | undefined => placed[i]?.item.id;
  const start = nearest(placed, W / 2, H / 2);
  assert.equal(id(start), "mid");
  assert.equal(id(stepFrom(placed, start, 1, 0)), "east");
  assert.equal(id(stepFrom(placed, stepFrom(placed, start, 1, 0), 1, 0)), "far-east");
  assert.equal(id(stepFrom(placed, start, 0, -1)), "north-east");  // nearer, though less straight up
  assert.equal(stepFrom(placed, start, -1, 0), -1);  // nothing to the west
  assert.equal(nearest([], 0, 0), -1);
});

test("the focus walk: items at one place are walked in turn first, in the order they are drawn", () => {
  const layers = [layer("a", "areas", [item("harbour", [{ x: 1948, y: 1948 }, { x: 2148, y: 1948 },
    { x: 2148, y: 2148 }, { x: 1948, y: 2148 }])]),
  layer("m", "marks", [item("lamp", [{ x: 2048, y: 2048 }]), item("east", [{ x: 3000, y: 2048 }])])];
  const placed = place(layers, m, flat, W, H, Infinity, measure);
  const id = (i: number): string | undefined => placed[i]?.item.id;
  assert.equal(id(stepFrom(placed, 0, 0, 1)), "lamp");  // the lamp at the harbour's middle, whichever way
  assert.equal(id(stepFrom(placed, 1, 1, 0)), "east");  // then on
});

test("play time as the timeline says it", () => {
  assert.equal(playTime(40), "40 s");
  assert.equal(playTime(12 * 60 + 5), "12 min");
  assert.equal(playTime(2 * 3600 + 5 * 60), "2 h 05 min");
});

test("the glow's level (D314): full, half, or none; what a setting holds, full unless soft or off", () => {
  assert.deepEqual(["full", "soft", "off"].map((l) => glowAlpha(l as "full" | "soft" | "off")), [1, 0.5, 0]);
  assert.deepEqual(["soft", "off", "full", "bright", undefined, 3].map(glowLevel),
                   ["soft", "off", "full", "full", "full", "full"]);
});

test("a long line is thinned, its ends kept; one across the canvas is kept though its ends lie off it", () => {
  const dense = Array.from({ length: 2000 }, (_, i) => ({ x: 1000 + i, y: 2048 }));
  const placed = place([layer("l", "lines", [item("trail", dense)])], m, flat, W, H, Infinity, measure);
  const points = placed[0]?.points ?? [];
  assert.ok(points.length > 50 && points.length < 300, String(points.length));
  for (let k = 1; k + 1 < points.length; ++k) {
    const a = points[k - 1] as { x: number; y: number };
    const b = points[k] as { x: number; y: number };
    assert.ok(Math.hypot(b.x - a.x, b.y - a.y) >= 1.5 - 1e-9);
  }
  const ends = place([layer("l", "lines", [item("ends", [{ x: 1000, y: 2048 }, { x: 2999, y: 2048 }])])], m, flat, W,
                     H, Infinity, measure)[0]?.points ?? [];
  assert.deepEqual([points[0], points[points.length - 1]], [ends[0], ends[ends.length - 1]]);
  // Zoomed in, a line from far west to far east: both its points off the canvas, its middle across it.
  const near = viewProjection({ ...orbit, distance: orbit.distance / 8 }, 0, W / H, METRES);
  const across = place([layer("l", "lines", [item("across", [{ x: 0, y: 2048 }, { x: 4096, y: 2048 }])])], near,
                       { ...flat, step: 1e9 }, W, H, Infinity, measure);
  assert.equal(across.length, 1);
});

test("a line is one stroke, a fading one eight, however many points it has", () => {
  const strokes: number[] = [];
  let count = 0;
  const ctx = new Proxy({}, {
    get: (_t, name) => name === "stroke" ? () => { count += 1; } :
      name === "measureText" ? () => ({ width: 10 }) : () => undefined,
    set: () => true,
  }) as unknown as CanvasRenderingContext2D;
  const colours = overlayColours(() => "#808080");
  for (const fade of [false, true]) {
    count = 0;
    const points = Array.from({ length: 500 }, (_, i) => ({ x: 10 + i, y: 100 + (i % 7) }));
    const placed = [{ layer: 0, item: item("t", points, { fade }), points, anchor: points[250] as MapPoint }];
    drawOverlay(ctx, placed, [layer("l", "lines", [])], colours,
                { hover: -1, focus: -1, flare: 0, serif: "serif", sans: "sans", glow: "off" });
    strokes.push(count);
  }
  assert.deepEqual(strokes, [1, 8]);
});
