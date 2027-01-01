// SPDX-License-Identifier: MIT
// row.tsx: the settings row and its controls (DESIGN §3.8, §4.2.4, §4.7; D162, D163): the label, the changed lozenge
// with its reset, the help line that opens on focus and ends with the default, the availability badge, the effect as a
// faint word, and one control per setting type. Every change goes out as settings.set or settings.reset, and the row
// shows it as pending ("Saving…") until the space answers; a refusal puts its reason under the row and focus back on its
// control (§5.7). A secret is write-only: its field is never bound to state and is cleared as soon as it is sent, and
// the row shows only Set or Not set (§7.4, invariant 5).
import { useContext, useEffect, useLayoutEffect, useRef, useState } from "preact/hooks";
import type { Json, Setting } from "../protocol.ts";
import { formatValue, gridDecimals, isNumeric, nextValue, roundHalfAway, sameJson, triLabels, triValues } from "../model/format.ts";
import { BROWSER_KEYS, LEAVES_CAPTURE, keyName } from "../model/keys.ts";
import { picks } from "../model/side.ts";
import { TYPED_NUMBER_MAX, plainNumber, typedValue } from "../model/typed.ts";
import { pageById, parseLink } from "../model/layout.ts";
import { FlowContext, GreyedContext, useSession } from "./context.ts";
import { useTopic } from "./components.tsx";
import type { TopicData } from "../model/session.ts";
import { Lozenge, ResetMark, SwitchWord, Warning } from "./icons.tsx";
import { revealSetting } from "./navigate.ts";
import { SizePicture } from "./size-picture.tsx";
import { domId, found } from "./view-state.ts";

interface ControlProps {
  s: Setting;
  space: string;
  shown: Json | undefined;
  labelId: string;
  helpId: string;
  disabled: boolean;
  shortcut?: boolean;  // a shortcut row's control: a slider without typed entry, as grace-view's (D189, D266)
}

// Said only where a change waits longer than a player would (D420): the next line or call is soon enough, and the help
// line says it.
const EFFECT_WORDS: { [effect: string]: string } = { next_launch: "At the next launch" };

/** The availability badge in §4.7's words, as grace-view's (page_view.cpp); none for live, and "later" replaces the
 * control instead. `valueOf` and `labelOf` read the setting a `requires:` names. */
export function availabilityBadge(availability: string, valueOf: (key: string) => unknown = () => undefined,
                                  labelOf: (key: string) => string | undefined = () => undefined): string | null {
  if (availability.startsWith("check:")) {
    return "Waits on a game check";
  }
  if (availability.startsWith("version:")) {
    return `Takes effect in v${availability.slice(8)}`;
  }
  if (availability.startsWith("requires:")) {
    const key = availability.slice(9);
    const v = valueOf(key);
    return v === false || v === "off" ? `Off because ${labelOf(key) ?? key} is off` : null;
  }
  return availability === "inert" ? "No effect in this version" : null;
}

let handledFocus = 0;  // the last focus request a row took (one row answers each)

function SwitchControl({ s, space, shown, labelId, helpId, disabled }: ControlProps) {
  const session = useSession();
  const on = shown === true;
  const flip = () => {
    if (!disabled) {
      session.set(space, s.key, !on);
    }
  };
  return (
    <span class="switch-wrap">
      <button type="button" role="switch" class="switch" aria-checked={on} aria-labelledby={labelId}
              aria-describedby={helpId} aria-disabled={disabled || undefined} data-control="" onClick={flip}
              onKeyDown={(e) => {
                if (e.key === "ArrowLeft" || e.key === "ArrowRight") {
                  e.preventDefault();
                  flip();
                }
              }}>
        <span class="switch__knob" />
      </button>
      <SwitchWord on={on} words={formatValue(s, shown)} />
    </span>
  );
}

function snap(s: Setting, raw: number): number {
  const lo = s.min ?? 0;
  const step = s.step ?? 1;
  let n = lo + Math.round((raw - lo) / step) * step;
  n = Math.min(Math.max(n, s.min ?? n), s.max ?? n);
  const scale = Math.pow(10, gridDecimals(s));  // on the store's grid (D266)
  n = roundHalfAway(n * scale) / scale;
  return s.type === "integer" ? roundHalfAway(n) : n;
}

