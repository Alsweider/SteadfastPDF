// #6694: with Scrollbars other than windows and a document open at start, the
// Home tab's search box stayed where it was created, at the canvas's 0,0. Its
// cue text showed clipped in the corner and the drawn box was empty. The edit
// was placed while hidden, and the layout skips hidden children.
//
// Run: bun tests/issue-6694.ts [--no-build]

import { mkdirSync, rmSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { makeBlankPdf, pollUntil, runStandalone, tmpPath } from "./util.ts";
import { findCanvas, killAndWait, launchControlled } from "./win-automation.ts";
import { enumChildWindows, getClassName, getWindowLong, getWindowRect, GWL_STYLE, isWindowVisible } from "./winapi.ts";

const WS_VSCROLL = 0x00200000;

type Box = { x: number; y: number; dx: number; dy: number };

// the visible Edit children of the canvas, relative to it
function canvasEdits(canvas: number): Box[] {
  const cr = getWindowRect(canvas);
  const res: Box[] = [];
  enumChildWindows(canvas, (h) => {
    if (getClassName(h) === "Edit" && isWindowVisible(h)) {
      const r = getWindowRect(h);
      res.push({ x: r.left - cr.left, y: r.top - cr.top, dx: r.right - r.left, dy: r.bottom - r.top });
    }
    return true;
  });
  return res;
}

async function check(mode: string): Promise<void> {
  const appdata = tmpPath(`issue-6694-${mode}`);
  rmSync(appdata, { recursive: true, force: true });
  mkdirSync(appdata, { recursive: true });
  writeFileSync(
    join(appdata, "SumatraPDF-settings.txt"),
    [`Scrollbars = ${mode}`, `DefaultZoom = 400`, `CheckForUpdates = false`, ``].join("\n"),
  );
  const pdf = join(appdata, "issue-6694.pdf");
  writeFileSync(pdf, makeBlankPdf(2), "latin1");

  const { proc, client, frame } = await launchControlled(["-appdata", appdata, pdf]);
  try {
    await client.waitForRenderIdle();
    const canvas = findCanvas(frame);
    if (!canvas) {
      throw new Error("issue-6694: SteadfastPDF Classic canvas not found");
    }
    // A zoomed document needs a scrollbar. Windows uses a native bar; smart
    // uses an overlay. A smart case silently falling back to windows must fail.
    const nativeExpected = mode === "windows";
    await pollUntil(
      () => (getWindowLong(canvas, GWL_STYLE) & WS_VSCROLL) !== 0,
      (nativeBar) => nativeBar === nativeExpected,
      { error: (actual) => `issue-6694 (${mode}): native vertical scrollbar=${actual}, expected ${nativeExpected}` },
    );
    console.log(`issue-6694 (${mode}): native vertical scrollbar=${nativeExpected}`);
    await client.selectTab(0);
    await client.waitForHomePainted();
    const edits = canvasEdits(canvas);
    if (edits.length !== 1) {
      throw new Error(`issue-6694 (${mode}): expected 1 visible search edit, got ${JSON.stringify(edits)}`);
    }
    const e = edits[0];
    // placed in the header's search box: away from the corner and wider than
    // the edit's 57px default size
    if (e.x < 50 || e.y <= 0 || e.dx < 100) {
      throw new Error(`issue-6694 (${mode}): search edit not placed in its box: ${JSON.stringify(e)}`);
    }
    console.log(`issue-6694 (${mode}): search edit at ${e.x},${e.y} ${e.dx}x${e.dy}`);
  } finally {
    client.close();
    await killAndWait(proc);
  }
}

export async function testit(): Promise<void> {
  await check("smart");
  await check("windows");
}

if (import.meta.main) {
  await runStandalone(testit);
}
