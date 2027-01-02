import { strict as assert } from "node:assert";
import { copyFileSync, readFileSync, writeFileSync } from "node:fs";
import { basename, join } from "node:path";
import { ControlCommand } from "./control.ts";
import { migrate, tabPoint, waitFor, waitForDirty } from "./tab-drag-to-window.ts";
import { makePdf, ROOT, runStandalone, USE_NG, writeAppdata } from "./util.ts";
import { killAndWait, launchControlled, ngInput } from "./win-automation.ts";
import {
  clientToScreen,
  setCursorPos,
  MK_LBUTTON,
  packCoords,
  postMessage,
  raiseProcessWindows,
  setProcessDpiAware,
  WM_LBUTTONDOWN,
  WM_LBUTTONUP,
  WM_MOUSEMOVE,
} from "./winapi.ts";

async function check(vertical: boolean) {
  setProcessDpiAware();
  const dir = writeAppdata(vertical ? "tab-selection-vertical" : "tab-selection", `UseTabs = true\nVerticalTabs = ${vertical}\nOfflineMode = true\nCheckForUpdates = false`);
  const docs = ["a", "b", "c", "d", "e", "f"].map((n) => join(dir, n + ".pdf"));
  for (const doc of docs.slice(0, 4)) writeFileSync(doc, makePdf(2, 601, 0, 0), "latin1");
  for (const doc of docs.slice(4)) copyFileSync(join(ROOT, "ext", "a-zlib", "zlib.3.pdf"), doc);
  const originals = docs.slice(4).map((doc) => readFileSync(doc));
  const { proc, client, frame } = await launchControlled(["-appdata", dir, ...docs]);
  try {
    raiseProcessWindows(proc.pid!);
    await client.waitForRenderIdle();
    await client.setNotificationsEnabled(false);
    await waitFor(client, "win0: a.pdf b.pdf c.pdf d.pdf e.pdf f.pdf", "opened");
    const point = (name: string) => tabPoint(client, frame, name + ".pdf");
    async function click(name: string, mod = "") {
      const { hwnd, x, y } = await point(name);
      if (USE_NG) {
        await ngInput(client, ["click", x, y, 0, mod === "ctrl" ? 1 : mod === "shift" ? 2 : 0]);
      } else {
        const flags = mod === "ctrl" ? 8 : mod === "shift" ? 4 : 0;
        postMessage(hwnd, WM_LBUTTONDOWN, MK_LBUTTON | flags, packCoords(x, y));
        postMessage(hwnd, WM_LBUTTONUP, flags, packCoords(x, y));
      }
      await client.waitForRenderIdle();
    }
    await click("b");
    await click("d", "ctrl");
    const from = await point("d");
    const to = await point("a");
    // Keep Windows from delivering a real mouse-leave during the drag.
    const start = clientToScreen(from.hwnd, from.x, from.y);
    assert.equal(setCursorPos(start.x, start.y), true, "could not position the drag cursor");
    await Bun.sleep(100);
    postMessage(from.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, packCoords(from.x, from.y));
    postMessage(from.hwnd, WM_MOUSEMOVE, MK_LBUTTON, packCoords(from.x - (vertical ? 0 : 20), from.y - (vertical ? 20 : 0)));
    postMessage(from.hwnd, WM_MOUSEMOVE, MK_LBUTTON, packCoords(to.x, to.y));
    postMessage(from.hwnd, WM_LBUTTONUP, 0, packCoords(to.x, to.y));
    await waitFor(client, "win0: b.pdf d.pdf a.pdf c.pdf e.pdf f.pdf", "drag nonadjacent tabs");
    await click("b");
    await click("a", "shift");
    await click("d", "ctrl");
    const [code, msg] = await client.request(ControlCommand.TestInvokeCommand, ["CmdClose"]);
    assert.equal(code, 0, String(msg));
    await waitFor(client, "win0: d.pdf c.pdf e.pdf f.pdf", "close range except toggled member");
    await click("e");
    // Both marked tabs must keep their unsaved annotations when moved as a selection.
    await client.seedTextSelection(1);
    const [ec, em] = await client.request(ControlCommand.TestInvokeCommand, ["CmdCreateAnnotHighlight"]);
    assert.equal(ec, 0, String(em));
    await waitForDirty(client, "win0: d.pdf c.pdf e.pdf* f.pdf", "first unsaved highlight");
    await click("f");
    await client.seedTextSelection(1);
    const [fc, fm] = await client.request(ControlCommand.TestInvokeCommand, ["CmdCreateAnnotHighlight"]);
    assert.equal(fc, 0, String(fm));
    await waitForDirty(client, "win0: d.pdf c.pdf e.pdf* f.pdf*", "second unsaved highlight");
    // A plain click collapses the earlier range before selecting a disjoint member.
    await click("c");
    await click("e", "shift");
    await click("e");
    await click("f", "ctrl");
    const rows = await migrate(client, 0, -1, 0);
    const e = rows.find((r) => basename(r.path) === "e.pdf")!;
    await migrate(client, 0, e.tab, -1);
    await waitFor(client, "win0: d.pdf c.pdf | win1: e.pdf f.pdf", "move selection to a new window");
    await waitForDirty(client, "win0: d.pdf c.pdf | win1: e.pdf* f.pdf*", "both unsaved highlights moved");
    for (let i = 0; i < originals.length; i++) {
      assert.ok(readFileSync(docs[i + 4]!).equals(originals[i]!), "moving the selected tabs changed the original PDF");
    }
    console.log(`PASS: ${vertical ? "vertical" : "horizontal"} tabs: nonadjacent reorder, range close and two unsaved annotations migrated without changing the originals`);
  } finally {
    client.close();
    await killAndWait(proc);
  }
}

export async function testit(): Promise<void> {
  await check(false);
  await check(true);
}

if (import.meta.main) await runStandalone(testit);
