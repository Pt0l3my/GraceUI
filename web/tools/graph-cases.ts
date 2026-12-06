// SPDX-License-Identifier: MIT
// graph-cases.ts: fills in fixtures/graph-cases.json's expected layouts from web/src/graph/layout.ts, the reference
// (proposal 0020 §2.4), so that grace-view's graph_layout.cpp is held to the same numbers.
//
//     node tools/graph-cases.ts           check that every case's `expect` is what the layout gives
//     node tools/graph-cases.ts --update  write them
import { readFileSync, writeFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { layoutGraph, type GraphLayout, type LayoutLink, type LayoutNode } from "../src/graph/layout.ts";

const FILE = fileURLToPath(new URL("../../fixtures/graph-cases.json", import.meta.url));

interface Case {
  name: string;
  kinds: string[];
  nodes: LayoutNode[];
  links: LayoutLink[];
  expect?: unknown;
}

function round(x: number): number {
  const r = Math.round(x * 1e6) / 1e6;
  return Object.is(r, -0) ? 0 : r;
}

export function expected(c: Case): unknown {
  const l: GraphLayout = layoutGraph(c.kinds, c.nodes, c.links);
  return {
    length: round(l.length),
    radius: round(l.radius),
    axis: l.axis.map(([t, x]) => [t, round(x)]),
    nodes: l.nodes.map((n) => [n.id, round(n.x), round(n.y), round(n.z), round(n.size)]),
    ...(l.chains.length > 0 ? { chains: l.chains } : {}),  // the strands' order (1.30), where a case has chains
  };
}

const doc = JSON.parse(readFileSync(FILE, "utf8")) as { about: string; cases: Case[] };
let differ = 0;
for (const c of doc.cases) {
  const want = expected(c);
  if (JSON.stringify(want) !== JSON.stringify(c.expect)) {
    ++differ;
    if (!process.argv.includes("--update")) {
      console.error(`graph-cases: ${c.name}: its expect is not what the layout gives`);
    }
    c.expect = want;
  }
}
if (process.argv.includes("--update")) {
  const body = doc.cases.map((c) => "    " + JSON.stringify(c)).join(",\n");
  writeFileSync(FILE, `{\n  "about": ${JSON.stringify(doc.about)},\n  "cases": [\n${body}\n  ]\n}\n`);
  console.log(`graph-cases: wrote ${doc.cases.length} cases (${differ} changed)`);
} else if (differ > 0) {
  process.exit(1);
} else {
  console.log(`graph-cases: ${doc.cases.length} cases agree`);
}
