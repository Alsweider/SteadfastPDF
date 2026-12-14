// CI implementation used by cmd/build.ts -ci.
// Called from GitHub Actions CI on push and repository_dispatch events
import { existsSync, readFileSync, rmSync } from "node:fs";
import { join, resolve } from "node:path";
import {
  getGitLinearVersion,
  extractSumatraVersion,
  runLogged,
  getGitSha1,
  detectVisualStudio,
  msbuildDefinesArg,
  preReleaseDefines,
} from "../util";

// const { msbuildPath, llvmPdbutilPath } = detectVisualStudio2022();
// const slnPath = join("vs2022", "SumatraPDF.sln");

const { msbuildPath, llvmPdbutilPath } = detectVisualStudio();
const slnPath = join("vs2022", "SumatraPDF.sln");


// === Command Execution ===

async function runCaptureOutput(cmd: string, args: string[], cwd?: string): Promise<Uint8Array> {
  const short = [cmd.split("\\").pop(), ...args].join(" ");
  console.log(`> ${short}`);
  const proc = Bun.spawn([cmd, ...args], {
    stdout: "pipe",
    stderr: "pipe",
    cwd: cwd,
  });
  const out = await new Response(proc.stdout).arrayBuffer();
  const exitCode = await proc.exited;
  if (exitCode !== 0) {
    const stderr = await new Response(proc.stderr).text();
    throw new Error(`${short} failed with exit code ${exitCode}\n${stderr}`);
  }
  return new Uint8Array(out);
}

// === GitHub Event Detection ===

function getGitHubEventType(): string {
  const v = process.env["GITHUB_EVENT_NAME"] ?? "";
  if (v !== "repository_dispatch") return "push";
  const path = process.env["GITHUB_EVENT_PATH"] ?? "";
  const d = JSON.parse(readFileSync(path, "utf-8"));
  if (d.action === "codeql") return "codeql";
  throw new Error(`invalid GitHub event action: '${d.action}'`);
}

// === Build Functions ===

function removeReleaseBuilds(): void {
  const dirs = [join("out", "arm64"), join("out", "rel32"), join("out", "rel64")];
  for (const dir of dirs) {
    rmSync(dir, { recursive: true, force: true });
  }
}

async function buildPreRelease(preRelVer: string, sha1: string, vsplatform: string): Promise<void> {
  console.log(`building pre-release version ${preRelVer}`);
  const buildStart = performance.now();

  const defines = msbuildDefinesArg(preReleaseDefines(sha1, preRelVer));
  const p = `/p:Configuration=Release;Platform=${vsplatform}`;

  // unit tests are compiled into SumatraPDF only in Debug builds (skip for ARM64)
  if (vsplatform !== "ARM64") {
    const kind = vsplatform === "Win32" ? "-32" : "-dbg";
    await runLogged("bun", [join("cmd", "run-unit-tests.ts"), kind]);
  }

  // build all targets. The tools\* utilities (nested under the "tools" solution
  // folder) are built too so CI catches breakage in them (e.g. bit-rot).
  const targets = [
    "PdfFilter",
    "PdfPreview",
    "SumatraPDF",
    "SumatraPDF-static",
    String.raw`tools\logview`,
    String.raw`tools\MakeLZSA`,
  ];
  const t = `/t:${targets.map((t) => t + ":Rebuild").join(";")}`;
  await runLogged(msbuildPath, [slnPath, t, p, defines, `/m`]);

  const elapsed = ((performance.now() - buildStart) / 1000).toFixed(1);
  console.log(`building pre-release version ${preRelVer} took ${elapsed}s`);
}

async function buildSmoke(): Promise<void> {
  const buildStart = performance.now();
  console.log("smoke build");

  removeReleaseBuilds();

  const { main: genDocs } = await import("../gen-docs");
  await genDocs();

  const makeLzsa = resolve(join("bin", "MakeLZSA.exe"));
  if (!existsSync(makeLzsa)) {
    throw new Error(`'${makeLzsa}' doesn't exist`);
  }

  const t = "/t:SumatraPDF:Rebuild";
  const p = `/p:Configuration=Release;Platform=x64`;
  await runLogged(msbuildPath, [slnPath, t, p, `/m`]);

  const outDir = join("out", "rel64");
  // unit tests are compiled into the debug SumatraPDF only
  await runLogged("bun", [join("cmd", "run-unit-tests.ts"), "-dbg"]);

  // create PDB LZSA
  await runLogged(
    makeLzsa,
    ["SumatraPDF.pdb.lzsa", "libsumatrapdf.pdb:libsumatrapdf.pdb", "SumatraPDF.pdb:SumatraPDF.pdb"],
    outDir,
  );

  const elapsed = ((performance.now() - buildStart) / 1000).toFixed(1);
  console.log(`smoke build took ${elapsed}s`);
}

// === Main ===

export async function buildCi() {
  const timeStart = performance.now();
  console.log(`Current directory: ${resolve(".")}`);

  const preRelVer = String(await getGitLinearVersion());
  const sha1 = await getGitSha1();
  const sumatraVer = extractSumatraVersion();
  console.log(`preReleaseVer: '${preRelVer}'`);
  console.log(`gitSha1: '${sha1}'`);
  console.log(`sumatraVersion: '${sumatraVer}'`);

  const eventType = getGitHubEventType();
  console.log(`GitHub event type: ${eventType}`);

  switch (eventType) {
    case "push":
      removeReleaseBuilds();
      // generate HTML docs
      {
        const { main: genDocs } = await import("../gen-docs");
        await genDocs();
      }
      await buildPreRelease(preRelVer, sha1, "Win32");
      break;
    case "codeql":
      await buildSmoke();
      break;
    default:
      throw new Error(`unknown GitHub event type: '${eventType}'`);
  }

  const elapsed = ((performance.now() - timeStart) / 1000).toFixed(1);
  console.log(`Finished in ${elapsed}s`);
}
