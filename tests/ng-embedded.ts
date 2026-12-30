import {
  existsSync,
  mkdirSync,
  mkdtempSync,
  readFileSync,
  rmSync,
  rmdirSync,
  statSync,
  utimesSync,
  writeFileSync,
} from "node:fs";
import { dirname, join, resolve, sep } from "node:path";
import { embedLzsa, extScripts, fontPatterns, packEmbedded } from "../cmd/helper/embedded";
import { findToolchain, hostPlatform } from "../cmd/helper/ng-toolchain";
import { root as ROOT } from "../cmd/helper/ng-compile";
import { extractStringsToTranslate } from "../cmd/trans-dl";

export async function testit(): Promise<void> {
  const fail = (message: string): never => {
    throw new Error(message);
  };
  const tc = findToolchain(ROOT, hostPlatform(), false, fail);
  const strings = extractStringsToTranslate();
  if (!strings.includes("Failed to save image")) fail("ng translation strings were not collected");
  const run = (args: string[]) => {
    const proc = Bun.spawnSync(args, { cwd: ROOT, env: { ...process.env, ...tc.env } });
    if (proc.exitCode !== 0) fail(`${args[0]} failed:\n${proc.stdout}\n${proc.stderr}`);
  };
  run([process.execPath, join(ROOT, "cmd/ng-build.ts"), "-rel", "test_embedded"]);
  const dir = join(ROOT, "out", tc.plat, "rel");
  const packer = join(dir, tc.msvcStyle ? "MakeLZSA.exe" : "MakeLZSA");
  const probe = join(dir, tc.msvcStyle ? "test_embedded.exe" : "test_embedded");
  run([probe, join(dir, "embedded.lzsa"), join(dir, "embedded")]);

  const workDir = resolve(ROOT, ".work");
  const fixtureDir = mkdtempSync(join(workDir, "ng-embedded-test-"));
  const fixture = join(fixtureDir, "sumatrapdf");
  const manualScripts = "docs/handbook/scripts";
  const put = (path: string, text: string) => {
    const dst = join(fixture, path);
    mkdirSync(dirname(dst), { recursive: true });
    writeFileSync(dst, text);
  };
  const names = (archive: string): string[] => {
    const data = readFileSync(archive);
    const lzsaMagic = 0x41537a4c;
    const archiveHeaderSize = 8;
    const fileCountOffset = 4;
    const entryMetadataSize = 24;
    if (data.readUInt32LE() !== lzsaMagic) fail("invalid LzSA magic");
    const out: string[] = [];
    let offset = archiveHeaderSize;
    for (let i = 0; i < data.readUInt32LE(fileCountOffset); i++) {
      const size = data.readUInt32LE(offset);
      out.push(data.subarray(offset + entryMetadataSize, offset + size - 1).toString());
      offset += size;
    }
    return out;
  };
  try {
    for (const name of extScripts) put(`ext/${name}`, "test");
    for (const [forge, patterns] of fontPatterns) {
      for (const pattern of patterns)
        put(
          `ext/mupdf/resources/fonts/${forge}/${pattern.replace("*", forge === "urw" ? "NimbusSans-Regular" : "Regular")}`,
          "font",
        );
    }
    for (const license of ["urw/OFL.txt", "sil/OFL.txt", "noto/COPYING", "droid/NOTICE", "han/LICENSE.txt"]) {
      put("ext/mupdf/resources/fonts/" + license, "license");
    }
    const output = join(fixture, "out");
    const catalogPath = "translations/catalog.txt";
    const originalCatalog = "AppTranslator: Fixture\n" + "0".repeat(40) + "\n:sample\nde:Beispiel\n";
    const assertInvalidCatalogRejected = async () => {
      try {
        await packEmbedded(tc, packer, output, fixture);
      } catch (error) {
        if (error instanceof Error && error.message === "SteadfastPDF offline translation catalog missing or empty") {
          return;
        }
        throw error;
      }
      fail("missing or empty offline catalog was accepted");
    };
    put(".work/handbook/manual.shell.html", "handbook");
    put(".work/handbook/manual.txt", "plaintext");
    await assertInvalidCatalogRejected();
    put(catalogPath, "");
    await assertInvalidCatalogRejected();
    put(catalogPath, originalCatalog);
    put(".work/translations.txt", "legacy catalog must not be used\n");
    let archive = await packEmbedded(tc, packer, output, fixture);
    if (readFileSync(join(output, "embedded/translations.txt"), "utf8") !== originalCatalog) {
      fail("wrong translations were staged");
    }
    if (!names(archive).includes("manual.txt")) fail("missing manual fallback");
    if (names(archive).includes("scripts.js")) fail("missing manual scripts were packed");
    run([packer, archive]);
    await embedLzsa(tc, archive, output);

    const scriptPath = `${manualScripts}/load-a-pdf.js`;
    const source = "// Info: Print a value.\nprint(1);\n";
    put(scriptPath, source);
    archive = await packEmbedded(tc, packer, output, fixture);
    if (!names(archive).includes("scripts.js")) fail("manual scripts were not packed");
    if (readFileSync(join(output, "embedded/scripts.js"), "utf8") !== source) fail("manual script source changed");
    put(scriptPath, source.replace("print(1)", "print(2)"));
    await packEmbedded(tc, packer, output, fixture);
    if (!readFileSync(join(output, "embedded/scripts.js"), "utf8").includes("print(2)")) {
      fail("changed manual script was not packed");
    }

    archive = await packEmbedded(tc, packer, output, fixture);
    if (!names(archive).includes("manual.shell.html")) fail("manual was not packed at the archive root");
    if (!names(archive).includes("fonts\\NimbusSans-Regular.cff")) fail("fonts were not packed");
    run([packer, archive]);
    const before = statSync(archive).mtimeMs;
    await packEmbedded(tc, packer, output, fixture);
    if (statSync(archive).mtimeMs !== before) fail("unchanged archive was rewritten");

    rmSync(join(fixture, ".work/handbook/manual.txt"));
    try {
      await packEmbedded(tc, packer, output, fixture);
      fail("incomplete handbook accepted");
    } catch (error) {
      if (!(error instanceof Error && error.message === "Missing handbook file: manual.txt")) throw error;
    }
    put(".work/handbook/manual.txt", "plaintext");
    const translationPath = join(fixture, catalogPath);
    const timestamp = statSync(translationPath);
    put(catalogPath, originalCatalog.replace("Beispiel", "Geändert"));
    utimesSync(translationPath, timestamp.atime, timestamp.mtime);
    const old = readFileSync(archive);
    await packEmbedded(tc, packer, output, fixture);
    if (old.equals(readFileSync(archive))) fail("changed translations did not update the archive");
    if (!existsSync(join(output, "embedded", "translations.txt"))) fail("translations were not staged");

    // what the wasm build asks for: no manual, no fonts, files stored as is
    const marker = "compressible ".repeat(64);
    put(catalogPath, marker);
    const forWeb = { manual: false, compress: false, fonts: false };
    archive = await packEmbedded(tc, packer, output, fixture, forWeb);
    if (names(archive).some((name) => name.startsWith("manual."))) fail("manual was packed without being asked for");
    if (names(archive).some((name) => name.startsWith("fonts\\") || name.startsWith("fonts/"))) {
      fail("fonts were packed for the web");
    }
    if (!readFileSync(archive).includes(marker)) fail("-store compressed a file");
    run([packer, archive]);
    // same files, different packing: entries of the previous archive can't be reused
    archive = await packEmbedded(tc, packer, output, fixture);
    if (readFileSync(archive).includes(marker)) fail("stored entry was reused in a compressed archive");
    archive = await packEmbedded(tc, packer, output, fixture, forWeb);
    if (!readFileSync(archive).includes(marker)) fail("compressed entry was reused in a stored archive");

    rmSync(join(fixture, scriptPath));
    rmdirSync(join(fixture, manualScripts));
    archive = await packEmbedded(tc, packer, output, fixture, forWeb);
    if (names(archive).includes("scripts.js") || existsSync(join(fixture, ".work/scripts.js"))) {
      fail("stale scripts remained after removing the script directory");
    }
  } finally {
    if (!resolve(fixtureDir).startsWith(workDir + sep)) fail(`invalid fixture path: ${fixtureDir}`);
    rmSync(fixtureDir, { recursive: true, force: true });
  }
  console.log("PASS: shared LzSA packing and extraction");
}

if (import.meta.main) {
  try {
    await testit();
  } catch (error) {
    console.error(error);
    process.exitCode = 1;
  }
}
