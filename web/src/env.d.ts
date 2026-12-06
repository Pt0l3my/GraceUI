// SPDX-License-Identifier: MIT
// env.d.ts: what Vite gives the app at build time (import.meta.env, the bundle's version) and its CSS imports.
interface ImportMetaEnv {
  readonly DEV: boolean;
  readonly PROD: boolean;
  readonly MODE: string;
}
interface ImportMeta {
  readonly env: ImportMetaEnv;
  // Vite's glob import, for the faces tools/fonts.ts writes into src/fonts/ (D341): each file's served URL, by path.
  glob<T>(pattern: string, options: { query: "?url"; import: "default"; eager: true }): Record<string, T>;
}
declare const __GRACEUI_BUNDLE__: string;
// True in a showcase build alone (npm run build:showcase, D359): the release bundle has none of its branch.
declare const __GRACEUI_SHOWCASE__: boolean;
// A showcase build's space, read from its folder at build time.
declare module "virtual:graceui-showcase" {
  const data: import("./transport/fixture-space.ts").FixtureSpaceData;
  export default data;
}
declare module "*.css" {}
