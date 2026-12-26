// CmdSumatraPDFWeb opens the "Link SumatraPDF Web" dialog. With a saved API key
// explicitly connecting lists the account's files from the configured server; a local server
// stands in for the website, so the test needs no network.
//
// Run: bun tests/sumatrapdf-web-dialog.ts [--no-build] [-ng]   (or via tests/run-almost-all.ts)

import { join } from "node:path";
import { existsSync, readFileSync, writeFileSync } from "node:fs";
import { ControlCommand } from "./control.ts";
import { ROOT, USE_NG, cmdId, pollUntil, runStandalone, SLOW_BUILD_FACTOR, writeAppdata } from "./util.ts";
import {
  closeToolWindow,
  ngToolWindow,
  sendCommand,
  waitToolWindow,
  launchControlled,
  killAndWait,
} from "./win-automation.ts";
import { connectWebDialog, openWebDialog } from "./web-session-helper.ts";
import { sleep } from "./winapi.ts";

const kPort = 9332;
const kListRowDy = 24;
const kTitle = "Link SumatraPDF Web";
const kToolName = "sumatrapdfweb";
const kKey = "so_abcdefghij_0123456789abcdef0123456789abcdef";
const kFiles = [
  { name: "alpha-web-test.pdf", size: 1234 },
  { name: "beta-web-test.pdf", size: 2048 },
];

async function waitFor(
  what: string,
  fn: () => boolean | Promise<boolean>,
  timeoutMs = 8000,
  detail: () => string = () => "",
): Promise<void> {
  const deadline = Date.now() + timeoutMs * SLOW_BUILD_FACTOR;
  while (!(await fn())) {
    if (Date.now() > deadline) {
      throw new Error(`sumatrapdf-web-dialog: ${what} ${detail()}`);
    }
    await sleep(50);
  }
}

