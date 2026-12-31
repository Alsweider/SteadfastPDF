// Finish a real asynchronous Merge PDF Save As when its tool and reader close.
// Use different page widths to verify every page in order, and leave the
// source documents untouched. Run: bun tests/quit-during-pdf-merge.ts [--no-build] [-ng]
import { existsSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { ControlCommand, withControlledSumatra } from "./control.ts";
import { IS_WIN } from "./host.ts";
import { cmdId, EXE, makePdf, pollUntil, runStandalone, writeAppdata } from "./util.ts";
import { sendCommand, waitForFrame } from "./win-automation.ts";

const NAME = "quit-during-pdf-merge";

export async function testit(): Promise<void> {
  if (!IS_WIN) {
    console.log(`SKIP ${NAME}: Windows UI test`);
    return;
  }
  const dir = writeAppdata(NAME, "UiLanguage = en\nCheckForUpdates = false\nOfflineMode = true\nRestoreSession = false\n");
  const first = join(dir, "first.pdf");
  const second = join(dir, "second.pdf");
  const output = join(dir, "merged.pdf");
  // A larger merge exercises the worker without assumptions about screen DPI.
  const sourceA = Buffer.from(makePdf(300, 601, 0, 0), "latin1");
  const sourceB = Buffer.from(makePdf(200, 1201, 0, 0), "latin1");
  writeFileSync(first, sourceA);
  writeFileSync(second, sourceB);
  let reader: Bun.Subprocess | undefined;
  let stage = "starting the reader";
  const progress = (next: string) => {
    stage = next;
    console.log(`${NAME}: ${stage}`);
  };
  const watchdog = setTimeout(() => {
    console.error(`${NAME}: timed out while ${stage}`);
    if (reader && reader.exitCode === null) reader.kill();
    process.exit(1);
  }, 120_000);
  try {
    await withControlledSumatra(EXE, async (client, proc) => {
      reader = proc;
      await client.waitForRenderIdle();
      const frame = await waitForFrame(proc.pid!);
      progress("showing page thumbnails");
      sendCommand(frame, cmdId("CmdToggleThumbnails"));
      await pollUntil(
        () => client.request(ControlCommand.TestSidebarThumbnails, []),
        (res) => res[0] === 0 && /thumbnails=1 count=300\b/.test(String(res[1])),
        { error: (res) => `sidebar did not show 300 pages: ${res}` },
      );
      progress("opening Merge PDF");
      const open = await client.request(ControlCommand.TestMergePdf, ["open", "", 0]);
      if (open[0] !== 0 || !String(open[1]).includes("items=0:1")) {
        throw new Error(`Merge PDF did not open: ${open}`);
      }
      const add = await client.request(ControlCommand.TestMergePdf, ["add", second, 300]);
      if (add[0] !== 0 || !String(add[1]).includes("added=1")) {
        throw new Error(`second source not added: ${add}`);
      }
      progress("starting asynchronous Save As and closing its tool");
      const start = await client.request(ControlCommand.TestMergePdf, ["startsaveas-close", output, 0]);
      if (start[0] !== 0 || start[1] !== "OK started") throw new Error(`save did not start: ${start}`);
      progress("requesting immediate normal exit");
    }, ["-appdata", dir, first]);
    if (reader?.exitCode !== 0) throw new Error(`reader did not exit normally: ${reader?.exitCode}`);
    if (!existsSync(output)) throw new Error("merged PDF was not written");
    if (!readFileSync(first).equals(sourceA) || !readFileSync(second).equals(sourceB)) {
      throw new Error("source PDF changed");
    }
    const expected = [...Array.from({ length: 300 }, (_, i) => 601 + i),
      ...Array.from({ length: 200 }, (_, i) => 1201 + i)].join(",");
    progress("reopening the output and checking all 500 page widths");
    await withControlledSumatra(EXE, async (client, proc) => {
      reader = proc;
      await client.waitForRenderIdle();
      const info = await client.request(ControlCommand.TestPageInfo, []);
      const match = /pages=(\d+) widths=([\d,]+)/.exec(String(info[1] ?? ""));
      if (info[0] !== 0 || !match || match[1] !== "500" || match[2] !== expected) {
        throw new Error(`merged PDF page count or order differs: ${String(info[1]).slice(0, 150)}`);
      }
    }, ["-appdata", dir, output]);
    if (reader?.exitCode !== 0) throw new Error("verification reader did not exit normally");
    console.log("PASS: quit-during-pdf-merge: complete ordered 500-page PDF, both sources unchanged, normal exit");
  } finally {
    clearTimeout(watchdog);
  }
}

if (import.meta.main) await runStandalone(testit);
