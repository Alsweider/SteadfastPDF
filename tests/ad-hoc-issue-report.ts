import assert from "node:assert/strict";
import { mkdir, mkdtemp, writeFile } from "node:fs/promises";
import { join } from "node:path";
import { ControlCommand, withControlledSumatra } from "./control.ts";
import { EXE, makeOneLinePdf, prepareTestEnvironment, runStandalone, tmpPath } from "./util.ts";

export async function testit(): Promise<void> {
  const secret = "local-test-setting-not-for-github";
  const pdfName = "local-document-not-for-github.pdf";
  const subject = "Report café & issue #1";
  const description = "Steps to reproduce:\n1. Open a file.\n2. Look at it.";
  let uploadRequests = 0;
  const server = Bun.serve({
    hostname: "127.0.0.1",
    port: 0,
    fetch() {
      uploadRequests++;
      return new Response("Unexpected upload", { status: 500 });
    },
  });
  const scratch = await mkdtemp(tmpPath("issue-report-"));
  const settingsDir = join(scratch, "settings");
  const pdf = join(scratch, pdfName);
  try {
    await mkdir(settingsDir);
    await writeFile(join(settingsDir, "SumatraPDF-settings.txt"), `OnlineApiKey = ${secret}\n`);
    await writeFile(pdf, makeOneLinePdf("local test document"));
    await withControlledSumatra(
      EXE,
      async (client) => {
        const dialog = async (...args: string[]) =>
          String((await client.request(ControlCommand.TestIssueReport, args))[1] ?? "");

        const started = Date.now();
        let documentLoaded = false;
        while (Date.now() - started < 20_000) {
          const [, value] = await client.request(ControlCommand.TestCurrentTab);
          if (/^path=.+ page=[1-9]/.test(String(value ?? ""))) {
            documentLoaded = true;
            break;
          }
          await Bun.sleep(100);
        }
        assert.ok(documentLoaded, "document did not finish loading");

        for (const [command, title] of [
          ["CmdRequestFeature", "Request Feature"],
          ["CmdReportBug", "Report Bug"],
        ]) {
          await client.request(ControlCommand.TestInvokeCommand, [command]);
          assert.equal(await dialog("state"), title);
          await dialog("submit", subject, "");
          assert.match(await dialog("status"), /Enter a subject and a description/);
          await dialog("submit", subject, "x".repeat(9000));
          assert.match(await dialog("status"), /too long/);

          // In test mode the app records the URL instead of opening a browser.
          const reportTitle = `${subject} - ${title}`;
          await dialog("submit", reportTitle, description, "0");
          const url = new URL(await dialog("result"));
          assert.equal(url.origin + url.pathname, "https://github.com/Alsweider/SteadfastPDF/issues/new");
          assert.equal(url.searchParams.get("title"), reportTitle);
          const body = url.searchParams.get("body") || "";
          assert.match(body, /SteadfastPDF/);
          assert.ok(body.includes(description));
          assert.ok(!body.includes("Private attachments") && !body.includes(pdfName) && !body.includes(secret));
          for (let i = 0; i < 50 && (await dialog("state")); i++) await Bun.sleep(20);
          assert.equal(await dialog("state"), "", "report form did not close");
        }
      },
      ["-lang", "en", "-appdata", settingsDir, "-sendmeafile-url", server.url.origin, "-sendmeafile-api-key", "test-token", pdf],
    );
    assert.equal(uploadRequests, 0, "the report dialog contacted an attachment server");
  } finally {
    server.stop(true);
  }
}

if (import.meta.main) {
  if (process.argv.includes("--ci")) {
    // CI has already built the executable. Bun runs this test directly.
    prepareTestEnvironment();
    await testit();
    console.log("SteadfastPDF bug and feature reports opened locally; no attachment requests.");
  } else {
    await runStandalone(testit);
  }
}
