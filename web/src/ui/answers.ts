// SPDX-License-Identifier: MIT
// answers.ts: everything that can be pressed answers the player (§3.9, D501), here for the whole page at once, so that
// no button can be forgotten. A press is seen at once and for a moment at least, by the mouse, a finger or a key
// (data-pressed); a button whose command is under way says so and takes no second press, then says for a moment how it
// was answered (data-answer: work, taken, refused); and one that takes no press now says why, beside it. The stylesheet
// draws them all, as the game's menu does.
import type { Answer } from "../transport/transport.ts";
import type { Session } from "../model/session.ts";
import { drawnZoom } from "./own-pixels.ts";

/** What the menu's pages have to press, besides what a component presses for them (a row that opens). */
export const PRESSABLE = "button, a[href], select, [role='option'], .slider__track, .result, .flyout__page, .choose__row, " +
  ".open-line__bar, .table--opens > tbody > tr:not(.table__drawer)";
const PRESSED_MS = 140;  // a press is seen at least so long, however short it was
const AT_WORK_MS = 150;  // a command is shown at work from then on
const SAID_MS = 1000;    // what was said to a button stands so long

/** One that takes no press now. */
export const isOff = (at: Element): boolean => at.matches(":disabled, [aria-disabled='true']");

/** Listens on the page for presses and on the session for what they send. Its own undoing. */
export function answerPresses(page: Document, session: Session): () => void {
  let held: { at: Element; since: number } | null = null;
  const letGo = () => {
    const was = held;
    held = null;
    if (was !== null) {
      const still = PRESSED_MS - (performance.now() - was.since);
      setTimeout(() => was.at !== held?.at && was.at.removeAttribute("data-pressed"), Math.max(0, still));
    }
  };
  const press = (target: EventTarget | null) => {
    letGo();
    const at = target instanceof Element ? target.closest(PRESSABLE) : null;
    if (at !== null && !isOff(at) && !underWay.has(at)) {
      held = { at, since: performance.now() };
      at.setAttribute("data-pressed", "");
    }
  };

  // The button whose press is being handled: a command sent meanwhile is its. A dialog that asks something first (a
  // confirmation, a key, a choice: data-asks) is part of the press that opened it, whose button is the one to answer.
  const underWay = new Set<Element>();
  let asking: HTMLElement | null = null;
  let opener: HTMLElement | null = null;
  let over = 0;  // the timer that ends the handling, after what a handler awaits at once
  const handle = (e: Event) => {
    const target = e.target instanceof Element ? e.target : null;
    const button = target?.closest<HTMLElement>(".button") ?? null;
    if (target?.closest("dialog[data-asks]")) {
      asking = opener;
    } else {
      asking = button;
      opener = button;
    }
    clearTimeout(over);
    over = window.setTimeout(() => {
      asking = null;
    }, 0);
    return button;
  };
  const click = (e: Event) => {
    const button = handle(e);
    if (button !== null && underWay.has(button)) {
      e.preventDefault();  // a second press while its command is under way does nothing
      e.stopImmediatePropagation();
    }
  };
  const marks = new WeakMap<Element, number>();  // each button's own last mark, which alone may take it off
  const mark = (at: HTMLElement, said: "work" | "taken" | "refused" | null) => {
    const mine = (marks.get(at) ?? 0) + 1;
    marks.set(at, mine);
    if (said === null) {
      delete at.dataset.answer;
      return;
    }
    at.dataset.answer = said;
    if (said !== "work") {
      setTimeout(() => marks.get(at) === mine && delete at.dataset.answer, SAID_MS);
    }
  };
  session.asked = (answer: Promise<Answer>) => {
    const at = asking;
    if (at === null || underWay.has(at)) {
      return;
    }
    underWay.add(at);
    mark(at, null);
    const slow = setTimeout(() => mark(at, "work"), AT_WORK_MS);
    void answer.then((said) => {
      clearTimeout(slow);
      underWay.delete(at);
      // Asked something first, the space has not answered yet.
      mark(at, said.ok ? "taken" : said.error === "confirm_required" ? null : "refused");
    });
  };

  // Why a button takes no press now: its own words (data-why), or its page's, under the pointer or the focus.
  const tip = page.createElement("p");
  tip.className = "why";
  tip.id = "why";
  tip.setAttribute("role", "tooltip");
  tip.hidden = true;
  page.body.append(tip);
  let told: Element | null = null;
  const hide = () => {
    if (told !== null) {
      tip.hidden = true;
      told.removeAttribute("aria-describedby");
      told = null;
    }
  };
  const tell = (e: Event) => {
    const at = e.target instanceof Element ? e.target.closest<HTMLElement>(".button") : null;
    if (at === told && at !== null) {
      return;
    }
    hide();
    const why = at !== null && isOff(at) ? at.closest<HTMLElement>("[data-why]")?.dataset.why ?? "" : "";
    if (at === null || why === "") {
      return;
    }
    told = at;
    tip.textContent = why;
    tip.hidden = false;
    if (!at.hasAttribute("aria-describedby")) {
      at.setAttribute("aria-describedby", tip.id);
    }
    const b = at.getBoundingClientRect();
    const own = tip.getBoundingClientRect();
    // Beside it in the window's pixels, then in the tip's own, which the page's zoom draws larger (D510).
    const zoom = drawnZoom(tip);
    const { innerWidth, innerHeight } = page.defaultView ?? window;
    const left = Math.max(8, Math.min(b.left, innerWidth - own.width - 8));
    const top = b.bottom + 6 + own.height > innerHeight ? b.top - 6 - own.height : b.bottom + 6;
    tip.style.left = `${left / zoom}px`;
    tip.style.top = `${top / zoom}px`;
  };

  const pointerDown = (e: PointerEvent) => e.button === 0 && press(e.target);
  const keyDown = (e: KeyboardEvent) => {
    if (e.target instanceof Element && e.target.closest("dialog[data-asks]") !== null) {
      handle(e);  // a key or a pad chord chosen: the press that asked for it goes on
    }
    if (!e.repeat && (e.key === "Enter" || e.key === " ") && !(e.target instanceof HTMLSelectElement)) {
      press(e.target);
      letGo();
    }
  };
  const listening: [EventTarget, string, EventListener, boolean][] = [
    [page, "pointerdown", pointerDown as EventListener, true], [page, "pointerup", letGo, true],
    [page, "pointercancel", letGo, true], [page, "dragstart", letGo, true], [page, "click", click, true],
    [page, "keydown", keyDown as EventListener, true], [page, "pointerover", tell, true], [page, "focusin", tell, true],
    [page, "focusout", hide, true], [window, "scroll", hide, true], [window, "blur", letGo, false],
  ];
  listening.forEach(([on, type, listener, capture]) => on.addEventListener(type, listener, capture));
  return () => {
    listening.forEach(([on, type, listener, capture]) => on.removeEventListener(type, listener, capture));
    session.asked = () => {};
    hide();
    tip.remove();
  };
}
