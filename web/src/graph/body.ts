// SPDX-License-Identifier: MIT
// body.ts: a graph's declaration and its topic's body (proposal 0020 §2.1 to §2.3), read as the browser view draws
// them. What is not whole is left out, never guessed at: a node of a kind not declared, a node with a bad id or time,
// a link to a node the body does not hold. Nothing is drawn or counted that was not sent (invariant 2). A body may name
// parts, members of the graph's family drawn before its own (D364), as a map's trail does (D308).
import type { Json } from "../protocol.ts";
import { ID, accepted } from "./layout.ts";

export const MAX_NODES = 4096;
export const MAX_LINKS = 16384;
export const LABEL_MAX = 64;
export const TIP_MAX = 160;
export const MAX_PARTS = 64;  // the members a body's parts name (D364)
export const MAX_CHAINS = 256;  // a body's chains, across its parts (1.30)
export const TITLE_MAX = 80;
const PART_KEY = /^[a-z0-9._-]{1,32}$/;
const PICTURE_KEY = /^[a-z0-9._-]{1,64}$/;
const DEVICE = /^(con|prn|aux|nul|com[0-9]|lpt[0-9])$/;

/**
 * A picture key of a space's (1.31, D369's rule, as grace-pictures' valid_key): 1 to 64 of a-z, 0-9, '.', '_' and '-',
 * not "." or "..", which a URL would take for a folder, and not a name Windows keeps for a device before its first '.'.
 */
export function pictureKey(v: Json | undefined): v is string {
  return typeof v === "string" && PICTURE_KEY.test(v) && v !== "." && v !== ".." &&
         !DEVICE.test(v.split(".", 1)[0] ?? "");
}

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
  family: string | null;        // the body's parts are this family's members <family>/<key> (D364)
}

export interface GraphNode {
  id: string;
  kind: string;
  label: string;
  t: number;
  group?: string;
  chain?: string;  // its chain's id, one the bodies hold (1.30)
  detail?: string;
  tip?: string;
  image?: string;  // a picture key of its space's (1.31): its face, where the picture is there to show
}

/** A chain (1.30, proposal 0021 §2.1): its steps are the nodes naming it, in order of time, then id. */
export interface GraphChain {
  id: string;
  title: string;
  kind: string;     // one of the graph's kinds: its tone, icon and legend entry
  detail?: string;  // a member of the graph's detail family
}

export interface GraphLink {
  from: string;
  to: string;
  kind: string;
}

export interface GraphBody {
  nodes: GraphNode[];
  links: GraphLink[];
  chains: GraphChain[];  // as declared, the first of an id; a chain no node names has no strand or row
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
  const family = typeof v.family === "string" && ID.test(v.family) && v.family !== detailFamily ? v.family : null;
  return { id: v.id, name: typeof v.name === "string" ? v.name : v.id, kinds, links, time, detailFamily, family };
}

/**
 * The members a graph's topic body names as its parts (D364), in its order: `<family>/<key>` for each key of 1 to 32
 * of a-z, 0-9, '.', '_' and '-', once, at most 64; none for a graph without a family.
 */
export function graphParts(info: GraphInfo, body: Json | undefined): string[] {
  const out: string[] = [];
  if (info.family === null || !isObject(body) || !Array.isArray(body.parts)) {
    return out;
  }
  for (const key of body.parts) {
    if (out.length === MAX_PARTS) break;
    const member = typeof key === "string" && PART_KEY.test(key) ? `${info.family}/${key}` : null;
    if (member !== null && !out.includes(member)) out.push(member);
  }
  return out;
}

/** One body's list, or none. */
function listOf(body: Json | undefined, name: "nodes" | "links" | "chains"): Json[] {
  return isObject(body) && Array.isArray(body[name]) ? body[name] : [];
}

/**
 * A body's nodes and links, those whole and within the limits; the rest left out. `parts` are the bodies of the
 * members its parts name, in their order (one not yet published, undefined): their nodes and links come first, then
 * the topic's own, an id seen before left out and the limits counted across them all (D364); a link may join nodes of
 * two bodies. Chains (1.30): at most 256 across the bodies, each {id, title, kind, detail?} whole, the first of an id;
 * a node's `chain` that is not a string leaves the node out, as a bad group does, and one no chain holds is let go.
 * A node's `image` (1.31) is a picture key, or let go.
 */
export function readGraphBody(info: GraphInfo, body: Json | undefined,
                              parts: readonly (Json | undefined)[] = []): GraphBody {
  if (!isObject(body)) {
    return { nodes: [], links: [], chains: [] };
  }
  const bodies = [...parts, body];
  const kindIds = new Set(info.kinds.map((k) => k.id));
  const chains: GraphChain[] = [];
  const chainIds = new Set<string>();
  for (const c of bodies.flatMap((b) => listOf(b, "chains")).slice(0, MAX_CHAINS)) {
    if (!isObject(c)) continue;
    const title = words(c.title, TITLE_MAX);
    if (title === null || typeof c.id !== "string" || !ID.test(c.id) || typeof c.kind !== "string" ||
        !kindIds.has(c.kind) || chainIds.has(c.id)) {
      continue;
    }
    const chain: GraphChain = { id: c.id, title, kind: c.kind };
    if (info.detailFamily !== null && typeof c.detail === "string" && ID.test(c.detail)) chain.detail = c.detail;
    chainIds.add(c.id);
    chains.push(chain);
  }
  const raw: GraphNode[] = [];
  for (const n of bodies.flatMap((b) => listOf(b, "nodes")).slice(0, MAX_NODES)) {
    if (!isObject(n)) continue;
    const label = words(n.label, LABEL_MAX);
    if (label === null || typeof n.id !== "string" || typeof n.kind !== "string" || typeof n.t !== "number") continue;
    const node: GraphNode = { id: n.id, kind: n.kind, label, t: n.t };
    if (n.group !== undefined) {
      if (typeof n.group !== "string") continue;
      node.group = n.group;
    }
    if (n.chain !== undefined) {
      if (typeof n.chain !== "string") continue;
      node.chain = n.chain;
    }
    if (info.detailFamily !== null && typeof n.detail === "string" && ID.test(n.detail)) node.detail = n.detail;
    const tip = words(n.tip, TIP_MAX);
    if (tip !== null) node.tip = tip;
    if (pictureKey(n.image)) node.image = n.image;  // a key that is not one is let go: the node keeps its body
    raw.push(node);
  }
  const nodes = accepted(info.kinds.map((k) => k.id), raw) as GraphNode[];  // the same nodes the layout takes
  for (const n of nodes) {
    if (n.chain !== undefined && !chainIds.has(n.chain)) delete n.chain;  // kept, on no strand
  }
  const kept = new Set(nodes.map((n) => n.id));
  const linkKinds = new Set(info.links.map((l) => l.id));
  const links: GraphLink[] = [];
  for (const l of bodies.flatMap((b) => listOf(b, "links")).slice(0, MAX_LINKS)) {
    if (isObject(l) && typeof l.from === "string" && typeof l.to === "string" && typeof l.kind === "string" &&
        kept.has(l.from) && kept.has(l.to) && l.from !== l.to && linkKinds.has(l.kind)) {
      links.push({ from: l.from, to: l.to, kind: l.kind });
    }
  }
  return { nodes, links, chains };
}
