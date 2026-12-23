// SPDX-License-Identifier: MIT
// context.ts: the session every part of the view reads, handed down once by the app.
import { createContext } from "preact";
import { useContext } from "preact/hooks";
import type { Session } from "../model/session.ts";
import { memberTopic, namesMember } from "../model/member.ts";
import type { Naming, Page, TopicInfo } from "../protocol.ts";

export const SessionContext = createContext<Session | null>(null);

/** The open page and its space's greyed pages (D188): a page's words, or null while it is usable. `scopeAlone`: the open
 * page's are its scope's, read only, which leave the blocks of the chosen row's own open (D430). */
export interface Greyed {
  page: string;
  words: (page: string) => string | null;
  scopeAlone?: boolean;
}
export const GreyedContext = createContext<Greyed>({ page: "", words: () => null });

/** Whether the page is a flow's (D278): a shortcut in it names no home, which would lead out of the flow (D422). */
export const FlowContext = createContext(false);

/** What the open page follows (D429): its list's chosen row's key (null while none is), the scope in view (null while its
 * topic has not come or lists none), and what names the members of each family the space declares, for this page. */
export interface Follow {
  key: string | null;
  scope: string | null;
  named: ReadonlyMap<string, Naming>;
  /** The families that say the chosen row alone names their members: a read-only scope is not theirs (D430). */
  ofRow: ReadonlySet<string>;
}
export const FollowContext = createContext<Follow>({ key: null, scope: null, named: new Map(), ofRow: new Set() });

/** What a page's families follow. */
export function followOf(topics: readonly TopicInfo[], page: Page | undefined, scope: string | null,
                         key: string | null): Follow {
  const families = page === undefined ? [] : topics.filter((t) => t.family === true);
  return {
    key, scope,
    named: new Map(families.flatMap((t) => {
      const by = namesMember(t, page!);
      return by !== null ? [[t.id, by] as const] : [];
    })),
    ofRow: new Set(families.filter((t) => t.of === "row").map((t) => t.id)),
  };
}

/** A master page's detail (D215): the family its list's rows open, the chosen row's key, the page, and its list's keys
 * as published (D251: a document's links go only to these). */
export interface MasterDetail {
  family: string;
  key: string | null;
  page: string;
  keys: readonly string[];
}
export const MasterContext = createContext<MasterDetail | null>(null);

/** A scoped page's scope (G45, D254), for its rows read a page at a time: the one in view, and whether its topic has
 * come, for they are asked for only then. */
export interface ScopeInPage {
  id: string | null;
  ready: boolean;
}
export const ScopeContext = createContext<ScopeInPage | null>(null);

/** A map page's chosen item (D307): the families its maps' layers name for their items' detail, and the chosen item's
 * member of one of them (null while none is chosen); a block bound to such a family draws that member, as a master
 * page's block draws its chosen row's (D215). */
export interface MapChoice {
  families: readonly string[];
  chosen: { family: string; key: string; item: string } | null;
  choose: (chosen: { family: string; key: string; item: string } | null) => void;
}
export const MapChoiceContext = createContext<MapChoice | null>(null);

/** The topic a block or a tab draws: its own, or for a family the member its page draws (undefined while what names it
 * is not chosen): the chosen item's of a map's or a graph's own family, else the chosen row's, the scope's or both's
 * (D215, D254, D429). */
export function topicFor(follow: Follow, topic: string | undefined, map: MapChoice | null): string | undefined {
  if (topic !== undefined && map !== null && map.families.includes(topic)) {
    return map.chosen !== null && map.chosen.family === topic ? `${topic}/${map.chosen.key}` : undefined;
  }
  const by = topic !== undefined ? follow.named.get(topic) : undefined;
  return by !== undefined ? memberTopic(topic!, by, follow.scope, follow.key) : topic;
}

/** The topic a block of the open page draws. */
export function useTopicHere(topic: string | undefined): string | undefined {
  return topicFor(useContext(FollowContext), topic, useContext(MapChoiceContext));
}

export function useSession(): Session {
  const session = useContext(SessionContext);
  if (session === null) {
    throw new Error("no session");
  }
  return session;
}
