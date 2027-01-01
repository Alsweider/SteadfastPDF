// Free text made in a rotated view is upright in that view (#5191): the box is
// placed at the click with its text running left to right on the screen, and
// more lines make it higher downward on the screen.

import assert from "node:assert/strict";
import { createHash } from "node:crypto";
import { existsSync, mkdirSync, readFileSync, readdirSync, rmSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { ControlClient, ControlCommand } from "./control.ts";
import { cmdId, makeBlankPdf, pollUntil, runStandalone, tmpPath, USE_NG } from "./util.ts";
import {
  enumChildWindows,
  getClassName,
  getClientRect,
  getControlText,
  packCoords,
  sendMessage,
  sendText,
  WM_CHAR,
  WM_COMMAND,
} from "./winapi.ts";
import { findCanvas, killAndWait, launchControlled, sendCommandSync } from "./win-automation.ts";

type Rect = { x: number; y: number; dx: number; dy: number };

const NAME = "free-text-rotated-view";
const LINES = 14;

async function editState(client: ControlClient): Promise<{ active: boolean; rect: Rect; text: string }> {
  const raw = String((await client.request(ControlCommand.TestMarkupAnnots, []))[1] ?? "");
  const m = /freeTextEdit active=(\d) rect=(-?\d+),(-?\d+),(-?\d+),(-?\d+) text=(.*)/.exec(raw);
  if (!m) {
    throw new Error(`${NAME}: no freeTextEdit line\n${raw}`);
  }
  return { active: m[1] === "1", rect: { x: +m[2]!, y: +m[3]!, dx: +m[4]!, dy: +m[5]! }, text: m[6]!.trim() };
}

async function waitForEdit(client: ControlClient, active: boolean) {
  return pollUntil(
    () => editState(client),
    (s) => s.active === active,
    { error: `${NAME}: in-place edit did not become ${active}` },
  );
}

// screen rect of the selected annotation
async function selectedRect(client: ControlClient): Promise<Rect> {
  const raw = String((await client.request(ControlCommand.TestAnnotEditorLayout, [0, 0]))[1] ?? "");
  const m = / annotRect=(-?\d+),(-?\d+),(\d+),(\d+)/.exec(raw);
  if (!m) {
    throw new Error(`${NAME}: no selected annotation: ${raw}`);
  }
  return { x: +m[1]!, y: +m[2]!, dx: +m[3]!, dy: +m[4]! };
}

function findBox(canvas: number, text: string): number {
  let found = 0;
  enumChildWindows(canvas, (hwnd) => {
    if (getClassName(hwnd) === "Edit" && getControlText(hwnd).startsWith(text)) {
      found = hwnd;
    }
    return !found;
  });
  return found;
}

function near(a: number, b: number): boolean {
  return Math.abs(a - b) <= 3;
}

async function testRotation(rotation: number): Promise<void> {
  const dir = tmpPath(`${NAME}-${rotation}`);
  rmSync(dir, { recursive: true, force: true });
  const appdata = join(dir, "appdata");
  mkdirSync(appdata, { recursive: true });
  const pdf = join(dir, "blank.pdf");
  const input = Buffer.from(makeBlankPdf(), "latin1");
  writeFileSync(pdf, input);
  writeFileSync(
    join(appdata, "SumatraPDF-settings.txt"),
    "UiLanguage = en\nRestoreSession = false\nShowStartPage = false\nCheckForUpdates = false\nOfflineMode = true\nReuseInstance = false\nAnnotationRecovery = true\nSaveSessionInterval = 30\n",
  );

  const args = ["-appdata", appdata, "-view", "single page", "-zoom", "fit page", pdf];
  const { proc, client, frame } = await launchControlled(args, { saveSettings: true });
  try {
    await client.waitForRenderIdle();
    await client.setNotificationsEnabled(false);
    const canvas = findCanvas(frame);
    sendCommandSync(frame, cmdId("CmdToggleEditPDF"));
    for (let i = 0; i < rotation; i += 90) {
      sendCommandSync(frame, cmdId("CmdRotateRight"));
    }
    await client.waitForRenderIdle();

    const rc = getClientRect(canvas);
    const pt = { x: Math.floor(rc.right / 2), y: Math.floor(rc.bottom / 3) };
    sendMessage(frame, WM_COMMAND, cmdId("CmdCreateAnnotFreeText"), packCoords(pt.x, pt.y));
    const edit = await waitForEdit(client, true);
    const created = await selectedRect(client);
    // a box without a preview is 200 x 100
    if (!near(created.dx, created.dy * 2)) {
      throw new Error(`${NAME}: ${rotation}: the box is not upright: ${JSON.stringify(created)}`);
    }
    if (!near(created.x, edit.rect.x) || !near(created.y, edit.rect.y) || !near(created.dx, edit.rect.dx)) {
      throw new Error(`${NAME}: ${rotation}: box ${JSON.stringify(edit.rect)}, annotation ${JSON.stringify(created)}`);
    }

    const box = USE_NG ? frame : findBox(canvas, edit.text.slice(0, 10));
    if (!box) {
      throw new Error(`${NAME}: ${rotation}: edit control not found`);
    }
    const lines = Array.from({ length: LINES }, (_, i) => `line ${i + 1}`);
    sendText(box, lines.join("\r\n"));
    await pollUntil(
      () => editState(client),
      (s) => s.text === lines.join("|"),
    );
    sendMessage(box, WM_CHAR, 0x0a, 0);
    await waitForEdit(client, false);
    await client.waitForRenderIdle();

    const grown = await selectedRect(client);
    if (!near(grown.x, created.x) || !near(grown.y, created.y) || !near(grown.dx, created.dx)) {
      throw new Error(`${NAME}: ${rotation}: the box moved: ${JSON.stringify(created)}, ${JSON.stringify(grown)}`);
    }
    // 14 lines of 12 pt text, 1.2 apart
    const want = (created.dy * LINES * 12 * 1.2) / 100;
    if (Math.abs(grown.dy - want) > 4) {
      throw new Error(`${NAME}: ${rotation}: the box is ${grown.dy} high, want ${want}`);
    }
    assert.deepEqual(readFileSync(pdf), input, "ordinary editing changed the original file");
    const checkpoint = await client.request(ControlCommand.TestMarkupAnnots, ["checkpoint"]);
    assert.equal(checkpoint[0], 0, String(checkpoint[1]));
    const recovery = join(appdata, "AnnotationRecovery");
    const deltas = readdirSync(recovery).filter((name) => name.endsWith(".delta"));
    assert.equal(deltas.length, 1, "the rotated edit must have a recovery checkpoint");
    const delta = readFileSync(join(recovery, deltas[0]!));
    assert.equal(delta.subarray(0, 8).toString(), "SPDFAR01");
    assert.deepEqual(delta.subarray(40, 72), createHash("sha256").update(input).digest());
    assert.deepEqual(delta.subarray(8, 40), createHash("sha256").update(delta.subarray(40)).digest());
    assert.deepEqual(readFileSync(pdf), input, "taking a checkpoint changed the original");
    const save = await client.request(ControlCommand.TestInvokeCommand, ["CmdSaveAnnotations"]);
    assert.equal(save[0], 0, String(save[1]));
    await pollUntil(async () => String((await client.request(ControlCommand.TestMarkupAnnots, []))[1]),
      (s) => /\bannotations=1\b/.test(s) && /\bmodified=0\b/.test(s),
      { error: (s) => `explicit save did not clear the modified state: ${s}` });
    assert.notDeepEqual(readFileSync(pdf), input);
    assert(!existsSync(join(recovery, deltas[0]!)), "normal save left a stale checkpoint");
    console.log(`PASS: ${rotation}° upright box, growth, checkpoint and explicit save`);
  } finally {
    client.close();
    await killAndWait(proc);
  }
  const reopened = await launchControlled(args, { saveSettings: true });
  try {
    await reopened.client.waitForRenderIdle();
    await pollUntil(async () => String((await reopened.client.request(ControlCommand.TestMarkupAnnots, []))[1]),
      (s) => /\bannotations=1\b/.test(s) && /\bmodified=0\b/.test(s),
      { error: (s) => `saved annotation missing after reopen: ${s}` });
    console.log(`PASS: ${rotation}° saved annotation reopened`);
  } finally {
    reopened.client.close();
    await killAndWait(reopened.proc);
  }
}

export async function testit(): Promise<void> {
  for (const rotation of [0, 90, 180, 270]) {
    await testRotation(rotation);
  }
  console.log(`${NAME}: OK`);
}

if (import.meta.main) {
  await runStandalone(testit);
}
