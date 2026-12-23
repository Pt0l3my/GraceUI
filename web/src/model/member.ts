// SPDX-License-Identifier: MIT
// member.ts: which member of a topic family a page draws: a master list's chosen row's (D215), a table's open one's
// (D400), the scope's (D254) or both's (D429); and whether a topic's body holds anything for a tab shown with it
// (D432). As grace-view's member.cpp has it: both follow fixtures/member-cases.json.
import type { Json, Naming, Page, TopicInfo } from "../protocol.ts";

/** Whether `key` names a member of `family`: the id characters but '/', the member's whole id at most 64 bytes. */
export function memberKey(family: string, key: string): boolean {
  return key.length > 0 && family.length + 1 + key.length <= 64 && /^[a-z0-9._-]+$/.test(key);
}

/** What names the members of family `topic` that `page` draws: the family's own `of`; else on a scoped page the scope,
 * but for its list's detail; else its list's chosen row; null on a page with neither. */
export function namesMember(topic: Pick<TopicInfo, "id" | "of">, page: Pick<Page, "scoped" | "master">): Naming | null {
  if (topic.of !== undefined) {
    return topic.of;
  }
  if (page.scoped === true && topic.id !== page.master?.detail) {
    return "scope";
  }
  return page.master !== undefined ? "row" : null;
}

/** The member's topic: <family>/<key>, <family>/<scope> or <family>/<scope>.<key>. Undefined while what names it is not
 * chosen, and for a pair that names none: a scope with a dot, or an id of more than 64 bytes. */
export function memberTopic(family: string, by: Naming, scope: string | null, key: string | null): string | undefined {
  if (by === "both") {
    const name = scope && key && !scope.includes(".") ? `${family}/${scope}.${key}` : "";
    return name !== "" && new TextEncoder().encode(name).length <= 64 ? name : undefined;
  }
  const name = by === "row" ? key : scope;
  return name ? `${family}/${name}` : undefined;
}

/** Whether a tab shown with `value` has something: not for no value, null, false, 0, or an empty text, list or object. */
export function holdsSomething(value: Json | undefined): boolean {
  return typeof value === "object" && value !== null
    ? (Array.isArray(value) ? value : Object.keys(value)).length > 0 : Boolean(value);
}
