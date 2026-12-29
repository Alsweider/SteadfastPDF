// Commands whose name the app makes up ("Mouse Mode: Hand", the system theme)
// are created when the settings load. Their names must follow a later change of
// the UI language (#6713); -lang is one: it applies after the settings.
// The theme menu displays the design names themselves, not translated commands.
// Also: a shortcut for CmdSetMouseMode without a mode goes to the next mode, it
// isn't one of those commands.
//
// Run: bun tests/command-names-language.ts [--no-build] [-ng]

import { join } from "node:path";
import { ControlCommand, type ControlClient } from "./control.ts";
import { IS_MAC, IS_WIN } from "./host.ts";
import { cmdId, ROOT, runStandalone, USE_NG, writeAppdata } from "./util.ts";
import {
  ensureModifierKeysUp,
  findCanvas,
  findSubMenu,
  killAndWait,
  launchControlled,
  paletteSetText,
  paletteState,
  pressVKey,
  readContextMenuTree,
  readMenuBarTree,
  sendCommand,
  waitForPalette,
} from "./win-automation.ts";
import { type MenuItem, sleep } from "./winapi.ts";

const PDF = join(ROOT, "ext", "a-zlib", "zlib.3.pdf");
const VK_F6 = 0x75;
const SETTINGS = `UiLanguage = en
CheckForUpdates = false
RestoreSession = false
Shortcuts [
  [
    Cmd = CmdSetMouseMode
    Key = F6
  ]
]
`;
const kModes = ["默认", "选择文本", "手形工具", "框选缩放"];
const kModePrefix = "鼠标模式:";

type Mode = { title: string; checked: boolean };

async function mouseModes(client: ControlClient, frame: number): Promise<Mode[]> {
  if (!USE_NG) {
    const tree = await readContextMenuTree(findCanvas(frame));
    const menu = tree.find((it) => it.items?.some((sub) => /Mouse Mode:|鼠标模式:|Mausmodus: /.test(sub.text)));
    return (menu?.items ?? []).map((it) => ({ title: it.text, checked: !!it.checked }));
  }
  // TestMainMenu: path, kind, cmd, disabled, checked, title, accel
  const raw = String((await client.request(ControlCommand.TestMainMenu, []))[1] ?? "");
  return raw
    .split("\n")
    .map((line) => line.split("\t"))
    .filter((c) => /^(Mouse Mode:|鼠标模式:|Mausmodus: )/.test(c[5] ?? ""))
    .map((c) => ({ title: c[5]!, checked: c[4] === "1" }));
}

// the Set Theme commands: in Settings > Theme only, the palette doesn't list them
async function themeTitles(client: ControlClient, frame: number): Promise<string[]> {
  if (USE_NG) {
    const raw = String((await client.request(ControlCommand.TestMainMenu, []))[1] ?? "");
    return raw.split("\n").map((line) => line.split("\t")[5] ?? "");
  }
  const out: string[] = [];
  const collect = (items: MenuItem[]) => {
    for (const it of items) {
      out.push(it.text);
      collect(it.items ?? []);
    }
  };
  (await readMenuBarTree(frame)).forEach(collect);
  return out;
}

function themeLabelFailures(
  themes: string[],
  systemLabel: string,
  editorLabel: string,
  steadfastLabel: string,
  classicLabel: string,
): string[] {
  const fails: string[] = [];
  for (const label of ["Dark", "Tannenwald", "Aleroth", systemLabel, editorLabel, steadfastLabel, classicLabel]) {
    const count = themes.filter((title) => title === label).length;
    if (count !== 1) {
      fails.push(`expected exactly one theme menu entry '${label}', found ${count}`);
    }
  }
  const order = [systemLabel, steadfastLabel, "Tannenwald", "Aleroth", classicLabel, "Light", "Dark"];
  if (order.some((label, i) => i > 0 && themes.indexOf(label) <= themes.indexOf(order[i - 1]!))) {
    fails.push("theme groups or presets are out of order");
  }
  if (themes.some((title) => title.includes("'Dark'"))) {
    fails.push("the theme menu still contains the old command label for Dark");
  }
  return fails;
}

