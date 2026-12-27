// SPDX-License-Identifier: MIT
// words.tsx: the window a table's row action opens to change one of the row's texts (1.44, D511), as the game's menu does:
// a field with the text as it is, then Cancel and OK. Nothing is sent for a text left as it was, and none empty. It stays
// open until the space has answered: a refusal leaves what was typed, with the space's words under it.
import { useEffect, useLayoutEffect, useRef, useState } from "preact/hooks";
import type { RowWords } from "../protocol.ts";
import { cutBytes, oneParagraph } from "../model/words.ts";
import { Warning } from "./icons.tsx";
import { Modal } from "./modal.tsx";
import { domId } from "./view-state.ts";

/** What the space said to the words: taken, refused with its words, or a question asked first. */
export type WordsAnswer = { taken: true } | { taken: false; words: string; asks: boolean };

export function WordsDialog({ space, id, title, field, text, onSend, onClose }: {
  space: string; id: string; title: string; field: RowWords | null; text: string;
  onSend: (value: string, confirmed: boolean) => Promise<WordsAnswer>; onClose: () => void;
}) {
  const titleId = domId("words-title", space, id);
  return (
    <Modal open={field !== null} onClose={onClose} labelledBy={titleId} size="medium" asks>
      {field !== null && <Words titleId={titleId} title={title} field={field} text={text} onSend={onSend} onClose={onClose} />}
    </Modal>
  );
}

function Words({ titleId, title, field, text, onSend, onClose }: {
  titleId: string; title: string; field: RowWords; text: string;
  onSend: (value: string, confirmed: boolean) => Promise<WordsAnswer>; onClose: () => void;
}) {
  const [was] = useState(() => oneParagraph(text));  // as it was when the window opened, whatever comes meanwhile
  const [typed, setTyped] = useState(was);
  const [said, setSaid] = useState<{ words: string; asks: boolean } | null>(null);
  const [busy, setBusy] = useState(false);
  const input = useRef<HTMLInputElement & HTMLTextAreaElement>(null);
  const most = Math.max(field.max, new TextEncoder().encode(was).length);  // shown whole, never cut unasked
  const mine = oneParagraph(typed);
  const asks = said?.asks === true;
  // The keys go to the field as the window opens, and again once a refusal gives it back; the caret after its words.
  useEffect(() => {
    if (!busy && !asks) {
      input.current?.focus();
    }
  }, [busy, asks]);
  // The first keys may come before that effect: the window opens on the field (autofocus), its caret set before it does.
  useLayoutEffect(() => input.current?.setSelectionRange(was.length, was.length), []);
  const send = async () => {
    if (busy || mine === "") {
      return;
    }
    if (mine === was && !asks) {
      onClose();
      return;
    }
    setBusy(true);
    const answer = await onSend(mine, asks);
    setBusy(false);
    if (answer.taken) {
      onClose();
    } else {
      setSaid({ words: answer.words, asks: answer.asks });
    }
  };
  const change = (e: Event) => {
    const at = e.currentTarget as HTMLInputElement | HTMLTextAreaElement;
    const next = cutBytes(at.value.replace(/[\r\n\t]+/g, " "), most);
    if (next !== at.value) {
      const caret = Math.min(at.selectionStart ?? next.length, next.length);
      at.value = next;
      at.setSelectionRange(caret, caret);
    }
    setTyped(next);
    setSaid(null);  // a refusal was about what stood there
  };
  const fieldId = `${titleId}-field`;
  const saidId = `${titleId}-said`;
  const common = {
    id: fieldId, ref: input, value: typed, spellcheck: false, readOnly: busy || asks, onInput: change,
    autofocus: true, "data-words": "", "aria-describedby": said !== null ? saidId : undefined,
  };
  return (
    <form class="words" noValidate onSubmit={(e) => {
      e.preventDefault();
      void send();
    }}>
      <h2 id={titleId} class="modal__title">{title}</h2>
      <label class="words__label" for={fieldId}>{field.label}</label>
      {field.prose === true
        ? <textarea {...common} class="field field--prose" rows={4} onKeyDown={(e) => {
            if (e.key === "Enter" && !e.isComposing) {
              e.preventDefault();  // one paragraph, as in game: Enter is OK
              void send();
            }
          }} />
        : <input {...common} type="text" class="field" autocomplete="off" />}
      {said !== null && (
        <p id={saidId} class={asks ? "prose" : "row__refusal"} role="alert">{!asks && <Warning />} {said.words}</p>
      )}
      <div class="modal__actions">
        <button type="button" class="button button--secondary" onClick={onClose}>Cancel</button>
        <button type="submit" class="button button--primary" data-words-ok="" aria-disabled={busy || mine === "" || undefined}
                data-why={mine === "" ? "Type something first." : undefined}>
          {busy ? "One moment…" : asks ? "Yes" : "OK"}
        </button>
      </div>
    </form>
  );
}
