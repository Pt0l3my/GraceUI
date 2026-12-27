// SPDX-License-Identifier: MIT
// components.tsx: the page components a block binds to a topic (DESIGN §2.5's vocabulary, §4.2.4): stat tiles, a
// computed sentence, a live feed, a log tail, a key-value list, a table, a check list and a statement. Each draws only
// what its topic's body holds, as text: a space formats its own words (§6.1), and no string is ever markup (D81). A topic
// with nothing published yet shows an empty state, and nothing it might hold (invariant 2). Until protocol.toml defines
// the components' bodies, each reads the shape the demo space's fixtures give (D166).
import { useContext, useEffect, useLayoutEffect, useMemo, useRef, useState } from "preact/hooks";
import { Fragment } from "preact";
import type { JSX } from "preact";
import type { Signal } from "@preact/signals";
import type { Json, JsonObject, PageBlock, RowAction, RowSecret } from "../protocol.ts";
import type { TopicData } from "../model/session.ts";
import type { Answer } from "../transport/transport.ts";
import { refusalWords } from "../model/session.ts";
import { GreyedContext, MapChoiceContext, ScopeContext, useSession, useTopicHere } from "./context.ts";
import { Chevron, SwitchWord, Warning } from "./icons.tsx";
import { CaptureDialog } from "./capture.tsx";
import { ChoicesAhead, ChooseDialog } from "./choose.tsx";
import { WordsDialog, type WordsAnswer } from "./words.tsx";
import { ConfirmDialog } from "./modal.tsx";
import { FilterBar, barName, useFilterBar } from "./filter-bar.tsx";
import { LivePage, countHeld, holdsNow, liveMode, released } from "./live.ts";
import type { Paged } from "./paged.tsx";
import { PagingFoot, PagingTop, pagedKey, pagedWords, useOwnChoices, usePaged } from "./paged.tsx";
import { domId, filters } from "./view-state.ts";
import { FRESH } from "../model/filter.ts";
import { shareOf } from "../model/share.ts";
import { columnsMoved, NOT_FITTED, tableFit, type TableFit } from "../model/table-fit.ts";
import { MapView } from "./map-view.tsx";
import { layerItems, layerRules, readLayerBody } from "../map/layers.ts";
import { defaultTone, glowLevel, type ShownLayer } from "../map/overlay.ts";
import { CodeBlock } from "./code.tsx";
import { tagWords } from "../model/tag.ts";
import { turnsOf } from "../model/transcript.ts";
import { underWords } from "../model/under-words.ts";
import { memberKey } from "../model/member.ts";
import { saveFile } from "./save.ts";
import { toneOf } from "../model/tones.ts";
import { RowDocument } from "./document.tsx";
import { GraphView } from "./graph-view.tsx";
import { graphParts, readGraphInfo } from "../graph/body.ts";
import { GRACEUI_SPACE } from "../model/session.ts";

function text(value: Json | undefined): string | null {
  return typeof value === "string" ? value : typeof value === "number" ? String(value) : null;
}

function objects(value: Json | undefined): JsonObject[] {
  return Array.isArray(value)
    ? value.filter((v): v is JsonObject => typeof v === "object" && v !== null && !Array.isArray(v)) : [];
}

// The empty state: the space's own words once its topic has published an empty body (D186), else the framework's: for a
// topic on its way (`yet`), after a moment alone (D437).
function Empty({ own, yet }: { own?: string | null; yet?: boolean }) {
  if (own) {
    return <div class="empty"><p class="empty__line">{own}</p></div>;
  }
  return (
    <div class={yet ? "empty empty--yet" : "empty"}>
      <p class="empty__line">Nothing to show.</p>
      <p class="empty__hint">It appears here as soon as there is something to show.</p>
    </div>
  );
}

export function useTopic(space: string, topic: string | undefined): TopicData | undefined {
  const session = useSession();
  const [watched, setWatched] = useState<{ id: string; data: Signal<TopicData | undefined> } | null>(null);
  useEffect(() => {
    if (topic === undefined) {
      return undefined;
    }
    const handle = session.watch(space, topic);
    setWatched({ id: `${space}\u0000${topic}`, data: handle.data });
    return () => handle.release();
  }, [space, topic]);
  // Only the topic asked for: never the last one's body for a render after it changes (a master's new row, D215).
  return watched !== null && watched.id === `${space}\u0000${topic ?? ""}` ? watched.data.value : undefined;
}

/** A topic's data as a live page draws it (D252): held while Live updates holds, the newest otherwise. A topic's first
 * body is always drawn; `live`, if given, says whether the page is live where no LivePage context reaches. */
export function useLiveTopic(space: string, topic: string | undefined, live?: boolean): TopicData | undefined {
  const data = useTopic(space, topic);
  const onLivePage = useContext(LivePage);
  const tick = released.value;
  void liveMode.value;  // drawn again when the mode changes
  const key = `${space}\u0000${topic ?? ""}`;
  const shown = useRef<{ data: TopicData | undefined; tick: number; key: string }>({ data: undefined, tick: -1, key: "" });
  const holding = (live ?? onLivePage) && holdsNow() && data !== undefined && shown.current.data !== undefined &&
    shown.current.key === key && shown.current.tick === tick;
  if (!holding) {
    shown.current = { data, tick, key };
  }
  useEffect(() => {
    if (holding && data !== undefined && data !== shown.current.data) {
      countHeld(key, data);
    }
  });
  return shown.current.data;
}

function StatTiles({ body, empty }: { body: JsonObject; empty: JSX.Element }) {
  const tiles = objects(body.tiles).filter((t) => text(t.label) !== null && text(t.value) !== null);
  if (tiles.length === 0) {
    return empty;
  }
  return (
    <dl class="tiles">
      {tiles.map((t, i) => (
        <div class="tile" key={i}>
          <dt class="tile__caption">{text(t.label)}</dt>
          <dd class="tile__value">
            {text(t.value)}
            {text(t.unit) !== null && <>{" "}<span class="tile__unit">{text(t.unit)}</span></>}
          </dd>
        </div>
      ))}
    </dl>
  );
}

// How long a live feed's new row stays new: its tint held, then faded (§3.10's row.tint and row.fade, D325).
const ROW_NEW_MS = 1000 + 300;

function Feed({ rows, next, newestFirst, live, empty, barKey, spec, barTag }: {
  rows: JsonObject[]; next?: number; newestFirst: boolean; live: boolean; empty: JSX.Element; barKey?: string;
  barTag: string;
  spec?: PageBlock["filter_bar"];
}) {
  // Each row's seq: the rows held run without a gap up to the next one expected (protocol 1.1).
  const first = (next ?? rows.length) - rows.length;
  const seqOf = new Map(rows.map((r, i) => [r, first + i] as const));
  // A live feed's new rows (D325): those that came after the first rows it was given, each arrival tinted for a
  // while, as in game; a feed that began again counts from there. Nothing is new before its topic has answered.
  const seen = useRef<{ next: number; arrivals: { from: number; at: number }[] } | null>(null);
  const now = Date.now();
  if (next !== undefined && rows.length > 0) {
    if (seen.current === null || next < seen.current.next) {
      seen.current = { next, arrivals: [] };
    } else if (next > seen.current.next) {
      seen.current.arrivals.push({ from: seen.current.next, at: now });
      seen.current.next = next;
    }
    seen.current.arrivals = seen.current.arrivals.filter((a) => now - a.at < ROW_NEW_MS);
  }
  const arrivals = seen.current?.arrivals ?? [];
  const isNew = (r: JsonObject) => {
    const seq = seqOf.get(r);
    return live && seq !== undefined && arrivals.some((a) => seq >= a.from);
  };
  const lines = rows.filter((r) => text(r.line) !== null);
  // Its filter bar (D257): filters and a search over the rows it holds, in time's order (no sort).
  const bar = useFilterBar(barKey ?? "", spec, lines);
  const shown = bar.order.map((i) => lines[i]!);
  const ordered = newestFirst ? [...shown].reverse() : shown;
  const strip = spec
    ? <FilterBar spec={spec} rows={lines} state={bar.state} shown={shown.length} set={bar.set} label=""
                 name={barTag} />
    : null;
  if (lines.length === 0) {
    return strip !== null ? <>{strip}{empty}</> : empty;  // the bar with no rows yet too, as in game (D262)
  }
  if (shown.length === 0) {
    return strip;
  }
  const list = (
    <ol class={live ? "feed feed--live" : "feed"}>
      {ordered.map((r) => (
        <li class={isNew(r) ? "feed__row feed__row--new" : "feed__row"} key={seqOf.get(r) ?? text(r.line)}>
          {text(r.time) !== null && <span class="feed__time">{text(r.time)}</span>}
          <span class="feed__line">{text(r.line)}</span>
        </li>
      ))}
    </ol>
  );
  return <>{strip}{live ? <div role="log" aria-live="polite">{list}</div> : list}</>;
}

