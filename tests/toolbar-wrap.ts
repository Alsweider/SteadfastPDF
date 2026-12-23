// The toolbar wraps its buttons onto a second row when the window is too
// narrow for one, instead of cutting off the buttons on the right. The Edit
// PDF row goes below the wrapped rows.
//
// Run: bun tests/toolbar-wrap.ts [--no-build]

import { join } from "node:path";
import { type ControlClient, ControlCommand } from "./control.ts";
import { ROOT, runStandalone, tmpPath, USE_NG } from "./util.ts";
import { killAndWait, launchControlled } from "./win-automation.ts";
import { captureWindowToPng, findChildWindow, getWindowRect, getWorkArea, sleep } from "./winapi.ts";

// wide enough for one row, and too narrow for it
const kMaxWideDx = 1400;
const kNarrowDx = 420;

async function toolbarDy(client: ControlClient): Promise<number> {
  const raw = String((await client.request(ControlCommand.TestLayout, []))[1] ?? "");
  const m = /item name=toolbar visible=1 rect=-?\d+,-?\d+,\d+,(\d+)/.exec(raw);
  if (!m) {
    throw new Error(`toolbar-wrap: no toolbar in the layout: ${raw}`);
  }
  return +m[1]!;
}

// toolbar height with and without the Edit PDF row
async function measure(dx: number, png: string): Promise<{ dy: number; editDy: number }> {
  const pdf = join(ROOT, "ext", "a-zlib", "zlib.3.pdf");
  const work = getWorkArea();
  const margin = 16;
  const height = Math.min(700, work.bottom - work.top - 2 * margin);
  const position = `${dx}x${height}@${work.left + margin}x${work.top + margin}`;
  const { proc, client, frame } = await launchControlled(["-window-pos", position, pdf]);
  try {
    await client.waitForRenderIdle();
    await sleep(200);
    const rect = getWindowRect(frame);
    const actualDx = rect.right - rect.left;
    if (Math.abs(actualDx - dx) > 24) {
      throw new Error(`toolbar-wrap: requested a ${dx}px frame, got ${actualDx}px`);
    }
    const dy = await toolbarDy(client);
    if (USE_NG) {
      // The laid-out buttons must stay inside the toolbar, including its last wrapped row.
      const layout = await client.layout();
      const bounds = layout.items.toolbar.rect;
      const raw = String((await client.request(ControlCommand.TestToolbarButtons, []))[1] ?? "");
      const visible = [...raw.matchAll(/^idx=\d+ cmd=(\d+) hidden=0 rect=(-?\d+),(-?\d+),(-?\d+),(-?\d+)/gm)]
        .filter((m) => Number(m[1]) !== 0);
      if (visible.length < 5) throw new Error(`toolbar-wrap: too few visible buttons: ${raw}`);
      for (const m of visible) {
        const x = Number(m[2]), y = Number(m[3]), x2 = Number(m[4]), y2 = Number(m[5]);
        if (x2 <= x || y2 <= y || x < bounds.x - 2 || x2 > bounds.x + bounds.dx + 2 ||
            y < bounds.y - 2 || y2 > bounds.y + bounds.dy + 2) {
          throw new Error(`toolbar-wrap: button ${m[1]} outside toolbar ${JSON.stringify(bounds)}: ${m[0]}`);
        }
      }
    }
    const hwnd = findChildWindow(frame, "SUMATRA_VIRT_TOOLBAR");
    if (hwnd) {
      captureWindowToPng(hwnd, tmpPath(png));
    }
    await client.request(ControlCommand.TestInvokeCommand, ["CmdToggleEditPDF"]);
    await client.waitForRenderIdle();
    await sleep(200);
    const editDy = await toolbarDy(client);
    return { dy, editDy };
  } finally {
    client.close();
    await killAndWait(proc);
  }
}

export async function testit(): Promise<void> {
  const work = getWorkArea();
  const wideDx = Math.min(kMaxWideDx, work.right - work.left - 32);
  const wide = await measure(wideDx, "toolbar-wrap-wide.png");
  const narrow = await measure(kNarrowDx, "toolbar-wrap-narrow.png");
  console.log(`  toolbar height: ${JSON.stringify(wide)} at ${wideDx}px, ${JSON.stringify(narrow)} at ${kNarrowDx}px`);
  const row = wide.dy;
  if (narrow.dy < row * 2) {
    throw new Error(`toolbar-wrap: a narrow window should wrap the toolbar onto more rows (${row} -> ${narrow.dy})`);
  }
  if (wide.editDy !== row * 2 || narrow.editDy !== narrow.dy + row) {
    throw new Error(
      `toolbar-wrap: the Edit PDF row should add one row: wide ${JSON.stringify(wide)}, narrow ${JSON.stringify(narrow)}`,
    );
  }
}

if (import.meta.main) {
  await runStandalone(testit);
}
