// Long menu titles must move into the overflow menu and come back on resize.
import assert from "node:assert/strict";
import { join } from "node:path";
import { ControlCommand } from "./control.ts";
import { IS_WIN } from "./host.ts";
import { cmdId, pollUntil, ROOT, runStandalone, USE_NG, writeAppdata } from "./util.ts";
import { killAndWait, launchControlled, ngInput, waitForContextMenu } from "./win-automation.ts";
import * as w from "./winapi.ts";

const first = 50000;
const more = 50020;

async function check(lang: string, compact = false) {
  const dir = writeAppdata(
    "issue-6823-" + lang + (compact ? "-compact" : ""),
    `UiLanguage = ${lang}\nUseTabs = true\nShowMenubarWithTabs = true\nShowMenubar = true\nCheckForUpdates = false\nOfflineMode = true\nRestoreSession = false\n` +
      (compact ? "UIFontSize = 10\n" : ""),
  );
  const pdf = join(ROOT, "ext", "a-zlib", "zlib.3.pdf");
  const work = w.getWorkArea();
  const left = work.left + 16, top = work.top + 16;
  const wide = Math.min(1400, work.right - work.left - 32);
  const height = Math.min(700, work.bottom - work.top - 32);
  const { proc, client, frame } = await launchControlled(["-appdata", dir, "-window-pos", `${wide}x${height}@${left}x${top}`, pdf]);
  try {
    await client.waitForRenderIdle();
    let toolbar = 0;
    let count = 0;
    if (!USE_NG) {
      w.enumChildWindows(frame, (h) => {
        if (w.getClassName(h) === "ToolbarWindow32" && w.tbGetButtonIndex(h, first) === 0) toolbar = h;
        return true;
      });
      assert(toolbar);
      count = w.tbGetButtonIndex(toolbar, more);
      assert(count > 1);
    }
    async function state(key: string) {
      const raw = String((await client.request(ControlCommand.TestUiState, []))[1]);
      const m = new RegExp(`\\b${key}=(-?\\d+)`).exec(raw);
      assert(m, raw);
      return Number(m[1]);
    }
    async function overflow() {
      if (USE_NG) return state("menuOverflow");
      const shown = Array.from({ length: count }, (_, i) => w.tbIsButtonVisible(toolbar, first + i));
      const start = shown.indexOf(false);
      assert.equal(w.tbIsButtonVisible(toolbar, more), start >= 0);
      if (start >= 0) assert(!shown.slice(start).some(Boolean));
      return start;
    }
    let wideStart: number | undefined;
    let narrowStart: number | undefined;
    for (const width of [wide, 420, wide, 420]) {
      assert(w.moveWindow(frame, left, top, width, height));
      await client.waitForRenderIdle();
      await w.sleep(200);
      const rect = w.getWindowRect(frame);
      assert(Math.abs(rect.right - rect.left - width) <= 24, `${lang}: incorrect frame width`);
      const titles = USE_NG ? await state("menuTitles") : count;
      assert(titles > 1);
      const n = await pollUntil(overflow, (n) => {
        if (width === 420) return n > 0 && (wideStart === -1 || n < wideStart!);
        // The 1024px hosted desktop cannot always fit every long title at
        // normal font size. Require full restoration whenever the test has
        // the original 1400px width, and also in the compact-font scenario.
        if (!USE_NG || wide >= 1400 || compact || lang === "en") return n === -1;
        return n === -1 || (n > 0 && n < titles);
      }, {
        error: (n) => `${lang} compact=${compact} ${width}px: overflow at ${n}`,
      });
      if (width === wide) {
        wideStart ??= n;
        assert.equal(n, wideStart, `${lang}: wide titles changed after resize`);
      } else {
        narrowStart ??= n;
        assert.equal(n, narrowStart, `${lang}: narrow titles changed after resize`);
      }
      console.log(`  ${lang} compact=${compact} ${width}px: ${n === -1 ? titles : n}/${titles} titles shown`);
    }
    const start = await overflow();
    if (USE_NG) {
      const titles = await state("menuTitles");
      assert(titles > start);
      const raw = String((await client.request(ControlCommand.TestUiState, []))[1]);
      const rect = /menuOverflowRect=(-?\d+),(-?\d+),(\d+),(\d+)/.exec(raw);
      assert(rect, raw);
      const [x, y, dx, dy] = rect.slice(1).map(Number);
      assert(dx > 0 && dy > 0, raw);
      await ngInput(client, ["click", x + Math.floor(dx / 2), y + Math.floor(dy / 2), 0, 0]);
      await pollUntil(() => state("menu"), (n) => n === titles, { error: (n) => `${lang}: overflow click opened ${n}, expected ${titles}` });
      await ngInput(client, ["key", w.VK_ESCAPE, 0]);
      await pollUntil(() => state("menu"), (n) => n === -1);
      await ngInput(client, ["key", "H".charCodeAt(0), 4]);
      await pollUntil(
        () => state("menu"),
        (n) => n >= start && n < titles,
      );
      console.log(`PASS: ${lang} compact=${compact} NG overflow click, resize and hidden Help accelerator`);
      return;
    }
    w.postMessage(frame, w.WM_COMMAND, more, 0);
    const popup = await waitForContextMenu(3000, proc.pid);
    assert(popup);
    const menu = w.getPopupMenuHandle(popup);
    assert.equal(w.getMenuItemCount(menu), count - start);
    for (let i = 0; i < count - start; i++) assert(w.getSubMenu(menu, i));
    w.postMessage(popup, w.WM_KEYDOWN, w.VK_ESCAPE, 0);
    await pollUntil(() => !w.isWindowVisible(popup), Boolean);

    // Alt+H still opens Help directly after dismissing the overflow list.
    w.postMessage(frame, 0x0112, 0xf100, "h".charCodeAt(0)); // WM_SYSCOMMAND, SC_KEYMENU
    const help = await waitForContextMenu(3000, proc.pid);
    assert(help);
    assert.equal(w.getMenuItemId(w.getPopupMenuHandle(help), 0), cmdId("CmdHelpOpenManual"));
    const r = w.getWindowRect(help);
    const bar = w.getWindowRect(toolbar);
    assert(r.left < bar.right && r.right > bar.left, "Help opened beyond the menu bar");
    w.postMessage(help, w.WM_KEYDOWN, w.VK_ESCAPE, 0);
    console.log(`PASS: ${lang} Classic overflow list (${count - start} submenus), resize and hidden Help accelerator`);
  } finally {
    client.close();
    await killAndWait(proc);
  }
}

export async function testit(): Promise<void> {
  if (!IS_WIN) return;
  for (const lang of ["uk", "he"]) {
    await check(lang);
    if (USE_NG) await check(lang, true);
  }
  if (USE_NG) await check("en");
}

if (import.meta.main) await runStandalone(testit);
