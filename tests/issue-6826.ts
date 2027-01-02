import assert from "node:assert/strict";
import { copyFileSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { type ControlClient, ControlCommand as C } from "./control.ts";
import { cmdId, makeBlankPdf, makeMinimalPdf, pollUntil, ROOT, runStandalone, SLOW_BUILD_FACTOR, writeAppdata } from "./util.ts";
import {
  killAndWait,
  launchControlled,
  paletteSetText,
  paletteState,
  sendCommand,
  sendCommandSync,
  waitForExit,
  waitForPalette,
} from "./win-automation.ts";
import { enumWindows, getWindowPid, getWindowText, postMessage, VK_RETURN, WM_KEYDOWN } from "./winapi.ts";

import { migrate, waitForDirty } from "./tab-drag-to-window.ts";

function settings(tabs: boolean, full: boolean, metadata: boolean) {
  return `UiLanguage = en
NoHomeTab = true
UseTabs = ${tabs}
ReuseInstance = false
CheckForUpdates = false
OfflineMode = true
RestoreSession = true
RememberOpenedFiles = true
ShowCaption = true
FullPathInTitle = ${full}
UseDocumentTitle = ${metadata}
`;
}

// TestTabWidths reads the actual tab control, including its cached labels.
async function check(client: ControlClient, frame: number, title: string, labels: string[]) {
  const expected = [title + " - SteadfastPDF", ...labels];
  const actual = await pollUntil(
    async () => {
      const raw = labels.length ? String((await client.request(C.TestTabWidths, []))[1]) : "";
      return [getWindowText(frame), ...Array.from(raw.matchAll(/^dx=\d+ text=(.*)$/gm), (m) => m[1])];
    },
    (names) => names.length === expected.length && names.every((name, i) => name === expected[i]),
    { timeoutMs: 5000 * SLOW_BUILD_FACTOR, error: (last) => `expected ${JSON.stringify(expected)}, got ${JSON.stringify(last)}` },
  );
  assert.deepEqual(actual, expected);
}

async function live(tabs: boolean) {
  const dir = writeAppdata("issue-6826-live", settings(tabs, false, false));
  const paper = join(dir, "paper.pdf");
  const other = join(dir, "other.pdf");
  writeFileSync(paper, makeMinimalPdf("  A   study  "));
  writeFileSync(other, makeBlankPdf(), "latin1");
  const { proc, client, frame } = await launchControlled(["-appdata", dir, ...(tabs ? [other, paper] : [paper])]);
  try {
    await client.waitForRenderIdle();
    await check(client, frame, "paper.pdf - [A study]", tabs ? ["other.pdf", "paper.pdf"] : []);
    writeFileSync(join(dir, "SumatraPDF-settings.txt"), settings(tabs, true, false));
    await check(client, frame, paper + " - [A study]", tabs ? [other, paper] : []);
    // The in-app setting editor changes the live preference before reloading.
    await client.request(C.TestSetSetting, ["UseDocumentTitle", "true"]);
    await check(client, frame, "A study", tabs ? [other, "A study"] : []);
    if (tabs) {
      await client.request(C.TestSetSetting, ["FullPathInTitle", "false"]);
      await check(client, frame, "A study", ["other.pdf", "A study"]);
      sendCommandSync(frame, cmdId("CmdNextTab"));
      await check(client, frame, "other.pdf", ["other.pdf", "A study"]);
    }
  } finally {
    client.close();
    await killAndWait(proc);
  }
}

async function duplicate() {
  const dir = writeAppdata("issue-6826-session", settings(true, false, true));
  const paper = join(dir, "paper.pdf");
  writeFileSync(paper, makeMinimalPdf("Study"));
  for (const restore of [false, true]) {
    const { proc, client, frame } = await launchControlled(["-appdata", dir, ...(restore ? [] : [paper])], {
      saveSettings: true,
    });
    try {
      const rename = async (name: string) => {
        await client.request(C.TestDocumentText, [name]);
        sendCommandSync(frame, cmdId("CmdRenameTab"));
      };
      if (restore) await client.waitForSessionRestored();
      await client.waitForRenderIdle();
      if (!restore) {
        await rename("Reading");
        await check(client, frame, "Reading", ["Reading"]);
        sendCommandSync(frame, cmdId("CmdDuplicateInNewTab"));
        await check(client, frame, "Study", ["Reading", "Study"]);
        await rename("Bibliography");
      }
      await check(client, frame, "Bibliography", ["Reading", "Bibliography"]);
      if (restore) {
        await rename("   ");
        await check(client, frame, "Study", ["Reading", "Study"]);
        sendCommand(frame, cmdId("CmdNavigateTabs"));
        const handles = await waitForPalette(client, frame);
        await paletteSetText(client, handles, "@Reading");
        await pollUntil(
          () => paletteState(client),
          (s) => s.items === 1 && s.selText === "Reading",
          {
            error: (s) => "expected only the renamed tab in Navigate Tabs, got " + s.raw,
          },
        );
        postMessage(handles.palette, WM_KEYDOWN, VK_RETURN, 0);
        await check(client, frame, "Reading", ["Reading", "Study"]);
      }
      await client.request(C.TestInvokeCommand, ["WM_CLOSE"]);
      assert.ok(await waitForExit(proc));
    } finally {
      client.close();
      await killAndWait(proc);
    }
  }
}

// Renaming must not disturb SteadfastPDF's unsaved-edit preservation or
// accidentally rename another same-path tab in the destination window.
async function namedMigration() {
  const dir = writeAppdata("named-tab-migration", settings(true, false, false));
  const pdf = join(dir, "paper.pdf");
  copyFileSync(join(ROOT, "ext", "a-zlib", "zlib.3.pdf"), pdf);
  const original = readFileSync(pdf);
  const { proc, client, frame } = await launchControlled(["-appdata", dir, pdf]);
  async function rename(name: string) {
    await client.request(C.TestDocumentText, [name]);
    sendCommandSync(frame, cmdId("CmdRenameTab"));
  }
  try {
    await client.waitForRenderIdle();
    await client.setNotificationsEnabled(false);
    await rename("First copy");
    await check(client, frame, "First copy", ["First copy"]);
    sendCommandSync(frame, cmdId("CmdDuplicateInNewTab"));
    await waitForDirty(client, "win0: paper.pdf paper.pdf", "duplicate opened");
    await client.waitForRenderIdle();
    await rename("Second copy");
    await check(client, frame, "Second copy", ["First copy", "Second copy"]);
    await client.seedTextSelection(1);
    await client.request(C.TestInvokeCommand, ["CmdCreateAnnotHighlight"]);
    let rows = await waitForDirty(client, "win0: paper.pdf paper.pdf*", "second copy edited");
    let edited = rows.find((r) => r.dirty)!;
    await migrate(client, edited.win, edited.tab, -1);
    rows = await waitForDirty(client, "win0: paper.pdf | win1: paper.pdf*", "named edited tab moved");
    await check(client, frame, "First copy", ["First copy"]);
    await pollUntil(() => {
      const titles: string[] = [];
      enumWindows(h => {
        if (h !== frame && getWindowPid(h) === proc.pid) titles.push(getWindowText(h));
        return true;
      });
      return titles;
    }, titles => titles.includes("Second copy - SteadfastPDF"), {
      error: titles => "Missing migrated tab title: " + JSON.stringify(titles),
    });
    edited = rows.find((r) => r.dirty)!;
    await migrate(client, edited.win, edited.tab, 0);
    await waitForDirty(client, "win0: paper.pdf paper.pdf*", "named edited tab returned");
    await check(client, frame, "Second copy", ["First copy", "Second copy"]);
    assert.deepEqual(readFileSync(pdf), original, "migration modified the original PDF");
  } finally {
    client.close();
    await killAndWait(proc);
  }
  console.log("named tab migration: OK");
}

export async function testit(): Promise<void> {
  await live(true);
  await live(false);
  await duplicate();
  await namedMigration();
}

if (import.meta.main) await runStandalone(testit);
