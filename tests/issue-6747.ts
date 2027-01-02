// The active tab used to paint the unused part of the strip in its own color.
// Check the backgrounds, optional indicator and title after switching away from the last tab.
import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { ControlCommand, type LayoutInfo } from "./control.ts";
import { makePdf, pollUntil, runStandalone, USE_NG, writeAppdata } from "./util.ts";
import { killAndWait, launchControlled } from "./win-automation.ts";
import { moveWindow, raiseProcessWindows, setCursorPos, setProcessDpiAware } from "./winapi.ts";
import { captureTabs } from "./tab-pixels.ts";

const active = 0xffe6b0;
const inactive = 0x332a40;
const control = 0x161b22;
const strip = 0x224466;

type Theme = { custom: boolean; indicator?: boolean; rtl?: boolean };

function checkPixels(
  frame: number,
  layout: LayoutInfo,
  widths: string,
  selected: number,
  vertical: boolean,
  { custom, indicator, rtl }: Theme,
): string {
  // PrintWindow / GDI may mirror native RTL captures. In RTL only, check
  // both documented capture coordinate orders; all colour and shape checks
  // must pass in one order for the same three actual tabs.
  const orders = rtl && !USE_NG ? [false, true] : [false];
  const errors: string[] = [];
  for (const mirrored of orders) {
    const cap = captureTabs(frame, layout, widths, vertical, !!rtl, mirrored);
    if (!cap || cap.boxes.length !== 3) { errors.push("missing three tab rectangles: " + widths); continue; }
    const result = checkCapture(cap, selected, vertical, {custom,indicator,rtl});
    if (result === "ok") return result;
    errors.push(result + " " + JSON.stringify(cap.boxes) + " strip=" + JSON.stringify(cap.strip));
  }
  return errors.join(" | ");
}

function checkCapture(cap: NonNullable<ReturnType<typeof captureTabs>>, selected: number, vertical: boolean, {custom,indicator}: Theme): string {
  const {boxes,rgb,strip: bar,reversed}=cap;
  const last=boxes[2]!;
  const wantBar=custom ? strip : control;
  const plus=last.dy;
  // The plus button occupies one row-height. Sample only the actual unused
  // strip, not the neighbouring frame/control background.
  const spare=vertical ? bar.y+bar.dy-(last.y+last.dy+plus)
                       : reversed ? last.x-plus-bar.x
                                  : bar.x+bar.dx-(last.x+last.dx+plus);
  if (spare < 4) return "insufficient unused strip; spare="+spare;
  const x=vertical ? last.x+Math.floor(last.dx/2)
                   : reversed ? last.x-plus-Math.floor(spare/2)
                              : last.x+last.dx+plus+Math.floor(spare/2);
  const y=vertical ? last.y+last.dy+plus+Math.floor(spare/2) : last.y;
  const color=rgb(x,y);
  if (color!==wantBar) return `wrong ${vertical?"vertical ":""}strip color at ${x},${y}: ${color.toString(16)} != ${wantBar.toString(16)}`;
  let hasInactive = false;
  for (let i = 0; i < 3; i++) {
    const {x,y,dx,dy}=boxes[i]!;
    const pixel = (px: number, py: number) => rgb(x+(reversed?dx-1-px:px),y+py);
    const bg = pixel(0, 0);
    if (bg !== (i === selected ? active : inactive)) return `wrong background on tab ${i}: ${bg.toString(16)}`;
    if (bg === inactive) hasInactive = true;
    const midX = Math.floor(dx / 2);
    const midY = Math.floor(dy / 2);
    const mark = vertical ? pixel(0, midY) : pixel(midX, 0);
    if ((mark !== bg) !== (!!indicator && i === selected)) return `wrong indicator on tab ${i}: bg=${bg.toString(16)}, mark=${mark.toString(16)}`;
    if (i !== selected) continue;
    if (indicator && (mark === 0 || (custom && mark >> 16 >= ((mark >> 8) & 255)))) {
      return "expected a muted line tinted by the title color";
    }
    // The line stops short of both corners and leaves the other three edges clear.
    if (
      pixel(dx - 1, 0) !== bg ||
      pixel(0, dy - 1) !== bg ||
      pixel(dx - 1, midY) !== bg ||
      pixel(midX, dy - 1) !== bg ||
      (vertical ? pixel(midX, 0) : pixel(0, midY)) !== bg
    ) {
      return "unexpected outline";
    }
    // Sample the title away from the close button. With white TextColor,
    // automatic contrast must choose black on the light orange background.
    let ink = 0;
    for (let row = Math.floor(dy / 4); row < dy * 0.75; row++) {
      for (let x = 4; x < dx * 0.65; x++) {
        const c = pixel(x, row);
        const r = c >> 16,
          g = (c >> 8) & 255,
          b = c & 255;
        if (custom ? g > r + 60 && g > b + 40 : Math.max(r, g, b) < 70) ink++;
      }
    }
    if (ink < 3) return `expected ${custom ? "green" : "black"} title, found ${ink} pixels`;
  }
  return hasInactive ? "ok" : "missing inactive tab";
}

