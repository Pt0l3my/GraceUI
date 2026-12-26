// SPDX-License-Identifier: MIT
// form.tsx: a small form (G34, D195): one to four text fields sent together as one command to the space, which checks
// them at its one entry point and answers in words (invariant 3). Its fields are cleared once the space accepts them;
// a refusal's words show under the form and the fields stay as typed. On a greyed page it does nothing (D188). What is
// typed is kept for the session, for its own page, until the space accepts it, as in game (D438). One with a `key` is
// about its page's chosen row (D499): the row's id goes with the fields, and each row has its own words.
import { useContext, useState } from "preact/hooks";
import type { JsonObject, PageBlock } from "../protocol.ts";
import { refusalWords } from "../model/session.ts";
import { FollowContext, GreyedContext, useSession } from "./context.ts";
import { Warning } from "./icons.tsx";
import { domId, forms, sentForm, setForm } from "./view-state.ts";

/** A form (D195); `stop` is its name among grace-view's focus stops ("<section>/<block>", U6). */
export function FormBlock({ space, block, stop }: { space: string; block: PageBlock; stop: string }) {
  const session = useSession();
  const greyed = useContext(GreyedContext);
  const row = useContext(FollowContext).key;
  const inert = greyed.words(greyed.page) !== null || (block.key !== undefined && row === null);
  const key = `${space}/${greyed.page}/${stop}`;
  const values = forms.value.get(key) ?? {};
  const [busy, setBusy] = useState(false);
  const [refusal, setRefusal] = useState<string | null>(null);
  const fields = block.fields ?? [];
  const command = block.command;
  if (command === undefined || fields.length === 0) {
    return null;
  }
  const submit = async (e: Event) => {
    e.preventDefault();
    if (busy || inert) {
      return;
    }
    setRefusal(null);
    setBusy(true);
    const args: JsonObject = {};
    for (const f of fields) {
      args[f.id] = values[f.id] ?? "";
    }
    if (block.key !== undefined && row !== null) {
      args[block.key] = row;  // the row it is about (D499)
    }
    const answer = await session.command(space, command, args);
    setBusy(false);
    if (answer.ok) {
      sentForm(key, args);  // even from another tab or page by now, and never what was typed since
    } else {
      setRefusal(refusalWords(answer));
    }
  };
  return (
    <form class="form" onSubmit={(e) => void submit(e)} noValidate>
      {fields.map((f) => {
        const id = domId("form", space, stop, f.id);  // by its place: two forms may send one command (D456)
        return (
          <div class="row form__row" key={f.id} data-focus={`field:${stop}/${f.id}`}>
            <div class="row__text"><label class="row__label" for={id} data-focus-label="">{f.label}</label></div>
            <div class={f.prose !== true && f.max > 32 ? "row__control row__control--wide" : "row__control"}>
              {f.prose === true
                ? (  // several lines (D251), as the editor's prose fields are
                  <textarea id={id} class="field field--prose" rows={4} value={values[f.id] ?? ""} maxLength={f.max}
                            placeholder={f.example} spellcheck={false} disabled={inert} data-prose=""
                            onInput={(e) => {
                              const value = (e.currentTarget as HTMLTextAreaElement).value;
                              setForm(key, { [f.id]: value });
                            }} />
                )
                : (
                  <input id={id} type="text" class="field" value={values[f.id] ?? ""} maxLength={f.max}
                         placeholder={f.example} spellcheck={false} autocomplete="off" disabled={inert}
                         onInput={(e) => {
                           const value = (e.currentTarget as HTMLInputElement).value;
                           setForm(key, { [f.id]: value });
                         }} />
                )}
            </div>
          </div>
        );
      })}
      <div class="form__actions">
        <button type="submit" class="button button--primary" aria-disabled={busy || inert || undefined}
                data-focus={`submit:${stop}`}
                data-form={command}>{block.submit}</button>
      </div>
      {refusal !== null && <p class="row__refusal" role="alert"><Warning /> {refusal}</p>}
    </form>
  );
}
