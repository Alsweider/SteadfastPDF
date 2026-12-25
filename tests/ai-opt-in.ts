// Default-off AI and network translation, independently enabled, including a
// profile saved by an older reader. Uses only a local mock server and mock CLI.
import { existsSync, mkdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { ControlCommand, type ControlClient } from "./control.ts";
import { compileC } from "./msvc.ts";
import { cmdId, makeTextPdf, pollUntil, ROOT, runStandalone, tmpPath, writeAppdata } from "./util.ts";
import { killAndWait, launchControlled, pressKey } from "./win-automation.ts";
import { sleep } from "./winapi.ts";

const AI = ["CmdToggleAIChat", "CmdAIChatWithClaudeCode", "CmdAIChatWithGrokBuild", "CmdAIChatWithOpenAICodex",
  "CmdAIChatWithAntiGravity", "CmdAIChatWithCustomAPI", "CmdTranslateSelectionWithGrokBuild",
  "CmdTranslateSelectionWithClaudeCode", "CmdTranslateSelectionWithOpenAICodex", "CmdTranslateSelectionWithAntiGravity"];
const WEB = ["CmdTranslateSelectionWithGoogle", "CmdTranslateSelectionWithDeepL"];
const ANY = ["CmdTranslateSelection", "CmdTranslateSelectionTooltip"];

async function call(client: ControlClient, cmd: ControlCommand, args: (string | number)[] = []) {
  const result = await client.request(cmd, args);
  return { code: result[0], text: String(result[1] ?? "") };
}
async function invoke(client: ControlClient, name: string) {
  await call(client, ControlCommand.TestInvokeCommand, [name]);
}
async function vis(client: ControlClient, cmd: string, surface: string, want: string) {
  const r = await call(client, ControlCommand.TestCommandVisibility, [cmd, surface]);
  if (r.code !== 0 || !r.text.endsWith(`vis=${want}`)) throw new Error(`${cmd}/${surface}: ${r.text}, want ${want}`);
}
async function hidden(client: ControlClient, commands: string[]) {
  for (const cmd of commands) for (const surface of ["menu", "palette", "toolbar"]) await vis(client, cmd, surface, "hide");
}
async function setting(client: ControlClient, name: string, value: string) {
  const r = await call(client, ControlCommand.TestSetSetting, [name, value]);
  if (r.code !== 0) throw new Error(`${name}: ${r.text}`);
  await client.waitForRenderIdle();
  await client.seedTextSelection(1);
}
async function noTranslation(client: ControlClient) {
  const r = await call(client, ControlCommand.TestTranslateTip, ["state"]);
  if (r.code !== 0 || !r.text.startsWith("tip=0 dialog=0")) throw new Error(`unexpected translation: ${r.text}`);
}
async function expectDenied(client: ControlClient, pdf: string) {
  for (const [command, args] of [[ControlCommand.TestAIChat, [4, pdf, "blocked chat"]],
    [ControlCommand.TestAIChat, [2, pdf, "blocked CLI"]],
    [ControlCommand.TestSelectionTranslate, [4, "English", "German", "blocked text"]]] as const) {
    const r = await call(client, command, [...args]);
    if (r.code === 0 || !r.text.includes("AI features are disabled")) throw new Error(`expected denied: ${r.text}`);
  }
}

export async function testit(): Promise<void> {
  if (process.platform !== "win32") { console.log("SKIP ai-opt-in: native Windows GUI and CLI checks"); return; }
  const dir = tmpPath("ai-opt-in-mock");
  rmSync(dir, { recursive: true, force: true });
  mkdirSync(dir, { recursive: true });
  const pdf = join(dir, "document.pdf"), marker = join(dir, "started.txt"), codex = join(dir, "codex.exe");
  writeFileSync(pdf, makeTextPdf("local synthetic opt-in test"));
  compileC(join(ROOT, "tests/codex-provider.c"), codex, "ai-opt-in");
  let hits = 0;
  const server = Bun.serve({ hostname: "127.0.0.1", port: 0, fetch() {
    hits++;
    return new Response('data: {"choices":[{"index":0,"delta":{"content":"local mock answer"}}]}\n\ndata: [DONE]\n\n',
      { headers: { "content-type": "text/event-stream" } });
  }});
  const env = { ...process.env, CODEX_CLI_PATH: codex, CODEX_HOME: dir, STEADFAST_TEST_CODEX_MARKER: marker } as Record<string, string>;
  const basic = "UiLanguage = en\nCheckForUpdates = false\nRestoreSession = false\n";
  try {
    const fresh = await launchControlled(["-appdata", writeAppdata("ai-opt-in-fresh", basic), pdf], { env });
    try {
      await fresh.client.waitForRenderIdle();
      await fresh.client.seedTextSelection(1);
      await hidden(fresh.client, [...AI, ...WEB, ...ANY]);
      await expectDenied(fresh.client, pdf);
      console.log("ai-opt-in: fresh profile hides and denies all optional AI and web translation commands");
    } finally { fresh.client.close(); await killAndWait(fresh.proc); }
    const old = basic + `ClaudeCode [\n SkipPermissions = true\n]\nGrokBuild [\n AlwaysApprove = true\n]\nCodexBuild [\n SkipSandbox = true\n]\nAntiGravity [\n AutoApprove = true\n]\nTranslateEngine = Custom AI\nToolbarCustomLayout = CmdOpenFile CmdToggleAIChat\nCustomAI [\n BaseURL = http://127.0.0.1:${server.port}/v1\n Model = local-fixture\n ApiKey = local-test-only\n IncludeCurrentPage = true\n]\nShortcuts [\n [\n Cmd = CmdAIChatWithCustomAPI\n Key = F13\n ]\n]\n`;
    const oldDir = writeAppdata("ai-opt-in-old", old);
    const app = await launchControlled(["-appdata", oldDir, pdf], { env, saveSettings: true });
    try {
      await app.client.waitForRenderIdle();
      const migrated = readFileSync(join(oldDir, "SumatraPDF-settings.txt"), "utf8");
      if (/^(?:\s*)(?:SkipPermissions|AlwaysApprove|SkipSandbox|AutoApprove|IncludeCurrentPage) = true$/m.test(migrated.replace(/\r/g, "")))
        throw new Error("a legacy dangerous permission survived migration");
      await app.client.seedTextSelection(1);
      await hidden(app.client, [...AI, ...WEB, ...ANY]);
      await pressKey(app.frame, 0x7c); // stale F13 shortcut
      await invoke(app.client, "CmdAIChatWithCustomAPI");
      await invoke(app.client, "CmdTranslateSelectionTooltip");
      await sleep(250);
      await noTranslation(app.client);
      const layout = await call(app.client, ControlCommand.TestLayout, ["get"]);
      if (/item name=aiChat visible=1/.test(layout.text)) throw new Error("AI panel visible before opt-in");
      const accel = await call(app.client, ControlCommand.TestTranslateTip, ["accel"]);
      if (accel.text === `cmd=${cmdId("CmdTranslateSelectionTooltip")}`) throw new Error("disabled translation shortcut remains bound");
      await expectDenied(app.client, pdf);
      if (hits || existsSync(marker)) throw new Error("a provider was contacted before opting in");
      await invoke(app.client, "CmdCustomizeToolbar");
      const toolbar = await pollUntil(() => call(app.client, ControlCommand.TestCustomizeToolbar, ["state", -1]),
        r => r.text.includes("available:"), { error: r => `no toolbar customizer: ${r.text}` });
      const rows = toolbar.text.split("\n").filter(l => l.startsWith("available:") || l.startsWith("toolbar:"));
      if (rows.some(l => l.includes("CmdToggleAIChat"))) throw new Error(`AI shown in toolbar customizer: ${rows}`);
      const toolbarDump = await call(app.client, ControlCommand.TestToolbarButtons, []);
      if (toolbarDump.text.split("\n").some(l => l.includes(` cmd=${cmdId("CmdToggleAIChat")} hidden=0`)))
        throw new Error("AI button shown despite opt-out");
      await call(app.client, ControlCommand.TestCustomizeToolbar, ["cancel", -1]);
      await setting(app.client, "EnableAI", "true");
      await vis(app.client, "CmdAIChatWithCustomAPI", "menu", "show");
      await hidden(app.client, WEB);
      const ok = await call(app.client, ControlCommand.TestAIChat, [4, pdf, "local positive control"]);
      if (ok.code !== 0 || !ok.text.includes("local mock answer") || hits !== 1) throw new Error(`AI opt-in failed: ${ok.text}, hits=${hits}`);
      const cli = await call(app.client, ControlCommand.TestAIChat, [2, pdf, "local mock CLI"]);
      if (cli.code !== 0 || !existsSync(marker)) throw new Error(`mock CLI opt-in: ${cli.text}`);
      await invoke(app.client, "CmdTranslateSelectionTooltip");
      await pollUntil(() => call(app.client, ControlCommand.TestTranslateTip, ["state"]), r => r.text.includes("local mock answer"), {error:r=>r.text});
      await invoke(app.client, "CmdAIChatWithCustomAPI");
      await pollUntil(() => call(app.client, ControlCommand.TestLayout, ["get"]), r => /item name=aiChat visible=1/.test(r.text), {error:r=>`explicitly enabled AI panel not visible: ${r.text}`});
      const afterAI = hits, markerAfterAI = readFileSync(marker, "utf8");
      await setting(app.client, "EnableAI", "false");
      await hidden(app.client, [...AI, ...WEB, ...ANY]);
      await noTranslation(app.client);
      await expectDenied(app.client, pdf);
      const closed = await call(app.client, ControlCommand.TestLayout, ["get"]);
      if (/item name=aiChat visible=1/.test(closed.text)) throw new Error("AI panel remained visible after opt-out");
      if (hits !== afterAI || readFileSync(marker, "utf8") !== markerAfterAI) throw new Error("AI opt-out sent another request or started a process");
      await setting(app.client, "EnableOnlineTranslation", "true");
      await vis(app.client, "CmdTranslateSelectionWithGoogle", "menu", "show");
      await hidden(app.client, AI);
      // Old Custom AI choice is no longer eligible. Alt+T may open the explicit
      // selection dialog, but may not send text silently to a replacement.
      await invoke(app.client, "CmdTranslateSelectionTooltip");
      const dialog = await pollUntil(() => call(app.client, ControlCommand.TestTranslateTip, ["state"]), r => r.text.startsWith("tip=0 dialog=1"), {error:r=>r.text});
      if (!dialog.text.startsWith("tip=0 dialog=1") || hits !== afterAI) throw new Error("provider fallback dispatched data");
      // Disabling web translation closes the dialog and restores a quiet reader.
      await setting(app.client, "EnableOnlineTranslation", "false");
      await noTranslation(app.client);
      await hidden(app.client, [...AI, ...WEB, ...ANY]);
      console.log("ai-opt-in: migrated profile, stale shortcut and configurable toolbar blocked; explicit AI opt-in and opt-out verified; web translation separate");
    } finally { app.client.close(); await killAndWait(app.proc); }
  } finally { server.stop(true); }
}

if (import.meta.main) await runStandalone(testit);
