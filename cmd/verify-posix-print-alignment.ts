// Verify NG's CUPS option mapping without contacting or installing any printer.
// Run with the path to the freshly built Linux/macOS application executable.
import { chmodSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";

const [exeArg] = process.argv.slice(2);
if (!exeArg || process.platform === "win32") throw new Error("Provide a POSIX application executable");
const exe = resolve(exeArg);
const input = resolve(import.meta.dir, "../ext/a-zlib/zlib.3.pdf");
const dir = mkdtempSync(join(tmpdir(), "steadfast-print-align-"));
const bin = join(dir, "bin");
const capture = join(dir, "args.txt");
mkdirSync(bin);
const lp = join(bin, "lp");
writeFileSync(lp, '#!/bin/sh\nset -eu\nprintf "%s\\n" "$@" > "$STEADFAST_PRINT_CAPTURE"\nfor last in "$@"; do :; done\ntest -s "$last"\n');
chmodSync(lp, 0o700);

const cases: { options: string; stored: string; want?: string }[] = [
  { options: "shrink", stored: "center" },
  { options: "shrink", stored: "top", want: "top" },
  { options: "shrink", stored: "topleft", want: "top-left" },
  { options: "shrink,align=center", stored: "top", want: "center" },
  { options: "shrink,align=top", stored: "center", want: "top" },
  { options: "shrink,align=topleft", stored: "center", want: "top-left" },
  { options: "shrink,align=topleft,center", stored: "center", want: "top" },
  { options: "shrink,align=unknown", stored: "top", want: "top" },
  { options: "noscale,align=top", stored: "topleft" },
  { options: "noscale,center", stored: "top", want: "center" },
];
try {
  for (const [index, c] of cases.entries()) {
    const appdata = join(dir, String(index));
    mkdirSync(appdata);
    writeFileSync(join(appdata, "SumatraPDF-settings.txt"),
      `CheckForUpdates = false\nRestoreSession = false\nPrinterDefaults [\n\tPageAlign = ${c.stored}\n]\n`);
    rmSync(capture, { force: true });
    const result = Bun.spawnSync({
      cmd: [exe, "-for-testing", "-silent", "-exit-when-done", "-appdata", appdata,
        "-print-to", "SteadfastTestPrinter", "-print-settings", c.options, input],
      env: { ...process.env, PATH: bin + ":" + process.env.PATH, STEADFAST_PRINT_CAPTURE: capture },
      stdout: "pipe", stderr: "pipe",
    });
    if (result.exitCode !== 0) {
      throw new Error(`${c.options}: print exited ${result.exitCode}\n${result.stderr.toString()}`);
    }
    const args = readFileSync(capture, "utf8").trimEnd().split("\n");
    if (args[0] !== "-d" || args[1] !== "SteadfastTestPrinter") throw new Error("Wrong isolated printer target");
    const positions = args.filter((arg) => arg.startsWith("position="));
    const expected = c.want ? ["position=" + c.want] : [];
    if (JSON.stringify(positions) !== JSON.stringify(expected)) {
      throw new Error(`${c.options} (${c.stored}): wanted ${expected}, got ${positions}`);
    }
    console.log(`print-posix-align: PASS ${c.options} (${c.stored}) -> ${c.want ?? "driver default"}`);
  }
} finally {
  rmSync(dir, { recursive: true, force: true });
}
