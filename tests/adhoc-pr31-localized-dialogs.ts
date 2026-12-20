import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { cmdId, usePreparedTestExe } from "./util";
import { captureWindowToPng, killAndWait, launchControlled, sendCommand } from "./win-automation";
import { enumWindows, getWindowPid, getWindowText, isWindowVisible, sendMessage, sleep } from "./winapi";

const edition = process.env.EDITION ?? "app";
const exe = process.env.SUMATRA_TEST_EXE;
if (!exe) throw Error("Missing packaged executable");
usePreparedTestExe(exe);
const out = resolve("visual-pr31");
mkdirSync(out, { recursive: true });
const dir = mkdtempSync(join(tmpdir(), "steadfast-localized-review-"));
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
  throw Error(tag + ": Localized window title not observed; windows " + JSON.stringify(found));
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

for (const [lang, pages, ocr] of [
  ["de", /Seitenzahlen hinzufügen/i, /Programm für Texterkennung auswählen/i],
  ["fr", /Ajouter des numéros de page/i, /Choisir le moteur OCR/i],
  ["ja", /ページ番号を追加/u, /OCRエンジンを選択/u],
  ["ar", /إضافة أرقام الصفحات/u, /اختيار محرّك التعرّف الضوئي على الحروف/u],
] as const) {
  for (const [tag, cmd, title] of [
    ["pdf-page-numbers", "CmdPdfAddPageNumbers", pages],
    ["ocr-engine", "CmdChooseOcrEngine", ocr],
  ] as const) {
    try { await exercise(lang, lang + "-" + tag, cmd, title); } catch (e) { failures.push(String(e)); }
  }
}

rmSync(dir, { recursive: true, force: true, maxRetries: 3 });
const report = [edition, ...observations, ...failures].join("\n");
console.log(report);
writeFileSync(join(out, "observations.txt"), report);
if (failures.length) process.exitCode = 1;
