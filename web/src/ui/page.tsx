// SPDX-License-Identifier: MIT
// page.tsx: one page of a space (DESIGN §4.2.4): its header with the help mark and its dialog (purpose, steps,
// Related), the header actions (a destructive one behind its confirmation), the tabs, the section cards with their
// Advanced disclosures, the blocks (settings rows, shortcut rows, components) and the Related card. Everything drawn is
// in the page's description (invariant 12); nothing absent is hinted at (invariant 2).
import type { ComponentChildren } from "preact";
import { useContext, useEffect, useLayoutEffect, useRef, useState } from "preact/hooks";
import type { Json, JsonObject, Page, PageAction, PageBlock, PageSection } from "../protocol.ts";
import { pageById, parseLink, sectionsOf } from "../model/layout.ts";
import { memberKey, namesMember } from "../model/member.ts";
import { refusalWords } from "../model/session.ts";
import type { Session, TopicData } from "../model/session.ts";
import type { Answer } from "../transport/transport.ts";
import {
  FlowContext, FollowContext, followOf, GreyedContext, MapChoiceContext, MasterContext, ScopeContext, topicFor, useSession,
  useTopicHere,
} from "./context.ts";
import type { Greyed, MapChoice } from "./context.ts";
import { usePassed, useSections, useTabs } from "./tabs.ts";
import { useKeptFocus } from "./focus.ts";
import { ComponentBlock, useLiveTopic, useTopic } from "./components.tsx";
import { LivePage, release } from "./live.ts";
import { Arrow, Chevron, Cross, HelpMark, Lozenge, SwitchWord, Warning } from "./icons.tsx";
import { focusHeading, revealSetting } from "./navigate.ts";
import { SettingRow } from "./row.tsx";
import {
  advancedOpen, choose, chooseByHand, chosen, domId, expected, forgetExpected, isCollapsed, rowToShow, sectionId,
  toggleAdvanced, toggleSection,
} from "./view-state.ts";
import type { PageMaster } from "../protocol.ts";
import type { WindowAnswer } from "./asked.ts";
import { ActionChoice, ChoicesAhead } from "./choose.tsx";
import { PlaceDialog, placeWhy } from "./place.tsx";
import { ConfirmDialog, Modal } from "./modal.tsx";
import { FormBlock } from "./form.tsx";
import { EditorBlockView } from "./editor.tsx";
import { UploadBlock } from "./upload.tsx";
import { FilterBar, useFilterBar } from "./filter-bar.tsx";
import type { Paged } from "./paged.tsx";
import { PagingFoot, PagingTop, pagedWords, useOwnChoices, usePaged, useScope } from "./paged.tsx";
import { filters, gatesOpened, openGate } from "./view-state.ts";
import { railOrder } from "../model/layout.ts";
import { FRESH, grouped } from "../model/filter.ts";
import { pairWords, picks, placed, rowsOf } from "../model/side.ts";
import { DocumentBlock } from "./document.tsx";
import { FlowButtons, FlowSteps } from "./flow.tsx";
import { flowStep } from "../model/flow.ts";
import { dropDrafts } from "../model/editor.ts";

// The framework topic a space's greyed pages come on (D188): {"greyed": {page: words}, "inactive": words, "settings":
// {page: the key of the setting behind its words}}, the last optional (D389).
const SPACE_STATE = "space.state";

function wordsOf(value: Json | undefined): string | null {
  return typeof value === "string" && value.length > 0 && value.length <= 200 ? value : null;
}

/** A page's words if its space has greyed it, else null: named in `greyed`, or every page with `inactive`. */
export function greyedWords(body: { [key: string]: Json } | undefined, page: string): string | null {
  if (body === undefined) {
    return null;
  }
  const greyed = body.greyed;
  if (typeof greyed === "object" && greyed !== null && !Array.isArray(greyed)) {
    const own = wordsOf(greyed[page]);
    if (own !== null) {
      return own;
    }
  }
  return wordsOf(body.inactive);
}

/** The key of the setting its space names behind a page it has greyed (D389), or null. */
export function greyedSetting(body: { [key: string]: Json } | undefined, page: string): string | null {
  const by = body?.settings;
  const key = typeof by === "object" && by !== null && !Array.isArray(by) ? by[page] : undefined;
  return typeof key === "string" && greyedWords(body, page) !== null ? key : null;
}

/** A header switch (D256): its label and a switch showing the state the space publishes ("Not known yet" until it has
 * come); a press sends its command with {on} flipped, and nothing changes until the space publishes (invariant 1). One
 * with words to confirm asks them before it is turned on, never before it is turned off (1.34, D410). */
function HeaderSwitch({ space, action, inert, onAsk, onRefusal }: {
  space: string; action: PageAction; inert: boolean; onAsk: () => void; onRefusal: (words: string) => void;
}) {
  const session = useSession();
  const data = useTopic(space, action.state?.topic);
  const raw = data?.kind === "state" && action.state ? data.body[action.state.field] : undefined;
  const on = typeof raw === "boolean" ? raw : null;
  const flip = async () => {
    if (on === null || inert) {
      return;
    }
    if (action.confirm !== undefined && !on) {
      onAsk();
      return;
    }
    const answer = await session.command(space, action.command, { on: !on });
    if (!answer.ok) {
      onRefusal(refusalWords(answer));
    }
  };
  return (
    <button type="button" role="switch" class="button button--secondary header-switch" data-action={action.id}
            data-focus={`action:${action.id}`} aria-checked={on ?? false}
            aria-disabled={inert || on === null || undefined}
            aria-haspopup={action.confirm !== undefined && on === false ? "dialog" : undefined}
            onClick={() => void flip()}>
      <span data-focus-label="">{action.label}</span>
      {on === null
        ? <span class="header-switch__unknown">Not known yet</span>
        : (
          <>
            <SwitchWord on={on} />
            <span class="switch header-switch__switch" aria-hidden="true"><span class="switch__knob" /></span>
          </>
        )}
    </button>
  );
}

function TagMark({ tag }: { tag: Page["tag"] }) {
  if (tag === undefined) {
    return null;
  }
  return (
    <span class="tag" title="Arrives in a later version">
      {tag === "wip" ? "WIP" : "Later"}
      <span class="visually-hidden"> (arrives in a later version)</span>
    </span>
  );
}

/** A block whose family the chosen row alone names, on a page its scope alone greys: no scope's, it stays open (D430). */
function RowsOwn({ block, children }: { block: PageBlock; children: ComponentChildren }) {
  const greyed = useContext(GreyedContext);
  if (block.topic === undefined || !useContext(FollowContext).ofRow.has(block.topic)) {
    return <>{children}</>;
  }
  const open: Greyed = { ...greyed, words: (id) => (id === greyed.page ? null : greyed.words(id)) };
  return <GreyedContext.Provider value={greyed.scopeAlone === true ? open : greyed}>{children}</GreyedContext.Provider>;
}

