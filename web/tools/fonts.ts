// SPDX-License-Identifier: MIT
// fonts.ts: the browser view's faces made from GraceUI's own fonts (DESIGN §3.4, §8; D341). Each face src/faces.ts
// names is read from GraceUI's fonts folder (the build's bin/fonts, where cmake/fonts.cmake puts the publishers' files,
// checked against their SHA-256), subset to the in-game atlas's ranges with HarfBuzz's default layout features (those a
// browser applies unasked: kerning, ligatures, marks, contextual and local forms; the page asks for no other), and
// written as WOFF2 into src/fonts/ (never committed: the repository keeps no font), with each family's OFL.txt beside
// it for the bundle's licence file. HarfBuzz's subsetter does the subsetting: harfbuzzjs's own WebAssembly module,
// which imports nothing, so it can touch nothing but the bytes it is given; tools/letter-room.ts adds the room between
// characters that would still touch (D493), and tools/woff2.ts writes the WOFF2.
//
//   node tools/fonts.ts <GraceUI's fonts folder> [out folder, default src/fonts]
//
// A file is written only when its bytes change, so that a build after it hashes the same names.
import { existsSync, mkdirSync, readFileSync, statSync, writeFileSync } from "node:fs";
import { createRequire } from "node:module";
import { dirname, join, resolve } from "node:path";
import process from "node:process";
import { fileURLToPath } from "node:url";
import { FACES, RANGES, woff2Name } from "../src/faces.ts";
import { withRoom, type Room } from "./letter-room.ts";
import { readSfnt, writeWoff2 } from "./woff2.ts";

const WEB = resolve(dirname(fileURLToPath(import.meta.url)), "..");

// Each family's licence, as GraceUI's fonts folder names it (cmake/fonts.cmake), copied beside the faces by that name.
export const LICENCES: readonly { file: string; families: readonly string[] }[] = [
  { file: "Cinzel-OFL.txt", families: ["Cinzel"] },
  { file: "EBGaramond-OFL.txt", families: ["EB Garamond"] },
  { file: "OFL.txt", families: ["Noto Sans", "Noto Sans Mono"] },
];

interface Subsetter {
  subset(font: Uint8Array): Uint8Array;
}

// hb-subset's C API, as the module exports it.
interface HbExports {
  memory: WebAssembly.Memory;
  malloc(size: number): number;
  free(ptr: number): void;
  hb_blob_create(data: number, length: number, mode: number, userData: number, destroy: number): number;
  hb_blob_destroy(blob: number): void;
  hb_blob_get_length(blob: number): number;
  hb_blob_get_data(blob: number, length: number): number;
  hb_face_create(blob: number, index: number): number;
  hb_face_destroy(face: number): void;
  hb_face_reference_blob(face: number): number;
  hb_set_add(set: number, value: number): void;
  hb_subset_input_create_or_fail(): number;
  hb_subset_input_destroy(input: number): void;
  hb_subset_input_unicode_set(input: number): number;
  hb_subset_or_fail(face: number, input: number): number;
  _initialize?: () => void;
}

const HB_MEMORY_MODE_DUPLICATE = 0;