/** Whether a list of facts may stand in two columns, where its card has the room: four or more, each short (D419). The
 * game's menu reckons the same (page_view.cpp). */
export function factsPair(items: readonly { label: string; value: string }[]): boolean {
  return items.length >= 4 && items.every((t) => [...t.label].length <= 24 && [...t.value].length <= 32);
}

function KeyValues({ body, empty }: { body: JsonObject; empty: JSX.Element }) {
  const items = objects(body.items).filter((t) => text(t.label) !== null && text(t.value) !== null);
  if (items.length === 0) {
    return empty;
  }
  const pair = factsPair(items.map((t) => ({ label: text(t.label) ?? "", value: text(t.value) ?? "" })));
  return (
    <dl class={pair ? "kv kv--pair" : "kv"}>
      {items.map((t, i) => (
        <div class="kv__row" key={i}>
          <dt class="kv__label">{text(t.label)}</dt>
          <dd class="kv__value">{text(t.value)}</dd>
        </div>
      ))}
    </dl>
  );
}

/** Who said what (D427): a speaker named once, beside or above their lines; the player's own set apart; a line of
 * nobody's a note between them. */
function Transcript({ body, empty }: { body: JsonObject; empty: JSX.Element }) {
  const turns = turnsOf(body);
  if (turns.length === 0) {
    return empty;
  }
  return (
    <ol class="transcript">
      {turns.map((turn, i) => (
        <li key={i} class={turn.who === "" ? "transcript__note" : turn.own ? "transcript__turn transcript__turn--own"
          : "transcript__turn"}>
          {turn.who !== "" && (
            <p class="transcript__who">
              <span class="transcript__name">{turn.who}</span>
              {turn.to !== "" && <> <span aria-hidden="true">›</span><span class="visually-hidden">to</span> {turn.to}</>}
            </p>
          )}
          <div class="transcript__lines">
            {turn.lines.map((line, k) => (
              <p class="transcript__line" key={k}>
                <span class="transcript__text">{line.text}</span>
                {line.when !== "" && <> <span class="transcript__when">{line.when}</span></>}
              </p>
            ))}
          </div>
        </li>
      ))}
    </ol>
  );
}

interface SwitchColumn {
  command: string;
  key: string;
  on: string;
  off: string;
}

// A column whose cells are a switch (D181): its command, the row's field that names the row, and its two words.
function switchOf(column: JsonObject): SwitchColumn | null {
  const sw = column.switch;
  if (typeof sw !== "object" || sw === null || Array.isArray(sw)) {
    return null;
  }
  const { command, key, on, off } = sw;
  return typeof command === "string" && typeof key === "string" && typeof on === "string" && typeof off === "string" &&
    command !== "" && key !== "" ? { command, key, on, off } : null;
}

function named(value: Json | undefined): value is string | number {
  return typeof value === "string" || typeof value === "number";
}

/** A row's key as grace-view names a row's focus stop (U6, D336): its cell's words, or its place where it has none. */
function stopKey(row: JsonObject, column: string, place: number): string {
  const words = text(row[column]);
  return words !== null && words !== "" ? words : String(place);
}

// A row secret's cell (D194, D197): its status as the space published it ("set", "refused", "none" for a row that needs
// none, or empty). One still missing has its field beside it; one that is set or was refused a Change button, as in game,
// which opens the field on a line of its own under the row (D449): the row keeps its room for its words.
function SecretCell({ space, secret, row, status, label, inert, onRefusal, stop, open, onOpen }: {
  space: string; secret: RowSecret; row: JsonObject; status: string | null; label: string; inert: boolean;
  onRefusal: (words: string | null) => void; stop: string | undefined; open: boolean; onOpen: (open: boolean) => void;
}) {
  if (status === "none") {
    return <span class="secret"><span class="badge">Not needed</span></span>;  // no key for this row (D197)
  }
  const set = status === "set";
  const refused = status === "refused";  // sent, and refused by whom it was for (D197)
  return (
    <span class="secret" data-focus={stop} data-focus-named={stop !== undefined ? label : undefined}>
      <span class={set ? "badge badge--set" : refused ? "badge badge--refused" : "badge"} data-focus-value="">
        {set ? "Set" : refused ? "Refused" : "Missing"}
      </span>
      {set || refused
        ? <button type="button" class="button button--secondary button--small" aria-label={`Change: ${label}`}
                  aria-expanded={open} disabled={inert} data-control="" onClick={() => onOpen(!open)}>Change</button>
        : <SecretField space={space} secret={secret} row={row} label={label} inert={inert} onRefusal={onRefusal} />}
    </span>
  );
}

// The field of a row's secret and its Save: typed into and sent once, then cleared at once; never bound to state, kept or
// shown again (invariant 5). With `onDone`, one opened by its Change button: it has the focus, and Cancel, Escape and an
// accepted value close it.
function SecretField({ space, secret, row, label, inert, onRefusal, onDone }: {
  space: string; secret: RowSecret; row: JsonObject; label: string; inert: boolean;
  onRefusal: (words: string | null) => void; onDone?: () => void;
}) {
  const session = useSession();
  const field = useRef<HTMLInputElement>(null);
  useLayoutEffect(() => {  // before it is drawn: the first keys are its own (D516)
    if (onDone !== undefined) {
      field.current?.focus();
    }
  }, []);
  useEffect(() => {
    return () => {
      if (field.current) {
        field.current.value = "";
      }
    };
  }, []);
  const save = async () => {
    const el = field.current;
    const name = row[secret.key];
    if (!el || inert || !named(name)) {
      return;
    }
    const value = el.value;
    el.value = "";  // sent once, kept nowhere (invariant 5)
    onRefusal(null);
    const answer = await session.command(space, secret.command, { [secret.key]: name, value });
    if (!answer.ok) {
      onRefusal(refusalWords(answer));
    } else if (field.current?.value === "") {
      onDone?.();  // unless the field has gone, or another is being typed in it by now (D475)
    }
  };
  return (
    <>
      <input ref={field} type="text" class="field field--secret field--small" autocomplete="off" spellcheck={false}
             autocapitalize="off" aria-label={label} disabled={inert} data-control=""
             placeholder={onDone !== undefined ? "Type a new one" : "Type it here"}
             onKeyDown={(e) => {
               if (e.key === "Enter") {
                 e.preventDefault();
                 void save();
               } else if (e.key === "Escape" && onDone !== undefined) {
                 e.preventDefault();
                 e.stopPropagation();
                 onDone();
               }
             }} />
      <button type="button" class="button button--secondary button--small" disabled={inert}
              onClick={() => void save()}>Save</button>
      {onDone !== undefined &&
        <button type="button" class="button button--secondary button--small" onClick={onDone}>Cancel</button>}
    </>
  );
}

