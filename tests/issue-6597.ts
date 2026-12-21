// Home thumbnails support modifier clicks, marquee selection and bulk actions.
import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { ControlCommand, waitForHome, withControlledSumatra } from "./control.ts";
import { IS_WIN } from "./host.ts";
import { EXE, makeBlankPdf, runStandalone, tmpPath, USE_NG } from "./util.ts";
import { findCanvas, pressKey, waitForFrame } from "./win-automation.ts";
import {
  clientToScreen,
  getCursorPos,
  MK_CONTROL,
  MK_LBUTTON,
  packCoords,
  sendMessage,
  setCursorPos,
  VK_ESCAPE,
  VK_LEFT,
  VK_RIGHT,
  WM_LBUTTONDOWN,
  WM_LBUTTONUP,
  WM_MOUSEMOVE,
} from "./winapi.ts";

function seedHome(dir: string, appdata: string) {
  const pdf = makeBlankPdf();
  const paths = [join(dir, "one", "a.pdf"), join(dir, "one", "b.pdf"), join(dir, "two", "c.pdf")];
  mkdirSync(join(dir, "one"));
  mkdirSync(join(dir, "two"));
  mkdirSync(appdata);
  for (const path of paths) writeFileSync(path, pdf, "latin1");
  const states = paths.map((path, i) => `[\nFilePath = ${path}\nOpenCount = ${paths.length - i}\n]`);
  writeFileSync(
    join(appdata, "SumatraPDF-settings.txt"),
    "UiLanguage = en\nCheckForUpdates = false\nRestoreSession = false\nRememberOpenedFiles = true\n" +
      "HomePageViewMode = thumbnails\nFilePicker = os\n" +
      `FileStates [\n${states.join("\n")}\n]\n`,
  );
  return paths[2]!;
}

type Pt = { x: number; y: number };

function center(rect: number[]): Pt {
  return { x: Math.floor(rect[0]! + rect[2]! / 2), y: Math.floor(rect[1]! + rect[3]! / 2) };
}

