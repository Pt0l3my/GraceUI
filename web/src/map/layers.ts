// SPDX-License-Identifier: MIT
// layers.ts: a map's layers (§4.13, D307 to D310): the items a space published in each layer's topic, and in the
// members its parts name, read by the rules both views keep. Pure. grace-view's map_layers.cpp does the same, and both
// run fixtures/map-layer-cases.json: an item that breaks a rule of a field it has is left out, never mended (the lint
// refuses it in a space's fixtures); a field neither view knows is ignored.
import type { Json, MapInfo, MapLayer, MapLayerKind } from "../protocol.ts";

export const LAYER_ITEMS = 4096;  // a layer's items, counted across its parts (D307, D308)
export const ITEM_POINTS = 256;   // a line's or an area's points
export const LAYER_PARTS = 64;    // the members a lines layer's parts name (D308)
export const TIP_BYTES = 160;     // a tooltip, one line
export const LABEL_BYTES = 64;    // a mark's label, or a label's text

export type ItemSize = "small" | "normal" | "large";

/** A point in level 0's pixels (x to the east, y to the south); a line's point may carry its own time. */
export interface MapPoint { x: number; y: number; t?: number }

/** One item of a layer, as its space published it. */
export interface MapItem {
  id: string;
  points: MapPoint[];
  text: string;    // a mark's label, or a label's text; "" for none
  tip: string;     // its tooltip; "" for none
  detail: string;  // the key of its member in the layer's detail family; "" for none
  t?: number;      // play seconds when it happened (D309)
  fresh: boolean;  // "new": it flares once when the map opens (D310)
  fade: boolean;   // a line's older points drawn fainter (D89)
  size: ItemSize;
}

/** What one body holds: its items kept, in order, and for a lines layer with a family the keys its parts name. */
export interface LayerBody { items: MapItem[]; parts: string[] }

/** The rules for one layer: its kind, level 0's grid in pixels, and whether it has a detail family and parts. */
export interface LayerRules { kind: MapLayerKind; width: number; height: number; detail: boolean; parts: boolean }

export function layerRules(map: MapInfo, layer: MapLayer): LayerRules {
  const grid = map.levels[0]?.tiles ?? [];
  return {
    kind: layer.kind,
    width: grid.length === 2 ? (grid[0] ?? 0) * 256 : 0,
    height: grid.length === 2 ? (grid[1] ?? 0) * 256 : 0,
    detail: layer.detail_family !== undefined,
    parts: layer.family !== undefined && layer.kind === "lines",
  };
}

const KEY = /^[a-z0-9._-]{1,32}$/;
const encoder = new TextEncoder();

function bytes(text: string): number {
  return encoder.encode(text).length;
}

function isObject(v: Json | undefined): v is { [k: string]: Json } {
  return typeof v === "object" && v !== null && !Array.isArray(v);
}

function finite(v: Json | undefined): v is number {
  return typeof v === "number" && Number.isFinite(v);
}

// A string of 1 to `max` bytes; with `oneLine`, no line break or tab in it.
function words(v: Json | undefined, max: number, oneLine: boolean): string | null {
  if (typeof v !== "string" || v.length === 0 || bytes(v) > max) {
    return null;
  }
  return oneLine && /[\n\r\t]/.test(v) ? null : v;
}

function point(v: Json | undefined, rules: LayerRules, timed: boolean): MapPoint | null {
  if (!Array.isArray(v) || v.length < 2 || v.length > (timed ? 3 : 2)) {
    return null;
  }
  const [x, y, t] = v;
  if (!finite(x) || !finite(y) || x < 0 || y < 0 || x > rules.width || y > rules.height) {
    return null;  // outside level 0's grid (D307)
  }
  if (v.length === 3) {
    return finite(t) && t >= 0 ? { x, y, t } : null;
  }
  return { x, y };
}

function orient(p: MapPoint, q: MapPoint, r: MapPoint): number {
  return Math.sign((q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x));
}

function onSegment(p: MapPoint, q: MapPoint, r: MapPoint): boolean {
  return Math.min(p.x, q.x) <= r.x && r.x <= Math.max(p.x, q.x) && Math.min(p.y, q.y) <= r.y &&
    r.y <= Math.max(p.y, q.y);
}

function segmentsCross(a: MapPoint, b: MapPoint, c: MapPoint, d: MapPoint): boolean {
  const o1 = orient(a, b, c);
  const o2 = orient(a, b, d);
  const o3 = orient(c, d, a);
  const o4 = orient(c, d, b);
  if (o1 !== o2 && o3 !== o4) {
    return true;
  }
  return (o1 === 0 && onSegment(a, b, c)) || (o2 === 0 && onSegment(a, b, d)) || (o3 === 0 && onSegment(c, d, a)) ||
    (o4 === 0 && onSegment(c, d, b));
}

/** Whether `points` are one simple polygon: no two edges cross or touch, but neighbours at their shared corner. */
export function simplePolygon(points: MapPoint[]): boolean {
  const n = points.length;
  if (n < 3) {
    return false;
  }
  for (let i = 0; i < n; ++i) {
    const a = points[i] as MapPoint;
    const b = points[(i + 1) % n] as MapPoint;
    if (a.x === b.x && a.y === b.y) {
      return false;
    }
    for (let j = i + 1; j < n; ++j) {
      if ((j + 1) % n === i || j === (i + 1) % n) {
        continue;  // neighbours share a corner
      }
      if (segmentsCross(a, b, points[j] as MapPoint, points[(j + 1) % n] as MapPoint)) {
        return false;
      }
    }
  }
  return true;
}

