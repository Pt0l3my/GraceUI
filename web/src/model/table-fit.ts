// SPDX-License-Identifier: MIT
// table-fit.ts: how many of a table's last columns go into its rows' drawers (§4.2.5, D327, D390), from what the page
// measures of it. The columns moved change what is measured (the drawer's mark takes room, the actions' column gives
// some), so the two could chase each other for ever: at one width what is kept only ever asks for more to be moved, and
// there are only so many columns, so it always ends (D395).

/** What is kept of a table's measures at one width of its card. */
export interface TableFit {
  /** The card's width, in CSS px; 0 before the first measure. */
  readonly box: number;
  /** The most its mark and actions columns took at that width. */
  readonly fixed: number;
  /** The least number of columns moved: one more than were when the table was last wider than its card. */
  readonly least: number;
  /** Wider with none left to move: the words that are kept whole, its tags', may break (D407). */
  readonly tight: boolean;
  /** Wider still: it scrolls in its own box. */
  readonly scroll: boolean;
  /** Its rows, meant to be a line each (D400), can't be at this width: their words may take more, as in any table (D518). */
  readonly wraps: boolean;
}

/** One measure: the card's width, the mark and actions columns', the table's own, and the columns moved as drawn. */
export interface TableMeasure {
  readonly box: number;
  readonly fixed: number;
  readonly table: number;
  readonly drawn: number;
  /** A row's buttons leave its words so little that one of its cells takes more than two lines (D446). */
  readonly tall?: boolean;
}

export const NOT_FITTED: TableFit = { box: 0, fixed: 0, least: 0, tight: false, scroll: false, wraps: false };

/** A card this much wider than the kept width is fitted afresh. Less is a scrollbar's coming or going, which moving a
 * column can bring about by itself, the page made shorter: the kept width, the narrower, holds for both. */
export const WIDER_BY = 24;

/** A card narrower than this many least columns, a phone's, stacks a row's controls under its words (D397). */
export const STACKED_UNDER = 4;

/** With every other column under the first, a first column narrower than this many least columns beside the row's
 * controls holds a row's words in too little: the controls go under them (D453). */
export const WORDS_BESIDE = 2;

/** The columns moved: as many as leave each of the others table.column.min, and no fewer than `least`. With `stack`, the
 * last of `movable` is not a column but the row's own controls (a switch, a key's field, its actions) going under its
 * words: the last step, and one that a narrow card always takes, and one whose controls leave the words too little. */
export function columnsMoved(fit: TableFit, columns: number, movable: number, min: number, stack = false): number {
  let moving = 0;
  if (fit.box > 0) {
    for (let shown = columns; moving < movable && shown > 1 && (fit.box - fit.fixed) / shown < min; --shown) {
      ++moving;
    }
    if (stack && moving === movable - 1 &&
        (fit.box < STACKED_UNDER * min || (moving > 0 && fit.box - fit.fixed < WORDS_BESIDE * min))) {
      ++moving;
    }
  }
  return Math.min(movable, Math.max(moving, fit.least));
}

/** What to keep after a measure: `was` itself if nothing changes, so that nothing is drawn again. With `lines`, its rows
 * are a line each for as long as columns can give way to that; once a row's words are too long even so, they wrap, and
 * the columns come back for the table to be fitted as any other (D518). */
export function tableFit(was: TableFit, now: TableMeasure, columns: number, movable: number, min: number,
                         stack = false, lines = false): TableFit {
  if (now.box <= 0) {
    return was;  // not laid out: a folded section's
  }
  if (now.box > was.box + WIDER_BY) {
    return { ...NOT_FITTED, box: now.box };  // measured again as it is then drawn
  }
  const kept: TableFit = { ...was, box: Math.min(was.box, now.box), fixed: Math.max(was.fixed, now.fixed) };
  const moving = columnsMoved(kept, columns, movable, min, stack);
  const aside = movable - (stack ? 1 : 0);  // the columns alone
  const squeezed = now.tall === true && moving < aside;  // a column more goes, never the buttons
  const next: TableFit = moving !== now.drawn || (now.table <= now.box + 1 && !squeezed) ? kept  // drawn first, or it fits
    : lines && !kept.wraps && moving >= aside ? { ...kept, least: 0, wraps: true }
    : moving < movable ? { ...kept, least: moving + 1 }
    : kept.tight ? { ...kept, scroll: true } : { ...kept, tight: true };
  return next.box === was.box && next.fixed === was.fixed && next.least === was.least && next.tight === was.tight &&
    next.scroll === was.scroll && next.wraps === was.wraps
    ? was : next;
}
