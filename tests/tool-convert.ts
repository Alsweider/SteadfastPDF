// `SumatraPDF convert` (mupdf's muconvert): a -U stylesheet that can't be read
// must be reported, not abort the process with a crash dump
import { copyFileSync, existsSync, mkdirSync, rmSync, writeFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { IS_WIN } from "./host.ts";
import { EXE, runStandalone, tmpPath } from "./util.ts";

function run(exe: string, args: string[]): { code: number; out: string } {
  const p = Bun.spawnSync([exe, ...args], { timeout: 60_000 });
  return { code: p.exitCode ?? -1, out: p.stdout.toString() + p.stderr.toString() };
}

export async function testit(): Promise<void> {
  const dir = tmpPath("tool-convert");
  rmSync(dir, { recursive: true, force: true });
  mkdirSync(dir, { recursive: true });
  // Classic's console proxy requires the released executable name. Stage the
  // exact test build in a private directory; the source build and other tests
  // are untouched. NG and other platforms can run the command directly.
  let exe = EXE;
  const proxy = join(dirname(EXE), "sumatrapdf-tool.exe");
  if (IS_WIN && existsSync(proxy)) {
    const bin = join(dir, "bin");
    mkdirSync(bin);
    copyFileSync(EXE, join(bin, "SteadfastPDF.exe"));
    const dll = join(dirname(EXE), "libsumatrapdf.dll");
    if (existsSync(dll)) {
      copyFileSync(dll, join(bin, "libsumatrapdf.dll"));
    }
    exe = join(bin, "sumatrapdf-tool.exe");
    copyFileSync(proxy, exe);
  }
  const html = join(dir, "hello.html");
  writeFileSync(html, "<html><body><p>Hello</p></body></html>");
  const css = join(dir, "user.css");
  writeFileSync(css, "p { color: red }");

  const pdf = join(dir, "ok.pdf");
  const ok = run(exe, ["convert", "-U", css, "-o", pdf, html]);
  if (ok.code !== 0 || !existsSync(pdf)) {
    throw new Error(`tool-convert: convert -U failed (exit ${ok.code}):\n${ok.out}`);
  }

  const bad = run(exe, ["convert", "-U", join(dir, "missing.css"), "-o", join(dir, "bad.pdf"), html]);
  if (bad.code !== 1 || /uncaught error/.test(bad.out) || !bad.out.includes("missing.css") || existsSync(join(dir, "bad.pdf"))) {
    throw new Error(`tool-convert: a missing stylesheet was not reported (exit ${bad.code}):\n${bad.out}`);
  }

  console.log("tool-convert: OK");
}

if (import.meta.main) {
  await runStandalone(testit);
}