function SliderControl({ s, space, shown, labelId, helpId, disabled, shortcut }: ControlProps) {
  const session = useSession();
  const track = useRef<HTMLDivElement>(null);
  const entry = useRef<HTMLInputElement>(null);
  const [drag, setDrag] = useState<number | null>(null);
  const [typing, setTyping] = useState(false);
  const live = useRef(false);  // the field is open: Enter, Escape or leaving it ends it once
  const lo = s.min ?? 0;
  const hi = s.max ?? 1;
  const value = drag ?? (typeof shown === "number" ? shown : lo);
  const t = hi > lo ? Math.min(Math.max((value - lo) / (hi - lo), 0), 1) : 0;
  useLayoutEffect(() => {
    track.current?.style.setProperty("--fill", String(t));  // CSSOM, which the CSP allows (no inline style)
  }, [t]);
  const send = (v: Json | undefined) => {
    if (v !== undefined && !disabled) {
      session.set(space, s.key, v);
    }
  };
  const at = (x: number): number => {
    const rect = track.current?.getBoundingClientRect();
    if (!rect || rect.width <= 0) {
      return value;
    }
    return snap(s, lo + Math.min(Math.max((x - rect.left) / rect.width, 0), 1) * (hi - lo));
  };
  const text = formatValue(s, value);
  // Typed entry (§3.8, D266), as grace-view's: Enter on the track or a click on the value opens a field with the value,
  // all of it chosen; Enter or leaving it sets what typed.ts makes of the text, or puts the bounds under the row in
  // words; Escape drops it. Focus goes back to the track, unless it left the field for something else.
  useLayoutEffect(() => {
    if (typing) {
      entry.current?.focus();
      entry.current?.select();
    }
  }, [typing]);
  const open = () => {
    if (!disabled && !shortcut && !live.current) {
      session.refuseHere(space, s.key, undefined);  // a new try: the last words go
      live.current = true;
      setTyping(true);
    }
  };
  const done = (keep: boolean, refocus: boolean) => {
    if (!live.current) {
      return;
    }
    live.current = false;
    const typed = keep ? typedValue(s, entry.current?.value ?? "") : undefined;
    setTyping(false);
    if (typed?.ok) {
      if (!sameJson(typed.value, shown)) {
        send(typed.value);
      }
    } else if (typed && typed.words !== "") {
      session.refuseHere(space, s.key, typed.words);
    }
    if (refocus) {
      queueMicrotask(() => track.current?.focus());
    }
  };
  return (
    <span class="slider">
      <span ref={track} class="slider__track" role="slider" tabIndex={disabled ? -1 : 0} aria-valuemin={lo}
            aria-valuemax={hi} aria-valuenow={value} aria-valuetext={text} aria-labelledby={labelId}
            aria-describedby={helpId} aria-disabled={disabled || undefined} data-control=""
            onKeyDown={(e) => {
              if (disabled) {
                return;
              }
              const up = e.key === "ArrowRight" || e.key === "ArrowUp";
              const down = e.key === "ArrowLeft" || e.key === "ArrowDown";
              if (e.key === "Enter") {
                e.preventDefault();
                open();
              } else if (up || down) {
                e.preventDefault();
                send(nextValue(s, shown, up ? 1 : -1, e.shiftKey));  // Shift: ten steps (grace-view's)
              } else if (e.key === "Home" || e.key === "End") {
                e.preventDefault();
                send(e.key === "Home" ? lo : hi);
              }
            }}
            onPointerDown={(e) => {
              if (disabled || e.button !== 0) {
                return;
              }
              if (live.current) {
                // A press on the track while typing keeps what was typed and does only that, as in game (D266).
                e.preventDefault();
                done(true, true);
                return;
              }
              (e.currentTarget as HTMLElement).setPointerCapture(e.pointerId);
              (e.currentTarget as HTMLElement).focus();
              setDrag(at(e.clientX));
            }}
            onPointerMove={(e) => {
              if (drag !== null) {
                setDrag(at(e.clientX));
              }
            }}
            onPointerUp={(e) => {
              if (drag !== null) {
                const v = at(e.clientX);
                setDrag(null);
                if (!sameJson(v, shown)) {
                  send(v);
                }
              }
            }}
            onPointerCancel={() => setDrag(null)}>
        <span class="slider__fill" />
        <span class="slider__thumb" />
      </span>
      {typing ? (
        <input ref={entry} class="field slider__entry" type="text" inputMode="decimal" maxLength={TYPED_NUMBER_MAX}
               aria-label={`${s.label}: type a value`} aria-describedby={helpId} defaultValue={plainNumber(s, value)}
               spellcheck={false} autoComplete="off" data-entry={s.key}
               onKeyDown={(e) => {
                 if (e.key === "Enter" || e.key === "Escape") {
                   e.preventDefault();
                   e.stopPropagation();
                   done(e.key === "Enter", true);
                 }
               }}
               onBlur={() => {
                 if (document.hasFocus()) {
                   done(true, false);  // leaving the field keeps it; the window losing focus (Alt+Tab) does not
                 }
               }} />
      ) : shortcut ? (
        <output class="slider__value" aria-hidden="true">{text}</output>
      ) : (
        <button type="button" class="slider__value" tabIndex={-1} aria-label={`Type a value for ${s.label}`}
                aria-disabled={disabled || undefined} data-value={s.key} onClick={open}>
          {text}
        </button>
      )}
      {s.preview && !shortcut && (
        <SizePicture what={s.preview} value={value} whole={typeof s.default === "number" ? s.default : 1} />
      )}
    </span>
  );
}

