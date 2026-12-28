// Test for issue #2693: "Middle click scrolling is not smooth".
//
// Middle-click auto-scroll uses display-paced frames and carries fractional
// pixel movement. A cursor offset of 9 must keep the document moving; a
// second click must stop it, with no delayed movement.

import { mkdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { tmpPath, makeBlankPdf, USE_NG } from "./util";
import { canvasBox, findCanvas, launchControlled, killAndWait, ngInput } from "./win-automation";
import {
  getScrollPos,
  moveWindow,
  packCoords,
  postMessage,
  showWindow,
  sleep,
  SW_RESTORE,
  WM_MBUTTONDOWN,
  WM_MBUTTONUP,
  WM_MOUSEMOVE,
  MK_MBUTTON,
} from "./winapi";

const SETTINGS = [
  `DefaultDisplayMode = continuous`,
  `DefaultZoom = fit page`,
  `Scrollbars = windows`,
  `RestoreSession = false`,
  `ShowStartPage = false`,
  `CheckForUpdates = false`,
  ``,
].join("\n");

export async function testit(): Promise<void> {
  const pdf = tmpPath("issue-2693.pdf");
  writeFileSync(pdf, makeBlankPdf(12), "latin1");

  const appdata = tmpPath("issue-2693-appdata");
  rmSync(appdata, { recursive: true, force: true });
  mkdirSync(appdata, { recursive: true });
  writeFileSync(join(appdata, "SumatraPDF-settings.txt"), SETTINGS);

  // kill stale dev-build instances so reuse-instance can't forward our launch
  // to an old window (which would leave our process window-less)
  const { proc, client, frame } = await launchControlled(["-appdata", appdata, ...(USE_NG ? ["-log"] : []), pdf]);
  try {
    await client.waitForRenderIdle();
    showWindow(frame, SW_RESTORE);
    moveWindow(frame, 0, 0, 900, 750);
    await client.waitForRenderIdle();

    const canvas = findCanvas(frame);
    if (!canvas) {
      throw new Error("could not find the canvas window");
    }

    const box = await canvasBox(client, canvas);
    const cx = box.x + Math.floor(box.w / 2);
    const cy = box.y + Math.floor(box.h / 2);
    const click = async (x: number, y: number) => {
      if (USE_NG) {
        await ngInput(client, ["click", x, y, 2, 0]);
      } else {
        postMessage(canvas, WM_MBUTTONDOWN, MK_MBUTTON, packCoords(x, y));
        postMessage(canvas, WM_MBUTTONUP, 0, packCoords(x, y));
      }
    };
    const move = async (x: number, y: number) => {
      if (USE_NG) await ngInput(client, ["move", x, y, 0, 0]);
      else postMessage(canvas, WM_MOUSEMOVE, 0, packCoords(x, y));
    };

    await click(cx, cy);
    await sleep(50);
    await move(cx, cy + 50);
    await sleep(400);
    await move(cx, cy + 9);
    await sleep(200);
    const start = getScrollPos(canvas);
    await sleep(600);
    const end = getScrollPos(canvas);
    await click(cx, cy + 9);
    await sleep(150);
    const stopped = getScrollPos(canvas);
    await sleep(400);
    if (getScrollPos(canvas) !== stopped) {
      throw new Error("middle-click auto-scroll continued after stopping");
    }

    const moved = end - start;
    console.log(`  at cursor offset 9: scrolled ${moved}px in 0.6s (pos ${start} -> ${end})`);

    // The old integer code truncated the speed to zero.
    if (moved < 5) {
      throw new Error(
        `middle-click auto-scroll did not move at fractional speed (moved ${moved}px); ` +
          `with integer speed (the un-fixed behavior) it would be ~0`,
      );
    }
    if (USE_NG && !readFileSync(join(appdata, "sumatra-log.txt"), "utf8").includes("SmoothScroll: GPUI frame delivered")) {
      throw new Error("middle-click auto-scroll did not receive a GPUI display frame");
    }
    console.log(`PASS: fractional middle-click auto-scroll moved ${moved}px and stopped`);
    // Closing an active animation must not leave the frame callback alive.
    await click(cx, cy);
    await move(cx, cy + 50);
    await sleep(100);
    await client.quit();
    await proc.exited;
  } finally {
    client.close();
    await killAndWait(proc);
  }
}

if (import.meta.main) {
  const { runStandalone } = await import("./util");
  await runStandalone(testit);
}
