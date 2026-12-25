// SPDX-License-Identifier: MIT
// main.tsx: the browser view's entry. The release bundle reaches the game through the WebSocket transport, on this
// page's own origin alone (invariant 6); the dev server plays the fixtures instead, and a showcase build one space
// folder's (D359): neither branch is built into a release.
import "./tokens.css";
import "./styles/grace.css";
import { render } from "preact";
import { loadFaces } from "./faces.ts";
import { anyDirty } from "./model/editor.ts";
import { Session } from "./model/session.ts";
import type { Transport } from "./transport/transport.ts";
import { WebSocketTransport } from "./transport/websocket.ts";
import { App } from "./ui/app.tsx";
import { saveFile } from "./ui/save.ts";
import { anyWords } from "./ui/view-state.ts";

async function transport(): Promise<() => Transport> {
  if (import.meta.env.DEV) {
    const dev = await import("./dev/fixtures.ts");
    return dev.devTransport;
  }
  if (__GRACEUI_SHOWCASE__) {
    const showcase = await import("./showcase/transport.ts");
    return showcase.showcaseTransport;
  }
  return () => new WebSocketTransport({ bundle: __GRACEUI_BUNDLE__ });
}

// The faces tools/fonts.ts made (D341), each hashed into assets/ by the build; none where the fonts were not made.
const builtFaces = import.meta.glob<string>("./fonts/*.woff2", { query: "?url", import: "default", eager: true });
const faceUrls = Object.fromEntries(Object.entries(builtFaces)
  .map(([path, url]) => [path.slice("./fonts/".length), url]));

// What a load of the page would lose (D404, D405): an editor's unsaved edits, words in any form's field, on whatever page
// (D438, D475), or in a secret's, or in the field that has focus.
function holding(): boolean {
  const at = document.activeElement;
  const field = at instanceof HTMLTextAreaElement ||
    (at instanceof HTMLInputElement && !["checkbox", "radio", "button", "range"].includes(at.type));
  const typed = document.querySelectorAll<HTMLInputElement>(".field--secret");
  return anyDirty() || anyWords() || (field && at.id !== "search" && at.value !== "") || [...typed].some((f) => f.value !== "");
}

const root = document.getElementById("app");
if (root) {
  // The page draws once its faces are in, so that nothing is laid out in a fallback face first (§3.4); faces that fail
  // never keep it from drawing (D346).
  void Promise.all([transport(), loadFaces(faceUrls).catch(() => undefined)]).then(([make]) => {
    const session = new Session({ transport: make, holding });
    session.saveFile = saveFile;  // a file a space gives goes to the browser's downloads (D464)
    render(<App session={session} />, root);
    void session.start();
  });
}
