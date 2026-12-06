// SPDX-License-Identifier: MIT
// transport.ts: a showcase build's spaces (npm run build:showcase, D359): GraceUI's own space as the dev page has it,
// then one consumer's space folder, played by the fixture transport in the page, with no server behind it. Only a
// showcase build has this file; the release bundle has none of it (its scan looks for the mark below).
import showcaseSpace from "virtual:graceui-showcase";
import type { Json, SettingsDescription, SpacePages } from "../protocol.ts";
import type { FixtureSpaceData } from "../transport/fixture-space.ts";
import { FixtureTransport } from "../transport/fixture.ts";
import type { Transport } from "../transport/transport.ts";
import graceuiPages from "../../../fixtures/graceui/pages.json";
import graceuiSettings from "../../../fixtures/graceui/settings.json";
import graceuiTopics from "../../../fixtures/graceui/topics.json";

/** What the bundle scan looks for: present in a showcase build, never in a release. */
export const SHOWCASE_MARK = "graceui-showcase-build";

export function showcaseSpaces(): FixtureSpaceData[] {
  return [
    { pages: graceuiPages as unknown as SpacePages, settings: graceuiSettings as unknown as SettingsDescription,
      topics: graceuiTopics as unknown as { [topic: string]: Json } },
    showcaseSpace,
  ];
}

export function showcaseTransport(): Transport {
  document.documentElement.dataset.build = SHOWCASE_MARK;
  return new FixtureTransport(showcaseSpaces(), { latency: 60, graceui: __GRACEUI_BUNDLE__ });
}
