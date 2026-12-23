// Real interactive Windows startup, not the debug-control path. No user's
// files are involved: each case uses a private synthetic -appdata directory.
import { strict as assert } from "node:assert";
import { constants, copyFileSync, existsSync, readFileSync, unlinkSync, writeFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { IS_WIN } from "./host.ts";
import { EXE, USE_NG, cmdId, pollUntil, runStandalone, writeAppdata } from "./util.ts";
import { FRAME_CLASS, killAndWait, sendCommand, waitForExit } from "./win-automation.ts";
import { enumWindows, enumChildWindows, getWindowPid, getWindowText, getWindowTextFull, getClassName,
  isWindowVisible, postMessage, waitForTopWindow } from "./winapi.ts";

const base = "UiLanguage = en\nCheckForUpdates = false\nRestoreSession = false\nSaveSessionInterval = 0\nReuseInstance = false\nCreateSettingsBackup = true\nShowTips = false\n";
const current = base + "ZoomIncrement = 15\n";
const snapshot = base + "ZoomIncrement = 20\n";
const BM_CLICK = 0x00f5;

function start(dir: string, exe = EXE) {
  return Bun.spawn([exe, "-appdata", dir], { stdout: "ignore", stderr: "ignore" });
}

function recoveryPath(dir: string) {
  return join(dir, "SumatraPDF-settings.txt.bak.recovery");
}

function settingsPath(dir: string) {
  return join(dir, "SumatraPDF-settings.txt");
}

function findButton(pid: number, labels: string[]): number {
  let button = 0;
  enumWindows((hwnd) => {
    if (getWindowPid(hwnd) !== pid || !isWindowVisible(hwnd) || getWindowText(hwnd) !== "Settings recovery") return true;
    enumChildWindows(hwnd, (child) => {
      if (getClassName(child) === "Button" && isWindowVisible(child) &&
          labels.includes(getWindowTextFull(child).replaceAll("&", "").trim())) {
        button = child;
        return false;
      }
      return true;
    });
    return !button;
  });
  return button;
}

async function click(proc: Bun.Subprocess, labels: string[]) {
  const button = await pollUntil(() => findButton(proc.pid!, labels), (h) => h !== 0,
    {error: "Missing settings recovery button: " + labels.join("/")});
  postMessage(button, BM_CLICK, 0, 0);
}

async function quit(proc: Bun.Subprocess) {
  const frame = await waitForTopWindow(proc.pid!, FRAME_CLASS);
  assert(frame, "Reader frame missing");
  sendCommand(frame, cmdId("CmdExit"));
  assert(await waitForExit(proc), "Reader did not quit");
  assert.equal(proc.exitCode, 0, "Ordinary reader exit must succeed");
}

export async function testit(): Promise<void> {
  if (!IS_WIN) {
    console.log("SKIP settings-recovery-dialog: Windows GUI test");
    return;
  }
  const dir = writeAppdata("settings-recovery-dialog", current);
  writeFileSync(recoveryPath(dir), snapshot);
  let proc = start(dir);
  try {
    await click(proc, ["Decide later"]);
    await pollUntil(() => findButton(proc.pid!, ["Decide later"]), (h) => h === 0);
    await quit(proc);
    assert.deepEqual(readFileSync(recoveryPath(dir)), Buffer.from(snapshot), "Later must preserve recovery");
  } finally { await killAndWait(proc); }

  // Another executable using the same profile should prevent restore,
  // even though the application's reuse identity includes the EXE path.
  const busyDir = writeAppdata("settings-recovery-busy", current);
  // Keep the renamed binary beside the tested one: debug/ASan builds may
  // resolve runtime DLLs next to the executable. Settings remain in busyDir.
  const peerExe = join(dirname(EXE), `SteadfastPDF-recovery-peer-${process.pid}.exe`);
  const peerLog = join(busyDir, "peer.log");
  copyFileSync(EXE, peerExe, constants.COPYFILE_EXCL);
  const peer = Bun.spawn([peerExe, "-for-testing", "-appdata", busyDir, "-log-to-file", peerLog],
    { stdout: "ignore", stderr: "ignore" });
  let second: Bun.Subprocess | undefined;
  try {
    const peerFrame = await waitForTopWindow(peer.pid!, FRAME_CLASS, 30000);
    assert(peerFrame, `Peer window missing (exit=${peer.exitCode}); ${existsSync(peerLog) ? readFileSync(peerLog, "utf8").slice(-5000) : "no application log"}`);
    writeFileSync(recoveryPath(busyDir), snapshot);
    second = start(busyDir);
    await click(second, ["Restore"]);
    await click(second, ["OK"]);
    assert.deepEqual(readFileSync(recoveryPath(busyDir)), Buffer.from(snapshot), "Busy profile must retain recovery");
    assert.notDeepEqual(readFileSync(settingsPath(busyDir)), Buffer.from(snapshot));
    await quit(second);
    await quit(peer);
  } finally {
    if (second) await killAndWait(second);
    await killAndWait(peer);
    unlinkSync(peerExe);
  }

  proc = start(busyDir);
  try {
    await click(proc, ["Restore"]);
    assert(await waitForExit(proc), "Restoration should close the reader");
    assert.equal(proc.exitCode, 0, "Recovery must close the reader successfully");
    assert.deepEqual(readFileSync(settingsPath(busyDir)), Buffer.from(snapshot), "Recovered bytes must be exact");
    assert(!existsSync(recoveryPath(busyDir)), "Verified restoration should resolve recovery");
    const backup = readFileSync(settingsPath(busyDir) + ".bak", "utf8");
    assert.match(backup, /ZoomIncrement = 15(?:\r?\n|$)/, "Pre-restore settings must remain in .bak");
  } finally { await killAndWait(proc); }

  const discardDir = writeAppdata("settings-recovery-discard", current);
  writeFileSync(recoveryPath(discardDir), snapshot);
  proc = start(discardDir);
  try {
    await click(proc, ["Discard recovery"]);
    await click(proc, USE_NG ? ["Cancel"] : ["No"]);
    await pollUntil(() => findButton(proc.pid!, USE_NG ? ["Cancel"] : ["No"]), (h) => h === 0);
    await quit(proc);
    assert.deepEqual(readFileSync(recoveryPath(discardDir)), Buffer.from(snapshot), "Cancel discard must preserve recovery");
  } finally { await killAndWait(proc); }

  proc = start(discardDir);
  try {
    await click(proc, ["Discard recovery"]);
    if (USE_NG) await pollUntil(() => findButton(proc.pid!, ["Cancel"]), (h) => h !== 0);
    await click(proc, USE_NG ? ["Discard recovery"] : ["Yes"]);
    await pollUntil(() => existsSync(recoveryPath(discardDir)), (exists) => !exists);
    await quit(proc);
    assert.match(readFileSync(settingsPath(discardDir), "utf8"), /ZoomIncrement = 15(?:\r?\n|$)/,
      "Discard must not replace the active settings");
  } finally { await killAndWait(proc); }
  console.log("settings-recovery-dialog: OK");
}

if (import.meta.main) await runStandalone(testit);