export async function subsetter(): Promise<Subsetter> {
  const require = createRequire(import.meta.url);
  const wasm = readFileSync(require.resolve("harfbuzzjs/dist/harfbuzz-subset.wasm"));
  const { instance } = await WebAssembly.instantiate(wasm, {});
  const hb = instance.exports as unknown as HbExports;
  hb._initialize?.();
  return {
    subset(font: Uint8Array): Uint8Array {
      const at = hb.malloc(font.byteLength);
      if (at === 0) {
        throw new Error("hb-subset: out of memory");
      }
      new Uint8Array(hb.memory.buffer).set(font, at);
      const blob = hb.hb_blob_create(at, font.byteLength, HB_MEMORY_MODE_DUPLICATE, 0, 0);
      hb.free(at);
      const face = hb.hb_face_create(blob, 0);
      hb.hb_blob_destroy(blob);
      const input = hb.hb_subset_input_create_or_fail();
      if (input === 0) {
        hb.hb_face_destroy(face);
        throw new Error("hb-subset: no input");
      }
      const unicodes = hb.hb_subset_input_unicode_set(input);
      for (const [first, last] of RANGES) {
        for (let code = first; code <= last; ++code) {
          hb.hb_set_add(unicodes, code);
        }
      }
      const result = hb.hb_subset_or_fail(face, input);
      hb.hb_subset_input_destroy(input);
      hb.hb_face_destroy(face);
      if (result === 0) {
        throw new Error("hb-subset: the subset failed");
      }
      const out = hb.hb_face_reference_blob(result);
      const length = hb.hb_blob_get_length(out);
      const data = hb.hb_blob_get_data(out, 0);
      const bytes = new Uint8Array(hb.memory.buffer).slice(data, data + length);
      hb.hb_blob_destroy(out);
      hb.hb_face_destroy(result);
      if (length === 0) {
        throw new Error("hb-subset: an empty font");
      }
      return bytes;
    },
  };
}

function writeIfChanged(path: string, bytes: Uint8Array): boolean {
  if (existsSync(path)) {
    const old = readFileSync(path);
    if (old.byteLength === bytes.byteLength && old.equals(bytes)) {
      return false;
    }
  }
  writeFileSync(path, bytes);
  return true;
}

/** The faces of src/faces.ts that a folder of made faces lacks, or holds as an empty file: none for a build that draws
 * every one. The page draws without a face it lacks (D346), so a build that must have them asks here (D517). */
export function missingFaces(folder: string): string[] {
  return FACES.map(woff2Name).filter((name) => {
    const file = statSync(join(folder, name), { throwIfNoEntry: false });
    return file === undefined || !file.isFile() || file.size === 0;
  });
}

export async function makeFaces(fontsFolder: string, outFolder: string): Promise<{ name: string; bytes: number }[]> {
  mkdirSync(outFolder, { recursive: true });
  const hb = await subsetter();
  const rooms = JSON.parse(readFileSync(join(WEB, "tools", "letter-room.json"), "utf8")) as Record<string, Room>;
  const made: { name: string; bytes: number }[] = [];
  for (const face of FACES) {
    const source = join(fontsFolder, face.file);
    if (!existsSync(source)) {
      throw new Error(`${face.file} is not in the fonts folder given`);
    }
    const cut = readSfnt(hb.subset(new Uint8Array(readFileSync(source))));
    const woff2 = writeWoff2(rooms[face.file] === undefined ? cut : withRoom(cut, rooms[face.file]!));
    writeIfChanged(join(outFolder, woff2Name(face)), woff2);
    made.push({ name: woff2Name(face), bytes: woff2.byteLength });
  }
  for (const licence of LICENCES) {
    const source = join(fontsFolder, licence.file);
    if (!existsSync(source)) {
      throw new Error(`${licence.file} is not in the fonts folder given`);
    }
    writeIfChanged(join(outFolder, licence.file), new Uint8Array(readFileSync(source)));
  }
  return made;
}

if (process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const [fontsFolder, outFolder = join(WEB, "src", "fonts")] = process.argv.slice(2);
  if (!fontsFolder) {
    console.error("usage: node tools/fonts.ts <GraceUI's fonts folder> [out folder]");
    process.exit(2);
  }
  makeFaces(resolve(fontsFolder), resolve(outFolder)).then((made) => {
    const total = made.reduce((sum, face) => sum + face.bytes, 0);
    console.log(`${made.length} faces, ${(total / 1024).toFixed(0)} KiB in all`);
  }, (error: unknown) => {
    console.error(`fonts.ts: ${error instanceof Error ? error.message : String(error)}`);
    process.exit(1);
  });
}
