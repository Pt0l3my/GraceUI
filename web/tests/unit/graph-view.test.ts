// SPDX-License-Identifier: MIT
// A graph's browser half (proposal 0020): its body read whole or left out (invariant 2), its labels never overlapping
// and within the canvas, its axis's ticks in play time, and the node under a point the nearest.
import { test } from "node:test";
import assert from "node:assert/strict";
import { LABEL_MAX, MAX_NODES, graphParts, pictureKey, readGraphBody, readGraphInfo } from "../../src/graph/body.ts";
import { axisTicks, pick, placeLabels, placeTicks, tickWords, type OnScreen } from "../../src/graph/overlay.ts";
import { graphHome, graphMatrices, panned } from "../../src/graph/orbit.ts";
import { linkAlpha } from "../../src/graph/scene.ts";
import { project, type Vec3 } from "../../src/map/camera.ts";

const info = readGraphInfo({
  id: "year", name: "The keepers' year", time: "Play time", detail_family: "lantern.lamp",
  kinds: [{ id: "event", name: "Events", icon: "spark" }, { id: "person", name: "People", icon: "people" },
          { id: "talk", name: "Talks", icon: "chat", shown: false }],
  links: [{ id: "part", name: "Took part" }, { id: "then", name: "Then", style: "thread" }],
})!;

test("a graph's declaration: its kinds in order, one starting hidden, its link kinds' styles", () => {
  assert.deepEqual(info.kinds.map((k) => [k.id, k.shown]), [["event", true], ["person", true], ["talk", false]]);
  assert.deepEqual(info.links.map((l) => [l.id, l.style]), [["part", "line"], ["then", "thread"]]);
  assert.equal(readGraphInfo({ id: "Bad Id", kinds: [{ id: "a", name: "A", icon: "spark" }] }), null);
  assert.equal(readGraphInfo({ id: "none", kinds: [] }), null);
});

test("a body's nodes and links: what is not whole is left out, never guessed at", () => {
  const body = readGraphBody(info, {
    nodes: [
      { id: "a", kind: "event", label: "A lamp lit", t: 10 },
      { id: "b", kind: "person", label: "Orla Venn", t: 5, detail: "k1", tip: "Met at the North light" },
      { id: "c", kind: "weather", label: "Fog", t: 6 },               // a kind not declared
      { id: "d", kind: "event", label: "x".repeat(LABEL_MAX + 1), t: 7 },  // too long a label
      { id: "e", kind: "event", label: "Two\nlines", t: 8 },          // not one line
      { id: "f", kind: "event", label: "Late", t: 9.5 },              // not a whole time
      { id: "a", kind: "person", label: "Again", t: 11 },             // an id twice: the first stands
    ],
    links: [{ from: "a", to: "b", kind: "part" }, { from: "a", to: "c", kind: "part" },
            { from: "a", to: "b", kind: "unknown" }, { from: "a", to: "a", kind: "part" }],
  });
  assert.deepEqual(body.nodes.map((n) => n.id), ["a", "b"]);
  assert.equal(body.nodes[1]!.detail, "k1");
  assert.deepEqual(body.links, [{ from: "a", to: "b", kind: "part" }]);
  assert.deepEqual(readGraphBody(info, undefined), { nodes: [], links: [], chains: [] });
  const many = { nodes: Array.from({ length: MAX_NODES + 10 }, (_, i) => ({ id: `n${i}`, kind: "event", label: "E",
    t: i })), links: [] };
  assert.equal(readGraphBody(info, many).nodes.length, MAX_NODES);
});

