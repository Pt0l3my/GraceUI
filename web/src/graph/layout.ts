// SPDX-License-Identifier: MIT
// layout.ts: a graph's layout (proposal 0020 §2.4), from its body alone and the same in both views: grace-view's
// graph_layout.cpp computes the same numbers, and fixtures/graph-cases.json holds them to it (its unit tests and
// grace_view_tests). The space sends no positions, so a node's place says nothing beyond its time, its kind, its group
// and its links (EldenNet's PAGES §4.6.4: "positions carry no meaning beyond time and links").
//
// - Time runs along x: each distinct play time in order, the gap to the next compressed by its square root, the axis
//   STEP × √(times − 1) long and centred on 0.
// - Round the axis: each group a direction of its own, the golden angle apart in the order the groups first appear
//   (so that a group seen later never moves one seen earlier); a node with no group takes its kind's direction,
//   half a turn round. Each kind a radius of its own, the first declared nearest the axis.
// - Nodes of one group and kind closer than NEAR along the axis are parted round it, PART apart on their circle, in
//   the order of their time and id: the first in place, then one side, then the other.
// - A node of a chain (1.30, proposal 0021 §2.2) sits on its chain's strand instead: each chain a direction the golden
//   angle apart and a radius of RING × √(c + 1) for the c-th chain in the order the chains first appear (their first
//   steps' order), so that strands spread evenly across the axis as a sunflower's seeds do, a later chain never moving
//   an earlier one; its steps of any kind on that one strand, the close ones parted round it as a cell's are.
// - A node's size grows with its links, so that a hub reads as one.
// Nothing here is random, and nothing moves once it is computed (invariant 14).

export const STEP = 2.4;
export const RING = 2;
export const NEAR = 0.75;
export const PART = 0.8;
export const GOLDEN = Math.PI * (3 - Math.sqrt(5));
export const ID = /^[a-z0-9._/-]{1,64}$/;

export interface LayoutNode {
  id: string;
  kind: string;
  t: number;
  group?: string;
  chain?: string;  // its chain's id (1.30): it sits on that chain's strand, its group unused
}

export interface LayoutLink {
  from: string;
  to: string;
}

export interface Placed {
  id: string;
  x: number;
  y: number;
  z: number;
  size: number;
}

export interface GraphLayout {
  nodes: Placed[];       // in order of time, then kind, then id
  chains: string[];      // the chains' ids in the order of their strands: of their first steps (1.30)
  axis: [number, number][];  // each distinct play time and its x, for the axis's ticks
  length: number;        // the axis's length
  radius: number;        // the outermost kind's radius
}

function before(a: LayoutNode, b: LayoutNode, kindOf: Map<string, number>): number {
  if (a.t !== b.t) {
    return a.t - b.t;
  }
  const ka = kindOf.get(a.kind)!;
  const kb = kindOf.get(b.kind)!;
  if (ka !== kb) {
    return ka - kb;
  }
  return a.id < b.id ? -1 : a.id > b.id ? 1 : 0;  // ids are ASCII: the same order as grace-view's bytes
}

// The nodes a layout takes: of a declared kind, an id of the protocol's form, a whole play time of 0 or more, a group
// of the id's form if any; the first of an id twice. The rest are left out, drawn nowhere and counted nowhere.
export function accepted(kinds: readonly string[], nodes: readonly LayoutNode[]): LayoutNode[] {
  const kindOf = new Set(kinds);
  const seen = new Set<string>();
  const out: LayoutNode[] = [];
  for (const n of nodes) {
    const badGroup = n.group !== undefined && (typeof n.group !== "string" || !ID.test(n.group));
    const badChain = n.chain !== undefined && (typeof n.chain !== "string" || !ID.test(n.chain));
    if (typeof n.id !== "string" || !ID.test(n.id) || !kindOf.has(n.kind) || !Number.isInteger(n.t) || n.t < 0 ||
        n.t > Number.MAX_SAFE_INTEGER || badGroup || badChain || seen.has(n.id)) {
      continue;
    }
    seen.add(n.id);
    out.push(n);
  }
  return out;
}

/**
 * Each chain's steps (1.30, proposal 0021 §2.1), in the order of `chains` (the layout's, its strands'): the places in
 * `nodes` (the layout's order) of the nodes naming it, in order of their time, then id. A chain's strand joins them in
 * that order, and its row lists them so; grace-view's graph_chain_steps gives the same.
 */
