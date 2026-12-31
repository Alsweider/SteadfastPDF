// The same application-level crash test runs against Classic and NG.
import { strict as assert } from "node:assert";
import { createHash } from "node:crypto";
import { existsSync, readFileSync, readdirSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { ControlCommand } from "./control.ts";
import { pollUntil, ROOT, runStandalone, writeAppdata } from "./util.ts";
import { killAndWait, launchControlled } from "./win-automation.ts";

type Reader = Awaited<ReturnType<typeof launchControlled>>;

async function closeAbruptly(reader: Reader) {
  reader.client.close();
  await killAndWait(reader.proc);
}

async function invoke(reader: Reader, command: string) {
  const reply = await reader.client.request(ControlCommand.TestInvokeCommand, [command]);
  assert.equal(reply[0], 0, String(reply[1]));
  await reader.client.waitForRenderIdle();
}

async function checkpoint(reader: Reader) {
  const reply = await reader.client.request(ControlCommand.TestMarkupAnnots, ["checkpoint"]);
  assert.equal(reply[0], 0, String(reply[1]));
}

async function expectState(reader: Reader, annotations: number, modified: boolean) {
  await pollUntil(
    async () => String((await reader.client.request(ControlCommand.TestMarkupAnnots, []))[1]),
    (s) =>
      /\bannotations=(\d+)\b/.exec(s)?.[1] === String(annotations) &&
      /\bmodified=(\d+)\b/.exec(s)?.[1] === String(Number(modified)),
    { timeoutMs: 12000, error: (s) => "Unexpected PDF state: " + s },
  );
}

async function highlight(reader: Reader) {
  await reader.client.waitForRenderIdle();
  await reader.client.seedTextSelection(1);
  await invoke(reader, "CmdCreateAnnotHighlight");
  await expectState(reader, 1, true);
}

export async function testit(): Promise<void> {
  const input = readFileSync(join(ROOT, "ext", "a-zlib", "zlib.3.pdf"));
  const prefs =
    "UiLanguage = en\nReuseInstance = false\nCheckForUpdates = false\nShowTips = false\nRestoreSession = false\n";
  const realTimer = process.argv.includes("--real-timer");
  const interval = realTimer ? 1 : 30;
  const dir = writeAppdata(
    "annotation-recovery",
    prefs + "AnnotationRecovery = true\nSaveSessionInterval = " + interval + "\n",
  );
  const source = join(dir, "source.pdf");
  writeFileSync(source, input);
  const start = (profile = dir) => launchControlled(["-appdata", profile, source], { saveSettings: true });
  const folder = join(dir, "AnnotationRecovery");
  const copies = () => readdirSync(folder).filter((name) => name.endsWith(".pdf"));
  for (const [name, settings] of [
    ["default", "SaveSessionInterval = 5"],
    ["disabled", "AnnotationRecovery = true\nSaveSessionInterval = 0"],
  ] as const) {
    const profile = writeAppdata("annotation-recovery-" + name, prefs + settings);
    const off = await start(profile);
    try {
      await highlight(off);
      await checkpoint(off);
      assert(!existsSync(join(profile, "AnnotationRecovery")));
    } finally {
      await closeAbruptly(off);
    }
  }

  const app = await start();
  let path: string;
  let backup: Buffer;
  try {
    await highlight(app);
    if (realTimer) {
      await pollUntil(
        () => existsSync(folder) && readdirSync(folder).some((name) => name.endsWith(".delta")),
        (ready) => ready,
        { timeoutMs: 90000, intervalMs: 250, error: "No checkpoint from session timer" },
      );
      console.log("PASS: real one-minute timer");
    } else {
      await checkpoint(app);
    }
    const files = readdirSync(folder).filter((name) => name.endsWith(".delta"));
    assert.equal(files.length, 1);
    path = join(folder, files[0]!);
    backup = readFileSync(path);
    assert.equal(backup.subarray(0, 8).toString(), "SPDFAR01");
    assert(backup.length > 72 && backup.length < input.length);
    assert.deepEqual(backup.subarray(40, 72), createHash("sha256").update(input).digest());
    assert.deepEqual(backup.subarray(8, 40), createHash("sha256").update(backup.subarray(40)).digest());
    await expectState(app, 1, true);

    const other = await start();
    try {
      await highlight(other);
      await checkpoint(other);
      await invoke(other, "CmdRecoverAnnotations");
      assert.deepEqual(copies(), []);
      assert.deepEqual(readFileSync(path), backup);
    } finally {
      await closeAbruptly(other);
    }
    await invoke(app, "CmdUndo");
    await expectState(app, 0, false);
    assert(!existsSync(path));
    await invoke(app, "CmdRedo");
    await expectState(app, 1, true);
    await checkpoint(app);
    await checkpoint(app);
    backup = readFileSync(path);
    await expectState(app, 1, true);
  } finally {
    await closeAbruptly(app);
  }
  assert.deepEqual(readFileSync(source), input);
  assert.deepEqual(readFileSync(path), backup);

  // A new editor must not replace or discard an orphaned checkpoint.
  const pending = await start();
  try {
    await highlight(pending);
    await checkpoint(pending);
    await invoke(pending, "CmdDiscardChanges");
    await expectState(pending, 0, false);
    assert.deepEqual(readFileSync(path), backup);
  } finally {
    await closeAbruptly(pending);
  }
  assert.deepEqual(readFileSync(path), backup);

  const changed = Buffer.from(input);
  changed[7] = changed[7] === 52 ? 53 : 52; // different PDF version, same size
  const damaged = Buffer.from(backup);
  damaged[damaged.length - 1] = damaged[damaged.length - 1]! ^ 1;
  for (const [pdf, data] of [
    [changed, backup],
    [input, damaged],
    [input, backup.subarray(0, 71)],
  ] as const) {
    writeFileSync(source, pdf);
    writeFileSync(path, data);
    const reader = await start();
    try {
      await reader.client.waitForRenderIdle();
      await invoke(reader, "CmdRecoverAnnotations");
      await expectState(reader, 0, false);
      assert.deepEqual(copies(), []);
      assert.deepEqual(readFileSync(path), data);
      assert.deepEqual(readFileSync(source), pdf);
    } finally {
      await closeAbruptly(reader);
    }
  }

  const existing = join(folder, "Recovered-1.pdf");
  writeFileSync(existing, "another recovery");
  writeFileSync(path, backup);
  const fresh = await start();
  try {
    await fresh.client.waitForRenderIdle();
    await invoke(fresh, "CmdRecoverAnnotations");
    await expectState(fresh, 1, false);
    assert.deepEqual(readFileSync(source), input);
    assert.equal(readFileSync(existing, "utf8"), "another recovery");
    assert.deepEqual(readFileSync(join(folder, "Recovered-2.pdf")), Buffer.concat([input, backup.subarray(72)]));
    assert(!existsSync(path));
  } finally {
    await closeAbruptly(fresh);
  }

  const discarded = await start();
  try {
    await highlight(discarded);
    await checkpoint(discarded);
    assert(existsSync(path));
    await invoke(discarded, "CmdDiscardChanges");
    await expectState(discarded, 0, false);
    await pollUntil(
      () => existsSync(path),
      (exists) => !exists,
      { error: "Discard left a checkpoint" },
    );
    assert.deepEqual(readFileSync(source), input);
  } finally {
    await closeAbruptly(discarded);
  }

  const saved = await start();
  try {
    await highlight(saved);
    await checkpoint(saved);
    assert(existsSync(path));
    await invoke(saved, "CmdSaveAnnotations");
    await expectState(saved, 1, false);
    assert(!existsSync(path));
    assert.notDeepEqual(readFileSync(source), input);
  } finally {
    await closeAbruptly(saved);
  }

  const reopened = await start();
  try {
    await reopened.client.waitForRenderIdle();
    await expectState(reopened, 1, false);
  } finally {
    await closeAbruptly(reopened);
  }
}

if (import.meta.main) await runStandalone(testit);
