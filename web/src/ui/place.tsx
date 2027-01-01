// SPDX-License-Identifier: MIT
// place.tsx: the card on which an action moves two numbers of the space's on the screen (1.42, D506), as the game's menu
// does: X and Y, and an arrow for each direction. A tap moves by one step, held it goes faster and faster (place-hold.ts).
// Done and Enter keep the place; Put back and Escape give back what was there; Usual place takes the two defaults. In game
// the menu gets out of the way; here the card is a window over the page, beside a game that shows each step as it comes.
import { useEffect, useRef, useState } from "preact/hooks";
import type { PageAction, Setting } from "../protocol.ts";
import { formatValue, gridDecimals } from "../model/format.ts";
import { placeFastest, placeSteps } from "../model/place-hold.ts";
import type { Session } from "../model/session.ts";
import { useSession } from "./context.ts";
import { Modal } from "./modal.tsx";
import { domId } from "./view-state.ts";

const SEND_MS = 100;  // between two changes sent: a view may send 20 commands a second (§6.8), and others are its page's
const STEP_MS = 33;   // between the steps of an arrow the pointer holds

type Arrow = "up" | "down" | "left" | "right";
const KEYS: Record<string, Arrow> = { ArrowUp: "up", ArrowDown: "down", ArrowLeft: "left", ArrowRight: "right" };
const NAMES: Record<Arrow, string> = { up: "Up", down: "Down", left: "Left", right: "Right" };
// Each arrow as a filled shape in a 16 by 16 box.
const SHAPES: Record<Arrow, string> = {
  up: "M8 2 14 9H9v5H7V9H2z", down: "M8 14 2 7h5V2h2v5h5z", left: "M2 8 9 2v5h5v2H9v5z", right: "M14 8 7 14V9H2V7h5V2z",
};

/** Why an action that moves something takes no press now, as in game: what it moves is not shown, or can't be changed. */
export function placeWhy(session: Session, space: string, action: PageAction): string | undefined {
  if (action.place === undefined) {
    return undefined;
  }
  for (const key of [action.place.x, action.place.y]) {
    const s = session.setting(space, key);
    if (s === undefined || s.locked || s.availability === "later") {
      return "Not available now.";
    }
  }
  const shown = action.place.shown_with;
  if (shown !== undefined && session.shown(space, shown) !== true) {
    return `Turn on “${session.setting(space, shown)?.label ?? shown}” first.`;  // there is nothing to see move
  }
  return undefined;
}

export function PlaceDialog({ space, action, onClose }: { space: string; action: PageAction | null; onClose: () => void }) {
  const titleId = domId("place-title", space, action?.id ?? "none");
  return (
    <Modal open={action !== null} onClose={onClose} labelledBy={titleId} size="medium">
      {action?.place !== undefined && (
        <Card space={space} title={action.label} titleId={titleId} keys={[action.place.x, action.place.y]} onClose={onClose} />
      )}
    </Modal>
  );
}

/** One of the two numbers: as it was, as it is on the card, and as last sent; and whether any change of it was. */
interface Axis { key: string; from: number; at: number; sent: number; told: boolean }

