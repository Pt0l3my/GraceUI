// SPDX-License-Identifier: MIT
// table-fit.test.ts: how many of a table's columns go into its rows' drawers (§4.2.5, D327, D390, D395, D397, D446).
import { test } from "node:test";
import assert from "node:assert/strict";
import { columnsMoved, NOT_FITTED, STACKED_UNDER, tableFit, WIDER_BY, WORDS_BESIDE, type TableFit } from "../../src/model/table-fit.ts";

const MIN = 96;

/** A page's table drawn and measured until nothing changes: the fit, and how many times it was drawn. */
function settle(box: () => number, columns: number, movable: number,
                measures: (moving: number, box: number) => { fixed: number; table: number; tall?: boolean },
                from: TableFit = NOT_FITTED, stack = false): { fit: TableFit; moving: number; draws: number } {
  let fit = from;
  for (let draws = 1; ; ++draws) {
    const moving = columnsMoved(fit, columns, movable, MIN, stack);
    const now = box();
    const next = tableFit(fit, { box: now, drawn: moving, ...measures(moving, now) }, columns, movable, MIN, stack);
    if (next === fit) {
      return { fit, moving, draws };
    }
    assert.ok(draws < 1000, "it never settles");
    fit = next;
  }
}

test("a table's last columns move while its columns would be narrower than the least width (D327)", () => {
  const plain = (_: number, box: number) => ({ fixed: 0, table: box });
  assert.equal(settle(() => 960, 10, 9, plain).moving, 0);
  assert.equal(settle(() => 959, 10, 9, plain).moving, 1);
  assert.equal(settle(() => 190, 10, 9, plain).moving, 9);  // the first stays
  assert.equal(settle(() => 190, 10, 4, plain).moving, 4);  // and what cannot move
  // Its mark and actions columns take their room first.
  assert.equal(settle(() => 960, 10, 9, (_, box) => ({ fixed: 100, table: box })).moving, 2);
});

test("and while it is wider than its card all the same; with none left to move it scrolls in its box (D390)", () => {
  // Each column shown needs 150 px, the first 300.
  const wide = (moving: number, box: number) => ({ fixed: 0, table: Math.max(box, 300 + (5 - moving) * 150) });
  assert.deepEqual(settle(() => 1200, 6, 5, wide).moving, 0);
  assert.deepEqual(settle(() => 800, 6, 5, wide).moving, 2);
  const least = settle(() => 280, 6, 5, wide);
  assert.equal(least.moving, 5);
  assert.equal(least.fit.scroll, true);
  // Narrowed step by step it comes to what the width alone gives; widened, it is fitted afresh.
  let fit = settle(() => 1200, 6, 5, wide).fit;
  for (const box of [1000, 900, 700, 500, 420, 280, 600, 1200]) {
    const next = settle(() => box, 6, 5, wide, fit);
    assert.equal(next.moving, settle(() => box, 6, 5, wide).moving, `at ${box} px`);
    assert.equal(next.fit.scroll, box === 280, `at ${box} px`);
    fit = next.fit;
  }
});

test("while its rows' buttons leave a cell more than two lines, one more goes, and never the buttons (D446)", () => {
  const squeezed = (from: number) => (moving: number, box: number) => ({ fixed: 420, table: box, tall: moving < from });
  assert.equal(settle(() => 1008, 4, 3, squeezed(0)).moving, 0);
  assert.equal(settle(() => 1008, 4, 3, squeezed(1)).moving, 1);
  assert.equal(settle(() => 1008, 4, 3, squeezed(2)).moving, 2);
  assert.equal(settle(() => 1008, 4, 3, squeezed(9)).moving, 3);
  assert.equal(settle(() => 1008, 4, 4, squeezed(9), NOT_FITTED, true).moving, 3);
  assert.equal(settle(() => 1008, 4, 3, squeezed(9)).fit.tight, false);
});

test("with none left to move, the words kept whole may break first; it scrolls only if wider still (D407)", () => {
  // Its first column needs 300 px, or 250 once its tags may break.
  let tight = false;
  const tagged = (moving: number, box: number) => ({ fixed: 0, table: Math.max(box, (tight ? 250 : 300) + (3 - moving) * 150) });
  const at = (box: number) => {
    tight = false;
    let fit = NOT_FITTED;
    for (let draws = 0; draws < 100; ++draws) {
      const moving = columnsMoved(fit, 4, 3, MIN);
      const next = tableFit(fit, { box, drawn: moving, ...tagged(moving, box) }, 4, 3, MIN);
      if (next === fit) {
        return fit;
      }
      fit = next;
      tight = fit.tight;
    }
    assert.fail("it never settles");
  };
  assert.deepEqual([at(320).tight, at(320).scroll], [false, false]);
  assert.deepEqual([at(290).tight, at(290).scroll], [true, false]);
  assert.deepEqual([at(240).tight, at(240).scroll], [true, true]);
});

