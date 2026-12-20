import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { cmdId } from "./util";
import { captureWindowToPng, killAndWait, launchControlled, sendCommand } from "./win-automation";
import { enumWindows, getWindowPid, getWindowText, isWindowVisible, sendMessage, sleep } from "./winapi";

const edition = process.env.EDITION ?? "app";
const exe = process.env.SUMATRA_TEST_EXE;
if (!exe) throw Error("Missing packaged executable");
const out = resolve("visual-pr29");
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
      observations.push(tag + ": " + target.title);
      return;
    }
    await sleep(150);
  }
  if (fallback) captureWindowToPng(fallback, join(out, tag + "-frame.png"));
  throw Error(tag + ": German window title not observed; windows " + JSON.stringify(found));
}

async function exercise(tag: string, cmd: string, title: RegExp) {
  const profile = join(dir, tag);
  mkdirSync(profile);
  const started = await launchControlled(["-lang", "de", "-appdata", profile, resolve("docs/test/attach.pdf")]);
  try {
    await started.client.waitForRenderIdle();
    sendCommand(started.frame, cmdId(cmd));
    await capture(started.proc.pid!, tag, title, started.frame);
  } finally {
    started.client.close();
    await killAndWait(started.proc);
  }
}

for (const [tag, cmd, title] of [
  ["pdf-page-numbers", "CmdPdfAddPageNumbers", /Seitenzahlen hinzufügen/i],
  ["ocr-engine", "CmdChooseOcrEngine", /Programm für Texterkennung auswählen/i],
] as const) {
  try { await exercise(tag, cmd, title); } catch (e) { failures.push(String(e)); }
}

const installDir = join(dir, "not-installed");
const profile = join(dir, "installer-profile");
mkdirSync(profile);
const installer = Bun.spawn([exe, "-lang", "de", "-appdata", profile, "-install", "-d", installDir], {
  stdout: "ignore", stderr: "ignore",
});
try {
  await capture(installer.pid!, "installer", /SteadfastPDF.*installier/i);
  const win = windows(installer.pid!).find((item) => /SteadfastPDF.*installier/i.test(item.title));
  if (win) {
    // WM_SYSCHAR for Alt+O. Do not activate Install or confirm any action.
    sendMessage(win.hwnd, 0x0106, "o".charCodeAt(0), 0x20000001);
    await sleep(600);
    captureWindowToPng(win.hwnd, join(out, "installer-options.png"));
  }
} catch (e) {
  failures.push(String(e));
} finally {
  await killAndWait(installer);
}
rmSync(dir, { recursive: true, force: true, maxRetries: 3 });
const report = [edition, ...observations, ...failures].join("\n");
console.log(report);
writeFileSync(join(out, "observations.txt"), report);
if (failures.length) process.exitCode = 1;