/** A section's blocks; `stops` names a form's focus stops as grace-view's (its section's id, and "a" in Advanced). */
function Blocks({ space, blocks, stops }: { space: string; blocks: PageBlock[]; stops: string }) {
  const session = useSession();
  const row = useContext(FollowContext).key;
  // A form or an upload about the chosen row (D499) is that row's: its own words, its own answers.
  const stopOf = (block: PageBlock, i: number): string => `${stops}${i}${block.key !== undefined ? `@${row ?? ""}` : ""}`;
  return (
    <>
      {blocks.map((block, i) => block.kind === "component"
        ? (
          <div class="block block--component" key={`c${i}`}>
            <RowsOwn block={block}><ComponentBlock space={space} block={block} /></RowsOwn>
          </div>
        )
        : block.kind === "form"
        ? (
          <div class="block block--form" key={`f${stopOf(block, i)}`}>
            <FormBlock space={space} block={block} stop={stopOf(block, i)} />
          </div>
        )
        : block.kind === "editor"
        ? (
          <div class="block block--editor" key={`e${i}`}>
            <RowsOwn block={block}><EditorBlockView space={space} block={block} stop={`${stops}${i}`} /></RowsOwn>
          </div>
        )
        : block.kind === "upload"
        ? (
          <div class="block block--upload" key={`u${stopOf(block, i)}`}>
            <UploadBlock space={space} block={block} stop={stopOf(block, i)} />
          </div>
        )
        : block.kind === "document"
        ? <div class="block block--document" key={`d${i}`}><DocumentBlock space={space} block={block} /></div>
        : <RowsBlock key={`r${i}`} space={space} keys={block.keys ?? []} shortcuts={block.kind === "shortcuts"} />)}
    </>
  );
}

/** A block of settings, or of shortcuts to them, a row each, but for one that stands on another's (D425, D444). */
function RowsBlock({ space, keys, shortcuts }: { space: string; keys: string[]; shortcuts: boolean }) {
  const session = useSession();
  const inFlow = useContext(FlowContext);
  const settingOf = (key: string) => session.setting(space, key);
  const rows = rowsOf(keys, settingOf, shortcuts);
  const pages = session.space(space)?.pages.value;
  const words = pairWords(rows, settingOf, (s) => (
    shortcuts && !inFlow ? `  Lives in ${pages ? pageById(pages, s.home)?.name ?? "" : ""}` : ""));
  const block = useRef<HTMLDivElement>(null);
  useLayoutEffect(() => {  // CSSOM, which the CSP allows (no inline style)
    block.current?.style.setProperty("--lead", String(words?.lead ?? 0));
    block.current?.style.setProperty("--beside", String(words?.beside ?? 0));
  }, [words?.lead, words?.beside]);
  return (
    <div ref={block} class="block block--rows">
      {rows.map(({ key, beside }) => beside === undefined
        ? <SettingRow key={key} space={space} settingKey={key} shortcut={shortcuts} />
        : (
          <div class={picks(settingOf(key)) ? "row-pair row-pair--pickers" : "row-pair"} key={key}>
            <SettingRow space={space} settingKey={key} shortcut={shortcuts} />
            <SettingRow space={space} settingKey={beside} shortcut={shortcuts} beside />
          </div>
        ))}
    </div>
  );
}

// A section's live status (D202): {word, tone} from its topic's body or a member of it; null while unpublished.
function sectionStatus(data: TopicData | undefined, field: string | undefined): { word: string; tone: string } | null {
  if (data?.kind !== "state") {
    return null;
  }
  const raw: Json | undefined = field !== undefined ? data.body[field] : data.body;
  if (typeof raw !== "object" || raw === null || Array.isArray(raw)) {
    return null;
  }
  const word = typeof raw.word === "string" && raw.word !== "" && raw.word.length <= 64 ? raw.word : null;
  if (word === null) {
    return null;
  }
  const tone = typeof raw.tone === "string" && ["moss", "ember", "glint", "rot"].includes(raw.tone) ? raw.tone : "glint";
  return { word, tone };
}

/** An action that opens a page once answered ok (D278): opened if the player is still on the page that sent it. */
function opened(session: ReturnType<typeof useSession>, space: string, from: string, action: PageAction): void {
  const now = session.route.value;
  if (action.opens !== undefined && now && now.space === space && now.page === from &&
      session.open(space, action.opens)) {
    focusHeading();
  }
}

/** The slow commands' actions under way (D216, D466), each by its place and its id, as the game's menu has them: such an
 * action reads "Working…", and another press of it does nothing, until its answer comes. `during` answers null for a
 * press it did not send. */
function useRunning(session: Session) {
  const now = useRef(new Set<string>());
  const [, redraw] = useState(0);
  const is = (at: string, action: PageAction) => now.current.has(`${at}/${action.id}`);
  return {
    is,
    words: (at: string, action: PageAction) => (is(at, action) ? "Working…" : action.label),
    during: async (space: string, at: string, action: PageAction, carried: JsonObject = {}): Promise<Answer | null> => {
      if (!session.slow(space, action.command)) {
        return session.action(space, action, carried);  // a destructive one carries its confirmation (D173)
      }
      if (is(at, action)) {
        return null;
      }
      now.current.add(`${at}/${action.id}`);
      redraw((n) => n + 1);
      const answer = await session.action(space, action, carried);  // never rejects
      now.current.delete(`${at}/${action.id}`);
      redraw((n) => n + 1);
      return answer;
    },
  };
}

/** What an action's command carries: the chosen row's id (D503), a choice (D502) and the space's question answered. */
function carriedBy(action: PageAction, row: string | null, value?: string, confirmed = false): JsonObject {
  return { ...(action.key !== undefined && row !== null ? { [action.key]: row } : {}),
           ...(value !== undefined ? { value } : {}), ...(value !== undefined && confirmed ? { confirm: true } : {}) };
}

/** What the window an action chose from shows of the space's answer (D531); null: the same is under way already. */
function windowAnswer(answer: Answer | null, confirmed: boolean): WindowAnswer {
  if (answer?.ok === true) {
    return { taken: true };
  }
  const said: Answer = answer ?? { ok: false, error: "busy" };
  const asks = !said.ok && said.error === "confirm_required" && !confirmed;
  return { taken: false, words: asks && !said.ok ? said.detail ?? "Use it here?" : refusalWords(said), asks };
}

