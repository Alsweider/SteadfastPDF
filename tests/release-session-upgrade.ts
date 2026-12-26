// Exercise the already installed v0.5.1 package and actual v0.6.0 installer.
// All document material and credentials used here are disposable test data.
import { strict as assert } from "node:assert";
import { copyFileSync, mkdirSync, readFileSync, readdirSync, statSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { ControlCommand, type ControlClient } from "./control.ts";
import { assemblePdf, cmdId, ROOT, pollUntil, usePreparedTestExe } from "./util.ts";
import { killAndWait, launchControlled, sendCommand, waitForExit, waitForFrame } from "./win-automation.ts";
import { rememberedKey } from "./pdf-decrypt-remembered-key.ts";

const name = "release-session-upgrade";
const kWeb = "so_abcdefghij_0123456789abcdef0123456789abcdef";
const kAI = "synthetic-upgrade-ai-key-40691";
const kWrong = "synthetic-upgrade-wrong-password-36191";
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
async function expectPage(client: ControlClient, pdf: string, page: number): Promise<void> {
  await client.waitForRenderIdle(30000);
  const want = `path=${pdf} page=${page}`;
  await pollUntil(async () => String((await client.request(ControlCommand.TestCurrentTab, []))[1] ?? ""),
    (s) => s.startsWith(want), { error: () => `${name}: document did not restore to page ${page}` });
}
if (process.env.GITHUB_ACTIONS !== "true" || process.env.RUNNER_ENVIRONMENT !== "github-hosted") {
  throw new Error("Run only on a disposable hosted runner.");
}
const [mode, exe, dir] = process.argv.slice(2, 5);
assert(mode === "seed" || mode === "verify");
assert(exe && dir);
usePreparedTestExe(exe);
mkdirSync(dir, { recursive: true });
const a = join(dir, "encrypted.pdf");
const b = join(dir, "b.pdf");
const settings = join(dir, "SumatraPDF-settings.txt");
if (mode === "seed") {
  copyFileSync(join(ROOT, "tests", "credential-storage-rc4.pdf"), a);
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
LazyLoading = true
ShowTips = false
ShowStartPage = true
MouseMode = select
Toolbar = hide
DefaultPasswords = ${kWrong}
FileStates [
  [
    FilePath = ${a}
    DecryptionKey = ${rememberedKey(a)}
    PageNo = 2
    OpenCount = 5
  ]
  [
    FilePath = ${b}
    PageNo = 7
    OpenCount = 4
  ]
]
SessionData [
  [
    TabStates [
${tabState(a, 2)}${tabState(b, 7)}    ]
    TabIndex = 2
    WindowState = 1
    WindowPos = 100 100 800 600
  ]
]
`);
}
const key = rememberedKey(a);
const canaries = [kWrong, kWeb, kAI, key];

function checkProtected(): void {
  for (const path of [settings, `${settings}.bak`]) {
    const text = readFileSync(path, "utf8");
    for (const field of ["OnlineApiKey", "DefaultPasswords", "ApiKey", "DecryptionKey"]) {
      assert(new RegExp(`^\\s*${field} = .*@local-secret:v1:dpapi:`, "m").test(text), `${field} not protected`);
    }
  }
  for (const file of readdirSync(dir, {recursive: true, encoding: "utf8"})) {
    const path = join(dir, file);
    if (!statSync(path).isFile()) continue;
    const bytes = readFileSync(path);
    for (const canary of canaries) assert(!bytes.includes(Buffer.from(canary)), `plaintext test credential in ${file}`);
  }
}
if (mode === "verify") {
  // Exercise an ordinary startup before the control harness. There is no
  // fabricated recovery copy or test-only migration switch.
  const ordinary = Bun.spawn([exe, "-appdata", dir], {stdout:"ignore",stderr:"ignore"});
  try {
    const frame = await waitForFrame(ordinary.pid, 30000);
    checkProtected();
    sendCommand(frame, cmdId("CmdExit"));
    assert(await waitForExit(ordinary));
    assert.equal(ordinary.exitCode, 0);
    checkProtected();
  } finally { await killAndWait(ordinary); }
}

const { proc, client } = await launchControlled(["-appdata", dir], { saveSettings: true });
try {
  await client.waitForSessionRestored(30000);
  await expectPage(client, b, 7);
  assert.deepEqual(await client.selectTab(), { idx: 2, count: 3 });
  await client.selectTab(1);
  // Only the remembered decryption key can unlock this file; the configured
  // default password is deliberately wrong.
  await expectPage(client, a, 2);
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
assert(/^MouseMode = select\s*$/m.test(saved));
assert(/^Toolbar = hide\s*$/m.test(saved));
assert(/^LazyLoading = true\s*$/m.test(saved));
assert(/^ShowTips = false\s*$/m.test(saved));
assert(/^CheckForUpdates = false\s*$/m.test(saved));
if (mode === "seed") {
  assert(saved.includes(key) && saved.includes(kWrong), "Old program did not retain synthetic legacy PDF credentials");
  // Populate documented old credential fields only after v0.5.1 exits, so
  // the old reader cannot connect or transmit anything. The local URL and
  // .invalid domain are synthetic. Preserve the actual saved session bytes.
  const upsertField = (text: string, field: string, value: string, nested = false) => {
    const pattern = new RegExp(nested ? `^([ \\t]+)${field}[^\\S\\r\\n]*=.*$` : `^()${field}[^\\S\\r\\n]*=.*$`, "m");
    if (pattern.test(text)) return text.replace(pattern, (_, indent) => `${indent}${field} = ${value}`);
    // Old version deliberately omits empty strings in its serializer.
    return `${text}${text.endsWith("\n") ? "" : "\n"}${nested ? "  " : ""}${field} = ${value}\n`;
  };
  let legacy = saved;
  legacy = upsertField(legacy, "OnlineServer", "http://127.0.0.1:9332");
  legacy = upsertField(legacy, "OnlineApiKey", kWeb);
  const ai = /(^CustomAI[^\S\r\n]*\[[^\S\r\n]*\r?\n)([\s\S]*?)(^\])/m;
  assert(ai.test(legacy), "CustomAI section missing");
  legacy = legacy.replace(ai, (_, start, body, end) => start +
    upsertField(upsertField(body, "BaseURL", "https://provider.example.invalid/v1", true), "ApiKey", kAI, true) + end);
  assert(sessionPart(legacy) === session);
  writeFileSync(settings, legacy);
  writeFileSync(`${settings}.bak`, legacy);
} else {
  assert(/^EnableAI = false\s*$/m.test(saved));
  assert(/^EnableOnlineTranslation = false\s*$/m.test(saved));
  assert(/^OfflineMode = false\s*$/m.test(saved));
  checkProtected();
}
console.log(`PASS: ${mode} two restored documents, pages 2 and 7, session and preferences checked`);
