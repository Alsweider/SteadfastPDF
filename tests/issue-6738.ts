// Drag PDF bookmarks before, after and into other rows. A subtree moves in one undo step.
import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { ControlCommand } from "./control.ts";
import { makePdf } from "./pdf-bookmark-indent.ts";
import { pollUntil, runStandalone, USE_NG, writeAppdata } from "./util.ts";
import { killAndWait, launchControlled } from "./win-automation.ts";
import {
  canMoveCursor,
  clientToScreen,
  findChildWindow,
  getCursorPos,
  getForegroundWindow,
  MK_LBUTTON,
  packCoords,
  raiseProcessWindows,
  sendMessage,
  setCursorPos,
  setForegroundWindow,
  sleep,
  WM_LBUTTONDOWN,
  WM_LBUTTONUP,
  WM_MOUSEMOVE,
} from "./winapi.ts";

export async function testit(): Promise<void> {
  const dir = writeAppdata("issue-6738", "ShowToc = true\nRestoreSession = false");
  const pdf = join(dir, "bookmarks.pdf");
  writeFileSync(pdf, makePdf(), "latin1");
  const { proc, client, frame } = await launchControlled(["-appdata", dir, pdf]);
  const originalPointer = USE_NG ? null : getCursorPos();
  try {
    await client.waitForRenderIdle();
    const moveNativePointer = !USE_NG && canMoveCursor();
    if (!USE_NG) {
      raiseProcessWindows(proc.pid!);
      setForegroundWindow(frame);
      console.log(`issue-6738: foreground=${getForegroundWindow()} expected=${frame}, moveNativePointer=${moveNativePointer}`);
    }
    let tree = USE_NG ? 0 : findChildWindow(frame, "SysTreeView32");
    if (!USE_NG && !tree) throw new Error("no bookmarks tree");
    const initialTree = tree;
    const labelX = new Map<string, number>();
    let x = 55;
    let top = 0;
    async function rows(want: string) {
      return pollUntil(
        async () => {
          const dump = String((await client.request(ControlCommand.TestTocRows, USE_NG ? [] : ["geometry"]))[1]);
          if (USE_NG) {
            const origin = /origin=(-?\d+),(-?\d+)/.exec(dump);
            if (!origin || dump.includes("laidOutDx=0 ")) return [];
            x = Number(origin[1]) + 55;
            top = Number(origin[2]);
          } else {
            const handle = /diagnostic hwnd=(?:0x)?([\da-f]+)/i.exec(dump);
            if (!handle) throw new Error(`missing native bookmark geometry: ${dump}`);
            tree = Number.parseInt(handle[1]!, 16);
            labelX.clear();
            for (const m of dump.matchAll(/label x=(-?\d+) dx=(\d+) title=([A-D])/g)) {
              if (Number(m[2]) > 0) labelX.set(m[3]!, Number(m[1]) + Math.floor(Number(m[2]) / 2));
            }
          }
          return [...dump.matchAll(/row y=(\d+) dy=(\d+) title=([A-D])/g)].map((m) => ({
            y: Number(m[1]),
            dy: Number(m[2]),
            title: m[3],
          }));
        },
        (r) => r.map((row) => row.title).join("") === want,
        { error: (r) => `expected ${want}, got ${JSON.stringify(r)}` },
      );
    }
    async function drag(order: string, from: string, to: string, where: number) {
      const items = await rows(order);
      function rowY(title: string, fraction: number) {
        const row = items.find((r) => r.title === title)!;
        return top + row.y + Math.floor(row.dy * fraction);
      }
      const start = rowY(from, 0.5);
      const end = rowY(to, where);
      if (USE_NG) {
        await client.request(ControlCommand.TestInput, ["down", x, start, 0, 0]);
        await client.request(ControlCommand.TestInput, ["move", x, end, 1, 0]);
        await client.request(ControlCommand.TestInput, ["up", x, end, 0, 0]);
      } else {
        const startX = labelX.get(from), endX = labelX.get(to);
        if (startX === undefined || endX === undefined) throw new Error(`missing label coordinates for ${from} or ${to}`);
        console.log(`issue-6738: tree=${tree}, initially found=${initialTree}, ${from}(${startX},${start}) -> ${to}(${endX},${end})`);
        // SetCapture can cause Windows to deliver a real WM_MOUSEMOVE. Keep its
        // pointer coordinates aligned with the synthetic down/move/up so a
        // stationary click cannot accidentally become a drag in the test.
        async function alignPointer(px: number, py: number) {
          if (!moveNativePointer) return;
          const pos = clientToScreen(tree, px, py);
          if (!setCursorPos(pos.x, pos.y)) throw new Error("unable to align native bookmark pointer");
          await sleep(50);
          const actual = getCursorPos();
          if (actual.x !== pos.x || actual.y !== pos.y) throw new Error(`bookmark pointer ${JSON.stringify(actual)} != ${JSON.stringify(pos)}`);
        }
        await alignPointer(startX, start);
        sendMessage(tree, WM_LBUTTONDOWN, MK_LBUTTON, packCoords(startX, start));
        if (startX !== endX || start !== end) await alignPointer(endX, end);
        sendMessage(tree, WM_MOUSEMOVE, MK_LBUTTON, packCoords(endX, end));
        sendMessage(tree, WM_LBUTTONUP, 0, packCoords(endX, end));
      }
    }
    // A click still follows the destination. Dragging must leave that page in view.
    await drag("ABCD", "D", "D", 0.5);
    await pollUntil(
      () => client.chapterInfo(),
      (info) => info.page === 4,
      { error: (info) => `initial click on D did not navigate to page 4: ${JSON.stringify(info)}` },
    );
    await drag("ABCD", "C", "A", 0.5);
    await drag("ACBD", "A", "C", 0.5); // cannot move into own child
    await drag("ACBD", "A", "B", 0.9);
    await rows("BACD");
    if ((await client.chapterInfo()).page !== 4) throw new Error("drag navigated to a bookmark");
    await client.request(ControlCommand.TestInvokeCommand, ["CmdUndo"]);
    await rows("ACBD");
    await client.request(ControlCommand.TestInvokeCommand, ["CmdRedo"]);
    await drag("BACD", "D", "B", 0.1);
    await rows("DBAC");
    await client.request(ControlCommand.TestInvokeCommand, ["CmdUndo"]);
    await rows("BACD");
    await client.request(ControlCommand.TestInvokeCommand, ["CmdSaveAnnotations"]);
    await pollUntil(
      async () => String((await client.request(ControlCommand.TestGetToc, [pdf]))[1]),
      (s) => s.includes("B|page=2\nA|page=1\n  C|page=3\nD|page=4"),
      { error: (s) => `wrong saved outline: ${s}` },
    );
  } finally {
    client.close();
    await killAndWait(proc);
    if (originalPointer) setCursorPos(originalPointer.x, originalPointer.y);
  }
}

if (import.meta.main) await runStandalone(testit);
