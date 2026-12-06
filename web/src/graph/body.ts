// SPDX-License-Identifier: MIT
// body.ts: a graph's declaration and its topic's body (proposal 0020 §2.1 to §2.3), read as the browser view draws
// them. What is not whole is left out, never guessed at: a node of a kind not declared, a node with a bad id or time,
// a link to a node the body does not hold. Nothing is drawn or counted that was not sent (invariant 2).
import type { Json } from "../protocol.ts";
import { ID, accepted } from "./layout.ts";

export const MAX_NODES = 4096;
export const MAX_LINKS = 16384;
export const LABEL_MAX = 64;
export const TIP_MAX = 160;

export interface GraphKind {
  id: string;
  name: string;
  icon: string;
  shown: boolean;  // false: kept out of the drawing until the player adds it in the legend
}

export interface GraphLinkKind {
  id: string;
  name: string;
  style: "line" | "thread";
}

export interface GraphInfo {
  id: string;
  name: string;
  kinds: GraphKind[];
  links: GraphLinkKind[];
  time: string;                 // the time axis's words
  detailFamily: string | null;  // a node's detail is this family's member <node.detail> (D361)
}

export interface GraphNode {
  id: string;
  kind: string;
  label: string;
  t: number;
  group?: string;
  detail?: string;
  tip?: string;
}

export interface GraphLink {
  from: string;
  to: string;
  kind: string;
}

export interface GraphBody {
  nodes: GraphNode[];
  links: GraphLink[];
}

function isObject(v: Json | undefined): v is { [k: string]: Json } {
  return typeof v === "object" && v !== null && !Array.isArray(v);
}

/** Words of one line, at most `max` characters, or nothing. */
function words(v: Json | undefined, max: number): string | null {
  if (typeof v !== "string" || v.length === 0 || /[\r\n]/.test(v) || Array.from(v).length > max) {
    return null;
  }
  return v;
}

/** A space's declared graph, as its page data holds it; null when it is not whole. */
export function readGraphInfo(v: Json | undefined): GraphInfo | null {
  if (!isObject(v) || typeof v.id !== "string" || !/^[a-z0-9._-]{1,32}$/.test(v.id)) {
    return null;
  }
  const kinds: GraphKind[] = [];
  for (const k of Array.isArray(v.kinds) ? v.kinds : []) {
    if (isObject(k) && typeof k.id === "string" && ID.test(k.id) && typeof k.name === "string" &&
        typeof k.icon === "string" && !kinds.some((x) => x.id === k.id)) {
      kinds.push({ id: k.id, name: k.name, icon: k.icon, shown: k.shown !== false });
    }
  }
  const links: GraphLinkKind[] = [];
  for (const l of Array.isArray(v.links) ? v.links : []) {
    if (isObject(l) && typeof l.id === "string" && ID.test(l.id) && typeof l.name === "string" &&
        !links.some((x) => x.id === l.id)) {
      links.push({ id: l.id, name: l.name, style: l.style === "thread" ? "thread" : "line" });
    }
  }
  if (kinds.length === 0) {
    return null;
  }
  const time = typeof v.time === "string" && v.time.length > 0 ? v.time : "Play time";
  const detailFamily = typeof v.detail_family === "string" && ID.test(v.detail_family) ? v.detail_family : null;
  return { id: v.id, name: typeof v.name === "string" ? v.name : v.id, kinds, links, time, detailFamily };
}

/** A body's nodes and links, those whole and within the limits; the rest left out. */
export function readGraphBody(info: GraphInfo, body: Json | undefined): GraphBody {
  if (!isObject(body)) {
    return { nodes: [], links: [] };
  }
  const raw: GraphNode[] = [];
  for (const n of Array.isArray(body.nodes) ? body.nodes.slice(0, MAX_NODES) : []) {
    if (!isObject(n)) continue;
    const label = words(n.label, LABEL_MAX);
    if (label === null || typeof n.id !== "string" || typeof n.kind !== "string" || typeof n.t !== "number") continue;
    const node: GraphNode = { id: n.id, kind: n.kind, label, t: n.t };
    if (n.group !== undefined) {
      if (typeof n.group !== "string") continue;
      node.group = n.group;
    }
    if (info.detailFamily !== null && typeof n.detail === "string" && ID.test(n.detail)) node.detail = n.detail;
    const tip = words(n.tip, TIP_MAX);
    if (tip !== null) node.tip = tip;
    raw.push(node);
  }
  const nodes = accepted(info.kinds.map((k) => k.id), raw) as GraphNode[];  // the same nodes the layout takes
  const kept = new Set(nodes.map((n) => n.id));
  const linkKinds = new Set(info.links.map((l) => l.id));
  const links: GraphLink[] = [];
  for (const l of Array.isArray(body.links) ? body.links.slice(0, MAX_LINKS) : []) {
    if (isObject(l) && typeof l.from === "string" && typeof l.to === "string" && typeof l.kind === "string" &&
        kept.has(l.from) && kept.has(l.to) && l.from !== l.to && linkKinds.has(l.kind)) {
      links.push({ from: l.from, to: l.to, kind: l.kind });
    }
  }
  return { nodes, links };
}