test("a row's controls go under its words last of all, before the table would scroll, and always on a phone (D397)", () => {
  // Four columns, the last a key's field that cannot move: two to move, then the field and the row's buttons go under.
  const wide = (moving: number, box: number) => ({ fixed: moving < 3 ? 90 : 0, table: Math.max(box, moving < 3 ? 520 : 100) });
  const at = (box: number, measures = wide) => settle(() => box, 4, 3, measures, NOT_FITTED, true);
  assert.equal(at(1200).moving, 0);
  assert.equal(at(510).moving, 3);  // wider than its card with both moved: under, and it fits
  assert.equal(at(510).fit.scroll, false);
  const fits = (_: number, box: number) => ({ fixed: 90, table: box });
  assert.equal(at(STACKED_UNDER * MIN, fits).moving, 1);  // room for three: nothing goes under
  // A table of one column and a button beside it: by the card's width alone.
  const one = (box: number) => settle(() => box, 1, 1, fits, NOT_FITTED, true).moving;
  assert.equal(one(STACKED_UNDER * MIN), 0);
  assert.equal(one(STACKED_UNDER * MIN - 1), 1);
  assert.equal(settle(() => 200, 1, 0, fits).moving, 0);  // with nothing to go under, nothing does
  // Every other column under the first, which its row's buttons leave 91 px, or 191: they go under; 192 px will do (D453).
  const buttons = (moving: number, box: number) => ({ fixed: moving < 4 ? 400 : 0, table: box });
  const beside = (box: number) => settle(() => box, 4, 4, buttons, NOT_FITTED, true).moving;
  assert.equal(beside(400 + 91), 4);
  assert.equal(beside(400 + WORDS_BESIDE * MIN - 1), 4);
  assert.equal(beside(400 + WORDS_BESIDE * MIN), 2);  // room for two columns of the least width: two moved
});

test("a card with no width is not measured: the page's own as a window narrows (0.2.146's freeze, D395)", () => {
  const measures = () => ({ fixed: 51, table: 289 });
  assert.deepEqual(settle(() => 0, 4, 3, measures), { fit: NOT_FITTED, moving: 0, draws: 1 });
  const fitted = settle(() => 700, 4, 3, (_, box) => ({ fixed: 51, table: box })).fit;
  assert.equal(tableFit(fitted, { box: 0, fixed: 51, table: 289, drawn: 0 }, 4, 3, MIN), fitted);
});

test("a scrollbar that a moved column takes away, and an unmoved one brings back, settles (D395)", () => {
  // Under 3 moved the page is taller than the window, and its scrollbar takes 12 px of the card.
  let drawn = 0;
  const box = () => (drawn >= 3 ? 604 : 592);
  const settled = settle(box, 8, 7, (moving, now) => {
    drawn = moving;
    return { fixed: 0, table: now < 600 && moving < 3 ? now + 40 : now };
  });
  assert.equal(settled.moving, 3);
  assert.ok(12 < WIDER_BY);
});

test("whatever the measures, it settles, within a few draws a column (D395)", () => {
  let seed = 20261222;
  const random = (n: number) => {
    seed = (Math.imul(seed, 1103515245) + 12345) >>> 0;
    return (seed >>> 8) % n;
  };
  let most = 0;
  for (let round = 0; round < 20000; ++round) {
    const columns = 1 + random(14);
    const stack = random(2) === 0;  // then the last step is its rows' controls going under their words
    const movable = random(columns) + (stack ? 1 : 0);
    const base = random(1400);
    // Each count of columns moved has measures of its own, as unhelpful as chance makes them, the card's width too,
    // by as much as a scrollbar.
    const of = Array.from({ length: columns + 1 }, () => ({ fixed: random(300), over: random(3) === 0 ? random(400) : 0,
                                                            bar: random(WIDER_BY + 1), tall: random(3) === 0 }));
    let at = 0;
    const settled = settle(() => Math.max(0, base - (of[at]?.bar ?? 0)), columns, movable, (moving, box) => {
      at = moving;
      return { fixed: of[moving]?.fixed ?? 0, table: box + (of[moving]?.over ?? 0), tall: of[moving]?.tall ?? false };
    }, NOT_FITTED, stack);
    most = Math.max(most, settled.draws);
    assert.ok(settled.moving <= movable);
  }
  assert.ok(most <= 60, `the most draws: ${most}`);
});

test("rows of a line each: columns give way first; words too long even so wrap, and the columns are back (D518)", () => {
  // Its first column's longest words are `words` wide on one line, and need 60 px where they may wrap; each other column 90.
  const run = (box: number, words: number, stack = false) => {
    let fit = NOT_FITTED;
    for (let draws = 1; draws < 100; ++draws) {
      const moving = columnsMoved(fit, 4, stack ? 4 : 3, MIN, stack);
      const others = Math.max(0, 3 - moving) * 90;
      const buttons = stack && moving < 4 ? 160 : 0;
      const table = Math.max(box, (fit.wraps ? 60 : words) + others + buttons);
      const next = tableFit(fit, { box, fixed: buttons, table, drawn: moving }, 4, stack ? 4 : 3, MIN, stack, true);
      if (next === fit) {
        return { moving, wraps: fit.wraps, scroll: fit.scroll };
      }
      fit = next;
    }
    assert.fail("it never settles");
  };
  assert.deepEqual(run(800, 300), { moving: 0, wraps: false, scroll: false });
  assert.deepEqual(run(800, 640), { moving: 2, wraps: false, scroll: false });
  assert.deepEqual(run(800, 1100), { moving: 0, wraps: true, scroll: false });
  // Its buttons go under the words only on a card too narrow for both, not for words that can wrap beside them.
  assert.deepEqual(run(800, 700, true), { moving: 0, wraps: true, scroll: false });
  assert.deepEqual(run(320, 700, true), { moving: 4, wraps: true, scroll: false });
});
