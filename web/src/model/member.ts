// SPDX-License-Identifier: MIT
// member.ts: a topic family's member by a row's key (D215): a master list's chosen row, or a table's open one (D400).

/** Whether `key` names a member of `family`: the id characters but '/', the member's whole id at most 64 bytes. */
export function memberKey(family: string, key: string): boolean {
  return key.length > 0 && family.length + 1 + key.length <= 64 && /^[a-z0-9._-]+$/.test(key);
}
