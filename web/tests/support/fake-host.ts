// SPDX-License-Identifier: MIT
// fake-host.ts: a small stand-in for grace-serve, for the DOM tests only (grace-dev, DESIGN §9.2, comes later and
// links the real server). It serves the built dist/ with §7.2 item 10's headers, exactly its CSP among them, only the
// files the build wrote, the session cookie on a page load, a ticket by a same-origin POST that carries it, and one
// WebSocket at /api/ws whose first frame must be hello with that ticket; then it plays the fixture spaces as the fixture
// transport does, with the same FixtureSpace. It checks Host, Origin and Fetch Metadata as the server does, and records
// every request and frame for the tests. An upload (G28) gets its one-use ticket over the socket and its bytes by POST
// /upload, checked as the server checks them (Origin, Fetch Metadata, the cookie, the media type, the ticket, the size
// and the SHA-256), and its answer back on the socket by the command's id. Loopback only.
import { createHash, randomBytes } from "node:crypto";
import { readdirSync, readFileSync, statSync } from "node:fs";
import { createServer } from "node:http";
import type { IncomingMessage, ServerResponse } from "node:http";
import type { AddressInfo, Socket } from "node:net";
import { join, relative, sep } from "node:path";
import type { JsonObject } from "../../src/protocol.ts";
import { FixtureSpace } from "../../src/transport/fixture-space.ts";
import { ISLAND, islandHeightTile, islandImageTile } from "../../src/map/island.ts";
import type { FixtureSpaceData } from "../../src/transport/fixture-space.ts";

// A picture of our own making (D370): a lamp at dusk, 32 by 24 pixels, as the demo's spring steps' faces.
const PICTURE_JPEG =
  "/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAAYEBQYFBAYGBQYHBwYIChAKCgkJChQODwwQFxQYGBcUFhYaHSUfGhsjHBYWICwgIyYn" +
  "KSopGR8tMC0oMCUoKSj/2wBDAQcHBwoIChMKChMoGhYaKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgoKCgo" +
  "KCgoKCgoKCj/wAARCAAYACADASIAAhEBAxEB/8QAHwAAAQUBAQEBAQEAAAAAAAAAAAECAwQFBgcICQoL/8QAtRAAAgEDAwIEAwUF" +
  "BAQAAAF9AQIDAAQRBRIhMUEGE1FhByJxFDKBkaEII0KxwRVS0fAkM2JyggkKFhcYGRolJicoKSo0NTY3ODk6Q0RFRkdISUpTVFVW" +
  "V1hZWmNkZWZnaGlqc3R1dnd4eXqDhIWGh4iJipKTlJWWl5iZmqKjpKWmp6ipqrKztLW2t7i5usLDxMXGx8jJytLT1NXW19jZ2uHi" +
  "4+Tl5ufo6erx8vP09fb3+Pn6/8QAHwEAAwEBAQEBAQEBAQAAAAAAAAECAwQFBgcICQoL/8QAtREAAgECBAQDBAcFBAQAAQJ3AAEC" +
  "AxEEBSExBhJBUQdhcRMiMoEIFEKRobHBCSMzUvAVYnLRChYkNOEl8RcYGRomJygpKjU2Nzg5OkNERUZHSElKU1RVVldYWVpjZGVm" +
  "Z2hpanN0dXZ3eHl6goOEhYaHiImKkpOUlZaXmJmaoqOkpaanqKmqsrO0tba3uLm6wsPExcbHyMnK0tPU1dbX2Nna4uPk5ebn6Onq" +
  "8vP09fb3+Pn6/9oADAMBAAIRAxEAPwDw77M3pVvTdHu9Sult7OIySHsK3fK0/wD5/rT/AL/L/jXReBtb0zw7rK3cl1ZunQ/vl4/W" +
  "uupiWotxV2dscOm9WcLrHh+/0iYRX0JjY9PQ1n/Zm9K9Z+I3ijS/FN9HLFc2aKvOfNUZ/WuO8rT/APn+tP8Av8v+NTRxLlBOasxz" +
  "w8U9GcJRRRWx5AUUUUAf/9k=";

