// SPDX-License-Identifier: MIT
// The session's commands (§5.7, §6.6, §6.7; invariant 3): every edit one command of the shape grace-view sends, pending
// until its answer, the space's value unchanged until then; a refusal clears it, gives its reason in words and asks for
// focus on its row; a locked setting sends nothing; edits made while one is on its way coalesce; a secret is never held.
import { test } from "node:test";
import assert from "node:assert/strict";
import { effect } from "@preact/signals";
import { Session, refusalWords } from "../../src/model/session.ts";
import { FixtureTransport } from "../../src/transport/fixture.ts";
import type { Ended, Transport, TransportEvents } from "../../src/transport/transport.ts";
import { builtinSpaces } from "../support/fixtures.ts";

const tick = (ms = 10) => new Promise((resolve) => setTimeout(resolve, ms));

/** A transport that ends at once, as a connection that cannot be made. */
function ending(reason: Ended["reason"]): Transport {
  return {
    connect: (events: TransportEvents) => {
      setTimeout(() => events.ended({ reason } as Ended), 0);
      return Promise.resolve(false);
    },
    subscribe: () => 0,
    unsubscribe: () => {},
    command: () => Promise.resolve({ ok: false, error: "not_now" }),
    close: () => {},
  };
}

test("a lost connection is stale, and tried again after its delay", async () => {
  let made = 0;
  const session = new Session({ transport: () => (made++, ending("lost")), reconnectDelay: (n) => (n < 2 ? 5 : null) });
  await session.start();
  for (let i = 0; i < 200 && (made < 3 || session.connection.value !== "lost"); i++) await tick(10);  // a busy machine
  await tick(30);  // and none after them
  assert.equal(session.connection.value, "lost");
  assert.equal(made, 3, "the first try and two more");
  session.stop();
});

test("a refused sign-in loads the page again once; an old page is told to reload", async () => {
  let reloads = 0;
  const session = new Session({ transport: () => ending("unauthorised"), reload: () => reloads++ });
  await session.start();
  await tick(20);
  assert.equal(reloads, 1);
  assert.equal(session.connection.value, "ended");
  const old = new Session({ transport: () => ending("version") });
  await old.start();
  await tick(20);
  assert.equal(old.notice.value, "This page needs updating: reload it.");
});

/** A transport connected at once, whose end the test calls; `spaces` as a welcome names them. */
function connected(view = "browser") {
  let events: TransportEvents | null = null;
  const transport: Transport = {
    connect: (e: TransportEvents) => {
      events = e;
      e.welcome({ v: 1, t: "welcome", protocol: "1.39", graceui: "0.2.150", view, caps: [],
                  spaces: [] } as unknown as Parameters<TransportEvents["welcome"]>[0]);
      return Promise.resolve(true);
    },
    subscribe: () => 0,
    unsubscribe: () => {},
    command: () => Promise.resolve({ ok: false, error: "not_now" }),
    close: () => {},
  };
  return { transport, end: (reason: Ended["reason"]) => events?.ended({ reason } as Ended) };
}

test("a server that closed is waited for, its words kept; another at its address has the page loaded again, each " +
     "time (D404)", async () => {
  let reloads = 0;
  const first = connected();
  const answers: Transport[] = [first.transport, ending("lost"), ending("unauthorised")];
  const session = new Session({ transport: () => answers.shift()!, reload: () => reloads++, reconnectDelay: () => 15 });
  assert.equal(await session.start(), true);
  assert.equal(session.connection.value, "open");
  first.end("shutdown");
  assert.equal(session.connection.value, "lost");
  assert.deepEqual(session.ended.value, { reason: "shutdown" });
  await tick(20);
  assert.equal(session.connection.value, "lost");  // a try that fails changes nothing the player reads
  assert.deepEqual(session.ended.value, { reason: "shutdown" });
  for (let i = 0; i < 100 && reloads === 0; ++i) await tick(5);
  assert.equal(reloads, 1);
  // The same address served by the same session again: connected with no load.
  const same = connected();
  const back = connected();
  const lasting = new Session({ transport: (() => { const order = [same.transport, back.transport];
    return () => order.shift()!; })(), reload: () => reloads++, reconnectDelay: () => 5 });
  await lasting.start();
  same.end("lost");
  for (let i = 0; i < 100 && lasting.connection.value !== "open"; ++i) await tick(5);
  assert.equal(lasting.connection.value, "open");
  assert.equal(lasting.ended.value, null);
  assert.equal(reloads, 1);
  // Stopped by the page itself, nothing is tried again.
  lasting.stop();
  back.end("shutdown");
  assert.equal(lasting.connection.value, "ended");
});

