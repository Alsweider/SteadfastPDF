// Real desktop profile migration with synthetic credentials only. A remembered
// PDF key, wrong default password, Web key, and CustomAI key must be protected
// in all three managed snapshots while both tabs keep their reading positions.
// This also exercises a real cold restart and a later explicit session save.
import { strict as assert } from "node:assert";
import { copyFileSync, existsSync, mkdirSync, readFileSync, readdirSync, rmSync, statSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { ControlClient, ControlCommand, uniquePipeName } from "./control.ts";
import { IS_WIN } from "./host.ts";
import { EXE, ROOT, cmdId, makeTopBottomPdf, pollUntil, runStandalone, tmpPath } from "./util.ts";
import { killAndWait, sendCommand, waitForFrame, waitForExit } from "./win-automation.ts";
import {
  enumWindows,
  enumChildWindows,
  getWindowPid,
  getWindowText,
  getWindowTextFull,
  getClassName,
  isWindowVisible,
  postMessage,
  sendCopyDataW,
} from "./winapi.ts";
import { rememberedKey } from "./pdf-decrypt-remembered-key.ts";

const kName = "credential-storage";
const kWeb = "so_abcdefghij_0123456789abcdef0123456789abcdef";
const kAi = "synthetic-ai-credential-canary-9435";
const kDefault = "synthetic-wrong-default-password-2935";
const kCopyDataDdeW = 0x44646557;
const BM_CLICK = 0x00f5;

function findLater(pid: number): number {
  let button = 0;
  enumWindows((hwnd) => {
    if (getWindowPid(hwnd) !== pid || !isWindowVisible(hwnd) || getWindowText(hwnd) !== "Settings recovery")
      return true;
    enumChildWindows(hwnd, (child) => {
      if (
        getClassName(child) === "Button" &&
        isWindowVisible(child) &&
        getWindowTextFull(child).replaceAll("&", "").trim() === "Decide later"
      ) {
        button = child;
        return false;
      }
      return true;
    });
    return !button;
  });
  return button;
}

function tab(path: string, page: number): string {
  return `      [\n        FilePath = ${path}\n        DisplayMode = single page\n        PageNo = ${page}\n        Zoom = fit page\n        Rotation = 0\n        ScrollPos = -1 -1\n        ShowToc = false\n      ]\n`;
}

function seed(encrypted: string, plain: string, pdfKey: string, a: number, b: number): string {
  return `UiLanguage = en\nCheckForUpdates = false\nOfflineMode = true\nEnableAI = false\nRestoreSession = true
RememberOpenedFiles = true\nRememberStatePerDocument = true\nCreateSettingsBackup = true\nSaveSessionInterval = 0
ReuseInstance = false\nUseTabs = true\nLazyLoading = true\nShowTips = false\nShowStartPage = true
OnlineServer = http://127.0.0.1:9332\nOnlineApiKey = ${kWeb}\nDefaultPasswords = ${kDefault}
CustomAI [\n BaseURL = https://provider.example.invalid/v1\n ApiKey = ${kAi}\n]
FileStates [
 [\n FilePath = ${encrypted}\n DecryptionKey = ${pdfKey}\n PageNo = ${a}\n OpenCount = 5\n ]
 [\n FilePath = ${plain}\n PageNo = ${b}\n OpenCount = 4\n ]
]
SessionData [
  [
    TabStates [
${tab(encrypted, a)}${tab(plain, b)}    ]
    TabIndex = 2
    WindowState = 1
    WindowPos = 100 100 800 600
  ]
]
`;
}

async function expectPage(client: ControlClient, path: string, page: number): Promise<void> {
  await client.waitForRenderIdle(30000);
  const want = `path=${path} page=${page}`;
  await pollUntil(
    async () => String((await client.request(ControlCommand.TestCurrentTab, []))[1] ?? ""),
    (s) => s.startsWith(want),
    { error: () => `${kName}: restored tab did not reach page ${page}` },
  );
}

function checkProfile(dir: string, settings: string, canaries: string[]): void {
  for (const path of [settings, `${settings}.bak`, `${settings}.bak.recovery`]) {
    assert(existsSync(path), `${kName}: managed snapshot missing`);
    const text = readFileSync(path, "utf8");
    for (const field of ["OnlineApiKey", "DefaultPasswords", "ApiKey", "DecryptionKey"]) {
      assert(
        new RegExp(`^\\s*${field} = .*@local-secret:v1:dpapi:`, "m").test(text),
        `${kName}: ${field} was not protected`,
      );
    }
  }
  // Check all files in this disposable profile, including logs/temporary files;
  // a raw canary never appears in failure output.
  for (const file of readdirSync(dir, { recursive: true, encoding: "utf8" })) {
    const path = join(dir, file);
    if (!statSync(path).isFile()) continue;
    const bytes = readFileSync(path);
    for (const canary of canaries)
      assert(!bytes.includes(Buffer.from(canary)), `${kName}: plaintext canary in ${file}`);
  }
}

export async function testit(): Promise<void> {
  if (!IS_WIN) throw new Error(`${kName}: requires native Windows DPAPI`);
  const dir = tmpPath(kName);
  rmSync(dir, { recursive: true, force: true });
  mkdirSync(dir, { recursive: true });
  const profile = join(dir, "profile");
  mkdirSync(profile);
  const plain = join(dir, "plain.pdf");
  const encrypted = join(dir, "remembered.pdf");
  writeFileSync(plain, makeTopBottomPdf(3), "latin1");
  // Use an independently generated, password-protected three-page fixture.
  // Both desktop editions must open the unchanged bytes using the remembered
  // key; the test does not depend on the availability of their CLI PDF tools.
  copyFileSync(join(ROOT, "tests", "credential-storage-rc4.pdf"), encrypted);
  const pdfKey = rememberedKey(encrypted);
  const canaries = [kWeb, kAi, kDefault, pdfKey];
  const settings = join(profile, "SumatraPDF-settings.txt");
  writeFileSync(settings, seed(encrypted, plain, pdfKey, 2, 3));
  writeFileSync(`${settings}.bak`, seed(encrypted, plain, pdfKey, 1, 1));
  writeFileSync(`${settings}.bak.recovery`, seed(encrypted, plain, pdfKey, 1, 2));

  for (let run = 0; run < 2; run++) {
    const pipe = uniquePipeName(kName);
    const proc = Bun.spawn(
      [EXE, "-appdata", profile, "-dbg-control", pipe, "-log-to-file", join(profile, `run-${run}.log`)],
      { stdout: "ignore", stderr: "ignore" },
    );
    let client: ControlClient | undefined;
    try {
      // Startup must preserve the recovery snapshot; decide later, never
      // restore it over today's two open tabs.
      const later = await pollUntil(
        () => findLater(proc.pid),
        (h) => h !== 0,
        { error: `${kName}: missing settings recovery dialog` },
      );
      postMessage(later, BM_CLICK, 0, 0);
      await pollUntil(
        () => findLater(proc.pid),
        (h) => h === 0,
      );
      client = await ControlClient.connect(pipe);
      const frame = await waitForFrame(proc.pid);
      await client.waitForSessionRestored(30000);
      await expectPage(client, plain, run === 0 ? 3 : 2);
      assert.deepEqual(await client.selectTab(), { idx: 2, count: 3 });
      await client.selectTab(1);
      // The wrong default password cannot unlock this PDF. Restoring this tab
      // without a password prompt proves its actual remembered key still works.
      await expectPage(client, encrypted, 2);
      checkProfile(profile, settings, canaries);
      await client.selectTab(2);
      if (run === 0) {
        sendCommand(frame, cmdId("CmdGoToPrevPage"));
        await expectPage(client, plain, 2);
        sendCopyDataW(frame, kCopyDataDdeW, "[CmdDebugSaveSettings]");
      }
      await client.quit();
      assert(await waitForExit(proc), `${kName}: reader did not quit`);
      assert.equal(proc.exitCode, 0);
      checkProfile(profile, settings, canaries);
    } finally {
      client?.close();
      await killAndWait(proc);
    }
  }
  rmSync(dir, { recursive: true, force: true });
  console.log(
    `${kName}: protected primary, both backups and logs; real remembered PDF reopened, two restored tabs and pages preserved`,
  );
}

if (import.meta.main) await runStandalone(testit);