function Segmented({ s, space, shown, labelId, helpId, disabled }: ControlProps) {
  const session = useSession();
  const group = useRef<HTMLDivElement>(null);
  const options = s.type === "tri_state"
    ? triValues(s).map((value, i) => ({ value, label: triLabels(s)[i] ?? value }))
    : (s.choices ?? []).map((c) => ({ value: c.value, label: c.label }));
  const at = options.findIndex((o) => o.value === shown);
  const stop = at < 0 ? 0 : at;
  useEffect(() => {
    // Focus follows the chosen value while the group holds it (the radio group's arrows).
    const el = group.current;
    if (el && el.contains(document.activeElement)) {
      (el.querySelectorAll<HTMLElement>("[role=radio]")[stop])?.focus();
    }
  }, [stop]);
  const choose = (v: Json | undefined) => {
    if (v !== undefined && !disabled && !sameJson(v, shown)) {
      session.set(space, s.key, v);
    }
  };
  return (
    <div ref={group} role="radiogroup" class={`segmented segmented--${options.length}`} aria-labelledby={labelId}
         aria-describedby={helpId} aria-disabled={disabled || undefined}>
      {options.map((o, i) => (
        <button type="button" role="radio" class="segmented__part" aria-checked={i === at} tabIndex={i === stop ? 0 : -1}
                data-control={i === stop ? "" : undefined} key={o.value} onClick={() => choose(o.value)}
                onKeyDown={(e) => {
                  const forward = e.key === "ArrowRight" || e.key === "ArrowDown";
                  const back = e.key === "ArrowLeft" || e.key === "ArrowUp";
                  if (forward || back) {
                    e.preventDefault();
                    choose(nextValue(s, shown, forward ? 1 : -1));  // wrapping, as grace-view's ← →
                  }
                }}>
          {o.label}
        </button>
      ))}
    </div>
  );
}

