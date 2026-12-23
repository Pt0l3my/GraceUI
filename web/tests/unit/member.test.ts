// SPDX-License-Identifier: MIT
// Which member of a family a page draws, and what a tab shown with a topic counts as something (D429, D432):
// fixtures/member-cases.json, which grace-view's member_tests.cpp runs too.
import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { holdsSomething, memberTopic, namesMember } from "../../src/model/member.ts";
import type { Json, Naming, PageMaster } from "../../src/protocol.ts";
import { ROOT } from "../support/fixtures.ts";

const shared = JSON.parse(readFileSync(join(ROOT, "fixtures", "member-cases.json"), "utf8")) as {
  naming: { name: string; of: Naming | null; scoped: boolean; detail: string | null; by: Naming | null }[];
  members: { family: string; by: Naming; scope: string; key: string; topic: string }[];
  something: { value: Json; holds: boolean }[];
};

test("what names a family's member on a page, as grace-view reads it (D215, D254, D429)", () => {
  assert.ok(shared.naming.length >= 8);
  for (const one of shared.naming) {
    const topic = one.of !== null ? { id: "people", of: one.of } : { id: "people" };
    const master = one.detail !== null ? { master: { key: "id", detail: one.detail, label: "List" } as PageMaster } : {};
    assert.equal(namesMember(topic, { scoped: one.scoped, ...master }), one.by, one.name);
  }
});

test("the member's topic, as grace-view names it (D429)", () => {
  assert.ok(shared.members.length >= 8);
  for (const one of shared.members) {
    assert.equal(memberTopic(one.family, one.by, one.scope, one.key) ?? "", one.topic, JSON.stringify(one));
    assert.equal(memberTopic(one.family, one.by, one.scope || null, one.key || null) ?? "", one.topic);
  }
});

test("what a tab shown with a topic counts as something, as grace-view has it (D432)", () => {
  assert.ok(shared.something.length >= 8);
  for (const one of shared.something) {
    assert.equal(holdsSomething(one.value), one.holds, JSON.stringify(one.value));
  }
  assert.equal(holdsSomething(undefined), false);
});
