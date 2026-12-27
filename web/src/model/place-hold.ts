// SPDX-License-Identifier: MIT
// place-hold.ts: how two numbers move on the screen while an arrow is held (protocol 1.42, D506). A tap moves by one step;
// held, the steps come slowly at first and faster and faster, at their fastest 3 s after the press. The game's menu does
// the same (src/grace-view/place.cpp), both on fixtures/place-cases.json.
const WAIT_MS = 300;   // a press this short is a tap
const FULL_MS = 3000;  // held this long, it is at its fastest
const SLOW = 8;        // steps a second as it begins

/** The most steps a second a number between `lo` and `hi` moves at: a quarter of its way, between 20 and 600. */
export function placeFastest(lo: number, hi: number, step: number): number {
  return Math.min(Math.max(step > 0 ? (hi - lo) / step / 4 : 0, 20), 600);
}

/** The steps an arrow has made since its press, held for `ms`: 1 for a tap. */
export function placeSteps(ms: number, fastest: number): number {
  if (ms <= WAIT_MS) {
    return 1;
  }
  // The rate goes from slow to fastest as the square of the time held, so that the first second stays fine: its sum.
  const full = (FULL_MS - WAIT_MS) / 1000;
  const held = (ms - WAIT_MS) / 1000;
  const rising = Math.min(held, full);
  const steps = SLOW * rising + (fastest - SLOW) * rising ** 3 / (3 * full * full) + fastest * (held - rising);
  return 1 + Math.floor(steps + 1e-9);
}
