// SPDX-License-Identifier: MIT
// upload.tsx: an upload block (G28, D226): a drop zone and a button that send one file with a space's file command, by
// the upload route on this PC alone (DESIGN §7.2 item 18). The file's name is shown here, and sent only where the block
// asks for it with `file_name` (D504): the name alone, never its folder. The space's answer shows under the zone, a
// refusal's words as a form's do. On a paired device, or wherever the page has no secure
// context, it says where to add the file instead; on a greyed page it does nothing (D188). With `several` it takes more
// than one file, sent one after another, a command and an answer each; with `key` it is about the page's chosen row,
// whose id goes with each file, and whose answers stay with it (D499).
import { useContext, useRef, useState } from "preact/hooks";
import type { JsonObject, PageBlock } from "../protocol.ts";
import { LIMITS } from "../protocol.ts";
import { sentName } from "../model/file-name.ts";
import { refusalWords } from "../model/session.ts";
import { FollowContext, GreyedContext, useSession } from "./context.ts";
import { Warning } from "./icons.tsx";
import { setUpload, uploads } from "./view-state.ts";

/** The most files one drop or one choice sends (D499). */
export const SEVERAL_MAX = 50;

/** One file at a time, whatever the blocks: GraceUI takes the next once the last is answered. */
let last: Promise<unknown> = Promise.resolve();
function inTurn<T>(send: () => Promise<T>): Promise<T> {
  const mine = last.then(send, send);
  last = mine.catch(() => undefined);
  return mine;
}

/** The extensions an upload block's `accept` lists (".toml, .txt"), lower case; none: any file. */
export function acceptedExtensions(accept: string | undefined): string[] {
  return (accept ?? "").split(",").map((e) => e.trim().toLowerCase()).filter((e) => e.startsWith("."));
}

/** While files are held over the page, every drop zone stands out (data-files-over, the stylesheet); and a file let go
 * beside one does nothing, where the browser would leave the page to show it. Its own undoing. */
export function watchDrags(page: Document): () => void {
  const files = (e: DragEvent) => e.dataTransfer?.types.includes("Files") === true;
  const say = (over: boolean) => page.documentElement.toggleAttribute("data-files-over", over);
  const over = (e: DragEvent) => {
    if (!files(e)) {
      return;
    }
    say(true);
    if (!e.defaultPrevented) {
      e.preventDefault();
      e.dataTransfer!.dropEffect = "none";  // beside a zone
    }
  };
  const leave = (e: DragEvent) => e.relatedTarget === null && say(false);  // out of the window
  const drop = (e: DragEvent) => {
    say(false);
    if (files(e)) {
      e.preventDefault();
    }
  };
  page.addEventListener("dragover", over);
  page.addEventListener("dragleave", leave);
  page.addEventListener("drop", drop);
  page.addEventListener("dragend", drop);
  return () => {
    say(false);
    page.removeEventListener("dragover", over);
    page.removeEventListener("dragleave", leave);
    page.removeEventListener("drop", drop);
    page.removeEventListener("dragend", drop);
  };
}

/** A file's name as the zone shows it: at most 60 characters. */
function shown(name: string): string {
  return name.length <= 60 ? name : `${name.slice(0, 57)}…`;
}

function extensionWords(extensions: string[], several: boolean): string {
  const words = extensions.length === 1 ? extensions[0]
    : `${extensions.slice(0, -1).join(", ")} or ${extensions[extensions.length - 1]}`;
  return several ? `${words} files` : `a ${words} file`;
}

/** The files taken, in one line: their names while they are few. */
function takenWords(names: readonly string[]): string {
  return names.length === 0 ? "" : names.length <= 3 ? `Accepted: ${names.join(", ")}.` : `Accepted: ${names.length} files.`;
}