test("a page signed out while connected stays so until the player loads it: every browser disconnected (D404)", () => {
  let reloads = 0;
  const here = connected();
  const session = new Session({ transport: () => here.transport, reload: () => reloads++ });
  void session.start();
  here.end("unauthorised");
  assert.equal(reloads, 0);
  assert.equal(session.notice.value, "This page was disconnected: load the page again to go on.");
  assert.equal(session.reloadable.value, true);
  // A paired device too: forgotten, the page it loads asks it to pair; disconnected with the rest, it stays out (D405).
  const paired = connected("device");
  const device = new Session({ transport: () => paired.transport, reload: () => reloads++ });
  void device.start();
  paired.end("unauthorised");
  assert.equal(reloads, 0);
  assert.equal(device.reloadable.value, true);
});

test("a mod's own refusal never loads the page, whatever code it answers with (D405)", async () => {
  const { session, transport } = await started();
  let reloads = 0;
  (session as unknown as { options: { reload: () => void } }).options.reload = () => reloads++;
  transport.command = () => Promise.resolve({ ok: false, error: "unauthorised" });
  session.set("demo", "lantern.keeper", "The south keeper");
  await tick(20);
  assert.equal(reloads, 0);
  assert.equal([...session.refusals.value.values()].length, 1);  // its words stand under the row
  session.stop();
});

test("the page a load goes back to: one shown with a setting, and one of a space that registers later (D405)", async () => {
  const had = Object.getOwnPropertyDescriptor(globalThis, "history");
  const history = { state: null as unknown, replaceState(state: unknown) {
    history.state = state;
  } };
  Object.defineProperty(globalThis, "history", { value: history, configurable: true });
  const place = (page: string) => {
    history.state = { "graceui.place": { space: "demo", page, tab: 0 } };
  };
  const spaces = builtinSpaces();
  try {
    // The workbench is shown with a setting: its space's pages come before its settings do.
    place("demo.workbench");
    const first = await started();
    assert.equal(first.session.route.value?.page, "demo.workbench");
    first.session.stop();
    // GraceUI's own pages alone at first; the demo space registers later, which has the page connect again.
    place("demo.keepers");
    const order = [new FixtureTransport(spaces.filter((s) => s.pages.space !== "demo")), new FixtureTransport(spaces)];
    const early = order[0]!;
    const late = new Session({ transport: () => order.shift()!, reconnectDelay: () => 5 });
    await late.start();
    await tick(20);
    assert.notEqual(late.route.value?.page, "demo.keepers");
    (early as unknown as { events: TransportEvents }).events.ended({ reason: "lost" });
    for (let i = 0; i < 100 && late.route.value?.page !== "demo.keepers"; ++i) await tick(5);
    assert.equal(late.route.value?.page, "demo.keepers");
    late.stop();
    // Gone somewhere by then, the player is left there.
    place("demo.keepers");
    const again = [new FixtureTransport(spaces.filter((s) => s.pages.space !== "demo")), new FixtureTransport(spaces)];
    const before = again[0]!;
    const moved = new Session({ transport: () => again.shift()!, reconnectDelay: () => 5 });
    await moved.start();
    await tick(20);
    moved.open("graceui", "graceui.about");
    (before as unknown as { events: TransportEvents }).events.ended({ reason: "lost" });
    await tick(60);
    assert.equal(moved.route.value?.page, "graceui.about");
    moved.stop();
  } finally {
    if (had) {
      Object.defineProperty(globalThis, "history", had);
    } else {
      delete (globalThis as { history?: unknown }).history;
    }
  }
});

