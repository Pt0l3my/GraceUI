// SPDX-License-Identifier: MIT
// choose.tsx: the window an action opens to ask for one of a topic's choices first (1.41, D502), as the game's menu does:
// the choices the topic publishes, with what is said of each, a search over a long list, then Cancel and OK. Nothing is
// chosen for the player but the one in use, whose OK sends nothing. OK closes it and hands the choice on: the command's
// answer is told where the action is.
import { useEffect, useRef, useState } from "preact/hooks";
import type { JsonObject, PageAction } from "../protocol.ts";
import { foundChoices, liveChoices } from "../model/choices.ts";
import { useTopic } from "./components.tsx";
import { useTopicHere } from "./context.ts";
import { Modal } from "./modal.tsx";
import { domId } from "./view-state.ts";

const SEARCH_OVER = 10;  // a list longer than this has a search over it

export function ChooseDialog({ space, id, topic, title, inUse, onPick, onClose }: {
  space: string; id: string; topic: string | null; title: string; inUse: string;
  onPick: (value: string) => void; onClose: () => void;
}) {
  const titleId = domId("choose-title", space, id);
  return (
    <Modal open={topic !== null} onClose={onClose} labelledBy={titleId} size="medium" asks>
      {topic !== null && <Choices space={space} topic={topic} title={title} titleId={titleId} inUse={inUse}
                                  onPick={onPick} onClose={onClose} />}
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
export function ActionChoice({ space, action, onPick, onClose }: {
  space: string; action: PageAction | null; onPick: (action: PageAction, value: string) => void; onClose: () => void;
}) {
  const data = useTopic(space, useTopicHere(action?.chosen?.topic));
  const inUse = data?.kind === "state" && action?.chosen !== undefined ? data.body[action.chosen.member] : undefined;
  return (
    <ChooseDialog space={space} id={action?.id ?? "none"} topic={action?.choices_from ?? null} title={action?.label ?? ""}
                  inUse={typeof inUse === "string" ? inUse : ""} onClose={onClose}
                  onPick={(value) => action !== null && onPick(action, value)} />
  );
}

function Choices({ space, topic, title, titleId, inUse, onPick, onClose }: {
  space: string; topic: string; title: string; titleId: string; inUse: string;
  onPick: (value: string) => void; onClose: () => void;
}) {
  const data = useTopic(space, topic);
  const body = data?.kind === "state" ? data.body : undefined;
  const all = liveChoices(body);
  const [query, setQuery] = useState("");
  const [mine, setPicked] = useState<string | null>(null);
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
    <form ref={form} class="choose" onSubmit={(e) => {
      e.preventDefault();
      if (!ready) {
        return;
      }
      onClose();
      if (picked !== inUse) {
        onPick(picked);
      }
    }}>
      <h2 id={titleId} class="modal__title">{title}</h2>
      {all.length > SEARCH_OVER && (
        <input type="search" class="field choose__search" placeholder="Search" aria-label="Search" value={query}
               maxLength={64} data-choose-search=""
               onInput={(e) => {
                 const typed = (e.currentTarget as HTMLInputElement).value;
                 const now = foundChoices(all, typed);
                 setQuery(typed);
                 if (typed !== "" && !now.some((c) => c.value === picked)) {
                   setPicked(now[0]?.value ?? "");  // so that Enter takes what was typed for
                 }
               }}
               onKeyDown={(e) => {
                 const by = e.key === "ArrowDown" ? 1 : e.key === "ArrowUp" ? -1 : 0;
                 if (by !== 0 && found.length > 0) {
                   e.preventDefault();
                   const at = found.findIndex((c) => c.value === picked);
                   const to = found[at < 0 ? (by > 0 ? 0 : found.length - 1) : Math.min(Math.max(at + by, 0), found.length - 1)]!;
                   setPicked(to.value);
                   document.getElementById(domId("choice", space, to.value))?.scrollIntoView({ block: "nearest" });
                 }
               }} />
      )}
      <div class="choose__list" role="radiogroup" aria-labelledby={titleId}>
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
      <div class="modal__actions">
        <button type="button" class="button button--secondary" onClick={onClose}>Cancel</button>
        <button type="submit" class="button button--primary" data-choose="ok" aria-disabled={!ready || undefined}
                data-why={ready ? undefined : "Choose one first."}>OK</button>
      </div>
    </form>
  );
}
