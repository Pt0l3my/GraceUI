// SPDX-License-Identifier: MIT
// choose.tsx: the window an action opens to ask for one of a topic's choices first (1.41, D502), as the game's menu does:
// the choices the topic publishes, with what is said of each, a search over a long list, then Cancel and OK. Nothing is
// chosen for the player but the one in use, whose OK sends nothing. After OK it waits for the space's answer (asked.ts).
import { useEffect, useRef, useState } from "preact/hooks";
import type { JsonObject, PageAction } from "../protocol.ts";
import { foundChoices, liveChoices } from "../model/choices.ts";
import { type Ask, heldEnter, useAsked, type WindowAnswer } from "./asked.ts";
import { useTopic } from "./components.tsx";
import { useTopicHere } from "./context.ts";
import { Warning } from "./icons.tsx";
import { Modal } from "./modal.tsx";
import { domId } from "./view-state.ts";

const SEARCH_OVER = 10;  // a list longer than this has a search over it

export function ChooseDialog({ space, id, topic, title, inUse, onSend, onLate, onClose }: {
  space: string; id: string; topic: string | null; title: string; inUse: string;
  onSend: Ask<string>; onLate: (words: string) => void; onClose: () => void;
}) {
  const titleId = domId("choose-title", space, id);
  return (
    <Modal open={topic !== null} onClose={onClose} labelledBy={titleId} size="medium" asks>
      {topic !== null && <Choices space={space} topic={topic} title={title} titleId={titleId} inUse={inUse}
                                  onSend={onSend} onLate={onLate} onClose={onClose} />}
    </Modal>
  );
}

/** Keeps what an action offers to choose from at hand while its page is open, so that the window opens filled. */
export function ChoicesAhead({ space, from }: { space: string; from: readonly (string | undefined)[] }) {
  return <>{[...new Set(from)].map((topic) => topic !== undefined && <Ahead key={topic} space={space} topic={topic} />)}</>;
}

function Ahead({ space, topic }: { space: string; topic: string }) {
  useTopic(space, topic);
  return null;
}

/** A page's or a section's action's window: the one in use is the member its `chosen` names, the chosen row's own on a
 * page with a master list. */
export function ActionChoice({ space, action, onSend, onLate, onClose }: {
  space: string; action: PageAction | null; onLate: (words: string) => void; onClose: () => void;
  onSend: (action: PageAction, value: string, confirmed: boolean) => Promise<WindowAnswer>;
}) {
  const data = useTopic(space, useTopicHere(action?.chosen?.topic));
  const inUse = data?.kind === "state" && action?.chosen !== undefined ? data.body[action.chosen.member] : undefined;
  return (
    <ChooseDialog space={space} id={action?.id ?? "none"} topic={action?.choices_from ?? null} title={action?.label ?? ""}
                  inUse={typeof inUse === "string" ? inUse : ""} onClose={onClose} onLate={onLate}
                  onSend={(value, confirmed) => action === null ? Promise.resolve({ taken: true })
                    : onSend(action, value, confirmed)} />
  );
}

