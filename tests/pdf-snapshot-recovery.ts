// Exercise the actual MuPDF writer, not a reconstruction of its state.
import { createHash } from "node:crypto";
import { mkdirSync, mkdtempSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { root as ROOT } from "../cmd/helper/ng-compile";
import { findToolchain, hostPlatform } from "../cmd/helper/ng-toolchain";

const fail = (message: string): never => {
  throw new Error(message);
};
const tc = findToolchain(ROOT, hostPlatform(), false, fail);
const env = { ...process.env, ...tc.env };
const probe = join(ROOT, "out", tc.plat, "rel", tc.msvcStyle ? "test_mupdf.exe" : "test_mupdf");

function run(args: string[], timeout?: number) {
  const proc = Bun.spawnSync(args, { cwd: ROOT, env, stdout: "inherit", stderr: "inherit", timeout });
  if (proc.exitCode !== 0) fail(`${args[0]} failed (exit ${proc.exitCode})`);
}
function digest(path: string) {
  return createHash("sha256").update(readFileSync(path)).digest("hex");
}

async function terminateAfterSnapshot(original: string, checkpoint: string, password: string[]) {
  const proc = Bun.spawn([probe, "-snapshot-crash", original, checkpoint, ...password], {
    cwd: ROOT,
    env,
    stdin: "pipe",
    stdout: "pipe",
    stderr: "inherit",
  });
  const reader = proc.stdout.getReader();
  let timer: ReturnType<typeof setTimeout> | null = null;
  let ready = false;
  try {
    await Promise.race([
      (async () => {
        let text = "";
        const decoder = new TextDecoder();
        while (true) {
          const chunk = await reader.read();
          if (chunk.done) fail("test process exited before saving its checkpoint");
          text += decoder.decode(chunk.value, { stream: true });
          if (text.includes("READY\n") || text.includes("READY\r\n")) {
            ready = true;
            return;
          }
        }
      })(),
      new Promise<never>((_, reject) => {
        timer = setTimeout(() => reject(new Error("checkpoint readiness timed out")), 15000);
      }),
    ]);
    if (proc.exitCode !== null) fail("test process finished before external termination");
  } finally {
    if (timer !== null) clearTimeout(timer);
    proc.kill("SIGKILL");
    await proc.exited;
    await reader.cancel();
  }
  if (!ready || proc.exitCode === 0 || (process.platform !== "win32" && proc.signalCode !== "SIGKILL"))
    fail("test process was not forcibly terminated");
  run([probe, "-snapshot-check", checkpoint, ...password], 30000);
}

export async function testit(): Promise<void> {
  if (!process.argv.includes("--no-build"))
    run([process.execPath, join(ROOT, "cmd", "ng-build.ts"), "-rel", "test_mupdf"]);
  const dir = mkdtempSync(join(tmpdir(), "pdf-snapshot-recovery-"));
  try {
    for (const kind of ["table", "xref-stream", "encrypted"]) {
      const original = join(dir, `${kind}.pdf`);
      const work = join(dir, kind);
      mkdirSync(work);
      run([probe, "-snapshot-fixture", original, kind], 30000);
      const before = digest(original);
      const password = kind === "encrypted" ? ["reader-test-only"] : [];
      run([probe, "-snapshot-extended", original, work, ...password], 30000);
      await terminateAfterSnapshot(original, join(work, "terminated.pdf"), password);
      if (digest(original) !== before) fail(`${kind}: original was changed`);
      console.log(`PASS: ${kind}: snapshots, source identity and abrupt termination`);
    }
  } finally {
    rmSync(dir, { recursive: true, force: true });
  }
}

if (import.meta.main) {
  try {
    await testit();
    console.log("PASS: pdf-snapshot-recovery");
  } catch (error) {
    console.error(error);
    process.exitCode = 1;
  }
}
