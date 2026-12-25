// #6380: raw HTML in a markdown file (e.g. <span style="color: red">) was dropped.
// It is now kept, but the page's Content-Security-Policy stops it running script,
// while the Mermaid bootstrap still runs.
//
// The page's resource requests show what happened: a span's background image
// loads only if raw HTML and its style= survived, an <img onerror> handler would
// request pwned.png, and a mermaid fence requests pele.min.js and mermaid-run.js.
// A loopback listener must receive no requests for rendered remote media.
import { existsSync, mkdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { ControlClient, ControlCommand, withControlledSumatra } from "./control";
import { EXE, runStandalone, SLOW_BUILD_FACTOR, tmpPath } from "./util";
import { sleep } from "./winapi";

const MD = `# Raw HTML

Now: <span style="color: red">This should **be in red**</span>.

<span style="display:inline-block;width:8px;height:8px;background-image:url(styled.png)"></span>

<img src="missing.png" onerror="this.onerror=null;this.src='pwned.png'">

\`\`\`mermaid
flowchart TD
    A --> B
\`\`\`
`;

async function served(client: ControlClient): Promise<string> {
  const res = await client.request(ControlCommand.TestMarkdownServed, []);
  return String(res[1] ?? "");
}

async function waitServed(client: ControlClient, names: string[]): Promise<string> {
  const deadline = Date.now() + 15_000 * SLOW_BUILD_FACTOR;
  for (;;) {
    const s = await served(client);
    if (names.every((n) => s.includes(n))) {
      return s;
    }
    if (Date.now() > deadline) {
      throw new Error(`issue-6380: page did not load ${names.join(", ")}; served:\n${s}`);
    }
    await sleep(100);
  }
}

export async function testit(): Promise<void> {
  if (process.platform !== "win32") {
    console.log("SKIP issue-6380: native Windows browser regression");
    return;
  }
  const dir = tmpPath("issue-6380");
  rmSync(dir, { recursive: true, force: true });
  mkdirSync(dir, { recursive: true });
  const mdPath = join(dir, "raw-html.md");
  const logPath = join(dir, "browser.log");
  let remoteHits = 0;
  const server = Bun.serve({
    hostname: "127.0.0.1",
    port: 0,
    fetch() {
      remoteHits++;
      return new Response("synthetic remote resource", { headers: { "Access-Control-Allow-Origin": "*" } });
    },
  });
  const remote = `http://127.0.0.1:${server.port}`;
  writeFileSync(mdPath, MD + `\n![local image](local.png)\n\n![external image](${remote}/image.png)\n\n<img src="${remote}/raw.png">\n\n<span style="display:inline-block;width:8px;height:8px;background-image:url(${remote}/style.png)"></span>\n\n<audio preload="auto" src="${remote}/audio.wav"></audio>\n`);
  const pixel = Buffer.from("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+jf5sAAAAASUVORK5CYII=", "base64");
  for (const name of ["styled.png", "local.png", "pwned.png"]) writeFileSync(join(dir, name), pixel);

  try {
    // Prove the loopback fixture works before the reader opens the document.
    const probe = await fetch(`${remote}/probe`);
    if (!probe.ok || (await probe.text()) !== "synthetic remote resource" || remoteHits !== 1) {
      throw new Error("issue-6380: loopback listener did not receive the positive control");
    }
    remoteHits = 0;
    await withControlledSumatra(
      EXE,
      async (client) => {
        await waitServed(client, ["local.png", "styled.png", "pele.min.js", "mermaid-run.js"]);
        // give a blocked handler time to show itself
        await sleep(1000);
        const s = await served(client);
        if (remoteHits !== 0) {
          throw new Error(`issue-6380: local Markdown triggered ${remoteHits} remote resource requests`);
        }
        if (s.includes("pwned.png")) {
          throw new Error(`issue-6380: an onerror handler in the markdown ran; served:\n${s}`);
        }
      },
      ["-log-to-file", logPath, mdPath],
    );
  } catch (error) {
    // The local synthetic fixture is safe to log. Distinguish WebView
    // creation/navigation problems from missing document resources without
    // changing the existing timeout or pass criteria.
    if (existsSync(logPath)) console.error(readFileSync(logPath, "utf8").slice(-12000));
    throw error;
  } finally {
    server.stop(true);
  }
  console.log("issue-6380: local images and Mermaid loaded; document script and remote resources blocked");
}

if (import.meta.main) {
  await runStandalone(testit);
}