export function chainSteps(chains: readonly string[], nodes: readonly { id: string; t: number; chain?: string }[]):
    number[][] {
  const at = new Map(chains.map((c, i) => [c, i]));
  const out: number[][] = chains.map(() => []);
  nodes.forEach((n, i) => {
    const c = n.chain !== undefined ? at.get(n.chain) : undefined;
    if (c !== undefined) out[c]!.push(i);
  });
  for (const steps of out) {
    steps.sort((a, b) => nodes[a]!.t - nodes[b]!.t || (nodes[a]!.id < nodes[b]!.id ? -1 : 1));
  }
  return out;
}

export function layoutGraph(kinds: readonly string[], nodes: readonly LayoutNode[],
                            links: readonly LayoutLink[]): GraphLayout {
  const kindOf = new Map<string, number>();
  kinds.forEach((k, i) => { if (!kindOf.has(k)) kindOf.set(k, i); });
  const sorted = accepted(kinds, nodes).sort((a, b) => before(a, b, kindOf));
  if (sorted.length === 0) {
    return { nodes: [], chains: [], axis: [], length: 0, radius: 0 };
  }
  // Time along x.
  const times: number[] = [];
  for (const n of sorted) {
    if (times.length === 0 || times[times.length - 1] !== n.t) {
      times.push(n.t);
    }
  }
  const along: number[] = [0];
  for (let i = 1; i < times.length; ++i) {
    along.push(along[i - 1]! + Math.sqrt(times[i]! - times[i - 1]!));
  }
  const total = along[along.length - 1]!;
  const length = STEP * Math.sqrt(times.length - 1);
  const xOf = new Map<number, number>();
  const axis: [number, number][] = [];
  times.forEach((t, i) => {
    const x = total > 0 ? (along[i]! / total) * length - length / 2 : 0;
    xOf.set(t, x);
    axis.push([t, x]);
  });
  // Each group's direction, in the order the groups first appear.
  const groupOf = new Map<string, number>();
  for (const n of sorted) {
    if (n.group !== undefined && !groupOf.has(n.group)) {
      groupOf.set(n.group, groupOf.size);
    }
  }
  // Each chain's strand, in the order the chains first appear.
  const chainOf = new Map<string, number>();
  for (const n of sorted) {
    if (n.chain !== undefined && !chainOf.has(n.chain)) {
      chainOf.set(n.chain, chainOf.size);
    }
  }
  // Each node's links, at both ends; a link to a node left out, or to itself, counts for neither.
  const ids = new Set(sorted.map((n) => n.id));
  const degree = new Map<string, number>();
  for (const l of links) {
    if (l.from !== l.to && ids.has(l.from) && ids.has(l.to)) {
      degree.set(l.from, (degree.get(l.from) ?? 0) + 1);
      degree.set(l.to, (degree.get(l.to) ?? 0) + 1);
    }
  }
  // Place each, parting the close ones of one cell (group and kind, or chain).
  const runs = new Map<string, { start: number; count: number }>();
  let radius = 0;
  const placed: Placed[] = sorted.map((n) => {
    const k = kindOf.get(n.kind)!;
    const c = n.chain !== undefined ? chainOf.get(n.chain)! : -1;
    const r = c >= 0 ? RING * Math.sqrt(c + 1) : RING * (k + 1);
    radius = Math.max(radius, r);
    const x = xOf.get(n.t)!;
    const theta = c >= 0 ? c * GOLDEN : n.group !== undefined ? groupOf.get(n.group)! * GOLDEN : k * GOLDEN + Math.PI;
    const cell = c >= 0 ? `\u0001${n.chain}` : `${n.group ?? ""}\u0000${n.kind}`;
    const run = runs.get(cell);
    let count = 0;
    if (run !== undefined && x - run.start < NEAR) {
      count = run.count + 1;
      run.count = count;
    } else {
      runs.set(cell, { start: x, count: 0 });
    }
    const side = count === 0 ? 0 : count % 2 === 1 ? (count + 1) / 2 : -count / 2;
    const angle = theta + (side * PART) / r;
    const d = degree.get(n.id) ?? 0;
    return { id: n.id, x, y: r * Math.cos(angle), z: r * Math.sin(angle),
             size: 1 + 0.15 * Math.min(Math.log2(1 + d), 4) };
  });
  return { nodes: placed, chains: [...chainOf.keys()], axis, length, radius };
}
