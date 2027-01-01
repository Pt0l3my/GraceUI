// SPDX-License-Identifier: MIT
// words.tsx: the window a table's row action opens to change one of the row's texts (1.44, D511), as the game's menu does:
// a field with the text as it is, then Cancel and OK. Nothing is sent for a text left as it was, and none empty. It stays
// open until the space has answered: a refusal leaves what was typed, with the space's words under it.
import { useEffect, useLayoutEffect, useRef, useState } from "preact/hooks";
import type { RowWords } from "../protocol.ts";
import { cutBytes, oneParagraph } from "../model/words.ts";
import { type Ask, heldEnter, useAsked } from "./asked.ts";
import { Warning } from "./icons.tsx";
import { Modal } from "./modal.tsx";
import { domId } from "./view-state.ts";

export function WordsDialog({ space, id, title, field, text, onSend, onLate, onClose }: {
  space: string; id: string; title: string; field: RowWords | null; text: string;
  onSend: Ask<string>; onLate: (words: string) => void; onClose: () => void;
}) {
  const titleId = domId("words-title", space, id);
  return (
    <Modal open={field !== null} onClose={onClose} labelledBy={titleId} size="medium" asks>
      {field !== null && <Words titleId={titleId} title={title} field={field} text={text} onSend={onSend} onLate={onLate}
                                onClose={onClose} />}
    </Modal>
  );
}

function Words({ titleId, title, field, text, onSend, onLate, onClose }: {
  titleId: string; title: string; field: RowWords; text: string;
  onSend: Ask<string>; onLate: (words: string) => void; onClose: () => void;
}) {
  const [was] = useState(() => oneParagraph(text));  // as it was when the window opened, whatever comes meanwhile
  const [typed, setTyped] = useState(was);
  const { said, asks, busy, still, ask, unsay } = useAsked(onSend, onClose, onLate);
  const input = useRef<HTMLInputElement & HTMLTextAreaElement>(null);
  const most = Math.max(field.max, new TextEncoder().encode(was).length);  // shown whole, never cut unasked
  const mine = oneParagraph(typed);
  // The keys go to the field as the window opens, and again once a refusal gives it back; the caret after its words.
  useEffect(() => {
    if (!still) {
      input.current?.focus();
    }
  }, [still]);
  // The first keys may come before that effect: the window opens on the field (autofocus), its caret set before it does.
  useLayoutEffect(() => input.current?.setSelectionRange(was.length, was.length), []);
  const send = () => {
    if (busy || mine === "") {
      return;
    }
    if (mine === was && !asks) {
      onClose();
      return;
    }
    void ask(mine);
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
    unsay();  // a refusal was about what stood there
  };
  const fieldId = `${titleId}-field`;
  const saidId = `${titleId}-said`;
  const common = {
    id: fieldId, ref: input, value: typed, spellcheck: false, readOnly: still, onInput: change,
    autofocus: true, "data-words": "", "aria-describedby": said !== null ? saidId : undefined,
  };
  return (
    <form class="words" noValidate onKeyDownCapture={heldEnter} onSubmit={(e) => {
      e.preventDefault();
      send();
    }}>
      <h2 id={titleId} class="modal__title">{title}</h2>
      <label class="words__label" for={fieldId}>{field.label}</label>
      {field.prose === true
        ? <textarea {...common} class="field field--prose" rows={4} onKeyDown={(e) => {
            if (e.key === "Enter" && !e.isComposing) {
              e.preventDefault();  // one paragraph, as in game: Enter is OK
              send();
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
