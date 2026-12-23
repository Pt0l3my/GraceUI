// SPDX-License-Identifier: MIT
// document.tsx: a document block (G44, D251): the chosen row's document, drawn from the shape model/document.ts puts it
// in: headings, paragraphs, lists, notes as asides, code in the mono face, plain tables. A link goes to another
// document of the list, or to one of its headings, by choosing its row; a link to a document the list does not hold is
// plain text (invariant 2). Never a URL, never markup: every string is text.
import type { JSX } from "preact";
import { useContext, useEffect } from "preact/hooks";
import type { PageBlock } from "../protocol.ts";
import { parseDocument } from "../model/document.ts";
import type { DocBlock, DocumentView, Span } from "../model/document.ts";
import { MapChoiceContext, MasterContext, ScopeContext, topicFor, useSession } from "./context.ts";
import { useLiveTopic } from "./components.tsx";
import { chooseByHand, domId, expectChoice, unfilter } from "./view-state.ts";
import { CodeBlock } from "./code.tsx";
import { focusHeading } from "./navigate.ts";
import { pageById } from "../model/layout.ts";
import { signal } from "@preact/signals";

/** The document a followed link asked for, by "space/page/doc", and the element id of its heading if it named one:
 * scrolled to once that document is drawn, and let go then, found or not (invariant 2). */
const wanted = signal<{ doc: string; heading: string | null } | null>(null);

function headingId(space: string, page: string, doc: string, heading: string): string {
  return domId("doc", space, page, doc, heading.toLowerCase());
}

/** A document's links in reading order, each named as grace-view names its focus stop: "link:<topic>/<n>" (U6, D336).
 * One a drawing of the document, counted as its spans are drawn. */
interface LinkCount { topic: string; n: number }

function Spans({ spans, space, page, keys, links }: {
  spans: Span[]; space: string; page: string; keys: readonly string[]; links: LinkCount;
}) {
  const session = useSession();
  return (
    <>
      {spans.map((s, i) => {
        if (s.style === "strong") {
          return <strong key={i}>{s.text}</strong>;
        }
        if (s.style === "code") {
          return <code key={i}>{s.text}</code>;
        }
        if (s.style === "link" && s.doc !== undefined && s.page !== undefined && s.page !== page) {
          // A row of another page's list (1.34, D409): the page opened, the row chosen once its list has it. A page this
          // view does not have, or one with no list, leaves the words plain (invariant 2).
          const to = { page: s.page, doc: s.doc };
          const pages = session.space(space)?.pages.value;
          const list = pages ? pageById(pages, to.page)?.master : undefined;
          if (page === "row" || list === undefined) {
            return <span key={i}>{s.text}</span>;
          }
          return (
            <a key={i} href="#" class="doc__link" data-page={to.page} data-doc={to.doc}
               data-focus={`link:${links.topic}/${links.n++}`}
               onClick={(e) => {
                 e.preventDefault();
                 if (session.open(space, to.page)) {
                   unfilter(space, to.page, list.topic);  // a filter left on there would hide the row
                   expectChoice(space, to.page, to.doc);
                   focusHeading();
                 }
               }}>
              {s.text}
            </a>
          );
        }
        if (s.style === "link" && s.doc !== undefined && keys.includes(s.doc)) {
          const doc = s.doc;
          return (
            <a key={i} href="#" class="doc__link" data-doc={doc} data-heading={s.heading}
               data-focus={`link:${links.topic}/${links.n++}`}
               onClick={(e) => {
                 e.preventDefault();
                 wanted.value = { doc: `${space}/${page}/${doc}`,
                                  heading: s.heading !== undefined ? headingId(space, page, doc, s.heading) : null };
                 chooseByHand(space, page, doc);
                 // Focus on the chosen document's row, where the reader now is, as in game.
                 document.getElementById(domId("option", space, page, doc))?.focus({ preventScroll: true });
               }}>
              {s.text}
            </a>
          );
        }
        return <span key={i}>{s.text}</span>;  // plain, or a link to a document the list does not hold
      })}
    </>
  );
}

