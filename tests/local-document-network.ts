// A local HTML/CHM document must not load remote content or launch the browser
// without a user action. A loopback TCP listener counts connections, including
// preconnects. The same fixture proves local resources and deliberate links
// still work, without contacting any real site or launching the OS browser.
import { mkdirSync, rmSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { ControlCommand, type ControlClient } from "./control.ts";
import { clickAt, killAndWait, launchControlled } from "./win-automation.ts";
import { findVisibleChildWindow, sendCopyDataWTimeout, sleep } from "./winapi.ts";
import { pollUntil, runStandalone, SLOW_BUILD_FACTOR, tmpPath, USE_NG, writeAppdata } from "./util.ts";

const encoder = new TextEncoder();
function cat(...parts: Uint8Array[]) {
  const out = new Uint8Array(parts.reduce((n, p) => n + p.length, 0));
  let off = 0;
  for (const p of parts) { out.set(p, off); off += p.length; }
  return out;
}
function word(n: number, bytes: 2 | 4) {
  const b = new Uint8Array(bytes), v = new DataView(b.buffer);
  if (bytes === 2) v.setUint16(0, n, true); else v.setUint32(0, n, true);
  return b;
}
function cword(n: number): number[] {
  const b = [n & 127];
  while ((n = n >>> 7)) b.unshift((n & 127) | 128);
  return b;
}
// Synthetic section-0 (uncompressed) CHM; use the normal reader entry point.
function chm(files: Record<string, Uint8Array>) {
  const home = encoder.encode("/index.html\0");
  files["/#SYSTEM"] = cat(word(3, 4), word(2, 2), word(home.length, 2), home);
  const entries: Uint8Array[] = [], objects: Uint8Array[] = [];
  let off = 0;
  for (const name of Object.keys(files).sort()) {
    const path = encoder.encode(name), data = files[name]!;
    entries.push(cat(new Uint8Array(cword(path.length)), path, new Uint8Array([0, ...cword(off), ...cword(data.length)])));
    objects.push(data);
    off += data.length;
  }
  const block = 0x800, pmgl = new Uint8Array(block), pm = new DataView(pmgl.buffer), directory = cat(...entries);
  if (directory.length + 0x14 >= block) throw new Error("CHM fixture directory overflow");
  pmgl.set(encoder.encode("PMGL"));
  pm.setUint32(4, block - 0x14 - directory.length, true);
  pm.setInt32(12, -1, true); pm.setInt32(16, -1, true);
  pmgl.set(directory, 0x14);
  const itsp = new Uint8Array(0x54), it = new DataView(itsp.buffer);
  itsp.set(encoder.encode("ITSP"));
  it.setUint32(4, 1, true); it.setUint32(8, 0x54, true); it.setUint32(0x10, block, true);
  it.setInt32(0x1c, -1, true); it.setUint32(0x20, 0, true); it.setUint32(0x28, 1, true);
  const dir = cat(itsp, pmgl), itsf = new Uint8Array(0x60), h = new DataView(itsf.buffer);
  itsf.set(encoder.encode("ITSF")); h.setUint32(4, 3, true); h.setUint32(8, itsf.length, true);
  h.setUint32(20, 0x409, true); h.setBigUint64(0x48, BigInt(itsf.length), true);
  h.setBigUint64(0x50, BigInt(dir.length), true); h.setBigUint64(0x58, BigInt(itsf.length + dir.length), true);
  return cat(itsf, dir, ...objects);
}

async function state(client: ControlClient, action = "state", script = "") {
  const r = await client.request(ControlCommand.TestLocalDocumentNetwork, [action, script]);
  return String(r[1] ?? "");
}
function blocked(s: string) {
  const m = /blocked=(\d+)/.exec(s);
  if (!m) throw new Error(`no shell launch counter: ${s}`);
  return Number(m[1]);
}
async function verify(path: string, appdata: string, legacy: boolean, getConnections: () => number) {
  const app = await launchControlled(["-appdata", appdata, ...(legacy ? ["-html-backend", "ie"] : [])]);
  try {
    const initial = blocked(await state(app.client, "prepare"));
    const startConnections = getConnections();
    const opened = USE_NG
      ? (await app.client.request(ControlCommand.TestOpenFiles, [path]))[0] === 0
      : sendCopyDataWTimeout(app.frame, 0x44646557, `[Open("${path}", 0, 1, 0)]`, 8000 * SLOW_BUILD_FACTOR);
    if (!opened) throw new Error(`could not open ${path}`);
    await pollUntil(() => state(app.client), s => s.includes("local.png") && s.includes("local.css"), {
      timeoutMs: 20000 * SLOW_BUILD_FACTOR,
      error: s => `${path}: local image/style not served: ${s}`,
    });
    // Wait for the delayed meta refresh as well as subresources and scripts.
    await sleep(2200);
    const before = await state(app.client);
    if (getConnections() !== startConnections || blocked(before) !== initial || /pwned\.png/.test(before) || (!legacy && /local-script\.js/.test(before)))
      throw new Error(`${path}: unprompted request, script or shell launch (connections ${getConnections() - startConnections}): ${before}`);
    if (!legacy) {
      // Host eval simulates a navigation and a synthetic DOM click; neither is
      // a gesture. This must not be enough to hand the URI to the OS.
      await state(app.client, "eval", "document.getElementById('external').click(); location.href = document.getElementById('external').href;");
      await sleep(500);
      if (blocked(await state(app.client)) !== initial || getConnections() !== startConnections)
        throw new Error(`${path}: synthetic navigation escaped`);
    }
    {
      const target = await pollUntil(
        async () => findVisibleChildWindow(app.frame, legacy ? "Internet Explorer_Server" : "Chrome_RenderWidgetHostHWND"), n => n !== 0,
        { timeoutMs: 8000 * SLOW_BUILD_FACTOR, error: () => "no visible browser renderer" },
      );
      // An actual native click on the visible link: test mode counts (rather
      // than carries out) the legitimate OS browser hand-off.
      await clickAt(target, 25, 20);
      await pollUntil(() => state(app.client), s => blocked(s) === initial + 1, {
        timeoutMs: 8000 * SLOW_BUILD_FACTOR, error: s => `${path}: deliberate external link did not reach the shell: ${s}`,
      });
      if (getConnections() !== startConnections) throw new Error(`${path}: reader contacted listener during link hand-off`);
    }
    console.log(`local-document-network: ${path.endsWith(".chm") ? "CHM" : "HTML"}${legacy ? " (legacy MSHTML)" : ""}: local data served, zero unsolicited connections/launches, deliberate link reached blocked test shell`);
  } finally { app.client.close(); await killAndWait(app.proc); }
}

export async function testit(): Promise<void> {
  if (process.platform !== "win32") { console.log("SKIP local-document-network: Windows browser GUI and shell probe"); return; }
  const dir = tmpPath("local-document-network");
  rmSync(dir, { recursive: true, force: true }); mkdirSync(dir, { recursive: true });
  let connections = 0;
  const server = Bun.listen({ hostname: "127.0.0.1", port: 0, socket: {
    open() { connections++; },
    data(socket) { socket.end("HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 2\r\nConnection: close\r\n\r\nOK"); },
    error() {},
  }});
  try {
    const url = `http://127.0.0.1:${server.port}`;
    const probe = await fetch(`${url}/probe`);
    if ((await probe.text()) !== "OK" || connections !== 1) throw new Error("TCP listener positive control failed");
    const html = `<!doctype html><html><head><meta charset="utf-8"><link rel="stylesheet" href="local.css"><link rel="stylesheet" href="${url}/remote.css"><link rel="preconnect" href="${url}"><meta http-equiv="refresh" content="1;url=${url}/refresh"><script src="local-script.js"></script><script src="${url}/remote.js"></script><script>window.open('${url}/popup'); fetch('${url}/fetch');</script></head><body><a id="external" href="${url}/clicked" style="position:fixed;top:0;left:0;width:180px;height:50px;z-index:5;display:block">External link</a><p style="margin-top:60px">Local text</p><img src="local.png"><img src="${url}/image.png"><iframe src="${url}/frame"></iframe><div style="background-image:url(${url}/style.png);width:10px;height:10px"></div></body></html>`;
    const pixel = Uint8Array.from(Buffer.from("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+jf5sAAAAASUVORK5CYII=", "base64"));
    const files: Record<string, Uint8Array> = { "/index.html": encoder.encode(html), "/local.css": encoder.encode(`@import url('${url}/import.css'); body {color:#000}`), "/local.png": pixel, "/local-script.js": encoder.encode("document.write('<img src=\"pwned.png\">');"), "/pwned.png": pixel };
    for (const [name, data] of Object.entries(files)) writeFileSync(join(dir, name.slice(1)), data);
    const chmPath = join(dir, "local.chm"); writeFileSync(chmPath, chm({ ...files }));
    const backends = USE_NG ? [false] : [false, true];
    for (const legacy of backends) for (const path of [join(dir, "index.html"), chmPath]) {
      const appdata = writeAppdata(`local-document-network-${path.endsWith(".chm") ? "chm" : "html"}-${legacy ? "ie" : "modern"}`, "UiLanguage = en\nCheckForUpdates = false\nRestoreSession = false\nChmUI [\n UseFixedPageUI = false\n]\n");
      await verify(path, appdata, legacy, () => connections);
    }
  } finally { server.stop(true); }
}
if (import.meta.main) await runStandalone(testit);