function Card({ space, title, titleId, keys, onClose }: {
  space: string; title: string; titleId: string; keys: readonly [string, string]; onClose: () => void;
}) {
  const session = useSession();
  const [, redraw] = useState(0);
  const number = (key: string): number => {
    const v = session.shown(space, key);
    return typeof v === "number" ? v : 0;
  };
  const axes = useRef<Axis[] | null>(null);
  axes.current ??= keys.map((key) => ({ key, from: number(key), at: number(key), sent: number(key), told: false }));
  const own = axes.current;
  const held = useRef<{ arrow: Arrow; since: number; made: number; timer: number } | null>(null);
  const sending = useRef(0);  // the timer of the next change to send
  const last = useRef(0);     // when the last was sent
  const back = useRef(false);
  const form = useRef<HTMLFormElement>(null);

  const shown = keys.map(number);
  for (const [i, axis] of own.entries()) {
    if (shown[i] !== axis.sent) {
      axis.at = axis.sent = shown[i]!;  // refused, or changed elsewhere (in game): it goes on from what the space has
    }
  }

  const send = () => {
    sending.current = 0;
    for (const axis of own) {
      if (axis.at !== axis.sent) {
        axis.sent = axis.at;
        axis.told = true;
        last.current = performance.now();
        session.set(space, axis.key, axis.at, true);
        break;
      }
    }
    soon();
  };
  const soon = () => {
    if (sending.current === 0 && own.some((axis) => axis.at !== axis.sent)) {
      sending.current = window.setTimeout(send, Math.max(0, last.current + SEND_MS - performance.now()));
    }
  };
  const move = (arrow: Arrow, steps: number) => {
    const axis = own[arrow === "left" || arrow === "right" ? 0 : 1]!;
    const s = session.setting(space, axis.key);
    if (s === undefined || steps <= 0) {
      return;
    }
    const scale = 10 ** gridDecimals(s);  // on the store's grid (D266)
    const to = axis.at + (s.step ?? 1) * steps * (arrow === "up" || arrow === "left" ? -1 : 1);
    axis.at = Math.min(Math.max(Math.round(to * scale) / scale, s.min ?? 0), s.max ?? 1);
    redraw((n) => n + 1);
    soon();
  };
  const goOn = () => {
    const h = held.current;
    const s = h ? session.setting(space, own[h.arrow === "left" || h.arrow === "right" ? 0 : 1]!.key) : undefined;
    if (h && s) {
      const steps = placeSteps(performance.now() - h.since, placeFastest(s.min ?? 0, s.max ?? 1, s.step ?? 1));
      move(h.arrow, steps - h.made);
      h.made = Math.max(h.made, steps);
    }
  };
  const letGo = () => {
    if (held.current && held.current.timer !== 0) {
      window.clearInterval(held.current.timer);
    }
    held.current = null;
  };
  const press = (arrow: Arrow, byPointer: boolean) => {
    letGo();
    held.current = { arrow, since: performance.now(), made: 1, timer: byPointer ? window.setInterval(goOn, STEP_MS) : 0 };
    move(arrow, 1);
  };

  // Its end, however it comes: what was moved is kept, or put back, and sent at once, no longer as moving, so that its
  // space stores it.
  useEffect(() => {
    const dialog = form.current?.closest("dialog");
    const escaped = () => { back.current = true; };
    dialog?.addEventListener("cancel", escaped);
    form.current?.querySelector<HTMLElement>("[data-place='done']")?.focus();
    return () => {
      dialog?.removeEventListener("cancel", escaped);
      letGo();
      window.clearTimeout(sending.current);
      for (const axis of own) {
        const to = back.current ? axis.from : axis.at;
        if (axis.told || to !== axis.sent) {
          session.set(space, axis.key, to);
        }
      }
    };
  }, []);

  const usual = () => {
    letGo();
    for (const axis of own) {
      const s = session.setting(space, axis.key);
      axis.at = typeof s?.default === "number" ? s.default : axis.at;
    }
    redraw((n) => n + 1);
    soon();
  };
  const settings = own.map((axis) => session.setting(space, axis.key));
  const refusal = own.map((axis) => session.refusal(space, axis.key)).find((words) => words !== undefined);
  const arrowButton = (arrow: Arrow) => {
    const i = arrow === "left" || arrow === "right" ? 0 : 1;
    const s: Setting | undefined = settings[i];
    const less = arrow === "up" || arrow === "left";
    const usable = s !== undefined && (less ? own[i]!.at > (s.min ?? 0) : own[i]!.at < (s.max ?? 1));
    return (
      <button type="button" class={`button button--secondary place__arrow place__arrow--${arrow}`} data-place={arrow}
              aria-label={NAMES[arrow]} aria-disabled={!usable || undefined}
              onPointerDown={(e) => {
                if (e.button === 0) {
                  (e.currentTarget as HTMLElement).setPointerCapture(e.pointerId);
                  press(arrow, true);
                }
              }}
              onPointerUp={letGo} onPointerCancel={letGo} onLostPointerCapture={letGo}
              onContextMenu={(e) => e.preventDefault()}
              onClick={(e) => {
                if (e.detail === 0) {  // Space, Enter or a screen reader's press: a tap
                  move(arrow, 1);
                }
              }}>
        <svg class="place__shape" viewBox="0 0 16 16" aria-hidden="true"><path d={SHAPES[arrow]} /></svg>
      </button>
    );
  };
  return (
    <form ref={form} class="place" onSubmit={(e) => {
      e.preventDefault();
      onClose();
    }} onKeyDown={(e) => {
      const arrow = KEYS[e.key];
      if (e.key === "Enter" && (e.target as HTMLElement).closest(".place__arrow")) {
        e.preventDefault();  // an arrow pressed last has the focus: Enter is Done all the same, and Space a tap of it
        onClose();
      } else if (arrow !== undefined) {
        e.preventDefault();
        if (!e.repeat) {
          press(arrow, false);
        } else if (held.current?.arrow === arrow && held.current.timer === 0) {
          goOn();
        }
      } else if ((e.key === "r" || e.key === "R") && !e.repeat && !e.ctrlKey && !e.metaKey && !e.altKey) {
        usual();
      }
    }} onKeyUp={(e) => {
      // The one that moves it: another let go of after it was pressed stops nothing (D535).
      if (held.current?.timer === 0 && KEYS[e.key] === held.current.arrow) {
        letGo();
      }
    }}>
      <h2 id={titleId} class="modal__title">{title}</h2>
      <div class="place__cross">
        {arrowButton("up")}
        {arrowButton("left")}
        <dl class="place__numbers" aria-live="polite">
          {own.map((axis, i) => (
            <div key={axis.key}>
              <dt>{i === 0 ? "X" : "Y"}</dt>
              <dd data-place-value={i === 0 ? "x" : "y"}>{settings[i] ? formatValue(settings[i], axis.at) : ""}</dd>
            </div>
          ))}
        </dl>
        {arrowButton("right")}
        {arrowButton("down")}
      </div>
      {refusal !== undefined ? <p class="place__words place__words--refused" role="alert">{refusal}</p>
        : <p class="place__words">Hold an arrow to go faster. The arrow keys do the same.</p>}
      <div class="modal__actions">
        <button type="button" class="button button--secondary" data-place="usual" onClick={usual}>Usual place</button>
        <button type="button" class="button button--secondary" data-place="back" onClick={() => {
          back.current = true;
          onClose();
        }}>Put back</button>
        <button type="submit" class="button button--primary" data-place="done">Done</button>
      </div>
    </form>
  );
}
