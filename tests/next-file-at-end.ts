// #6746: page navigation must stay in the document even while the next-file
// hint is visible. Only an explicit file navigation command should switch files.
import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { ControlCommand, type ControlClient } from "./control.ts";
import { cmdId, makePdf, pollUntil, runStandalone, writeAppdata } from "./util.ts";
import { killAndWait, launchControlled, pressKey, sendCommand, sendCommandSync, waitForTitle } from "./win-automation.ts";
import { getWindowText, VK_RIGHT } from "./winapi.ts";

async function hint(client: ControlClient): Promise<string> {
  const [code, text] = await client.request(ControlCommand.TestDisplayMode, ["next-file-hint"]);
  if (code !== 0) throw new Error(String(text));
  return String(text).trim();
}

async function checkLastPage(smooth: boolean): Promise<void> {
  // Fit Page leaves only blank padding below the page. At 200% a single
  // animated line scroll should reach the bottom without a second input.
  const settings = smooth
    ? "DefaultZoom = 200\nSmoothScroll = true\nScrollLineAmount = 10000"
    : "DefaultZoom = fit page\nPaddingAfterLastPage = true";
  const dir = writeAppdata("next-file-at-end", "UiLanguage = en\nOfflineMode = true\nCheckForUpdates = false\nRestoreSession = false\nReuseInstance = false\nShowFileNavigateHint = true\nDefaultDisplayMode = continuous\n" + settings + "\n");
  for (const f of ["a.pdf", "b.pdf"]) {
    writeFileSync(join(dir, f), makePdf(3, 612, 0, 0), "latin1");
  }
  const { proc, client, frame } = await launchControlled(["-appdata", dir, join(dir, "a.pdf")]);
  try {
    await client.waitForRenderIdle();
    sendCommand(frame, cmdId("CmdGoToLastPage"));
    await client.waitForRenderIdle();
    if (smooth) {
      if (await hint(client)) throw new Error("hint before reaching the bottom of the last page");
      sendCommand(frame, cmdId("CmdScrollDown"));
    }
    await pollUntil(
      () => hint(client),
      (m) => m.includes("b.pdf"),
      { error: (m) => `missing hint at last page (smooth=${smooth}): '${m}'` },
    );
    sendCommand(frame, cmdId("CmdGoToFirstPage"));
    await pollUntil(
      () => hint(client),
      (m) => !m,
      { error: (m) => `hint still visible on first page: '${m}'` },
    );
  } finally {
    client.close();
    await killAndWait(proc);
  }
}

async function run(presenting: boolean, enabled: boolean): Promise<void> {
  const mode = presenting ? "presentation" : "reading";
  // Fit the whole page regardless of viewport size and runner DPI.
  const settings = "DefaultZoom = fit page\nUiLanguage = en\nCheckForUpdates = false\nRestoreSession = false\nReuseInstance = false\n" +
    `ShowFileNavigateHint = ${enabled}\n`;
  const dir = writeAppdata("next-file-at-end", settings);
  for (const f of ["a.pdf", "b.pdf"]) {
    writeFileSync(join(dir, f), makePdf(1, 612, 0, 0), "latin1");
  }
  const { proc, client, frame } = await launchControlled(["-appdata", dir, join(dir, "a.pdf")]);
  try {
    await client.waitForRenderIdle();
    sendCommandSync(frame, cmdId("CmdZoomFitPageAndSinglePage"));
    await client.waitForRenderIdle();
    if (presenting) {
      sendCommand(frame, cmdId("CmdTogglePresentationMode"));
      await client.waitForRenderIdle();
    }
    const [, initial] = await client.request(ControlCommand.TestDisplayMode, ["next-file-state"]);
    console.log(`${mode} hint=${enabled}: ${initial}`);
    if (!/bottom=1\b/.test(String(initial))) throw new Error(`${mode}: fixture is not at document end: ${initial}`);
    sendCommandSync(frame, cmdId("CmdGoToNextPage"));
    if (enabled) {
      try {
        await pollUntil(
          () => hint(client),
          (m) => m.includes("b.pdf"),
          { error: (m) => `${mode}: missing next-file hint ('${m}')` },
        );
      } catch (e) {
        const [, state] = await client.request(ControlCommand.TestDisplayMode, ["next-file-state"]);
        throw new Error(`${e} / ${state}`);
      }
    }
    await pressKey(frame, VK_RIGHT);
    await pressKey(frame, VK_RIGHT);
    for (const cmd of ["CmdScrollDown", "CmdScrollDownHalfPage", "CmdScrollDownPage", "CmdGoToNextPage"]) {
      sendCommand(frame, cmdId(cmd));
    }
    await client.waitForRenderIdle();
    const title = getWindowText(frame);
    if (!title.includes("a.pdf")) throw new Error(`${mode}: page navigation switched files: ${title}`);
    const msg = await hint(client);
    if (msg.includes("b.pdf") !== enabled) throw new Error(`${mode}: unexpected hint '${msg}'`);

    sendCommand(frame, cmdId("CmdOpenNextFileInFolder"));
    await waitForTitle(frame, (t) => t.includes("b.pdf"));
    await client.waitForRenderIdle();
    if (presenting) {
      const [, state] = await client.request(ControlCommand.TestDisplayMode, ["get"]);
      if (!/presentation=1/.test(String(state))) throw new Error(`Left presentation mode: ${state}`);
    }
    sendCommand(frame, cmdId("CmdOpenPrevFileInFolder"));
    await waitForTitle(frame, (t) => t.includes("a.pdf"));
  } finally {
    client.close();
    await killAndWait(proc);
  }
}

export async function testit(): Promise<void> {
  await checkLastPage(false);
  await checkLastPage(true);
  await run(false, true);
  await run(true, true);
  await run(false, false);
  console.log("PASS: page navigation stays in the document; explicit file navigation works (reading and presentation)");
}

if (import.meta.main) await runStandalone(testit);