export async function testit(): Promise<void> {
  const auths: string[] = [];
  const server = Bun.serve({
    port: kPort,
    hostname: "127.0.0.1",
    fetch(req) {
      const url = new URL(req.url);
      if (url.pathname !== "/api/files") {
        return new Response("not found", { status: 404 });
      }
      auths.push(req.headers.get("authorization") ?? "");
      return Response.json({ files: kFiles });
    },
  });

  try {
    const pdf = join(ROOT, "tests", "issue-5871.pdf");
    const appdata = writeAppdata(
      "sumatrapdf-web-dialog",
      [
        "UiLanguage = en",
        "RestoreSession = false",
        "ShowStartPage = true",
        "RememberOpenedFiles = true",
        "HomePageViewMode = list",
        "CheckForUpdates = false",
        `OnlineServer = http://127.0.0.1:${kPort}`,
        `OnlineApiKey = ${kKey}`,
        `FileStates [\n\t[\n\t\tFilePath = ${pdf}\n\t\tOpenCount = 5\n\t]\n]`,
      ].join("\n"),
    );

    const args = ["-appdata", appdata, "-window-pos", "1100x900@40x40", pdf];
    const app = await launchControlled(args, { saveSettings: true });
    try {
      const { client, proc, frame } = app;
      const pid = proc.pid!;
      await client.waitForRenderIdle(30000);
      await client.setNotificationsEnabled(false);

      sendCommand(frame, cmdId("CmdSumatraPDFWeb"));
      const dlg = await waitToolWindow(client, pid, kToolName, { title: kTitle });
      if (!dlg) {
        throw new Error(`sumatrapdf-web-dialog: no "${kTitle}" window after CmdSumatraPDFWeb`);
      }

      // Even a saved key must not be sent on launch or just opening the dialog.
      await sleep(600);
      if (auths.length) throw new Error("Connected without explicit consent");
      await closeToolWindow(client, kToolName, dlg);
      await waitFor(
        "the window did not close",
        async () => !(await waitToolWindow(client, pid, kToolName, { timeoutMs: 0 })),
      );
      if (auths.length) throw new Error("Closing dialog contacted service");
      const connectedDlg = await openWebDialog(client, pid);
      await connectWebDialog(client, connectedDlg);
      // the explicit Connect action lists the files with the saved key
      await waitFor("the file list was not requested", () => auths.length > 0);
      if (auths[0] !== `Bearer ${kKey}`) {
        throw new Error(`sumatrapdf-web-dialog: Authorization is "${auths[0]}"`);
      }

      // a second command focuses the window, it does not open another
      sendCommand(frame, cmdId("CmdSumatraPDFWeb"));
      await sleep(300);
      if (USE_NG) {
        let raw = "";
        await waitFor(
          "the list does not show the files",
          async () => {
            raw = String((await client.request(ControlCommand.TestToolWindow, ["layout", kToolName]))[1] ?? "");
            // the rows are drawn text, not nodes: the list scrolls over one row per file
            const m = /scroll rect=\S+ content=\d+,(\d+)/.exec(raw);
            return Number(m?.[1] ?? 0) === kFiles.length * kListRowDy;
          },
          8000,
          () => raw,
        );
        const info = await ngToolWindow(client, kToolName);
        if (!info || info.title !== kTitle) {
          throw new Error("sumatrapdf-web-dialog: the window is gone or retitled");
        }
      }

      await closeToolWindow(client, kToolName, connectedDlg);
      await waitFor(
        "the window did not close",
        async () => !(await waitToolWindow(client, pid, kToolName, { timeoutMs: 0 })),
      );
    } finally {
      app.client.close();
      await killAndWait(app.proc);
    }
    // Real cold start: a previous connection does not authorise the next process.
    auths.length = 0;
    const restarted = await launchControlled(["-appdata", appdata], { saveSettings: true });
    try {
      // WaitRenderIdle requires a loaded document. This cold start deliberately
      // opens the home page: wait for its actual local history row instead.
      await waitFor("home page did not show local history after restart", async () => {
        const rows = String((await restarted.client.request(ControlCommand.TestHomeListRows, []))[1] ?? "");
        return rows.startsWith("OK") && rows.includes(`path=${pdf}`);
      });
      await sleep(1000);
      if (auths.length) throw new Error("The new session connected on its own");
      const dlg = await openWebDialog(restarted.client, restarted.proc.pid!);
      await sleep(500);
      if (auths.length) throw new Error("Opening the dialog after restart contacted the service");
      await connectWebDialog(restarted.client, dlg);
      await waitFor("explicit reconnect did not request the file list", () => auths.length > 0);
      if (auths[0] !== `Bearer ${kKey}`) throw new Error("Saved key not retained");
      console.log(
        "sumatrapdf-web-dialog: cold start and opening dialog made no requests; explicit connection and reconnect succeeded",
      );
    } finally {
      restarted.client.close();
      await killAndWait(restarted.proc);
    }

    // Both origins are intentionally allowed test endpoints. A previously
    // usable protected credential must not be sent when just its configured
    // recipient changes. The worker's fixed diagnostic confirms it tried to
    // open the saved credential instead of merely waiting for a network error.
    const settingsPath = join(appdata, "SumatraPDF-settings.txt");
    const saved = readFileSync(settingsPath, "utf8");
    if (saved.includes(kKey) || !/^OnlineApiKey = @local-secret:v1:dpapi:/m.test(saved)) {
      throw new Error("sumatrapdf-web-dialog: saved credential is not protected");
    }
    const changed = saved.replace(
      `OnlineServer = http://127.0.0.1:${kPort}`,
      `OnlineServer = http://localhost:${kPort}`,
    );
    if (changed === saved) throw new Error("sumatrapdf-web-dialog: could not change test origin");
    writeFileSync(settingsPath, changed);
    const logPath = join(appdata, "wrong-origin.log");
    auths.length = 0;
    const wrongOrigin = await launchControlled(["-appdata", appdata, "-log-to-file", logPath], { saveSettings: true });
    try {
      const dlg = await openWebDialog(wrongOrigin.client, wrongOrigin.proc.pid!);
      await connectWebDialog(wrongOrigin.client, dlg);
      await waitFor(
        "saved key was not rejected at the changed origin",
        () =>
          existsSync(logPath) &&
          readFileSync(logPath, "utf8").includes(
            "Saved Web credential could not be unlocked for the configured origin",
          ),
      );
      if (auths.length) throw new Error("Credential was sent to a different configured origin");
      if (readFileSync(logPath, "utf8").includes(kKey)) throw new Error("Plaintext credential appeared in the log");
      console.log("sumatrapdf-web-dialog: protected key was rejected at the changed origin before any request");
      if (USE_NG) {
        // Put the previously saved key in both older snapshots, then use the
        // actual Forget button. None may subsequently restore that key.
        writeFileSync(`${settingsPath}.bak`, saved);
        writeFileSync(`${settingsPath}.bak.recovery`, saved);
        const forget = await pollUntil(
          async () => {
            const layout = String(
              (await wrongOrigin.client.request(ControlCommand.TestToolWindow, ["layout", kToolName]))[1] ?? "",
            );
            return layout.split("\n").find((l) => l.startsWith("node ") && l.includes("label='Forget key'"));
          },
          (row) => !!row,
          { error: "No Forget key button" },
        );
        const rect = /rect=(-?\d+),(-?\d+),(\d+),(\d+)/.exec(forget!);
        if (!rect) throw new Error("No Forget key rectangle");
        await wrongOrigin.client.request(ControlCommand.TestToolWindow, [
          "input",
          kToolName,
          "click",
          +rect[1]! + Math.floor(+rect[3]! / 2),
          +rect[2]! + Math.floor(+rect[4]! / 2),
          0,
          0,
        ]);
        await waitFor("forgotten key still present in a settings snapshot", () => {
          return [settingsPath, `${settingsPath}.bak`, `${settingsPath}.bak.recovery`].every((p) => {
            if (!existsSync(p)) return false;
            const bytes = readFileSync(p, "utf8");
            // Every occurrence must be absent or empty.
            return [...bytes.matchAll(/^\s*OnlineApiKey\s*=([^\r\n]*)/gm)].every((m) => !m[1]!.trim());
          });
        });
        if (auths.length) throw new Error("Forgetting the saved key contacted the service");
        console.log("sumatrapdf-web-dialog: actual Forget action removed the key from all three snapshots");
      }
    } finally {
      wrongOrigin.client.close();
      await killAndWait(wrongOrigin.proc);
    }
  } finally {
    server.stop(true);
  }
}

if (import.meta.main) {
  await runStandalone(testit);
}
