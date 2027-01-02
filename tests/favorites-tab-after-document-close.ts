// A Favorites tab remains visible after closing the last document tab.

import { mkdirSync, rmSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { ControlCommand } from "./control.ts";
import { assemblePdf, cmdId, runStandalone, tmpPath, USE_NG } from "./util.ts";
import { FRAME_CLASS, findChildByClass, killAndWait, launchControlled, openContextMenu, sendCommandSync, waitForContextMenu } from "./win-automation.ts";

import { enumWindows, getClassName, getWindowPid, getClientRect, clientToScreen, getPopupMenuHandle, readMenuTree, postMessage, VK_ESCAPE, WM_KEYDOWN, sleep } from "./winapi.ts";
import assert from "node:assert/strict";

function makePdf(): string {
  const objects = [
    "<< /Type /Catalog /Pages 2 0 R >>",
    "<< /Type /Pages /Count 1 /Kids [3 0 R] >>",
    "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] >>",
  ];
  return assemblePdf(objects);
}

function requireVisible(name: string, visible: boolean | undefined): void {
  if (!visible) {
    throw new Error(`favorites-tab-after-document-close: ${name} should be visible`);
  }
}

export async function testit(): Promise<void> {
  const dir = tmpPath("favorites-tab-after-document-close");
  rmSync(dir, { recursive: true, force: true });
  mkdirSync(dir, { recursive: true });
  const pdf = join(dir, "document.pdf");
  const appdata = join(dir, "appdata");
  mkdirSync(appdata, { recursive: true });
  writeFileSync(pdf, makePdf(), "latin1");
  writeFileSync(
    join(appdata, "SumatraPDF-settings.txt"),
    "UiLanguage = en\nCheckForUpdates = false\nOfflineMode = true\nRestoreSession = false\nShowStartPage = false\nShowFavorites = false\nUseTabs = true\n",
  );

  const { proc, client, frame } = await launchControlled(["-appdata", appdata, pdf]);
  try {
    await client.waitForRenderIdle();
    const add = await client.request(ControlCommand.TestFavoriteNav, ["add", 1]);
    if (add[0] !== 0) {
      throw new Error(`favorites-tab-after-document-close: could not add favorite: ${String(add[1] ?? "")}`);
    }

    sendCommandSync(frame, cmdId("CmdFavoriteShowInTab"));
    let layout = await client.layout();
    requireVisible("Favorites content", layout.items.favoritesTab?.visible);
    requireVisible("tab bar with document and Favorites tabs", layout.items.tabs?.visible);

    sendCommandSync(frame, cmdId("CmdPrevTab"));
    sendCommandSync(frame, cmdId("CmdClose"));
    layout = await client.layout();
    requireVisible("Favorites content after closing the document", layout.items.favoritesTab?.visible);
    requireVisible("lone Favorites tab after closing the document", layout.items.tabs?.visible);

    // A non-document tab cannot be duplicated. Check both direct commands
    // and, in Classic, the actual two disabled native submenu entries.
    const tabsBefore = await client.selectTab();
    const countFrames = () => {
      let n = 0;
      enumWindows(h => {
        if (getWindowPid(h) === proc.pid && getClassName(h) === FRAME_CLASS) n++;
        return true;
      });
      return n;
    };
    const framesBefore = countFrames();
    for (const cmd of ["CmdDuplicateInNewTab", "CmdDuplicateInNewWindow"]) {
      await client.request(ControlCommand.TestInvokeCommand, [cmd]);
      await sleep(200);
      assert.deepEqual(await client.selectTab(), tabsBefore, cmd + " changed the tab list");
      assert.equal(countFrames(), framesBefore, cmd + " created a window");
      requireVisible("Favorites content", (await client.layout()).items.favoritesTab?.visible);
    }
    if (!USE_NG) {
      const bar = findChildByClass(frame, "SumatraTabsCtrlClass");
      assert.ok(bar, "no tab bar");
      const rect = getClientRect(bar);
      const widths = String((await client.request(ControlCommand.TestTabWidths, []))[1] ?? "");
      const row = [...widths.matchAll(/^dx=(\d+) text=(.*)$/gm)].find(m => m[2] === "Favorites");
      assert.ok(row, widths);
      let menu = 0;
      // Home has no tab menu; the only other tab is Favorites.
      for (let x = 20; x < rect.right && !menu; x += 30) {
        const pt = clientToScreen(bar, x, Math.floor(rect.bottom / 2));
        openContextMenu(bar, pt.x, pt.y);
        menu = await waitForContextMenu(500);
      }
      assert.ok(menu, "Favorites tab menu did not open");
      const items = readMenuTree(getPopupMenuHandle(menu));
      const duplicate = items.find(i => i.text.replace("&", "") === "Duplicate")?.items ?? [];
      assert.equal(duplicate.length, 2, JSON.stringify(items));
      assert.ok(duplicate.every(i => i.disabled), JSON.stringify(duplicate));
      postMessage(menu, WM_KEYDOWN, VK_ESCAPE, 0);
    }
    console.log("PASS: no-file Favorites tab cannot be duplicated");
  } finally {
    client.close();
    await killAndWait(proc);
  }
}

if (import.meta.main) {
  await runStandalone(testit);
}
