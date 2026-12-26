// The advanced editor deliberately exposes the privacy switches, without making
// them generic immediate-toggle settings. Use a disposable profile only.
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { ControlCommand, type ControlClient } from "./control.ts";
import { pollUntil, runStandalone, writeAppdata } from "./util.ts";
import { killAndWait, launchControlled } from "./win-automation.ts";

async function advance(client: ControlClient, action: string): Promise<string> {
  const result = await pollUntil(async () => await client.request(ControlCommand.TestAdvSettingsRows, [action]),
    r => r[0] !== 2, { timeoutMs: 12000, error: r => `advanced privacy: ${action}: ${r}` });
  if (result[0] !== 0) throw new Error(`advanced privacy: ${action}: ${result}`);
  return String(result[1] ?? "");
}

export async function testit(): Promise<void> {
  if (process.platform !== "win32") { console.log("SKIP advanced-privacy-settings: native Windows GUI checks"); return; }
  const keys = ["OfflineMode", "EnableAI", "EnableOnlineTranslation"];
  const terms = ["offline-modus", "ki-funktionen", "online-übersetzung"];
  const profile = writeAppdata("advanced-privacy-settings",
    "UiLanguage = de\nCheckForUpdates = false\nRestoreSession = false\nOfflineMode = false\nEnableAI = false\nEnableOnlineTranslation = false\n");
  const file = join(profile, "SumatraPDF-settings.txt");
  const launch = () => launchControlled(["-appdata", profile], { saveSettings: true });
  let app = await launch();
  try {
    await app.client.request(ControlCommand.TestInvokeCommand, ["CmdAdvancedSettings"]);
    const names = (await advance(app.client, "names")).split("\n");
    for (let i = 0; i < keys.length; i++) {
      const key = keys[i]!;
      if (!names.includes(key)) throw new Error(`missing ${key}`);
      for (const query of [key, terms[i]!]) {
        if (!(await advance(app.client, "filter:" + query)).split("\n").includes(key))
          throw new Error(`cannot find ${key} using ${query}`);
      }
    }
    for (const key of ["EnableAI", "EnableOnlineTranslation", "OfflineMode"]) {
      const r = await advance(app.client, "privacy-toggle:" + key);
      if (!r.includes("editable=1 value=true")) throw new Error(`failed toggling ${key}: ${r}`);
    }
    // Before Save, ordinary running policy has not been changed.
    let policies = await app.client.request(ControlCommand.TestGetPolicies);
    if (!String(policies[1]).includes("offline=0")) throw new Error("offline mode changed before save");
    await advance(app.client, "save");
    await pollUntil(() => readFileSync(file, "utf8"), text =>
      keys.every(key => new RegExp(`^${key} = true\\r?$`, "m").test(text)),
      { timeoutMs: 12000, error: () => "privacy choices were not saved" });
    policies = await app.client.request(ControlCommand.TestGetPolicies);
    if (!String(policies[1]).includes("offline=0")) throw new Error("offline mode changed before restart");
    app.client.close(); await killAndWait(app.proc); app = await launch();
    policies = await app.client.request(ControlCommand.TestGetPolicies);
    if (!String(policies[1]).includes("offline=1")) throw new Error("saved offline mode was not applied");
    await app.client.request(ControlCommand.TestInvokeCommand, ["CmdAdvancedSettings"]);
    for (const key of ["EnableAI", "EnableOnlineTranslation"]) {
      const r = await advance(app.client, "privacy-toggle:" + key);
      if (!r.includes("editable=0 value=true")) throw new Error(`offline bypass for ${key}: ${r}`);
    }
    const r = await advance(app.client, "privacy-toggle:OfflineMode");
    if (!r.includes("editable=1 value=false")) throw new Error("offline opt-out cannot be saved");
    await advance(app.client, "save");
    policies = await app.client.request(ControlCommand.TestGetPolicies);
    if (!String(policies[1]).includes("offline=1")) throw new Error("offline opt-out applied before restart");
    console.log("PASS: advanced privacy choices found by canonical and German labels; explicit save; offline restart and permissions preserved");
  } finally { app.client.close(); await killAndWait(app.proc); }
}
if (import.meta.main) await runStandalone(testit);