/** An action pressed once that asks something first: with the chosen row it was pressed for, where it is about one. Its
 * question goes with that row, never on to the next one chosen (D535); so do the words of a refusal. */
interface Asked { action: PageAction; row: string | null }
const askedOf = (action: PageAction, row: string | null): Asked => ({ action, row: action.key !== undefined ? row : null });
const standing = (asked: Asked | null, row: string | null): PageAction | null =>
  asked !== null && (asked.action.key === undefined || asked.row === row) ? asked.action : null;
interface Refusal { words: string; row: string | null }
const refusalOf = (action: PageAction | null, row: string | null, words: string): Refusal =>
  ({ words, row: action?.key !== undefined ? row : null });
const refusalNow = (refusal: Refusal | null, row: string | null): string | null =>
  refusal !== null && (refusal.row === null || refusal.row === row) ? refusal.words : null;

/** Why an action about the chosen row takes no press while none is (D503), as in game. */
const NO_ROW = "Choose one in the list first.";

function SectionCard({ space, page, section }: { space: string; page: Page; section: PageSection }) {
  const session = useSession();
  const greyed = useContext(GreyedContext);
  const inert = greyed.words(greyed.page) !== null;
  const silent = useSaysNothing(space, page, section);
  const row = useContext(FollowContext).key;
  const [asked, setAsking] = useState<Asked | null>(null);
  const [chosenFor, setChoosing] = useState<Asked | null>(null);    // (D502)
  const [placing, setPlacing] = useState<PageAction | null>(null);  // (D506)
  const [refusedOf, setRefusal] = useState<Refusal | null>(null);
  const asking = standing(asked, row);
  const choosing = standing(chosenFor, row);
  const refusal = refusalNow(refusedOf, row);
  const status = sectionStatus(useLiveTopic(space, section.status?.topic), section.status?.field);
  const actions = section.actions ?? [];
  const running = useRunning(session);
  const act = async (action: PageAction) => {
    setRefusal(null);
    const answer = await running.during(space, section.id, action, carriedBy(action, row));
    if (answer === null) {
      return;
    }
    if (!answer.ok) {
      setRefusal(refusalOf(action, row, refusalWords(answer)));
    } else {
      opened(session, space, page.id, action);
    }
  };
  const sendChoice = async (action: PageAction, value: string, confirmed: boolean) => {
    setRefusal(null);
    const answer = await running.during(space, section.id, action, carriedBy(action, row, value, confirmed));
    if (answer?.ok === true) {
      opened(session, space, page.id, action);
    }
    return windowAnswer(answer, confirmed);
  };
  const collapsed = isCollapsed(space, page.id, section);
  const headId = domId("sect-head", space, page.id, section.id);
  const bodyId = domId("sect", space, page.id, section.id);
  const advId = sectionId(space, page.id, section.id);
  const advBody = domId("adv", space, page.id, section.id);
  const advOpen = advancedOpen.value.has(advId);
  const hasAdvanced = (section.advanced ?? []).length > 0;
  // A flow's step is read from its top down (D422): its sections do not fold unless one starts folded, and a section's
  // own buttons stand under what they are pressed for.
  const flow = page.flow !== undefined;
  const folds = !flow || section.collapsed === true;
  if (silent) {
    return null;
  }
  const live = status !== null && (
    <span class="card__status" role="status">
      <span class={`lamp__dot lamp__dot--${status.tone}`} aria-hidden="true" />
      <span>{status.word}</span>
    </span>
  );
  const extras = (actions.length > 0 || (!flow && live)) && (
    <div class={flow ? "card__extras card__extras--foot" : "card__extras"}>
      {actions.map((action) => {
        const why = action.key !== undefined && row === null ? NO_ROW : placeWhy(session, space, action);
        const off = inert || why !== undefined;
        return (
        <button type="button" key={action.id} data-section-action={action.id}
                data-focus={`section-action:${section.id}/${action.id}`}
                class={`button ${flow ? "" : "button--small "}button--${action.tone === "destructive" ? "danger" : action.tone}`}
                aria-disabled={off || running.is(section.id, action) || undefined}
                data-why={inert ? undefined : why}
                aria-busy={running.is(section.id, action) || undefined}
                onClick={() => (off || running.is(section.id, action) ? undefined
                  : action.choices_from !== undefined ? setChoosing(askedOf(action, row))
                  : action.place !== undefined ? setPlacing(action)
                    : action.confirm !== undefined || action.tone === "destructive"
                      ? setAsking(askedOf(action, row)) : void act(action))}>
          {running.words(section.id, action)}
        </button>
        );
      })}
      {!flow && live}
    </div>
  );
  const refused = refusal !== null && <p class="row__refusal" role="alert"><Warning /> {refusal}</p>;
  const name = (
    <span class="card__name">
      <span class="eyebrow" data-focus-label="">{section.title}</span>
      {section.chip !== undefined && <span class="card__chip" data-focus-value="">{section.chip}</span>}
    </span>
  );
  return (
    <section class="card" data-section={section.id} aria-labelledby={headId}>
      <div class="card__headrow">
        <h2 class="card__head">
          {!folds ? <span id={headId} class="card__still">{name}</span> : <button type="button" id={headId} class="card__toggle" aria-expanded={!collapsed}
                  data-focus={`section:${section.id}`}
                  aria-controls={collapsed ? undefined : bodyId} onClick={() => toggleSection(space, page.id, section)}>
            {name}
            <Chevron open={!collapsed} />
          </button>}
        </h2>
        {flow ? live : extras}
      </div>
      {!flow && refused}
      <ConfirmDialog space={space} action={asking} onClose={() => setAsking(null)}
                     onConfirm={(a) => void act(a)} />
      <ChoicesAhead space={space} from={actions.map((a) => a.choices_from)} />
      <ActionChoice space={space} action={choosing} onClose={() => setChoosing(null)}
                    onLate={(words) => setRefusal(refusalOf(chosenFor?.action ?? null, chosenFor?.row ?? null, words))}
                    onSend={sendChoice} />
      <PlaceDialog space={space} action={placing} onClose={() => setPlacing(null)} />
      {section.description !== undefined && <p class="card__desc">{section.description}</p>}
      {!collapsed && (
        <div class="card__body" id={bodyId}>
          <Blocks space={space} blocks={section.blocks} stops={`${section.id}/`} />
          {hasAdvanced && (
            <div class="advanced">
              <button type="button" class="advanced__toggle" aria-expanded={advOpen}
                      data-focus={`advanced:${section.id}`}
                      aria-controls={advOpen ? advBody : undefined} onClick={() => toggleAdvanced(advId)}>
                Advanced
              </button>
              {advOpen && (
                <div id={advBody} class="advanced__body">
                  <Blocks space={space} blocks={section.advanced ?? []} stops={`${section.id}/a`} />
                </div>
              )}
            </div>
          )}
          {flow && extras}
          {flow && refused}
        </div>
      )}
    </section>
  );
}

