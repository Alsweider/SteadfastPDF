import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { cmdId, usePreparedTestExe } from "./util";
import { captureWindowToPng, killAndWait, launchControlled, sendCommand } from "./win-automation";
import { enumWindows, getWindowPid, getWindowText, isWindowVisible, getForegroundWindow, getWindowRect, setForegroundWindow, sleep } from "./winapi";

const edition = process.env.EDITION ?? "app";
const exe = process.env.SUMATRA_TEST_EXE;
if (!exe) throw Error("Missing packaged executable");
usePreparedTestExe(exe);
const out = resolve("visual-pr31-arabic-screen");
mkdirSync(out, { recursive: true });
const dir = mkdtempSync(join(tmpdir(), "steadfast-de-review-"));
const observations: string[] = [];
const failures: string[] = [];

function windows(pid: number) {
  const found: { hwnd: number; title: string }[] = [];
  enumWindows((hwnd) => {
    if (getWindowPid(hwnd) === pid && isWindowVisible(hwnd)) found.push({ hwnd, title: getWindowText(hwnd) });
    return true;
  });
  return found;
}

async function capture(pid: number, tag: string, match: RegExp, fallback?: number) {
  const end = Date.now() + 7000;
  let found: ReturnType<typeof windows> = [];
  while (Date.now() < end) {
    found = windows(pid);
    const target = found.find((item) => match.test(item.title));
    if (target) {
      await sleep(350);
      if (!captureWindowToPng(target.hwnd, join(out, tag + ".png"))) throw Error("Capture failed: " + tag);
      setForegroundWindow(target.hwnd);
      await sleep(600);
      const foreground = getForegroundWindow();
      if (foreground !== target.hwnd) throw Error("Target not foreground; cannot trust screen capture");
      const r = getWindowRect(target.hwnd);
      const path = join(out, tag + "-desktop.png").replace(/'/g, "''");
      const captureScreen = [
        "Add-Type -AssemblyName System.Drawing",
        `$bmp = New-Object Drawing.Bitmap ${r.right - r.left}, ${r.bottom - r.top}`,
        "$g = [Drawing.Graphics]::FromImage($bmp)",
        `$g.CopyFromScreen(${r.left}, ${r.top}, 0, 0, $bmp.Size)`,
        `$bmp.Save('${path}', [Drawing.Imaging.ImageFormat]::Png)`,
        "$g.Dispose()",
        "$bmp.Dispose()",
      ].join("; ");
      const result = Bun.spawnSync(["powershell.exe", "-NoProfile", "-NonInteractive", "-Command", "$ErrorActionPreference='Stop'; " + captureScreen]);
      if (result.exitCode !== 0) throw Error(result.stderr.toString());
      observations.push(tag + ": " + target.title);
      return;
    }
    await sleep(150);
  }
  if (fallback) captureWindowToPng(fallback, join(out, tag + "-frame.png"));
  throw Error(tag + ": Baseline window title not observed; windows " + JSON.stringify(found));
}

async function exercise(lang: string, tag: string, cmd: string, title: RegExp) {
  const profile = join(dir, tag);
  mkdirSync(profile);
  const started = await launchControlled(["-lang", lang, "-appdata", profile, resolve("docs/test/attach.pdf")]);
  try {
    await started.client.waitForRenderIdle();
    sendCommand(started.frame, cmdId(cmd));
    await capture(started.proc.pid!, tag, title, started.frame);
  } finally {
    started.client.close();
    await killAndWait(started.proc);
  }
}

for (const [lang, tag, cmd, title] of [
  ["ar", "ar-ocr-engine", "CmdChooseOcrEngine", /OCR|اختيار|الضوئي/iu],
] as const) {
  try { await exercise(lang, tag, cmd, title); } catch (e) { failures.push(String(e)); }
}

rmSync(dir, { recursive: true, force: true, maxRetries: 3 });
const report = [edition, ...observations, ...failures].join("\n");
console.log(report);
writeFileSync(join(out, "observations.txt"), report);
if (failures.length) process.exitCode = 1;
