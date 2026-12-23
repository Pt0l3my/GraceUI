// SPDX-License-Identifier: MIT
// place.ts: the page a load of this page's own goes back to (D404). When another server answers at the address, the
// page is loaded again for its cookie and its files, and would open on the first page. The open page's id and tab go
// into this tab's own history entry for that one load, and are taken out as they are read: never in the address, which
// the page acts on in nothing (DESIGN §7.2), never in browser storage, and never a chosen row, a scope or a word of a
// page's content (PV3).
const NAME = "graceui.place";

export interface Place {
  space: string;
  page: string;
  tab: number;
}

/** Leaves the open page for the load that follows. */
export function keepPlace(place: Place): void {
  globalThis.history?.replaceState({ [NAME]: { space: place.space, page: place.page, tab: place.tab } }, "");
}

/** The page left by the load before this one, once; null for any other load, or for what is not two ids and a tab. */
export function takePlace(): Place | null {
  const state: unknown = globalThis.history?.state;
  const left = typeof state === "object" && state !== null ? (state as { [name: string]: unknown })[NAME] : undefined;
  if (left === undefined) {
    return null;
  }
  globalThis.history.replaceState(null, "");
  if (typeof left !== "object" || left === null) {
    return null;
  }
  const { space, page, tab } = left as { [name: string]: unknown };
  const id = (value: unknown): value is string => typeof value === "string" && /^[a-z0-9._-]{1,64}$/.test(value);
  return id(space) && id(page) && typeof tab === "number" && Number.isInteger(tab) && tab >= 0 && tab < 64
    ? { space, page, tab } : null;
}