test("a page that holds what the player typed is never loaded by itself: it says so and waits (D404)", async () => {
  let reloads = 0;
  let held = true;
  const first = connected();
  const order = [first.transport, ending("unauthorised")];
  const session = new Session({ transport: () => order.shift()!, reload: () => reloads++, holding: () => held,
                                reconnectDelay: () => 5 });
  await session.start();
  first.end("lost");
  for (let i = 0; i < 100 && session.notice.value === null; ++i) await tick(5);
  assert.match(session.notice.value ?? "", /^The menu is back\. Load the page to go on/);
  assert.equal(session.reloadable.value, true);
  assert.equal(reloads, 0);
  // An older page met by a newer protocol: its files are renewed if they had worked.
  held = false;
  const old = connected();
  const newer = [old.transport, ending("version")];
  const updated = new Session({ transport: () => newer.shift()!, reload: () => reloads++, reconnectDelay: () => 5 });
  await updated.start();
  old.end("shutdown");
  for (let i = 0; i < 100 && reloads === 0; ++i) await tick(5);
  assert.equal(reloads, 1);
});

async function started(latency = 0) {
  const transport = new FixtureTransport(builtinSpaces(), { latency });
  const session = new Session({ transport: () => transport, reconnectDelay: () => null });
  assert.equal(await session.start(), true);
  await tick(latency * 3 + 10);
  return { session, transport };
}

test("the view opens the first content space's first page; GraceUI's space sits at the foot", async () => {
  const { session } = await started();
  assert.deepEqual(session.route.value, { space: "demo", page: "demo.overview", tab: 0 });
  assert.deepEqual(session.contentSpaces().map((s) => s.info.id), ["demo"]);
  assert.equal(session.footSpace()?.info.id, "graceui");
  assert.equal(session.railSpace.value, "demo");
  session.open("graceui", "graceui.menu");
  assert.equal(session.railSpace.value, "demo");  // the foot's page keeps the content space's rail
});

test("settings.set and settings.reset: grace-view's shapes; pending until the answer, then the space's value", async () => {
  const { session, transport } = await started(20);
  session.set("demo", "lantern.gap_s", 3);
  assert.equal(session.stored("demo", "lantern.gap_s"), 2.5, "the space's value is unchanged until it answers");
  assert.equal(session.shown("demo", "lantern.gap_s"), 3);
  assert.equal(session.edit("demo", "lantern.gap_s")?.waiting, true);
  await tick(100);
  assert.equal(session.edit("demo", "lantern.gap_s"), undefined);
  assert.equal(session.stored("demo", "lantern.gap_s"), 3);
  session.reset("demo", "lantern.gap_s");
  await tick(100);
  assert.equal(session.stored("demo", "lantern.gap_s"), 2.5);
  assert.deepEqual(transport.sent, [
    { space: "demo", name: "settings.set", args: { key: "lantern.gap_s", value: 3 } },
    { space: "demo", name: "settings.reset", args: { scope: "key", target: "lantern.gap_s" } },
  ]);
});

test("a change stays shown until the space has it, whichever other setting's state comes first (D439)", async () => {
  // Answered after 40 ms and in the space's state after 80: the switch is turned between a slider's answer and its state,
  // so that a newer state without the switch's change stands when the switch is answered.
  const { session } = await started(40);
  const seen: unknown[] = [];
  const stop = effect(() => {
    const now = session.shown("demo", "lantern.enabled");
    if (now !== seen.at(-1)) {
      seen.push(now);
    }
  });
  const was = session.stored("demo", "lantern.enabled") === true;
  session.set("demo", "lantern.gap_s", 3);
  await tick(60);
  session.set("demo", "lantern.enabled", !was);
  await tick(200);
  assert.deepEqual(seen, [was, !was], "never back to its old state");
  assert.equal(session.stored("demo", "lantern.enabled"), !was);
  assert.equal(session.edit("demo", "lantern.enabled"), undefined);
  stop();
});

