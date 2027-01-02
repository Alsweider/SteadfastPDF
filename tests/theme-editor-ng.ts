// Exercise the actual NG theme editor, not just its shared draft model.
// Run: bun tests/theme-editor-ng.ts -ng --no-build
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { ControlCommand, type ControlClient } from "./control.ts";
import { IS_WIN } from "./host.ts";
import { pollUntil, runStandalone, USE_NG, writeAppdata } from "./util.ts";
import { killAndWait, launchControlled, waitForExit } from "./win-automation.ts";
import { postMessage, VK_ESCAPE, VK_RETURN, WM_CLOSE } from "./winapi.ts";

const tool = "changetheme";
const name = "theme-editor-ng";
// AppSettings.cpp retries blocked file replacements for up to 30 seconds.
const saveTimeoutMs = 35000;
const settings = `UiLanguage = en
CheckForUpdates = false
RestoreSession = false
ReuseInstance = false
Theme = Light
LastDarkTheme = Charcoal
DocumentColorsFollowTheme = off
ToolbarShowReadAloud = false
FixedPageUI [
    TextColor = #000000
    BackgroundColor = #ffffff
]
`;

async function request(client: ControlClient, action: string, window: string, ...args: (string | number)[]): Promise<string> {
  const res = await client.request(ControlCommand.TestToolWindow, [action, window, ...args]);
  return String(res[1] ?? "");
}

async function layout(client: ControlClient, window = tool): Promise<string> {
  return request(client, "layout", window);
}

async function waitText(client: ControlClient, text: string, window = tool, present = true): Promise<void> {
  await pollUntil(() => layout(client, window), (s) => s.startsWith("OK") && s.includes(text) === present, {
    error: (s) => `${name}: expected "${text}" present=${present} in ${window}\n${s}`,
  });
}

async function click(client: ControlClient, label: string, window = tool): Promise<void> {
  const check = () => layout(client, window);
  const match = (s: string) => s.split("\n").find(
    (l) => l.startsWith("node ") && l.includes(`label='${label}'`) && !l.includes("disabled=1"),
  );
  const raw = await pollUntil(check, (s) => !!match(s), {
    error: (s) => `${name}: no enabled '${label}' in ${window}\n${s}`,
  });
  const m = /rect=(-?\d+),(-?\d+),(\d+),(\d+)/.exec(match(raw)!);
  if (!m || +m[3]! <= 0 || +m[4]! <= 0) throw new Error(`${name}: invalid button geometry`);
  const result = await request(client, "input", window, "click", +m[1]! + Math.floor(+m[3]! / 2), +m[2]! + Math.floor(+m[4]! / 2), 0, 0);
  if (!result.startsWith("OK")) throw new Error(`${name}: click '${label}': ${result}`);
}

async function invoke(client: ControlClient, command: string): Promise<void> {
  const r = await client.request(ControlCommand.TestInvokeCommand, [command]);
  if (r[0] !== 0 || String(r[1]).includes("handled=0")) {
    throw new Error(`${name}: ${command}: ${String(r[1])}`);
  }
}

async function open(client: ControlClient): Promise<void> {
  await invoke(client, "CmdChangeTheme");
  await waitText(client, "label='Duplicate'");
  await request(client, "activate", tool);
}

async function closed(client: ControlClient, window = tool): Promise<void> {
  await pollUntil(() => request(client, "state", window), (s) => s.startsWith("ERR no-such-window"), {
    error: (s) => `${name}: ${window} didn't close: ${s}`,
  });
}

// The list rows are drawn as non-selectable text, so the layout probe
// does not expose their captions. Read the actual selected name from
// the pre-filled Rename dialog, then cancel without modifying it.
async function assertDraftName(client: ControlClient, expected: string): Promise<void> {
  await click(client, "Rename...");
  await waitText(client, `value='${expected}'`, "gotopage");
  await click(client, "Cancel", "gotopage");
  await closed(client, "gotopage");
  await request(client, "activate", tool);
}

function deleteButtons(s: string): string[] {
  return s.split("\n").filter((l) => l.startsWith("node ") && l.includes("label='Delete theme'"))
    .map((l) => /rect=(-?\d+,-?\d+,\d+,\d+)/.exec(l)?.[1] ?? "");
}

