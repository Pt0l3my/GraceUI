// SPDX-License-Identifier: MIT
// §8's local server with one tab open (D347): at most 1% of one core. grace-dev serves the built browser view through
// the real grace-serve, with both built-in spaces and their scenarios playing at 20 times their pace (the demo's then
// publishes a few times a second, as a live Home would; at its own pace, once every 4 to 10 s); one tab in Chromium
// stays on the demo's Overview, a live page, and must be sent frames meanwhile. Over 10 s, grace-dev's whole process
// (the server's two threads, and the fake host and its scenarios besides, which a game's mods would do in their own
// time) must use at most 100 ms of processor time, read from /proc on Linux. Without a Linux grace-dev (GRACE_DEV, or
// build-linux/bin/grace-dev) or dist/, the test is skipped and says why.
import { after, before, describe, test } from "node:test";
import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import type { ChildProcess } from "node:child_process";
import { existsSync, readFileSync } from "node:fs";
import { createServer } from "node:net";
import { dirname, join, relative } from "node:path";
import { fileURLToPath } from "node:url";
import type { PwBrowser } from "../support/browser.ts";
import { DIST, launch, openFromRail } from "../support/browser.ts";

const ROOT = join(dirname(fileURLToPath(import.meta.url)), "..", "..", "..");
// A build without sanitisers first (the gcc build is Release): AddressSanitizer's own work would be measured too.
const BUILT = [join(ROOT, "build-linux-gcc", "bin", "grace-dev"), join(ROOT, "build-linux", "bin", "grace-dev")];
const PROGRAM = process.env.GRACE_DEV ?? BUILT.find((p) => existsSync(p)) ?? "";
const TICKS_PER_SECOND = 100;  // Linux's USER_HZ, in which /proc gives a process's times
const WINDOW_MS = 10_000;
const BUDGET = 0.01;  // of one core (§8)
const SPEED = 20;

const skip = process.platform !== "linux" ? "Linux only: the process's times are read from /proc"
  : !existsSync(PROGRAM) ? "build grace-dev first (build-linux-gcc), or name it in GRACE_DEV"
  : !existsSync(join(DIST, "index.html")) ? "build dist/ first (npm run build)" : false;

/** A free port on loopback, as the server suite takes one. */
async function freePort(): Promise<number> {
  return new Promise((resolve, reject) => {
    const probe = createServer();
    probe.once("error", reject);
    probe.listen(0, "127.0.0.1", () => {
      const address = probe.address();
      probe.close(() => resolve(typeof address === "object" && address !== null ? address.port : 0));
    });
  });
}

/** The process's user and system time, in ticks: /proc/<pid>/stat's 14th and 15th fields, after its name's ")". */
function ticks(pid: number): number {
  const stat = readFileSync(`/proc/${pid}/stat`, "utf8");
  const fields = stat.slice(stat.lastIndexOf(")") + 2).split(" ");
  return Number(fields[11]) + Number(fields[12]);
}

describe("§8's local server with one tab open (D347)", { skip }, () => {
  let browser: PwBrowser;
  let server: ChildProcess;
  let port = 0;

  before(async () => {
    port = await freePort();
    const args = ["--space", "demo", "--space", "graceui", "--loop", "--speed", String(SPEED), "--port", String(port),
                  "--web", DIST];
    server = spawn(PROGRAM, args, { stdio: ["ignore", "pipe", "pipe"] });
    let printed = "";
    server.stdout?.on("data", (chunk: Buffer) => { printed += chunk.toString("utf8"); });
    server.stderr?.on("data", (chunk: Buffer) => { printed += chunk.toString("utf8"); });
    for (let waited = 0; !printed.includes(`Ready: http://127.0.0.1:${port}/`); waited += 50) {
      assert.ok(waited < 15_000 && server.exitCode === null, `grace-dev was not ready:\n${printed}`);
      await new Promise((resolve) => setTimeout(resolve, 50));
    }
    browser = await launch();
  });
  after(async () => {
    await browser?.close();
    if (server && server.exitCode === null) {
      server.kill("SIGTERM");
      await new Promise((resolve) => server.once("exit", resolve));
    }
  });

  test("grace-dev uses at most 1% of one core over 10 s with one tab on a live page", async () => {
    const context = await browser.newContext({ viewport: { width: 1920, height: 1080 } });
    const page = await context.newPage();
    let frames = 0;
    page.on("websocket", (socket: { on(event: string, listener: () => void): void }) => {
      socket.on("framereceived", () => { frames += 1; });
    });
    try {
      await page.goto(`http://127.0.0.1:${port}/`);
      await openFromRail(page, "lanterns", "demo.overview");
      await page.waitForTimeout(2000);  // the page's first topics and the server's warm-up are not the steady state
      const pid = server.pid ?? 0;
      const from = ticks(pid);
      const sent = frames;
      const started = performance.now();
      await page.waitForTimeout(WINDOW_MS);
      const used = (ticks(pid) - from) / TICKS_PER_SECOND;
      const seconds = (performance.now() - started) / 1000;
      const share = used / seconds;
      const received = frames - sent;
      console.log(`§8 local server: ${(used * 1000).toFixed(0)} ms of processor time over ${seconds.toFixed(1)} s ` +
                  `with one tab on the demo's Overview, sent ${received} frames: ${(share * 100).toFixed(2)}% of one ` +
                  `core (${relative(ROOT, PROGRAM)})`);
      assert.ok(received >= 10, `the tab was sent ${received} frames: not a live page`);
      assert.ok(share <= BUDGET, `grace-dev used ${(share * 100).toFixed(2)}% of one core (budget 1%)`);
    } finally {
      await context.close();
    }
  });
});
