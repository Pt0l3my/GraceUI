// SPDX-License-Identifier: MIT
// asked.ts: what a window that asks for something first (a choice, a key, a row's words: D209, D502, D511) does once it
// has it, as the game's menu does (D528, D531): it sends it and stays open until the space has answered. Taken, it
// closes; refused, it says why over its buttons, and what was chosen is there for another try; asked something first, it
// shows the space's words and takes Yes. Left meanwhile, a refusal is told where the action is.
import { useLayoutEffect, useRef, useState } from "preact/hooks";

/** What the space said: taken, refused with its words, or a question asked first. */
export type WindowAnswer = { taken: true } | { taken: false; words: string; asks: boolean };
export type Ask<T> = (value: T, confirmed: boolean) => Promise<WindowAnswer>;

/** A key held down repeats itself, and the Enter that sent the first answer must not say Yes to the question after it. */
export function heldEnter(e: KeyboardEvent): void {
  if (e.repeat && e.key === "Enter") {
    e.preventDefault();
    e.stopPropagation();
  }
}

export function useAsked<T>(send: Ask<T>, onClose: () => void, onLate: (words: string) => void) {
  const [said, setSaid] = useState<{ words: string; asks: boolean } | null>(null);
  const [busy, setBusy] = useState(false);
  const gone = useRef(false);
  const under = useRef(false);  // one at a time, whatever has been drawn since
  // With the drawing, not after it: a window left before its first effects ran would never know that it had gone.
  useLayoutEffect(() => () => {
    gone.current = true;
  }, []);
  const asks = said?.asks === true;
  const ask = async (value: T): Promise<void> => {
    if (under.current) {
      return;
    }
    under.current = true;
    setBusy(true);
    const answer = await send(value, asks);
    under.current = false;
    if (gone.current) {
      if (!answer.taken && !answer.asks) {
        onLate(answer.words);
      }
      return;
    }
    setBusy(false);
    if (answer.taken) {
      onClose();
    } else {
      setSaid({ words: answer.words, asks: answer.asks });
    }
  };
  /** `still`: nothing in the window changes now, for what was sent is under way or asked about. */
  return { said, asks, busy, still: busy || asks, ask, unsay: () => setSaid(null) };
}
