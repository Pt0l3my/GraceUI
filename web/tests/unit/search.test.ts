// SPDX-License-Identifier: MIT
// Global search (§4.3): grace-view's hits (view_tests.cpp's search case) always found and first among settings; pages
// by name and description; help; breadcrumbs; every space badged; nothing a view does not show.
import { test } from "node:test";
import assert from "node:assert/strict";
import { findsIn, gameViewHits, search } from "../../src/model/search.ts";
import type { SearchSpace } from "../../src/model/search.ts";
import { builtinSpaces, goldenLines } from "../support/fixtures.ts";

const spaces: SearchSpace[] = builtinSpaces().map((s) => ({
  id: s.pages.space, name: s.pages.name, pages: s.pages, settings: s.settings.settings,
  things: s.pages.finds ? findsIn(s.topics?.[s.pages.finds.topic]) : [],
}));
const graceui = spaces[0];
assert.ok(graceui);

test("grace-view's own cases", () => {
  assert.deepEqual(gameViewHits(graceui.settings, "contrast"), ["ui.menu.theme"]);
  assert.equal(gameViewHits(graceui.settings, "PORT").length, 1);
  assert.equal(gameViewHits(graceui.settings, "dashboard.").length, 3);
  assert.deepEqual(gameViewHits(graceui.settings, ""), []);
  const hits = search([graceui], "contrast").filter((r) => r.kind === "setting");
  assert.equal(hits[0]?.key, "ui.menu.theme");
  assert.equal(hits[0]?.page, "graceui.menu");
  assert.deepEqual(search(spaces, ""), []);
  assert.deepEqual(search(spaces, "   "), []);
});

test("every query finds what grace-view finds, ranked before help-only matches", () => {
  for (const query of ["light", "gap", "key", "shield", "port", "lantern.", "wick", "menu", "Size", "x"]) {
    for (const space of spaces) {
      const ours = search([space], query, 1000).filter((r) => r.kind === "setting");
      const theirs = gameViewHits(space.settings, query);
      const first = ours.filter((r) => r.rank <= 4).map((r) => r.key);
      assert.deepEqual([...first].sort(), [...theirs].sort(), `${space.id} "${query}"`);
      const lastStrong = Math.max(-1, ...ours.map((r, i) => (r.rank <= 4 ? i : -1)));
      const firstWeak = ours.findIndex((r) => r.rank > 4);
      assert.ok(firstWeak === -1 || firstWeak > lastStrong, "label, synonym and key matches come first");
    }
  }
});

test("pages by name and description, settings by help, each with its breadcrumb and its space", () => {
  const behaviour = search(spaces, "behaviour");
  assert.equal(behaviour[0]?.kind, "page");
  assert.equal(behaviour[0]?.page, "demo.behaviour");
  assert.deepEqual(behaviour[0]?.breadcrumb, ["Lanterns", "Behaviour"]);
  assert.equal(behaviour[0]?.spaceName, "Demo space");
  const theme = search(spaces, "theme").find((r) => r.key === "ui.menu.theme");
  assert.deepEqual(theme?.breadcrumb, ["GraceUI", "Menu", "Theme"]);
  const byHelp = search(spaces, "glimmer");
  assert.equal(byHelp[0]?.key, "lantern.brightness");
  assert.equal(byHelp[0]?.rank, 5);
  const byDescription = search(spaces, "connected");
  assert.ok(byDescription.some((r) => r.kind === "page" && r.page === "graceui.browser"));
});

test("a setting whose home is not in the view is not found", () => {
  const demo = spaces[1];
  assert.ok(demo);
  const pages = { ...demo.pages, pages: demo.pages.pages.filter((p) => p.id !== "demo.festival") };
  const hits = search([{ ...demo, pages }], "festival");
  assert.deepEqual(hits, []);
});

test("what search finds and in which order, as the in-game view's golden has it (D388)", () => {
  const ours: string[] = [];
  for (const line of goldenLines("search.txt")) {
    const [, id, query] = /^(\S+) "([^"]*)":/.exec(line)!;
    const space = spaces.find((s) => s.id === id)!;
    const only = new Set(space.pages.pages.filter((p) => p.browser_only === true).map((p) => p.id));  // absent in game
    const hits = search([space], query!, 1000).filter((r) => !only.has(r.page)).map((r) => ` ${r.rank}:${r.kind === "page" ? `page:${r.page}` : r.kind === "thing" ? `thing:${r.thing}` : r.key}`);
    ours.push(`${id} "${query}":${hits.join("")}`);
  }
  assert.ok(ours.length >= 30);
  assert.deepEqual(ours, goldenLines("search.txt"));
});

test("a space's own things: by their label, then by their other words, never shown; and none on a page that is not there (D508)", () => {
  const demo = spaces[1]!;
  const ivo = search(spaces, "ÍVO");
  assert.deepEqual(ivo.map((r) => [r.kind, r.thing, r.page, r.row, r.label]), [["thing", "folk.ivo", "demo.folk", "ivo", "Ivo Farrow"]]);
  assert.deepEqual(ivo[0]?.breadcrumb, ["The folk"].map(() => demo.pages.pages.find((p) => p.id === "demo.folk")!.name));
  const mother = search(spaces, "mother croft");
  assert.deepEqual(mother.map((r) => r.label), ["Mabel Croft"]);
  assert.equal(mother[0]?.rank, 3);
  assert.deepEqual(search(spaces, "harbour mouth")[0]?.breadcrumb, ["Lamps"]);
  const without = { ...demo, pages: { ...demo.pages, pages: demo.pages.pages.filter((p) => p.id !== "demo.folk") } };
  assert.deepEqual(search([without], "ivo"), []);
  // Two of one label, a page each, stand together, as the space gave them.
  const two = { ...demo, things: ["a", "b", "c"].map((id, i) => (
    { id, label: i === 1 ? "Other Ivo" : "Ivo", note: id, also: [], page: "demo.folk", row: "ivo" })) };
  assert.deepEqual(search([two], "ivo").map((r) => r.thing), ["a", "c", "b"]);
});

test("a body with things that are none: each left out alone, at most 1000 kept (D508)", () => {
  assert.deepEqual(findsIn(undefined), []);
  assert.deepEqual(findsIn({ rows: "all" }), []);
  const bad = [null, 3, [], { id: "a" }, { label: "A" }, { id: "b", label: "x".repeat(201), page: "p" }, { id: 7, label: "Seven", page: "p", also: [1, "vii"] }];
  assert.deepEqual(findsIn({ rows: bad }), [{ id: "7", label: "Seven", note: "", also: ["vii"], page: "p", row: "" }]);
  assert.equal(findsIn({ rows: Array.from({ length: 1200 }, (_, i) => ({ id: `t${i}`, label: "T", page: "p" })) }).length, 1000);
});

test("a page whose category has its own name is named once in its breadcrumb (D387)", () => {
  const demo = spaces[1]!;
  const pages = { ...demo.pages, categories: demo.pages.categories.map((c) => (c.id === "records" ? { ...c, name: "Log" } : c)) };
  const hit = search([{ ...demo, pages }], "log")[0];
  assert.equal(hit?.page, "demo.log");
  assert.deepEqual(hit?.breadcrumb, ["Log"]);
});
