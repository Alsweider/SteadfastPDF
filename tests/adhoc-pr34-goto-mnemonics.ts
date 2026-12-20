import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { dlopen, FFIType, ptr } from "bun:ffi";
import { cmdId, usePreparedTestExe, USE_NG, pollUntil } from "./util";
import { ControlCommand, type ControlClient } from "./control";
import { killAndWait, launchControlled, waitForContextMenu } from "./win-automation";
import { getMenuItemCount, getMenuItemId, getPopupMenuHandle, postMessage, sendMessage, WM_COMMAND } from "./winapi";

const out = resolve("verify-pr34");
mkdirSync(out, { recursive: true });
const dir = mkdtempSync(join(tmpdir(), "steadfast-goto-mnemonic-"));
const exe = process.env.SUMATRA_TEST_EXE;
if (!exe) throw Error("Missing packaged executable");
usePreparedTestExe(exe);
const pdf = resolve("docs/test/zlib.3.pdf");

async function page(client: ControlClient) {
  const res = await client.request(ControlCommand.TestCurrentTab, []);
  const found = /\bpage=(\d+)/.exec(String(res[1]));
  if (!found) throw Error("Unknown current page " + res[1]);
  return Number(found[1]);
}

async function ngKey(client: ControlClient, key: number, mod = 0, op = "key") {
  const [, message] = await client.request(ControlCommand.TestInput, [op, key, mod]);
  if (!String(message).startsWith("OK")) throw Error(String(message));
}

const { client, proc, frame } = await launchControlled(["-lang", "af", "-appdata", dir, pdf]);
try {
  await client.waitForRenderIdle();
  if (await page(client) !== 1) throw Error("Expected fresh PDF on page 1");
  if (USE_NG) {
    const [, dump] = await client.request(ControlCommand.TestMainMenu, []);
    const rows = String(dump).split("\n").map(line => line.split("\t"));
    writeFileSync(join(out, "menu.txt"), String(dump));
    const top = rows.filter(r => r[0] && !r[0].includes(".") && r[1] === "S");
    const idx = top.findIndex(r => /^Gaan Na$/i.test(r[5] ?? ""));
    if (idx < 0 || !rows.some(r => r[2]?.endsWith("GoToNextPage") && r[5] === "Volgende Bladsy")) throw Error("Localized Go To menu not found");
    await ngKey(client, 0x12, 4);
    await ngKey(client, 0x12, 0, "keyup");
    for (let i = 0; i < idx; i++) await ngKey(client, 0x27);
    await ngKey(client, 0x28);
    await ngKey(client, 0x4e);
  } else {
    sendMessage(frame, WM_COMMAND, cmdId("CmdToggleMenuBar"), 0);
    await Bun.sleep(350);
    postMessage(frame, WM_COMMAND, 50002, 0); // Go To is the third item in the shared menu bar.
    const popup = await waitForContextMenu(5000, proc.pid);
    if (!popup) throw Error("Classic Go To popup not found");
    const hmenu = getPopupMenuHandle(popup);
    const user32 = dlopen("user32.dll", { GetMenuStringW: { args: [FFIType.u64, FFIType.u32, FFIType.ptr, FFIType.i32, FFIType.u32], returns: FFIType.i32 } });
    try {
      const rows = [];
      for (let i = 0; i < getMenuItemCount(hmenu); i++) {
        const buf = new Uint16Array(512);
        const n = user32.symbols.GetMenuStringW(hmenu, i, ptr(buf), buf.length, 0x400);
        rows.push([getMenuItemId(hmenu, i), Buffer.from(buf.buffer, 0, n * 2).toString("utf16le")] as const);
      }
      writeFileSync(join(out, "menu.txt"), JSON.stringify(rows));
      if (!rows.some(([cmd, label]) => cmd === cmdId("CmdGoToNextPage") && label.split("\t")[0] === "Volge&nde Bladsy")) throw Error("Classic did not retain the N mnemonic");
    } finally { user32.close(); }
    postMessage(popup, 0x0102, 0x6e, 1); // WM_CHAR, mnemonic on the open native menu.
  }
  await pollUntil(() => page(client), n => n === 2, { timeoutMs: 5500, error: n => "N did not navigate to page 2; current page " + n });
  console.log("Go To / N switched the PDF from page 1 to 2");
} finally {
  client.close();
  await killAndWait(proc);
  rmSync(dir, { recursive: true, force: true, maxRetries: 3 });
}
