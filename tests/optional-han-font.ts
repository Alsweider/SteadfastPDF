// Test the real explicit download command, cancellation, integrity checks,
// and offline import/lookup. No external server or user's font cache is used.
import { createHash } from "node:crypto";
import { existsSync, mkdirSync, readFileSync, readdirSync, rmSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { ControlCommand } from "./control.ts";
import { ROOT, USE_NG, pollUntil, runStandalone, tmpPath, writeAppdata } from "./util.ts";
import { launchControlled, killAndWait, pressEnter, pressEscape } from "./win-automation.ts";
import { WM_COMMAND, captureWindowToPng, getWindowText, postMessage, sleep, waitForTopWindow } from "./winapi.ts";

const font = join(ROOT, "ext/mupdf/resources/fonts/han/SourceHanSerif-Regular.ttc");
const sha = "726980979562d058e54c0de8feed0fef24b97262161d6fe9a48ed9beed5da887";
const digest = (data: Uint8Array) => createHash("sha256").update(data).digest("hex");

export async function testit(): Promise<void> {
  if (process.platform !== "win32") throw new Error("optional-han-font needs Windows GUI automation");
  const dir = tmpPath("optional-han-font");
  rmSync(dir, { recursive: true, force: true });
  const cache = join(dir, "cache"); mkdirSync(cache, { recursive: true });
  const dest = join(cache, "SourceHanSerif-Regular-0b6b.ttc");
  const good = readFileSync(font);
  if (good.length !== 24810724 || digest(good) !== sha) throw new Error("Han fixture does not match pinned font");
  const bad = Buffer.from(good); bad[42] = bad[42]! ^ 1;
  const badPath = join(dir, "bad.ttc"); writeFileSync(badPath, bad);
  let served = bad, requests = 0;
  const server = Bun.serve({ hostname: "127.0.0.1", port: 0, fetch(request) {
    if (new URL(request.url).pathname !== "/SourceHanSerif-Regular.ttc") throw new Error(`unexpected font URL ${request.url}`);
    requests++; return new Response(served);
  }});
  const env = { SUMATRA_FONT_URL_BASE: `http://127.0.0.1:${server.port}`, SUMATRA_FONT_CACHE: cache };
  const appdata = writeAppdata("optional-han-font", "UiLanguage = en\nCheckForUpdates = false\nRestoreSession = false\n");
  async function launch() { return launchControlled(["-appdata", appdata], { env }); }
  let app = await launch();
  const probe = async (action: string, path = "") => {
    const r = await app.client.request(ControlCommand.TestOptionalHanFont, [action,path]);
    if (r[0] !== 0) throw new Error(`font probe ${action}: ${r}`);
    return String(r[1]);
  };
  async function chooseManager(choice: "Cancel" | "Download from website", installed: boolean) {
    const r = await app.client.request(ControlCommand.TestInvokeCommand, ["CmdManageOptionalFonts"]);
    if (r[0] !== 0) throw new Error("font manager command failed");
    const dlg = await waitForTopWindow(app.proc.pid!, "#32770", 8000);
    if (!dlg || getWindowText(dlg) !== "Additional fonts") throw new Error("font manager dialog missing");
    // Query the actual native HWND, not the UIA desktop root (which can be
    // inaccessible in a headless Windows agent). Native TaskDialog text can
    // be a SysLink or another control; enumerate the entire hierarchy.
    const expected = installed ? "Source Han Serif is installed." : "Source Han Serif is not installed.";
    const script = `
$ErrorActionPreference = 'Stop'
Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
public static class FontDialogProbe {
    public class Element {
        public IntPtr Handle;
        public string Class;
        public string Text;
        public int Id;
        public bool Enabled;
    }
    private delegate bool Visit(IntPtr hwnd, IntPtr context);
    [DllImport("user32.dll")] private static extern bool EnumChildWindows(IntPtr hwnd, Visit cb, IntPtr context);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] private static extern int GetClassName(IntPtr hwnd, StringBuilder name, int max);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] private static extern IntPtr SendMessageTimeout(IntPtr hwnd, uint message, IntPtr wparam, StringBuilder text, uint flags, uint timeout, out IntPtr result);
    [DllImport("user32.dll")] private static extern int GetDlgCtrlID(IntPtr hwnd);
    [DllImport("user32.dll")] private static extern bool IsWindowEnabled(IntPtr hwnd);
    [DllImport("user32.dll", SetLastError=true)] public static extern bool PostMessage(IntPtr hwnd, uint message, IntPtr wParam, IntPtr lParam);
    public static Element[] Read(IntPtr dialog) {
        var result = new List<Element>();
        EnumChildWindows(dialog, (child, unused) => {
            var cls = new StringBuilder(128);
            GetClassName(child, cls, cls.Capacity);
            var text = new StringBuilder(4096);
            IntPtr ignored; // Windows PowerShell 5.1 uses the older C# compiler.
            SendMessageTimeout(child, 0x000D, (IntPtr)text.Capacity, text, 2, 200, out ignored);
            result.Add(new Element { Handle=child, Class=cls.ToString(), Text=text.ToString(),
                                     Id=GetDlgCtrlID(child), Enabled=IsWindowEnabled(child) });
            return true;
        }, IntPtr.Zero);
        return result.ToArray();
    }
}
'@
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
$A = [System.Windows.Automation.AutomationElement]
$handle = [IntPtr]${dlg}
[uint32]$owner = 0
[void][FontDialogProbe]::GetWindowThreadProcessId($handle, [ref]$owner)
if ($owner -ne ${app.proc.pid!}) { throw 'Font manager window belongs to a different process' }
$seen = @()
$button = $null
for ($i = 0; $i -lt 40 -and -not $button; $i++) {
  $controls = [FontDialogProbe]::Read($handle)
  $seen = @($controls | ForEach-Object { "$($_.Class) id=$($_.Id) [$($_.Text)]" })
  $text = ($controls | ForEach-Object { $_.Text }) -join " "
  $buttons = @{}
  foreach ($e in $controls) {
    if ($e.Class -eq 'Button' -and $e.Enabled -and $e.Text) {
      $buttons[$e.Text.Replace('&', '').Trim()] = $e
    }
  }
  if (-not $text.Contains('${expected}')) {
    try {
      $root = $A::FromHandle($handle)
      $names = @($root.FindAll([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition) | ForEach-Object { $_.Current.Name })
      $text += " " + ($names -join " ")
      $seen += $names
    } catch { $seen += $_.Exception.Message }
  }
  if ($text.Contains('${expected}') -and $buttons.ContainsKey('Download from website') -and
      $buttons.ContainsKey('Install...') -and $buttons.ContainsKey('Cancel')) {
    $button = $buttons['${choice}']
    break
  }
  Start-Sleep -Milliseconds 250
}
if (-not $button) { throw "Font manager incomplete: $($seen -join ' | ')" }
# TDM_CLICK_BUTTON invokes the actual observed TaskDialog button ID, including
# the negative custom IDs used by the NG native prompt implementation.
if (-not [FontDialogProbe]::PostMessage($handle, 0x0466, [IntPtr]$button.Id, [IntPtr]::Zero)) {
  throw 'Could not click the verified native TaskDialog button'
}
Write-Output 'PASS font manager status and enabled choices'
`;
    const child = Bun.spawn(["powershell.exe", "-NoProfile", "-NonInteractive", "-Command", script],
      { stdout: "pipe", stderr: "pipe" });
    // Do not allow an unresponsive automation provider to hang a CI job.
    let timedOut = false;
    const timeout = setTimeout(() => { timedOut = true; child.kill(); }, 40_000);
    const [exit, stdout, stderr] = await Promise.all([
      child.exited, new Response(child.stdout).text(), new Response(child.stderr).text()
    ]).finally(() => clearTimeout(timeout));
    const output = stdout + stderr;
    if (timedOut || exit !== 0 || !output.includes("PASS font manager status and enabled choices")) {
      const screenshot = join(dir, "font-dialog-diagnostic.png");
      if (captureWindowToPng(dlg, screenshot)) {
        const png = readFileSync(screenshot);
        // Only this synthetic test dialog, not the desktop or personal data.
        if (png.length <= 48000) console.log("FONT_DIALOG_PNG_BASE64=" + png.toString("base64"));
      }
      throw new Error(`font manager native control inspection failed: ${timedOut ? "timed out: " : ""}${output}`);
    }
    console.log("PASS font manager status and enabled choices");
  }
  async function answerDownload(yes: boolean, fromManager = false) {
    if (fromManager) {
      await chooseManager("Download from website", false);
    } else {
      const r = await app.client.request(ControlCommand.TestInvokeCommand, ["CmdDownloadOptionalHanFont"]);
      if (r[0] !== 0) throw new Error("download command failed");
    }
    if (USE_NG) {
      await sleep(350);
      if (yes) await pressEnter(app.frame); else await pressEscape(app.frame);
    } else {
      const dlg = await waitForTopWindow(app.proc.pid!, "#32770", 6000);
      if (!dlg) throw new Error("no explicit download confirmation");
      postMessage(dlg, WM_COMMAND, yes ? 6 : 7, 0);
    }
  }
  async function waitRequest(n: number) {
    await pollUntil(async () => requests, v => v === n, { timeoutMs: 20000, error: v => `requests ${v}, expected ${n}` });
  }
  async function waitPartsGone() {
    await pollUntil(async () => readdirSync(cache).filter(x=>x.endsWith(".part")).length, n=>n===0,
      { timeoutMs: 20000, error: n=>`${n} temporary font files remain` });
    await sleep(800);
  }
  try {
    if (await probe("archive") !== "complete=1") throw new Error("embedded font catalogue incomplete");
    if (await probe("probe") !== "bytes=0" || requests !== 0 || existsSync(dest)) throw new Error("missing Han automatically fetched");
    console.log("PASS missing optional font: no automatic request");
    await chooseManager("Cancel", false); await sleep(400);
    if (requests !== 0 || existsSync(dest)) throw new Error("closing font manager initiated download");
    await answerDownload(false, true); await sleep(700);
    if (requests !== 0 || existsSync(dest)) throw new Error("cancelled consent initiated download");
    await answerDownload(true, true); await waitRequest(1); await waitPartsGone();
    if (existsSync(dest) || await probe("installed") !== "installed=0") throw new Error("same-size corrupt font was installed");
    console.log("PASS explicit cancellation and same-size corrupted response rejection");
    served = good;
    await answerDownload(true); await waitRequest(2);
    await pollUntil(async () => await probe("installed"), s=>s === "installed=1", { timeoutMs: 25000, error: s=>`verified font not installed: ${s}` });
    if (digest(readFileSync(dest)) !== sha) throw new Error("downloaded font digest mismatch");
    await chooseManager("Cancel", true); await sleep(400);
    // New process proves the verified cache serves the actual loader, no network.
    app.client.close(); await killAndWait(app.proc); app = await launch();
    if (await probe("probe") !== "bytes=24810724" || requests !== 2) throw new Error("verified cache wasn't used offline");
    if (await probe("import", badPath) !== "imported=0" || digest(readFileSync(dest)) !== sha) throw new Error("invalid offline import damaged valid cache");
    rmSync(dest);
    if (await probe("import", font) !== "imported=1" || digest(readFileSync(dest)) !== sha || requests !== 2) throw new Error("offline import failed or contacted server");
    app.client.close(); await killAndWait(app.proc); app = await launch();
    if (await probe("probe") !== "bytes=24810724" || requests !== 2) throw new Error("offline imported font not usable by loader");
    console.log("PASS confirmed download, SHA-256, offline import, and subsequent local font lookup");
  } finally { app.client.close(); await killAndWait(app.proc); server.stop(true); }
}
if (import.meta.main) await runStandalone(testit);
