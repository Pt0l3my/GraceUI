// SPDX-License-Identifier: MIT
// focus.ts: focus that was in something of the page when it went (a tab with nothing in it any more, D432; another
// scope's list, D431). The browser drops such focus to the document's body, where a keyboard's next Tab starts again at
// the page's top; the page puts it back where the player would look for it, and only then: never from a player whose
// focus is anywhere else, or nowhere because they pressed on nothing.
import { useRef } from "preact/hooks";

export interface LostFocus {
  onFocusCapture: (e: FocusEvent) => void;
  onBlurCapture: () => void;
  /** Whether focus was last in here, on something that went not longer ago than `within` ms, and is nowhere now. */
  lost: (within: number) => boolean;
}

/** Follows focus within one element; `at` is what it belongs to (a page): nothing is put back once that is another. */
export function useLostFocus(at: string): LostFocus {
  const was = useRef<{ at: string; el: Element; went?: number } | null>(null);
  return {
    onFocusCapture: (e) => {
      was.current = { at, el: e.target as Element };
    },
    onBlurCapture: () => {
      const left = was.current;
      queueMicrotask(() => {
        if (left === null || was.current !== left || document.activeElement === left.el) {
          return;
        }
        if (left.el.isConnected) {
          was.current = null;  // the player left it
        } else {
          left.went = performance.now();
        }
      });
    },
    lost: (within) => was.current !== null && was.current.at === at && !was.current.el.isConnected &&
      (was.current.went === undefined || performance.now() - was.current.went <= within) &&
      (document.activeElement === null || document.activeElement === document.body),
  };
}