test("a refusal: the reason in words, the value as the space holds it, focus asked for the row", async () => {
  const { session } = await started();
  session.set("demo", "lantern.gap_s", 99);
  await tick(30);
  assert.equal(session.edit("demo", "lantern.gap_s"), undefined);
  assert.equal(session.refusal("demo", "lantern.gap_s"), "Choose a value from 0.5 s to 10.0 s.");
  assert.equal(session.shown("demo", "lantern.gap_s"), 2.5);
  assert.equal(session.focusRequest.value?.key, "lantern.gap_s");
  session.set("demo", "lantern.gap_s", 3);
  assert.equal(session.refusal("demo", "lantern.gap_s"), undefined, "a new edit clears the old reason");
});

test("a locked setting sends nothing (grace-view's set)", async () => {
  const { session, transport } = await started();
  session.set("demo", "lantern.festival", true);
  session.reset("demo", "lantern.festival");
  await tick(30);
  assert.deepEqual(transport.sent, []);
});

test("edits while one is on its way: the newest is sent once the first is answered", async () => {
  const { session, transport } = await started(20);
  session.set("demo", "lantern.wicks", 4);
  session.set("demo", "lantern.wicks", 5);
  session.set("demo", "lantern.wicks", 6);
  assert.equal(session.shown("demo", "lantern.wicks"), 6);
  assert.equal(transport.sent.length, 1);
  await tick(200);
  assert.deepEqual(transport.sent.map((c) => c.args.value), [4, 6]);
  assert.equal(session.stored("demo", "lantern.wicks"), 6);
  assert.equal(session.edit("demo", "lantern.wicks"), undefined);
});

test("a secret is sent once and never held: the row knows only Set", async () => {
  const { session, transport } = await started(20);
  session.set("demo", "lantern.oil_token", "Zq7-wick-tallow-99");
  assert.equal(session.shown("demo", "lantern.oil_token"), "set");
  assert.ok(!JSON.stringify([...session.edits.value.values()]).includes("Zq7-wick"));
  await tick(100);
  assert.equal(session.stored("demo", "lantern.oil_token"), "set");
  assert.ok(!JSON.stringify(session.space("demo")?.settings.value).includes("Zq7-wick"));
  assert.equal(transport.sent[0]?.args.value, "Zq7-wick-tallow-99", "the one command carries it to the space");
});

test("a setting's home: its tab opened and focus asked for its row; Page Up and Page Down in rail order", async () => {
  const { session } = await started();
  assert.deepEqual(session.openSetting("demo", "lantern.night_only"), { section: "rhythm", advanced: true });
  assert.deepEqual(session.route.value, { space: "demo", page: "demo.behaviour", tab: 1 });
  assert.equal(session.focusRequest.value?.key, "lantern.night_only");
  assert.equal(session.step(1), true);
  assert.equal(session.route.value?.page, "demo.keepers");
  assert.equal(session.step(1), true);
  assert.equal(session.route.value?.page, "demo.watch");
  assert.equal(session.step(1), true);
  assert.equal(session.route.value?.page, "demo.log");
  session.open("demo", "demo.handbook");
  assert.equal(session.step(1), true);
  assert.equal(session.route.value?.page, "demo.workbench");  // shown while the lantern is on (D258)
  assert.equal(session.step(1), true);
  assert.equal(session.route.value?.page, "demo.map");
  assert.equal(session.step(1), true);
  assert.equal(session.route.value?.page, "demo.year");  // the last in rail order (D361)
  assert.equal(session.step(1), false);
  assert.equal(session.open("demo", "demo.nowhere"), false);
});

