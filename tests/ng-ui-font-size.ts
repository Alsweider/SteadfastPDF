// NG must honour existing UI and tree font settings without changing default geometry.
// Exercise real layout, a populated bookmarks tree, and the menu with scaled text.
import { strict as assert } from "node:assert";
import { writeFileSync, rmSync } from "node:fs";
import { ControlCommand } from "./control.ts";
import { makePdf, pollUntil, runStandalone, tmpPath, USE_NG, writeAppdata } from "./util.ts";
import { killAndWait, launchControlled } from "./win-automation.ts";

async function measure(pdf: string, ui: number, tree: number) {
  const dir = writeAppdata(`ng-ui-font-size-${ui}-${tree}`,
    `UiLanguage = en\nCheckForUpdates = false\nRestoreSession = false\nUseTabs = true\nShowMenubarWithTabs = true\nShowToc = true\nUIFontSize = ${ui}\nTreeFontSize = ${tree}\n`);
  const { proc, client } = await launchControlled(["-appdata", dir, pdf]);
  try {
    await client.waitForRenderIdle();
    const rows = await pollUntil(async () => String((await client.request(ControlCommand.TestTocRows, []))[1] ?? ""),
      (s) => /^OK rowDy=\d+/m.test(s) && /^row y=/m.test(s), { error: (s) => `no bookmark rows: ${s}` });
    const layout = await client.layout();
    const menu = layout.items.menu;
    const tabs = layout.items.tabs;
    assert.ok(menu.visible && tabs.visible && menu.rect.dy > 0 && tabs.rect.dy > 0, layout.raw);
    const [code, msg] = await client.request(ControlCommand.TestInput, ["key", "F".charCodeAt(0), 4]);
    assert.equal(code, 0, String(msg));
    await pollUntil(async () => String((await client.request(ControlCommand.TestUiState, []))[1] ?? ""),
      (s) => /\bmenu=0\b/.test(s), { error: (s) => `Alt+F didn't open File: ${s}` });
    await client.request(ControlCommand.TestInput, ["key", 27, 0]);
    return { menu: menu.rect.dy, tabs: tabs.rect.dy, tree: Number(/rowDy=(\d+)/.exec(rows)![1]) };
  } finally {
    client.close();
    await killAndWait(proc);
  }
}

export async function testit(): Promise<void> {
  if (!USE_NG) {
    console.log("SKIP ng-ui-font-size: NG only");
    return;
  }
  const pdf = tmpPath("ng-ui-font-size.pdf");
  writeFileSync(pdf, makePdf(3, 600, 2, 0), "latin1");
  try {
    const base = await measure(pdf, 0, 0);
    const ui = await measure(pdf, 24, 0);
    const tree = await measure(pdf, 24, 32);
    console.log(`ng-ui-font-size: default ${JSON.stringify(base)}, UI 24 ${JSON.stringify(ui)}, tree 32 ${JSON.stringify(tree)}`);
    assert.ok(ui.menu > base.menu && ui.tabs > base.tabs && ui.tree > base.tree, "UIFontSize must grow menu, tabs and tree");
    assert.equal(tree.menu, ui.menu, "TreeFontSize must not change menu height");
    assert.equal(tree.tabs, ui.tabs, "TreeFontSize must not change tab height");
    assert.ok(tree.tree > ui.tree, "explicit TreeFontSize must override UIFontSize");
  } finally {
    rmSync(pdf, { force: true });
  }
}
if (import.meta.main) await runStandalone(testit);