// A table (D166); a column with a switch (D181) shows each row's state as the space published it, never flipped here
// (invariant 1): a press sends the space's command, and the space's next body shows the change. Its block may add a
// button on each row (D192), a destructive one asking first as a header action does, and a row secret (D194).
// A table read a page at a time (G45, D254): its rows the space's answers, filtered, sorted and searched by the
// space; its refusal's words, or "Loading…", in place of rows until it has some.
function PagedTable({ space, block, own }: { space: string; block: PageBlock; own: string | null }) {
  const source = block.page!;
  const scope = useContext(ScopeContext);
  const live = useContext(LivePage);
  const key = `${space}/${pagedKey(source)}`;
  const state = filters.value.get(key) ?? FRESH;
  const paged = usePaged(space, key, source, block.filter_bar, state, scope?.id ?? null, scope === null || scope.ready,
                         live);
  const choices = useOwnChoices(space, block.filter_bar);
  const body: JsonObject = { columns: paged.body?.columns ?? [], rows: paged.body?.rows ?? [] };
  const waiting = paged.refused !== null || paged.loading || paged.body === null;
  const empty = <Empty own={waiting ? pagedWords(paged, "") : own} />;
  return <Table space={space} block={block} body={body} empty={empty} paged={paged} own={choices} barKey={key} />;
}

// table.column.min (§4.2.5, D327), as the token file gives both views, read once.
let columnMinPx = 0;
function columnMin(): number {
  if (columnMinPx === 0) {
    const token = getComputedStyle(document.documentElement).getPropertyValue("--size-table-column-min");
    columnMinPx = parseFloat(token) || 96;
  }
  return columnMinPx;
}

/** Whether a column's words all stand on one line within less than a column's least width, a length or a time: put into
 * its rows' drawers, it frees less than the drawer's mark takes (D479). */
function shortColumn(table: HTMLTableElement, head: HTMLTableCellElement): boolean {
  if (head.offsetWidth >= columnMin()) {
    return false;
  }
  const words = document.createRange();
  return [...table.querySelectorAll<HTMLTableRowElement>("tbody > tr:not(.table__drawer)")].every((row) => {
    const cell = row.cells[head.cellIndex];
    if (cell === undefined) {
      return true;
    }
    words.selectNodeContents(cell);
    // The words' box is in the window's pixels, which the page's zoom draws larger; a line's height is in the page's.
    const zoom = cell.getBoundingClientRect().height / Math.max(1, cell.offsetHeight) || 1;
    return words.getBoundingClientRect().height <= 1.5 * zoom * parseFloat(getComputedStyle(cell).lineHeight);
  });
}

/** Whether a row of a table's is taller than two lines of its words, and its last plain column would give them room. */
function tallRow(table: HTMLTableElement): boolean {
  const cell = table.querySelector<HTMLElement>("tbody > tr:not(.table__drawer) > td:not(.table__mark, .table__actions)");
  if (cell === null) {
    return false;
  }
  const style = getComputedStyle(cell);
  const two = parseFloat(style.paddingTop) + parseFloat(style.paddingBottom) + 2.5 * parseFloat(style.lineHeight);
  if (![...table.querySelectorAll<HTMLElement>("tbody > tr:not(.table__drawer)")].some((row) => row.offsetHeight > two)) {
    return false;
  }
  const last = [...table.querySelectorAll<HTMLTableCellElement>(
    "thead th:not(.table__mark, .table__actions, .table__switch, .table__secret)")].at(-1);
  return last !== undefined && !shortColumn(table, last);
}

/** Words so short, "41 min" or "Line 12", that breaking them saves nothing: never on two lines (D455). Nor a time or a
 * date, "41 h 12 min", which reads as one thing (D478). */
const SHORT_WORDS = 8;
const TIME = /^\d[\d.,:]*( ?[A-Za-z]{1,3}\.?)?( \d[\d.,:]*( ?[A-Za-z]{1,3}\.?)?){0,2}$/;
function shortWords(value: Json | undefined): boolean {
  const words = text(value);
  return words !== null && words !== "" && (words.length <= SHORT_WORDS || (words.length <= 12 && TIME.test(words)));
}

/** A cell's words, with the dot before them, the colour and the chip its column asks for (D360, D400). In a table's
 * line (`lined`) a dot's room is kept where its row has none, so that the column's words line up. */
function CellWords({ row, column, lined = false }: { row: JsonObject; column: JsonObject; lined?: boolean }) {
  const dot = toneOf(row, column, "dot");
  const tone = toneOf(row, column, "tone");
  const tag = tagWords(row, column);
  const tagTone = toneOf(row, column, "tag_tone");
  const words = text(row[text(column.id) ?? ""]);
  return (
    <>
      {dot !== null ? <span class={`cell-dot tone--${dot}`} aria-hidden="true" />
        : lined && typeof column.dot === "string" && <span class="cell-dot cell-dot--none" aria-hidden="true" />}
      {tone !== null ? <span class={`tone--${tone}`}>{words}</span> : words}
      {tag !== null && <>{" "}<span class={`tag tag--cell${tagTone !== null ? ` tone--${tagTone}` : ""}`}>{tag}</span></>}
    </>
  );
}

/** The open row's line again, under the columns' labels, while its document is read past it: which row it is, and its
 * mark to close it (D407). Nothing while the row itself is in sight. */
function OpenLine({ row, columns, name, onClose }: {
  row: JsonObject; columns: JsonObject[]; name: string | null; onClose: (line: Element | null) => void;
}) {
  const here = useRef<HTMLDivElement>(null);
  const [past, setPast] = useState(false);
  const line = () => here.current?.closest("tr")?.previousElementSibling ?? null;
  useLayoutEffect(() => {
    const own = line();
    const labels = own?.closest("table")?.querySelector<HTMLElement>("thead th");
    if (!own || !labels) {
      return;
    }
    // Below the labels as tall as they are, a pixel under them: a narrow window wraps them. The text's scale zooms the
    // page, so its place is in the page's own pixels and the observer's margin in the window's.
    let observer: IntersectionObserver | null = null;
    const sized = new ResizeObserver(() => {
      here.current?.style.setProperty("top", `${Math.max(0, labels.offsetHeight - 1)}px`);
      const height = Math.floor(labels.getBoundingClientRect().height);
      observer?.disconnect();
      observer = new IntersectionObserver((seen) => {
        const last = seen.at(-1);
        setPast(last !== undefined && !last.isIntersecting && last.boundingClientRect.top < (last.rootBounds?.top ?? 0));
      }, { rootMargin: `-${height}px 0px 0px 0px` });
      observer.observe(own);
    });
    sized.observe(labels);
    return () => {
      sized.disconnect();
      observer?.disconnect();
    };
  }, []);
  const [lead, ...rest] = columns;
  const words = rest.map((c) => text(row[text(c.id) ?? ""])).filter((w) => w !== null && w !== "");
  return (
    <div class="open-line" ref={here}>
      {past && lead !== undefined && (
        <div class="open-line__bar" onClick={() => onClose(line())}>
          <button type="button" class="icon-button table__drawer-toggle" aria-label={name !== null ? `Close: ${name}` : "Close"}>
            <Chevron open />
          </button>
          <span class="open-line__lead"><CellWords row={row} column={lead} lined /></span>
          <span class="open-line__rest">{words.join(" · ")}</span>
        </div>
      )}
    </div>
  );
}

/** The commands under way, each by what it is of: a second press of the same does nothing until its answer. */
function useUnderWay() {
  const now = useRef(new Set<string>());
  const [, redraw] = useState(0);
  return {
    has: (id: string) => now.current.has(id),
    until: async (id: string, answer: Promise<Answer>): Promise<Answer> => {
      now.current.add(id);
      redraw((n) => n + 1);
      const said = await answer;  // never rejects
      now.current.delete(id);
      redraw((n) => n + 1);
      return said;
    },
  };
}

