// SPDX-License-Identifier: MIT
// vite.config.mjs: the browser view's build (DESIGN §7.2 item 10, §7.5; G3). The release output, dist/, is index.html
// and content-hashed scripts and styles: no inline script or style, no source maps, no module-preload polyfill, no
// asset inlined as a data URL, so the page runs under grace-serve's CSP as it is. The build also records which
// packages' code the bundle holds, for tools/web/licences.py to write the bundle's licence file.
import { mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { dirname, join, sep } from "node:path";
import { fileURLToPath } from "node:url";
import { defineConfig } from "vite";

const here = dirname(fileURLToPath(import.meta.url));
const pkg = JSON.parse(readFileSync(join(here, "package.json"), "utf8"));

// The packages whose modules are in the output, from Rollup's own record of each chunk, written beside the installed
// tree (node_modules/.cache, never served) for the licence tool: bundled.json for dist/, bundled-showcase.json for a
// showcase build (D359).
function bundledPackages(file = "bundled.json") {
  return {
    name: "graceui-bundled-packages",
    apply: "build",
    generateBundle(_options, bundle) {
      const found = new Map();
      for (const chunk of Object.values(bundle)) {
        if (chunk.type !== "chunk") {
          continue;
        }
        for (const raw of Object.keys(chunk.modules)) {
          const id = raw.split(sep).join("/");
          const at = id.lastIndexOf("/node_modules/");
          if (at < 0 || id.startsWith("\0")) {
            continue;
          }
          const rest = id.slice(at + 14).split("/");
          const name = rest[0]?.startsWith("@") ? `${rest[0]}/${rest[1]}` : rest[0];
          const meta = JSON.parse(readFileSync(join(here, "node_modules", name, "package.json"), "utf8"));
          found.set(name, meta.version);
        }
      }
      const out = join(here, "node_modules", ".cache", "graceui");
      mkdirSync(out, { recursive: true });
      const list = [...found].sort().map(([name, version]) => ({ name, version }));
      writeFileSync(join(out, file), JSON.stringify({ bundle: pkg.version, packages: list }, null, 2) + "\n");
    },
  };
}

// A showcase build's space (npm run build:showcase, D359): the space folder's data, which the tool writes to a file of
// its own and names in GRACEUI_SHOWCASE_DATA, as a module of the build. Any other build gets an empty one, which its
// showcase branch, never taken there, would import.
const SHOWCASE_MODULE = "virtual:graceui-showcase";
function showcaseSpace(showcase) {
  return {
    name: "graceui-showcase-space",
    resolveId(id) {
      return id === SHOWCASE_MODULE ? "\0" + SHOWCASE_MODULE : null;
    },
    load(id) {
      if (id !== "\0" + SHOWCASE_MODULE) {
        return null;
      }
      if (!showcase) {
        return "export default {};";
      }
      const file = process.env.GRACEUI_SHOWCASE_DATA;
      if (!file) {
        throw new Error("a showcase build takes its space from GRACEUI_SHOWCASE_DATA: run npm run build:showcase");
      }
      return `export default ${readFileSync(file, "utf8")};`;
    },
  };
}

export default defineConfig(({ command, mode }) => {
  // A showcase build: the same view and styles, played by one space folder's fixtures in the page (D359), into a folder
  // of its own (never dist/, the release bundle) with relative paths, so that it runs from wherever it is put.
  const showcase = mode === "showcase";
  if (showcase && !process.env.GRACEUI_SHOWCASE_OUT) {
    throw new Error("a showcase build writes where GRACEUI_SHOWCASE_OUT says: run npm run build:showcase");
  }
  return {
    root: here,
    base: showcase ? "./" : "/",
    publicDir: false,
    define: { __GRACEUI_BUNDLE__: JSON.stringify(pkg.version), __GRACEUI_SHOWCASE__: JSON.stringify(showcase) },
    esbuild: { jsx: "automatic", jsxImportSource: "preact", legalComments: "none" },
    server: command === "serve" ? { fs: { allow: [join(here, "..")] }, host: "127.0.0.1" } : undefined,
    build: {
      outDir: showcase ? process.env.GRACEUI_SHOWCASE_OUT : "dist",
      emptyOutDir: true,
      target: "es2022",
      sourcemap: false,
      assetsInlineLimit: 0,
      cssCodeSplit: false,
      modulePreload: { polyfill: false },
      reportCompressedSize: false,
    },
    plugins: showcase ? [bundledPackages("bundled-showcase.json"), showcaseSpace(true)]
      : [bundledPackages(), showcaseSpace(false)],
  };
});