test("a space's slow commands are known, so that their answer is waited for longer (D216)", async () => {
  const { session } = await started();
  assert.equal(session.slow("demo", "oil.order"), true);
  assert.equal(session.slow("demo", "lantern.trim"), false);
  assert.equal(session.slow("graceui", "oil.order"), false);
});

test("a header action sends its command as grace-view's: a destructive one with its confirmation", async () => {
  const { session, transport } = await started();
  const answer = await session.action("graceui", { id: "disconnect", label: "Disconnect every browser",
                                                   command: "dashboard.disconnect", tone: "destructive" });
  assert.deepEqual(answer, { ok: true });
  assert.deepEqual(transport.sent, [{ space: "graceui", name: "dashboard.disconnect", args: { confirm: true } }]);
  assert.deepEqual(await transport.command("graceui", "dashboard.disconnect", {}),
                   { ok: false, error: "confirm_required" }, "refused without it, as the server refuses it");
});

test("a topic is watched while shown, and its rows kept to the ring", async () => {
  const { session } = await started();
  const watched = session.watch("demo", "lantern.log");
  await tick(20);
  assert.equal(watched.data.value?.kind, "rows");
  assert.equal(watched.data.value?.kind === "rows" ? watched.data.value.rows.length : 0, 3);
  watched.release();
  watched.release();  // twice is harmless
});

test("a stream starts over at a gap, an empty batch past it clears it, and rows held are not shown twice (1.1)", async () => {
  const { session, transport } = await started();
  const watched = session.watch("demo", "lantern.log");
  await tick(20);
  const seqs = () => (watched.data.value?.kind === "rows" ? watched.data.value.rows.map((row) => row.seq) : []);
  const held = seqs();
  const next = watched.data.value?.kind === "rows" ? watched.data.value.next : 0;
  assert.ok(held.length > 0 && next > 0);
  const events = (transport as unknown as { events: TransportEvents }).events;
  const batch = (from: number, rows: number[]) =>
    events.rows({ v: 1, t: "rows", space: "demo", topic: "lantern.log", from_seq: from,
                  rows: rows.map((seq) => ({ seq, text: "A line." })), dropped: 0 });
  batch(next - 1, [next - 1, next]);  // its first row is held already
  assert.deepEqual(seqs(), [...held, next]);
  batch(next + 6, []);  // a gap, and nothing after it: the space cleared the stream
  assert.deepEqual(seqs(), []);
  batch(next + 6, [next + 6]);
  assert.deepEqual(seqs(), [next + 6]);
  watched.release();
});

test("a stream's replay that comes after newer rows starts it over, and loses none (D475)", async () => {
  const { session, transport } = await started();
  const watched = session.watch("demo", "lantern.log");
  await tick(20);
  const events = (transport as unknown as { events: TransportEvents }).events;
  const batch = (from: number, count: number) =>
    events.rows({ v: 1, t: "rows", space: "demo", topic: "lantern.log", from_seq: from,
                  rows: Array.from({ length: count }, (_, i) => ({ seq: from + i, text: "A line." })), dropped: 0 });
  batch(140, 0);
  batch(140, 1);  // a row of the watch the server still had, before the replay the page asked for anew
  batch(100, 16);
  batch(116, 16);
  batch(132, 9);  // the replay's last batch has the row that came first
  batch(141, 1);
  const seqs = watched.data.value?.kind === "rows" ? watched.data.value.rows.map((row) => row.seq) : [];
  assert.deepEqual(seqs, Array.from({ length: 42 }, (_, i) => 100 + i));
  watched.release();
});

test("a refusal's words are the space's own when it gives them (1.1), else the code's", () => {
  assert.equal(refusalWords({ ok: false, error: "not_now", detail: "Not now: the keeper is trimming the wick." }),
               "Not now: the keeper is trimming the wick.");
  assert.equal(refusalWords({ ok: false, error: "not_now" }), "Not possible right now.");
  assert.equal(refusalWords({ ok: false, error: "not_now", detail: "" }), "Not possible right now.");
});
