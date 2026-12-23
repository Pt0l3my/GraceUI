// SPDX-License-Identifier: MIT
// What stands beside what (protocol 1.35, D425, D426), as grace-view's view_tests.cpp has it.
import { test } from "node:test";
import assert from "node:assert/strict";
import { placed, rowsOf } from "../../src/model/side.ts";
import type { PageSection, Setting } from "../../src/protocol.ts";

test("a setting stands on the row of the switch right before it that its `with` names, and nowhere else (D425)", () => {
  const settings: { [key: string]: Partial<Setting> } = {
    bell: { type: "bool" },
    gap: { type: "duration_s", availability: "live", effect: "now", with: { key: "bell", label: "Every" } },
    fog: { type: "bool" }, lost: { type: "integer", with: { key: "nobody", label: "Every" } },
    tone: { type: "choice" }, after: { type: "integer", with: { key: "tone", label: "Every" } },
  };
  const rows = (...keys: string[]) => rowsOf(keys, (key) => settings[key] as Setting | undefined);
  assert.deepEqual(rows("bell", "gap", "fog"), [{ key: "bell", beside: "gap" }, { key: "fog" }]);
  assert.deepEqual(rows("gap", "bell", "fog", "gap"), [{ key: "gap" }, { key: "bell" }, { key: "fog" }, { key: "gap" }]);
  assert.deepEqual(rows("fog", "lost", "tone", "after"),
                   [{ key: "fog" }, { key: "lost" }, { key: "tone" }, { key: "after" }]);  // a switch alone holds one
  assert.deepEqual(rows("bell", "unknown"), [{ key: "bell" }, { key: "unknown" }]);
  // Nothing else is to be said of it: not a check it waits on, another setting it needs, or the next launch.
  const gap = settings.gap!;
  for (const [change, stands] of [[{ availability: "requires:bell" }, true], [{ availability: "requires:fog" }, false],
                                  [{ availability: "check:u1" }, false], [{ availability: "later" }, false],
                                  [{ effect: "next_launch" }, false], [{ effect: "next_request" }, true]] as const) {
    settings.gap = { ...gap, ...change } as Partial<Setting>;
    assert.equal(rows("bell", "gap").length === 1, stands, JSON.stringify(change));
  }
});

test("sections in columns: runs of 1 then 2 are two sides, one side alone is none (D426)", () => {
  const list = (...columns: (number | undefined)[]) =>
    columns.map((column, i) => ({ id: `s${i}`, title: "", blocks: [], ...(column !== undefined ? { column } : {}) })) as PageSection[];
  const shape = (sections: PageSection[]) => placed(sections).map((p) =>
    "section" in p ? p.section.id : [p.left.map((s) => s.id), p.right.map((s) => s.id)]);
  assert.deepEqual(shape(list(undefined, 1, 1, 2, undefined)), ["s0", [["s1", "s2"], ["s3"]], "s4"]);
  assert.deepEqual(shape(list(1, 2, 1, 2, 2)), [[["s0"], ["s1"]], [["s2"], ["s3", "s4"]]]);
  assert.deepEqual(shape(list(1, 1)), ["s0", "s1"]);
  assert.deepEqual(shape(list(2, 1, 7)), ["s0", "s1", "s2"]);
});