function TextControl({ s, space, shown, labelId, helpId, disabled }: ControlProps) {
  const session = useSession();
  const [draft, setDraft] = useState<string | null>(null);
  const value = draft ?? (typeof shown === "string" ? shown : "");
  const commit = () => {
    if (draft !== null && draft !== shown && !disabled) {
      session.set(space, s.key, draft);
    }
    setDraft(null);
  };
  return (
    <input type="text" class="field" value={value} placeholder={s.example} spellcheck={false} autocomplete="off" aria-labelledby={labelId}
           aria-describedby={helpId} disabled={disabled} data-control=""
           onInput={(e) => setDraft((e.currentTarget as HTMLInputElement).value)}
           onKeyDown={(e) => {
             if (e.key === "Enter") {
               e.preventDefault();
               commit();
             } else if (e.key === "Escape" && draft !== null) {
               e.preventDefault();
               setDraft(null);
             }
           }}
           onBlur={commit} />
  );
}

function SecretControl({ s, space, shown, labelId, helpId, disabled }: ControlProps) {
  const session = useSession();
  const field = useRef<HTMLInputElement>(null);
  const status = formatValue(s, shown);
  // The value goes from the field straight into one command and the field is emptied: it is never held in the page's
  // state, an attribute, a log or storage (§7.4). Not a password field, and in no form, so no browser offers to keep it.
  const save = () => {
    const el = field.current;
    if (!el || el.value.length === 0 || disabled) {
      return;
    }
    const value = el.value;
    el.value = "";
    session.set(space, s.key, value);
  };
  useEffect(() => () => {
    if (field.current) {
      field.current.value = "";
    }
  }, []);
  return (
    <span class="secret">
      <span class={status === "Set" ? "badge badge--set" : "badge"}>{status}</span>
      <input ref={field} type="text" class="field field--secret" autocomplete="off" spellcheck={false}
             autocapitalize="off" aria-labelledby={labelId} aria-describedby={helpId} disabled={disabled}
             placeholder={status === "Set" ? "Type a new one" : "Type it here"} data-control=""
             onKeyDown={(e) => {
               if (e.key === "Enter") {
                 e.preventDefault();
                 save();
               }
             }} />
      <button type="button" class="button button--secondary button--small" disabled={disabled} onClick={save}>Save</button>
    </span>
  );
}

function KeyControl({ s, space, shown, labelId, helpId, disabled }: ControlProps) {
  const session = useSession();
  const [waiting, setWaiting] = useState(false);
  const capId = domId("cap", space, s.key);
  const noteId = domId("note", space, s.key);
  return (
    <span class="keycapture">
      <button type="button" class="keycap" data-control="" data-capturing={waiting ? "" : undefined}
              aria-labelledby={`${labelId} ${capId}`} aria-describedby={waiting ? `${noteId} ${helpId}` : helpId}
              aria-disabled={disabled || undefined}
              onClick={() => {
                if (!disabled) {
                  setWaiting(true);
                }
              }}
              onBlur={() => setWaiting(false)}
              onKeyDown={(e) => {
                if (!waiting) {
                  return;
                }
                if (e.code === LEAVES_CAPTURE) {
                  setWaiting(false);  // Tab moves on, binding nothing
                  return;
                }
                e.preventDefault();  // while it waits, F5 and F11 come here, not to the browser (§5.9)
                e.stopPropagation();
                if (e.key === "Escape") {
                  setWaiting(false);
                  return;
                }
                const name = keyName(e.code);
                if (name !== undefined) {
                  setWaiting(false);
                  session.set(space, s.key, name);
                }
              }}>
        <span id={capId}>{waiting ? "Press a key…" : formatValue(s, shown)}</span>
      </button>
      {waiting && (
        <span id={noteId} class="row__note" role="status">
          Press the key to use; Escape cancels. While this waits, {[...BROWSER_KEYS].join(" and ")} come here, not to
          the browser.
        </span>
      )}
    </span>
  );
}

/** A picker's choices as its topic publishes them (D193). */
function choicesOf(data: TopicData | undefined): { value: string; label: string }[] {
  const body = data?.kind === "state" ? data.body : undefined;
  const raw = body !== undefined && Array.isArray(body.choices) ? body.choices : [];
  const choices: { value: string; label: string }[] = [];
  for (const c of raw) {
    if (typeof c === "object" && c !== null && !Array.isArray(c) && typeof c.value === "string" && c.value !== "" &&
        c.value.length <= 200 && choices.length < 256) {
      choices.push({ value: c.value, label: typeof c.label === "string" && c.label !== "" ? c.label : c.value });
    }
  }
  return choices;
}

