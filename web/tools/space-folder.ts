// SPDX-License-Identifier: MIT
// space-folder.ts: a space folder as check:space and build:showcase take it (D265, D359): pages.json and settings.json,
// and optionally topics.json and paged.json, as grace-dev takes them.
import { existsSync, readFileSync } from "node:fs";
import { join } from "node:path";
import type { SettingsDescription, SpacePages } from "../src/protocol.ts";
import type { FixtureSpaceData, PagedFixture } from "../src/transport/fixture-space.ts";

function readJson(folder: string, name: string, needed: boolean): unknown {
  const file = join(folder, name);
  if (!existsSync(file)) {
    if (needed) {
      throw new Error(`the space folder has no ${name}`);
    }
    return undefined;
  }
  try {
    return JSON.parse(readFileSync(file, "utf8")) as unknown;
  } catch (error) {
    throw new Error(`${name} is not JSON: ${(error as Error).message}`);
  }
}

export function load(folder: string): FixtureSpaceData {
  const data: FixtureSpaceData = {
    pages: readJson(folder, "pages.json", true) as SpacePages,
    settings: readJson(folder, "settings.json", true) as SettingsDescription,
  };
  const topics = readJson(folder, "topics.json", false);
  if (topics !== undefined) {
    data.topics = topics as FixtureSpaceData["topics"];
  }
  const paged = readJson(folder, "paged.json", false);
  if (paged !== undefined) {
    data.paged = paged as { [command: string]: PagedFixture };
  }
  return data;
}
