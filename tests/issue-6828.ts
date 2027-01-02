// #6828: only adjacent inactive tabs share a short vertical separator.
// Inspect the leading edge of each tab before and after a selection change.
import assert from "node:assert/strict";
import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { ControlCommand, type LayoutInfo } from "./control.ts";
import { makeBlankPdf, pollUntil, runStandalone, USE_NG, writeAppdata } from "./util.ts";
import { killAndWait, launchControlled } from "./win-automation.ts";
import { raiseProcessWindows, setCursorPos, setProcessDpiAware } from "./winapi.ts";
import { captureTabs } from "./tab-pixels.ts";

function checkStrip(frame: number, layout: LayoutInfo, widths: string, rtl: boolean, selected: number): string {
  const errors: string[]=[];
  for (const mirrored of rtl && !USE_NG ? [false,true] : [false]) {
    const cap=captureTabs(frame,layout,widths,false,rtl,mirrored);
    if (!cap || cap.boxes.length!==4) { errors.push("no four actual tabs: "+widths); continue; }
    const {boxes,rgb,reversed}=cap;
    let error="";
    for (let i=0;i<4;i++) {
      if(i===selected) continue;
      const b=boxes[i]!;
      const x=b.x+(reversed?b.dx-1:0);
      const edge=(f:number)=>rgb(x,b.y+Math.floor(b.dy*f));
      const bg=edge(0.05),mid=edge(0.5);
      const want=i>0 && i-1!==selected;
      if(bg<0 || mid<0 || edge(0.95)!==bg || edge(0.25)!==mid || edge(0.75)!==mid || (mid!==bg)!==want) {
        error=`tab ${i} at x=${x}, selected=${selected}, expected separator=${want}, top=${bg.toString(16)}, middle=${mid.toString(16)}`;
        break;
      }
    }
    if (!error) return "ok";
    errors.push(error+" "+JSON.stringify(boxes));
  }
  return errors.join(" | ");
}

async function check(rtl: boolean) {
  setProcessDpiAware();
  const dir = writeAppdata(
    "issue-6828",
    `UiLanguage = ${rtl ? "he" : "en"}
Theme = ${rtl ? "Dark" : "Light"}
NoHomeTab = true
UseTabs = true
ShowCaption = true
ShowMenubar = true
TabsEqualWidth = true
TabWidth = ${rtl ? 60 : 120}
RestoreSession = false
OfflineMode = true
CheckForUpdates = false`,
  );
  const files = ["One", "Two", "Three", "Four"].map((name) => {
    const path = join(dir, name + ".pdf");
    writeFileSync(path, makeBlankPdf(), "latin1");
    return path;
  });
  setCursorPos(0, 0);
  const { proc, client, frame } = await launchControlled(["-appdata", dir, ...files]);
  try {
    raiseProcessWindows(proc.pid!);
    setCursorPos(0,0);
    await client.waitForRenderIdle();
    const widths = async () => String((await client.request(ControlCommand.TestTabWidths, []))[1]);
    const initial = await widths();
    const width = Number(/^dx=(\d+)/.exec(initial)?.[1]);
    assert.ok(width > 0, initial);
    for (const selected of [3, 1]) {
      if (selected === 1) await client.selectTab(selected);
      const layout = await client.layout();
      await pollUntil(
        () => checkStrip(frame, layout, initial, rtl, selected),
        (s) => s === "ok",
        { error: (s) => `rtl=${rtl}: ${s}` },
      );
      assert.equal(await widths(), initial, "moving the separator changed tab positions");
      console.log(`PASS: separator pattern rtl=${rtl}, selected=${selected}`);
    }
  } finally {
    client.close();
    await killAndWait(proc);
  }
}

export async function testit(): Promise<void> {
  await check(false);
  await check(true);
}

if (import.meta.main) await runStandalone(testit);
