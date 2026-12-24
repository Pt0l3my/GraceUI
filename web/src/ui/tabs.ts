// SPDX-License-Identifier: MIT
// tabs.ts: which of a page's tabs are there now (protocol 1.36, D432), and which of the sections shown (1.37, D443): one
// shown with a topic, while that holds something, as grace-view's settle_tabs and settle_sections have it. In game what a newly chosen row draws comes in the same moment; here it
// comes a moment later, and until then, or WITHIN_MS at most, the tabs stay as they were for the row before, so that
// nothing jumps; and while it is not known whether the one to be shown is there, none is drawn rather than the wrong one.
import { useEffect, useRef, useState } from "preact/hooks";
import type { Page, PageSection, TabShownWith } from "../protocol.ts";
import { holdsSomething } from "../model/member.ts";
import { useLiveTopic } from "./components.tsx";
import { topicFor, useSession } from "./context.ts";
import type { Follow } from "./context.ts";

const WITHIN_MS = 250;
const slots = (n: number): readonly number[] => Array.from({ length: n }, (_, i) => i);
const TABS = slots(8);  // a page's tabs, at most (protocol.toml): a hook for each
const SECTIONS = slots(32);  // and a tab's sections

export interface TabsNow {
  /** The tabs that are there, by their place in the page's. */
  there: readonly number[];
  /** The one shown: the one wanted if it is there, else the first; null while none is. */
  shown: number | null;
}

/** Whether what `key` names has had its moment to come: WITHIN_MS with nothing of this view's still waiting to be sent,
 * for a page's watches go at the protocol's pace (D203). True at once for a null key. */
export function usePassed(key: string | null): boolean {
  const session = useSession();
  const [passed, setPassed] = useState(0);
  const turn = useRef<{ key: string | null; n: number }>({ key: null, n: 0 });
  if (turn.current.key !== key) {
    turn.current = { key, n: turn.current.n + 1 };  // another wait, though the same was over once before
  }
  const n = turn.current.n;
  useEffect(() => {
    if (key === null) {
      return undefined;
    }
    let waited = false;
    const look = () => {
      if (waited && !session.sending()) {
        setPassed(n);
        return;
      }
      waited = !session.sending();
      timer = setTimeout(look, WITHIN_MS);
    };
    let timer: ReturnType<typeof setTimeout> | undefined;
    look();
    return () => clearTimeout(timer);
  }, [n]);
  return key === null || passed === n;
}

/** What may come and go with a topic: a tab, or a section. */
interface Comes {
  id: string;
  shown_with?: TabShownWith;
}

/** Which of `items` are there: each, but for one shown with a topic that holds nothing for it. One whose topic is on its
 * way is as it was at `at` before, or `unknown` if that was never told. `scopeNames`: by an item's place, whether the
 * scope names its topic's member, while that scope is still on its way. */
function useComing(space: string, at: string, items: readonly Comes[], places: readonly number[], follow: Follow,
                   scopeNames: readonly boolean[], page: Page | undefined): { there: Set<number>; unknown: Set<number> } {
  const topics = places.map((i) => topicFor(follow, items[i]?.shown_with?.topic, null));
  const data = places.map((i) => useLiveTopic(space, topics[i], page?.live === true));
  const waits = items.some((_, i) => topics[i] !== undefined && data[i] === undefined);
  const passed = usePassed(waits ? `${at}\u0000${topics.join("\u0000")}` : null);
  const before = useRef<{ at: string; there: Map<string, boolean> }>({ at: "", there: new Map() });
  if (before.current.at !== at) {
    before.current = { at, there: new Map() };
  }
  const there = new Set<number>();
  const unknown = new Set<number>();
  const rowChosen = page?.master === undefined || follow.key !== null;
  items.forEach((item, i) => {
    const with_ = item.shown_with;
    let here = with_ === undefined;
    if (with_ !== undefined) {
      const now = data[i];
      if (topics[i] === undefined ? scopeNames[i] === true : now === undefined && !passed) {
        if (!before.current.there.has(item.id)) {
          unknown.add(i);
        }
        here = before.current.there.get(item.id) === true;
      } else {
        const body = now?.kind === "state" ? now.body : undefined;  // none of a topic nothing names
        here = holdsSomething(with_.field !== undefined ? body?.[with_.field] : body);
        if (rowChosen) {
          before.current.there.set(item.id, here);
        }
      }
    }
    if (here) {
      there.add(i);
    }
  });
  return { there, unknown };
}

/** `scopeNames`: by a tab's place, whether the scope names its topic's member, while that scope is still on its way. */
export function useTabs(space: string, page: Page | undefined, follow: Follow, wanted: number,
                        scopeNames: readonly boolean[]): TabsNow {
  const tabs = page !== undefined && page.flow === undefined ? page.tabs ?? [] : [];
  const { there, unknown } = useComing(space, `${space}/${page?.id ?? ""}`, tabs, TABS, follow, scopeNames, page);
  // The one wanted, else the first there; none yet if that one, or one before it, may still turn out to be there.
  const first = there.has(wanted) || unknown.has(wanted) ? wanted
    : tabs.findIndex((_, i) => there.has(i) || unknown.has(i));
  return there.has(first) ? { there: [...there], shown: first } : { there: [], shown: null };
}

/** The sections of those of the tab, the step or the page shown (`all`, of `at`) that are there (D443). While it is not
 * known of one, `waits`: the page ends above it for that moment, so that nothing comes in over what is being read. */
export function useSections(space: string, page: Page | undefined, at: string, all: readonly PageSection[],
                            follow: Follow, scopeNames: readonly boolean[]): { shown: PageSection[]; waits: boolean } {
  const { there, unknown } = useComing(space, at, all, SECTIONS, follow, scopeNames, page);
  const end = unknown.size > 0 ? Math.min(...unknown) : all.length;
  return { shown: all.filter((_, i) => i < end && there.has(i)), waits: end < all.length };
}