test("a node's image (1.31) is a picture key, or let go and the node kept, as the game reads it", () => {
  const images = ["j3.s41", "J3.s41", "nul.s1", "j3/s41", 41, "j3.con", "com10"];
  const body = readGraphBody(info, {
    nodes: images.map((image, i) => ({ id: `n${i}`, kind: "event", label: "E", t: i, image })), links: [],
  });
  assert.deepEqual(body.nodes.map((n) => n.image ?? ""), ["j3.s41", "", "", "", "", "j3.con", "com10"]);
  assert.equal(pictureKey("a".repeat(65)), false);
  assert.equal(pictureKey("a".repeat(64)), true);
  assert.equal(pictureKey("lpt9"), false);
  assert.equal(pictureKey("lpt"), true);
  assert.equal(pictureKey("."), false);  // a URL would take either for a folder (D377)
  assert.equal(pictureKey(".."), false);
  assert.equal(pictureKey("..."), true);
});

// The same cases as grace-view's graph_scene_tests.cpp, "a body in parts".
test("a body in parts (D364): the parts' first, in order, then the topic's own; each id once; links across", () => {
  const year = readGraphInfo({ id: "year", name: "Y", family: "year.part", detail_family: "lantern.lamp",
    kinds: [{ id: "event", name: "Events", icon: "spark" }], links: [{ id: "then", name: "Then", style: "thread" }] })!;
  assert.equal(year.family, "year.part");
  const topic = { parts: ["spring", "Bad Key", "summer", "spring", "autumn"],
    nodes: [{ id: "c", kind: "event", label: "C", t: 30 }, { id: "a", kind: "event", label: "A again", t: 31 }],
    links: [{ from: "b", to: "c", kind: "then" }, { from: "c", to: "z", kind: "then" }] };
  assert.deepEqual(graphParts(year, topic), ["year.part/spring", "year.part/summer", "year.part/autumn"]);
  assert.deepEqual(graphParts(info, topic), []);  // no family: no parts
  const spring = { nodes: [{ id: "a", kind: "event", label: "A", t: 10 }], links: [] };
  const summer = { nodes: [{ id: "b", kind: "event", label: "B", t: 20 }],
    links: [{ from: "a", to: "b", kind: "then" }], parts: ["deeper"] };  // a part's own parts are not read
  const body = readGraphBody(year, topic, [spring, summer, undefined]);  // autumn not yet published
  assert.deepEqual(body.nodes.map((n) => [n.id, n.label]), [["a", "A"], ["b", "B"], ["c", "C"]]);
  assert.deepEqual(body.links.map((l) => `${l.from}>${l.to}`), ["a>b", "b>c"]);
  // The limits counted across them all.
  const half = (from: number) => ({ nodes: Array.from({ length: MAX_NODES / 2 + 5 }, (_, i) => ({ id: `n${from + i}`,
    kind: "event", label: "E", t: from + i })), links: [] });
  assert.equal(readGraphBody(year, { nodes: [{ id: "own", kind: "event", label: "O", t: 1 }], links: [] },
    [half(0), half(MAX_NODES)]).nodes.length, MAX_NODES);
  assert.equal(graphParts(year, { parts: Array.from({ length: 70 }, (_, i) => `p${i}`) }).length, 64);
  // A family that is its detail family is no family.
  const same = { id: "y", family: "f", detail_family: "f", kinds: [{ id: "e", name: "E", icon: "spark" }] };
  assert.equal(readGraphInfo(same)!.family, null);
});

