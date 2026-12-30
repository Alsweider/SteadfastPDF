// Exercise the real desktop menu and crash handler in a disposable process.
// The Classic crash directory is build-specific; only files with the test
// process's PID are inspected. No existing report or original PDF is modified.
// Run on Windows: bun tests/local-diagnostics.ts [-ng] --no-build

import assert from "node:assert/strict";
import { closeSync, existsSync, openSync, readFileSync, readSync, readdirSync, statSync } from "node:fs";
import { join } from "node:path";
import { ControlCommand } from "./control.ts";
import { IS_WIN } from "./host.ts";
import { pollUntil, runStandalone, USE_NG, writeAppdata } from "./util.ts";
import { killAndWait, launchControlled, readMenuBarTree } from "./win-automation.ts";
import type { MenuItem } from "./winapi.ts";

function classicMenu(items: MenuItem[]): Map<string, boolean> {
  const rows = new Map<string, boolean>();
  function visit(it: MenuItem) {
    rows.set(it.text.split("\t")[0]!.replace(/&/g, ""), !it.disabled);
    for (const child of it.items ?? []) visit(child);
  }
  for (const it of items) visit(it);
  return rows;
}

function reportDirectories(profile: string): string[] {
  if (USE_NG) return [join(profile, "crashinfo")];
  const local = process.env.LOCALAPPDATA;
  if (!local) throw new Error("LOCALAPPDATA is not set");
  const root = join(local, "SteadfastPDF-data");
  if (!existsSync(root)) return [];
  return readdirSync(root, { withFileTypes: true })
    .filter((entry) => entry.isDirectory())
    .map((entry) => join(root, entry.name, "crashinfo"));
}

async function testit(): Promise<void> {
  if (!IS_WIN) throw new Error("local-diagnostics requires a Windows desktop build");
  const profile = writeAppdata(
    "local-diagnostics",
    "UiLanguage = en\nOfflineMode = true\nCheckForUpdates = false\nRestoreSession = false\nReuseInstance = false\n" +
      "TextSnippets [\n [\n Name = Synthetic snippet\n Text = synthetic-private-diagnostic-text\n ]\n]\n",
  );
  const started = Date.now();
  const { proc, client, frame } = await launchControlled(["-appdata", profile, "-lang", "en"], {
    env: { SUMATRAPDF_FULLDUMP: "" },
  });
  try {
    let rows: Map<string, boolean>;
    if (USE_NG) {
      const result = await client.request(ControlCommand.TestMainMenu, []);
      assert.equal(result[0], 0);
      rows = new Map(
        String(result[1]).split("\n").map((row) => row.split("\t"))
          .filter((cols) => cols.length >= 6)
          .map((cols) => [cols[5]!, cols[3] === "0"]),
      );
    } else {
      rows = classicMenu((await readMenuBarTree(frame)).flat());
    }
    for (const name of ["Local diagnostics", "Show Logs", "Show Crash Reports", "Show Installation Log"]) {
      assert.equal(rows.get(name), true, `missing enabled menu entry: ${name}`);
    }

    // Crash the test executable, not the user's installed reader. No upload
    // service is configured, and the profile explicitly disables Internet.
    assert.ok(proc.pid);
    const pid = proc.pid;
    client.crashMe();
    await pollUntil(() => proc.exitCode, (code) => code !== null, {
      timeoutMs: 30000,
      error: "The test reader did not exit after the intentional crash",
    });
    assert.equal(proc.exitCode, 1, "The Windows crash handler did not complete");
    const pattern = new RegExp(`^steadfastpdfcrash-\\d+-${pid}(?:-\\d+)?\\.txt$`);
    const reports = reportDirectories(profile).flatMap((dir) =>
      existsSync(dir) ? readdirSync(dir).filter((file) => pattern.test(file)).map((file) => join(dir, file)) : [],
    ).filter((file) => statSync(file).mtimeMs >= started - 2000);
    assert.equal(reports.length, 1, "Expected exactly one readable crash report for the test process");
    const text = readFileSync(reports[0]!, "utf8");
    assert.ok(text.includes("Type: crash (minidump)"));
    assert.ok(text.includes("This report stays local."));
    const settings = text.split("--- settings ---")[1];
    assert.ok(settings?.includes("OfflineMode = true"), "Missing diagnostic settings; the test profile was not loaded");
    assert.ok(!settings.includes("synthetic-private-diagnostic-text"), "Private snippet in the settings snapshot");
    const fd = openSync(reports[0]!.replace(/\.txt$/, ".dmp"), "r");
    const magic = Buffer.alloc(4);
    try {
      assert.equal(readSync(fd, magic, 0, magic.length, 0), magic.length);
      assert.equal(magic.toString("ascii"), "MDMP", "Readable report must not replace the minidump");
    } finally {
      closeSync(fd);
    }
    console.log("PASS: local diagnostics menu and matching readable crash report and minidump");
  } finally {
    client.close();
    await killAndWait(proc);
  }
}

if (import.meta.main) await runStandalone(testit);