export const CSP = "default-src 'self'; script-src 'self'; style-src 'self'; img-src 'self' data:; font-src 'self'; " +
  "connect-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'";

const HEADERS: { [name: string]: string } = {
  "Content-Security-Policy": CSP,
  "X-Content-Type-Options": "nosniff",
  "Referrer-Policy": "no-referrer",
  "Cross-Origin-Opener-Policy": "same-origin",
  "Cross-Origin-Resource-Policy": "same-origin",
};

const TYPES: { [ext: string]: string } = {
  ".html": "text/html; charset=utf-8", ".js": "text/javascript; charset=utf-8", ".css": "text/css; charset=utf-8",
  ".txt": "text/plain; charset=utf-8", ".woff2": "font/woff2",
};

export interface Frame {
  [key: string]: unknown;
}

export interface FakeHost {
  origin: string;
  /** Every HTTP request's method and path, in order. */
  requests: string[];
  /** Every frame the page sent, parsed. */
  received: Frame[];
  spaces: Map<string, FixtureSpace>;
  /** Makes the next answers to a command refused with a code (the tests' refusals). */
  refuse: Map<string, string>;
  /** Fields added to an accepted command's answer body (a space's own answer, such as a save's chosen row, D218). */
  bodies: Map<string, JsonObject>;
  /** Every upload's bytes as the space received them (G28), with its command. */
  uploads: { name: string; bytes: Buffer }[];
  /** What a command's answer waits for, as a space at work: until it settles (D466). */
  working: Map<string, Promise<void>>;
  /** Whether the file route still has the files the answers named (D464); false, each fetch is refused. */
  keepsFiles: boolean;
  /** Every tile asked for (D299), its route's path, and the isle's revision the host answers at. */
  tiles: string[];
  pictures: string[];  // the picture route's requests (D370)
  isleRevision: number;
  /** The view welcome names from the next connection on (1.9): this PC's browser, or a paired device. */
  setView(view: "browser" | "device"): void;
  /** A state topic's new body, as the space publishes it by itself, to every connection that watches it (D252). */
  push(space: string, topic: string, body: JsonObject): void;
  /** A stream's new rows from `fromSeq`, as its space publishes them, to every connection that watches it (D325). */
  pushRows(space: string, topic: string, fromSeq: number, rows: JsonObject[]): void;
  /** Holds a topic's first answers until release (a space slow to answer: what a view shows before a topic comes). */
  hold(space: string, topic: string): void;
  release(space: string, topic: string): void;
  /** Stops serving; with `bye`, each page is told so first, as GraceUI's server does when it stops. */
  close(bye?: "shutdown"): Promise<void>;
}

function token(): string {
  return randomBytes(32).toString("base64url");
}

function listFiles(root: string): Map<string, string> {
  const files = new Map<string, string>();
  const walk = (dir: string) => {
    for (const name of readdirSync(dir)) {
      const path = join(dir, name);
      if (statSync(path).isDirectory()) {
        walk(path);
      } else {
        files.set("/" + relative(root, path).split(sep).join("/"), path);
      }
    }
  };
  walk(root);
  return files;
}

// ---- RFC 6455, as much as a test needs: masked client frames in, unmasked text frames out.

function encodeFrame(text: string, opcode = 1): Buffer {
  const payload = Buffer.from(text, "utf8");
  const n = payload.length;
  const head = n < 126 ? Buffer.from([0x80 | opcode, n])
    : n < 65536 ? Buffer.from([0x80 | opcode, 126, n >> 8, n & 255])
    : Buffer.concat([Buffer.from([0x80 | opcode, 127]), Buffer.alloc(4), Buffer.from([n >>> 24, (n >> 16) & 255, (n >> 8) & 255, n & 255])]);
  return Buffer.concat([head, payload]);
}