function Table({ space, block, body, empty, paged, own, barKey }: {
  space: string; block: PageBlock; body: JsonObject; empty: JSX.Element;
  paged?: Paged; own?: ({ value: string; label: string }[] | null)[]; barKey?: string;
}) {
  const session = useSession();
  const underWay = useUnderWay();  // each row's own command, which takes no second press until its answer (D501)
  const [refusal, setRefusal] = useState<string | null>(null);
  // A row action asking first: a destructive one's second press, or the space's question before a move (D209).
  const [asking, setAsking] = useState<{ action: RowAction; row: JsonObject; value?: string | number } | null>(null);
  const [capturing, setCapturing] = useState<{ action: RowAction; row: JsonObject } | null>(null);
  const [choosing, setChoosing] = useState<{ action: RowAction; row: JsonObject } | null>(null);  // (D502)
  const [wording, setWording] = useState<{ action: RowAction; row: JsonObject } | null>(null);  // (D511)
  const greyed = useContext(GreyedContext);
  const inert = greyed.words(greyed.page) !== null;  // a greyed page's switches do nothing (D188)
  const secretColumn = block.row_secret?.column;
  // A column none of whose rows has a word is not drawn (D419): its label alone would say that something is missing. A
  // page's rows come some at a time, so there every column stays.
  const said = (c: JsonObject) => switchOf(c) !== null || text(c.id) === secretColumn || paged !== undefined ||
    objects(body.rows).some((row) => (text(row[text(c.id) ?? ""]) ?? "") !== "" || tagWords(row, c) !== null);
  const titled = objects(body.columns).filter((c) => text(c.id) !== null && text(c.label) !== null);
  const rowName = titled.find((c) => switchOf(c) === null && c.drawer !== true);  // a row's own name, words or none
  const labelled = titled.filter((c) => c === rowName || said(c));
  // A column marked `drawer` shows only in its row's drawer (D256), opened by the row's mark, one a table.
  const allColumns = labelled.filter((c) => c.drawer !== true);
  const [openRow, setOpenRow] = useState<string | null>(null);
  const [keying, setKeying] = useState<string | null>(null);  // the row whose secret's field is open under it (D449)
  // A narrow table (§4.2.5, D327): its last plain columns go into each row's drawer, one at a time from the end, while
  // its columns would be narrower than table.column.min; the first stays, and so do a switch's and a row secret's,
  // whose controls are in the row. By the width its table has, measured as it changes. And one more at a time while the
  // table is wider than its card all the same (D390): a key's field or a long address needs more than the least width;
  // or while its rows' buttons leave its words so little that one takes three lines (D446).
  // With none left to move the row's controls go under its words (D397), as they always do in a card as narrow as a
  // phone's; one wider still scrolls sideways in a box of its own, and the page does not (a phone, G9).
  const plain = (c: JsonObject) => switchOf(c) === null && text(c.id) !== secretColumn;
  const movable = allColumns.filter((c, i) => i > 0 && plain(c));
  const actions = block.row_actions ?? [];
  const lead = allColumns[0];
  const stacks = lead !== undefined && plain(lead) && (movable.length < allColumns.length - 1 || actions.length > 0);
  const most = movable.length + (stacks ? 1 : 0);
  const [table, setTable] = useState<HTMLTableElement | null>(null);
  const [fit, setFit] = useState<TableFit>(NOT_FITTED);
  const moving = columnsMoved(fit, allColumns.length, most, columnMin(), stacks);
  const stacked = stacks && moving === most;
  // Measured after every render, which may have drawn or taken away the mark column a moved column brings, and as its
  // width changes: a measure asks for another render only while something is to be moved, so it ends (tableFit, D395).
  const measure = () => {
    const box = table?.parentElement;
    if (!table || !box) {
      return;
    }
    let fixed = 0;
    for (const cell of table.querySelectorAll<HTMLElement>("th.table__mark, th.table__actions")) {
      fixed += cell.offsetWidth;
    }
    const now = { box: box.clientWidth, fixed, table: table.offsetWidth, drawn: Number(table.dataset.moved ?? 0),
      tall: actions.length > 0 && !stacked && !under && tallRow(table) };
    setFit((was) => tableFit(was, now, allColumns.length, most, columnMin(), stacks, block.row_detail !== undefined));
  };
  const latest = useRef(measure);
  latest.current = measure;
  useLayoutEffect(() => {
    const box = table?.parentElement;
    if (!box) {
      return;
    }
    const observer = new ResizeObserver(() => latest.current());
    observer.observe(box);
    return () => observer.disconnect();
  }, [table]);
  useLayoutEffect(measure);
  const moved = movable.slice(movable.length - Math.min(moving, movable.length));
  const columns = allColumns.filter((c) => !moved.includes(c));
  const shown = stacked ? columns.slice(0, 1) : columns;  // those with a column of their own
  // The first alone says too little of a row ("You"): what went into its drawer stands under it, muted (D397).
  const under = moved.length > 0 && columns.filter(plain).length === 1;
  const leadAt = shown.findIndex(plain);
  const drawerColumns = [...moved, ...labelled.filter((c) => c.drawer === true)];
  const rows = objects(body.rows);
  // Its filter bar (G43, D250): the rows that show, in the order they show, by their index in the space's rows.
  const spec = block.filter_bar;
  const field = typeof block.props?.field === "string" ? `#${block.props.field}` : "";
  const bar = useFilterBar(barKey ?? `${space}/${block.topic ?? ""}${field}`, spec, rows, paged !== undefined);
  if (columns.length === 0 || rows.length === 0) {
    if (paged === undefined) {
      return empty;
    }
    return (  // its bar stays, for the space filters: a choice that leaves no row can be changed back
      <>
        {spec && <FilterBar spec={spec} rows={rows} state={bar.state} shown={0} set={bar.set} label="" own={own}
                            name={barName(block)} />}
        <PagingTop paged={paged} name={barName(block)} />
        {empty}
      </>
    );
  }
  const first = columns.find((c) => switchOf(c) === null && c.numeric !== true);
  const base = barName(block);  // its stops' names, as grace-view's (U6, D336)
  const secret = block.row_secret ?? null;
  // What a row opens under it (1.33, D400): its member of the family, a document; none for a row with no key of one.
  const detail = block.row_detail ?? null;
  const detailOf = (row: JsonObject) => {
    const key = detail !== null ? text(row[detail.key]) : null;
    return detail !== null && key !== null && memberKey(detail.family, key) ? `${detail.family}/${key}` : null;
  };
  const marked = drawerColumns.length > 0 || detail !== null;
  // Closing the open row from deep in what stood under it: its line comes back in sight, and holds the focus (D407).
  const shut = (line: Element | null) => {
    setOpenRow(null);
    requestAnimationFrame(() => {
      line?.scrollIntoView({ block: "nearest" });
      line?.querySelector<HTMLElement>(".table__drawer-toggle")?.focus({ preventScroll: true });
    });
  };
  const act = async (a: RowAction, row: JsonObject, confirmed: boolean, value?: string | number) => {
    const name = row[a.key];
    const own = `${a.id}/${String(name)}`;
    if (!named(name) || underWay.has(own) || inert) {
      return;
    }
    if (a.capture !== undefined && value === undefined) {
      setRefusal(null);
      setCapturing({ action: a, row });  // a key or a pad chord first (D209)
      return;
    }
    if (a.words !== undefined && value === undefined) {
      setRefusal(null);
      setWording({ action: a, row });  // one of the row's texts changed first (D511)
      return;
    }
    if (a.choices_from !== undefined && value === undefined) {
      setRefusal(null);
      setChoosing({ action: a, row });  // one of a topic's choices first (D502)
      return;
    }
    if ((a.tone === "destructive" || a.confirm !== undefined) && !confirmed) {
      setAsking({ action: a, row });  // its second press (§7.3, D173, D192)
      return;
    }
    setRefusal(null);
    const args: JsonObject = { [a.key]: name };
    if (value !== undefined) {
      args.value = value;
    }
    if (a.tone === "destructive" || (value !== undefined && confirmed)) {
      args.confirm = true;
    }
    const answer = await underWay.until(own, session.command(space, a.command, args));
    if (!answer.ok && answer.error === "confirm_required" && value !== undefined && !confirmed) {
      // The space asks first (another hotkey has it, D208): its words, then the same again with "confirm".
      // Its own question, not the action's: no wait, as in game (D274).
      setAsking({ action: { ...a, confirm: answer.detail ?? "Use it here?", confirm_after_ms: 0 }, row, value });
    } else if (!answer.ok) {
      setRefusal(refusalWords(answer));
    }
  };
  // The words of a row, changed in a window that waits for the answer (D511).
  const reword = async (a: RowAction, row: JsonObject, value: string, confirmed: boolean): Promise<WordsAnswer> => {
    const own = `${a.id}/${String(row[a.key])}`;
    const args: JsonObject = { [a.key]: row[a.key] ?? null, value };
    if (confirmed) {
      args.confirm = true;
    }
    const answer = await underWay.until(own, session.command(space, a.command, args));
    if (answer.ok) {
      return { taken: true };
    }
    const asks = answer.error === "confirm_required" && !confirmed;
    return { taken: false, words: asks ? answer.detail ?? "Change it?" : refusalWords(answer), asks };
  };
  // A slow command's button reads "Working…" until its answer (D466).
  const working = (a: RowAction, row: JsonObject) => session.slow(space, a.command) &&
    underWay.has(`${a.id}/${String(row[a.key])}`);
  const flip = async (sw: SwitchColumn, row: JsonObject, on: boolean) => {
    const name = row[sw.key];
    const own = `${sw.command}/${String(name)}`;
    if ((typeof name !== "string" && typeof name !== "number") || underWay.has(own) || inert) {
      return;
    }
    setRefusal(null);
    const answer = await underWay.until(own, session.command(space, sw.command, { [sw.key]: name, on: !on }));
    if (!answer.ok) {
      setRefusal(refusalWords(answer));
    }
  };
  return (
    <>
      {spec && <FilterBar spec={spec} rows={rows} state={bar.state} shown={bar.order.length} set={bar.set} label=""
                          own={own} name={barName(block)} />}
      {paged && <PagingTop paged={paged} name={base} />}
      {bar.order.length > 0 && <div class="table-box" data-tight={fit.tight ? "" : undefined}
                                      data-scroll={fit.scroll ? "" : undefined}
                                      data-wraps={fit.wraps ? "" : undefined}>
        <table class={detail !== null ? "table table--opens" : "table"} ref={setTable}
               data-moved={moving > 0 ? moving : undefined}>
        <thead>
          <tr>
            {marked && <th scope="col" class="table__mark"><span class="visually-hidden">Details</span></th>}
            {shown.map((c) => <th scope="col" key={text(c.id)} class={c.numeric === true ? "num" : undefined}>{text(c.label)}</th>)}
            {actions.length > 0 && !stacked && <th scope="col" class="table__actions"><span class="visually-hidden">Actions</span></th>}
          </tr>
        </thead>
        <tbody>
          {bar.order.map((i) => rows[i]!).map((r, n) => {
            // A row is known by its id, or by its place where it has none; one that opens a document, by that document's
            // key, so that the open one stays the same call as others come before it (D405).
            const member = detailOf(r);
            const rowKey = member !== null ? member.slice(member.indexOf("/") + 1)
              : typeof r.id === "string" && r.id !== "" && !r.id.includes("/") ? r.id : `#${bar.order[n]}`;
            // A row whose drawer columns are all empty has no drawer: its mark's cell stays, empty (D262).
            const drawn = member !== null ||
              drawerColumns.some((c) => { const v = text(r[text(c.id) ?? ""]); return v !== null && v !== ""; });
            const open = drawn && openRow === rowKey;
            const drawerId = domId("drawer", space, base, rowKey);
            const rowName = first ? text(r[text(first.id) ?? ""]) : null;
            const keyName = text(allColumns.find((c) => text(c.id) === secretColumn)?.label) ?? "";
            const secretName = `${keyName}${rowName !== null ? `: ${rowName}` : ""}`;
            const doneKeying = () => {  // and the focus back on its button
              setKeying((k) => (k === rowKey ? null : k));
              const line = document.activeElement?.closest("tr")?.previousElementSibling;
              requestAnimationFrame(() => line?.querySelector<HTMLElement>(".secret [data-control]")?.focus());
            };
            const secretCell = (label: string) => {
              const keyed = secret !== null ? text(r[secret.key]) : null;
              return secret !== null && (
                <SecretCell space={space} secret={secret} row={r} status={text(r[secret.column])}
                            label={`${label}${rowName !== null ? `: ${rowName}` : ""}`} inert={inert}
                            onRefusal={setRefusal} open={keying === rowKey}
                            onOpen={(to) => setKeying(to ? rowKey : null)}
                            stop={keyed !== null && keyed !== "" ? `secret:${base}/${keyed}` : undefined} />
              );
            };
            const switchCell = (c: JsonObject, sw: SwitchColumn) => {
              const word = text(r[text(c.id) ?? ""]);
              const on = word === sw.on;
              return word !== null && named(r[sw.key]) && (
                <span class="switch-wrap">
                  <button type="button" role="switch" class="switch" aria-checked={on}
                          aria-label={rowName !== null ? `${text(c.label)}: ${rowName}` : text(c.label) ?? undefined}
                          data-focus={`cell:${base}/${stopKey(r, sw.key, bar.order[n]!)}`}
                          data-focus-named={rowName !== null ? `${text(c.label) ?? ""}: ${rowName}` : text(c.label) ?? ""}
                          aria-disabled={inert || undefined} data-control=""
                          onClick={() => void flip(sw, r, on)}
                          onKeyDown={(e) => {
                            if (e.key === "ArrowLeft" || e.key === "ArrowRight") {
                              e.preventDefault();
                              void flip(sw, r, on);
                            }
                          }}>
                    <span class="switch__knob" />
                  </button>
                  <SwitchWord on={on} words={on ? sw.on : sw.off} />
                </span>
              );
            };
            const buttons = actions.filter((a) => named(r[a.key]) && r[a.key] !== "").map((a) => (  // no key, none (D209)
              <button type="button" key={a.id}
                      class={`button button--small button--${a.tone === "destructive" ? "danger" : a.tone}`}
                      aria-label={rowName !== null ? `${a.label}: ${rowName}` : a.label}
                      data-focus={`row:${base}/${stopKey(r, a.key, bar.order[n]!)}/${a.id}`}
                      data-focus-named={rowName !== null ? `${a.label}: ${rowName}` : a.label}
                      aria-disabled={inert || undefined} data-row-action={a.id}
                      aria-busy={working(a, r) || undefined}
                      onClick={() => void act(a, r, false)}>
                {working(a, r) ? "Working…" : a.label}
              </button>
            ));
            // Under the row's first words, in a table with no room beside them: its other words, then its controls.
            const below = () => {
              const said = under ? underWords(r, moved) : null;
              return (
                <>
                  {said !== null && <span class="table__under">{said}</span>}
                  {stacked && (
                    <span class="table__below">
                      {columns.slice(1).map((c) => {
                        const sw = switchOf(c);
                        const label = <span class="table__below-label" aria-hidden="true">{text(c.label)}</span>;
                        if (sw === null) {
                          return <Fragment key={text(c.id)}>{label}{secretCell(text(c.label) ?? "")}</Fragment>;
                        }
                        const control = switchCell(c, sw);
                        return control !== false && <span class="table__below-part" key={text(c.id)}>{label}{control}</span>;
                      })}
                      {buttons}
                    </span>
                  )}
                </>
              );
            };
            return (
            <Fragment key={rowKey}>
            <tr class={open ? "is-open" : undefined}
                onClick={member === null ? undefined : (e) => {
                  // Anywhere on its line but its own controls, and not where its words were being selected.
                  if ((e.target as Element).closest("button, input, a") === null && getSelection()?.isCollapsed !== false) {
                    setOpenRow(open ? null : rowKey);
                  }
                }}>
              {marked && (
                <td class="table__mark">
                  {drawn && (
                    <button type="button" class="icon-button table__drawer-toggle" aria-expanded={open}
                            aria-controls={open ? drawerId : undefined} data-drawer={rowKey}
                            aria-label={rowName !== null ? `Details: ${rowName}` : "Details"}
                            data-focus={`drawer:${base}/${rowKey}`}
                            data-focus-named={rowName !== null ? `Details: ${rowName}` : "Details"}
                            onClick={(e) => (open ? shut((e.currentTarget as Element).closest("tr")) : setOpenRow(rowKey))}>
                      <Chevron open={open} />
                    </button>
                  )}
                </td>
              )}
              {shown.map((c, at) => {
                const id = text(c.id) ?? "";
                const sw = switchOf(c);
                if (secret !== null && id === secret.column) {
                  return <td key={id} class="table__secret">{secretCell(text(c.label) ?? "")}</td>;
                }
                if (sw === null) {
                  return (
                    <td key={id} class={c.numeric === true ? "num" : shortWords(r[id]) ? "table__short" : undefined}>
                      <CellWords row={r} column={c} lined />
                      {at === leadAt && below()}
                    </td>
                  );
                }
                return <td key={id} class="table__switch">{switchCell(c, sw)}</td>;
              })}
              {actions.length > 0 && !stacked && <td class="table__actions">{buttons}</td>}
            </tr>
            {keying === rowKey && secret !== null && (
              <tr class="table__drawer table__keying">
                <td colSpan={shown.length + (marked ? 1 : 0) + (actions.length > 0 && !stacked ? 1 : 0)}>
                  <div class="drawer">
                    <div class="secret">
                      <span class="secret__name" aria-hidden="true">{secretName}</span>
                      <SecretField space={space} secret={secret} row={r} label={secretName} inert={inert}
                                   onRefusal={setRefusal} onDone={doneKeying} />
                    </div>
                  </div>
                </td>
              </tr>
            )}
            {open && (
              <tr class="table__drawer" id={drawerId}>
                <td colSpan={shown.length + 1 + (actions.length > 0 && !stacked ? 1 : 0)}>
                  {member !== null && <OpenLine row={r} columns={shown.filter(plain)} name={rowName} onClose={shut} />}
                  {drawerColumns.length > 0 && <dl class="drawer">
                    {drawerColumns.filter((c) => text(r[text(c.id) ?? ""]) !== null && text(r[text(c.id) ?? ""]) !== "")
                      .map((c) => (
                        <div class="drawer__part" key={text(c.id)}>
                          <dt class="drawer__label">{text(c.label)}</dt>
                          <dd class="drawer__value">
                            {switchOf(c) === null ? <CellWords row={r} column={c} /> : text(r[text(c.id) ?? ""])}
                          </dd>
                        </div>
                      ))}
                  </dl>}
                  {member !== null && (
                    <div class="drawer drawer--document"><RowDocument space={space} topic={member} /></div>
                  )}
                </td>
              </tr>
            )}
            </Fragment>
            );
          })}
        </tbody>
      </table>
      </div>}
      {paged && <PagingFoot paged={paged} name={base} />}
      {refusal !== null && <p class="table__notice" role="alert"><Warning /> {refusal}</p>}
      <ConfirmDialog space={space} action={asking?.action ?? null} onClose={() => setAsking(null)}
                     onConfirm={(a) => {
                       const row = asking?.row;
                       if (row) {
                         void act(a, row, true, asking?.value);
                       }
                     }} />
      <CaptureDialog space={space} id={capturing?.action.id ?? "none"} kind={capturing?.action.capture ?? null}
                     title={capturing ? captureTitle(capturing.action, capturing.row, columns) : ""}
                     onClose={() => setCapturing(null)}
                     onPick={(value) => {
                       const held = capturing;
                       setCapturing(null);
                       if (held) {
                         void act(held.action, held.row, false, value);
                       }
                     }} />
      <ChoicesAhead space={space} from={actions.map((a) => a.choices_from)} />
      <ChooseDialog space={space} id={choosing?.action.id ?? "none"} topic={choosing?.action.choices_from ?? null}
                    title={choosing ? captureTitle(choosing.action, choosing.row, columns) : ""}
                    inUse={text(choosing?.row[choosing.action.chosen ?? ""]) ?? ""}
                    onClose={() => setChoosing(null)}
                    onPick={(value) => choosing && void act(choosing.action, choosing.row, false, value)} />
      <WordsDialog space={space} id={wording?.action.id ?? "none"} field={wording?.action.words ?? null}
                   title={wording ? wordsTitle(wording.action, wording.row, columns) : ""}
                   text={text(wording?.row[wording.action.words?.member ?? ""]) ?? ""}
                   onClose={() => setWording(null)}
                   onSend={(value, confirmed) => wording === null ? Promise.resolve({ taken: true })
                     : reword(wording.action, wording.row, value, confirmed)} />
    </>
  );
}

