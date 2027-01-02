// A fast pass over a toolbar button should show nothing. Resting on it
// should put the tip outside the entire toolbar, even when its rows wrap.
import assert from "node:assert/strict";
import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { ControlCommand as C } from "./control.ts";
import { visibleTooltip, waitForTooltipRect } from "./issue-6827.ts";
import { cmdId, makeBlankPdf, runStandalone, USE_NG, writeAppdata } from "./util.ts";
import { findChildByClass, killAndWait, launchControlled } from "./win-automation.ts";
import * as w from "./winapi.ts";

const WM_SETCURSOR = 0x20;

async function check(dpi: number, bottom: boolean, rtl: boolean, overlay: boolean) {
  const dir = writeAppdata(
    "issue-6836",
    `UiLanguage = ${rtl ? "he" : "en"}
Toolbar = ${overlay ? "overlay" : "show"}
ToolbarPosition = ${bottom ? "bottom" : "top"}
RestoreSession = false
CheckForUpdates = false
OfflineMode = true`,
  );
  const file = join(dir, "test.pdf");
  writeFileSync(file, makeBlankPdf(3), "latin1");
  const { proc, client, frame } = await launchControlled(["-appdata", dir, "-window-pos", "980x680@60x60", file], {
    env: { ...process.env, SUMATRA_DPI_OVERRIDE: String(dpi) },
  });
  try {
    await client.waitForRenderIdle();
    assert.ok(w.moveWindow(frame, 30, 30, 920, 600), "resize test window");
    await w.sleep(250);
    await client.waitForRenderIdle();
    const bar = findChildByClass(frame, "SUMATRA_VIRT_TOOLBAR");
    assert.ok(bar);
    const tip = () => visibleTooltip(proc.pid);
    const rect = w.getWindowRect(bar);
    const raw = String((await client.request(C.TestToolbarButtons, []))[1]);
    const button = (cmd: string) => {
      const m = new RegExp(`^idx=\\d+ cmd=${cmdId(cmd)} hidden=0 rect=(\\d+),(\\d+),(\\d+),(\\d+)`, "m").exec(raw);
      assert.ok(m, cmd);
      return { x: rect.left + ((+m[1]! + +m[3]!) >> 1), top: rect.top + +m[2]!, bottom: rect.top + +m[4]! };
    };
    const back = button("CmdNavigateBack");
    const forward = button("CmdNavigateForward");
    if (dpi === 250) assert.ok(rect.bottom - rect.top > forward.bottom - forward.top, "expected wrapped rows");
    const enter = (x: number, y: number) => {
      assert.ok(w.setCursorPos(x, y), "point at toolbar button");
      assert.deepEqual(w.getCursorPos(), { x, y }, "cursor is on the requested button");
      w.sendMessage(bar, WM_SETCURSOR, bar, w.packCoords(1, w.WM_MOUSEMOVE));
    };
    const leave = () => {
      // The fixed point (240,450) can itself be inside a high-DPI bottom
      // toolbar. Step into the document, just beyond the *actual* bar,
      // remaining in the overlay reveal band so the next hover is testable.
      const bounds = w.getWindowRect(bar);
      const frameBounds = w.getWindowRect(frame);
      const point = {
        x: Math.floor((bounds.left + bounds.right) / 2),
        y: bottom ? bounds.top - 8 : bounds.bottom + 8,
      };
      assert.ok(point.y > frameBounds.top && point.y < frameBounds.bottom,
        `leave point outside the reader: ${JSON.stringify({ point, bounds, frameBounds })}`);
      assert.ok(w.setCursorPos(point.x, point.y), "point outside toolbar");
      assert.deepEqual(w.getCursorPos(), point, "cursor left toolbar");
      const hit = w.windowFromPoint(point.x, point.y);
      let h = hit;
      while (h && h !== bar && h !== frame) h = w.getParentWindow(h);
      assert.notEqual(h, bar, `leave point still hits toolbar: ${JSON.stringify({ point, bounds, hit })}`);
      w.sendMessage(bar, w.WM_MOUSELEAVE, 0, 0);
    };
    leave();
    enter(back.x, back.top + 2);
    await w.sleep(70);
    assert.equal(tip(), 0, "Back tip appeared immediately");
    enter(forward.x, forward.top + 2);
    await w.sleep(90);
    assert.equal(tip(), 0, "moving to Forward did not restart the delay");
    leave();
    await w.sleep(200);
    assert.equal(tip(), 0, "a tip appeared after leaving");

    const hover = async (y: number) => {
      enter(forward.x, y);
      const bubble = await waitForTooltipRect(proc.pid);
      const info = JSON.stringify({ dpi, bottom, rtl, overlay, rect, bubble });
      assert.ok(bottom ? bubble.bottom <= rect.top : bubble.top >= rect.bottom, info);
      assert.ok(bubble.left <= forward.x && forward.x < bubble.right, info);
      leave();
      return bubble;
    };
    assert.deepEqual(await hover(forward.top + 2), await hover(forward.bottom - 2));
    console.log("PASS issue-6836: Classic", { dpi, bottom, rtl, overlay, rect });
  } finally {
    client.close();
    await killAndWait(proc);
  }
}

export async function testit(): Promise<void> {
  if (USE_NG || !w.hasInteractiveDesktop()) {
    console.log("SKIP issue-6836: native Classic toolbar geometry needs an interactive desktop");
    return;
  }
  w.setProcessDpiAware();
  const old = w.getCursorPos();
  try {
    await check(100, false, false, false);
    await check(250, false, true, false);
    await check(250, true, false, true);
  } finally {
    w.setCursorPos(old.x, old.y);
  }
}

if (import.meta.main) await runStandalone(testit);