/** Whether a section is a sentence of the space's alone and there is none now, with no words of its own for that: it is
 * not drawn, title and all, as nothing is said of what there is not (D419); as page_view.cpp's says_nothing. */
function useSaysNothing(space: string, page: Page, section: PageSection): boolean {
  const block = section.blocks[0];
  const alone = page.flow === undefined && section.blocks.length === 1 && section.status === undefined &&
    (section.actions ?? []).length === 0 && (section.advanced ?? []).length === 0 && block?.kind === "component" &&
    block.component === "computed_sentence" && (typeof block.props?.empty !== "string" || block.props.empty === "");
  const topic = useTopicHere(alone ? block?.topic : undefined);
  const data = useLiveTopic(space, topic);
  if (!alone) {
    return false;
  }
  const whole = data?.kind === "state" ? data.body : undefined;
  const field = typeof block.props?.field === "string" ? block.props.field : undefined;
  const body = field === undefined ? whole : whole?.[field];
  const sentence = typeof body === "object" && body !== null && !Array.isArray(body) ? body.sentence : undefined;
  return typeof sentence !== "string" || sentence === "";
}

function RelatedCard({ space, page }: { space: string; page: Page }) {
  const session = useSession();
  const links = page.related.flatMap((link) => {
    const to = parseLink(space, link);
    const pages = session.space(to.space)?.pages.value;
    const target = pages ? pageById(pages, to.page) : undefined;
    return target ? [{ link, to, target }] : [];  // a page the view does not have is not offered (invariant 2)
  });
  if (links.length === 0) {
    return null;
  }
  const headId = domId("related", space, page.id);
  return (
    <section class="card card--related" aria-labelledby={headId}>
      <h2 id={headId} class="card__title eyebrow">Related</h2>
      <ul class="related">
        {links.map(({ link, to, target }) => (
          <li key={link}>
            <button type="button" class="related__row" data-related={link} data-focus={`related:${link}`}
                    onClick={() => {
                      if (session.open(to.space, to.page)) {
                        focusHeading();
                      }
                    }}>
              <span class="related__name"><span data-focus-label="">{target.name}</span> <Arrow /></span>
              <span class="related__desc">{target.description}</span>
            </button>
          </li>
        ))}
      </ul>
    </section>
  );
}

function HelpDialog({ space, page, open, onClose }: { space: string; page: Page; open: boolean; onClose: () => void }) {
  const session = useSession();
  const titleId = domId("help-title", space, page.id);
  const links = page.related.flatMap((link) => {
    const to = parseLink(space, link);
    const pages = session.space(to.space)?.pages.value;
    const target = pages ? pageById(pages, to.page) : undefined;
    return target ? [{ link, to, target }] : [];
  });
  return (
    <Modal open={open} onClose={onClose} labelledBy={titleId} size="medium">
      <div class="modal__head">
        <h2 id={titleId} class="modal__title">{page.name}</h2>
        <button type="button" class="icon-button" aria-label="Close the help" onClick={onClose}><Cross /></button>
      </div>
      <p class="prose">{page.help.purpose}</p>
      <h3 class="eyebrow modal__eyebrow">How to use it</h3>
      <ol class="steps">
        {page.help.steps.map((step, i) => <li key={i}>{step}</li>)}
      </ol>
      {links.length > 0 && (
        <>
          <h3 class="eyebrow modal__eyebrow">Related</h3>
          <ul class="modal__links">
            {links.map(({ link, to, target }) => (
              <li key={link}>
                <button type="button" class="link"
                        onClick={() => {
                          onClose();
                          if (session.open(to.space, to.page)) {
                            focusHeading();
                          }
                        }}>
                  {target.name}
                </button>
              </li>
            ))}
          </ul>
        </>
      )}
    </Modal>
  );
}

function cellText(row: { [key: string]: Json }, column: string | undefined): string {
  if (column === undefined) {
    return "";
  }
  const value = row[column];
  return typeof value === "string" ? value : typeof value === "number" ? String(value) : "";
}

/** The rows of a master list's body that name a member, each with its key, in the list's order. */
function masterRows(master: PageMaster, body: { [key: string]: Json } | undefined): { key: string; row: { [key: string]: Json } }[] {
  if (body === undefined || !Array.isArray(body.rows)) {
    return [];
  }
  const out: { key: string; row: { [key: string]: Json } }[] = [];
  for (const row of body.rows) {
    if (typeof row === "object" && row !== null && !Array.isArray(row)) {
      const key = cellText(row, master.key);
      if (memberKey(master.detail, key)) {
        out.push({ key, row });
      }
    }
  }
  return out;
}

/** A master list's filter bar's key: its topic's, or its page's for a list read a page at a time (D254). */
function masterBarKey(space: string, page: Page, master: PageMaster): string {
  return `${space}/master/${master.topic ?? `${page.id}.list`}`;
}

/** A list's frame scrolled, itself alone, so that a row of it is in sight; one far away comes to its middle (D382). */
function bringInSight(list: HTMLElement, row: HTMLElement): void {
  const frame = list.getBoundingClientRect();
  const at = row.getBoundingClientRect();
  const over = at.top < frame.top ? at.top - frame.top : Math.max(0, at.bottom - frame.bottom);
  if (over !== 0) {
    const far = Math.abs(over) > frame.height ? Math.sign(over) * (frame.height - at.height) / 2 : 0;
    list.scrollTop += (over + far) * (list.offsetHeight / frame.height || 1);  // Menu size zooms the page
  }
}

/** A page's master list (D215, D36): a listbox of its rows, each by its first column's words and its second's; ↑ ↓,
 * Home and End move the choice, → or Enter go into the detail. Read a page at a time (D254), the space's rows in
 * its order, with Show more at the foot. */
