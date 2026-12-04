// SPDX-License-Identifier: MIT
// member.tsx: a table row's drawer's member (protocol 1.27, D330), under the drawer's own columns. Its topic is watched
// while the drawer is open (this component mounted) and let go when it closes. "Loading…" until it comes, the space's
// words for a row gone, else each part: a disclosure button (its label) that opens or folds it, starting as the space
// says, then its fields, or its text with its line breaks kept, a marked run led by its note in brackets and drawn
// muted or struck through. Nothing of it is kept, logged or searched by GraceUI (PV3).
import { useState } from "preact/hooks";
import type { JSX } from "preact";
import { parseMember, type DrawerPart } from "../model/parts.ts";
import { Chevron } from "./icons.tsx";
import { useTopic } from "./components.tsx";

function PartBody({ part }: { part: DrawerPart }): JSX.Element {
  if (part.kind === "invalid") {
    return <p class="member__note">This part cannot be shown.</p>;
  }
  if (part.kind === "fields") {
    return (
      <dl class="member__fields">
        {part.fields.map((f, i) => (
          <div class="member__field" key={i}>
            <dt class="drawer__label">{f.label}</dt>
            <dd class="drawer__value">{f.value}</dd>
          </div>
        ))}
      </dl>
    );
  }
  return (
    <p class="member__text">
      {part.runs.map((r, i) => r.mark === "none" ? <span key={i}>{r.text}</span> : (
        <span key={i}>
          <span class="member__mark-note">[{r.note}] </span>
          {r.mark === "struck" ? <del class="member__run member__run--struck">{r.text}</del>
                               : <span class="member__run member__run--muted">{r.text}</span>}
        </span>
      ))}
    </p>
  );
}

export function MemberParts({ space, topic, base }: { space: string; topic: string; base: string }): JSX.Element {
  const data = useTopic(space, topic);
  // The parts whose fold the player changed, by index: forgotten when the drawer closes (this component goes).
  const [changed, setChanged] = useState<ReadonlySet<number>>(new Set());
  if (data === undefined || data.kind !== "state") {
    return <p class="member__note" role="status">Loading…</p>;
  }
  const member = parseMember(data.body);
  if (member.state !== "parts" || member.parts.length === 0) {
    return <p class="member__note">{member.state === "gone" ? member.gone : "Nothing to show."}</p>;
  }
  return (
    <div class="member">
      {member.parts.map((part, i) => {
        const open = part.folded === changed.has(i);
        const id = `${base}-part-${i}`;
        return (
          <section class="member__part" key={i}>
            <div class="member__head">
              <button type="button" class="member__toggle" aria-expanded={open} aria-controls={open ? id : undefined}
                      data-part={i}
                      onClick={() => setChanged((was) => {
                        const next = new Set(was);
                        if (!next.delete(i)) {
                          next.add(i);
                        }
                        return next;
                      })}>
                <Chevron open={open} /> {part.label}
              </button>
            </div>
            {open && <div class="member__body" id={id}><PartBody part={part} /></div>}
          </section>
        );
      })}
    </div>
  );
}
