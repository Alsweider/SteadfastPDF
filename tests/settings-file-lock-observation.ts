// Diagnostic only. Synthetic profile; never use the user's settings.
import { strict as assert } from "node:assert";
import { dlopen, FFIType, ptr } from "bun:ffi";
import { existsSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { ControlCommand } from "./control.ts";
import { IS_WIN } from "./host.ts";
import { cmdId, makePdf, pollUntil, runStandalone, USE_NG, usePreparedTestExe, writeAppdata } from "./util.ts";
import { killAndWait, launchControlled, sendCommandSync } from "./win-automation.ts";

const GENERIC_READ = 0x80000000;
const FILE_SHARE_READ_WRITE = 3; // intentionally omit FILE_SHARE_DELETE
const OPEN_EXISTING = 3;
const FILE_ATTRIBUTE_NORMAL = 0x80;

async function observe(label: string, count: number, favorites: number, minimum: number): Promise<void> {
  const kernel = dlopen("kernel32.dll", {
    CreateFileW: { args: [FFIType.ptr, FFIType.u32, FFIType.u32, FFIType.ptr, FFIType.u32, FFIType.u32, FFIType.ptr], returns: FFIType.u64 },
    CloseHandle: { args: [FFIType.u64], returns: FFIType.i32 },
  });
  const initial = "UiLanguage = en\nCheckForUpdates = false\nRestoreSession = false\nSaveSessionInterval = 0\nCreateSettingsBackup = true\nShowTips = false\nRememberOpenedFiles = true\nRememberStatePerDocument = true\n";
  const dir = writeAppdata("settings-file-lock-" + label, initial);
  const file = join(dir, "SumatraPDF-settings.txt");
  const doc = join(dir, "lock-observation.pdf");
  const pdf = makePdf(3, 600, 0, 0);
  writeFileSync(doc, pdf, "latin1");
  // Use real, syntactically valid FileState and Favorites records, not inert padding.
  const entries: string[] = [];
  for (let i = 0; i < count; ++i) {
    const path = join(dir, "synthetic-reading-history-" + String(i).padStart(4, "0") + ".pdf");
    writeFileSync(path, pdf, "latin1");
    const fav: string[] = [];
    for (let j = 0; j < favorites; ++j) {
      fav.push("    [\n      Name = Synthetic saved passage " + j + "\n      PageNo = 1\n      ScrollPos = 0 0\n    ]");
    }
    entries.push("  [\n    FilePath = " + path + "\n    PageNo = 1\n    PageCount = 3\n    OpenCount = 1\n    UseDefaultState = false\n    Favorites [\n" + fav.join("\n") + "\n    ]\n  ]");
  }
  writeFileSync(file, initial + "FileStates [\n" + entries.join("\n") + "\n]\n", "utf8");
  const { proc, client, frame } = await launchControlled(["-appdata", dir, doc], { saveSettings: true });
  let handle = 0n;
  try {
    async function save(): Promise<number> {
      const t = performance.now();
      // Classic queues TestInvokeCommand via PostMessage; await a synchronous WM_COMMAND instead.
      if (USE_NG) {
        const [code, msg] = await client.request(ControlCommand.TestInvokeCommand, ["CmdDebugSaveSettings"]);
        assert.equal(code, 0, String(msg));
      } else {
        sendCommandSync(frame, cmdId("CmdDebugSaveSettings"));
      }
      return performance.now() - t;
    }
    await client.waitForRenderIdle();
    assert.equal((await client.goToLocation(1, 2)).page, 2);
    await client.waitForRenderIdle();
    const baselineMs = await save();
    await pollUntil(() => readFileSync(file, "utf8"), (s) => s.includes("lock-observation.pdf") && /PageNo = 2(?:\r?\n|$)/.test(s));
    const before = readFileSync(file);
    const retained = (before.toString("utf8").match(/FilePath = .*synthetic-reading-history-\d+\.pdf/g) ?? []).length;
    assert.equal(retained, count, "synthetic file-state records were not retained");
    assert(before.length >= minimum, "serialized settings are too small: " + before.length + " bytes; expected at least " + minimum);
    console.log(`OBSERVED ${label}: ${retained} history entries, ${before.length} serialized bytes`);
    const wide = Buffer.from(file + "\0", "utf16le");
    handle = BigInt(kernel.symbols.CreateFileW(ptr(wide), GENERIC_READ, FILE_SHARE_READ_WRITE, null, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, null));
    assert(handle !== 0n && handle !== 0xffffffffffffffffn, "could not open synthetic settings without delete sharing");
    assert.equal((await client.goToLocation(1, 3)).page, 3);
    await client.waitForRenderIdle();
    const lockedMs = await save();
    const during = readFileSync(file);
    console.log(`OBSERVED locked save command finished in ${lockedMs.toFixed(1)} ms`);
    assert.deepEqual(during, before, "locked original settings bytes must remain intact");
    assert(existsSync(file + ".bak"), "backup missing");
    assert.deepEqual(readFileSync(file + ".bak"), before, "backup must keep complete pre-save bytes");
    console.log(`OBSERVED ${before.length} bytes: unlocked save ${baselineMs.toFixed(1)} ms, locked save ${lockedMs.toFixed(1)} ms; original and backup intact`);
    assert(kernel.symbols.CloseHandle(handle));
    handle = 0n;
    const retryMs = await save();
    const after = await pollUntil(() => readFileSync(file, "utf8"), (s) => /PageNo = 3(?:\r?\n|$)/.test(s),
      { error: (s) => "settings did not record page 3 after lock release: " + s.slice(-2000) });
    assert.notEqual(after, before.toString("utf8"), "new settings must be published");
    assert.equal((after.match(/FilePath = .*synthetic-reading-history-\d+\.pdf/g) ?? []).length, count, "history was lost after save");
    assert.deepEqual(readFileSync(file + ".bak"), before, "retry backup must retain exact previous settings");
    console.log(`OBSERVED ${label} save after unlocking ${retryMs.toFixed(1)} ms, page 3 persisted and history retained`);
  } finally {
    if (handle && handle !== 0xffffffffffffffffn) kernel.symbols.CloseHandle(handle);
    kernel.close();
    client.close();
    await killAndWait(proc);
  }
}
export async function testit(): Promise<void> {
  if (!IS_WIN) return;
  await observe("several-hundred-kb", 600, 2, 400_000);
  await observe("over-one-mb", 950, 8, 1_000_000);
}
if (import.meta.main) {
  const packageExe = process.env.STEADFAST_BENCH_EXE;
  if (packageExe) {
    // Use the unmodified executable and adjacent libraries from the verified release artifact.
    usePreparedTestExe(packageExe);
    await testit();
  } else {
    await runStandalone(testit);
  }
}
