// The annotation card follows the mouse message, not a later physical cursor position.
import { writeFileSync } from "node:fs";
import { ControlCommand as C } from "./control.ts";
import { assemblePdf, cmdId, pollUntil, runStandalone, tmpPath, USE_NG, writeAppdata } from "./util.ts";
import { IS_WIN } from "./host.ts";
import { findCanvas, killAndWait, launchControlled, sendCommandSync } from "./win-automation.ts";
import { clientToScreen, getClientRect, getCursorPos, getClassName, getForegroundWindow, getWindowRect, getWorkArea, raiseProcessWindows, setCursorPos, setForegroundWindow, setWindowPos, sleep, windowFromPoint } from "./winapi.ts";

export async function testit(): Promise<void> {
  if (!IS_WIN || USE_NG) return;
  const pdf = tmpPath("annotation-hover-anchor.pdf");
  writeFileSync(pdf, assemblePdf([
    "<< /Type /Catalog /Pages 2 0 R >>",
    "<< /Type /Pages /Count 1 /Kids [3 0 R] >>",
    "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Annots [4 0 R] >>",
    "<< /Type /Annot /Subtype /Highlight /P 3 0 R /Rect [60 390 552 410] /QuadPoints [60 410 552 410 60 390 552 390] /C [1 1 0] /T (Fixture) /M (D:20260101000000Z) >>",
  ]), "latin1");
  const dir = writeAppdata("annotation-hover-anchor", "UiLanguage = en\nOfflineMode = true\nCheckForUpdates = false\nRestoreSession = false\n");
  const { proc, client, frame } = await launchControlled(["-appdata", dir, "-window-pos", "1000x700@40x40", "-view", "single page", "-zoom", "fit page", pdf]);
  const cursor = getCursorPos();
  try {
    const work = getWorkArea();
    if (!setWindowPos(frame, work.left + 10, work.top + 10, Math.min(1000, work.right - work.left - 20), Math.min(700, work.bottom - work.top - 20))) {
      throw new Error("Unable to position test window");
    }
    raiseProcessWindows(proc.pid!);
    setForegroundWindow(frame);
    await client.waitForRenderIdle();
    sendCommandSync(frame, cmdId("CmdToggleEditPDF"));
    await client.waitForRenderIdle();
    // Give the toolbar/layout and activation messages time to settle before
    // measuring the page and sending the independent mouse coordinates.
    await sleep(250);
    await client.waitForRenderIdle();
    const canvas = findCanvas(frame);
    if (!canvas) throw new Error("Missing document canvas");
    const raw = String((await client.request(C.TestMarkupAnnots, []))[1] ?? "");
    const quad = /type=Highlight page=1 quads=1[\s\S]*?screen=(-?\d+),(-?\d+),(\d+),(\d+)/.exec(raw);
    if (!quad) throw new Error("Missing highlight quad: " + raw);
    const [qx, qy, qw, qh] = quad.slice(1).map(Number);
    const origin = clientToScreen(canvas, 0, 0);
    const bounds = getClientRect(canvas);
    const y = qy! + Math.floor(qh! / 2);
    // Keep the real pointer well clear of both the highlight and the card,
    // inside the canvas, and allow the resulting native mouse move to settle.
    const midX = qx! + Math.floor(qw! / 2);
    const candidates = [60, 90, 120].map(dy => ({ x: midX, y: qy! - dy }));
    const visibleCanvasPoint = (pt: { x: number; y: number }) => {
      if (pt.x < 0 || pt.x >= bounds.right || pt.y < 0 || pt.y >= bounds.bottom) return false;
      const p = clientToScreen(canvas, pt.x, pt.y);
      return windowFromPoint(p.x, p.y) === canvas;
    };
    const away = await pollUntil(() => candidates.find(visibleCanvasPoint), p => p !== undefined, {
      timeoutMs: 3000,
      error: () => `No exposed canvas point above highlight: frame=${JSON.stringify(getWindowRect(frame))}, canvas=${JSON.stringify(getWindowRect(canvas))}, foreground=${getClassName(getForegroundWindow())}, hits=${candidates.map(pt => { const p = clientToScreen(canvas, pt.x, pt.y); return getClassName(windowFromPoint(p.x, p.y)); }).join(",")}; ${raw}`,
    });
    if (!away) throw new Error("Missing exposed canvas point");
    const physical = clientToScreen(canvas, away.x, away.y);
    if (!setCursorPos(physical.x, physical.y)) throw new Error("Unable to position physical cursor");
    await sleep(250);
    if (windowFromPoint(physical.x, physical.y) !== canvas) throw new Error("Physical pointer is not over canvas");
    // A native mouse move can be followed by an OS-generated move or leave
    // because the physical cursor is elsewhere. Inspect the result of the
    // actual native dispatch synchronously, rather than polling after it.
    const move = async (x: number, y: number) => {
      const r = await client.request(C.TestMarkupAnnots, ["hover-event", x, y]);
      const result = String(r[1] ?? "");
      if (r[0] !== 0 || !/editToolbar=1/.test(result) || !/overlay visible=[01]/.test(result)) {
        throw new Error("Missing active annotation-overlay state: " + result);
      }
      const expectedCursor = `${physical.x},${physical.y}`;
      if (!result.includes(`cursorBefore=${expectedCursor} cursorAfter=${expectedCursor}`)) {
        throw new Error("Physical cursor moved during native dispatch: " + result);
      }
      const actual = getCursorPos();
      if (actual.x !== physical.x || actual.y !== physical.y) throw new Error("Physical cursor moved during event test");
      return result;
    };
    const overlay = (s: string) => /overlay visible=1[^\n]*?rect=(-?\d+),(-?\d+),(\d+),(\d+)/.exec(s);
    const positions: number[] = [];
    for (const fraction of [0.25, 0.75]) {
      const hidden = await move(away.x, away.y);
      if (!/hover=0/.test(hidden) || !/overlay visible=0/.test(hidden)) {
        throw new Error("Annotation card did not hide: " + hidden);
      }
      const x = qx! + Math.floor(qw! * fraction);
      if (!visibleCanvasPoint({ x, y })) throw new Error(`Highlight at ${x},${y} is not exposed`);
      // Do not move the physical cursor to this point.
      const shown = await move(x, y);
      const m = overlay(shown);
      if (!m || !/hover=1/.test(shown)) {
        throw new Error(`Annotation card not shown at ${x},${y}: ` + shown);
      }
      const left = +m[1]!, width = +m[3]!;
      const want = origin.x + Math.max(0, Math.min(x - Math.floor(width / 2), bounds.right - width));
      if (Math.abs(left - want) > 3) throw new Error(`Card at ${left}, expected ${want} from mouse event at ${x}`);
      positions.push(left);
    }
    if (positions[1]! <= positions[0]! + 20) throw new Error("Card did not move between distinct hover points");
    // Also verify ordinary input: while the real pointer rests on the highlight,
    // the card stays visible across asynchronous control requests and hides
    // when the pointer leaves. This is separate from the event-anchor check.
    const cleared = await move(away.x, away.y);
    if (!/hover=0/.test(cleared) || !/overlay visible=0/.test(cleared)) {
      throw new Error("Annotation card did not clear before physical hover: " + cleared);
    }
    if (!visibleCanvasPoint({ x: midX, y })) throw new Error("Physical hover point is not exposed");
    const real = clientToScreen(canvas, midX, y);
    const state = async () => {
      const r = await client.request(C.TestMarkupAnnots, []);
      const result = String(r[1] ?? "");
      if (r[0] !== 0 || !/editToolbar=1/.test(result)) throw new Error("Missing markup state: " + result);
      return result;
    };
    if (!setCursorPos(real.x, real.y)) throw new Error("Unable to move physical pointer onto highlight");
    await pollUntil(state, (s) => /hover=1/.test(s) && !!overlay(s), { error: (s) => "Card not shown on real hover: " + s });
    await sleep(200);
    const held = await state();
    if (!/hover=1/.test(held) || !overlay(held)) throw new Error("Card disappeared during real hover: " + held);
    if (!setCursorPos(physical.x, physical.y)) throw new Error("Unable to move physical pointer off highlight");
    await pollUntil(state, (s) => /hover=0/.test(s) && /overlay visible=0/.test(s), { error: (s) => "Card did not hide after real move: " + s });
    console.log("PASS: highlight card follows two distinct event positions with the physical pointer elsewhere; real hover shows and hides normally");
  } finally {
    setCursorPos(cursor.x, cursor.y);
    client.close();
    await killAndWait(proc);
  }
}

if (import.meta.main) await runStandalone(testit);
