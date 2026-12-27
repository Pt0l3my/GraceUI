// SPDX-License-Identifier: MIT
// How far an arrow held moves a number on the screen (D506): fixtures/place-cases.json, which grace-view's place tests run
// too, so that both views move alike.
import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { placeFastest, placeSteps } from "../../src/model/place-hold.ts";
import { ROOT } from "../support/fixtures.ts";

const shared = JSON.parse(readFileSync(join(ROOT, "fixtures", "place-cases.json"), "utf8")) as
  { fastest: [number, number, number, number][]; steps: [number, number, number][] };

test("an arrow's fastest, and its steps as it is held, as the game's", () => {
  for (const [lo, hi, step, most] of shared.fastest) {
    assert.ok(Math.abs(placeFastest(lo, hi, step) - most) < 1e-9, `${lo} to ${hi} by ${step}`);
  }
  for (const [ms, fastest, steps] of shared.steps) {
    assert.equal(placeSteps(ms, fastest), steps, `${ms} ms at ${fastest}`);
  }
});

test("held, it only ever goes on, never slower than before, and is at its fastest 3 s after the press", () => {
  const at = (ms: number) => placeSteps(ms, 480);
  let last = 1;
  for (let ms = 0; ms <= 6000; ms += 10) {
    assert.ok(at(ms) >= last, `${ms} ms`);
    last = at(ms);
  }
  const second = (from: number) => at(from + 500) - at(from);
  for (let from = 300; from < 3000; from += 100) {
    assert.ok(second(from + 100) >= second(from) - 1, `${from} ms`);
  }
  assert.ok(Math.abs(second(3000) - 240) <= 1);
  assert.ok(Math.abs(second(5000) - 240) <= 1);
});