// The same cases as grace-view's graph_scene_tests.cpp, "chains".
test("chains (1.30): whole or left out, the first of an id, across the parts; a node's chain let go if none "
     + "holds it", () => {
  const part = { chains: [{ id: "c.orla", title: "Orla Venn", kind: "person", detail: "orla" }],
    nodes: [{ id: "orla", kind: "person", label: "Orla Venn", t: 60, chain: "c.orla" }], links: [] };
  const topic = {
    chains: [
      { id: "c.orla", title: "Again", kind: "person" },                 // an id twice: the part's stands
      { id: "c.foes", title: "Great foes felled", kind: "event" },
      { id: "c.bad", title: "Two\nlines", kind: "event" },               // not one line
      { id: "c.long", title: "x".repeat(81), kind: "event" },           // too long a title
      { id: "c.odd", title: "Weather", kind: "weather" },               // a kind not declared
      { id: "Bad Id", title: "Bad", kind: "event" },
    ],
    nodes: [
      { id: "m1", kind: "event", label: "A lamp lit", t: 300, chain: "c.orla" },
      { id: "m2", kind: "event", label: "The tide", t: 400, chain: "c.none" },  // no chain holds it: kept, let go
      { id: "m3", kind: "event", label: "Odd", t: 500, chain: 7 },              // not a string: left out
      { id: "m4", kind: "event", label: "A foe felled", t: 900, chain: "c.foes" },
    ],
    links: [],
  };
  const body = readGraphBody(info, topic, [part]);
  assert.deepEqual(body.chains, [{ id: "c.orla", title: "Orla Venn", kind: "person", detail: "orla" },
                                 { id: "c.foes", title: "Great foes felled", kind: "event" }]);
  assert.deepEqual(body.nodes.map((n) => [n.id, n.chain ?? null]),
    [["orla", "c.orla"], ["m1", "c.orla"], ["m2", null], ["m4", "c.foes"]]);
  // A detail only where the graph has a detail family.
  const bare = readGraphInfo({ id: "bare", kinds: [{ id: "person", name: "People", icon: "person" }] })!;
  assert.equal(readGraphBody(bare, part).chains[0]!.detail, undefined);
});

const point = (x: number, y: number, depth: number, r = 10): OnScreen => ({ x, y, depth, r, front: true });

test("labels: the wanted first, then the nearest; never two overlapping, never off the canvas", () => {
  const at = [point(100, 100, 5), point(104, 102, 2), point(400, 100, 9), point(5, 5, 1), point(300, 300, 3)];
  const placed = placeLabels(at, at.map(() => true), ["Alpha", "Beta", "Gamma", "Edge", "Delta"], [2], 10, 600, 400,
                             (t) => t.length * 7);
  assert.equal(placed[0]!.node, 2);  // the wanted one first
  assert.ok(!placed.some((p) => p.node === 3));  // off the canvas's edge
  for (const a of placed) {
    assert.ok(a.x >= 2 && a.y >= 2 && a.x + a.w <= 598 && a.y + a.h <= 398);
    for (const b of placed) {
      if (a !== b) assert.ok(!(a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h));
    }
  }
  assert.equal(placed.filter((p) => p.node === 0 || p.node === 1).length, 1);  // two bodies too close: one label
  const hidden = placeLabels(at, [true, true, false, true, true], ["a", "b", "c", "d", "e"], [2], 10, 600, 400,
                             (t) => t.length * 7);
  assert.ok(!hidden.some((p) => p.node === 2));  // a hidden node's label never shows, wanted or not
});

test("the axis's ticks: round play times, at most the number asked, in order along the axis", () => {
  const axis: [number, number][] = [[0, -5], [1800, -1], [7200, 2], [14400, 5]];
  const ticks = axisTicks(axis, 8);
  assert.ok(ticks.length > 1 && ticks.length <= 8);
  assert.equal(ticks[0]!.t, 0);
  for (let i = 1; i < ticks.length; ++i) {
    assert.ok(ticks[i]!.t > ticks[i - 1]!.t && ticks[i]!.x >= ticks[i - 1]!.x);
    assert.equal(ticks[i]!.t % (ticks[1]!.t - ticks[0]!.t), 0);
  }
  assert.deepEqual(axisTicks([[60, 0]]), [{ t: 60, x: 0 }]);
  assert.equal(tickWords(0), "Start");
  assert.equal(tickWords(5400), "1 h 30 min");
  const plates = placeTicks([{ x: 100, y: 50, text: "1 h" }, { x: 104, y: 50, text: "2 h" }], 600, 400, () => 20);
  assert.equal(plates.length, 1);  // the second would overlap the first
});

