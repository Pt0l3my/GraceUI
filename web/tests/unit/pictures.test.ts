// SPDX-License-Identifier: MIT
// A graph's pictures as the browser asks for them (D370, D377): the newest, each once, at most 512; four at a time; one
// that fails asked again twice, behind those not yet asked for, then let go.
import assert from "node:assert/strict";
import { afterEach, beforeEach, mock, test } from "node:test";
import { PICTURES_MAX, PICTURE_LOADS, PictureLoader, newestPictures } from "../../src/graph/pictures.ts";

/** Stands in for the browser's Image: it keeps what was asked for, and the test says how each ends. */
class FakeImage {
  static asked: FakeImage[] = [];
  onload: (() => void) | null = null;
  onerror: (() => void) | null = null;
  decoding = "";
  alt = "";
  private url = "";
  get src(): string { return this.url; }
  set src(url: string) {
    this.url = url;
    FakeImage.asked.push(this);
  }
}

const had = (globalThis as { Image?: unknown }).Image;
beforeEach(() => {
  FakeImage.asked = [];
  (globalThis as { Image?: unknown }).Image = FakeImage;
  mock.timers.enable({ apis: ["setTimeout"] });
});
afterEach(() => {
  mock.timers.reset();
  (globalThis as { Image?: unknown }).Image = had;
});
const keys = (): string[] => FakeImage.asked.map((i) => i.src.replace("/api/picture/demo/", ""));

test("the newest pictures by time, each once, 512 at most", () => {
  assert.deepEqual(newestPictures([{ t: 1, image: "a" }, { t: 9, image: "b" }, { t: 5 }, { t: 7, image: "a" }]), ["b", "a"]);
  const many = Array.from({ length: 4096 }, (_, i) => ({ t: i, image: `p${i}` }));
  const wanted = newestPictures(many);
  assert.equal(wanted.length, PICTURES_MAX);
  assert.equal(wanted[0], "p4095");
});

test("a picture that is not there never holds up those that are", () => {
  const loader = new PictureLoader("demo", () => {});
  loader.want(["gone1", "gone2", "gone3", "gone4", "here1", "here2"]);
  assert.equal(FakeImage.asked.length, PICTURE_LOADS);
  for (const image of FakeImage.asked.slice()) image.onerror?.();
  // At once, with no second waited: the two behind them.
  assert.deepEqual(keys().slice(4), ["here1", "here2"]);
  FakeImage.asked[4]!.onload?.();
  assert.notEqual(loader.get("here1"), null);
  assert.equal(loader.get("gone1"), null);
  // Asked again twice, a second apart, then let go for good.
  mock.timers.tick(1000);
  assert.deepEqual(keys().slice(6), ["gone1", "gone2", "gone3"]);  // here2 still holds the fourth place
  for (const image of FakeImage.asked.slice(6)) image.onerror?.();
  assert.deepEqual(keys().slice(9), ["gone4"]);
  FakeImage.asked[9]!.onerror?.();
  mock.timers.tick(1000);
  for (const image of FakeImage.asked.slice(10)) image.onerror?.();
  mock.timers.tick(5000);
  assert.equal(keys().filter((k) => k === "gone1").length, 3);
  loader.want(["gone1"]);
  assert.equal(keys().filter((k) => k === "gone1").length, 3);
  loader.stop();
});
