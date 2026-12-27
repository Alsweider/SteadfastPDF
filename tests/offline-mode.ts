// A real desktop startup with a saved offline choice, not -for-testing. All
// live positive controls use an artificial document and only a loopback server.
import { existsSync, mkdirSync, readFileSync, readdirSync, rmSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { ControlCommand, type ControlClient } from "./control.ts";
import { makeTextPdf, pollUntil, runStandalone, tmpPath, writeAppdata } from "./util.ts";
import { killAndWait, launchControlled } from "./win-automation.ts";

async function call(client: ControlClient, cmd: ControlCommand, args: (string | number)[] = []) {
  const r = await client.request(cmd, args);
  return { code: r[0], text: String(r[1] ?? "") };
}
async function policies(client: ControlClient, offline: boolean) {
  const r = await call(client, ControlCommand.TestGetPolicies);
  const expected = { offline: Number(offline), internet: Number(!offline), httpAllowed: Number(!offline), disk: 1, prefs: 1, restricted: 0 };
  if (r.code !== 0 || !Object.entries(expected).every(([k, v]) => r.text.split("\n").includes(`${k}=${v}`)))
    throw new Error(`unexpected policy (offline=${offline}): ${r.text}`);
}
async function checkHidden(client: ControlClient) {
  await client.seedTextSelection(1);
  for (const command of ["CmdCheckUpdate", "CmdInstallPrereleaseUpdate", "CmdOpenFromURL", "CmdDownloadOptionalHanFont",
    "CmdAIChatWithCustomAPI", "CmdTranslateSelectionWithGoogle", "CmdTranslateSelectionWithDeepL", "CmdSumatraPDFWeb", "CmdReportBug", "CmdSendByEmail"]) {
    for (const surface of ["menu", "palette", "toolbar"]) {
      const r = await call(client, ControlCommand.TestCommandVisibility, [command, surface]);
      if (r.code !== 0 || !r.text.endsWith("vis=hide")) throw new Error(`${command}/${surface}: ${r.text}`);
    }
  }
  for (const surface of ["menu", "palette"]) {
    const fonts = await call(client, ControlCommand.TestCommandVisibility, ["CmdManageOptionalFonts", surface]);
    if (fonts.code !== 0 || !fonts.text.endsWith("vis=show")) throw new Error(`offline font manager missing: ${fonts.text}`);
  }
  const localHelp = await call(client, ControlCommand.TestCommandVisibility, ["CmdHelpOpenKeyboardShortcuts", "menu"]);
  if (localHelp.code !== 0 || !localHelp.text.endsWith("vis=show")) throw new Error(`local keyboard help missing: ${localHelp.text}`);
}
async function setting(client: ControlClient, name: string, value: string) {
  const r = await call(client, ControlCommand.TestSetSetting, [name, value]);
  if (r.code !== 0) throw new Error(`${name}: ${r.text}`);
}
function pref(path: string, name: string, value: boolean): boolean {
  return new RegExp(`^${name} = ${value}$`, "m").test(readFileSync(path, "utf8").replace(/\r/g, ""));
}
async function denied(client: ControlClient, pdf: string, url: string, downloads: string) {
  const chat = await call(client, ControlCommand.TestAIChat, [4, pdf, "must stay local"]);
  if (chat.code === 0 || !chat.text.includes("AI features are disabled")) throw new Error(`AI not denied: ${chat.text}`);
  const open = await call(client, ControlCommand.TestOpenFromUrl, [url, downloads]);
  if (open.code === 0 || readdirSync(downloads).length !== 0) throw new Error(`remote open not denied: ${open.text}`);
}

export async function testit(): Promise<void> {
  if (process.platform !== "win32") { console.log("SKIP offline-mode: native Windows GUI checks"); return; }
  const dir = tmpPath("offline-mode-fixture");
  rmSync(dir, { recursive: true, force: true }); mkdirSync(dir, { recursive: true });
  const pdf = join(dir, "document.pdf"), downloads = join(dir, "downloads"); mkdirSync(downloads);
  const pdfData = makeTextPdf("local synthetic offline-mode document"); writeFileSync(pdf, pdfData);
  const hits: string[] = [];
  const server = Bun.serve({ hostname: "127.0.0.1", port: 0, fetch(request) {
    const path = new URL(request.url).pathname; hits.push(path);
    if (path === "/sample.pdf") return new Response(pdfData, { headers: { "content-type": "application/pdf" } });
    return new Response('data: {"choices":[{"delta":{"content":"local positive answer"}}]}\n\ndata: [DONE]\n\n',
      { headers: { "content-type": "text/event-stream" } });
  }});
  const base = `http://127.0.0.1:${server.port}`, url = `${base}/sample.pdf`;
  // Avoid external update traffic even if the feature were broken. The saved
  // preference is independently tested while running in offline mode below.
  const basic = `UiLanguage = en\nCheckForUpdates = false\nRestoreSession = false\nEnableAI = true\nEnableOnlineTranslation = true\nCustomAI [\n BaseURL = ${base}/v1\n Model = local-fixture\n ApiKey = local-test-only\n IncludeCurrentPage = false\n]\n`;
  const profile = writeAppdata("offline-mode-profile", basic + "OfflineMode = true\n");
  const settings = join(profile, "SumatraPDF-settings.txt");
  try {
    const first = await launchControlled(["-appdata", profile, pdf], { env: {}, saveSettings: true });
    try {
      await first.client.waitForRenderIdle(); await policies(first.client, true); await checkHidden(first.client);
      await denied(first.client, pdf, url, downloads);
      // Neither opting back in nor enabling the existing flags changes the active
      // process policy. The master's saved choice takes effect after a restart.
      await setting(first.client, "CheckForUpdates", "true");
      await pollUntil(() => pref(settings, "CheckForUpdates", true), Boolean);
      await policies(first.client, true);
      await setting(first.client, "OfflineMode", "false");
      await pollUntil(() => pref(settings, "OfflineMode", false), Boolean);
      await policies(first.client, true); await checkHidden(first.client);
      await denied(first.client, pdf, url, downloads);
      if (!pref(settings, "EnableAI", true) || !pref(settings, "EnableOnlineTranslation", true) || !pref(settings, "CheckForUpdates", true))
        throw new Error("offline mode destroyed a saved individual choice");
      if (hits.length !== 0) throw new Error(`offline reader contacted loopback: ${hits.join(", ")}`);
      await setting(first.client, "CheckForUpdates", "false");
      await pollUntil(() => pref(settings, "CheckForUpdates", false), Boolean);
      console.log("offline-mode: real startup and pending opt-out blocked remote actions; saved AI, translation and updates unchanged");
    } finally { first.client.close(); await killAndWait(first.proc); }
    // A deliberately stale offline backup must not override a healthy explicit false.
    writeFileSync(settings + ".bak", basic + "OfflineMode = true\n");
    const online = await launchControlled(["-appdata", profile, pdf], { env: {}, saveSettings: true });
    try {
      await online.client.waitForRenderIdle(); await policies(online.client, false);
      const chat = await call(online.client, ControlCommand.TestAIChat, [4, pdf, "local positive control"]);
      if (chat.code !== 0 || !chat.text.includes("local positive answer") || hits.length !== 1)
        throw new Error(`positive chat control failed: ${chat.text}, hits=${hits}`);
      const open = await call(online.client, ControlCommand.TestOpenFromUrl, [url, downloads]);
      if (open.code !== 0) throw new Error(`positive open control: ${open.text}`);
      await pollUntil(() => existsSync(join(downloads, "sample.pdf")) && readFileSync(join(downloads, "sample.pdf")).length === pdfData.length, Boolean);
      if (!hits.includes("/sample.pdf")) throw new Error(`no real HTTP positive control: ${hits}`);
      await setting(online.client, "OfflineMode", "true");
      await pollUntil(() => pref(settings, "OfflineMode", true), Boolean); await policies(online.client, false);
      console.log("offline-mode: valid explicit false beats stale backup, real loopback chat and download work after restart");
    } finally { online.client.close(); await killAndWait(online.proc); }
    const damaged = writeAppdata("offline-mode-damaged", basic + "OfflineMode = false\nFileStates [\n");
    writeFileSync(join(damaged, "SumatraPDF-settings.txt.bak"), basic + "OfflineMode = true\n");
    const previousHits = hits.length;
    rmSync(downloads, { recursive: true, force: true }); mkdirSync(downloads);
    const recovery = await launchControlled(["-appdata", damaged, pdf], { env: {}, saveSettings: true });
    try {
      await recovery.client.waitForRenderIdle(); await policies(recovery.client, true);
      await denied(recovery.client, pdf, url, downloads);
      if (hits.length !== previousHits) throw new Error("damaged profile silently re-enabled network access");
      console.log("offline-mode: a damaged profile with offline backup remains offline");
    } finally { recovery.client.close(); await killAndWait(recovery.proc); }
  } finally { server.stop(true); }
}
if (import.meta.main) await runStandalone(testit);