// "Change key: Tide Charts, Show the tide table": the action's label and the row's first two columns, as in game (D209).
function captureTitle(a: RowAction, row: JsonObject, columns: JsonObject[]): string {
  const words: string[] = [];
  for (const c of columns) {
    const cell = text(row[text(c.id) ?? ""]);
    if (cell !== null && cell !== "" && switchOf(c) === null && c.numeric !== true && words.length < 2) {
      words.push(cell);
    }
  }
  return words.length > 0 ? `${a.label}: ${words.join(", ")}` : a.label;
}

// "Rename: North light": the label and the row's first column, unless that holds the words themselves, as in game (D511).
function wordsTitle(a: RowAction, row: JsonObject, columns: JsonObject[]): string {
  for (const c of columns) {
    if (text(c.id) === a.words?.member) {
      break;
    }
    const cell = text(row[text(c.id) ?? ""]);
    if (cell !== null && cell !== "" && switchOf(c) === null && c.numeric !== true) {
      return `${a.label}: ${cell}`;
    }
  }
  return a.label;
}

// A report's preview (G44, D251): each part with every field visible, a code field in the mono face with its lines; an
// optional part's switch sends the block's command with the part and its new state, and the space's next body shows
// it (invariant 1); an excluded part is dimmed, its fields hidden. Under it, its Copy and Save (D263), on this PC alone:
// greyed with the space's words until it shares a text; Copy puts that text on the clipboard on the click alone (PV7),
// Save downloads it as the space's file, with no request to the server.
function ReportPreview({ space, block, body, empty }: { space: string; block: PageBlock; body: JsonObject;
                                                        empty: JSX.Element }) {
  const session = useSession();
  const underWay = useUnderWay();
  const [refusal, setRefusal] = useState<string | null>(null);
  const greyed = useContext(GreyedContext);
  const inert = greyed.words(greyed.page) !== null;
  const [copied, setCopied] = useState(false);
  const [shareWords, setShareWords] = useState<string | null>(null);
  const copiedTimer = useRef<ReturnType<typeof setTimeout> | null>(null);
  useEffect(() => () => {
    if (copiedTimer.current !== null) {
      clearTimeout(copiedTimer.current);
    }
  }, []);
  const parts = objects(body.parts).filter((p) => text(p.id) !== null && text(p.label) !== null);
  if (parts.length === 0) {
    return empty;
  }
  // Never on a paired device (D263): the text is this PC's, and its server leaves it out of what a device gets.
  const device = session.welcome.value?.view === "device" || globalThis.isSecureContext === false;
  const share = shareOf(body);
  const ready = "text" in share && !inert;
  const copy = async () => {
    if (!("text" in share) || inert) {
      return;
    }
    try {
      await navigator.clipboard.writeText(share.text);  // the space's text as it gave it; GraceUI keeps no copy
      setShareWords(null);
      setCopied(true);
      if (copiedTimer.current !== null) {
        clearTimeout(copiedTimer.current);
      }
      copiedTimer.current = setTimeout(() => setCopied(false), 2000);
    } catch {
      setShareWords("The browser did not allow the copy. Select the text in the preview instead.");
    }
  };
  const save = () => {
    if (!("text" in share) || inert) {
      return;
    }
    saveFile({ name: share.file, blob: new Blob([share.text], { type: "text/plain;charset=utf-8" }) });
    setShareWords(null);
  };
  const under = "blocked" in share ? share.blocked : shareWords;
  const flip = async (id: string, on: boolean) => {
    if (block.command === undefined || underWay.has(id) || inert) {
      return;
    }
    setRefusal(null);
    const answer = await underWay.until(id, session.command(space, block.command, { id, on: !on }));
    if (!answer.ok) {
      setRefusal(refusalWords(answer));
    }
  };
  return (
    <div class="preview">
      {parts.map((p) => {
        const id = text(p.id) ?? "";
        const label = text(p.label) ?? "";
        const optional = p.optional === true;
        const included = !optional || p.included !== false;
        return (
          <section class={included ? "preview__part" : "preview__part is-excluded"} key={id} data-part={id}>
            <header class="preview__head">
              <h3 class="preview__label">{label}</h3>
              {optional && block.command !== undefined && (
                <span class="switch-wrap">
                  <button type="button" role="switch" class="switch" aria-checked={included} aria-label={label}
                          data-focus={`part:${block.topic ?? ""}/${id}`} data-focus-named={label}
                          aria-disabled={inert || undefined} data-control=""
                          onClick={() => void flip(id, included)}>
                    <span class="switch__knob" />
                  </button>
                  <SwitchWord on={included} words={included ? "Included" : "Left out"} />
                </span>
              )}
            </header>
            {included && (
              <dl class="kv preview__fields">
                {objects(p.fields).filter((f) => text(f.label) !== null).map((f, i) => (
                  <div class="kv__row" key={i}>
                    <dt class="kv__label">{text(f.label)}</dt>
                    <dd class="kv__value">
                      {f.code === true ? <CodeBlock text={text(f.value) ?? ""} /> : text(f.value)}
                    </dd>
                  </div>
                ))}
              </dl>
            )}
          </section>
        );
      })}
      {refusal !== null && <p class="table__notice" role="alert"><Warning /> {refusal}</p>}
      {block.share !== undefined && !device && (
        <div class="preview__share" data-share="">
          {block.share.copy === true && (
            <button type="button" class="button button--secondary" data-share-part="copy" disabled={!ready}
                    data-focus={`share:${block.topic ?? ""}/copy`}
                    onClick={() => void copy()}>{copied ? "Copied" : "Copy"}</button>
          )}
          {block.share.save !== undefined && (
            <button type="button" class="button button--secondary" data-share-part="save" disabled={!ready}
                    data-focus={`share:${block.topic ?? ""}/save`}
                    onClick={save}>Save</button>
          )}
          {under !== null && <p class="preview__share-words" role="status">{under}</p>}
        </div>
      )}
    </div>
  );
}