/** What a picker says while it has nothing to choose from: the space's own words if its topic has some (1.37, D445). */
function nothingWords(data: TopicData | undefined): string {
  const own = data?.kind === "state" && typeof data.body.empty === "string" ? data.body.empty : "";
  return own !== "" && [...own].length <= 120 ? own : "Nothing to choose from yet";
}

/** Those words under the row at its whole width, as in game, for a picker whose box has no room for them or has a value
 * to show (the stylesheet leaves them out otherwise, D447); nothing for a topic on its way but after a moment (D437). */
function NothingToChoose({ space, s }: { space: string; s: Setting }) {
  const data = useTopic(space, s.choices_from);
  if (choicesOf(data).length > 0) {
    return null;
  }
  const words = nothingWords(data);
  return (
    <p id={domId("none", space, s.key)} class={data === undefined ? "row__none row__none--yet" : "row__none"}>{words}</p>
  );
}

let ruler: CanvasRenderingContext2D | null = null;

/** Whether `words` fit on a line in `el`'s box, in its own face. */
function fitsIn(el: HTMLElement, words: string): boolean {
  ruler ??= document.createElement("canvas").getContext("2d");
  if (ruler === null) {
    return false;
  }
  const style = getComputedStyle(el);
  ruler.font = `${style.fontStyle} ${style.fontWeight} ${style.fontSize} ${style.fontFamily}`;
  const room = el.clientWidth - parseFloat(style.paddingLeft) - parseFloat(style.paddingRight);
  return ruler.measureText(words).width + 4 <= room;  // and a select's own inset
}

// A picker (D193): a text setting whose choices the space publishes on a topic. The value stays shown even when the list
// no longer has it, or has nothing: the same element then, its value alone in it, so that focus waits in it for the
// choices to come. The space checks that a value is one of its choices (invariant 3).
function PickerControl({ s, space, shown, labelId, helpId, disabled }: ControlProps) {
  const session = useSession();
  const data = useTopic(space, s.choices_from);
  const choices = choicesOf(data);
  const value = typeof shown === "string" ? shown : "";
  // A default that is none of the choices (an empty one: the space's own, D199) is offered first, as "Default".
  const ownDefault = s.default === "";
  const none = choices.length === 0;
  const listed = (ownDefault && value === "") || choices.some((c) => c.value === value);
  // With nothing chosen and nothing to choose, "Default" says nothing: its topic's words stand in the box, where they
  // have the room (D447).
  const box = useRef<HTMLSelectElement>(null);
  const words = none && value === "" && data !== undefined ? nothingWords(data) : null;
  const [says, setSays] = useState(false);
  useLayoutEffect(() => {
    const el = box.current;
    if (words === null || el === null) {
      setSays(false);
      return undefined;
    }
    const look = () => setSays(fitsIn(el, words));
    look();
    const observer = new ResizeObserver(look);
    observer.observe(el);
    return () => observer.disconnect();
  }, [words]);
  const inside = says && words !== null;
  return (
    <select ref={box} class={none ? "field picker picker--empty" : "field picker"} value={value}
            aria-labelledby={labelId} title={choices.find((c) => c.value === value)?.label ?? (value || undefined)}
            data-says={inside ? (ownDefault ? "Default" : "") : undefined}
            aria-describedby={none && !inside ? `${domId("none", space, s.key)} ${helpId}` : helpId} disabled={disabled}
            data-control=""
            onChange={(e) => {
              const next = (e.currentTarget as HTMLSelectElement).value;
              if (next !== value) {
                session.set(space, s.key, next);
              }
            }}>
      {(none ? value === "" : ownDefault) && <option value="">{inside ? words : ownDefault ? "Default" : ""}</option>}
      {!listed && value !== "" && <option value={value}>{value}</option>}
      {choices.map((c) => <option key={c.value} value={c.value}>{c.label}</option>)}
    </select>
  );
}

