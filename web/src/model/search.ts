// SPDX-License-Identifier: MIT
// search.ts: global search, GraceUI's part (DESIGN §4.3): page names and descriptions, and every setting's label,
// synonyms, help and key, across every space the view shows, each result with its breadcrumb and its space; and since 1.43
// the things of a space's own, such as people, which it publishes for the search (D508). Only what a space published is
// indexed (invariants 1 and 2). A setting grace-view's search finds (label, synonym or key) is always
// found here too, and in this order: one golden, search.txt, holds both (page_view.cpp's search, D388).
import type { Json, JsonObject, Setting, SpacePages } from "../protocol.ts";
import { fold, plain, typedWords } from "./fold.ts";
import { categoryOf, pageById } from "./layout.ts";

export interface SearchSpace {
  id: string;
  name: string;
  pages: SpacePages;
  settings: Setting[];
  things?: Find[];  // the space's own, while the search is open (D508)
}

/** A thing of a space's own (1.43, D508): its label is shown and searched, its other words searched alone. */
export interface Find {
  id: string;
  label: string;
  note: string;
  also: string[];
  page: string;
  row: string;
}

export interface SearchResult {
  kind: "page" | "setting" | "thing";
  space: string;
  spaceName: string;
  page: string;
  key?: string;
  thing?: string;  // a thing's id, and the row of its page's list that is it ("" for none)
  row?: string;
  label: string;
  /** Category › Page, and the setting's label for a setting. */
  breadcrumb: string[];
  /** 0 a page's name, 1 a thing's label, 2 a setting's label, 3 a thing's other words, 4 a setting's synonyms or key, 5
   * its help or a page's description. */
  rank: number;
}

export const MAX_RESULTS = 20;

/** How well `words` are found in something: each by the best of its texts that holds it, all by the worst of them; -1
 * where one is in none (D537). */
function rankOf(words: readonly string[], texts: readonly (readonly [rank: number, text: string | undefined])[]): number {
  const held = texts.filter(([, text]) => text !== undefined).map(([rank, text]) => [rank, plain(text!)] as const);
  let worst = -1;
  for (const word of words) {
    const best = Math.min(...held.filter(([, text]) => text.includes(word)).map(([rank]) => rank));
    if (best === Infinity) {
      return -1;
    }
    worst = Math.max(worst, best);
  }
  return worst;
}

const MOST_THINGS = 1000;

/** The things in a space's topic's body (D508), as the game's menu reads them: each with an id, a label and a page. */
export function findsIn(body: JsonObject | undefined): Find[] {
  const rows: Json[] = Array.isArray(body?.rows) ? body.rows : [];
  const bytes = (text: string) => new TextEncoder().encode(text).length;
  const out: Find[] = [];
  for (const row of rows) {
    if (out.length >= MOST_THINGS) {
      break;
    }
    if (typeof row !== "object" || row === null || Array.isArray(row)) {
      continue;
    }
    const words = (name: string): string => {
      const v = row[name];
      return typeof v === "string" ? v : typeof v === "number" ? String(v) : "";
    };
    const f: Find = { id: words("id"), label: words("label"), note: words("note"), page: words("page"), row: words("row"),
                      also: Array.isArray(row.also) ? row.also.filter((w): w is string => typeof w === "string").slice(0, 16) : [] };
    if (f.id !== "" && f.label !== "" && bytes(f.label) <= 200 && bytes(f.note) <= 200) {
      out.push(f);
    }
  }
  return out;
}

export function search(spaces: SearchSpace[], query: string, limit = MAX_RESULTS): SearchResult[] {
  const words = typedWords(query, plain);
  if (words.length === 0) {
    return [];
  }
  const results: SearchResult[] = [];
  for (const space of spaces) {
    for (const page of space.pages.pages) {
      const category = categoryOf(space.pages, page);
      const crumbs = category && category.name !== page.name ? [category.name, page.name] : [page.name];  // once (D387)
      const rank = rankOf(words, [[0, page.name], [5, page.description]]);
      if (rank >= 0) {
        results.push({ kind: "page", space: space.id, spaceName: space.name, page: page.id, label: page.name,
                       breadcrumb: crumbs, rank });
      }
    }
    for (const s of space.settings) {
      const home = pageById(space.pages, s.home);
      if (!home) {
        continue;  // a setting with no page in the view is not shown, so it is not found either
      }
      const rank = rankOf(words, [[2, s.label], ...(s.synonyms ?? []).map((w) => [4, w] as const), [4, s.key], [5, s.help]]);
      if (rank < 0) {
        continue;
      }
      const category = categoryOf(space.pages, home);
      const crumbs = category && category.name !== home.name ? [category.name, home.name, s.label] : [home.name, s.label];
      results.push({ kind: "setting", space: space.id, spaceName: space.name, page: home.id, key: s.key, label: s.label,
                     breadcrumb: crumbs, rank });
    }
    for (const f of space.things ?? []) {
      const page = pageById(space.pages, f.page);
      const rank = rankOf(words, [[1, f.label], ...f.also.map((w) => [3, w] as const)]);
      if (page && rank >= 0) {  // a thing whose page is not in the view is not found
        results.push({ kind: "thing", space: space.id, spaceName: space.name, page: page.id, thing: f.id, row: f.row,
                       label: f.label, breadcrumb: [f.note !== "" ? f.note : page.name], rank });
      }
    }
  }
  // By rank, then by label as grace-view sorts its hits (byte order), then by space; stable otherwise.
  results.sort((a, b) => a.rank - b.rank || (a.label < b.label ? -1 : a.label > b.label ? 1 : 0) ||
                         (a.space < b.space ? -1 : a.space > b.space ? 1 : 0));
  return results.slice(0, limit);
}

/** grace-view's own hits for a query: settings whose label, synonyms or key hold it, sorted by label. */
export function gameViewHits(settings: Setting[], query: string): string[] {
  const q = fold(query);
  if (q.length === 0) {
    return [];
  }
  return settings
    .filter((s) => fold(s.label).includes(q) || s.key.includes(q) ||
                   (s.synonyms ?? []).some((w) => fold(w).includes(q)))
    .sort((a, b) => (a.label < b.label ? -1 : a.label > b.label ? 1 : 0))
    .map((s) => s.key);
}
