// SPDX-License-Identifier: MIT
// file-name.ts: a file's own name, as an upload block that asks for it sends it (1.41, D504).

/** The most bytes of a file's name that are sent. */
export const NAME_MAX = 120;

/** A file's own name as it is sent (D504): never its folder, no character a line or a path is made of, at most 120 bytes
 * of UTF-8, cut before its ending. */
export function sentName(name: string): string {
  const own = [...(name.split(/[\\/]/).pop() ?? "")].filter((c) => !/[\p{Cc}\p{Cf}\p{Zl}\p{Zp}\p{Cs}]/u.test(c)).join("").trim();
  const bytes = (words: string) => new TextEncoder().encode(words).length;
  if (bytes(own) <= NAME_MAX) {
    return own;
  }
  const dot = own.lastIndexOf(".");
  const ending = dot > 0 && bytes(own.slice(dot)) <= 16 ? own.slice(dot) : "";
  const stem = [...own.slice(0, own.length - ending.length)];
  while (stem.length > 0 && bytes(stem.join("") + ending) > NAME_MAX) {
    stem.pop();
  }
  return stem.join("").trimEnd() + ending;
}
