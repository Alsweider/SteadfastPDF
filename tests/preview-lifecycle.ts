// Run with bun tests/preview-lifecycle.ts [Classic build directory].
// Adapted from upstream epub-thumbnail-repeat and preview-dll-unload tests.
// The isolated COM hosts never register the preview DLL.
import { copyFileSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { findToolchain } from "../cmd/helper/ng-toolchain.ts";
import { makeZip } from "./util.ts";

const root = resolve(import.meta.dir, "..");
const build = resolve(process.argv[2] ?? join(root, "out", "rel64"));
const tc = findToolchain(root, "win", false, (message) => {
  throw new Error(message);
});
const cwd = mkdtempSync(join(tmpdir(), "preview-lifecycle-"));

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

function compile(name: string) {
  run([
    tc.cxx, "/nologo", "/EHsc", `/Fe:${name}.exe`,
    join(import.meta.dir, `${name}.cpp`),
    "ole32.lib", "uuid.lib", "shlwapi.lib", "gdi32.lib", "user32.lib", "psapi.lib",
  ]);
}

function makeBmp(dx: number, dy: number): Buffer {
  const stride = (dx * 3 + 3) & ~3;
  const b = Buffer.alloc(54 + stride * dy, 0x90);
  b.fill(0, 0, 54);
  b.write("BM");
  b.writeUInt32LE(b.length, 2);
  b.writeUInt32LE(54, 10);
  b.writeUInt32LE(40, 14);
  b.writeInt32LE(dx, 18);
  b.writeInt32LE(dy, 22);
  b.writeUInt16LE(1, 26);
  b.writeUInt16LE(24, 28);
  return b;
}

try {
  compile("epub-thumbnail-repeat");
  compile("preview-dll-unload");
  for (const file of ["SteadfastPDF.exe", "PdfPreview.dll", "libsumatrapdf.dll"]) {
    copyFileSync(join(build, file), join(cwd, file));
  }
  const dll = join(cwd, "PdfPreview.dll");
  const epub = join(root, "docs", "test", "test.epub");
  const fb2 = join(root, "tests", "issue-5792.fb2");
  const cbz = join(cwd, "comic.cbz");
  writeFileSync(cbz, makeZip([
    { name: "p1.bmp", data: makeBmp(60, 80) },
    { name: "p2.bmp", data: makeBmp(8000, 6000) },
  ]));

  run([join(cwd, "epub-thumbnail-repeat.exe"), dll, epub, "20"]);
  console.log("PASS: 20 EPUB thumbnails in one loaded preview DLL");
  const cases: [string, string, string, string][] = [
    ["CBZ", "{C29D3E2B-8FF6-4033-A4E8-54221D859D74}", cbz, "3"],
    ["EPUB", "{80C4E4B1-2B0F-40D5-95AF-BE7B57FEA4F9}", epub, "20"],
    ["FB2", "{D5878036-E863-403E-A62C-7B9C7453336A}", fb2, "20"],
  ];
  for (const [kind, clsid, file, count] of cases) {
    run([join(cwd, "preview-dll-unload.exe"), dll, clsid, file, count]);
    console.log(`PASS: ${count} ${kind} thumbnail load/unload cycles with bounded private memory`);
  }
} finally {
  rmSync(cwd, { recursive: true, force: true, maxRetries: 3 });
}