function Choices({ space, topic, title, titleId, inUse: used, onSend, onLate, onClose }: {
  space: string; topic: string; title: string; titleId: string; inUse: string;
  onSend: Ask<string>; onLate: (words: string) => void; onClose: () => void;
}) {
  const { said, asks, busy, still, ask, unsay } = useAsked(onSend, onClose, onLate);
  // The one in use as it was when OK was pressed: once the change is made its topic says the new one, before the answer.
  const [asked, setAsked] = useState<string | null>(null);
  const inUse = asked ?? used;
  const data = useTopic(space, topic);
  const body = data?.kind === "state" ? data.body : undefined;
  const all = liveChoices(body);
  const [query, setQuery] = useState("");
  const [mine, setMine] = useState<string | null>(null);
  const setPicked = (value: string) => {
    setMine(value);
    unsay();  // a refusal was about the one before it
  };
  const picked = mine ?? inUse;  // the one in use, however late its topic says it
  const found = foundChoices(all, query);
  const ready = found.some((c) => c.value === picked);
  const own = typeof body?.empty === "string" && [...body.empty].length <= 120 ? body.empty : "";
  const none = data === undefined ? "One moment…" : all.length > 0 ? "Nothing found"
    : own !== "" ? own : "Nothing to choose from yet";
  // The keys go to the search, or to the one chosen, once the choices are there; what comes later moves nothing.
  const form = useRef<HTMLFormElement>(null);
  const filled = all.length > 0;
  useEffect(() => {
    if (filled) {
      const find = (at: string) => form.current?.querySelector<HTMLElement>(at);
      (find("[data-choose-search]") ?? find("input:checked") ?? find("input"))?.focus();
    }
  }, [filled]);
  return (
    <form ref={form} class="choose" onKeyDownCapture={heldEnter} onSubmit={(e) => {
      e.preventDefault();
      if (!ready || busy) {
        return;
      }
      if (picked === inUse && !asks) {
        onClose();
        return;
      }
      setAsked(inUse);
      void ask(picked).then(() => setAsked(null));
    }}>
      <h2 id={titleId} class="modal__title">{title}</h2>
      {all.length > SEARCH_OVER && (
        <input type="search" class="field choose__search" placeholder="Search" aria-label="Search" value={query}
               maxLength={64} data-choose-search="" readOnly={still}
               onInput={(e) => {
                 const typed = (e.currentTarget as HTMLInputElement).value;
                 const now = foundChoices(all, typed);
                 setQuery(typed);
                 if (typed !== "" && !now.some((c) => c.value === picked)) {
                   setPicked(now[0]?.value ?? "");  // so that Enter takes what was typed for
                 }
               }}
               onKeyDown={(e) => {
                 const by = still ? 0 : e.key === "ArrowDown" ? 1 : e.key === "ArrowUp" ? -1 : 0;
                 if (by !== 0 && found.length > 0) {
                   e.preventDefault();
                   const at = found.findIndex((c) => c.value === picked);
                   const to = found[at < 0 ? (by > 0 ? 0 : found.length - 1) : Math.min(Math.max(at + by, 0), found.length - 1)]!;
                   setPicked(to.value);
                   document.getElementById(domId("choice", space, to.value))?.scrollIntoView({ block: "nearest" });
                 }
               }} />
      )}
      <div class="choose__list" role="radiogroup" aria-labelledby={titleId} aria-disabled={still || undefined}
           onClickCapture={(e) => still && e.preventDefault()}
           onKeyDownCapture={(e) => still && e.key !== "Tab" && e.key !== "Enter" && e.key !== "Escape" && e.preventDefault()}>
        {found.map((c) => (
          <label class="choose__row" key={c.value} id={domId("choice", space, c.value)} data-choice={c.value}>
            <input type="radio" class="visually-hidden" name={titleId} value={c.value} checked={c.value === picked}
                   onChange={() => setPicked(c.value)} />
            <span class="choose__label">{c.label}</span>
            {(c.value === inUse || c.note !== "") && (
              <span class="choose__note">{[c.value === inUse ? "In use" : "", c.note].filter((w) => w !== "").join(" · ")}</span>
            )}
          </label>
        ))}
        {found.length === 0 && <p class="choose__none" role="status">{none}</p>}
      </div>
      {said !== null && (
        <p class={asks ? "prose" : "row__refusal"} role="alert" data-said="">{!asks && <Warning />} {said.words}</p>
      )}
      <div class="modal__actions">
        <button type="button" class="button button--secondary" onClick={onClose}>Cancel</button>
        <button type="submit" class="button button--primary" data-choose="ok" aria-disabled={!ready || busy || undefined}
                data-why={ready ? undefined : "Choose one first."}>
          {busy ? "One moment…" : asks ? "Yes" : "OK"}
        </button>
      </div>
    </form>
  );
}