function Control(props: ControlProps) {
  const { s } = props;
  if (picks(s)) {
    return <PickerControl {...props} />;
  }
  if (s.type === "bool") {
    return <SwitchControl {...props} />;
  }
  if (isNumeric(s.type)) {
    return <SliderControl {...props} />;
  }
  if (s.type === "choice" || s.type === "tri_state") {
    return <Segmented {...props} />;
  }
  if (s.type === "secret") {
    return <SecretControl {...props} />;
  }
  if (s.type === "key_name") {
    return <KeyControl {...props} />;
  }
  return <TextControl {...props} />;
}

/** The help line ending with the default, unless the default formats to nothing (D198), or is a picker's own, its first
 * choice, "Default": then the space's help says it. */
function helpWithDefault(s: Setting): string {
  const fallback = picks(s) && s.default === "" ? "" : formatValue(s, s.default);
  return fallback === "" ? s.help : `${s.help} Default: ${fallback}.`;
}

/** The words on a row for the setting that stands beside another: its own for there, then its whole label for a screen
 * reader and the narrow window where it has a row of its own. */
function BesideLabel({ s, id }: { s: Setting; id: string }) {
  return (
    <span id={id} class="row__label">
      <span class="row__short">{s.with?.label}</span> <span class="row__whole" data-focus-label="">{s.label}</span>
    </span>
  );
}

/** One row, homed here (a setting) or elsewhere (a shortcut, which opens its home with the row focused); or `beside` its
 * switch, on the switch's row, under its own words for there and quiet while the switch is off (D425); or beside a
 * picker, a picker of its own (D444), whose link is the first one's. */