// The confirmation body also isn't selectable text. Require the separate
// labelled confirmation button, not merely the existing toolbar button.
async function confirmDeletion(client: ControlClient, key: number): Promise<void> {
  const toolbar = deleteButtons(await layout(client));
  if (toolbar.length !== 1 || !toolbar[0]) throw new Error(`${name}: missing unique delete toolbar button`);
  await click(client, "Delete theme");
  const modal = (s: string) => deleteButtons(s).some((rect) => rect && !toolbar.includes(rect));
  await pollUntil(() => layout(client), modal, {
    error: (s) => `${name}: deletion confirmation did not appear\n${s}`,
  });
  const result = await request(client, "input", tool, "key", key, 0, 0, 0);
  if (!result.startsWith("OK")) throw new Error(`${name}: confirmation input: ${result}`);
  await pollUntil(() => layout(client), (s) => s.startsWith("OK") && !modal(s), {
    error: (s) => `${name}: deletion confirmation did not close\n${s}`,
  });
}

function value(s: string, key: string): string {
  return new RegExp(`^\\s*${key}\\s*=([^\\r\\n]*)$`, "m").exec(s)?.[1]?.trim() ?? "";
}

function assertPageColors(s: string, ink: string, paper: string): void {
  const block = /^FixedPageUI[^\S\r\n]*\[\r?\n([\s\S]*?)^\]/m.exec(s)?.[1] ?? "";
  const text = value(block, "TextColor").toLowerCase() || "#000000";
  const bg = value(block, "BackgroundColor").toLowerCase() || "#ffffff";
  if (text !== ink || bg !== paper) throw new Error(`${name}: document colours ${text}, ${bg}; expected ${ink}, ${paper}`);
}

// The shared picker has a real RGB edit, in a separate tool window. Only
// Select (not Cancel) may update the editor's draft.
async function pickPageColor(client: ControlClient, label: string, color: string, confirm = true): Promise<void> {
  const picker = "changecolor";
  await click(client, label);
  await waitText(client, "label='Select'", picker);
  await request(client, "activate", picker);
  await pollUntil(() => request(client, "state", picker), (s) => s.startsWith("OK") && s.includes("edit=1"), {
    error: (s) => `${name}: colour picker did not focus RGB edit: ${s}`,
  });
  const result = await request(client, "input", picker, "key", 0x41, 1, 0, 0); // Ctrl+A
  if (!result.startsWith("OK")) throw new Error(`${name}: RGB select all failed`);
  for (const c of color) {
    const res = await request(client, "input", picker, "char", c.charCodeAt(0), 0, 0, 0);
    if (!res.startsWith("OK")) throw new Error(`${name}: RGB input failed: ${res}`);
  }
  await pollUntil(() => request(client, "state", picker), (s) => s.toLowerCase().includes(`edittext='${color}'`), {
    error: (s) => `${name}: wrong RGB edit value: ${s}`,
  });
  await click(client, confirm ? "Select" : "Cancel", picker);
  await closed(client, picker);
  await request(client, "activate", tool);
}

function assertTheme(s: string, theme: string, custom: string, exists: boolean): void {
  if (value(s, "Theme") !== theme || s.split("\n").some((l) => l.trim() === `Name = ${custom}`) !== exists) {
    throw new Error(`${name}: expected Theme=${theme}, custom theme '${custom}' present=${exists}`);
  }
}

