import { type LayoutInfo } from "./control.ts";
import { USE_NG } from "./util.ts";
import { findChildByClass } from "./win-automation.ts";
import { captureWindowDCRegionPixels, captureWindowPixels, getClientRect, getDpiForWindow } from "./winapi.ts";

type Box = { x: number; y: number; dx: number; dy: number; name: string };
export type TabCapture = {
  boxes: Box[];
  rgb: (x: number, y: number) => number;
  strip: Box;
  reversed: boolean;
  scale: number;
};

// A Classic caption may lie outside the frame's client capture. Read the
// actual native tab HWND; for NG use the actual laid-out tab bounds, not
// predicted frame layout or an assumed first-tab position.
export function captureTabs(frame: number, layout: LayoutInfo, widths: string, vertical: boolean, rtl: boolean, mirrored = false): TabCapture | null {
  const scale = USE_NG ? getDpiForWindow(frame) / 96 : 1;
  const rows = [...widths.matchAll(/^dx=(\d+) text=(.*)(?:\n  at x=(-?\d+) y=(-?\d+) dy=(\d+))?$/gm)];
  if (!rows.length) return null;
  let shot: {w: number; h: number; data: Uint8Array} | null;
  let strip: Box;
  let boxes: Box[];
  const round = (n: number) => Math.round(n * scale);
  const reversed = !USE_NG && rtl && !mirrored;
  if (USE_NG) {
    shot = captureWindowPixels(frame);
    const s = layout.items.tabs.rect;
    strip = {x: round(s.x), y: round(s.y), dx: round(s.x+s.dx)-round(s.x), dy: round(s.y+s.dy)-round(s.y), name:"strip"};
    if (rows.some(m => m[3] === undefined || +m[5]! <= 0)) return null;
    boxes = rows.map(m => {
      const x = +m[3]!, y = +m[4]!, dx = +m[1]!, dy = +m[5]!;
      return {x: round(x), y: round(y), dx: round(x+dx)-round(x), dy: round(y+dy)-round(y), name:m[2]!};
    });
  } else {
    const hwnd = findChildByClass(frame, "SumatraTabsCtrlClass");
    if (!hwnd) return null;
    const rect = getClientRect(hwnd);
    const w=rect.right-rect.left, h=rect.bottom-rect.top;
    const data = w>0 && h>0 ? captureWindowDCRegionPixels(hwnd,0,0,w,h) : null;
    shot = data ? {w,h,data} : null;
    strip = {x:0,y:0,dx:w,dy:h,name:"strip"};
    let start=0;
    boxes = rows.map(m => {
      const dx=+m[1]!, dy=vertical ? +m[5]! : h;
      const x=vertical ? 0 : start, y=vertical ? start : 0;
      start += vertical ? dy : dx;
      return {x:reversed ? w-x-dx : x,y,dx,dy,name:m[2]!};
    });
  }
  if (!shot || boxes.some(b=>!(b.dx>0 && b.dy>0))) return null;
  const {w,h,data}=shot;
  const rgb=(x:number,y:number)=>{
    x=Math.floor(x);y=Math.floor(y);
    if(x<0||y<0||x>=w||y>=h) return -1;
    const i=(y*w+x)*4;
    return (data[i+2]!<<16)|(data[i+1]!<<8)|data[i]!;
  };
  return {boxes,rgb,strip,reversed,scale};
}
