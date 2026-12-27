// A damaged but readable settings file must not destroy the previous backup.
// The original parser and ordinary save behavior remain tolerant.
import { strict as assert } from "node:assert";
import { existsSync, readFileSync, unlinkSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { IS_WIN } from "./host.ts";
import { cmdId, makeBlankPdf, runStandalone, writeAppdata } from "./util.ts";
import { killAndWait, launchControlled, sendCommand, waitForExit } from "./win-automation.ts";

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