function decodeFrames(buffer: Buffer): { frames: { opcode: number; payload: Buffer }[]; rest: Buffer } {
  const frames: { opcode: number; payload: Buffer }[] = [];
  let at = 0;
  while (buffer.length - at >= 2) {
    const b0 = buffer[at] ?? 0;
    const b1 = buffer[at + 1] ?? 0;
    let length = b1 & 127;
    let offset = at + 2;
    if (length === 126) {
      if (buffer.length - offset < 2) break;
      length = buffer.readUInt16BE(offset);
      offset += 2;
    } else if (length === 127) {
      if (buffer.length - offset < 8) break;
      length = Number(buffer.readBigUInt64BE(offset));
      offset += 8;
    }
    if ((b1 & 128) === 0) {
      throw new Error("an unmasked client frame");
    }
    if (buffer.length - offset < 4 + length) break;
    const mask = buffer.subarray(offset, offset + 4);
    const payload = Buffer.from(buffer.subarray(offset + 4, offset + 4 + length));
    for (let i = 0; i < payload.length; ++i) {
      payload[i] = (payload[i] ?? 0) ^ (mask[i % 4] ?? 0);
    }
    frames.push({ opcode: b0 & 15, payload });
    at = offset + 4 + length;
  }
  return { frames, rest: buffer.subarray(at) };
}