function Block({ b, space, page, doc, keys, links }: { b: DocBlock; space: string; page: string; doc: string;
                                                       keys: readonly string[]; links: LinkCount }): JSX.Element {
  switch (b.kind) {
    case "heading":
      return b.level === 2
        ? <h3 class="doc__h2" id={headingId(space, page, doc, b.text)}>{b.text}</h3>
        : <h4 class="doc__h3" id={headingId(space, page, doc, b.text)}>{b.text}</h4>;
    case "column":
      return <></>;  // where the second begins: Document splits its blocks there
    case "paragraph":
      return <p class="doc__p"><Spans spans={b.spans} space={space} page={page} keys={keys} links={links} /></p>;
    case "note":
      return (
        <aside class="doc__note">
          <p><Spans spans={b.spans} space={space} page={page} keys={keys} links={links} /></p>
        </aside>
      );
    case "list": {
      const items = b.items.map((item, i) => (
        <li key={i}><Spans spans={item} space={space} page={page} keys={keys} links={links} /></li>
      ));
      return b.ordered ? <ol class="doc__list">{items}</ol> : <ul class="doc__list">{items}</ul>;
    }
    case "code":
      return <CodeBlock text={b.text} />;
    case "quote":
      // A quotation (1.31, D372): set in, in the body's italic, its speaker after it; never searched.
      return (
        <figure class="doc__quote">
          <blockquote><p>{b.text}</p></blockquote>
          {b.by !== undefined && <figcaption>{"\u2014 "}{b.by}</figcaption>}
        </figure>
      );
    case "table":
      return (
        <table class="table doc__table">
          <thead><tr>{b.columns.map((c) => <th scope="col" key={c.id}>{c.label}</th>)}</tr></thead>
          <tbody>{b.rows.map((r, i) => <tr key={i}>{r.map((cell, k) => <td key={k}>{cell}</td>)}</tr>)}</tbody>
        </table>
      );
  }
}

/** A document as it stands, its blocks in one column of a reader's width, or in two across its card where its body says
 * where the second begins (1.33, D400), one under the other where there is no room for both. */
function Document({ view, space, page, doc, keys, topic, titled }: {
  view: DocumentView; space: string; page: string; doc: string; keys: readonly string[]; topic: string; titled: boolean;
}) {
  const links: LinkCount = { topic, n: 0 };
  const drawn = (blocks: DocBlock[]) => blocks.map((b, i) => (
    <Block key={i} b={b} space={space} page={page} doc={doc} keys={keys} links={links} />));
  const split = view.blocks.findIndex((b) => b.kind === "column");
  return (
    <article class={split >= 0 ? "doc doc--wide" : "doc"} aria-label={view.title || undefined}>
      {titled && view.title !== "" && <h2 class="doc__title">{view.title}</h2>}
      {split < 0 ? drawn(view.blocks) : (
        <div class="doc__columns">
          <div class="doc__column">{drawn(view.blocks.slice(0, split))}</div>
          <div class="doc__column">{drawn(view.blocks.slice(split + 1))}</div>
        </div>
      )}
    </article>
  );
}

/** What a table's row opens under it (1.33, D400): its member's document, watched while the row is open, without its
 * title, which the row says. Its links go nowhere here: no list holds their documents. */
export function RowDocument({ space, topic }: { space: string; topic: string }) {
  const data = useLiveTopic(space, topic);
  if (data?.kind !== "state") {
    return <p class="empty__line" role="status">Loading…</p>;
  }
  const view = parseDocument(data.body);
  if (view.error !== undefined) {
    return (
      <p class="empty__line">
        {view.error === "too_large" ? "This document is too large to show." : "Nothing to show."}
      </p>
    );
  }
  return <Document view={view} space={space} page="row" doc={topic} keys={[]} topic={topic} titled={false} />;
}

export function DocumentBlock({ space, block }: { space: string; block: PageBlock }) {
  const master = useContext(MasterContext);
  const topic = topicFor(master, block.topic, useContext(ScopeContext), useContext(MapChoiceContext));
  const data = useLiveTopic(space, topic);
  const body = data?.kind === "state" ? data.body : undefined;
  const view = parseDocument(body);
  const page = master?.page ?? "";
  const doc = master?.key ?? "";
  const want = wanted.value;
  useEffect(() => {
    // A followed link's document, once it is here: at its heading, or at its top if it has none of that name.
    if (want === null || body === undefined || want.doc !== `${space}/${page}/${doc}`) {
      return;
    }
    const at = want.heading !== null ? document.getElementById(want.heading) : null;
    (at ?? document.getElementById(domId("detail", space, page)))?.scrollIntoView({ block: "start" });
    wanted.value = null;
  }, [body, want, space, page, doc]);
  if (body === undefined) {
    return <p class="empty__line">Nothing to show.</p>;
  }
  if (view.error === "too_large") {
    return <p class="empty__line">This document is too large to show.</p>;
  }
  if (view.error !== undefined) {
    return <p class="empty__line">Nothing to show.</p>;
  }
  return <Document view={view} space={space} page={page} doc={doc} keys={master?.keys ?? []} topic={topic ?? ""}
                   titled />;
}
