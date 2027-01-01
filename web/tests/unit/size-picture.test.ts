// SPDX-License-Identifier: MIT
// The picture under a size's slider (protocol 1.45, D543): where the screen and the box lie, as grace-view draws them
// (src/grace-view/size_picture.cpp), and that neither leaves the picture at any size a slider may give.
import { test } from "node:test";
import assert from "node:assert/strict";
import { sizeBox } from "../../src/model/size-box.ts";

test("at its default the screen is as high as the person beside it, and the box lies at the display's foot", () => {
  const screen = sizeBox("beside", 1);
  assert.deepEqual([screen.x, Math.round(screen.y * 10) / 10, screen.w, screen.h], [52, 52.8, 40, 40]);
  assert.deepEqual(sizeBox("box", 1), { x: 56, y: 78, w: 72, h: 22 });
});

test("twice the number is twice as large, and nothing leaves the picture or goes into the ground", () => {
  for (const what of ["beside", "box"] as const) {
    const own = sizeBox(what, 1);
    for (const share of [0.1, 0.5, 1, 1.5, 2, 2.5]) {
      const at = sizeBox(what, share);
      if (what === "beside" || share <= 2) {
        assert.ok(Math.abs(at.w - own.w * share) < 1e-9 && Math.abs(at.h - own.h * share) < 1e-9, `${what} ${share}`);
      }
      assert.ok(at.x >= 0 && at.y >= 0 && at.x + at.w <= 184 && at.y + at.h <= 106, `${what} ${share}`);
    }
  }
});
