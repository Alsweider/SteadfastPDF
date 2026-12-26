// Exercise the actual Connect action rather than bypassing session consent.
import { ControlCommand, type ControlClient } from "./control.ts";
import { USE_NG, cmdId, pollUntil } from "./util.ts";
import { closeToolWindow, pressEnter, sendCommand, waitForFrame, waitToolWindow } from "./win-automation.ts";
import { enumChildWindows, getClassName } from "./winapi.ts";

export const webTool = "sumatrapdfweb";
export const webTitle = "Link SumatraPDF Web";

export async function openWebDialog(client: ControlClient, pid: number): Promise<number> {
  const frame = await waitForFrame(pid);
  sendCommand(frame, cmdId("CmdSumatraPDFWeb"));
  const dlg = await waitToolWindow(client, pid, webTool, { title: webTitle });
  if (!dlg) throw new Error("No SumatraPDF Web dialog");
  return dlg;
}

export async function connectWebDialog(client: ControlClient, dlg: number) {
  if (!USE_NG) {
    let edit = 0;
    enumChildWindows(dlg, (hwnd) => {
      if (getClassName(hwnd) === "Edit") edit = hwnd;
      return !edit;
    });
    if (!edit) throw new Error("No SumatraPDF Web key edit");
    await pressEnter(edit);
    return;
  }
  const button = await pollUntil(
    async () => {
      const raw = String((await client.request(ControlCommand.TestToolWindow, ["layout", webTool]))[1] ?? "");
      return raw.split("\n").find((l) => l.startsWith("node ") && l.includes("label='Connect'"));
    },
    (l) => !!l,
    { error: () => "No Connect button" },
  );
  const m = /rect=(-?\d+),(-?\d+),(\d+),(\d+)/.exec(button!);
  if (!m) throw new Error("No Connect button rectangle");
  await client.request(ControlCommand.TestToolWindow, [
    "input",
    webTool,
    "click",
    +m[1]! + Math.floor(+m[3]! / 2),
    +m[2]! + Math.floor(+m[4]! / 2),
    0,
    0,
  ]);
}

export async function connectWebSession(client: ControlClient, pid: number, listRequests: () => number) {
  const dlg = await openWebDialog(client, pid);
  const before = listRequests();
  await connectWebDialog(client, dlg);
  // The keychain read can complete asynchronously. Closing before a real
  // list request reaches the mock server would cancel the consent callback.
  // Wait for the request, not the response (the hash regression holds it).
  await pollUntil(listRequests, (count) => count > before, {
    error: () => "Connect did not initiate a file list request",
  });
  await closeToolWindow(client, webTool, dlg);
  await pollUntil(
    () => waitToolWindow(client, pid, webTool, { timeoutMs: 0 }),
    (h) => !h,
  );
}