test("the node under a point: the nearest the eye where bodies overlap; a hidden one never", () => {
  const at = [point(100, 100, 9, 20), point(105, 100, 3, 20), point(300, 300, 1, 2)];
  assert.equal(pick(at, [true, true, true], 102, 100), 1);
  assert.equal(pick(at, [true, false, true], 102, 100), 0);
  assert.equal(pick(at, [true, true, true], 305, 303), 2);  // a small body still a 14 px target
  assert.equal(pick(at, [true, true, true], 500, 50), -1);
});

test("links at rest (D366): the lead's full, the thread full while none is led to, every other faint", () => {
  const people = { a: 0, b: 1, thread: false };
  const thread = { a: 1, b: 2, thread: true };
  assert.equal(linkAlpha(people, -1), 0.35);  // nothing focused or hovered: the web of people's links faint
  assert.equal(linkAlpha(thread, -1), 1);     // and the thread of time whole
  assert.equal(linkAlpha(people, 0), 1);      // a node led to: its links full
  assert.equal(linkAlpha(thread, 0), 0.35);   // the thread, not its, faint
  assert.equal(linkAlpha(thread, 2), 1);
});

// The same numbers as grace-view's graph_scene_tests.cpp, "a graph's first view holds its things".
test("the first view (D509): it holds what it shows, their middle in the frame's, however few and wherever", () => {
  const extent = { length: 10, radius: 8 };
  const near = (a: number, b: number, by = 1e-4): void => assert.ok(Math.abs(a - b) < by, `${a} is not ${b}`);
  const few: Vec3[] = [[-3, 4, -2], [0.5, 4.6, -2.4], [3.2, 3.1, -1.5]];
  const o = graphHome(extent, 1.6, few);
  near(o.target[0], -0.23996921);
  near(o.target[1], 4.05451879);
  near(o.target[2], -2.02707447);
  near(o.distance, 12);
  near(graphHome(extent, 1.6, [[0, 2.949476, -2.701961]]).target[1], 2.949476);
  // With nothing to hold, the extent's own.
  near(graphHome(extent, 1.6).target[1], -2.4);
  const many: Vec3[] = Array.from({ length: 60 }, (_, i) =>
    [i * 0.4 - 5, 7 * Math.sin(i * 2.4) + 2, 7 * Math.cos(i * 2.4)]);
  for (const aspect of [0.5, 1, 1.6, 3.5]) {
    const { vp } = graphMatrices(graphHome(extent, aspect, many), aspect, extent);
    const at = many.map((p) => project(vp, p));
    const [xs, ys] = [at.map((p) => p.x), at.map((p) => p.y)];
    const edges = [Math.min(...xs), Math.max(...xs), Math.min(...ys), Math.max(...ys)] as const;
    for (const e of edges) assert.ok(Math.abs(e) < 0.86, `aspect ${aspect}: ${edges.join(", ")}`);
    assert.ok(Math.max(edges[1] - edges[0], edges[3] - edges[2]) > 1.4, `aspect ${aspect}: ${edges.join(", ")}`);
    near(edges[0] + edges[1], 0, 0.2);
    near(edges[2] + edges[3], 0, 0.2);
  }
});

test("a drag that moves the graph keeps what it took hold of under the pointer, any way it goes (D509)", () => {
  const extent = { length: 10, radius: 8 };
  const from = graphHome(extent, 1.6);
  for (const [dx, dy] of [[90, 0], [-90, 0], [0, 60], [0, -60], [70, -50], [-70, 50]] as const) {
    const to = panned(from, dx, dy, 500);
    assert.deepEqual([to.yaw, to.pitch, to.distance], [from.yaw, from.pitch, from.distance]);
    const p = project(graphMatrices(to, 1.6, extent).vp, from.target);
    assert.ok(Math.abs(p.x * 400 - dx) < 0.5 && Math.abs(-p.y * 250 - dy) < 0.5, `${dx}, ${dy}: ${p.x * 400}, ${-p.y * 250}`);
  }
});
