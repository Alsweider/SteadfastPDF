// Both toolbar sections wrap in narrow windows (#6822). Button coordinates
// are relative to the toolbar in the original app and to the frame in ng.
import assert from "node:assert/strict";
import { join } from "node:path";
import { type ControlClient, ControlCommand } from "./control.ts";
import { pollUntil, ROOT, runStandalone, tmpPath, USE_NG, writeAppdata } from "./util.ts";
import { killAndWait, launchControlled } from "./win-automation.ts";
import { captureWindowToPng, findChildWindow, getWindowRect, getWorkArea, moveWindow, sleep } from "./winapi.ts";

async function readToolbar(client: ControlClient) {
  const [code, text] = await client.request(ControlCommand.TestToolbarButtons, []);
  assert.equal(code, 0, String(text));
  const raw = String(text);
  const host = /^host dx=(\d+) dy=(\d+) overlay=(\d)(?: x=(-?\d+) y=(-?\d+))?/m.exec(raw);
  assert(host, "no toolbar bounds");
  const x = Number(host[4] ?? 0);
  const y = Number(host[5] ?? 0);
  const buttons = [];
  const mainButtons = [];
  for (const line of raw.split("\n")) {
    if (line.startsWith("idx=") && !line.includes(" hidden=1 ") && !line.includes(" cmd=0 ")) {
      const m = /cmd=(\d+) hidden=0 rect=(-?\d+),(-?\d+),(-?\d+),(-?\d+)/.exec(line);
      assert(m, line);
      mainButtons.push({ cmd: +m[1]!, left: +m[2]! - x, top: +m[3]! - y, right: +m[4]! - x, bottom: +m[5]! - y });
    }
    if (!line.startsWith("annotation-idx=") || line.includes(" hidden=1 ") || line.includes(" cmd=0 ")) continue;
    const m = /cmd=(\d+) hidden=0 enabled=\d rect=(-?\d+),(-?\d+),(-?\d+),(-?\d+)/.exec(line);
    assert(m, line);
    buttons.push({ cmd: +m[1]!, left: +m[2]! - x, top: +m[3]! - y, right: +m[4]! - x, bottom: +m[5]! - y });
  }
  return { dx: +host[1]!, dy: +host[2]!, overlay: host[3] === "1", buttons, mainButtons };
}

async function checkLanguage(lang: string) {
  const dir = writeAppdata("toolbar-wrap-" + lang, `UiLanguage = ${lang}\nToolbar = show\nRestoreSession = false\nCheckForUpdates = false\nOfflineMode = true\n`);
  const pdf = join(ROOT, "ext", "a-zlib", "zlib.3.pdf");
  const work = getWorkArea();
  const margin = 16;
  const wideDx = Math.min(1400, work.right - work.left - 2 * margin);
  const height = Math.min(700, work.bottom - work.top - 2 * margin);
  const left = work.left + margin, top = work.top + margin;
  const { proc, client, frame } = await launchControlled([
    "-appdata", dir, "-window-pos", `${wideDx}x${height}@${left}x${top}`, pdf,
  ]);
  function assertWidth(dx: number) {
    const rect = getWindowRect(frame);
    assert(Math.abs(rect.right - rect.left - dx) <= 24, `requested ${dx}px, got ${rect.right - rect.left}px`);
  }
  async function resize(dx: number) {
    assert(moveWindow(frame, left, top, dx, height), `could not resize to ${dx}px`);
    await client.waitForRenderIdle();
    await sleep(200);
    assertWidth(dx);
  }
  async function invoke(cmd: string) {
    const [code, detail] = await client.request(ControlCommand.TestInvokeCommand, [cmd]);
    assert.equal(code, 0, String(detail));
    await client.waitForRenderIdle();
  }
  let commands: number[] | undefined;
  async function check(width: number, overlay: boolean) {
    const label = `${lang} ${width}px overlay=${overlay}`;
    const bar = await pollUntil(
      () => readToolbar(client),
      (b) => b.overlay === overlay && b.dx > 0 && b.buttons.length >= 2 && b.buttons.every((r) => r.bottom > r.top),
      { error: (b) => `${label}: no edit toolbar: ${JSON.stringify(b)}` },
    );
    const { dx, dy, buttons, mainButtons } = bar;
    const ids = buttons.map((b) => b.cmd);
    commands ??= ids;
    assert.deepEqual(ids, commands, label);
    const clipped = buttons.filter(
      (b) => b.left < 0 || b.top < 0 || b.left >= b.right || b.right > dx || b.bottom > dy,
    );
    assert(!clipped.length, `${label}: outside ${dx}x${dy}: ${JSON.stringify(clipped)}`);
    if (USE_NG) {
      assert(mainButtons.length >= 5, `${label}: too few main toolbar buttons`);
      const mainClipped = mainButtons.filter((b) => b.left < -2 || b.top < -2 || b.left >= b.right || b.top >= b.bottom || b.right > dx + 2 || b.bottom > dy + 2);
      assert(!mainClipped.length, `${label}: main toolbar clipped: ${JSON.stringify(mainClipped)}`);
    }
    assert.equal(buttons[0]!.left > buttons[1]!.left, lang === "ar", label);
    const rows = new Set(buttons.map((b) => b.top)).size;
    assert.equal(rows > 1, width < wideDx, `${label}: ${rows} edit rows`);
    if (overlay && width === wideDx && mainButtons.length > 0) {
      const left = Math.min(...mainButtons.map((b) => b.left));
      const right = Math.max(...mainButtons.map((b) => b.right));
      assert(Math.abs(left - (dx - right)) <= 2, `${label}: main toolbar margins ${left}, ${dx - right}`);
    }
    console.log(`  ${label}: buttons=${buttons.length} editRows=${rows} toolbar=${dx}x${dy}`);
    return bar;
  }
  try {
    await client.waitForRenderIdle();
    await sleep(200);
    assertWidth(wideDx);
    const wide = await pollUntil(
      () => readToolbar(client),
      (b) => b.dy > 0,
    );
    // Resize before entering Edit PDF, then resize again with the tools open.
    await resize(420);
    const narrow = await pollUntil(
      () => readToolbar(client),
      (b) => b.dy >= 2 * wide.dy,
    );
    await invoke("CmdToggleEditPDF");
    for (const width of [420, wideDx, Math.min(680, wideDx - 1)]) {
      if (width !== 420) {
        await resize(width);
      }
      const docked = await check(width, false);
      if (width === 420) assert(docked.dy >= narrow.dy + 2 * wide.dy);
      if (width === wideDx) assert.equal(docked.dy, 2 * wide.dy);
      const hwnd = findChildWindow(frame, "SUMATRA_VIRT_TOOLBAR");
      if (hwnd) captureWindowToPng(hwnd, tmpPath(`toolbar-wrap-${lang}-${width}.png`));
      await invoke("CmdSetToolbarMode overlay");
      const floating = await check(width, true);
      assert(floating.dx <= docked.dx, "overlay wider than the window");
      await invoke("CmdSetToolbarMode show");
    }
  } finally {
    client.close();
    await killAndWait(proc);
  }
}

export async function testit(): Promise<void> {
  await checkLanguage("en");
  await checkLanguage("ar");
}

if (import.meta.main) await runStandalone(testit);
