// SPDX-License-Identifier: MIT
// words.ts: a text the player changes in a window (1.44, D511), read and cut as grace-view does. Pure.

/** One paragraph: a line break or another control character is a space, and none stands at an end. */
export function oneParagraph(text: string): string {
  // eslint-disable-next-line no-control-regex
  return text.replace(/ ?[\u0000-\u001f\u007f]+/g, " ").replace(/^ +| +$/g, "");
}

/** A text's beginning that is at most `most` bytes of UTF-8, no character of it cut in two. */
export function cutBytes(text: string, most: number): string {
  if (text.length * 3 <= most) {
    return text;
  }
  let bytes = 0;
  let kept = "";
  for (const ch of text) {
    const code = ch.codePointAt(0) ?? 0;
    bytes += code < 0x80 ? 1 : code < 0x800 ? 2 : code < 0x10000 ? 3 : 4;
    if (bytes > most) {
      break;
    }
    kept += ch;
  }
  return kept;
}
