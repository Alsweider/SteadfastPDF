// A local HTML/CHM document must not load remote content or launch the browser
// without a user action. A loopback TCP listener counts connections, including
// preconnects. The same fixture proves local resources and deliberate links
// still work, without contacting any real site or launching the OS browser.
import { mkdirSync, rmSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { ControlCommand, type ControlClient } from "./control.ts";
import { clickAt, killAndWait, launchControlled, prepareTouchTarget } from "./win-automation.ts";
import {
  clientToScreen, findVisibleChildWindow, getClassName, getProcessImagePath, getWindowPid, getWindowRect,
  injectTouch, POINTER_FLAG_DOWN, POINTER_FLAG_UP, sendCopyDataWTimeout, setProcessDpiAware, sleep,
  topLevelWindowFromPoint, windowFromPoint,
} from "./winapi.ts";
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
async function verify(path: string, appdata: string, legacy: boolean, clickedUrl: string, getConnections: () => number, describeConnections: () => string) {
  const app = await launchControlled(["-appdata", appdata, ...(legacy ? ["-html-backend", "ie"] : [])]);
  try {
    const initial = blocked(await state(app.client, "prepare"));
    const startConnections = getConnections();
    const opened = USE_NG
      ? (await app.client.request(ControlCommand.TestOpenFiles, [path]))[0] === 0
      : sendCopyDataWTimeout(app.frame, 0x44646557, `[Open("${path}", 0, 1, 0)]`, 8000 * SLOW_BUILD_FACTOR);
    if (!opened) throw new Error(`could not open ${path}`);
    await pollUntil(() => state(app.client), s => s.includes("local.png") && s.includes("local.css") && s.includes("local-frame.html"), {
      timeoutMs: 20000 * SLOW_BUILD_FACTOR,
      error: s => `${path}: local image/style/frame not served: ${s}`,
    });
    // Wait for the delayed meta refresh as well as subresources and scripts.
    await sleep(2200);
    const before = await state(app.client);
    if (getConnections() !== startConnections || blocked(before) !== initial || /pwned\.png/.test(before) || (!legacy && /local-script\.js/.test(before)))
      throw new Error(`${path}: unprompted request, script or shell launch (connections ${getConnections() - startConnections}; ${describeConnections()}): ${before}`);
    console.log(`local-document-network: ${path}: local image, stylesheet and frame served; no unsolicited TCP connection or shell launch`);
    const renderer = () => pollUntil(
      async () => findVisibleChildWindow(app.frame, legacy ? "Internet Explorer_Server" : "Chrome_RenderWidgetHostHWND"), n => n !== 0,
      { timeoutMs: 8000 * SLOW_BUILD_FACTOR, error: () => "no visible browser renderer" },
    );
    const firstRenderer = await renderer();
    const pid = getWindowPid(firstRenderer);
    console.log(`local-document-network: ${path}: renderer ${getClassName(firstRenderer)} pid=${pid} executable=${getProcessImagePath(pid) || "unavailable"}`);
    async function deliberateLink(expected: number, label: string, connectionsBefore: number) {
      const target = await renderer();
      if (legacy) {
        await clickAt(target, 25, 20);
      } else {
        // Posting WM_LBUTTON to a Chromium child need not deliver a trusted
        // browser gesture. Use the same native OS touch injection as the
        // other GUI tests; ensure the point is actually in this frame first.
        await prepareTouchTarget(app.proc.pid, app.frame);
        const pos = clientToScreen(target, 25, 20);
        const hit = windowFromPoint(pos.x, pos.y);
        if (topLevelWindowFromPoint(pos.x, pos.y) !== app.frame)
          throw new Error(`${path}: ${label}: wrong native target ${getClassName(hit)} at ${pos.x},${pos.y}`);
        console.log(`local-document-network: ${path}: ${label} native touch at ${pos.x},${pos.y}; renderer=${JSON.stringify(getWindowRect(target))}; hit=${getClassName(hit)}`);
        if (!injectTouch(pos.x, pos.y, POINTER_FLAG_DOWN)) throw new Error(`${path}: touch down failed`);
        await sleep(50);
        if (!injectTouch(pos.x, pos.y, POINTER_FLAG_UP)) throw new Error(`${path}: touch up failed`);
      }
      await pollUntil(() => state(app.client), s => blocked(s) === expected, {
        timeoutMs: 8000 * SLOW_BUILD_FACTOR, error: s => `${path}: ${label}: deliberate external link did not reach the shell: ${s}`,
      });
      if (getConnections() !== connectionsBefore) throw new Error(`${path}: reader contacted listener during link hand-off: ${describeConnections()}`);
      console.log(`local-document-network: ${path}: ${label}: deliberate link reached blocked test shell`);
    }
    async function rejectScript(label: string, script: string, expected: number, connectionsBefore: number) {
      await state(app.client, "eval", script);
      await sleep(500);
      const after = await state(app.client);
      if (blocked(after) !== expected || getConnections() !== connectionsBefore)
        throw new Error(`${path}: ${label} escaped: ${describeConnections()}; ${after}`);
      console.log(`local-document-network: ${path}: ${label} blocked without a TCP connection or shell launch`);
    }
    // Collect failures separately so one failed positive input does not hide
    // the independent network-policy result (and vice versa). Every failed
    // assertion still fails the test, and each step verifies its own delta.
    const failures: string[] = [];
    async function step(run: (count: number, connections: number) => Promise<void>) {
      try {
        await run(blocked(await state(app.client)), getConnections());
      } catch (error) {
        failures.push(String(error));
        console.error(String(error));
      }
    }
    if (!legacy) await step((count, connections) => rejectScript("synthetic click", "document.getElementById('external').click();", count, connections));
    // Prove the trusted gesture on a freshly loaded document, then again after
    // blocking a direct navigation. This distinguishes bad native input from
    // a rejected navigation that unexpectedly replaced the local document.
    await step((count, connections) => deliberateLink(count + 1, "before script navigation", connections));
    if (!legacy) {
      // Chromium's transient user activation can survive the preceding real
      // gesture for several seconds; the direct test must have no activation.
      await sleep(6000);
      await step((count, connections) => rejectScript("direct script navigation", `location.href = ${JSON.stringify(clickedUrl)};`, count, connections));
      await step((count, connections) => deliberateLink(count + 1, "after script navigation", connections));
    }
    if (getConnections() !== startConnections) failures.push(`${path}: unexpected TCP connections: ${describeConnections()}`);
    if (blocked(await state(app.client)) !== initial + (legacy ? 1 : 2)) failures.push(`${path}: unexpected total shell launches`);
    if (failures.length) throw new Error(failures.join("\n"));
    console.log(`local-document-network: ${path.endsWith(".chm") ? "CHM" : "HTML"}${legacy ? " (legacy MSHTML)" : ""}: local data served, zero unsolicited connections/launches, deliberate link reached blocked test shell`);
  } finally { app.client.close(); await killAndWait(app.proc); }
}

export async function testit(): Promise<void> {
  if (process.platform !== "win32") { console.log("SKIP local-document-network: Windows browser GUI and shell probe"); return; }
  setProcessDpiAware();
  const dir = tmpPath("local-document-network");
  rmSync(dir, { recursive: true, force: true }); mkdirSync(dir, { recursive: true });
  // Give each network feature its own loopback port. Speculative connections
  // can contain no HTTP request at all; the port still identifies the cause.
  const seen: { feature: string; connections: number; requests: string[] }[] = [];
  const servers: ReturnType<typeof Bun.listen>[] = [];
  function endpoint(feature: string) {
    const entry = { feature, connections: 0, requests: [] as string[] };
    seen.push(entry);
    const server = Bun.listen({ hostname: "127.0.0.1", port: 0, socket: {
      open() { entry.connections++; },
      data(socket, data) {
        entry.requests.push(new TextDecoder().decode(data).split("\r\n")[0] ?? "");
        socket.end("HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 2\r\nConnection: close\r\n\r\nOK");
      },
      error() {},
    }});
    servers.push(server);
    return `http://127.0.0.1:${server.port}`;
  }
  const total = () => seen.reduce((n, e) => n + e.connections, 0);
  try {
    const probe = await fetch(`${endpoint("probe")}/probe`);
    if ((await probe.text()) !== "OK" || total() !== 1) throw new Error("TCP listener positive control failed");
    const remoteCss = endpoint("remote-css"), preconnect = endpoint("preconnect"), refresh = endpoint("refresh"),
      remoteJs = endpoint("remote-js"), popup = endpoint("popup"), remoteFetch = endpoint("fetch"),
      clicked = endpoint("clicked"), image = endpoint("image"), frame = endpoint("frame"),
      style = endpoint("style"), cssImport = endpoint("css-import");
    const html = `<!doctype html><html><head><meta charset="utf-8"><link rel="stylesheet" href="local.css"><link rel="stylesheet" href="${remoteCss}/remote.css"><link rel="preconnect" href="${preconnect}"><meta http-equiv="refresh" content="1;url=${refresh}/refresh"><script src="local-script.js"></script><script src="${remoteJs}/remote.js"></script><script>window.open('${popup}/popup'); fetch('${remoteFetch}/fetch');</script></head><body><a id="external" href="${clicked}/clicked" style="position:fixed;top:0;left:0;width:180px;height:50px;z-index:5;display:block">External link</a><p style="margin-top:60px">Local text</p><img src="local.png"><img src="${image}/image.png"><iframe src="local-frame.html"></iframe><iframe src="${frame}/frame"></iframe><div style="background-image:url(${style}/style.png);width:10px;height:10px"></div></body></html>`;
    const pixel = Uint8Array.from(Buffer.from("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+jf5sAAAAASUVORK5CYII=", "base64"));
    const files: Record<string, Uint8Array> = { "/index.html": encoder.encode(html), "/local.css": encoder.encode(`@import url('${cssImport}/import.css'); body {color:#000}`), "/local.png": pixel, "/local-frame.html": encoder.encode("<!doctype html><p>Local frame</p>"), "/local-script.js": encoder.encode("document.write('<img src=\"pwned.png\">');"), "/pwned.png": pixel };
    for (const [name, data] of Object.entries(files)) writeFileSync(join(dir, name.slice(1)), data);
    const chmPath = join(dir, "local.chm"); writeFileSync(chmPath, chm({ ...files }));
    const backends = USE_NG ? [false] : [false, true];
    const failures: string[] = [];
    for (const legacy of backends) for (const path of [join(dir, "index.html"), chmPath]) {
      const appdata = writeAppdata(`local-document-network-${path.endsWith(".chm") ? "chm" : "html"}-${legacy ? "ie" : "modern"}`, "UiLanguage = en\nCheckForUpdates = false\nRestoreSession = false\nChmUI [\n UseFixedPageUI = false\n]\n");
      const prev = seen.map(e => ({ connections: e.connections, requests: e.requests.length }));
      const describe = () => JSON.stringify(seen.map((e, i) => ({
        feature: e.feature, connections: e.connections - prev[i]!.connections,
        requests: e.requests.slice(prev[i]!.requests),
      })).filter(e => e.connections > 0 || e.requests.length > 0));
      try {
        await verify(path, appdata, legacy, `${clicked}/clicked`, total, describe);
      } catch (err) {
        const message = `${legacy ? "legacy MSHTML" : "modern"} ${path}: ${String(err)}`;
        console.error(message);
        failures.push(message);
      }
    }
    if (failures.length) throw new Error(failures.join("\n"));
  } finally { for (const server of servers) server.stop(true); }
}
if (import.meta.main) await runStandalone(testit);
