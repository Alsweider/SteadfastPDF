// Run with bun tests/thumbnail-exe-lock.ts [Classic build directory].
import { copyFileSync, mkdtempSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { findToolchain } from "../cmd/helper/ng-toolchain.ts";

const root = resolve(import.meta.dir, "..");
const build = resolve(process.argv[2] ?? join(root, "out", "rel64"));
const tc = findToolchain(root, "win", false, (message) => {
  throw new Error(message);
});

const cwd = mkdtempSync(join(tmpdir(), "thumbnail-exe-lock-"));
function run(cmd: string[]) {
  const result = Bun.spawnSync(cmd, {
    cwd,
    env: { ...process.env, ...tc.env },
    stdout: "inherit",
    stderr: "inherit",
    timeout: 60000,
  });
  if (result.exitCode !== 0) throw new Error(`${cmd[0]} failed with exit code ${result.exitCode}`);
}

try {
  run([
    tc.cxx,
    "/nologo",
    "/EHsc",
    "/Fe:host.exe",
    join(import.meta.dir, "thumbnail-exe-lock.cpp"),
    "ole32.lib",
    "uuid.lib",
    "shlwapi.lib",
    "gdi32.lib",
  ]);
  for (const file of ["SteadfastPDF.exe", "PdfPreview.dll", "libsumatrapdf.dll"]) {
    copyFileSync(join(build, file), join(cwd, file));
  }
  // An isolated host lets us clean up even when the old DLL leaks the EXE mapping.
  run([join(cwd, "host.exe"), join(root, "docs", "test", "links.pdf")]);
  console.log("PASS: SteadfastPDF.exe is replaceable after rendering and after unloading PdfPreview.dll");
} finally {
  rmSync(cwd, { recursive: true, force: true, maxRetries: 3 });
}