// One item, or null where it breaks a rule of a field it has.
function readItem(v: Json, rules: LayerRules): MapItem | null {
  if (!isObject(v)) {
    return null;
  }
  const id = words(v["id"], 64, false);
  if (id === null) {
    return null;
  }
  const item: MapItem = { id, points: [], text: "", tip: "", detail: "", fresh: false, fade: false, size: "normal" };
  if ("tip" in v) {
    const tip = words(v["tip"], TIP_BYTES, true);
    if (tip === null) {
      return null;
    }
    item.tip = tip;
  }
  if ("detail" in v) {
    const detail = v["detail"];
    if (!rules.detail || typeof detail !== "string" || !KEY.test(detail)) {
      return null;
    }
    item.detail = detail;
  }
  if ("t" in v) {
    const t = v["t"];
    if (!finite(t) || t < 0) {
      return null;
    }
    item.t = t;
  }
  if ("new" in v) {
    if (typeof v["new"] !== "boolean") {
      return null;
    }
    item.fresh = v["new"];
  }
  const kind = rules.kind;
  if (kind === "marks" || kind === "labels") {
    if ("size" in v) {
      const size = v["size"];
      if (size !== "small" && size !== "normal" && size !== "large") {
        return null;
      }
      item.size = size;
    }
    const at = point(v["at"], rules, false);
    if (at === null) {
      return null;
    }
    item.points.push(at);
  }
  if (kind === "marks") {
    if ("label" in v) {
      const label = words(v["label"], LABEL_BYTES, false);
      if (label === null) {
        return null;
      }
      item.text = label;
    }
  } else if (kind === "labels") {
    const text = words(v["text"], LABEL_BYTES, true);
    if (text === null) {
      return null;
    }
    item.text = text;
  } else {
    const low = kind === "lines" ? 2 : 3;
    const points = v["points"];
    if (!Array.isArray(points) || points.length < low || points.length > ITEM_POINTS) {
      return null;
    }
    for (const each of points) {
      const p = point(each, rules, kind === "lines");
      if (p === null) {
        return null;
      }
      item.points.push(p);
    }
    if (kind === "lines") {
      if ("fade" in v) {
        if (typeof v["fade"] !== "boolean") {
          return null;
        }
        item.fade = v["fade"];
      }
    } else if (!simplePolygon(item.points)) {
      return null;
    }
  }
  return item;
}

/**
 * One body of a layer (its topic's, or a part's member): the items that keep every rule, in the order given. `parts`
 * only from the topic's own body, and only where the layer has a family.
 */
export function readLayerBody(body: Json | undefined, rules: LayerRules, topic: boolean): LayerBody {
  const out: LayerBody = { items: [], parts: [] };
  if (!isObject(body)) {
    return out;
  }
  const items = body["items"];
  if (Array.isArray(items)) {
    for (const each of items) {
      if (out.items.length === LAYER_ITEMS) {
        break;
      }
      const item = readItem(each, rules);
      if (item !== null) {
        out.items.push(item);
      }
    }
  }
  const parts = body["parts"];
  if (topic && rules.parts && Array.isArray(parts)) {
    for (const key of parts) {
      if (out.parts.length === LAYER_PARTS) {
        break;
      }
      if (typeof key === "string" && KEY.test(key) && !out.parts.includes(key)) {
        out.parts.push(key);
      }
    }
  }
  return out;
}

/**
 * A layer's items as drawn: each part's member's in the order the parts name them (an unpublished one, null, skipped),
 * then the topic's own; an id seen before in the layer is left out, and so is everything past the 4096th.
 */
export function layerItems(topic: LayerBody, members: (LayerBody | null)[]): MapItem[] {
  const out: MapItem[] = [];
  const seen = new Set<string>();
  const take = (body: LayerBody): void => {
    for (const item of body.items) {
      if (out.length === LAYER_ITEMS) {
        return;
      }
      if (!seen.has(item.id)) {
        seen.add(item.id);
        out.push(item);
      }
    }
  };
  for (const member of members) {
    if (member !== null) {
      take(member);
    }
  }
  take(topic);
  return out;
}

/**
 * The timeline (D309): the points of an item drawn at `time`, or null for nothing. An item without `t`, or whose `t`
 * is at or before `time`, is drawn; a line's point takes its own `t`, else the point's before it, else its item's; a
 * line is drawn to its last point by `time`, and not at all with fewer than two.
 */
export function itemAt(item: MapItem, kind: MapLayerKind, time: number): MapPoint[] | null {
  if (item.t !== undefined && item.t > time) {
    return null;
  }
  if (kind !== "lines") {
    return item.points.length > 0 ? item.points : null;
  }
  const out: MapPoint[] = [];
  let last = item.t;
  for (const p of item.points) {
    if (p.t !== undefined) {
      last = p.t;
    }
    if (last !== undefined && last > time) {
      break;
    }
    out.push(p);
  }
  return out.length >= 2 ? out : null;
}

/** Whether items carry any time, so the map shows its timeline; with the earliest and the latest. */
export function itemsTimed(items: MapItem[]): { first: number; last: number } | null {
  let span: { first: number; last: number } | null = null;
  const note = (t: number): void => {
    span = span === null ? { first: t, last: t } : { first: Math.min(span.first, t), last: Math.max(span.last, t) };
  };
  for (const item of items) {
    if (item.t !== undefined) {
      note(item.t);
    }
    for (const p of item.points) {
      if (p.t !== undefined) {
        note(p.t);
      }
    }
  }
  return span;
}

/** Play seconds as the timeline says them: "2 h 05 min", "12 min", "40 s". */
export function playTime(seconds: number): string {
  const s = Math.max(0, Math.floor(seconds));
  const h = Math.floor(s / 3600);
  const m = Math.floor((s % 3600) / 60);
  if (h > 0) return `${h} h ${String(m).padStart(2, "0")} min`;
  if (m > 0) return `${m} min`;
  return `${s} s`;
}
