// Quitting right after Save in "Save Selection As Image" must not cut the image
// short: it is written on a thread, which the app used to leave behind.
//
// Run: bun tests/quit-during-save-selection-image.ts [--no-build]

import { existsSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { ControlCommand, withControlledSumatra } from "./control.ts";
import { IS_WIN } from "./host.ts";
import {
  cmdId,
  EXE,
  makeTextPdf,
  pollUntil,
  runStandalone,
  SLOW_BUILD_FACTOR,
  tmpPath,
  USE_NG,
  writeAppdata,
} from "./util.ts";
import { sendCommand, waitForFrame } from "./win-automation.ts";
import {
  enumWindows,
  findChildWindow,
  getClassName,
  getWindowPid,
  getWindowText,
  isWindowVisible,
  MK_LBUTTON,
  packCoords,
  postMessage,
  sendText,
  WM_LBUTTONDOWN,
  WM_LBUTTONUP,
  WM_MOUSEMOVE,
} from "./winapi.ts";

const NAME = "quit-during-save-selection-image";
const WORD = "selected";
// Page-space coordinates, not screen pixels: the latter can exceed the rendering
// limit at 9600 DPI when the runner has a smaller window or different scaling.
const RECT = "rect 64 72 72 30";
// big enough that writing the PNG outlasts the way out
const DPI = "9600";
const SETTINGS = ["UiLanguage = en", "RestoreSession = false", "CheckForUpdates = false"].join("\n");

function findDialog(pid: number): number {
  let found = 0;
  enumWindows((h) => {
    if (getWindowPid(h) === pid && isWindowVisible(h) && getWindowText(h) === "Save Selection As Image") {
      found = h;
    }
    return found === 0;
  });
  return found;
}

export async function testit(): Promise<void> {
  if (!IS_WIN || USE_NG) {
    console.log(`SKIP ${NAME}: drives the original app's dialog`);
    return;
  }
  const pdf = tmpPath(`${NAME}.pdf`);
  const png = tmpPath(`${NAME}-sel.png`);
  writeFileSync(pdf, makeTextPdf(WORD));
  rmSync(png, { force: true });

  const appdata = writeAppdata(NAME, SETTINGS);
  let reader: Bun.Subprocess | undefined;
  let stage = "starting the reader";
  const progress = (next: string) => {
    stage = next;
    console.log(`${NAME}: ${stage}`);
  };
  // Control requests and graceful shutdown can wait for a modal dialog.
  // Never report a killed process as a successful normal exit.
  const watchdog = setTimeout(() => {
    console.error(`${NAME}: timed out while ${stage}`);
    if (reader && reader.exitCode === null) {
      reader.kill();
    }
    process.exit(1);
  }, 120_000 * SLOW_BUILD_FACTOR);
  try {
    await withControlledSumatra(
      EXE,
      async (client, proc) => {
        reader = proc;
        progress("waiting for the main window");
        const frame = await waitForFrame(proc.pid!);
        progress("drawing the fixed page-space rectangle");
        const selection = await pollUntil(
          () => client.request(ControlCommand.TestDrawRectSelection, [RECT]),
          (res) => !String(res[1] ?? "").includes("NOTREADY"),
          { error: (res) => `${NAME}: no rectangular selection: ${res}` },
        );
        if (selection[0] !== 0 || selection[1] !== "OK") {
          throw new Error(`${NAME}: selection failed: ${selection}`);
        }
        progress("opening the Save Selection As Image dialog");
        sendCommand(frame, cmdId("CmdSaveSelectionAsImage"));
        const dlg = await pollUntil(
          () => findDialog(proc.pid!),
          (h) => h !== 0,
          { error: `${NAME}: the dialog did not open` },
        );
        progress("setting 9600 DPI");
        const dpiCombo = findChildWindow(dlg, "ComboBox");
        const dpiEdit = dpiCombo ? findChildWindow(dpiCombo, "Edit") : 0;
        if (!dpiEdit) {
          throw new Error(`${NAME}: no DPI edit field`);
        }
        sendText(dpiEdit, DPI);
        progress("finding the Save button");
        const save = (await client.virtTree(getClassName(dlg))).find((n) => n.text === "Save");
        if (!save || save.rect.dx <= 0 || save.rect.dy <= 0) {
          throw new Error(`${NAME}: no visible Save button`);
        }
        const r = save.rect;
        const lp = packCoords(r.x + Math.floor(r.dx / 2), r.y + Math.floor(r.dy / 2));
        progress("clicking Save and waiting for the dialog to close");
        // Do not block indefinitely in SendMessageW if rendering shows a warning
        // or the target window hangs. The queued click still drives the real UI.
        for (const [msg, param] of [[WM_MOUSEMOVE, 0], [WM_LBUTTONDOWN, MK_LBUTTON], [WM_LBUTTONUP, 0]] as const) {
          if (!postMessage(dlg, msg, param, lp)) {
            throw new Error(`${NAME}: could not post mouse message ${msg}`);
          }
        }
        await pollUntil(
          () => !isWindowVisible(dlg),
          (closed) => closed,
          { timeoutMs: 60_000 * SLOW_BUILD_FACTOR, error: `${NAME}: Save did not close the dialog` },
        );
        progress("requesting immediate normal exit");
      },
      ["-appdata", appdata, pdf],
    );
  } finally {
    clearTimeout(watchdog);
  }

  if (reader?.exitCode !== 0) {
    throw new Error(`${NAME}: reader did not exit normally`);
  }
  if (!existsSync(png)) {
    throw new Error(`${NAME}: no image was written`);
  }
  const data = readFileSync(png);
  if (data.length < 24 || data.subarray(-8, -4).toString("latin1") !== "IEND") {
    throw new Error(`${NAME}: the image is cut short (${data.length} bytes)`);
  }
  const width = data.readUInt32BE(16);
  const height = data.readUInt32BE(20);
  // Enforce a substantial image, not a silently unchanged 300-DPI default.
  if (width < 7000 || height < 2500) {
    throw new Error(`${NAME}: unexpectedly small image at 9600 DPI (${width}x${height})`);
  }
  console.log(`PASS: ${NAME}: ${width}x${height}, ${data.length} bytes`);
}

if (import.meta.main) {
  await runStandalone(testit);
}
