// Exercise a real signed document with fresh, synthetic CA URLs. All URLs in
// the fixture are loopback, and the EU trust-list cache is created locally.
// Run the normal startup path (no -for-testing masking automatic connections).
import { randomUUID } from "node:crypto";
import { ControlCommand } from "./control.ts";
import { makeCert, makeCrl, days, writeSignedPdf, writeEutlCache } from "./pki-chain.ts";
import { cmdId, pollUntil, runStandalone, tmpPath, writeAppdata } from "./util.ts";
import { launchControlled, killAndWait, sendCommandSync, waitForExit } from "./win-automation.ts";
import { WM_COMMAND, postMessage, sleep, waitForTopWindow } from "./winapi.ts";

export async function testit(): Promise<void> {
  if (process.platform !== "win32") {
    console.log("SKIP signature-network: Windows certificate backend only");
    return;
  }
  await verifyCertificateNetwork(false);
  await verifyCertificateNetwork(true);
}

async function verifyCertificateNetwork(quitDuringCheck: boolean): Promise<void> {
  const nonce = randomUUID();
  let releaseResponse = () => {};
  const responseGate = new Promise<void>(resolve => { releaseResponse = () => resolve(); });
  let heldResponse = false;
  let requests: string[] = [];
  const replies = new Map<string, { bytes: Buffer; type: string }>();
  const server = Bun.serve({ hostname: "127.0.0.1", port: 0, async fetch(request) {
    const path = new URL(request.url).pathname;
    requests.push(path);
    const reply = replies.get(path);
    if (quitDuringCheck && reply && !heldResponse) {
      heldResponse = true;
      await responseGate;
    }
    return reply ? new Response(reply.bytes, { headers: { "Content-Type": reply.type } }) : new Response("unknown", { status: 404 });
  } });
  const url = (item: string) => `http://127.0.0.1:${server.port}/${nonce}/${item}`;
  const root = makeCert({ name: `Offline test root ${nonce}`, isCa: true });
  const ca = makeCert({ name: `Offline test issuer ${nonce}`, issuer: root, isCa: true, crlUrl: url("issuer.crl") });
  const signer = makeCert({ name: `Offline test signer ${nonce}`, issuer: ca, issuerUrl: url("issuer.cer"), crlUrl: url("signer.crl") });
  replies.set(`/${nonce}/issuer.cer`, { bytes: ca.der, type: "application/pkix-cert" });
  replies.set(`/${nonce}/issuer.crl`, { bytes: makeCrl({ issuer: root }), type: "application/pkix-crl" });
  replies.set(`/${nonce}/signer.crl`, { bytes: makeCrl({ issuer: ca }), type: "application/pkix-crl" });
  const pdf = tmpPath(quitDuringCheck ? "signature-network-quit.pdf" : "signature-network.pdf");
  // No issuer supplied in the PDF, so an AIA fetch could complete the chain.
  writeSignedPdf(pdf, { signer });
  const dir = writeAppdata(quitDuringCheck ? "signature-network-quit" : "signature-network", "UiLanguage = en\nCheckForUpdates = false\nRestoreSession = false\n");
  writeEutlCache(dir, [{ cert: root, granted: [{ from: days(-100) }] }]);
  let app: Awaited<ReturnType<typeof launchControlled>> | undefined;
  try {
    app = await launchControlled(["-appdata", dir, pdf], { saveSettings: true, env: {} });
    const { client, proc, frame } = app;
    const signatures = async () => {
      const result = await pollUntil(() => client.request(ControlCommand.TestDocumentSignatures),
        r => r[0] !== 2, { timeoutMs: 20000 });
      if (result[0] !== 0) throw new Error(`Signature status unavailable: ${result}`);
      return String(result[1]);
    };
    await client.waitForRenderIdle();
    const before = await signatures();
    if (!before.includes("Status: Validity unknown")) throw new Error(`Expected local unknown verdict:\n${before}`);
    sendCommandSync(frame, cmdId("CmdProperties"));
    const buttons = async () => String((await client.request(ControlCommand.TestDocumentProperties, ["buttons"]))[1] ?? "");
    await pollUntil(buttons, s => s.includes("checkCertEnabled=1"), { timeoutMs: 10000 });
    await sleep(1000);
    if (requests.length) throw new Error(`Opening the document or Properties contacted a CA: ${requests}`);
    console.log("PASS: cold cache and missing issuer do not cause CA connections");

    async function answer(yes: boolean) {
      const result = await client.request(ControlCommand.TestDocumentProperties, ["check-cert-status"]);
      if (result[0] !== 0) throw new Error(`Certificate action unavailable: ${result}`);
      const dlg = await waitForTopWindow(proc.pid!, "#32770", 6000);
      if (!dlg) throw new Error("No explicit certificate status confirmation");
      postMessage(dlg, WM_COMMAND, yes ? 6 : 7, 0);
    }
    await answer(false);
    await pollUntil(buttons, s => s.includes("checkCertEnabled=1"), { timeoutMs: 10000 });
    await sleep(500);
    if (requests.length) throw new Error("Declining consent initiated network access");
    console.log("PASS: declining the explicit confirmation causes no connections");

    await answer(true);
    await pollUntil(async () => requests.length, n => n > 0, { timeoutMs: 30000,
      error: () => "Explicit online check never reached the synthetic CA (positive control failed)" });
    if (quitDuringCheck) {
      if (!heldResponse) throw new Error("No in-flight certificate response to test shutdown");
      // The OS call is already in flight; request normal exit before allowing
      // its first response to complete. It may make further OS-level requests.
      const releaseTimer = setTimeout(releaseResponse, 1000);
      try {
        await client.quit();
        if (!(await waitForExit(proc, 20000)) || proc.exitCode !== 0) {
          throw new Error("Reader failed to exit normally during certificate access");
        }
      } finally {
        clearTimeout(releaseTimer);
        releaseResponse();
      }
      console.log("PASS: normal exit during an explicitly approved in-flight certificate request");
      return;
    }
    await pollUntil(buttons, s => s.includes("checkCertEnabled=1"), { timeoutMs: 60000,
      error: () => "Explicit certificate check did not finish" });
    if (requests.some(p => !replies.has(p))) throw new Error(`Unexpected endpoint: ${requests}`);
    const after = await signatures();
    // Require positive network/cache control and ensure no claim of proven
    // revocation status if Windows has not retrieved usable evidence.
    if (!requests.includes(`/${nonce}/issuer.cer`)) throw new Error(`Missing issuer was not retrieved: ${requests}`);
    if (after.includes("Status: Valid signature.") && after.includes("Revocation: not checked")) {
      throw new Error(`Incorrectly accepted an unchecked certificate:\n${after}`);
    }
    console.log("PASS: explicit consent reached the synthetic CA; no unverified revocation result labelled valid");
    // All certificates and CRLs were available on the listener. If the OS
    // stored complete usable evidence, the next offline result must use it.
    if (requests.includes(`/${nonce}/signer.crl`) && requests.includes(`/${nonce}/issuer.crl`) &&
        !after.includes("Revocation: the certificate wasn't revoked")) {
      throw new Error(`Retrieved CRLs did not produce a verified revocation result:\n${after}`);
    }
  } finally {
    releaseResponse();
    if (app) { app.client.close(); await killAndWait(app.proc); }
    server.stop(true);
  }
}
if (import.meta.main) await runStandalone(testit);