export function UploadBlock({ space, block, stop }: { space: string; block: PageBlock; stop: string }) {
  const session = useSession();
  const greyed = useContext(GreyedContext);
  const row = useContext(FollowContext).key;
  const inert = greyed.words(greyed.page) !== null || (block.key !== undefined && row === null);
  const input = useRef<HTMLInputElement>(null);
  const [over, setOver] = useState(false);
  const id = `${space}/${greyed.page}/${stop}`;
  const { sending, taken, refused } = uploads.value.get(id) ?? { sending: null, taken: [], refused: [] };
  const command = block.command;
  if (command === undefined) {
    return null;
  }
  // Only this PC's own browser may send a file (§7.2 item 18): a paired device, as welcome names it, is told where to
  // go; so is any page without a secure context, which has no SHA-256 of its own to send (D114).
  const device = session.welcome.value?.view === "device" || globalThis.isSecureContext === false;
  if (device) {
    return (
      <div class="upload upload--off" data-upload={command}>
        <p class="upload__off">{block.submit}: only on the PC the game runs on. Open the browser view there to add a
          file.</p>
      </div>
    );
  }
  const several = block.several === true;
  const extensions = acceptedExtensions(block.accept);
  const busy = sending !== null;
  const send = async (list: FileList | null) => {
    const files = [...(list ?? [])];
    if (busy || inert || files.length === 0) {
      return;
    }
    const most = several ? SEVERAL_MAX : 1;
    if (files.length > most) {
      const words = several ? `At most ${SEVERAL_MAX} files at a time.` : "One file at a time.";
      setUpload(id, { sending: null, taken: [], refused: [{ name: "", words }] });
      return;
    }
    // The row chosen now, whatever is chosen by the time its last file goes.
    const args: JsonObject = block.key !== undefined && row !== null ? { [block.key]: row } : {};
    const done: string[] = [];
    const not: { name: string; words: string }[] = [];
    for (const [i, file] of files.entries()) {
      const name = shown(file.name);
      const refuse = (words: string) => not.push({ name: several ? name : "", words });
      if (extensions.length > 0 && !extensions.some((e) => file.name.toLowerCase().endsWith(e))) {
        refuse(several ? `not ${extensionWords(extensions, false)}.` : `Choose ${extensionWords(extensions, false)}.`);
      } else if (file.size > LIMITS.uploadMax) {
        refuse(several ? "larger than 32 MiB." : "The file is larger than 32 MiB.");
      } else {
        setUpload(id, { sending: { name, at: i + 1, of: files.length }, taken: [...done], refused: [...not] });
        const own: JsonObject = block.file_name !== undefined ? { ...args, [block.file_name]: sentName(file.name) } : args;
        const answer = await inTurn(() => session.upload(space, command, own, file));
        if (answer.ok) {
          done.push(name);
        } else {
          refuse(refusalWords(answer));
        }
      }
    }
    setUpload(id, { sending: null, taken: done, refused: not });
  };
  return (
    <div class={`upload${over ? " upload--over" : ""}`} data-upload={command} aria-disabled={inert || undefined}
         onDragOver={(e) => {
           e.preventDefault();
           if (e.dataTransfer) {
             e.dataTransfer.dropEffect = inert || busy ? "none" : "copy";
           }
           setOver(!inert && !busy);
         }}
         onDragLeave={(e) => {
           if (!(e.relatedTarget instanceof Node && e.currentTarget.contains(e.relatedTarget))) {
             setOver(false);  // out of the zone, not onto its own words or button
           }
         }}
         onDrop={(e) => {
           e.preventDefault();
           setOver(false);
           void send(e.dataTransfer?.files ?? null);
         }}>
      <p class="upload__hint">
        {over ? several ? "Let go to add them." : "Let go to add it." : several
          ? `Drop ${extensions.length > 0 ? extensionWords(extensions, true) : "files"} here, or choose them.`
          : `Drop ${extensions.length > 0 ? extensionWords(extensions, false) : "a file"} here, or choose one.`}
      </p>
      <input ref={input} type="file" class="visually-hidden" tabIndex={-1} aria-hidden="true" multiple={several}
             accept={extensions.length > 0 ? extensions.join(",") : undefined} disabled={inert}
             onChange={(e) => {
               const element = e.currentTarget as HTMLInputElement;
               void send(element.files).finally(() => {
                 element.value = "";  // the same file may be chosen again
               });
             }} />
      <button type="button" class="button button--primary" aria-disabled={busy || inert || undefined}
              onClick={() => {
                if (!busy && !inert) {
                  input.current?.click();
                }
              }}>{block.submit}</button>
      <p class="upload__status" role="status">
        {sending !== null
          ? `Sending ${sending.of > 1 ? `${sending.at} of ${sending.of}: ` : ""}${sending.name}…`
          : takenWords(taken)}
      </p>
      {refused.length > 0 && (
        <div role="alert">
          {refused.map((r, i) => (
            <p class="row__refusal" key={i}><Warning /> {r.name === "" ? r.words : `${r.name}: ${r.words}`}</p>
          ))}
        </div>
      )}
    </div>
  );
}