const CHECK_WORDS: { [state: string]: string } = { pass: "Passed", warn: "Warning", fail: "Failed", wait: "Waiting" };

function CheckList({ body, empty }: { body: JsonObject; empty: JSX.Element }) {
  const checks = objects(body.checks).filter((c) => text(c.label) !== null);
  if (checks.length === 0) {
    return empty;
  }
  return (
    <ul class="checks">
      {checks.map((c, i) => {
        const state = text(c.state) ?? "wait";
        return (
          <li class={`check check--${CHECK_WORDS[state] ? state : "wait"}`} key={i}>
            <span class="check__word">{CHECK_WORDS[state] ?? "Waiting"}</span>
            <span class="check__label">{text(c.label)}</span>
            {text(c.detail) !== null && <span class="check__detail">{text(c.detail)}</span>}
          </li>
        );
      })}
    </ul>
  );
}

/**
 * Several topics of a space watched at once, each while it is named: a topic added is watched, one dropped released,
 * and the rest kept as they are (a trail's new part watched without the older ones asked for again, D308).
 */
function useTopics(space: string, topics: readonly string[]): Map<string, TopicData | undefined> {
  const session = useSession();
  const held = useRef(new Map<string, { data: Signal<TopicData | undefined>; release: () => void }>());
  const [, setTick] = useState(0);
  const key = topics.join("\u0001");
  useEffect(() => {
    const want = new Set(topics);
    let changed = false;
    for (const [topic, handle] of held.current) {
      if (!want.has(topic)) {
        handle.release();
        held.current.delete(topic);
        changed = true;
      }
    }
    for (const topic of want) {
      if (!held.current.has(topic)) {
        held.current.set(topic, session.watch(space, topic));
        changed = true;
      }
    }
    if (changed) setTick((n) => n + 1);
  }, [space, key]);
  useEffect(() => () => {
    for (const handle of held.current.values()) handle.release();
    held.current.clear();
  }, [space]);
  const out = new Map<string, TopicData | undefined>();
  for (const topic of topics) out.set(topic, held.current.get(topic)?.data.value);
  return out;
}