/** A host on a port of the system's, or on `at`: the one another host left, as a game started again takes its own. */
export async function startHost(root: string, data: FixtureSpaceData[], at = 0): Promise<FakeHost> {
  const files = listFiles(root);
  const cookie = token();
  const tickets = new Set<string>();
  interface Pending {
    space: FixtureSpace; id: unknown; name: string; args: JsonObject; size: number; sha256: string;
    send: (frame: object) => void;
  }
  const uploadTickets = new Map<string, Pending>();
  const given_ = new Map<string, Buffer>();  // a given file's bytes by its ticket (D464)
  const working = new Map<string, Promise<void>>();
  const uploads: { name: string; bytes: Buffer }[] = [];
  const requests: string[] = [];
  const received: Frame[] = [];
  const spaces = new Map(data.map((d) => [d.pages.space, new FixtureSpace(d)]));
  const refuse = new Map<string, string>();
  const bodies = new Map<string, JsonObject>();
  const pushed = new Map<string, { rev: number; body: JsonObject }>();  // a topic's state since a test's push, as a space's stays
  const sockets = new Set<Socket>();
  const watchers = new Set<{ subs: Map<number, { space: string; topic: string }>; send: (frame: object) => void }>();
  let pushRev = 1000;
  const held = new Map<string, (() => void)[]>();  // "<space>\n<topic>": the subs' first answers held back
  let origin = "";
  let host = "";
  let view: "browser" | "device" = "browser";

  const hasCookie = (req: IncomingMessage) =>
    (req.headers.cookie ?? "").split(";").some((part) => part.trim() === `en_session=${cookie}`);

  const answer = (res: ServerResponse, status: number, body: string, type = "text/plain; charset=utf-8",
                  extra: { [name: string]: string } = {}) => {
    res.writeHead(status, { ...HEADERS, "Content-Type": type, "Content-Length": Buffer.byteLength(body), ...extra });
    res.end(body);
  };

  const host_ = { tiles: [] as string[], pictures: [] as string[], isleRevision: 1, keepsFiles: true };
  const server = createServer((req, res) => {
    const path = req.url ?? "/";
    requests.push(`${req.method} ${path}`);
    if (req.headers.host !== host) {
      answer(res, 421, "Misdirected request");
      return;
    }
    const picture = /^\/api\/picture\/([a-z0-9._-]{1,64})\/([a-z0-9._-]{1,64})$/.exec(path);
    if (req.method === "GET" && picture !== null) {
      // The picture route as the server answers it (D370): same-origin and the cookie; the demo's spring steps have one.
      host_.pictures.push(path);
      const site = req.headers["sec-fetch-site"];
      if ((req.headers.origin !== undefined && req.headers.origin !== origin) || site !== "same-origin" ||
          !hasCookie(req)) {
        answer(res, 403, "Forbidden", "text/plain; charset=utf-8", { "Cache-Control": "no-store" });
        return;
      }
      if (picture[1] !== "demo" || !picture[2]!.startsWith("spring.")) {
        answer(res, 404, "Not found", "text/plain; charset=utf-8", { "Cache-Control": "no-store" });
        return;
      }
      const bytes = Buffer.from(PICTURE_JPEG, "base64");
      res.writeHead(200, { ...HEADERS, "Content-Type": "image/jpeg", "Content-Length": bytes.length,
                           "Cache-Control": "no-store" });
      res.end(bytes);
      return;
    }
    const tile = /^\/tiles\/([a-z0-9._-]+)\/([a-z0-9._-]+)\/(image|height)\/(0|[1-9]\d*)\/(0|[1-9]\d*)\/(0|[1-9]\d*)\/(0|[1-9]\d*)$/
      .exec(path);
    if (req.method === "GET" && tile !== null) {
      // The tile route as the server answers it (D299): same-origin and the cookie, the isle's tiles from the island.
      host_.tiles.push(path);
      const site = req.headers["sec-fetch-site"];
      if ((req.headers.origin !== undefined && req.headers.origin !== origin) || site !== "same-origin" ||
          !hasCookie(req)) {
        answer(res, 403, "Forbidden", "text/plain; charset=utf-8", { "Cache-Control": "no-store" });
        return;
      }
      const [, space, map, kind, rev, level, x, y] = tile;
      if (space !== "demo" || map !== ISLAND.id) {
        answer(res, 404, "Not found", "text/plain; charset=utf-8", { "Cache-Control": "no-store" });
        return;
      }
      if (Number(rev) !== host_.isleRevision) {
        answer(res, 404, "Not found", "text/plain; charset=utf-8", { "Cache-Control": "no-store" });  // stale
        return;
      }
      let bytes: Buffer | null = null;
      if (kind === "image") {
        const pixels = islandImageTile(Number(level), Number(x), Number(y), Number(rev));
        bytes = pixels === null ? null : Buffer.from(pixels);
      } else {
        const samples = islandHeightTile(Number(level), Number(x), Number(y), Number(rev));
        if (samples !== null) {
          bytes = Buffer.alloc(samples.length * 2);
          samples.forEach((s, i) => bytes?.writeInt16LE(s, i * 2));
        }
      }
      if (bytes === null) {
        res.writeHead(204, { ...HEADERS, "Cache-Control": "no-store" });
        res.end();
        return;
      }
      res.writeHead(200, { ...HEADERS, "Content-Type": "application/octet-stream", "Content-Length": bytes.length,
        "Cache-Control": "no-store" });
      res.end(bytes);
      return;
    }
    if (req.method === "GET" && path === "/file") {
      // A given file (D464), checked as the server checks it: a script's fetch, the cookie and its ticket, once.
      const ticket = req.headers["grace-file-ticket"];
      const bytes = typeof ticket === "string" ? given_.get(ticket) : undefined;
      const site = req.headers["sec-fetch-site"];
      if ((site !== undefined && site !== "same-origin") || req.headers["sec-fetch-mode"] === "navigate" ||
          !hasCookie(req) || bytes === undefined || typeof ticket !== "string" || !host_.keepsFiles) {
        answer(res, 403, "That file is no longer waiting: ask for it again.", "text/plain; charset=utf-8",
               { "Cache-Control": "no-store" });
        return;
      }
      given_.delete(ticket);
      res.writeHead(200, { ...HEADERS, "Content-Type": "application/octet-stream", "Content-Length": bytes.length,
        "Content-Disposition": "attachment", "Cache-Control": "no-store" });
      res.end(bytes);
      return;
    }
    if (req.method === "GET") {
      const file = files.get(path === "/" ? "/index.html" : path);
      if (!file || path.includes("?")) {
        answer(res, 404, "Not found");
        return;
      }
      const ext = file.slice(file.lastIndexOf("."));
      const html = ext === ".html";
      const navigate = req.headers["sec-fetch-mode"] === "navigate" || req.headers["sec-fetch-mode"] === undefined;
      const extra: { [name: string]: string } = html ? { "Cache-Control": "no-store" } : {};
      if (html && navigate) {
        extra["Set-Cookie"] = `en_session=${cookie}; Path=/; HttpOnly; SameSite=Strict`;
      }
      res.writeHead(200, { ...HEADERS, "Content-Type": TYPES[ext] ?? "application/octet-stream", ...extra });
      res.end(readFileSync(file));
      return;
    }
    if (req.method === "POST" && path === "/api/ticket") {
      const site = req.headers["sec-fetch-site"];
      if (req.headers.origin !== origin || (site !== undefined && site !== "same-origin") || !hasCookie(req) ||
          !(req.headers["content-type"] ?? "").startsWith("application/json")) {
        answer(res, 403, "Forbidden", "text/plain; charset=utf-8", { "Cache-Control": "no-store" });
        return;
      }
      req.resume();
      const ticket = token();
      tickets.add(ticket);
      answer(res, 200, JSON.stringify({ ticket }), "application/json", { "Cache-Control": "no-store" });
      return;
    }
    if (req.method === "POST" && path === "/upload") {
      const site = req.headers["sec-fetch-site"];
      const ticket = req.headers["grace-upload-ticket"];
      const pending = typeof ticket === "string" ? uploadTickets.get(ticket) : undefined;
      if (req.headers.origin !== origin || (site !== undefined && site !== "same-origin") || !hasCookie(req) ||
          req.headers["content-type"] !== "application/octet-stream" || pending === undefined ||
          typeof ticket !== "string") {
        req.resume();
        answer(res, 403, "The file was refused.", "text/plain; charset=utf-8", { "Cache-Control": "no-store" });
        return;
      }
      uploadTickets.delete(ticket);  // used once
      const chunks: Buffer[] = [];
      req.on("data", (chunk: Buffer) => chunks.push(chunk));
      req.on("end", () => {
        const bytes = Buffer.concat(chunks);
        if (bytes.length !== pending.size) {
          answer(res, 400, "The file's size differs from the one declared.", "text/plain; charset=utf-8",
                 { "Cache-Control": "no-store" });
          return;
        }
        if (createHash("sha256").update(bytes).digest("hex") !== pending.sha256) {
          answer(res, 400, "The file changed on its way.", "text/plain; charset=utf-8", { "Cache-Control": "no-store" });
          return;
        }
        answer(res, 202, "", "text/plain; charset=utf-8", { "Cache-Control": "no-store" });
        uploads.push({ name: pending.name, bytes });
        const outcome = pending.space.handleFile(pending.name, pending.args, bytes.toString("utf8"));
        const body = outcome.answer.body !== undefined ? { body: outcome.answer.body } : {};
        pending.send(outcome.answer.ok
          ? { v: 1, t: "result", space: pending.space.id, id: pending.id, ok: true, ...body }
          : { v: 1, t: "result", space: pending.space.id, id: pending.id, error: outcome.answer.error, ...body,
              ...(outcome.answer.detail !== undefined ? { detail: outcome.answer.detail } : {}) });
      });
      return;
    }
    answer(res, 405, "Method not allowed", "text/plain; charset=utf-8", { Allow: "GET, POST" });
  });

  server.on("connection", (socket) => {
    sockets.add(socket);
    socket.on("close", () => sockets.delete(socket));
  });

  server.on("upgrade", (req, socket: Socket) => {
    requests.push(`UPGRADE ${req.url ?? ""}`);
    const key = req.headers["sec-websocket-key"];
    if (req.url !== "/api/ws" || req.headers.host !== host || req.headers.origin !== origin || !hasCookie(req) ||
        typeof key !== "string") {
      socket.end("HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\n\r\n");
      return;
    }
    const accept = createHash("sha1").update(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").digest("base64");
    socket.write("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n" +
                 `Sec-WebSocket-Accept: ${accept}\r\n\r\n`);
    const send = (frame: object) => socket.write(encodeFrame(JSON.stringify(frame)));
    const subs = new Map<number, { space: string; topic: string }>();
    const watcher = { subs, send };
    watchers.add(watcher);
    socket.on("close", () => watchers.delete(watcher));
    let welcomed = false;
    let pending = Buffer.alloc(0);
    const helloTimer = setTimeout(() => socket.end(), 2000);
    const publish = (space: string, frames: object[]) => {
      for (const frame of frames as { topic: string }[]) {
        if ([...subs.values()].some((s) => s.space === space && s.topic === frame.topic)) {
          send(frame);
        }
      }
    };
    socket.on("data", (chunk: Buffer) => {
      let decoded;
      try {
        decoded = decodeFrames(Buffer.concat([pending, chunk]));
      } catch {
        socket.destroy();
        return;
      }
      pending = decoded.rest;
      for (const { opcode, payload } of decoded.frames) {
        if (opcode === 8) {
          socket.end(encodeFrame("", 8));
          return;
        }
        if (opcode !== 1) {
          continue;
        }
        const frame = JSON.parse(payload.toString("utf8")) as Frame;
        received.push(frame);
        if (!welcomed) {
          if (frame.t !== "hello" || typeof frame.ticket !== "string" || !tickets.delete(frame.ticket)) {
            send({ v: 1, t: "bye", reason: "unauthorised" });
            socket.end();
            return;
          }
          clearTimeout(helloTimer);
          welcomed = true;
          send({ v: 1, t: "welcome", protocol: "1.9", caps: [], graceui: "0.2.0",
                 spaces: [...spaces.values()].map((s) => s.info()), session: "fake-host", view });
          continue;
        }
        const space = typeof frame.space === "string" ? spaces.get(frame.space) : undefined;
        if (frame.t === "ping") {
          send({ v: 1, t: "pong" });
        } else if (frame.t === "sub" && space && typeof frame.id === "number" && typeof frame.topic === "string") {
          subs.set(frame.id, { space: space.id, topic: frame.topic });
          const id = frame.id;
          const answer = (topic: string, since: number | undefined) => () => {
            if (subs.get(id)?.topic !== topic) {
              return;  // let go before a held answer was released: nothing for it
            }
            const kept = pushed.get(`${space.id}\n${topic}`);
            const first = space.subscribe(topic, since);
            if (kept !== undefined) {
              send({ v: 1, t: "state", space: space.id, topic, ...kept });
            } else if (first && "error" in first) {
              send({ v: 1, t: "error", space: space.id, code: first.error, detail: "no such topic" });
            } else if (first) {
              send(first);
            }
          };
          const now = answer(frame.topic, typeof frame.since === "number" ? frame.since : undefined);
          const waiting = held.get(`${space.id}\n${frame.topic}`);
          if (waiting) {
            waiting.push(now);
          } else {
            now();
          }
        } else if (frame.t === "unsub" && typeof frame.id === "number") {
          subs.delete(frame.id);
        } else if (frame.t === "cmd" && space && typeof frame.name === "string") {
          const forced = refuse.get(frame.name);
          if (forced) {
            const refused = () => send({ v: 1, t: "result", space: space.id, id: frame.id, error: forced });
            const first = working.get(frame.name);
            if (first !== undefined) {
              void first.then(refused);
            } else {
              refused();
            }
            continue;
          }
          const outcome = space.handle(frame.name, (frame.args ?? {}) as JsonObject);
          const given = outcome.answer.ok ? outcome.answer.file : undefined;
          const busy = working.get(frame.name);
          if (given !== undefined || busy !== undefined) {
            // At work a while, or a file with its answer (D464): its bytes kept under a one-use ticket the result names.
            const id = frame.id;
            void Promise.resolve(busy).then(async () => {
              const file: JsonObject = {};
              if (given !== undefined) {
                const ticket = token();
                given_.set(ticket, Buffer.from(await given.blob.arrayBuffer()));
                file.file = { name: given.name, bytes: given.blob.size, ticket };
              }
              send(outcome.answer.ok ? { v: 1, t: "result", space: space.id, id, ok: true, ...file }
                                     : { v: 1, t: "result", space: space.id, id, error: outcome.answer.error });
              publish(space.id, outcome.publish);
            });
            continue;
          }
          const extra = outcome.answer.ok ? bodies.get(frame.name) : undefined;
          const merged = extra !== undefined ? { ...(outcome.answer.body ?? {}), ...extra } : outcome.answer.body;
          const body = merged !== undefined ? { body: merged } : {};  // D169: to the one view
          const result = outcome.answer.ok
            ? { v: 1, t: "result", space: space.id, id: frame.id, ok: true, ...body }
            : { v: 1, t: "result", space: space.id, id: frame.id, error: outcome.answer.error, ...body,
                ...(outcome.answer.detail !== undefined ? { detail: outcome.answer.detail } : {}) };
          send(result);
          publish(space.id, outcome.publish);
        } else if (frame.t === "upload" && space && typeof frame.name === "string" && typeof frame.size === "number" &&
                   typeof frame.sha256 === "string") {
          const forced = refuse.get(frame.name);
          if (forced) {
            send({ v: 1, t: "result", space: space.id, id: frame.id, error: forced });
            continue;
          }
          const ticket = token();
          uploadTickets.set(ticket, { space, id: frame.id, name: frame.name, args: (frame.args ?? {}) as JsonObject,
                                      size: frame.size, sha256: frame.sha256, send });
          send({ v: 1, t: "upload_ticket", space: space.id, id: frame.id, ticket });
        }
      }
    });
    socket.on("error", () => socket.destroy());
  });

  await new Promise<void>((resolve) => server.listen(at, "127.0.0.1", resolve));
  const port = (server.address() as AddressInfo).port;
  host = `127.0.0.1:${port}`;
  origin = `http://${host}`;
  return {
    origin, requests, received, spaces, refuse, bodies, uploads, working,
    get keepsFiles() {
      return host_.keepsFiles;
    },
    set keepsFiles(on: boolean) {
      host_.keepsFiles = on;
    },
    tiles: host_.tiles,
    pictures: host_.pictures,
    get isleRevision() {
      return host_.isleRevision;
    },
    set isleRevision(rev: number) {
      host_.isleRevision = rev;
    },
    setView: (v) => {
      view = v;
    },
    push: (space, topic, body) => {
      pushRev += 1;
      if (topic !== "settings") {  // whose state the fixture keeps, as its commands change it
        pushed.set(`${space}\n${topic}`, { rev: pushRev, body });
      }
      for (const w of watchers) {
        if ([...w.subs.values()].some((sub) => sub.space === space && sub.topic === topic)) {
          w.send({ v: 1, t: "state", space, topic, rev: pushRev, body });
        }
      }
    },
    pushRows: (space, topic, fromSeq, rows) => {
      for (const w of watchers) {
        if ([...w.subs.values()].some((sub) => sub.space === space && sub.topic === topic)) {
          w.send({ v: 1, t: "rows", space, topic, from_seq: fromSeq, rows, dropped: 0 });
        }
      }
    },
    hold: (space, topic) => {
      held.set(`${space}\n${topic}`, []);
    },
    release: (space, topic) => {
      const waiting = held.get(`${space}\n${topic}`) ?? [];
      held.delete(`${space}\n${topic}`);
      for (const answer of waiting) {
        answer();
      }
    },
    close: (bye) => new Promise<void>((resolve) => {
      if (bye !== undefined) {
        for (const w of watchers) {
          w.send({ v: 1, t: "bye", reason: bye });
        }
      }
      server.close(() => resolve());
      for (const socket of sockets) {
        if (bye !== undefined) {
          socket.end();
        } else {
          socket.destroy();
        }
      }
      server.closeAllConnections();
    }),
  };
}
