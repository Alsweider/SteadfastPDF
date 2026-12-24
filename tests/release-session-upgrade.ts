// Updating a saved profile must not discard its session when LoadSettings()
// converts legacy preferences and saves them before the windows are created.
// Use actual settings saves (not -for-testing), in isolated scratch profiles.
import { strict as assert } from "node:assert";
import { mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { ControlCommand, type ControlClient } from "./control.ts";
import { assemblePdf, pollUntil, usePreparedTestExe } from "./util.ts";
import { killAndWait, launchControlled } from "./win-automation.ts";

const name = "release-session-upgrade";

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


if (process.env.GITHUB_ACTIONS !== "true" || process.env.RUNNER_ENVIRONMENT !== "github-hosted") {
  throw new Error("Run only on a disposable hosted runner.");
}
const [mode, exe, dir] = process.argv.slice(2, 5);
assert(mode === "seed" || mode === "verify");
assert(exe && dir);
usePreparedTestExe(exe);
mkdirSync(dir, { recursive: true });
const a = join(dir, "a.pdf");
const b = join(dir, "b.pdf");
const settings = join(dir, "SumatraPDF-settings.txt");
if (mode === "seed") {
  writeFileSync(a, makePdf(), "latin1");
  writeFileSync(b, makePdf(), "latin1");
  writeFileSync(settings, `UiLanguage = en
CheckForUpdates = false
RestoreSession = true
RememberOpenedFiles = true
RememberStatePerDocument = true
CreateSettingsBackup = true
SaveSessionInterval = 0
ReuseInstance = false
UseTabs = true
LazyLoading = false
ShowTips = false
ShowStartPage = true
DisableLeftDragPan = true
ShowToolbar = false
Toolbar = hide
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
}
const { proc, client } = await launchControlled(["-appdata", dir], { saveSettings: true });
try {
  await client.waitForSessionRestored(30000);
  await expectPage(client, b, 7);
  assert.deepEqual(await client.selectTab(), { idx: 2, count: 3 });
  await client.selectTab(1);
  await expectPage(client, a, 3);
  await client.selectTab(2);
  await expectPage(client, b, 7);
  await client.quit();
  assert.equal(await proc.exited, 0);
} finally {
  client.close();
  await killAndWait(proc);
}
const saved = readFileSync(settings, "utf8");
const session = sessionPart(saved);
assert(session.includes(a) && session.includes(b), "Entire session must remain saved after normal exit");
if (mode === "seed") {
  assert(/^DisableLeftDragPan = true\s*$/m.test(saved), "Actual v0.4.0 legacy mouse preference missing");
  assert(/^ShowToolbar = false\s*$/m.test(saved), "Actual v0.4.0 legacy toolbar preference missing");
  assert(/^LazyLoading = false\s*$/m.test(saved));
  assert(/^Toolbar = hide\s*$/m.test(saved), "Actual v0.4.0 toolbar mode missing");
  // The old release can derive a blank toolbar mode from the legacy bool.
  // Exercise conversion of that valid old preference and deferred loading
  // on the first startup after upgrading, without changing its saved tabs.
  const legacyProfile = saved.replace(/^LazyLoading = false/m, "LazyLoading = true")
    .replace(/^Toolbar = hide(?=\r?$)/m, "Toolbar =");
  assert(/^Toolbar =\r?$/m.test(legacyProfile) && /^ShowToolbar = false\s*$/m.test(legacyProfile));
  assert(sessionPart(legacyProfile) === session);
  writeFileSync(settings, legacyProfile);
} else {
  assert(/^MouseMode = select\s*$/m.test(saved), "Mouse preference not migrated");
  assert(/^Toolbar = hide\s*$/m.test(saved), "Toolbar preference not migrated");
  assert(/^LazyLoading = true\s*$/m.test(saved), "Deferred loading was not retained");
}
assert(/^ShowTips = false\s*$/m.test(saved), "Tip preference changed");
console.log(`PASS: ${mode} two open documents, pages 3 and 7, saved session and preferences checked`);
