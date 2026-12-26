// SPDX-License-Identifier: MIT
// The page's own growth in a large window, and the browser's zoom beside it (window-scale.ts, D483, D490).
import assert from "node:assert/strict";
import { test } from "node:test";
import { browserZoom, windowScale, type WindowSize } from "../../src/model/window-scale.ts";

/** A window as Chromium tells it: its outside in the display's own px, its inside in the page's. */
function at(outerWidth: number, inside: number, zoom: number, display = 1, frame = 0): WindowSize {
  return { outerWidth, innerWidth: Math.round((outerWidth - frame) / zoom), innerHeight: Math.round(inside / zoom),
    devicePixelRatio: display * zoom };
}

test("the browser's zoom is read from what its window says of itself", () => {
  // As measured in Chromium, a window of 2560 by 1300 with its zoom set, on displays at 100 % and 150 %.
  assert.equal(browserZoom({ innerWidth: 2560, innerHeight: 1213, outerWidth: 2560, devicePixelRatio: 1 }), 1);
  assert.equal(browserZoom({ innerWidth: 2048, innerHeight: 970, outerWidth: 2560, devicePixelRatio: 1.25 }), 1.25);
  assert.equal(browserZoom({ innerWidth: 5120, innerHeight: 2426, outerWidth: 2560, devicePixelRatio: 0.5 }), 0.5);
  assert.equal(browserZoom({ innerWidth: 1366, innerHeight: 625, outerWidth: 1708, devicePixelRatio: 1.875 }), 1.25);
  assert.equal(browserZoom({ innerWidth: 854, innerHeight: 390, outerWidth: 1708, devicePixelRatio: 3 }), 2);
  assert.equal(browserZoom({ innerWidth: 2327, innerHeight: 1103, outerWidth: 2560, devicePixelRatio: 1.1 }), 1.1);
  for (const zoom of [0.25, 0.5, 2 / 3, 0.9, 1, 1.1, 1.25, 1.5, 1.75, 2, 3, 5]) {
    for (const display of [1, 1.25, 1.5, 2]) {
      assert.equal(browserZoom(at(2576, 1200, zoom, display, 16)), zoom, `${zoom} at ${display}`);  // maximised
    }
  }
  // A side panel beside the page, as wide as a step of the zoom would be: no zoom.
  assert.equal(browserZoom({ innerWidth: 2048, innerHeight: 1213, outerWidth: 2560, devicePixelRatio: 1 }), 1);
  assert.equal(browserZoom({ innerWidth: 2100, innerHeight: 1213, outerWidth: 2560, devicePixelRatio: 1.5 }), 1);
});

test("each step of the browser's zoom draws the page larger, in a large window too, and each step back smaller", () => {
  const steps = [0.25, 0.5, 0.75, 0.9, 1, 1.1, 1.25, 1.5, 1.75, 2];
  for (const [width, height] of [[1280, 700], [1920, 940], [2560, 1300], [3440, 1300], [3840, 2000]] as const) {
    let last = 0;
    for (const zoom of steps) {
      const drawn = zoom * windowScale(at(width, height, zoom));  // what the player sees
      assert.ok(drawn > last * 1.05, `${width} by ${height} at ${zoom}: ${drawn} after ${last}`);
      last = drawn;
    }
  }
  // Without a zoom, as ever (D483).
  assert.equal(windowScale(at(1920, 940, 1)), 1);
  assert.ok(Math.abs(windowScale(at(2560, 1300, 1)) - 4 / 3) < 1e-9);
  assert.equal(windowScale(at(3840, 2000, 1)), 2);
});

test("zoomed far in, the page is never laid out narrower than the 900 px its stylesheet takes it for", () => {
  for (const zoom of [2, 2.5, 3, 4]) {
    const w = at(2560, 1300, zoom);
    assert.ok(windowScale(w) === 1 || w.innerWidth / windowScale(w) >= 900 - 1e-9, String(zoom));
  }
});