function MasterList({ space, page, master, body, current, coming, paged }: {
  space: string; page: Page; master: PageMaster; body: { [key: string]: Json } | undefined; current: string | null;
  coming: boolean; paged: Paged | null;
}) {
  // Its filter bar (G43, D250): the rows that show, in the order they show; the chosen row stays chosen if hidden.
  const all = masterRows(master, body);
  const bar = useFilterBar(masterBarKey(space, page, master), master.filter_bar, all.map((r) => r.row), paged !== null);
  const own = useOwnChoices(space, paged !== null ? master.filter_bar : undefined);
  // Under headings where the list has groups (1.34, D409): the same rows, put together.
  const groups = master.group === undefined ? [{ words: "", rows: [...bar.order] }]
    : grouped(all.map((r) => r.row), bar.order, master.group);
  const rows = groups.flatMap((g) => g.rows.map((i) => all[i]!));
  const columns = body !== undefined && Array.isArray(body.columns) ? body.columns : [];
  const ids = columns.flatMap((c) => (typeof c === "object" && c !== null && !Array.isArray(c) && typeof c.id === "string"
    ? [c.id] : []));
  const optionId = (key: string) => domId("option", space, page.id, key);
  const listName = master.topic ?? `${page.id}.list`;  // its stops' names, as grace-view's (U6, D336)
  // Its frame (D382): the chosen row in sight when the page opens and when another is chosen; and another row's detail
  // read from its top, where the page had scrolled down the last one's.
  const list = useRef<HTMLUListElement>(null);
  useLayoutEffect(() => {
    const row = current === null ? null : document.getElementById(optionId(current));
    if (list.current !== null && row !== null) {
      bringInSight(list.current, row);
    }
  }, [current, rows.length > 0]);
  const nav = useRef<HTMLElement>(null);
  const focus = useKeptFocus(`${space}/${page.id}`, () => nav.current);
  useLayoutEffect(() => {
    // Another scope's list, or the plain one, in place of the one focus was in (D431): on its chosen row, the same one if
    // it has it.
    if (current !== null && focus.lost()) {
      focus.stand(document.getElementById(optionId(current)));
    }
  }, [current, body]);
  const pick = (key: string) => {
    const both = list.current?.closest(".master-detail");
    if (key !== current && both && both.getBoundingClientRect().top < 0) {
      both.scrollIntoView({ block: "start" });
    }
    chooseByHand(space, page.id, key);
  };
  const move = (to: number) => {
    const target = rows[Math.max(0, Math.min(rows.length - 1, to))];
    if (target !== undefined) {
      pick(target.key);
      document.getElementById(optionId(target.key))?.focus();
    }
  };
  const at = rows.findIndex((r) => r.key === current);
  const option = ({ key, row }: (typeof rows)[number], i: number) => (
    <li key={key} id={optionId(key)} role="option" class="master__row" aria-selected={key === current}
        data-key={key} tabIndex={key === current || (at < 0 && i === 0) ? 0 : -1}
        data-focus={`item:${listName}/${key}`}
        onClick={() => pick(key)}
        onKeyDown={(e) => {
          if (e.key === "ArrowDown" || e.key === "ArrowUp" || e.key === "Home" || e.key === "End") {
            e.preventDefault();
            move(e.key === "Home" ? 0 : e.key === "End" ? rows.length - 1 : i + (e.key === "ArrowDown" ? 1 : -1));
          } else if (e.key === "ArrowRight" || e.key === "Enter") {
            e.preventDefault();
            chooseByHand(space, page.id, key);
            const detail = document.getElementById(domId("detail", space, page.id));
            detail?.querySelector<HTMLElement>("button, [href], input, select, [tabindex='0']")?.focus();
          }
        }}>
      <span class="master__name" data-focus-label="">{cellText(row, ids[0]) || key}</span>
      {ids[1] !== undefined && <span class="master__more" data-focus-value="">{cellText(row, ids[1])}</span>}
    </li>
  );
  return (
    <nav class="master" aria-label={master.label} ref={nav} onFocusCapture={focus.onFocusCapture} onBlurCapture={focus.onBlurCapture}>
      <h2 class="master__label">{master.label}</h2>
      {master.filter_bar && (all.length > 0 || paged !== null) && (
        <FilterBar spec={master.filter_bar} rows={all.map((r) => r.row)} state={bar.state} shown={rows.length}
                   set={bar.set} label={master.label} own={paged !== null ? own : undefined}
                   name={`master:${master.topic ?? `${page.id}.list`}`} />
      )}
      {paged !== null && <PagingTop paged={paged} name={listName} />}
      {all.length === 0
        ? <p class="master__empty">{paged !== null && (paged.refused !== null || paged.loading || paged.body === null)
                                      ? pagedWords(paged, "") : coming ? "\u00a0"
                                      : body !== undefined && master.empty !== undefined ? master.empty : "Nothing to show."}</p>
        : (
          rows.length > 0 && <ul class="master__list" role="listbox" aria-label={master.label} ref={list}>
            {groups.map((g, n) => {
              const from = groups.slice(0, n).reduce((sum, one) => sum + one.rows.length, 0);
              const options = rows.slice(from, from + g.rows.length).map((one, i) => option(one, from + i));
              const headId = domId("group", space, page.id, String(n));
              return g.words === "" ? options : (
                <li key={`group ${g.words}`} role="none">
                  <ul role="group" aria-labelledby={headId} class="master__group">
                    <li id={headId} role="presentation" class="master__heading eyebrow">{g.words}</li>
                    {options}
                  </ul>
                </li>
              );
            })}
          </ul>
        )}
      {paged !== null && <PagingFoot paged={paged} name={listName} />}
    </nav>
  );
}

