// SPDX-License-Identifier: MIT
// A transcript's turns (D427): fixtures/transcript-cases.json, which grace-view's transcript_tests.cpp runs too.
import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import type { JsonObject } from "../../src/protocol.ts";
import { turnsOf } from "../../src/model/transcript.ts";
import { ROOT } from "../support/fixtures.ts";

const shared = JSON.parse(readFileSync(join(ROOT, "fixtures", "transcript-cases.json"), "utf8")) as
  { cases: { name: string; body: JsonObject; turns: unknown[] }[] };

for (const one of shared.cases) {
  test(`a transcript: ${one.name}`, () => assert.deepEqual(turnsOf(one.body), one.turns));
}
