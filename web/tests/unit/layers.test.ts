// SPDX-License-Identifier: MIT
// A map's layers (D307 to D310): fixtures/map-layer-cases.json's bodies, layers and timeline, which grace-view's map
// layer tests run too, so that both views draw the same items; and the demo isle's own layers.
import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import type { Json, MapLayerKind, SpacePages } from "../../src/protocol.ts";
import { itemAt, itemsTimed, layerItems, layerRules, readLayerBody } from "../../src/map/layers.ts";
import type { LayerBody, LayerRules, MapItem, MapPoint } from "../../src/map/layers.ts";
import { ROOT } from "../support/fixtures.ts";

interface Case {
  name: string; kind?: MapLayerKind; detail?: boolean; parts?: boolean; topic?: boolean; body: Json;
  kept?: string[]; kept_count?: number; parts_kept?: string[];
}
interface LayerSpec { items?: string[]; count?: number; prefix?: string }
interface Cases {
  grid: [number, number];
  cases: Case[];
  layers: { name: string; topic: LayerSpec; members: (LayerSpec | null)[]; kept?: string[]; kept_count?: number;
    last?: string }[];
  timeline: { name: string; kind: MapLayerKind; item: Json; time: number; points: number[][] | null }[];
  timed: { name: string; kind?: MapLayerKind; items: Json[]; timed: boolean; first?: number; last?: number }[];
}

const shared = JSON.parse(readFileSync(join(ROOT, "fixtures", "map-layer-cases.json"), "utf8")) as Cases;

// {"repeat": x, "times": n} stands for n copies of x; a repeated item whose id is empty takes its index.
function expand(v: Json): Json {
  if (typeof v === "object" && v !== null && !Array.isArray(v)) {
    const keys = Object.keys(v);
    if (keys.length === 2 && "repeat" in v && "times" in v) {
      return Array.from({ length: v["times"] as number }, (_, i) => {
        const copy = expand(v["repeat"] as Json);
        if (typeof copy === "object" && copy !== null && !Array.isArray(copy) && copy["id"] === "") {
          copy["id"] = `m${i}`;
        }
        return copy;
      });
    }
    return Object.fromEntries(Object.entries(v).map(([k, x]) => [k, expand(x)]));
  }
  return Array.isArray(v) ? v.map(expand) : v;
}

function rules(c: { kind?: MapLayerKind; detail?: boolean; parts?: boolean }): LayerRules {
  return { kind: c.kind ?? "marks", width: shared.grid[0], height: shared.grid[1], detail: c.detail ?? false,
    parts: c.parts ?? false };
}

const ids = (items: MapItem[]): string[] => items.map((i) => i.id);

function bodyOf(spec: LayerSpec): LayerBody {
  const names = spec.items ?? Array.from({ length: spec.count ?? 0 }, (_, i) => `${spec.prefix ?? ""}${i}`);
  return { items: names.map((id) => ({ id, points: [], text: "", tip: "", detail: "", fresh: false, fade: false,
    size: "normal" })), parts: [] };
}

const pointsJson = (points: MapPoint[]): number[][] => points.map((p) => (p.t === undefined ? [p.x, p.y]
  : [p.x, p.y, p.t]));

for (const c of shared.cases) {
  test(`shared case: ${c.name}`, () => {
    const body = readLayerBody(expand(c.body), rules(c), c.topic ?? true);
    if (c.kept_count !== undefined) {
      assert.equal(body.items.length, c.kept_count);
    } else {
      assert.deepEqual(ids(body.items), c.kept);
    }
    assert.deepEqual(body.parts, c.parts_kept ?? []);
  });
}

test("a kept item holds what its space published", () => {
  const c = shared.cases[0] as Case;
  const body = readLayerBody(expand(c.body), rules(c), true);
  const b = body.items[1] as MapItem;
  assert.deepEqual(b.points, [{ x: 4096, y: 4096 }]);
  assert.equal(b.tip, "At the corner");
  assert.equal(b.size, "large");
  assert.equal(b.t, 5);
  assert.equal(b.fresh, true);
  assert.equal(b.detail, "b-1");
  assert.equal(body.items[2]?.text, "Pier");
  assert.deepEqual(body.items[4]?.points, [{ x: 1.5, y: 2.25 }]);
});

for (const c of shared.layers) {
  test(`shared layer: ${c.name}`, () => {
    const items = layerItems(bodyOf(c.topic), c.members.map((m) => (m === null ? null : bodyOf(m))));
    if (c.kept_count !== undefined) {
      assert.equal(items.length, c.kept_count);
      assert.equal(items[items.length - 1]?.id, c.last);
    } else {
      assert.deepEqual(ids(items), c.kept);
    }
  });
}

for (const c of shared.timeline) {
  test(`shared timeline: ${c.name}`, () => {
    const body = readLayerBody({ items: [c.item] }, rules(c), true);
    assert.equal(body.items.length, 1);
    const points = itemAt(body.items[0] as MapItem, c.kind, c.time);
    assert.deepEqual(points === null ? null : pointsJson(points), c.points);
  });
}

for (const c of shared.timed) {
  test(`shared timed: ${c.name}`, () => {
    const span = itemsTimed(readLayerBody({ items: c.items }, rules(c), true).items);
    assert.deepEqual(span, c.timed ? { first: c.first, last: c.last } : null);
  });
}

test("the demo isle's layers, as its fixtures publish them", () => {
  const pages = JSON.parse(readFileSync(join(ROOT, "fixtures", "demo", "pages.json"), "utf8")) as SpacePages;
  const topics = JSON.parse(readFileSync(join(ROOT, "fixtures", "demo", "topics.json"), "utf8")) as
    Record<string, Json>;
  const isle = pages.maps?.[0];
  assert.ok(isle?.layers);
  assert.equal(isle.now_topic, "isle.now");
  assert.equal(isle.seen_command, "isle.seen");
  const drawn: string[] = [];
  for (const layer of isle.layers) {
    const r = layerRules(isle, layer);
    assert.equal(r.width, 4096);
    const topic = readLayerBody(topics[layer.topic], r, true);
    const members = topic.parts.map((key) => readLayerBody(topics[`${layer.family}/${key}`], r, false));
    drawn.push(...layerItems(topic, members).map((i) => `${layer.id}:${i.id}`));
  }
  assert.deepEqual(drawn, ["harbour:harbour", "walk:round-the-harbour", "walk:to-the-north", "lanterns:harbour-mouth",
    "lanterns:fish-steps", "lanterns:old-crane", "lanterns:north-light", "names:high-moor", "names:harbour",
    "names:west-shore"]);
});
