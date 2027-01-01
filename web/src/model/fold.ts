// SPDX-License-Identifier: MIT
// fold.ts: words as a search compares them (D505). Whoever looks for a name types it as their keyboard has it: without
// its capitals, its accents or its curled apostrophe. grace-view's fold.cpp holds the same table, and both run
// fixtures/fold-cases.json, so the two views find the same.

/** In order; fold.cpp has the same rows. What is left out stands as it is: the signs for times and divided by, and
 *  every other script. */
const PLAIN: readonly (readonly [first: number, last: number, to: string])[] = [
  [0x00a0, 0x00a0, " "], [0x00c0, 0x00c5, "a"], [0x00c6, 0x00c6, "ae"], [0x00c7, 0x00c7, "c"],
  [0x00c8, 0x00cb, "e"], [0x00cc, 0x00cf, "i"], [0x00d0, 0x00d0, "d"], [0x00d1, 0x00d1, "n"],
  [0x00d2, 0x00d6, "o"], [0x00d8, 0x00d8, "o"], [0x00d9, 0x00dc, "u"], [0x00dd, 0x00dd, "y"],
  [0x00de, 0x00de, "th"], [0x00df, 0x00df, "ss"], [0x00e0, 0x00e5, "a"], [0x00e6, 0x00e6, "ae"],
  [0x00e7, 0x00e7, "c"], [0x00e8, 0x00eb, "e"], [0x00ec, 0x00ef, "i"], [0x00f0, 0x00f0, "d"],
  [0x00f1, 0x00f1, "n"], [0x00f2, 0x00f6, "o"], [0x00f8, 0x00f8, "o"], [0x00f9, 0x00fc, "u"],
  [0x00fd, 0x00fd, "y"], [0x00fe, 0x00fe, "th"], [0x00ff, 0x00ff, "y"], [0x0100, 0x0105, "a"],
  [0x0106, 0x010d, "c"], [0x010e, 0x0111, "d"], [0x0112, 0x011b, "e"], [0x011c, 0x0123, "g"],
  [0x0124, 0x0127, "h"], [0x0128, 0x0131, "i"], [0x0132, 0x0133, "ij"], [0x0134, 0x0135, "j"],
  [0x0136, 0x0138, "k"], [0x0139, 0x0142, "l"], [0x0143, 0x0148, "n"], [0x0149, 0x0149, "'n"],
  [0x014a, 0x014b, "n"], [0x014c, 0x0151, "o"], [0x0152, 0x0153, "oe"], [0x0154, 0x0159, "r"],
  [0x015a, 0x0161, "s"], [0x0162, 0x0167, "t"], [0x0168, 0x0173, "u"], [0x0174, 0x0175, "w"],
  [0x0176, 0x0178, "y"], [0x0179, 0x017e, "z"], [0x017f, 0x017f, "s"], [0x0300, 0x036f, ""],
  [0x2010, 0x2015, "-"], [0x2018, 0x201b, "'"], [0x201c, 0x201f, '"'],
];

const TO = new Map<string, string>();
for (const [first, last, to] of PLAIN) {
  for (let code = first; code <= last; ++code) {
    TO.set(String.fromCharCode(code), to);
  }
}

/** Letters to lower case and without their marks, over the letters GraceUI's faces draw (ASCII, Latin-1 and Latin
 *  Extended-A, D139); a letter that is two in plain writing as two (ae, oe, th, ss, ij); a mark that comes after its
 *  letter as nothing; quotes and dashes as the keyboard has them. Everything else as it is. */
export function fold(text: string): string {
  return text.replace(/[A-Z\u00a0-\u036f\u2010-\u201f]/g,
                      (c) => (c <= "Z" ? String.fromCharCode(c.charCodeAt(0) + 32) : TO.get(c) ?? c));
}

/** What is typed in a search, word by word: each has to be found, wherever it stands and in whichever order (D537). */
export function typedWords(query: string, as: (text: string) => string = fold): string[] {
  return as(query).split(/[ \t\r\n]+/).filter((word) => word !== "");
}

/** As fold, with every other script's capitals small as well: for the browser view's own searches, whose page may
 *  hold letters the game's faces have not. What the game finds is found here too. */
export function plain(text: string): string {
  return fold(text.toLowerCase());
}
