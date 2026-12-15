// #5979: UI created or retained on a high-DPI monitor must use the new
// monitor's fonts after the frame moves to a lower-DPI monitor.
import { join } from "node:path";
import { IS_MAC } from "./host.ts";
import { cmdId, dpiRequest, requireDpiShrank, ROOT, runStandalone, waitForDpiFrame, writeAppdata } from "./util.ts";
import { killAndWait, launchControlled, sendCommandSync } from "./win-automation.ts";

function mark(step: string): void {
  console.log(`[issue-5979] ${step}`);
}

function toggleTo150(frame: number): void {
  mark("toggle to 150%: system -> 125% (SendMessage start)");
  sendCommandSync(frame, cmdId("CmdDebugToggleDpiOverride"));
  mark("toggle to 150%: system -> 125% (SendMessage returned)");
  mark("toggle to 150%: 125% -> 150% (SendMessage start)");
  sendCommandSync(frame, cmdId("CmdDebugToggleDpiOverride"));
  mark("toggle to 150%: 125% -> 150% (SendMessage returned)");
}

function toggleTo75(frame: number): void {
  mark("toggle to 75%: 150% -> 75% (SendMessage start)");
  sendCommandSync(frame, cmdId("CmdDebugToggleDpiOverride"));
  mark("toggle to 75%: 150% -> 75% (SendMessage returned)");
}

export async function testit(): Promise<void> {
  if (IS_MAC) {
    console.log("SKIP issue-5979: per-monitor DPI uses a Win32 hidden window and WM_DPICHANGED");
    return;
  }
  const dir = writeAppdata(
    "issue-5979",
    "UiLanguage = en\nCheckForUpdates = false\nRestoreSession = false\nShowToc = true\nSearchUIFloating = true\n",
  );

  mark("home: launchControlled start");
  const home = await launchControlled(["-appdata", dir]);
  mark("home: launchControlled returned");
  try {
    mark('home: dpiRequest("hidden") start');
    await dpiRequest(home.client, "hidden");
    mark('home: dpiRequest("hidden") returned');
    toggleTo150(home.frame);
    mark("home: waitForDpiFrame(144) start");
    const high = await waitForDpiFrame(home.client, 144, (s) => (s.home ?? 0) > 0 && (s.tocEdit ?? 0) > 0);
    mark("home: waitForDpiFrame(144) returned");
    toggleTo75(home.frame);
    mark("home: waitForDpiFrame(72) start");
    const low = await waitForDpiFrame(home.client, 72, (s) => (s.home ?? 0) > 0 && (s.tocEdit ?? 0) > 0);
    mark("home: waitForDpiFrame(72) returned");

    requireDpiShrank("Home search", high.fields.home ?? 0, low.fields.home ?? 0);
    requireDpiShrank("Bookmarks icon", high.fields.tocIcon ?? 0, low.fields.tocIcon ?? 0);
    requireDpiShrank("Bookmarks search", high.fields.tocEdit ?? 0, low.fields.tocEdit ?? 0);
  } finally {
    mark("home: cleanup start");
    home.client.close();
    await killAndWait(home.proc);
    mark("home: cleanup returned");
  }

  const pdf = join(ROOT, "ext", "a-zlib", "zlib.3.pdf");
  mark("find: launchControlled start");
  const find = await launchControlled(["-appdata", dir, pdf]);
  mark("find: launchControlled returned");
  try {
    mark("find: waitForRenderIdle start");
    await find.client.waitForRenderIdle();
    mark("find: waitForRenderIdle returned");
    toggleTo150(find.frame);
    mark("find: CmdFindFirst SendMessage start");
    sendCommandSync(find.frame, cmdId("CmdFindFirst"));
    mark("find: CmdFindFirst SendMessage returned");
    // This creates the panel when Claude and WebView2 are available; the DPI
    // assertions below stay optional so hosted runners without them can pass.
    mark("find: CmdAIChatWithClaudeCode SendMessage start");
    sendCommandSync(find.frame, cmdId("CmdAIChatWithClaudeCode"));
    mark("find: CmdAIChatWithClaudeCode SendMessage returned");
    mark("find: waitForDpiFrame(144) start");
    const high = await waitForDpiFrame(find.client, 144, (s) => (s.find ?? 0) > 0);
    mark("find: waitForDpiFrame(144) returned");
    toggleTo75(find.frame);
    mark("find: waitForDpiFrame(72) start");
    const low = await waitForDpiFrame(find.client, 72, (s) => (s.find ?? 0) > 0);
    mark("find: waitForDpiFrame(72) returned");
    requireDpiShrank("floating Find", high.fields.find ?? 0, low.fields.find ?? 0);
    if ((high.fields.aiInput ?? 0) > 0 || (low.fields.aiInput ?? 0) > 0) {
      requireDpiShrank("AI chat label", high.fields.aiLabel ?? 0, low.fields.aiLabel ?? 0);
      requireDpiShrank("AI chat input", high.fields.aiInput ?? 0, low.fields.aiInput ?? 0);
      requireDpiShrank("AI chat checkbox", high.fields.aiCheckbox ?? 0, low.fields.aiCheckbox ?? 0);
    }
  } finally {
    mark("find: cleanup start");
    find.client.close();
    await killAndWait(find.proc);
    mark("find: cleanup returned");
  }
  mark("test completed");
}

if (import.meta.main) {
  await runStandalone(testit);
}