export async function testit(): Promise<void> {
  if (!USE_NG || !IS_WIN) {
    console.log(`SKIP ${name}: Windows NG only`);
    return;
  }
  const dir = writeAppdata(name, settings);
  const path = join(dir, "SumatraPDF-settings.txt");
  const read = () => readFileSync(path, "utf8");
  const log = join(dir, "settings.log");
  const { proc, client, frame } = await launchControlled(["-appdata", dir, "-log-to-file", log], { saveSettings: true });
  const inspect = async () => String((await client.request(ControlCommand.TestSetSetting, ["inspect-test-settings", ""]))[1]);
  try {
    // Global reading preferences must be discoverable even on the start page.
    const menu = await client.request(ControlCommand.TestMainMenu, []);
    const entry = String(menu[1]).split("\n").map((row) => row.split("\t")).find(
      (row) => row[2] === "CmdSetDocumentColorsFollowTheme" && row[3] === "0" && row[5] === "Document colors...",
    );
    if (menu[0] !== 0 || !entry) throw new Error(`${name}: missing enabled Document colors menu item`);
    await open(client);
    await click(client, "Duplicate");
    await assertDraftName(client, "Light (2)");

    // An ordinary settings write must not accidentally persist the draft.
    console.log("before ordinary save:", await inspect());
    await invoke(client, "CmdToggleToolbarShowReadAloud true");
    console.log("after toolbar command:", await inspect());
    await pollUntil(inspect, s => s.includes("ToolbarShowReadAloud=1"), {
      error: s => `toolbar visibility command did not take effect: ${s}`,
    });
    await pollUntil(read, (s) => value(s, "ToolbarShowReadAloud") === "true", {
      timeoutMs: saveTimeoutMs,
      error: (s) => `${name}: unrelated settings save did not complete; ToolbarShowReadAloud=${value(s, "ToolbarShowReadAloud")}`,
    });
    let text = read();
    assertTheme(text, "Light", "Light (2)", false);
    if (value(text, "LastDarkTheme") !== "Charcoal") throw new Error(`${name}: preview changed the remembered dark theme`);
    await click(client, "Cancel");
    await closed(client);
    console.log("PASS: duplicate preview stays out of an unrelated settings save");

    // Create through the real name dialog and apply without closing the editor.
    await open(client);
    await click(client, "New...");
    await waitText(client, "value='My theme'", "gotopage");
    await click(client, "OK", "gotopage");
    await closed(client, "gotopage");
    await assertDraftName(client, "My theme");
    await click(client, "Apply");
    text = await pollUntil(read, (s) => value(s, "Theme") === "My theme", {
      timeoutMs: saveTimeoutMs,
      error: () => `${name}: Apply did not save the created theme`,
    });
    assertTheme(text, "My theme", "My theme", true);
    await waitText(client, "label='Apply'");
    console.log("PASS: creating and applying a custom theme keeps the editor open");

    // Real confirmation: cancellation must leave the theme intact.
    await request(client, "activate", tool);
    await confirmDeletion(client, VK_ESCAPE);
    await assertDraftName(client, "My theme");
    assertTheme(read(), "My theme", "My theme", true);

    // Confirm deletion, but do not save until Apply.
    await confirmDeletion(client, VK_RETURN);
    await pollUntil(() => layout(client), (s) => s.split("\n").some(
      (l) => l.startsWith("node ") && l.includes("label='Rename...'") && l.includes("disabled=1"),
    ), { error: (s) => `${name}: confirmed deletion did not select a built-in theme\n${s}` });
    assertTheme(read(), "My theme", "My theme", true);
    await click(client, "Apply");
    text = await pollUntil(read, (s) => value(s, "Theme") === "Light", {
      timeoutMs: saveTimeoutMs,
      error: () => `${name}: Apply did not save the confirmed deletion`,
    });
    assertTheme(text, "Light", "My theme", false);
    console.log("PASS: deletion requires confirmation and only Apply persists it");

    // A built-in design becomes a copy only when a page colour is changed.
    // Preview and an unrelated save must not persist the copy or global colours.
    await pickPageColor(client, "Custom page background: #ffffff", "#f0dfb8", false);
    await waitText(client, "label='Custom page background: #ffffff'");
    await pickPageColor(client, "Custom page background: #ffffff", "#f0dfb8");
    await waitText(client, "label='Custom page background: #f0dfb8'");
    await invoke(client, "CmdToggleToolbarShowReadAloud false");
    await pollUntil(read, (s) => value(s, "ToolbarShowReadAloud") === "false", {
      timeoutMs: saveTimeoutMs,
      error: (s) => `${name}: ordinary save during paper preview did not complete; ToolbarShowReadAloud=${value(s, "ToolbarShowReadAloud")}`,
    });
    assertTheme(read(), "Light", "Light (2)", false);
    assertPageColors(read(), "#000000", "#ffffff");
    await click(client, "Cancel");
    await closed(client);
    await open(client);
    await waitText(client, "label='Custom page background: #ffffff'");
    await pickPageColor(client, "Custom page text: #000000", "#211a10");
    await pickPageColor(client, "Custom page background: #ffffff", "#f0dfb8");
    await waitText(client, "label='Custom page text: #211a10'");
    await click(client, "Apply");
    text = await pollUntil(read, (s) => value(s, "Theme") === "Light (2)" &&
      value(s, "PageColors") === "custom" && value(s, "PageTextColor") === "#211a10" &&
      value(s, "PageBackgroundColor") === "#f0dfb8", {
      timeoutMs: saveTimeoutMs,
      error: () => `${name}: Apply did not save both page colours in the design`,
    });
    assertTheme(text, "Light (2)", "Light (2)", true);
    assertPageColors(text, "#000000", "#ffffff");
    await click(client, "Cancel");
    await closed(client);

    // The global reading dialog saves a separate pair; the design survives.
    await invoke(client, "CmdSetDocumentColorsFollowTheme");
    await waitText(client, "label='Custom page background: #ffffff'");
    await request(client, "activate", tool);
    await pickPageColor(client, "Custom page background: #ffffff", "#ddeeff");
    await click(client, "OK");
    await closed(client);
    text = await pollUntil(read, (s) => value(s, "DocumentColorSource") === "custom" &&
      value(s, "PageBackgroundColor") === "#f0dfb8", {
      timeoutMs: saveTimeoutMs,
      error: (s) => `${name}: global override not saved, DocumentColorSource=${value(s, "DocumentColorSource")}`,
    });
    assertPageColors(text, "#000000", "#ddeeff");
    await open(client);
    await waitText(client, "label='Custom page background: #f0dfb8'");
    await click(client, "Reset");
    await waitText(client, "label='Custom page background: #ffffff'");
    assertPageColors(read(), "#000000", "#ddeeff");
    await click(client, "Cancel");
    await closed(client);
    await open(client);
    await waitText(client, "label='Custom page background: #f0dfb8'");
    await click(client, "Reset");
    await waitText(client, "label='Custom page background: #ffffff'");
    await click(client, "Apply");
    text = await pollUntil(read, (s) => value(s, "PageColors") === "original", {
      timeoutMs: saveTimeoutMs,
      error: () => `${name}: design reset was not saved`,
    });
    assertPageColors(text, "#000000", "#ddeeff");
    await click(client, "Cancel");
    await closed(client);

    await invoke(client, "CmdSetDocumentColorsFollowTheme");
    await waitText(client, "label='Custom page background: #ddeeff'");
    await request(client, "activate", tool);
    await click(client, "Reset");
    await waitText(client, "label='Custom page background: #ffffff'");
    // Check the preview and the saved value independently before committing.
    assertPageColors(read(), "#000000", "#ddeeff");
    await click(client, "OK");
    await closed(client);
    text = await pollUntil(read, (s) => value(s, "DocumentColorSource") === "theme", {
      timeoutMs: saveTimeoutMs,
      error: (s) => `${name}: global reset did not restore theme preferences, DocumentColorSource=${value(s, "DocumentColorSource")}`,
    });
    assertPageColors(text, "#000000", "#ffffff");
    assertTheme(text, "Light (2)", "Light (2)", true);
    if (value(text, "PageColors") !== "original") throw new Error(`${name}: global reset modified the design`);
    console.log("PASS: actual pickers, preview isolation, separate design and global colors, scoped reset");
    postMessage(frame, WM_CLOSE, 0, 0);
    if (!(await waitForExit(proc))) throw new Error(`${name}: application did not exit`);
  } catch (e) {
    console.log("settings diagnostic:", await inspect().catch(String));
    try {
      console.log(readFileSync(log, "utf8").split("\n").filter(l =>
        /SaveSettings|ReloadSettings|Settings save deferred|Settings backup|settings could not be saved/i.test(l)).slice(-30).join("\n"));
    } catch {}
    throw e;
  } finally {
    client.close();
    await killAndWait(proc);
  }
  const finalSettings = read();
  assertTheme(finalSettings, "Light (2)", "Light (2)", true);
  assertPageColors(finalSettings, "#000000", "#ffffff");
  if (value(finalSettings, "DocumentColorSource") !== "theme" || value(finalSettings, "PageColors") !== "original")
    throw new Error(`${name}: saved colour choices changed on exit`);
  console.log(`${name}: OK`);
}

if (import.meta.main) {
  await runStandalone(testit);
}