export function PageView() {
  const session = useSession();
  const [helpOpen, setHelpOpen] = useState(false);
  const [confirming, setConfirming] = useState<Asked | null>(null);
  const [choosing, setChoosing] = useState<Asked | null>(null);  // (D502)
  const [placing, setPlacing] = useState<PageAction | null>(null);    // (D506)
  const running = useRunning(session);
  const [notice, setNotice] = useState<(Refusal & { page: string }) | null>(null);
  const [mapChosen, setMapChosen] = useState<{ at: string; chosen: MapChoice["chosen"] }>({ at: "", chosen: null });
  const route = session.route.value;
  const pages = route ? session.space(route.space)?.pages.value : undefined;
  const page = route && pages ? pageById(pages, route.page) : undefined;
  // The space's greyed pages (D188), watched with every page of a space that declares space.state.
  const declaresState = (pages?.topics ?? []).some((t) => t.id === SPACE_STATE && t.shape === "state");
  const stateData = useTopic(route?.space ?? "", route && declaresState ? SPACE_STATE : undefined);
  // A scoped page (G45, D254): the scope in view; its families draw that scope's member.
  const scope = useScope(route?.space ?? "", pages);
  const scoped = page?.scoped === true && scope !== null;
  const scopeIn = scoped ? scope.id : null;
  // A gated page (D258) watches nothing, and asks for no rows, until its gate is opened (D291): its master list's topic
  // and paged rows, and its flow's state, wait with the rest of it.
  const shut = route !== null && page !== undefined && page.gate !== undefined &&
    !gatesOpened.value.has(`${route.space}/${page.id}`);
  // A master list (D215): its rows, and the chosen one (the first, as soon as the list has one); its topic a family's
  // member on a scoped page, or its rows read a page at a time. While no scope is in view a scoped page's list is its
  // plain one, if it has one (D431): once the scope's topic says there is none, or has not come within a moment.
  const master = shut ? undefined : page?.master;
  const ofScope = master?.topic !== undefined && scoped &&
    (pages?.topics ?? []).some((t) => t.id === master.topic && t.family === true);
  const byScope = (topic: string | undefined) => {
    const family = (pages?.topics ?? []).find((t) => t.id === topic && t.family === true);
    const by = family !== undefined && page !== undefined ? namesMember(family, page) : null;
    return by === "scope" || by === "both";
  };
  const tabsByScope = (page?.tabs ?? []).map((t) => byScope(t.shown_with?.topic));
  const sectionsByScope = [...(page?.sections ?? []), ...(page?.tabs ?? []).flatMap((t) => t.sections)]
    .some((s) => byScope(s.shown_with?.topic));
  const noScope = usePassed(scoped && !scope.come && (ofScope || tabsByScope.includes(true) || sectionsByScope)
    ? `${route?.space}/${page?.id}` : null);
  const masterTopic = !ofScope ? master?.topic : scopeIn !== null ? `${master!.topic}/${scopeIn}`
    : noScope ? master!.unscoped : undefined;
  const masterData = useLiveTopic(route?.space ?? "", masterTopic, page?.live === true);
  const barKey = route && page && master ? masterBarKey(route.space, page, master) : "";
  const masterPaged = usePaged(route?.space ?? "", `${route?.space ?? ""}/${page?.id ?? ""}.list`, master?.page,
                               master?.filter_bar, filters.value.get(barKey) ?? FRESH, scoped ? scopeIn : null,
                               !scoped || scope.come, page?.live === true);
  const masterBody: { [key: string]: Json } | undefined = master?.page !== undefined
    ? (masterPaged.body !== null ? { columns: masterPaged.body.columns, rows: masterPaged.body.rows } : undefined)
    : masterData?.kind === "state" ? masterData.body : undefined;
  const masterKeys = master ? masterRows(master, masterBody).map((r) => r.key) : [];
  // A flow (D278): its state, which says the step shown.
  const flowData = useTopic(route?.space ?? "", shut ? undefined : page?.flow?.topic);
  const held = route && page ? chosen.value.get(`${route.space}/${page.id}`) : undefined;
  const wanted = route && page ? expected.value.get(`${route.space}/${page.id}`) : undefined;
  // A list on its way (its page just opened, or another scope chosen): the row chosen stays, and nothing is said of an
  // empty list or of choosing in it, until it is here or its moment is over (D431).
  const listWaits = master !== undefined && master.page === undefined && masterBody === undefined;
  const coming = !usePassed(listWaits ? `${route?.space}/${page?.id}\u0000${masterTopic ?? ""}` : null);
  const current = master ? (listWaits ? held ?? null : rowToShow(masterKeys, held, wanted)) : null;
  // What the page's families follow (D429), and which of its tabs have something now (D432).
  const follow = followOf(pages?.topics ?? [], page, scopeIn, current);
  const tabsNow = useTabs(route?.space ?? "", shut ? undefined : page, follow, route?.tab ?? 0,
                          noScope ? [] : tabsByScope);
  const pageAt = `${route?.space ?? ""}/${page?.id ?? ""}`;
  const flowBody = flowData?.kind === "state" ? flowData.body : undefined;
  const step = page?.flow ? flowStep(page, flowBody) : tabsNow.shown ?? 0;  // a flow's step is its space's (D278)
  const itsSections = page === undefined || shut || (!page.flow && page.tabs?.length && tabsNow.shown === null) ? []
    : sectionsOf(page, step);
  // And which of the sections shown (D443).
  const { shown: sections, waits: sectionsWait } =
    useSections(route?.space ?? "", page, `${pageAt}/${step}`, itsSections, follow,
                noScope ? [] : itsSections.map((s) => byScope(s.shown_with?.topic)));
  const detail = useRef<HTMLDivElement>(null);
  const focus = useKeptFocus(pageAt, () => detail.current);
  useLayoutEffect(() => {
    session.tabsThere.value = tabsNow.there;  // for Q and E, which go along them (§5.4)
  }, [pageAt, tabsNow.there.join()]);
  useLayoutEffect(() => {
    // The tab focus was in, or its name, is gone (D432): focus on the one shown now, in the strip; without a strip on the
    // first stop of the one shown; and with none on the list's chosen row, or the page's heading.
    if (focus.lost()) {
      const both = detail.current?.closest(".master-detail, .single");
      const own = [...detail.current?.querySelectorAll<HTMLElement>(".page__body :is(button, input, select, textarea, a)") ??
        []].find((el) => el.closest(".related") === null);
      const to = both?.querySelector<HTMLElement>("[role=tab][aria-selected=true]") ?? own ??
        both?.querySelector<HTMLElement>("[role=option][aria-selected=true]");
      focus.stand(to ?? document.getElementById("page-title"), to == null);
    }
  }, [pageAt, tabsNow.shown, tabsNow.there.join(), listWaits]);
  const sectionsWere = useRef<{ at: string; ids: string[] }>({ at: "", ids: [] });
  useLayoutEffect(() => {
    // The section focus was in is gone (D443): the next stop of the page's own, or the one before; never a flow's button.
    const was = sectionsWere.current;
    const at = `${pageAt}/${step}`;
    const ids = sections.map((s) => s.id);
    sectionsWere.current = { at, ids };
    const gone = was.at === at ? was.ids.findIndex((id) => !ids.includes(id)) : -1;
    if (gone >= 0 && focus.lost()) {
      const stops = [...detail.current?.querySelectorAll<HTMLElement>(
        "[data-section] :is(button, input, select, textarea, a[href]):not(:disabled)") ?? []];
      const after = new Set(was.ids.slice(gone + 1));
      const to = stops.find((el) => after.has(el.closest<HTMLElement>("[data-section]")!.dataset.section!)) ?? stops.at(-1);
      focus.stand(to ?? document.getElementById("page-title"), to === undefined);
    }
  }, [pageAt, step, sections.map((s) => s.id).join()]);
  useEffect(() => dropDrafts(), [route?.space, page?.id]);  // a draft lives while its page is open (D217)
  useEffect(() => setNotice(null), [route?.space, page?.id]);  // a header action's refusal stays with its visit (D278)
  useEffect(() => release(), [route?.space, page?.id]);  // another page: what was held is drawn (D252)
  // Another scope: a map's or a graph's chosen thing let go, not kept for a return to the scope before (D365).
  useEffect(() => setMapChosen({ at: "", chosen: null }), [scopeIn]);
  useEffect(() => {
    if (route && page && master && current !== null) {
      if (current === wanted) {
        forgetExpected(route.space, page.id);  // a save's choice, its row listed now (D218)
      }
      if (held !== current) {
        choose(route.space, page.id, current);  // or the first row, or the first since the chosen one went (D215)
      }
    }
  }, [route?.space, page?.id, current, held, wanted]);
  if (!route || !page) {
    return null;
  }
  if (shut && page.gate !== undefined) {
    // Its gate (D258): the space's words, once a session, before anything of the page is drawn or watched.
    const back = pages ? railOrder(pages).find((p) => p.id !== page.id) : undefined;
    return (
      <main class="page page--gate" id="page" data-page={page.id} data-space={route.space} aria-labelledby="page-title">
        <header class="page__head">
          <h1 id="page-title" class="page__title" tabIndex={-1}>{page.name}</h1>
        </header>
        <div class="card gate" role="alertdialog" aria-labelledby="page-title" aria-describedby="gate-words">
          <p id="gate-words" class="prose">{page.gate.words}</p>
          <div class="gate__actions">
            <button type="button" class="button button--primary" data-gate="open"
                    onClick={() => openGate(route.space, page.id)}>
              {page.gate.confirm}
            </button>
            {back && (
              <button type="button" class="button button--secondary" data-gate="back"
                      onClick={() => {
                        if (session.open(route.space, back.id)) {
                          focusHeading();
                        }
                      }}>
                Go back
              </button>
            )}
          </div>
        </div>
      </main>
    );
  }
  const stateBody = stateData?.kind === "state" ? stateData.body : undefined;
  // An earlier scope the space marks read only greys the page as the space's own words would (D188, D254).
  const readOnly = scoped && scope.choice?.readOnly === true ? `${scope.choice.label} is read only.` : null;
  const greyed = { page: page.id,
                   words: (id: string) => greyedWords(stateBody, id) ?? (id === page.id ? readOnly : null),
                   scopeAlone: readOnly !== null && greyedWords(stateBody, page.id) === null };
  const pageWords = greyed.words(page.id);
  const space = route.space;
  // The setting behind its words (D389): one of the space's own, on another of its pages, or there is no link.
  const behindKey = greyedSetting(stateBody, page.id);
  const behindSetting = behindKey !== null ? session.setting(space, behindKey) : undefined;
  const behind = behindSetting && behindSetting.home !== page.id && pages && pageById(pages, behindSetting.home)
    ? behindSetting : null;
  // A map's chosen item (D307): its layer's detail family's blocks draw its member; until one is chosen, a section of
  // such blocks alone is not shown, as a master page's detail waits for its row (D215).
  const pageBlocks = sections.flatMap((s) => [...s.blocks, ...(s.advanced ?? [])]);
  const mapFamilies = [...pageBlocks
    .filter((b) => b.component === "map" && typeof b.props?.map === "string")
    .flatMap((b) => pages?.maps?.find((m) => m.id === b.props?.map)?.layers ?? [])
    .flatMap((l) => (l.detail_family !== undefined ? [l.detail_family] : [])),
  // A graph's chosen node, the same way (D361).
  ...pageBlocks.filter((b) => b.component === "graph" && typeof b.props?.graph === "string")
    .flatMap((b) => pages?.graphs?.find((g) => g.id === b.props?.graph)?.detail_family ?? [])];
  // A choice belongs to its page and, on a scoped page, to the scope in view: another journey's graph or map holds
  // other things, so a change of scope lets it go (D365).
  const choiceAt = `${space}/${page.id}/${scopeIn ?? ""}`;
  const mapChoice: MapChoice | null = mapFamilies.length === 0 ? null : {
    families: mapFamilies, chosen: mapChosen.at === choiceAt ? mapChosen.chosen : null,
    choose: (chosen) => setMapChosen({ at: choiceAt, chosen }),
  };
  const waits = (s: PageSection) => {
    const blocks = [...s.blocks, ...(s.advanced ?? [])];
    const detailOnly = blocks.length > 0 && blocks.every((b) => b.topic !== undefined && mapFamilies.includes(b.topic));
    return mapChoice !== null && detailOnly && !blocks.some((b) => b.topic === mapChoice.chosen?.family);
  };
  // A section is its page's own, whatever another page calls one of its (D438). One that waits keeps its place in its
  // column (D426), so that the map beside it is the same one once it comes.
  const card = (section: PageSection) =>
    waits(section) ? null : <SectionCard key={`${page.id}/${section.id}`} space={space} page={page} section={section} />;
  const tabs = tabsNow.there.map((i) => ({ i, tab: page.tabs![i]! }));  // none of a flow's: its steps are its space's
  // Its tabs are drawn: one alone is no choice (D423), and a list page has them with a row chosen.
  const choice = tabs.length > 1 && (!master || current !== null);
  const panelId = domId("panel", space, page.id);
  const whyNot = (action: PageAction) =>
    action.key !== undefined && follow.key === null ? NO_ROW : placeWhy(session, space, action);
  const run = async (action: PageAction, confirmed: boolean) => {
    setNotice(null);
    const answer = action.state !== undefined ? await session.command(space, action.command, { on: true })  // D410
      : await running.during(space, page.id, action, carriedBy(action, follow.key));
    if (answer === null) {
      return;
    }
    if (!answer.ok && answer.error === "confirm_required" && !confirmed) {
      setConfirming(askedOf(action, follow.key));
    } else if (!answer.ok) {
      setNotice({ page: page.id, ...refusalOf(action, follow.key, refusalWords(answer)) });
    } else {
      opened(session, space, page.id, action);
    }
  };
  const sendChoice = async (action: PageAction, value: string, confirmed: boolean) => {
    setNotice(null);
    const answer = await running.during(space, page.id, action, carriedBy(action, follow.key, value, confirmed));
    if (answer?.ok === true) {
      opened(session, space, page.id, action);
    }
    return windowAnswer(answer, confirmed);
  };
  return (
    <LivePage.Provider value={page.live === true}>
    <GreyedContext.Provider value={greyed}>
    <FlowContext.Provider value={page.flow !== undefined}>
    <main class={pageWords !== null ? "page page--greyed" : "page"} id="page" data-page={page.id} data-space={space}
          data-why={pageWords ?? undefined}
          aria-labelledby="page-title">
      <header class="page__head">
        {page.ribbon !== undefined && <p class="page__ribbon" role="note" data-ribbon="">{page.ribbon}</p>}
        <div class="page__line">
          <h1 id="page-title" class="page__title" tabIndex={-1}>{page.name}</h1>
          <TagMark tag={page.tag} />
          <button type="button" class="help-mark" aria-label={`Help: ${page.name}`} aria-haspopup="dialog"
                  onClick={() => setHelpOpen(true)}>
            <HelpMark />
          </button>
          {(page.actions ?? []).length > 0 && (
            <div class="page__actions">
              {(page.actions ?? []).map((action) => action.state !== undefined ? (
                <HeaderSwitch key={`${page.id}/${action.id}`} space={space} action={action} inert={pageWords !== null}
                              onAsk={() => setConfirming(askedOf(action, null))}
                              onRefusal={(words) => setNotice({ page: page.id, words, row: null })} />
              ) : (
                <button type="button" key={`${page.id}/${action.id}`} data-action={action.id} data-focus={`action:${action.id}`}
                        class={`button button--${action.tone === "destructive" ? "danger" : action.tone}`}
                        aria-disabled={pageWords !== null || whyNot(action) !== undefined || running.is(page.id, action) || undefined}
                        data-why={pageWords === null ? whyNot(action) : undefined}
                        aria-busy={running.is(page.id, action) || undefined}
                        onClick={() => (pageWords !== null || whyNot(action) !== undefined || running.is(page.id, action) ? undefined
                          : action.choices_from !== undefined ? setChoosing(askedOf(action, follow.key))
                          : action.place !== undefined ? setPlacing(action)
                            : action.confirm !== undefined || action.tone === "destructive"
                              ? setConfirming(askedOf(action, follow.key)) : void run(action, false))}>
                  {running.words(page.id, action)}
                </button>
              ))}
            </div>
          )}
        </div>
        <p class="page__desc">{page.description}</p>
        <div class="lozenge-rule" aria-hidden="true"><Lozenge /></div>
        {pageWords !== null && (
          <div class="page__greyed">
            <p role="status" data-greyed="">{pageWords}</p>
            {behind !== null && (
              <button type="button" class="lives-in" data-focus={`greyed:${behind.key}`}
                      aria-label={`Open the setting: ${behind.label}`}
                      onClick={() => revealSetting(session, space, behind.key)}>
                Open the setting
              </button>
            )}
          </div>
        )}
        {notice && notice.page === page.id && refusalNow(notice, follow.key) !== null && (
          <p class="page__notice" role="alert"><Warning /> {notice.words}</p>
        )}
      </header>
      <div class={master ? "master-detail" : "single"}>
      {master && <MasterList space={space} page={page} master={master} body={masterBody} current={current} coming={coming}
                             paged={master.page !== undefined ? masterPaged : null} />}
      <div class="detail" id={domId("detail", space, page.id)} ref={detail}
           onBlurCapture={focus.onBlurCapture} onFocusCapture={(e) => {
             focus.onFocusCapture(e);
             // The tab the player goes into is the one they chose: another that comes later takes nothing (D432).
             const into = (e.target as Element).closest(".page__body, [role=tab][aria-selected=true]") !== null &&
               (e.target as Element).closest(".related") === null;
             if (into && !focus.standing() && !page.flow && tabsNow.shown !== null && tabsNow.shown !== route.tab) {
               session.setTab(tabsNow.shown);
             }
           }}>
      {master && current === null && !coming && (
        <p class="detail__none" role="status">{master.none ?? "Choose one in the list."}</p>
      )}
      <MasterContext.Provider value={master ? {
        family: master.detail, key: current, page: page.id, keys: masterKeys,
      } : null}>
      <FollowContext.Provider value={follow}>
      <ScopeContext.Provider value={scoped ? { id: scopeIn, ready: scope.come } : null}>
      <MapChoiceContext.Provider value={mapChoice}>
      {choice && (
        <div class="tabs" role="tablist" aria-label={page.name}>
          {tabs.map(({ tab, i }, at) => (
            <button type="button" role="tab" key={tab.id} id={domId("tab", space, page.id, tab.id)} class="tab"
                    data-focus={`tab:${tab.id}`}
                    aria-selected={i === step} aria-controls={panelId} tabIndex={i === step ? 0 : -1}
                    onClick={() => session.setTab(i)}
                    onKeyDown={(e) => {
                      const by = e.key === "ArrowRight" ? 1 : e.key === "ArrowLeft" ? -1 : 0;
                      const to = tabs[e.key === "Home" ? 0 : e.key === "End" ? tabs.length - 1 : at + by];
                      if ((by !== 0 || e.key === "Home" || e.key === "End") && to !== undefined) {
                        e.preventDefault();
                        session.setTab(to.i);
                        document.getElementById(domId("tab", space, page.id, to.tab.id))?.focus();
                      }
                    }}>
              {tab.name}
            </button>
          ))}
        </div>
      )}
      {page.flow && <FlowSteps page={page} body={flowBody} step={step} />}
      <div class="page__body" id={panelId} data-waits={sectionsWait ? "" : undefined} role={choice ? "tabpanel" : undefined}
           aria-labelledby={choice ? domId("tab", space, page.id, page.tabs?.[step]?.id ?? "") : undefined}>
        {(!master || current !== null) &&
          placed(sections).map((place) => "section" in place
            ? card(place.section)
            : (
              <div class="columns" key={place.left[0]!.id}>
                {[place.left, place.right].map((side) => (
                  <div class="columns__side" key={side[0]!.id}>
                    {side.map(card)}
                  </div>
                ))}
              </div>
            ))}
        {page.flow && <FlowButtons space={space} page={page} step={step} body={flowBody} inert={pageWords !== null} />}
        {(!page.flow || step + 1 >= (page.tabs ?? []).length) && <RelatedCard space={space} page={page} />}
      </div>
      </MapChoiceContext.Provider>
      </ScopeContext.Provider>
      </FollowContext.Provider>
      </MasterContext.Provider>
      </div>
      </div>
      <HelpDialog space={space} page={page} open={helpOpen} onClose={() => setHelpOpen(false)} />
      <ConfirmDialog space={space} action={standing(confirming, follow.key)} onClose={() => setConfirming(null)}
                     onConfirm={(action) => void run(action, true)} />
      <ChoicesAhead space={space} from={(page.actions ?? []).map((a) => a.choices_from)} />
      <PlaceDialog space={space} action={placing} onClose={() => setPlacing(null)} />
      <FollowContext.Provider value={follow}>
        <ActionChoice space={space} action={standing(choosing, follow.key)} onClose={() => setChoosing(null)}
                      onLate={(words) => setNotice({
                        page: page.id, ...refusalOf(choosing?.action ?? null, choosing?.row ?? null, words) })}
                      onSend={sendChoice} />
      </FollowContext.Provider>
    </main>
    </FlowContext.Provider>
    </GreyedContext.Provider>
    </LivePage.Provider>
  );
}
