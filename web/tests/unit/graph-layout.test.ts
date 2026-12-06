// SPDX-License-Identifier: MIT
// A graph's layout (proposal 0020 §2.4): fixtures/graph-cases.json's bodies give the places their expect holds, which
// grace-view's graph_layout.cpp is held to as well; and the layout's own promises, case by case.
import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { GOLDEN, RING, STEP, chainSteps, layoutGraph, type LayoutLink, type LayoutNode }
  from "../../src/graph/layout.ts";

const doc = JSON.parse(readFileSync(fileURLToPath(new URL("../../../fixtures/graph-cases.json", import.meta.url)),
  "utf8")) as { cases: { name: string; kinds: string[]; nodes: LayoutNode[]; links: LayoutLink[];
    expect: { length: number; radius: number; axis: [number, number][]; nodes: [string, number, number, number,
      number][]; chains?: string[] } }[] };

const near = (a: number, b: number) => Math.abs(a - b) < 2e-6;

test("every shared case gives its expected places, as grace-view's layout does", () => {
  assert.ok(doc.cases.length >= 10);
  for (const c of doc.cases) {
    const l = layoutGraph(c.kinds, c.nodes, c.links);
    assert.ok(near(l.length, c.expect.length), c.name);
    assert.ok(near(l.radius, c.expect.radius), c.name);
    assert.deepEqual(l.axis.map(([t]) => t), c.expect.axis.map(([t]) => t), c.name);
    assert.deepEqual(l.nodes.map((n) => n.id), c.expect.nodes.map(([id]) => id), c.name);
    assert.deepEqual(l.chains, c.expect.chains ?? [], c.name);
    l.nodes.forEach((n, i) => {
      const [, x, y, z, size] = c.expect.nodes[i]!;
      assert.ok(near(n.x, x) && near(n.y, y) && near(n.z, z) && near(n.size, size), `${c.name}: ${n.id}`);
    });
  }
});

test("time runs along x, centred, STEP × √(times − 1) long, the first time at one end, the last at the other", () => {
  const l = layoutGraph(["event"], [{ id: "a", kind: "event", t: 0 }, { id: "b", kind: "event", t: 9 },
    { id: "c", kind: "event", t: 900 }], []);
  assert.ok(near(l.length, STEP * Math.SQRT2));
  assert.ok(near(l.nodes[0]!.x, -l.length / 2) && near(l.nodes[2]!.x, l.length / 2));
  // √9 = 3 of √9 + √891 ≈ 32.85 along it: a long gap does not push the rest to one end as it would by plain time.
  assert.ok(near(l.nodes[1]!.x - l.nodes[0]!.x, (3 / (3 + Math.sqrt(891))) * l.length));
});

test("a group seen later never moves one seen earlier; each kind keeps its radius", () => {
  const first: LayoutNode[] = [{ id: "a", kind: "place", t: 5, group: "coast" }];
  const more: LayoutNode[] = [...first, { id: "b", kind: "place", t: 9, group: "marsh" }];
  const one = layoutGraph(["event", "place"], first, []);
  const two = layoutGraph(["event", "place"], more, []);
  const a1 = one.nodes[0]!;
  const a2 = two.nodes.find((n) => n.id === "a")!;
  assert.ok(near(Math.atan2(a1.z, a1.y), Math.atan2(a2.z, a2.y)));
  const b = two.nodes.find((n) => n.id === "b")!;
  assert.ok(near(Math.hypot(b.y, b.z), 2 * RING));
  assert.ok(near(Math.atan2(b.z, b.y), Math.atan2(Math.sin(GOLDEN), Math.cos(GOLDEN))));
});

test("nothing left out is drawn or counted: an unknown kind, a bad id, a broken time", () => {
  const l = layoutGraph(["event"], [{ id: "ok", kind: "event", t: 1 }, { id: "x", kind: "weather", t: 1 },
    { id: "No", kind: "event", t: 1 }, { id: "y", kind: "event", t: 0.5 }], [{ from: "ok", to: "x" }]);
  assert.deepEqual(l.nodes.map((n) => n.id), ["ok"]);
  assert.equal(l.nodes[0]!.size, 1);  // its one link was to a node left out
});

// The same case as grace-view's graph_layout_tests.cpp, "each chain's steps".
test("each chain's steps (1.30): in the strands' order, each by time, then id; a node of no chain in none", () => {
  const nodes: LayoutNode[] = [
    { id: "b2", kind: "event", t: 50, chain: "c.b" }, { id: "a1", kind: "person", t: 10, chain: "c.a" },
    { id: "a3", kind: "event", t: 30, chain: "c.a" }, { id: "a2", kind: "place", t: 30, chain: "c.a" },
    { id: "b1", kind: "person", t: 20, chain: "c.b" }, { id: "loose", kind: "event", t: 25 },
  ];
  const l = layoutGraph(["event", "person", "place"], nodes, []);
  assert.deepEqual(l.chains, ["c.a", "c.b"]);
  const placed = l.nodes.map((p) => nodes.find((n) => n.id === p.id)!);
  const steps = chainSteps(l.chains, placed);
  assert.deepEqual(steps.map((s) => s.map((i) => placed[i]!.id)), [["a1", "a2", "a3"], ["b1", "b2"]]);
});
