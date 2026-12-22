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
  /** Wider still with none left to move: it scrolls in its own box. */
  readonly scroll: boolean;
}

/** One measure: the card's width, the mark and actions columns', the table's own, and the columns moved as drawn. */
export interface TableMeasure {
  readonly box: number;
  readonly fixed: number;
  readonly table: number;
  readonly drawn: number;
}

export const NOT_FITTED: TableFit = { box: 0, fixed: 0, least: 0, scroll: false };

/** A card this much wider than the kept width is fitted afresh. Less is a scrollbar's coming or going, which moving a
 * column can bring about by itself, the page made shorter: the kept width, the narrower, holds for both. */
export const WIDER_BY = 24;

/** The columns moved: as many as leave each of the others table.column.min, and no fewer than `least`. */
export function columnsMoved(fit: TableFit, columns: number, movable: number, min: number): number {
  let moving = 0;
  if (fit.box > 0) {
    for (let shown = columns; moving < movable && shown > 1 && (fit.box - fit.fixed) / shown < min; --shown) {
      ++moving;
    }
  }
  return Math.min(movable, Math.max(moving, fit.least));
}

/** What to keep after a measure: `was` itself if nothing changes, so that nothing is drawn again. */
export function tableFit(was: TableFit, now: TableMeasure, columns: number, movable: number, min: number): TableFit {
  if (now.box <= 0) {
    return was;  // not laid out: a folded section's
  }
  if (now.box > was.box + WIDER_BY) {
    return { ...NOT_FITTED, box: now.box };  // measured again as it is then drawn
  }
  const kept: TableFit = { ...was, box: Math.min(was.box, now.box), fixed: Math.max(was.fixed, now.fixed) };
  const moving = columnsMoved(kept, columns, movable, min);
  const next: TableFit = moving !== now.drawn || now.table <= now.box + 1 ? kept  // to be drawn first, or it fits
    : moving < movable ? { ...kept, least: moving + 1 } : { ...kept, scroll: true };
  return next.box === was.box && next.fixed === was.fixed && next.least === was.least && next.scroll === was.scroll
    ? was : next;
}