export function SettingRow({ space, settingKey, shortcut, beside }: {
  space: string; settingKey: string; shortcut: boolean; beside?: boolean;
}) {
  const inFlow = useContext(FlowContext);
  const session = useSession();
  const greyedPage = useContext(GreyedContext);
  const row = useRef<HTMLDivElement>(null);
  const s = session.setting(space, settingKey);
  const request = session.focusRequest.value;
  const foundHere = found.value === space + "\u0000" + settingKey;
  useEffect(() => {
    if (!shortcut && request && request.space === space && request.key === settingKey && request.seq !== handledFocus) {
      handledFocus = request.seq;
      row.current?.querySelector<HTMLElement>("[data-control]")?.focus();
      row.current?.scrollIntoView?.({ block: "nearest" });
    }
  }, [request?.seq, s !== undefined]);
  if (!s) {
    return null;  // the space has published no such setting: nothing is shown (invariant 2)
  }
  const shown = session.shown(space, settingKey);
  const edit = session.edit(space, settingKey);
  const refusal = session.refusal(space, settingKey);
  const labelId = domId("label", space, settingKey);
  const helpId = domId("help", space, settingKey);
  const pages = session.space(space)?.pages.value;
  const rowKind = shortcut ? "shortcut" : "setting";
  // A page its space has greyed, or the setting's home greyed (D188): its control is inert.
  const greyed = greyedPage.words(greyedPage.page) !== null || greyedPage.words(s.home) !== null;
  if (shortcut) {
    const home = pages ? pageById(pages, s.home) : undefined;
    if (pages && !home) {
      return null;  // a shortcut to a page of a later increment (D173), as grace-view leaves it out
    }
    // Its home's control and its link (§4.7, D189), as grace-view draws it.
    const inert = s.locked || s.availability === "later" || greyed;
    return (
      <div ref={row} class={`row row--shortcut${inert ? " row--locked" : ""}${beside ? " row--beside" : ""}`}
           data-row={`${rowKind}:${settingKey}`} data-focus={`${rowKind}:${settingKey}`} data-space={space}>
        <div class="row__text">
          <div class="row__line">
            {beside ? <BesideLabel s={s} id={labelId} />
              : <span id={labelId} class="row__label" data-focus-label="">{s.label}</span>}
            {home && !inFlow && !beside && (
              <button type="button" class="lives-in" aria-describedby={labelId}
                      onClick={() => revealSetting(session, space, settingKey)}>
                Lives in {home.name}
              </button>
            )}
          </div>
          {picks(s) && s.availability !== "later" && <NothingToChoose space={space} s={s} />}
          <p id={helpId} class="row__help">{helpWithDefault(s)}</p>
          {refusal && (
            <p class="row__refusal" role="alert"><Warning /> {refusal}</p>
          )}
        </div>
        <div class="row__control">
          <Control s={s} space={space} shown={shown} labelId={labelId} helpId={helpId} disabled={inert} shortcut />
        </div>
      </div>
    );
  }
  // The space's own changed keys once its settings body has said them (D198), else a value off its default.
  const said = session.space(space)?.settings.value?.changed;
  const changed = Array.isArray(said) ? said.includes(s.key) : !sameJson(shown, s.default);
  const later = s.availability === "later";
  const disabled = s.locked || later || greyed;
  const badge = availabilityBadge(s.availability, (key) => session.shown(space, key),
                                  (key) => session.setting(space, key)?.label);
  const inherited = s.type === "tri_state" && shown === "inherit"
    ? session.space(space)?.settings.value?.inherited?.find((one) => one.key === settingKey) : undefined;
  const inheritedLink = inherited?.page ? parseLink(space, inherited.page) : undefined;
  const effect = s.availability === "inert" ? undefined : EFFECT_WORDS[s.effect];  // none, so no time for one (D379)
  const classes = ["row"];
  if (disabled) {
    classes.push("row--locked");
  }
  if (foundHere) {
    classes.push("row--found");
  }
  if (refusal) {
    classes.push("row--refused");
  }
  if (beside) {
    classes.push("row--beside");
    if (s.with && !picks(s) && session.shown(space, s.with.key) !== true) {
      classes.push("row--idle");
    }
  }
  return (
    <div ref={row} class={classes.join(" ")} data-row={`${rowKind}:${settingKey}`}
         data-focus={`${rowKind}:${settingKey}`} data-space={space}
         onFocusOut={(e) => {
           if (foundHere && !row.current?.contains(e.relatedTarget as Node | null)) {
             found.value = null;
           }
         }}>
      <div class="row__text">
        <div class="row__line">
          {changed && <span class="row__changed" title="Changed from its default"><Lozenge filled /></span>}
          {beside ? <BesideLabel s={s} id={labelId} />
            : <span id={labelId} class="row__label" data-focus-label="">{s.label}</span>}
          {changed && <span class="visually-hidden">(changed from its default)</span>}
          {inherited && (
            <span class="row__inherited">
              {inherited.on ? "On" : "Off"}, from{" "}
              {inheritedLink ? (
                <button type="button" class="link" onClick={() => session.open(inheritedLink.space, inheritedLink.page)}>
                  {inherited.source}
                </button>
              ) : inherited.source}
            </span>
          )}
          {badge && <span class="badge badge--availability">{badge}</span>}
          {effect && <span class="row__effect">{effect}</span>}
        </div>
        {picks(s) && s.availability !== "later" && <NothingToChoose space={space} s={s} />}
        <p id={helpId} class="row__help">{helpWithDefault(s)}</p>
        {edit && (
          <p class="row__pending" role="status"><span class="dots" aria-hidden="true">···</span> Saving…</p>
        )}
        {refusal && (
          <p class="row__refusal" role="alert"><Warning /> {refusal}</p>
        )}
      </div>
      {changed && !disabled && (
        <button type="button" class="reset" aria-label={`Reset ${s.label} to its default`} title="Reset to its default"
                onClick={() => {
                  session.reset(space, settingKey);
                  row.current?.querySelector<HTMLElement>("[data-control]")?.focus();
                }}>
          <ResetMark />
        </button>
      )}
      <div class="row__control">
        {later
          ? <button type="button" class="badge badge--later" data-control="" aria-disabled="true"
                    aria-labelledby={`${labelId} ${domId("later", space, settingKey)}`} aria-describedby={helpId}>
              <span id={domId("later", space, settingKey)}>Later version</span>
            </button>
          : <Control s={s} space={space} shown={shown} labelId={labelId} helpId={helpId} disabled={disabled} />}
      </div>
    </div>
  );
}