async function checkTheme(theme: Theme) {
  const { custom, indicator, rtl } = theme;
  setProcessDpiAware();
  const dir = writeAppdata(
    "issue-6747-" + custom,
    `UiLanguage = ${rtl ? "he" : "en"}
NoHomeTab = true
ShowCaption = true
ShowMenubar = true
${indicator === undefined ? "" : "TabActiveIndicator = " + indicator}
RestoreSession = false
OfflineMode = true
CheckForUpdates = false
UseTabs = true
TabsEqualWidth = true
TabWidth = 140
Theme = Tab test
Themes [
  [
    Name = Tab test
    TextColor = #ffffff
    BackgroundColor = #0d1117
    ControlBackgroundColor = #161b22
    ActiveTabBackgroundColor = #ffe6b0
    InactiveTabBackgroundColor = #332a40
    ${custom ? "TabBarBackgroundColor = #224466\n    ActiveTabTextColor = #00a020" : ""}
    LinkColor = #6799bb
    ColorizeControls = true
  ]
]`,
  );
  const files = ["First", "Middle", "Last"].map((name) => {
    const path = join(dir, name + ".pdf");
    writeFileSync(path, makePdf(2, 600, 0, 0), "latin1");
    return path;
  });
  setCursorPos(0, 0);
  const { proc, client, frame } = await launchControlled(["-appdata", dir, "-window-pos", "1200x650@40x40", ...files]);
  try {
    raiseProcessWindows(proc.pid!);
    // The test runner may clamp the startup window to its default restored size.
    // Place it like the vertical-tab regression, then require actual spare strip space.
    moveWindow(frame, 30, 30, 920, 600);
    setCursorPos(0,0);
    await client.waitForRenderIdle();
    await Bun.sleep(200);
    for (const vertical of [false, true]) {
      if (vertical) {
        await client.request(ControlCommand.TestInvokeCommand, ["CmdToggleVerticalTabs on"]);
        await client.waitForRenderIdle();
      }
      for (const selected of [2, 1]) {
        await client.selectTab(selected);
        await pollUntil(
          async () => {
            const layout = await client.layout();
            const widths = String((await client.request(ControlCommand.TestTabWidths, []))[1]);
            return checkPixels(frame, layout, widths, selected, vertical, theme);
          },
          (s) => s === "ok",
          { error: (s) => `issue-6747 (indicator=${indicator} vertical=${vertical} rtl=${rtl} tab=${selected}): ${s}` },
        );
        console.log(`PASS: tab theme ${JSON.stringify(theme)}, vertical=${vertical}, selected=${selected}`);
      }
    }
  } finally {
    client.close();
    await killAndWait(proc);
  }
}

export async function testit(): Promise<void> {
  await checkTheme({ custom: true });
  await checkTheme({ custom: false, indicator: false });
  await checkTheme({ custom: true, indicator: true });
  await checkTheme({ custom: false, indicator: true, rtl: true });
}

if (import.meta.main) await runStandalone(testit);
