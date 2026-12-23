// Back follows link origins even after pausing, turning pages and scrolling.
import { writeFileSync } from "node:fs";
import { join } from "node:path";
import { ControlCommand } from "./control.ts";
import { favNav } from "./edit-favorites.ts";
import { assemblePdf, cmdId, pollUntil, runStandalone, USE_NG, writeAppdata } from "./util.ts";
import { killAndWait, launchControlled, sendCommand } from "./win-automation.ts";

function linkedPdf(): string {
  const objects = [
    "<< /Type /Catalog /Pages 2 0 R >>",
    "<< /Type /Pages /Count 5 /Kids [3 0 R 4 0 R 5 0 R 6 0 R 7 0 R] >>",
  ];
  // Page 1 links to 4, page 5 links to 3. Page objects start at 3.
  for (const target of [4, 0, 0, 0, 3]) {
    const link = target ? `/Annots [<< /Subtype /Link /Rect [20 720 100 760] /Dest [${target + 2} 0 R /Fit] >>]` : "";
    objects.push(`<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] ${link} >>`);
  }
  return assemblePdf(objects);
}

export async function testit(): Promise<void> {
  const dir = writeAppdata("issue-6737", "DefaultDisplayMode = single page\nDefaultZoom = fit page");
  const pdf = join(dir, "links.pdf");
  writeFileSync(pdf, linkedPdf(), "latin1");
  const { proc, client, frame } = await launchControlled(["-appdata", dir, pdf]);
  try {
    const command = async (name: string) => {
      if (USE_NG) {
        const res = await client.request(ControlCommand.TestInvokeCommand, [name]);
        if (res[0] !== 0) throw new Error(`${name}: ${res[1]}`);
      } else {
        sendCommand(frame, cmdId(name));
      }
    };
    const expectPage = (page: number) =>
      pollUntil(
        () => favNav(client, "page"),
        (s) => Number(/OK page=(\d+)/.exec(s)?.[1]) === page,
        { error: (last) => `expected page ${page}, got ${last}` },
      );
    async function followLink(page: number) {
      await client.waitForRenderIdle();
      await command("CmdToggleKeyboardLinkFollowing");
      const hint = await pollUntil(
        async () => {
          const res = await client.request(ControlCommand.TestKeyboardLinkFollow, []);
          return / hint=([A-Z]+)$/m.exec(String(res[1]))?.[1] ?? "";
        },
        (s) => s.length > 0,
      );
      await client.request(ControlCommand.TestKeyboardLinkFollow, ["char", hint]);
      await expectPage(page);
    }

    await followLink(4);
    await Bun.sleep(1700); // Exceed the former 1.5 s history threshold.
    await command("CmdGoToNextPage");
    await expectPage(5);
    await followLink(3);
    await command("CmdGoToPrevPage");
    await expectPage(2);
    await command("CmdZoom200");
    await client.waitForRenderIdle();
    await command("CmdScrollDown");
    await pollUntil(
      async () => String((await client.request(ControlCommand.TestScrollState, []))[1]),
      (s) => Number(/ y=([\d.]+)/.exec(s)?.[1]) > 0,
    );
    await command("CmdNavigateBack");
    await expectPage(5);
    await command("CmdNavigateBack");
    await expectPage(1);
    await command("CmdNavigateForward");
    await expectPage(5);
    await command("CmdNavigateForward");
    await expectPage(2);
  } finally {
    client.close();
    await killAndWait(proc);
  }
}

if (import.meta.main) {
  await runStandalone(testit);
}