const systemLabelEn = IS_WIN ? "Follow Windows" : "Match the system light or dark mode";
const systemLabelCn = IS_WIN ? "跟随 Windows" : "跟随系统的浅色或深色模式";
const systemLabelDe = IS_WIN ? "Hell oder dunkel wie Windows" : "Hell oder dunkel wie das System";

// -for-testing defaults to English but still honors an explicit UiLanguage.
async function checkTestLanguage(
  setting: string,
  prefix: string,
  systemLabel: string,
  editorLabel: string,
  steadfastLabel: string,
  classicLabel: string,
): Promise<void> {
  const dir = writeAppdata("test-ui-language", "CheckForUpdates = false\nRestoreSession = false\n" + setting);
  const { proc, client, frame } = await launchControlled(["-appdata", dir, PDF]);
  try {
    await client.waitForRenderIdle();
    const modes = await mouseModes(client, frame);
    if (!modes.some((mode) => mode.title.startsWith(prefix))) {
      throw new Error(`expected ${prefix} with ${setting || "no UiLanguage"}, got ${JSON.stringify(modes)}`);
    }
    const fails = themeLabelFailures(await themeTitles(client, frame), systemLabel, editorLabel, steadfastLabel, classicLabel);
    if (fails.length) {
      throw new Error(`theme menu with ${setting || "no UiLanguage"}: ${fails.join("; ")}`);
    }
  } finally {
    client.close();
    await killAndWait(proc);
  }
}

export async function testit(): Promise<void> {
  await checkTestLanguage("", "Mouse Mode:", systemLabelEn, "Edit themes...", "Steadfast themes", "Classic themes");
  await checkTestLanguage("UiLanguage = cn", kModePrefix, systemLabelCn, "编辑主题...", "Steadfast 主题", "经典主题");
  await checkTestLanguage(
    "UiLanguage = de", "Mausmodus: ", systemLabelDe, "Designs bearbeiten...", "Steadfast Designs", "Klassische Designs",
  );
  const dir = writeAppdata("command-names-language", SETTINGS);
  const fails: string[] = [];
  const { proc, client, frame } = await launchControlled(["-appdata", dir, "-lang", "cn", PDF]);
  try {
    await client.waitForRenderIdle();

    let modes = await mouseModes(client, frame);
    const titles = modes.map((m) => m.title).join(", ");
    const want = kModes.map((m) => kModePrefix + m).join(", ");
    if (titles !== want) {
      fails.push(`menu has '${titles}', want '${want}'`);
    }

    fails.push(...themeLabelFailures(await themeTitles(client, frame), systemLabelCn, "编辑主题...", "Steadfast 主题", "经典主题"));

    for (let i = 1; i <= 2; i++) {
      await ensureModifierKeysUp(); // a held Ctrl would make it Ctrl + F6
      pressVKey(frame, VK_F6);
      await sleep(200);
      modes = await mouseModes(client, frame);
      const idx = modes.findIndex((m) => m.checked);
      if (idx !== i) {
        fails.push(`CmdSetMouseMode shortcut no. ${i} set mode ${idx}, want ${i}`);
      }
    }

    if (!IS_MAC) {
      sendCommand(frame, cmdId("CmdCommandPalette"));
      const handles = await waitForPalette(client, frame);
      const name = `${kModePrefix}${kModes[2]}`;
      await paletteSetText(client, handles, name);
      await sleep(300);
      const st = await paletteState(client);
      if (st.selText !== name) {
        fails.push(`command palette has '${st.selText}' for '${name}'`);
      }
    }
  } finally {
    client.close();
    await killAndWait(proc);
  }
  if (fails.length > 0) {
    throw new Error(`command-names-language:\n  ${fails.join("\n  ")}`);
  }
  console.log("command-names-language: OK");
}

if (import.meta.main) {
  await runStandalone(testit);
}
