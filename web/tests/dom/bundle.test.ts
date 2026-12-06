// SPDX-License-Identifier: MIT
// The release bundle's scan (DESIGN §7.2 items 10 and 15, §7.5, §9.2; invariant 6): dist/ holds index.html and
// content-hashed scripts and styles, and the licence file; no source map; no inline script, style or style attribute;
// no remote URL anywhere but in the licence texts (and the three XML namespace names Preact writes elements with,
// which are names, never fetched); no eval or new Function; and nothing of the dev page, the fixtures or a showcase
// build (D359).
import { test } from "node:test";
import assert from "node:assert/strict";
import { existsSync, readdirSync, readFileSync, statSync } from "node:fs";
import { join, relative, sep } from "node:path";
import { gzipSync } from "node:zlib";
import { FACES } from "../../src/faces.ts";
import { DIST } from "../support/browser.ts";

const built = existsSync(join(DIST, "index.html"));
export const LICENCE_FILE = "licences.txt";
// Namespace names, not addresses: createElementNS needs them to make SVG and MathML elements.
const NAMESPACES = new Set(["http://www.w3.org/2000/svg", "http://www.w3.org/1998/Math/MathML", "http://www.w3.org/1999/xhtml"]);

function files(dir: string): string[] {
  return readdirSync(dir).flatMap((name) => {
    const path = join(dir, name);
    return statSync(path).isDirectory() ? files(path) : [relative(DIST, path).split(sep).join("/")];
  });
}

test("the release bundle: hashed files, no map, no inline code, no remote URL, no eval, no fixtures",
     { skip: built ? false : "build dist/ first (npm run build)" }, () => {
  const all = files(DIST);
  for (const name of all) {
    assert.match(name, /^(index\.html|licences\.txt|assets\/[A-Za-z0-9_-]+-[A-Za-z0-9_-]{8}\.(js|css|woff2))$/, name);
    assert.ok(!name.endsWith(".map"), `${name}: no source map`);
  }
  assert.ok(all.some((n) => n.endsWith(".js")) && all.some((n) => n.endsWith(".css")));
  const html = readFileSync(join(DIST, "index.html"), "utf8");
  assert.doesNotMatch(html, /<script(?![^>]*\bsrc=)[^>]*>/, "no inline script");
  assert.doesNotMatch(html, /<style/, "no style element");
  assert.doesNotMatch(html, /\sstyle=/, "no style attribute");
  assert.doesNotMatch(html, /\son[a-z]+=/, "no inline handler");
  for (const ref of html.matchAll(/(?:src|href)="([^"]*)"/g)) {
    assert.match(ref[1] ?? "", /^(\/assets\/[A-Za-z0-9_.-]+|data:,)$/, `${ref[1]}: a file of this origin`);
  }
  for (const name of all) {
    if (name === LICENCE_FILE || name.endsWith(".woff2")) {
      continue;  // the licence texts name their projects' addresses; a face is checked below, as a font
    }
    const text = readFileSync(join(DIST, name), "utf8");
    for (const url of text.matchAll(/https?:\/\/[^\s"'`)<>\\]*/g)) {
      assert.ok(NAMESPACES.has(url[0]), `${name}: ${url[0]}`);
    }
    assert.doesNotMatch(text, /\beval\s*\(/, `${name}: eval`);
    assert.doesNotMatch(text, /\bnew\s+Function\s*\(/, `${name}: new Function`);
    assert.doesNotMatch(text, /sourceMappingURL/, `${name}: a source map reference`);
    assert.doesNotMatch(text, /lantern|The lighthouse|fixtures\//i, `${name}: the dev page's fixtures`);
    assert.doesNotMatch(text, /graceui-showcase/, `${name}: a showcase build's code (D359)`);
    assert.doesNotMatch(text, /\/\/# sourceURL|import\(\s*["'`]https?:/, `${name}: a remote import`);
  }
});

// DESIGN §8's web bundle budget (D341): scripts within 100 KB and styles within 25 KB gzipped, the faces within 700 KB
// as subset WOFF2, every face src/faces.ts names there once, each a WOFF2 file.
test("the release bundle's budget: scripts, styles and faces",
     { skip: built ? false : "build dist/ first (npm run build)" }, () => {
  const all = files(DIST);
  const size = (pattern: RegExp, measure: (bytes: Buffer) => number) =>
    all.filter((n) => pattern.test(n)).reduce((sum, n) => sum + measure(readFileSync(join(DIST, n))), 0);
  const gzipped = (bytes: Buffer) => gzipSync(bytes, { level: 9 }).byteLength;
  const scripts = size(/\.js$/, gzipped);
  const styles = size(/\.css$/, gzipped);
  const faces = size(/\.woff2$/, (bytes) => bytes.byteLength);
  assert.ok(scripts <= 100 * 1024, `scripts ${scripts} bytes gzipped, over 100 KB`);
  assert.ok(styles <= 25 * 1024, `styles ${styles} bytes gzipped, over 25 KB`);
  assert.ok(faces <= 700 * 1024, `faces ${faces} bytes, over 700 KB`);
  const built = all.filter((n) => n.endsWith(".woff2"));
  for (const face of FACES) {
    const stem = face.file.replace(/\.ttf$/, "");
    const hashed = /^assets\/[A-Za-z0-9]+-[A-Za-z]+-[A-Za-z0-9_-]{8}\.woff2$/;
    const found = built.filter((n) => n.startsWith(`assets/${stem}-`) && hashed.test(n));
    assert.equal(found.length, 1, `${face.file}: ${found.length} faces built (tools/fonts.ts before the build)`);
    const bytes = readFileSync(join(DIST, found[0] ?? ""));
    assert.equal(bytes.subarray(0, 4).toString("latin1"), "wOF2", `${found[0]}: a WOFF2 file`);
  }
  assert.equal(built.length, FACES.length, built.join(", "));
});
