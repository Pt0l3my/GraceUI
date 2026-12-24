// SPDX-License-Identifier: MIT
// focus.ts: focus that was in something of the page when it went (a tab with nothing in it any more, D432; another
// scope's list or members, D430, D431). The browser drops such focus to the document's body, where a keyboard's next Tab
// starts again at the page's top. The page stands it meanwhile where the player would look for it, and puts it back on
// the same element, by its focus stop's name, if that is here again within BACK_WITHIN_MS and the player has done nothing
// since: as grace-view's keep_focus does in game. Never from a player whose focus is anywhere else.
import { useEffect, useRef } from "preact/hooks";

const BACK_WITHIN_MS = 3000;

/** The focus stop an element is, or is the control of. */
function nameOf(el: HTMLElement): string | null {
  return el.dataset.focus ?? el.closest<HTMLElement>("[data-focus]")?.dataset.focus ?? null;
}

export interface KeptFocus {
  onFocusCapture: (e: FocusEvent) => void;
  onBlurCapture: () => void;
  /** Whether focus was last in here, on something that has just gone, and is nowhere now, or stands ill. */
  lost: () => boolean;
  /** Focus stood on `to` by the page, not the player, while what had it is away; `ill` where nothing better was there,
   * so that it is stood anew as more of the page comes. */
  stand: (to: HTMLElement | null | undefined, ill?: boolean) => void;
  /** Whether the focus now arriving is the page's own doing. */
  standing: () => boolean;
}

/** Follows focus within one element (`root`, found when it is needed); `at` is what it belongs to (a page): nothing is
 * put back once that is another. */
export function useKeptFocus(at: string, root: () => Element | null | undefined): KeptFocus {
  const kept = useRef<{ at: string; el: Element; name: string | null } | null>(null);  // where the player's focus is
  const away = useRef<{ name: string | null; stood: Element | null; ill: boolean; stop: () => void } | null>(null);
  const placing = useRef(false);
  // A stop's name may be on the row around its control (a form's field, a filter's list): the control then.
  const control = "button, input, select, textarea, a[href], [tabindex]";
  const controlOf = (el: HTMLElement) => (el.matches(control) ? el : el.querySelector<HTMLElement>(control));
  const place = (el: HTMLElement) => {
    placing.current = true;
    (controlOf(el) ?? el).focus();
    placing.current = false;
  };
  const end = () => {
    const stood = away.current?.stood as HTMLElement | null | undefined;
    away.current?.stop();
    away.current = null;
    if (stood && document.activeElement === stood) {
      kept.current = { at, el: stood, name: nameOf(stood) };  // where the page stood it is where the player is now
    }
  };
  useEffect(() => end, [at]);
  const nowhere = () => document.activeElement === null || document.activeElement === document.body;
  // What had focus has gone: it is looked for as the page changes, until the player does something, or the time is up.
  const begin = (name: string | null) => {
    if (away.current !== null) {
      return;
    }
    const back = () => {
      const now = away.current;
      if (now === null || now.name === null || !(nowhere() || document.activeElement === now.stood)) {
        return;
      }
      const again = [...root()?.querySelectorAll<HTMLElement>("[data-focus]") ?? []].find((e) => e.dataset.focus === now.name);
      if (again !== undefined && controlOf(again) !== null) {  // (a list's comes with its choices, a moment later)
        end();
        place(again);
        kept.current = { at, el: document.activeElement ?? again, name: now.name };
      }
    };
    const watch = new MutationObserver(back);
    const timer = setTimeout(end, BACK_WITHIN_MS);
    const acts = ["pointerdown", "keydown", "wheel"] as const;
    acts.forEach((act) => document.addEventListener(act, end, { capture: true, passive: true }));
    away.current = { name, stood: null, ill: false, stop: () => {
      watch.disconnect();
      clearTimeout(timer);
      acts.forEach((act) => document.removeEventListener(act, end, { capture: true }));
    } };
    const el = root();
    if (el) {
      watch.observe(el, { childList: true, subtree: true });
    }
  };
  const gone = () => kept.current !== null && kept.current.at === at && !kept.current.el.isConnected && nowhere();
  return {
    onFocusCapture: (e) => {
      if (placing.current) {
        return;
      }
      end();  // the player's own
      const el = e.target as HTMLElement;
      kept.current = { at, el, name: nameOf(el) };
    },
    onBlurCapture: () => {
      const left = kept.current;
      queueMicrotask(() => {
        if (left === null || kept.current !== left || document.activeElement === left.el) {
          return;
        }
        if (left.el.isConnected) {
          if (away.current === null) {
            kept.current = null;  // the player left it
          }
        } else if (gone()) {
          begin(left.name);
          kept.current = null;
        }
      });
    },
    lost: () => gone() || (away.current !== null &&
      (nowhere() || (away.current.ill && document.activeElement === away.current.stood))),
    stand: (to, ill = false) => {
      if (kept.current !== null && gone()) {
        begin(kept.current.name);
        kept.current = null;
      }
      if (to && away.current !== null) {
        away.current.ill = ill;
        place(to);
        away.current.stood = document.activeElement;
      }
    },
    standing: () => placing.current,
  };
}
