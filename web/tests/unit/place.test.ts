// SPDX-License-Identifier: MIT
// The page a load goes back to (D404): left in the tab's own history entry, taken out as it is read, two ids and a tab
// or nothing.
import { test } from "node:test";
import assert from "node:assert/strict";
import { keepPlace, takePlace } from "../../src/model/place.ts";

test("the open page's id and tab last one load, and nothing else is taken for one", () => {
  const had = Object.getOwnPropertyDescriptor(globalThis, "history");
  let urls = 0;
  const history = { state: null as unknown, replaceState(state: unknown, _: string, url?: string) {
    history.state = state;
    urls += url === undefined ? 0 : 1;
  } };
  Object.defineProperty(globalThis, "history", { value: history, configurable: true });
  try {
    assert.equal(takePlace(), null);
    keepPlace({ space: "demo", page: "demo.keepers", tab: 1, row: "k1" } as never);
    assert.deepEqual(history.state, { "graceui.place": { space: "demo", page: "demo.keepers", tab: 1 } });  // no row
    assert.deepEqual(takePlace(), { space: "demo", page: "demo.keepers", tab: 1 });
    assert.equal(history.state, null);
    assert.equal(takePlace(), null);  // once
    for (const left of [1, "demo", null, {}, { space: "demo", page: "Old Bram", tab: 0 }, { space: "demo", page: "a", tab: -1 },
      { space: "demo", page: "a", tab: 0.5 }, { space: "x".repeat(65), page: "a", tab: 0 }]) {
      history.state = { "graceui.place": left };
      assert.equal(takePlace(), null, JSON.stringify(left));
      assert.equal(history.state, null);
    }
    history.state = { other: 1 };
    assert.equal(takePlace(), null);
    assert.deepEqual(history.state, { other: 1 });  // another's is left alone
    assert.equal(urls, 0);  // the address never changes
  } finally {
    if (had) {
      Object.defineProperty(globalThis, "history", had);
    } else {
      delete (globalThis as { history?: unknown }).history;
    }
  }
});
