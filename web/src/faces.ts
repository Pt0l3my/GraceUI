// SPDX-License-Identifier: MIT
// faces.ts: the browser view's own faces (DESIGN §3.4, §8; D341). GraceUI's OFL fonts, the same files its fonts folder
// gives the game's menu, subset by tools/fonts.ts to the in-game atlas's ranges (grace-view's faces.h, kMenuRanges) and
// written as WOFF2 into src/fonts/, which Vite hashes into assets/. The page loads every face before it first draws,
// so that nothing is laid out in a system font and moved once the face comes (no system font in either view, §3.4).
// Without a face (a dev tree whose fonts were not made), the page draws in the stacks' fallbacks.

export interface Face {
  file: string;  // the TTF in GraceUI's fonts folder; the WOFF2 takes its stem
  family: string;
  weight: string;  // a CSS weight or range: Cinzel's Regular and Bold serve 500 and 600, as in game (D167)
  style: "normal" | "italic";
}

export const FACES: readonly Face[] = [
  { file: "Cinzel-Regular.ttf", family: "Cinzel", weight: "400 500", style: "normal" },
  { file: "Cinzel-Bold.ttf", family: "Cinzel", weight: "600 700", style: "normal" },
  { file: "EBGaramond-Regular.ttf", family: "EB Garamond", weight: "400", style: "normal" },
  { file: "EBGaramond-Medium.ttf", family: "EB Garamond", weight: "500", style: "normal" },
  { file: "EBGaramond-SemiBold.ttf", family: "EB Garamond", weight: "600 700", style: "normal" },
  { file: "EBGaramond-Italic.ttf", family: "EB Garamond", weight: "400", style: "italic" },
  { file: "NotoSans-Regular.ttf", family: "Noto Sans", weight: "400 500", style: "normal" },
  { file: "NotoSans-SemiBold.ttf", family: "Noto Sans", weight: "600 700", style: "normal" },
  { file: "NotoSansMono-Regular.ttf", family: "Noto Sans Mono", weight: "400 700", style: "normal" },
];

// The code points each face keeps: the in-game atlas's (Latin, Latin-1, Latin Extended-A, General Punctuation, the
// four arrows of the key caps, the joined fi and fl and the replacement character), so that both views have the same
// characters.
export const RANGES: readonly (readonly [number, number])[] = [
  [0x0020, 0x007e], [0x00a0, 0x00ff], [0x0100, 0x017f], [0x2000, 0x206f], [0x2190, 0x2193], [0xfb01, 0xfb02],
  [0xfffd, 0xfffd],
];

export function woff2Name(face: Face): string {
  return face.file.replace(/\.ttf$/, ".woff2");
}

export function unicodeRange(): string {
  const hex = (n: number) => n.toString(16).toUpperCase();
  return RANGES.map(([a, b]) => (a === b ? `U+${hex(a)}` : `U+${hex(a)}-${hex(b)}`)).join(", ");
}

// Adds every face whose file was built to the document's fonts and waits for them, at most `waitMs`: a face that fails
// or is late is left to the fallbacks, and the page draws all the same.
export async function loadFaces(urls: Readonly<Record<string, string>>, waitMs = 1000): Promise<void> {
  if (typeof FontFace === "undefined" || typeof document === "undefined") {
    return;
  }
  const loads: Promise<unknown>[] = [];
  for (const face of FACES) {
    const url = urls[woff2Name(face)];
    if (url === undefined) {
      continue;
    }
    // A face the browser turns away, at once or at its load, is left out: the page draws in the next face of its stack
    // (D346), never not at all.
    try {
      const font = new FontFace(face.family, `url("${url}") format("woff2")`, {
        weight: face.weight, style: face.style, display: "swap", unicodeRange: unicodeRange(),
      });
      document.fonts.add(font);
      loads.push(font.load().catch(() => undefined));
    } catch {
      continue;
    }
  }
  let timer: ReturnType<typeof setTimeout> | undefined;
  const late = new Promise<void>((resolve) => { timer = setTimeout(resolve, waitMs); });
  await Promise.race([Promise.all(loads), late]);
  clearTimeout(timer);
}