function stateBody(data: TopicData | undefined): JsonObject | undefined {
  return data?.kind === "state" ? data.body : undefined;
}

/**
 * A map block (D296, D300): the space's map its props name, drawn once its revision topic is published, with the rev
 * and the name that topic gives. Before then nothing at all is drawn: a map's existence may itself be a spoiler
 * (invariant 2). Its layers (D307 to D310): each published layer's items, its parts' members' first, drawn over it; a
 * layer whose topic is unpublished has no legend entry. When the map closes, the space hears for how long it was shown.
 */
function MapBlock({ space, block, body }: { space: string; block: PageBlock; body: JsonObject | undefined }) {
  const session = useSession();
  const choice = useContext(MapChoiceContext);
  const id = typeof block.props?.map === "string" ? block.props.map : undefined;
  const map = session.space(space)?.pages.value?.maps?.find((m) => m.id === id);
  const rev = typeof body?.rev === "number" && Number.isInteger(body.rev) && body.rev >= 0 ? body.rev : null;
  const declared = map?.layers ?? [];
  // The layers' topics and the time now first; then, once a lines layer's topic names its parts, their members.
  const first = useTopics(space, rev === null ? [] : [...declared.map((l) => l.topic),
    ...(map?.now_topic !== undefined ? [map.now_topic] : [])]);
  const partTopics: string[] = [];
  if (map !== undefined && rev !== null) {
    for (const layer of declared) {
      const rules = layerRules(map, layer);
      if (layer.family !== undefined && rules.parts) {
        for (const part of readLayerBody(stateBody(first.get(layer.topic)), rules, true).parts) {
          partTopics.push(`${layer.family}/${part}`);
        }
      }
    }
  }
  const parts = useTopics(space, partTopics);
  // The seen command (D310): when the map closes having been shown, {map, shown_ms}; the space clears its new flags.
  const shownSince = useRef<number | null>(null);
  useEffect(() => {
    if (rev === null || map?.seen_command === undefined) return undefined;
    shownSince.current ??= performance.now();
    const command = map.seen_command;
    const mapId = map.id;
    return () => {
      if (shownSince.current === null) return;
      const shownMs = Math.round(performance.now() - shownSince.current);
      shownSince.current = null;
      void session.command(space, command, { map: mapId, shown_ms: shownMs });
    };
  }, [space, map?.id, map?.seen_command, rev === null]);
  if (map === undefined || rev === null) {
    return null;
  }
  const layers: ShownLayer[] = [];
  const opensShown: Record<string, boolean> = {};
  for (const layer of declared) {
    const data = first.get(layer.topic);
    if (data?.kind !== "state") continue;  // unpublished: no legend entry (invariant 2)
    const rules = layerRules(map, layer);
    const topic = readLayerBody(data.body, rules, true);
    const members = layer.family !== undefined
      ? topic.parts.map((p) => {
        const member = parts.get(`${layer.family}/${p}`);
        return member?.kind === "state" ? readLayerBody(member.body, rules, false) : null;
      }) : [];
    layers.push({ id: layer.id, name: layer.name, kind: layer.kind, tone: layer.tone ?? defaultTone(layer.kind),
      icon: layer.icon, items: layerItems(topic, members) });
    if (layer.shown !== undefined) opensShown[layer.id] = session.stored(space, layer.shown) !== false;
  }
  const nowBody = map.now_topic !== undefined ? stateBody(first.get(map.now_topic)) : undefined;
  const now = typeof nowBody?.now === "number" && Number.isFinite(nowBody.now) && nowBody.now >= 0 ? nowBody.now : null;
  const name = typeof body?.name === "string" && body.name.length > 0 ? body.name : map.name ?? "Map";
  const chosen = choice?.chosen ?? null;
  const glow = map.glow !== undefined ? glowLevel(session.stored(space, map.glow)) : "full";  // D314
  return <MapView space={space} map={map} name={name} rev={rev} layers={layers} opensShown={opensShown} now={now}
                  glow={glow} chosen={chosen !== null ? chosen.item : null}
                  onChoose={(layer, item) => {
                    const family = declared.find((l) => l.id === layer.id)?.detail_family;
                    if (choice !== null && family !== undefined && item.detail !== "") {
                      choice.choose({ family, key: item.detail, item: `${layer.id}/${item.id}` });
                    }
                  }} />;
}

