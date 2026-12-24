// Updating a saved profile must not discard its session when LoadSettings()
// converts legacy preferences and saves them before the windows are created.
// Use actual settings saves (not -for-testing), in isolated scratch profiles.
import { strict as assert } from "node:assert";
import { mkdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { ControlCommand, type ControlClient } from "./control.ts";
import { assemblePdf, cmdId, pollUntil, runStandalone, tmpPath } from "./util.ts";
import { killAndWait, launchControlled, sendCommand } from "./win-automation.ts";

const name = "session-migration-restore";

function makePdf(): string {
  const objs = ["<< /Type /Catalog /Pages 2 0 R >>", ""];
  const kids: string[] = [];
  for (let i = 0; i < 12; i++) {
    kids.push(`${objs.length + 1} 0 R`);
    objs.push("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] >>");
  }
  objs[1] = `<< /Type /Pages /Kids [${kids.join(" ")}] /Count ${kids.length} >>`;
  return assemblePdf(objs);
}

function tabState(pdf: string, page: number): string {
  return `      [
        FilePath = ${pdf}
        DisplayMode = single page
        PageNo = ${page}
        Zoom = fit page
        Rotation = 0
        ScrollPos = -1 -1
        ShowToc = false
      ]
`;
}

function sessionPart(settings: string): string {
  return /^SessionData\s*\[\s*([\s\S]*?)^\]/m.exec(settings)?.[1] ?? "";
}

async function currentTab(client: ControlClient): Promise<string> {
  const res = await client.request(ControlCommand.TestCurrentTab, []);
  return String(res[1] ?? "");
}

async function expectPage(client: ControlClient, pdf: string, page: number): Promise<void> {
  await client.waitForRenderIdle(30000);
  const want = `path=${pdf} page=${page}`;
  await pollUntil(() => currentTab(client), (s) => s.startsWith(want), {
    error: (s) => `${name}: saved tabs were not restored: want '${want}', got '${s}'`,
  });
}

async function checkMigration(
  label: string,
  legacy: string,
  lazy: boolean,
  mouse: string,
  toolbar: string,
  tips: boolean,
  closeAll: boolean,
): Promise<void> {
  const dir = tmpPath(`${name}-${label}`);
  rmSync(dir, { recursive: true, force: true });
  mkdirSync(dir, { recursive: true });
  const a = join(dir, "a.pdf");
  const b = join(dir, "b.pdf");
  const path = join(dir, "SumatraPDF-settings.txt");
  writeFileSync(a, makePdf(), "latin1");
  writeFileSync(b, makePdf(), "latin1");
  writeFileSync(path, `UiLanguage = en
CheckForUpdates = false
RestoreSession = true
RememberOpenedFiles = true
RememberStatePerDocument = true
CreateSettingsBackup = true
SaveSessionInterval = 0
ReuseInstance = false
UseTabs = true
LazyLoading = ${lazy}
ShowTips = ${tips}
ShowStartPage = true
${legacy}
SessionData [
  [
    TabStates [
${tabState(a, 3)}${tabState(b, 7)}    ]
    TabIndex = 2
    WindowState = 1
    WindowPos = 100 100 800 600
  ]
]
`);
  const { proc, client, frame } = await launchControlled(["-appdata", dir], { saveSettings: true });
  try {
    await client.waitForSessionRestored(30000);
    await expectPage(client, b, 7);
    const selected = await client.selectTab();
    // The Home tab occupies index 0 in both editions. The two restored PDFs
    // must occupy indices 1 and 2, with the originally active PDF at index 2.
    assert.deepEqual(selected, { idx: 2, count: 3 }, `${name}: ${label}: expected Home and exactly two restored documents`);
    await client.selectTab(1);
    await expectPage(client, a, 3);
    const migrated = readFileSync(path, "utf8");
    assert(new RegExp(`^MouseMode = ${mouse}\\s*$`, "m").test(migrated), `${label}: mouse preference not migrated`);
    assert(new RegExp(`^Toolbar = ${toolbar}\\s*$`, "m").test(migrated), `${label}: toolbar preference not migrated`);
    assert(new RegExp(`^ShowTips = ${tips}\\s*$`, "m").test(migrated), `${label}: tip preference changed`);
    assert(sessionPart(migrated).includes(a) && sessionPart(migrated).includes(b), `${label}: startup save erased a tab`);
    if (closeAll) {
      // The fix must not resurrect deliberately closed tabs.
      sendCommand(frame, cmdId("CmdClose"));
      await expectPage(client, b, 7);
      sendCommand(frame, cmdId("CmdClose"));
      await pollUntil(() => currentTab(client), (s) => !s.includes("a.pdf") && !s.includes("b.pdf"), {
        error: (s) => `${label}: expected the home page after closing both tabs, got ${s}`,
      });
    }
    await client.quit();
    assert.equal(await proc.exited, 0, `${label}: reader exit failed`);
    const saved = sessionPart(readFileSync(path, "utf8"));
    if (closeAll) {
      assert(!saved.includes(a) && !saved.includes(b), `${label}: closed tabs were incorrectly saved again`);
    } else {
      assert(saved.includes(a) && saved.includes(b), `${label}: tabs lost on normal exit`);
    }
    console.log(`${name}: PASS ${label}; two tabs, pages 3 and 7, preferences preserved${closeAll ? ", deliberate close clears session" : ""}`);
  } finally {
    client.close();
    await killAndWait(proc);
  }
  rmSync(dir, { recursive: true, force: true });
}

export async function testit(): Promise<void> {
  // Isolate both migration triggers, then combine the old preferences with lazy tabs.
  await checkMigration("mouse-only", "DisableLeftDragPan = true\nToolbar = show\nFullscreen [\n  Toolbar = hide\n]", false, "select", "show", false, false);
  await checkMigration("toolbar-only", "MouseMode = default\nShowToolbar = false\nFullscreen [\n  ShowToolbar = true\n]", false, "default", "hide", true, false);
  await checkMigration("combined-lazy", "DisableLeftDragPan = false\nShowToolbar = true\nToolbar =\nFullscreen [\n  ShowToolbar = true\n  Toolbar =\n]", true, "default", "show", false, true);
  console.log(`${name}: OK`);
}

if (import.meta.main) {
  await runStandalone(testit);
}
