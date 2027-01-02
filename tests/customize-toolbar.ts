// The Customize Toolbar dialog (CmdCustomizeToolbar) edits ToolbarCustomLayout
// as two lists: the built-in buttons that can be added, and the toolbar's.
// Removing a button and moving another must change the toolbar right away and
// write the new layout to the settings file; Reset to Default writes "" back,
// so the default layout keeps following later versions. Cancel changes nothing.
//
// The dialog is driven through -dbg-control TestCustomizeToolbar, which does
// what its buttons and lists do; the toolbar is read with TestToolbarButtons.
//
// Run: bun tests/customize-toolbar.ts [-ng] [--no-build]

import { copyFileSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { ControlCommand, type ControlClient } from "./control.ts";
import { assemblePdf, cmdId, pollUntil, runStandalone, SLOW_BUILD_FACTOR, tmpPath, USE_NG, writeAppdata } from "./util.ts";
import { clickAt, findChildByClass, killAndWait, launchControlled, ngInput, paletteState, waitForPalette } from "./win-automation.ts";
import { postMessage, sleep, VK_ESCAPE, WM_KEYDOWN } from "./winapi.ts";

const kWaitMs = 10_000 * SLOW_BUILD_FACTOR;
const tabButtons = ["CmdPrevTab", "CmdNavigateTabs", "CmdTabOverview", "CmdNextTab"];

// the standard toolbar as the dialog lists it (tests/issue-5095.ts has the same)
const DEFAULT_LAYOUT =
  "CmdOpenFile CmdPrint | PageInfo CmdGoToPrevPage CmdGoToNextPage | " +
  "CmdNavigateBack CmdNavigateForward | CmdToggleAutoOcr | " +
  "CmdZoomFitWidthAndContinuous CmdZoomFitPageAndSinglePage CmdRotateLeft CmdRotateRight " +
  "CmdZoomOut CmdZoomCustom CmdZoomIn | CmdFindFirst | CmdToggleEditPDF";

type DlgState = { available: string[]; toolbar: string[]; availSel: number; toolbarSel: number; layout: string };

function parseList(line: string | undefined): { items: string[]; sel: number } {
  const items: string[] = [];
  let sel = -1;
  const words = (line ?? "").split(" ").slice(1);
  for (let w of words) {
    if (w === "") {
      continue;
    }
    if (w.startsWith("*")) {
      sel = items.length;
      w = w.slice(1);
    }
    items.push(w);
  }
  return { items, sel };
}

async function dlg(client: ControlClient, action: string, arg = -1): Promise<DlgState | null> {
  const res = await client.request(ControlCommand.TestCustomizeToolbar, [action, arg]);
  const out = String(res[1] ?? "");
  if (out.startsWith("closed")) {
    return null;
  }
  const lines = out.split("\n");
  const avail = parseList(lines.find((l) => l.startsWith("available:")));
  const tb = parseList(lines.find((l) => l.startsWith("toolbar:")));
  const layout = (lines.find((l) => l.startsWith("layout:")) ?? "layout:").slice("layout:".length).trim();
  return { available: avail.items, toolbar: tb.items, availSel: avail.sel, toolbarSel: tb.sel, layout };
}

async function mustDlg(client: ControlClient, action: string, arg = -1): Promise<DlgState> {
  const st = await dlg(client, action, arg);
  if (!st) {
    throw new Error(`customize-toolbar: the dialog is not open for '${action}'`);
  }
  return st;
}

async function openDialog(client: ControlClient): Promise<DlgState> {
  await client.request(ControlCommand.TestInvokeCommand, ["CmdCustomizeToolbar"]);
  const deadline = Date.now() + kWaitMs;
  for (;;) {
    const st = await dlg(client, "state");
    if (st) {
      return st;
    }
    if (Date.now() > deadline) {
      throw new Error("customize-toolbar: CmdCustomizeToolbar did not open the dialog");
    }
    await sleep(50);
  }
}

// visible toolbar buttons, in order, by command name
async function toolbarCmds(client: ControlClient): Promise<string[]> {
  const byId = new Map<number, string>();
  for (const name of DEFAULT_LAYOUT.split(" ").concat(["CmdToggleSidebar", "CmdToggleReadAloud", ...tabButtons])) {
    if (name.startsWith("Cmd")) {
      byId.set(cmdId(name), name);
    }
  }
  const deadline = Date.now() + kWaitMs;
  for (;;) {
    const res = await client.request(ControlCommand.TestToolbarButtons, []);
    const dump = String(res[1] ?? "");
    const cmds: string[] = [];
    for (const line of dump.split("\n")) {
      const m = /^idx=(\d+) cmd=(-?\d+) hidden=(\d)/.exec(line);
      if (m && m[3] === "0" && byId.has(+m[2]!)) {
        cmds.push(byId.get(+m[2]!)!);
      }
    }
    if (res[0] === 0 && cmds.length > 0) {
      return cmds;
    }
    if (Date.now() > deadline) {
      throw new Error(`customize-toolbar: could not read the toolbar: ${dump.trim() || "empty"}`);
    }
    await sleep(100);
  }
}

async function waitToolbar(client: ControlClient, what: string, ok: (cmds: string[]) => boolean): Promise<string[]> {
  const deadline = Date.now() + kWaitMs;
  for (;;) {
    const cmds = await toolbarCmds(client);
    if (ok(cmds)) {
      return cmds;
    }
    if (Date.now() > deadline) {
      throw new Error(`customize-toolbar: ${what}; the toolbar is: ${cmds.join(" ")}`);
    }
    await sleep(100);
  }
}

// undefined when the settings file has no such line
function savedLayout(appdata: string): string | undefined {
  let s = "";
  try {
    s = readFileSync(join(appdata, "SumatraPDF-settings.txt"), "utf8");
  } catch {
    return undefined;
  }
  const m = /^[ \t]*ToolbarCustomLayout[ \t]*=[ \t]*(.*?)[ \t]*\r?$/m.exec(s);
  return m ? m[1]! : undefined;
}

async function waitSaved(appdata: string, want: string, what: string): Promise<void> {
  const deadline = Date.now() + kWaitMs;
  let got: string | undefined;
  for (;;) {
    got = savedLayout(appdata);
    if ((got ?? "") === want) {
      return;
    }
    if (Date.now() > deadline) {
      throw new Error(
        `customize-toolbar: ${what}: the settings file has ToolbarCustomLayout = '${got}', want '${want}'`,
      );
    }
    await sleep(100);
  }
}

function expectEq(got: string, want: string, what: string): void {
  if (got !== want) {
    throw new Error(`customize-toolbar: ${what}:\n  got:  '${got}'\n  want: '${want}'`);
  }
}

// Explicitly check migration, saved layout, and removal of the obsolete flag.
async function checkReadAloudMigration(pdf: string) {
  const withButton = DEFAULT_LAYOUT.replace("CmdToggleAutoOcr", "CmdToggleAutoOcr CmdToggleReadAloud");
  const cases = [
    [false, "", ""],
    [true, "", withButton],
    [true, "CmdOpenFile", "CmdOpenFile"],
    [true, "CmdToggleReadAloud CmdOpenFile", "CmdToggleReadAloud CmdOpenFile"],
    [false, "CmdOpenFile,CmdReadAloud;CmdPrint CmdToggleReadAloud", "CmdOpenFile CmdPrint"],
    [false, "CmdToggleReadAloud", "|"],
    [false, "CmdOpenFile CmdToggleAIChat CmdToggleReadAloud CmdPrint", "CmdOpenFile CmdToggleAIChat CmdPrint"],
  ] as const;
  for (const [i, [show, layout, want]] of cases.entries()) {
    const dir = writeAppdata(`read-aloud-migration-${i}`,
      `UiLanguage = en\nRestoreSession = false\nCheckForUpdates = false\nOfflineMode = true\nToolbarShowReadAloud = ${show}\nToolbarCustomLayout = ${layout}\n`);
    const {proc, client} = await launchControlled(["-appdata", dir, pdf], {saveSettings: true});
    try {
      await client.waitForRenderIdle();
      const st = await openDialog(client);
      expectEq(st.toolbar.join(" "), (want || DEFAULT_LAYOUT).split(" ").filter(n => n !== "CmdToggleAIChat").join(" "), `migrating show=${show}, layout='${layout}'`);
      await dlg(client, "cancel");
      await waitSaved(dir, want, "after migration");
      await pollUntil(() => readFileSync(join(dir, "SumatraPDF-settings.txt"), "utf8"),
        (text) => !/^\s*ToolbarShowReadAloud\s*=/im.test(text),
        {error: () => "old Read Aloud switch survived migration"});
    } finally { client.close(); await killAndWait(proc); }
  }
  console.log("PASS: seven Read Aloud migration cases preserve the prior visible layout and hidden AI selection");
}

async function checkTabButtons(client: ControlClient, frame: number, appdata: string) {
  let st = await openDialog(client);
  st = await mustDlg(client, "seltoolbar", st.toolbar.indexOf("CmdOpenFile"));
  for (const name of tabButtons) {
    if (!st.available.includes(name)) throw new Error(`missing optional button ${name}`);
    await mustDlg(client, "selavail", st.available.indexOf(name));
    st = await mustDlg(client, "add");
  }
  await dlg(client, "ok");
  const want = DEFAULT_LAYOUT.replace("CmdOpenFile", "CmdOpenFile " + tabButtons.join(" "));
  await waitSaved(appdata, want, "after adding tab navigation");
  await waitToolbar(
    client,
    "tab navigation out of order",
    (c) => c.slice(1, 1 + tabButtons.length).join() === tabButtons.join(),
  );

  const toolbar = USE_NG ? frame : findChildByClass(frame, "SUMATRA_VIRT_TOOLBAR");
  if (!toolbar) throw new Error("customize-toolbar: toolbar window not found");
  async function click(name: string) {
    const button = await pollUntil(
      async () => {
        const raw = String((await client.request(ControlCommand.TestToolbarButtons, []))[1]);
        const line = raw.split("\n").find((l) => l.includes(` cmd=${cmdId(name)} hidden=0 `));
        const m = /rect=(\d+),(\d+),(\d+),(\d+)/.exec(line ?? "");
        return m && +m[3]! > +m[1]! && +m[4]! > +m[2]!
          ? { x: Math.floor((+m[1]! + +m[3]!) / 2), y: Math.floor((+m[2]! + +m[4]!) / 2) }
          : null;
      },
      Boolean,
      { error: `no visible bounds for ${name}` },
    );
    if (!button) throw new Error(`missing ${name}`);
    if (USE_NG) await ngInput(client, ["click", button.x, button.y, 0, 0]);
    else await clickAt(toolbar, button.x, button.y);
  }
  // Two documents plus Home distinguish the directions and exercise wraparound.
  const home = await client.request(ControlCommand.TestInvokeCommand, ["CmdGoToHomePage"]);
  if (home[0] !== 0) throw new Error(`customize-toolbar: could not activate Home: ${home[1]}`);
  await pollUntil(() => client.selectTab(), t => t.count === 3 && t.idx === 0, {
    error: t => `expected Home and two documents, selected ${t.idx} of ${t.count}`,
  });
  await client.selectTab(1);
  for (const [name, idx] of [
    ["CmdPrevTab", 0],
    ["CmdPrevTab", 2],
    ["CmdNextTab", 0],
  ] as const) {
    await click(name);
    await pollUntil(
      () => client.selectTab(),
      (t) => t.count === 3 && t.idx === idx,
      {
        error: (t) => `${name} expected tab ${idx}, got ${t.idx} of ${t.count}`,
      },
    );
  }
  await click("CmdTabOverview");
  const { palette } = await waitForPalette(client, frame);
  await pollUntil(
    () => paletteState(client),
    (p) => p.open && p.thumb === 1 && p.rendered === 2,
    { error: (p) => `Open Tabs Overview on Home: ${p.raw}` },
  );
  postMessage(palette, WM_KEYDOWN, VK_ESCAPE, 0);
  await pollUntil(
    () => paletteState(client),
    (p) => !p.open,
    { error: (p) => `tab overview still open: ${p.raw}` },
  );
  await click("CmdNavigateTabs");
  await pollUntil(
    () => paletteState(client),
    (p) => p.open && p.items >= 2 && p.queryLen > 0,
    {
      error: (p) => `Navigate Tabs did not open the tab picker on Home: ${p.raw}`,
    },
  );
}

export async function testit(): Promise<void> {
  const pdf = tmpPath("customize-toolbar.pdf");
  writeFileSync(
    pdf,
    assemblePdf([
      `<< /Type /Catalog /Pages 2 0 R >>`,
      `<< /Type /Pages /Count 1 /Kids [3 0 R] >>`,
      `<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] >>`,
    ]),
    "latin1",
  );
  await checkReadAloudMigration(pdf);
  const settings = ["EnableAI = true", "UiLanguage = en", "RestoreSession = false", "ShowStartPage = false",
    "ShowTips = false", "CheckForUpdates = false", "UseTabs = true", "NoHomeTab = false"].join("\n");
  // OfflineMode is a process-wide policy applied at startup; changing the
  // saved value does not change the running policy until the next launch.
  // Use two fresh, isolated profiles to test both states without invoking AI.
  const onlineApp = await launchControlled(
    ["-appdata", writeAppdata("customize-toolbar-online", settings + "\nOfflineMode = false"), pdf],
    { saveSettings: true },
  );
  try {
    await onlineApp.client.waitForRenderIdle();
    const policy = await onlineApp.client.request(ControlCommand.TestGetPolicies);
    if (!String(policy[1]).includes("offline=0")) throw new Error(`expected online policy in positive fixture: ${policy[1]}`);
    const online = await openDialog(onlineApp.client);
    if (!online.available.includes("CmdToggleAIChat")) {
      throw new Error(`customize-toolbar: AI Chat not available with explicit opt-in and offline mode disabled: ${online.available.join(" ")}`);
    }
    await dlg(onlineApp.client, "cancel");
    console.log("PASS: optional AI button available with explicit opt-in in a fresh non-offline process");
  } finally {
    onlineApp.client.close();
    await killAndWait(onlineApp.proc);
  }
  const appdata = writeAppdata("customize-toolbar-appdata", settings + "\nOfflineMode = true");

  const second = tmpPath("customize-toolbar-second.pdf");
  copyFileSync(pdf, second);
  const { proc, client, frame } = await launchControlled(["-appdata", appdata, pdf, second], { saveSettings: true });
  try {
    await client.waitForRenderIdle();
    const before = await toolbarCmds(client);
    if (!before.includes("CmdPrint") || before.indexOf("CmdFindFirst") < before.indexOf("CmdZoomIn")) {
      throw new Error(`customize-toolbar: unexpected standard toolbar: ${before.join(" ")}`);
    }

    // the dialog starts on the toolbar as it is; what is not on it can be added
    let st = await openDialog(client);
    expectEq(st.toolbar.join(" "), DEFAULT_LAYOUT, "the dialog's toolbar list");
    expectEq(st.layout, "", "the default layout's value");
    for (const name of ["|", "CmdGoToPrevChapter", "CmdGoToNextChapter", "CmdToggleSidebar", "CmdToggleReadAloud", ...tabButtons]) {
      if (!st.available.includes(name)) {
        throw new Error(`customize-toolbar: '${name}' is not among the available buttons: ${st.available.join(" ")}`);
      }
    }
    // The global offline switch takes precedence over EnableAI in SteadfastPDF.
    if (st.available.includes("CmdToggleAIChat") || st.toolbar.includes("CmdToggleAIChat")) {
      throw new Error("customize-toolbar: AI Chat is exposed while OfflineMode is enabled");
    }
    const policy = await client.request(ControlCommand.TestGetPolicies);
    if (!String(policy[1]).includes("offline=1")) throw new Error(`expected offline policy in negative fixture: ${policy[1]}`);
    console.log("PASS: optional AI button hidden with OfflineMode despite saved opt-in");
    if (st.available.includes("CmdPrint")) {
      throw new Error("customize-toolbar: Print is available although it is on the toolbar");
    }

    // Optional Read Aloud addition and removal must be sufficient on their own.
    await mustDlg(client, "selavail", st.available.indexOf("CmdToggleReadAloud"));
    st = await mustDlg(client, "add");
    await mustDlg(client, "apply");
    await waitSaved(appdata, st.layout, "after adding Read Aloud");
    await waitToolbar(client, "Read Aloud stayed hidden", (c) => c.includes("CmdToggleReadAloud"));
    await mustDlg(client, "seltoolbar", st.toolbar.indexOf("CmdToggleReadAloud"));
    st = await mustDlg(client, "remove");
    await mustDlg(client, "apply");
    await waitSaved(appdata, "", "after removing Read Aloud");
    await waitToolbar(client, "Read Aloud stayed visible", (c) => c.join() === before.join());

    // Cancel throws the changes away
    await mustDlg(client, "seltoolbar", st.toolbar.indexOf("CmdOpenFile"));
    await mustDlg(client, "remove");
    if (await dlg(client, "cancel")) {
      throw new Error("customize-toolbar: Cancel did not close the dialog");
    }
    await waitToolbar(client, "Cancel changed the toolbar", (c) => c.join() === before.join());

    // remove Print, move Find before Zoom In, add Toggle Sidebar after Open
    st = await openDialog(client);
    st = await mustDlg(client, "seltoolbar", st.toolbar.indexOf("CmdPrint"));
    st = await mustDlg(client, "remove");
    if (st.toolbar.includes("CmdPrint") || !st.available.includes("CmdPrint")) {
      throw new Error("customize-toolbar: Remove did not move Print to the available buttons");
    }
    st = await mustDlg(client, "seltoolbar", st.toolbar.indexOf("CmdFindFirst"));
    await mustDlg(client, "up");
    st = await mustDlg(client, "up");
    st = await mustDlg(client, "seltoolbar", st.toolbar.indexOf("CmdOpenFile"));
    st = await mustDlg(client, "selavail", st.available.indexOf("CmdToggleSidebar"));
    st = await mustDlg(client, "add");
    const want =
      "CmdOpenFile CmdToggleSidebar | PageInfo CmdGoToPrevPage CmdGoToNextPage | " +
      "CmdNavigateBack CmdNavigateForward | CmdToggleAutoOcr | " +
      "CmdZoomFitWidthAndContinuous CmdZoomFitPageAndSinglePage CmdRotateLeft CmdRotateRight " +
      "CmdZoomOut CmdZoomCustom CmdFindFirst CmdZoomIn | | CmdToggleEditPDF";
    expectEq(st.layout, want, "the layout after Remove / Move Up / Add");

    // OK: the toolbar changes right away and the layout is saved
    if (await dlg(client, "ok")) {
      throw new Error("customize-toolbar: OK did not close the dialog");
    }
    const after = await waitToolbar(
      client,
      "OK did not rebuild the toolbar",
      (c) => !c.includes("CmdPrint") && c.includes("CmdToggleSidebar"),
    );
    if (after.indexOf("CmdFindFirst") > after.indexOf("CmdZoomIn")) {
      throw new Error(`customize-toolbar: Find did not move before Zoom In: ${after.join(" ")}`);
    }
    if (after.indexOf("CmdToggleSidebar") !== after.indexOf("CmdOpenFile") + 1) {
      throw new Error(`customize-toolbar: Toggle Sidebar is not after Open: ${after.join(" ")}`);
    }
    await waitSaved(appdata, want, "after OK");

    // reopened, it shows the saved layout; Reset to Default and Apply write "" back
    st = await openDialog(client);
    expectEq(st.toolbar.join(" "), want, "the reopened dialog's toolbar list");
    st = await mustDlg(client, "reset");
    expectEq(st.toolbar.join(" "), DEFAULT_LAYOUT, "the toolbar list after Reset to Default");
    await mustDlg(client, "apply");
    await waitToolbar(client, "Apply after Reset did not restore the toolbar", (c) => c.join() === before.join());
    await waitSaved(appdata, "", "after Reset to Default");
    if (await dlg(client, "ok")) {
      throw new Error("customize-toolbar: OK did not close the dialog");
    }
    console.log(`  Remove / Move Up / Add + OK: toolbar and ToolbarCustomLayout updated ✓`);
    console.log(`  Reset to Default writes "" back; Cancel changes nothing ✓`);
    await checkTabButtons(client, frame, appdata);
  } finally {
    client.close();
    await killAndWait(proc);
  }
}

if (import.meta.main) {
  await runStandalone(testit);
}