/** A graph block (D361): its graph as the space declares it, drawn once its topic is published (invariant 2); a node
 * with a detail opens its family's member below the graph, as a map's chosen item does (D307). The members its body's
 * parts name are watched once named, the older kept as they are, and drawn before the topic's own (D364): the graph is
 * drawn once every one of them has come, laid out whole, and while a part newly named is on its way the graph last
 * drawn whole stays. */
function GraphBlock({ space, block, body, topic }: { space: string; block: PageBlock; body: JsonObject | undefined;
                                                    topic: string | undefined }) {
  const session = useSession();
  const choice = useContext(MapChoiceContext);
  const id = typeof block.props?.graph === "string" ? block.props.graph : undefined;
  const declared = session.space(space)?.pages.value?.graphs?.find((g) => g.id === id);
  const info = useMemo(() => (declared !== undefined ? readGraphInfo(declared as unknown as Json) : null),
                       [declared]);
  const partTopics = info !== null ? graphParts(info, body) : [];
  const members = useTopics(space, partTopics);
  const parts = partTopics.map((t) => stateBody(members.get(t)));
  const whole = useRef<{ topic: string | undefined; body: JsonObject; parts: (JsonObject | undefined)[] } | null>(null);
  if (body === undefined || whole.current?.topic !== topic) {
    whole.current = null;  // unpublished, or another scope's member: nothing of the one before drawn (invariant 2)
  }
  if (body === undefined) {
    // nothing to draw
  } else if (parts.every((p) => p !== undefined) &&
             (whole.current?.body !== body || whole.current.parts.some((p, i) => p !== parts[i]) ||
              whole.current.parts.length !== parts.length)) {
    whole.current = { topic, body, parts };
  }
  const shown = whole.current;
  if (info === null || shown === null) {
    return null;
  }
  const plain = session.stored(GRACEUI_SPACE, "ui.menu.graphs") === "plain";  // GraceUI › Menu › Graphs
  const chosen = choice?.chosen ?? null;
  // Keyed by its topic: on a scoped page another scope's member is another graph, its camera, focus, legend and range
  // begun afresh (D365).
  // Pictures on this PC's own page alone (D370): a paired device asks for none, as the server would give none.
  const pictures = session.welcome.value?.view !== "device";
  return <GraphView key={topic} space={space} info={info} body={shown.body} parts={shown.parts} plain={plain}
                    pictures={pictures}
                    chosen={chosen !== null && chosen.item.startsWith(`graph:${info.id}/`)
                      ? chosen.item.slice(`graph:${info.id}/`.length) : null}
                    onOpenDetail={(node, detail) => {
                      if (choice !== null && info.detailFamily !== null) {
                        choice.choose({ family: info.detailFamily, key: detail, item: `graph:${info.id}/${node}` });
                      }
                    }} />;
}

/** A component block: its topic watched while it is shown, its body drawn by its kind. */
export function ComponentBlock({ space, block }: { space: string; block: PageBlock }) {
  // A block bound to a family draws the member its page names: the chosen row's (D215, D217), the scope's, both's (D429),
  // or a map's chosen item's (D307).
  const topic = useTopicHere(block.topic);
  const data = useLiveTopic(space, block.component === "statement" ? undefined : topic);
  const props = block.props ?? {};
  // D185: one topic feeding several blocks, each drawing the member its props.field names.
  const field = typeof props.field === "string" ? props.field : undefined;
  const whole = data?.kind === "state" ? data.body : undefined;
  const member = whole !== undefined && field !== undefined ? whole[field] : whole;
  const body = typeof member === "object" && member !== null && !Array.isArray(member) ? member as JsonObject : undefined;
  // D186: the space's own words for an empty block, once its topic has spoken.
  const own = whole !== undefined && typeof props.empty === "string" ? props.empty : null;
  const empty = <Empty own={own} yet={data === undefined} />;
  switch (block.component) {
    case "statement": {
      const line = text(props.text);
      return line !== null ? <p class="statement">{line}</p> : null;
    }
    case "stat_tiles":
      return body ? <StatTiles body={body} empty={empty} /> : empty;
    case "computed_sentence": {
      const line = body ? text(body.sentence) : null;
      return line !== null && line !== "" ? <p class="sentence">{line}</p> : empty;
    }
    case "live_feed":
      return <Feed rows={data?.kind === "rows" ? data.rows : []} next={data?.kind === "rows" ? data.next : undefined}
                   newestFirst live empty={empty} barTag={barName(block)}
                   barKey={`${space}/${topic ?? ""}`} spec={block.filter_bar} />;
    case "log_tail":  // D187: newest first if the page says so
      return <Feed rows={data?.kind === "rows" ? data.rows : []} newestFirst={props.newest_first === true} live={false}
                   empty={data?.kind === "rows" ? <Empty own={typeof props.empty === "string" ? props.empty : null} /> : empty}
                   barKey={`${space}/${topic ?? ""}`} spec={block.filter_bar} barTag={barName(block)} />;
    case "transcript":
      return body ? <Transcript body={body} empty={empty} /> : empty;
    case "key_value_list":
      return body ? <KeyValues body={body} empty={empty} /> : empty;
    case "table":
      if (block.page !== undefined) {
        return <PagedTable space={space} block={block} own={typeof props.empty === "string" ? props.empty : null} />;
      }
      return body ? <Table space={space} block={block} body={body} empty={empty} /> : empty;
    case "check_list":
      return body ? <CheckList body={body} empty={empty} /> : empty;
    case "report_preview":
      return body ? <ReportPreview space={space} block={block} body={body} empty={empty} /> : empty;
    case "map":
      return <MapBlock space={space} block={block} body={whole} />;
    case "graph":
      return <GraphBlock space={space} block={block} body={whole} topic={topic} />;
    default:
      return <p class="empty__line">Not shown in this version of the browser view.</p>;
  }
}
