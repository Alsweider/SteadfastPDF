// A damaged but readable settings file must not destroy the previous backup.
// The original parser and ordinary save behavior remain tolerant.
import { strict as assert } from "node:assert";
import { dlopen, FFIType, ptr } from "bun:ffi";
import { existsSync, mkdirSync, readFileSync, rmdirSync, unlinkSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { IS_WIN } from "./host.ts";
import { cmdId, makeBlankPdf, pollUntil, runStandalone, USE_NG, writeAppdata } from "./util.ts";
import { killAndWait, launchControlled, pressKey, sendCommand, waitForExit } from "./win-automation.ts";

import { enumWindows, enumChildWindows, getWindowPid, getWindowText, getWindowTextFull, getClassName,
  isWindowVisible, postMessage, sleep } from "./winapi.ts";

const base = "UiLanguage = en\nCheckForUpdates = false\nRestoreSession = false\nSaveSessionInterval = 0\n";
const goodInput = base + "CreateSettingsBackup = true\nNoteForTest = example [a]\n";
const damagedInput = base + "CreateSettingsBackup = true\nFileStates [\n  [\n    FilePath = truncated.pdf\n";

async function openAndSave(dir: string, pdf: string) {
  const { proc, client, frame } = await launchControlled(["-appdata", dir, pdf], { saveSettings: true });
  try {
    await client.waitForRenderIdle();
    sendCommand(frame, cmdId("CmdExit"));
    assert(await waitForExit(proc), "Reader did not exit after saving settings");
    assert.equal(proc.exitCode, 0);
  } finally {
    client.close();
    await killAndWait(proc);
  }
}

// Hold the actual byte-range lock from a different process (the Bun test
// host), without suspending a reader or touching any user's profile.
function holdSaveLock(path: string): () => void {
  const kernel = dlopen("kernel32.dll", {
    CreateFileW: { args: [FFIType.ptr, FFIType.u32, FFIType.u32, FFIType.ptr, FFIType.u32, FFIType.u32, FFIType.u64], returns: FFIType.u64 },
    LockFileEx: { args: [FFIType.u64, FFIType.u32, FFIType.u32, FFIType.u32, FFIType.u32, FFIType.ptr], returns: FFIType.bool },
    UnlockFileEx: { args: [FFIType.u64, FFIType.u32, FFIType.u32, FFIType.u32, FFIType.ptr], returns: FFIType.bool },
    CloseHandle: { args: [FFIType.u64], returns: FFIType.bool },
  });
  const w = Buffer.from(path + "\0", "utf16le");
  const h = kernel.symbols.CreateFileW(ptr(w), 0xc0000000, 3, null, 4, 0x80, 0n);
  if (h === 0xffffffffffffffffn || h === -1n) {
    kernel.close();
    throw new Error("could not open synthetic save lock");
  }
  const ov = new Uint8Array(32);
  if (!kernel.symbols.LockFileEx(h, 3, 0, 1, 0, ptr(ov))) {
    kernel.symbols.CloseHandle(h);
    kernel.close();
    throw new Error("could not acquire synthetic save lock");
  }
  let held = true;
  return () => {
    if (!held) return;
    held = false;
    const unlocked = kernel.symbols.UnlockFileEx(h, 0, 1, 0, ptr(ov));
    const closed = kernel.symbols.CloseHandle(h);
    assert(unlocked && closed, "could not release synthetic save lock");
    kernel.close();
  };
}

async function testContendedSave(pdf: string, lastGood: Buffer) {
  const dir = writeAppdata("settings-backup-contended", "");
  const path = join(dir, "SumatraPDF-settings.txt");
  const log = join(dir, "reader.log");
  unlinkSync(path);
  writeFileSync(path + ".bak", lastGood);
  let release = holdSaveLock(path + ".save.lock");
  let app: Awaited<ReturnType<typeof launchControlled>> | undefined;
  try {
    // The old blocking implementation could never connect to the control
    // pipe while this lock is held. The new reader must remain usable.
    app = await launchControlled(["-appdata", dir, "-log-to-file", log, pdf], { saveSettings: true });
    await app.client.waitForRenderIdle();
    assert(!existsSync(path), "reader wrote settings without owning the lock");
    assert.deepEqual(readFileSync(path + ".bak"), lastGood);
    release();
    // No periodic session-save interval can elapse this quickly: the
    // missing primary must be restored by a delayed retry, not on quit.
    await pollUntil(() => existsSync(path), exists => exists, { timeoutMs: 10000, error: "deferred save never retried" });
    assert.deepEqual(readFileSync(path + ".bak.recovery"), lastGood);
    console.log("PASS: held settings lock did not block startup; save retried after release");

    // Keep the lock held on explicit Exit. Confirm the reader asks rather
    // than freezing or silently discarding the latest settings.
    release = await pollUntil(() => {
      try { return holdSaveLock(path + ".save.lock"); } catch { return undefined; }
    }, fn => !!fn, { timeoutMs: 3000, error: "reader did not release its write lock" }) as () => void;
    const start = existsSync(log) ? readFileSync(log, "utf8").length : 0;
    sendCommand(app.frame, cmdId("CmdExit"));
    if (USE_NG) {
      const currentLog = () => readFileSync(log, "utf8").slice(start);
      await pollUntil(currentLog, text => text.includes("MsgBox: 'Exit Application'") && text.includes("Couldn't save"),
        { timeoutMs: 8000, error: "no NG settings-save exit confirmation" });
      await sleep(350);
      await pressKey(app.frame, 0x4e); // explicitly answer No
      await pollUntil(currentLog, text => text.includes("MsgBox: result 7"),
        { timeoutMs: 8000, error: "exit confirmation did not record No" });
    } else {
      const pid = app.proc.pid!;
      const noButton = () => {
        let found = 0;
        enumWindows(hwnd => {
          if (getWindowPid(hwnd) !== pid || !isWindowVisible(hwnd) || getWindowText(hwnd) !== "Exit Application") return true;
          enumChildWindows(hwnd, child => {
            if (getClassName(child) === "Button" && getWindowTextFull(child).replaceAll("&", "").trim() === "No") {
              found = child;
              return false;
            }
            return true;
          });
          return !found;
        });
        return found;
      };
      const no = await pollUntil(noButton, h => h !== 0, { timeoutMs: 8000, error: "no Classic settings-save exit confirmation" });
      postMessage(no, 0x00f5, 0, 0); // BM_CLICK
      await pollUntil(noButton, h => h === 0, { timeoutMs: 8000, error: "exit confirmation did not close" });
    }
    assert.equal(app.proc.exitCode, null, "rejecting exit must keep the reader open");
    release();
    sendCommand(app.frame, cmdId("CmdExit"));
    assert(await waitForExit(app.proc), "reader should exit normally after the lock is released");
    assert.equal(app.proc.exitCode, 0);
    assert.deepEqual(readFileSync(path + ".bak.recovery"), lastGood);
    console.log("PASS: contended quit required confirmation; cancellation and subsequent quit succeeded");
  } finally {
    release();
    if (app) {
      app.client.close();
      await killAndWait(app.proc);
    }
  }
}

export async function testit(): Promise<void> {
  if (!IS_WIN) {
    console.log("SKIP settings-backup-recovery: Windows GUI test");
    return;
  }
  const dir = writeAppdata("settings-backup-recovery", goodInput);
  const settings = join(dir, "SumatraPDF-settings.txt");
  const backup = settings + ".bak";
  const recovery = backup + ".recovery";
  const pdfA = join(dir, "one.pdf");
  const pdfB = join(dir, "two.pdf");
  writeFileSync(pdfA, makeBlankPdf(), "latin1");
  writeFileSync(pdfB, makeBlankPdf(), "latin1");

  // A normal save, including a literal bracket in a value, must not create recovery data.
  await openAndSave(dir, pdfA);
  const valid = readFileSync(settings);
  assert(valid.length > 1000, "Expected complete generated settings");
  assert(existsSync(backup), "Normal save did not create its usual backup");
  assert(!existsSync(recovery), "Valid initial settings unexpectedly triggered recovery");
  writeFileSync(backup, valid);
  writeFileSync(settings, damagedInput);

  // The incomplete input is tolerated but cannot displace the good backup.
  await openAndSave(dir, pdfA);
  assert.deepEqual(readFileSync(recovery), valid, "Recovery must be the exact original backup");
  assert.notDeepEqual(readFileSync(backup), Buffer.from(damagedInput));
  assert(readFileSync(settings).length > 1000, "Normal settings save must still work");

  // Another launch and save must not overwrite recovery, even though .bak rotates.
  await openAndSave(dir, pdfB);
  assert.deepEqual(readFileSync(recovery), valid);

  // A second damaged file must never clobber the recovery file.
  const newer = readFileSync(settings);
  writeFileSync(backup, newer);
  writeFileSync(settings, damagedInput);
  await openAndSave(dir, pdfB);
  assert.deepEqual(readFileSync(recovery), valid);

  // A missing primary is not necessarily a new profile. Nor is a file
  // containing only comments usable as a backup. Preserve the last good
  // copy before creating fresh settings, even across a second launch.
  const offlineBackup = Buffer.from(base + "OfflineMode = true\nZoomIncrement = 37\n");
  for (const kind of ["missing", "comments", "empty"]) {
    const lostDir = writeAppdata("settings-backup-" + kind, "# No settings remain\n");
    const lostSettings = join(lostDir, "SumatraPDF-settings.txt");
    if (kind === "missing") unlinkSync(lostSettings);
    if (kind === "empty") writeFileSync(lostSettings, "");
    writeFileSync(lostSettings + ".bak", offlineBackup);
    await openAndSave(lostDir, pdfA);
    assert.deepEqual(readFileSync(lostSettings + ".bak.recovery"), offlineBackup,
      kind + ": last usable backup must survive creation of the new primary");
    await openAndSave(lostDir, pdfB);
    assert.deepEqual(readFileSync(lostSettings + ".bak.recovery"), offlineBackup,
      kind + ": last usable backup must survive later rotation");
    assert(readFileSync(lostSettings).length > 1000, kind + ": saving must still work");
  }

  // If recovery cannot be published, don't replace a missing primary
  // with defaults and forget the need to protect its backup on restart.
  const blockedDir = writeAppdata("settings-backup-blocked", "");
  const blockedSettings = join(blockedDir, "SumatraPDF-settings.txt");
  unlinkSync(blockedSettings);
  writeFileSync(blockedSettings + ".bak", offlineBackup);
  writeFileSync(blockedSettings + ".bak.recovery", damagedInput);
  await openAndSave(blockedDir, pdfA);
  assert(!existsSync(blockedSettings), "Failed protection must not create a replacement primary");
  assert.deepEqual(readFileSync(blockedSettings + ".bak"), offlineBackup);
  assert.deepEqual(readFileSync(blockedSettings + ".bak.recovery"), Buffer.from(damagedInput));

  await testContendedSave(pdfA, offlineBackup);

  // Simulate a profile where the lock cannot be opened (e.g. permissions or
  // a filesystem without the required locking). It is not safe to bypass
  // coordination. Removing the obstruction must allow saving again.
  const unavailable = writeAppdata("settings-backup-lock-unavailable", "");
  const unavailableSettings = join(unavailable, "SumatraPDF-settings.txt");
  unlinkSync(unavailableSettings);
  writeFileSync(unavailableSettings + ".bak", offlineBackup);
  mkdirSync(unavailableSettings + ".save.lock");
  const app = await launchControlled(["-appdata", unavailable, pdfA], { saveSettings: true });
  try {
    await app.client.waitForRenderIdle();
    assert(!existsSync(unavailableSettings), "unavailable lock must not be bypassed");
    assert.deepEqual(readFileSync(unavailableSettings + ".bak"), offlineBackup);
    rmdirSync(unavailableSettings + ".save.lock");
    sendCommand(app.frame, cmdId("CmdExit"));
    assert(await waitForExit(app.proc), "reader should exit after coordination becomes available");
    assert.equal(app.proc.exitCode, 0);
    assert.deepEqual(readFileSync(unavailableSettings + ".bak.recovery"), offlineBackup);
    console.log("PASS: unavailable save lock did not permit an unsafe write; saving recovered");
  } finally {
    app.client.close();
    await killAndWait(app.proc);
  }

  // Backups explicitly disabled: do not create or alter any backup.
  const disabled = writeAppdata("settings-backup-disabled", damagedInput.replace("CreateSettingsBackup = true", "CreateSettingsBackup = false"));
  const disabledSettings = join(disabled, "SumatraPDF-settings.txt");
  writeFileSync(disabledSettings + ".bak", valid);
  await openAndSave(disabled, pdfA);
  assert.deepEqual(readFileSync(disabledSettings + ".bak"), valid);
  assert(!existsSync(disabledSettings + ".bak.recovery"));
  console.log("settings-backup-recovery: OK");
}

if (import.meta.main) await runStandalone(testit);
