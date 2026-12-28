// Fit Width must never need a horizontal scrollbar. A page's pixel width rounds
// up, so a zoom that came out a hair too big made the page 1px wider than the
// window at some window widths.
//
// Run: bun tests/fit-width-no-hscroll.ts [--no-build]

import { mkdirSync, rmSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { ControlCommand, withControlledSumatra } from "./control.ts";
import { findCanvas, waitForFrame } from "./win-automation.ts";
import { assemblePdf, EXE, runStandalone, tmpPath, USE_NG } from "./util.ts";
import { getWindowLong, GWL_STYLE, setWindowPos } from "./winapi.ts";

const WS_HSCROLL = 0x00100000;
const WS_VSCROLL = 0x00200000;

export async function testit(): Promise<void> {
  if (process.platform !== "win32") return;
  const dir = tmpPath("fit-width-no-hscroll");
  rmSync(dir, { recursive: true, force: true });
  mkdirSync(dir, { recursive: true });
  const pdf = join(dir, "letter.pdf");
  const page = "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] >>";
  writeFileSync(
    pdf,
    assemblePdf(["<< /Type /Catalog /Pages 2 0 R >>", "<< /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 >>", page, page]),
    "latin1",
  );
  writeFileSync(join(dir, "SumatraPDF-settings.txt"), "RestoreSession = false\nScrollbars = windows\nCheckForUpdates = false\n");

  await withControlledSumatra(
    EXE,
    async (client, proc) => {
      const frame = await waitForFrame(proc.pid!);
      const canvas = findCanvas(frame);
      if (!canvas) {
        throw new Error("fit-width-no-hscroll: no canvas");
      }
      const bad: number[] = [];
      let sawVScroll = false;
      for (let dx = 700; dx < 860; dx++) {
        if (!setWindowPos(frame, 20, 20, dx, 600)) throw new Error("fit-width-no-hscroll: resize failed");
        await client.waitForRenderIdle();
        if (USE_NG) {
          const layout = String((await client.request(ControlCommand.TestLayout))[1]);
          const horizontal = /scrollH pos=(-?\d+) min=(-?\d+) max=(-?\d+) page=(\d+)/.exec(layout);
          const vertical = /scrollV pos=(-?\d+) min=(-?\d+) max=(-?\d+) page=(\d+)/.exec(layout);
          if (!horizontal || !vertical) throw new Error("fit-width-no-hscroll: missing layout ranges");
          const canScroll = (m: RegExpExecArray) => Number(m[3]) - Number(m[4]) + 1 > Number(m[2]);
          sawVScroll ||= canScroll(vertical);
          if (canScroll(horizontal)) bad.push(dx);
        } else {
          const style = getWindowLong(canvas, GWL_STYLE);
          sawVScroll ||= (style & WS_VSCROLL) !== 0;
          if (style & WS_HSCROLL) bad.push(dx);
        }
      }
      // Proves the document was laid out and the scroll range was read.
      if (!sawVScroll) {
        throw new Error("fit-width-no-hscroll: no vertical scrollbar at any width");
      }
      if (bad.length > 0) {
        throw new Error(`fit-width-no-hscroll: horizontal scrollbar at window widths ${bad.join(", ")}`);
      }
      console.log("PASS: Fit Width has no horizontal scrollbar at 160 widths");
    },
    ["-appdata", dir, "-view", "continuous", "-zoom", "fit width", pdf],
  );
}

if (import.meta.main) {
  await runStandalone(testit);
}