export async function testit(): Promise<void> {
  if (!IS_WIN && !USE_NG) return;
  const dir = mkdtempSync(tmpPath("issue-6597-"));
  const priorCursor = USE_NG ? null : getCursorPos();
  try {
    const appdata = join(dir, "appdata");
    const remaining = seedHome(dir, appdata);
    await withControlledSumatra(
      EXE,
      async (client, proc) => {
        const canvas = USE_NG ? 0 : findCanvas(await waitForFrame(proc.pid));
        if (!USE_NG && !canvas) throw new Error("issue-6597: no Home canvas");

        const input = async (kind: string, a: number, b: number, c: number, d: number) => {
          const [, raw] = await client.request(ControlCommand.TestInput, [kind, a, b, c, d]);
          if (!String(raw).startsWith("OK")) throw new Error(`issue-6597: ${kind} failed ${raw}`);
        };
        const key = async (vk: number) => {
          if (USE_NG) await input("key", vk, 0, 0, 0);
          else await pressKey(canvas, vk);
        };
        const ctrlClick = async (pt: Pt) => {
          if (USE_NG) {
            await input("click", pt.x, pt.y, 0, 1);
            return;
          }
          const lp = packCoords(pt.x, pt.y);
          sendMessage(canvas, WM_LBUTTONDOWN, MK_CONTROL | MK_LBUTTON, lp);
          sendMessage(canvas, WM_LBUTTONUP, MK_CONTROL, lp);
        };
        async function outlineAt(index: number) {
          const home = await waitForHome(
            client,
            (h) => h.entries === 3 && h.sel === index && h.outline[2]! > 0,
            `issue-6597: no outline for thumbnail ${index}`,
          );
          return home.outlineFull;
        }
        const waitSelected = (indices: string, dragging: boolean) =>
          waitForHome(
            client,
            (h) => {
              const m = /^marquee=-?\d+,-?\d+,(\d+),(\d+) selected=([0-9,]*)$/m.exec(h.raw);
              return !!m && m[3] === indices && (Number(m[1]) > 0 && Number(m[2]) > 0) === dragging;
            },
            `issue-6597: expected selection ${indices || "empty"}${dragging ? " during drag" : ""}`,
          );
        const runMenu = async (cmd: string) => {
          const [, raw] = await client.request(ControlCommand.TestContextMenuAt, [0, 0, cmd]);
          if (!String(raw).startsWith("OK")) throw new Error(`issue-6597: ${cmd} failed ${raw}`);
          return String(raw);
        };

        // Keep the actual pointer off the thumbnails during keyboard navigation.
        // On Classic a hover can legitimately select a different thumbnail.
        if (!USE_NG) {
          const layout = await waitForHome(client, (h) => h.entries === 3 && h.thumbsArea[1]! > 2,
            "issue-6597: Home thumbnail layout not ready");
          const point = clientToScreen(canvas, 2, 2);
          if (!setCursorPos(point.x, point.y)) throw new Error("issue-6597: could not park pointer above thumbnails");
          const cursor = getCursorPos();
          if (cursor.x !== point.x || cursor.y !== point.y) {
            throw new Error("issue-6597: pointer did not move above thumbnails");
          }
          console.log(`issue-6597: pointer parked above thumbnail area starting at y=${layout.thumbsArea[1]}`);
          const home = await waitForHome(client, (h) => h.entries === 3, "issue-6597: Home not ready");
          if (home.sel < 0) await key(VK_RIGHT);
        }
        const opened = await waitForHome(
          client,
          (h) => h.entries === 3 && h.sel >= 0 && h.outline[2]! > 0,
          "issue-6597: Home did not show three thumbnails",
        );
        for (let i = opened.sel; i > 0; i--) await key(VK_LEFT);
        const first = await outlineAt(0);
        await key(VK_RIGHT);
        const second = await outlineAt(1);
        if (!USE_NG) {
          await key(VK_LEFT);
          await outlineAt(0);
          await key(VK_RIGHT);
          await outlineAt(1);
        }
        await key(VK_RIGHT);
        const third = await outlineAt(2);
        await ctrlClick(center(first));
        await ctrlClick(center(second));
        await waitSelected("0,1,", false);
        await ctrlClick(center(second));
        await waitSelected("0,", false);
        await ctrlClick(center(second));
        await ctrlClick(center(third));
        await waitSelected("0,1,2,", false);
        const folders = await runMenu("CmdShowInFolder");
        if (folders !== "OK launchesBlocked=2") {
          throw new Error(`issue-6597: Show in Folder should open two directories for three files (${folders})`);
        }

        await key(VK_ESCAPE);
        const cleared = await waitSelected("", false);
        if (cleared.outline[2] !== 0) throw new Error("issue-6597: Escape left a selection outline");

        // On a two-column Home grid the third thumbnail wraps. In that case
        // start in the blank space to the right of the second thumbnail,
        // not at the midpoint between thumbnails on different rows.
        const firstCenter = center(first);
        const startY = firstCenter.y - 15;
        const secondRight = second[0]! + second[2]!;
        const [, areaY, , areaHeight] = cleared.thumbsArea;
        const areaRight = cleared.thumbsArea[0]! + cleared.thumbsArea[2]!;
        const thirdInDragBand = third[1]! < firstCenter.y + 15 && third[1]! + third[3]! > startY;
        const gapRight = thirdInDragBand ? third[0]! : areaRight;
        if (startY < areaY! || firstCenter.y + 15 >= areaY! + areaHeight! ||
            second[1]! >= firstCenter.y + 15 || second[1]! + second[3]! <= startY ||
            gapRight - secondRight < 4) {
          throw new Error(`issue-6597: no blank drag origin for first=${first} second=${second} third=${third} area=${cleared.thumbsArea}`);
        }
        const start = { x: Math.floor((secondRight + gapRight) / 2), y: startY };
        console.log(`issue-6597: marquee first=${first} second=${second} third=${third} start=${start.x},${start.y}`);
        const end = { x: center(first).x, y: center(first).y + 15 };
        if (USE_NG) {
          await input("down", start.x, start.y, 0, 0);
          await input("move", end.x, end.y, 1, 0);
        } else {
          sendMessage(canvas, WM_LBUTTONDOWN, MK_LBUTTON, packCoords(start.x, start.y));
          sendMessage(canvas, WM_MOUSEMOVE, MK_LBUTTON, packCoords(end.x, end.y));
        }
        await waitSelected("0,1,", true);
        if (USE_NG) await input("up", end.x, end.y, 0, 0);
        else sendMessage(canvas, WM_LBUTTONUP, 0, packCoords(end.x, end.y));
        await waitSelected("0,1,", false);

        await runMenu("CmdForgetSelectedDocument");
        await waitForHome(
          client,
          (h) => h.entries === 1 && h.path.toLowerCase() === remaining.toLowerCase(),
          "issue-6597: Remove from History did not remove exactly the selected files",
        );
      },
      ["-appdata", appdata, "-window-pos", "1060x720@20x20"],
    );
  } finally {
    if (priorCursor) setCursorPos(priorCursor.x, priorCursor.y);
    rmSync(dir, { recursive: true, force: true });
  }
}

if (import.meta.main) {
  await runStandalone(testit);
}
