// Direct loopback regression checks for the GPUI client used by NG.
// No requests to the Internet, no credentials, no installed user settings.
import { ROOT } from "./util.ts";

export async function testit(): Promise<void> {
  const server = Bun.serve({
    hostname: "127.0.0.1",
    port: 0,
    async fetch(req) {
      switch (new URL(req.url).pathname) {
        case "/public":
          return new Response(new Uint8Array(100000).fill(67));
        case "/public-redirect":
          return new Response("moved", { status: 302, headers: { location: "/public" } });
        case "/public-2mb":
          return new Response(new Uint8Array(2 << 20).fill(68));
        case "/error":
          return new Response("unauthorized", { status: 401 });
        case "/truncated":
          return new Response(new ReadableStream({
            start(ctl) { ctl.enqueue(new Uint8Array(1000).fill(67)); },
            async pull(ctl) {
              await Bun.sleep(300);
              ctl.error(new Error("truncated test response"));
            },
          }), { headers: { "content-length": "100000" } });
        case "/slow":
          await Bun.sleep(4000);
          return new Response("too late");
        default:
          return new Response("not found", { status: 404 });
      }
    },
  });
  try {
    const args = [
      process.execPath, "cmd/ng-build.ts", "-rel",
      ...(process.platform === "linux" && process.argv.includes("--static") ? ["-static"] : []),
      "test_gpui_http", "-run", "--", `http://127.0.0.1:${server.port}`,
    ];
    const child = Bun.spawn(args, { cwd: ROOT, stdout: "inherit", stderr: "inherit" });
    if ((await child.exited) !== 0) throw new Error("GPUI HTTP regression failed");
  } finally {
    server.stop(true);
  }
}

if (import.meta.main) await testit();
