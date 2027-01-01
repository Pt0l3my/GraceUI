// SPDX-License-Identifier: MIT
// capture.tsx: a row action that captures first (protocol 1.4, G37, D209): a key, with its modifiers, or a pad chord
// from two pickers, then sent as the action's "value". The browser has no pad in v1 (§5.9), so a chord is chosen, never
// held. Escape cancels, as in any modal. Once sent it waits for the space's answer (asked.ts): a key that is refused is
// told here, and another may be pressed at once.
import { useLayoutEffect, useRef, useState } from "preact/hooks";
import { chordValue, keyText, PAD_BUTTONS } from "../model/keys.ts";
import { type Ask, heldEnter, useAsked } from "./asked.ts";
import { Warning } from "./icons.tsx";
import { Modal } from "./modal.tsx";
import { domId } from "./view-state.ts";

export function CaptureDialog({ space, id, kind, title, onSend, onLate, onClose }: {
  space: string; id: string; kind: "key" | "chord" | null; title: string;
  onSend: Ask<string | number>; onLate: (words: string) => void; onClose: () => void;
}) {
  const titleId = domId("capture-title", space, id);
  return (
    <Modal open={kind !== null} onClose={onClose} labelledBy={titleId} size="small" asks>
      {kind !== null && <Capture titleId={titleId} kind={kind} title={title} onSend={onSend} onLate={onLate}
                                 onClose={onClose} />}
    </Modal>
  );
}

function Capture({ titleId, kind, title, onSend, onLate, onClose }: {
  titleId: string; kind: "key" | "chord"; title: string;
  onSend: Ask<string | number>; onLate: (words: string) => void; onClose: () => void;
}) {
  const { said, asks, busy, still, ask, unsay } = useAsked(onSend, onClose, onLate);
  const [anchor, setAnchor] = useState(0);
  const [key, setKey] = useState(12);  // D-pad Up, then View: EldenNet's chord, the likeliest one
  const [words, setWords] = useState<string | null>(null);
  const [value, setValue] = useState<string | number>("");  // what was sent last, for Yes
  const field = useRef<HTMLButtonElement>(null);
  const yes = useRef<HTMLButtonElement>(null);
  // The keys come to the key's own field again after a refusal, and to Yes once the space asks: as the words are drawn,
  // not a frame after them, or an Enter in between would go to what had the focus before.
  const refused = said !== null && !asks;
  useLayoutEffect(() => {
    (asks ? yes : field).current?.focus();
  }, [asks, refused]);
  const send = (next: string | number) => {
    if (still) {
      return;
    }
    setWords(null);
    unsay();
    setValue(next);
    void ask(next);
  };
  const pickers = (label: string, at: number, name: string, set: (i: number) => void) => (
    <label class="picker-row">
      <span>{label}</span>
      <select class="field" value={at} data-capture={name} disabled={still}
              onChange={(e) => {
                set(Number((e.target as HTMLSelectElement).value));
                setWords(null);
                unsay();
              }}>
        {PAD_BUTTONS.map((b, i) => <option key={b.bit} value={i}>{b.name}</option>)}
      </select>
    </label>
  );
  return (
    <>
      <h2 id={titleId} class="modal__title">{title}</h2>
      {kind === "key" ? (
        <>
          <p class="prose">Press the key to use, with Ctrl, Shift or Alt if you like.</p>
          <button type="button" class="keycap keycap--wide" autofocus data-capture="key" ref={field}
                  onKeyDown={(e) => {
                    if (e.key === "Escape" || e.key === "Tab") {
                      return;  // Escape cancels and Tab moves on, as in any modal
                    }
                    e.preventDefault();  // F5 and F11 come here, not to the browser, while this has focus (§5.9)
                    e.stopPropagation();
                    const picked = keyText(e);
                    if (picked !== undefined) {
                      send(picked);
                    } else if (!still && !["Shift", "Control", "Alt", "Meta"].includes(e.key)) {
                      unsay();
                      setWords("That key cannot be a hotkey.");
                    }
                  }}>
            {still && typeof value === "string" && value !== "" ? value : "Press a key…"}
          </button>
        </>
      ) : (
        <>
          <p class="prose">Choose the button held first, then the one pressed while it is held.</p>
          {pickers("Held first", anchor, "anchor", setAnchor)}
          {pickers("Then pressed", key, "chord-key", setKey)}
        </>
      )}
      {words !== null && <p class="row__note" role="status">{words}</p>}
      {said !== null && (
        <p class={asks ? "prose" : "row__refusal"} role="alert" data-said="">{!asks && <Warning />} {said.words}</p>
      )}
      {kind === "key" && !asks && <p class="row__note">While this waits, F5 and F11 come here, not to the browser.</p>}
      <div class="modal__actions">
        <button type="button" class="button button--secondary" onClick={onClose}>Cancel</button>
        {asks ? (
          <button type="button" class="button button--primary" data-capture-yes="" ref={yes}
                  aria-disabled={busy || undefined} onKeyDown={heldEnter} onClick={() => void ask(value)}>
            {busy ? "One moment…" : "Yes"}
          </button>
        ) : (
          <>
            <button type="button" class="button button--secondary" data-capture-none="" aria-disabled={busy || undefined}
                    onClick={() => send(kind === "key" ? "" : 0)}>
              {kind === "key" ? "No key" : "No pad chord"}
            </button>
            {kind === "chord" && (
              <button type="button" class="button button--primary" data-capture-use="" aria-disabled={busy || undefined}
                      onClick={() => {
                        if (anchor === key) {
                          unsay();
                          setWords("Choose two different buttons.");
                          return;
                        }
                        send(chordValue(PAD_BUTTONS[anchor]!.bit, PAD_BUTTONS[key]!.bit));
                      }}>
                {busy ? "One moment…" : "Use"}
              </button>
            )}
          </>
        )}
      </div>
    </>
  );
}
