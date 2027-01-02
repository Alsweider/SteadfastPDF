import { expect, test } from "bun:test";
import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { buildCommit } from "./build-commit";

test("source archives do not inherit an enclosing repository's commit", () => {
  const root = mkdtempSync(join(tmpdir(), "build metadata "));
  try {
    const archive = join(root, "unpacked");
    mkdirSync(archive);
    expect(buildCommit(archive)).toBe("");
    if (!Bun.which("git")) return;
    const run = (...args: string[]) => {
      const result = Bun.spawnSync(["git", ...args], { cwd: root });
      expect(result.exitCode).toBe(0);
      return result.stdout.toString().trim();
    };
    run("init", "--quiet");
    run("-c", "user.name=Test", "-c", "user.email=test@example.invalid", "commit", "--allow-empty", "-m", "Test");
    const sha = run("rev-parse", "HEAD");
    expect(buildCommit(root)).toBe(sha);
    expect(buildCommit(archive)).toBe("");
    writeFileSync(join(archive, ".git"), "invalid metadata\n");
    expect(buildCommit(archive)).toBe("");
  } finally {
    rmSync(root, { recursive: true, force: true });
  }
});

test("missing git leaves version and resource metadata intact", () => {
  const root = mkdtempSync(join(tmpdir(), "no git "));
  try {
    mkdirSync(join(root, ".git"));
    const code = `
      import { buildCommit } from "./build-commit";
      import { ngVersion, versionDefines } from "./ng-version";
      import { steadfastVersionDefines } from "../util";
      if (Bun.which("git") || buildCommit(process.env.TEST_ROOT)) process.exit(1);
      console.log(JSON.stringify([versionDefines(ngVersion()), steadfastVersionDefines()]));
    `;
    const result = Bun.spawnSync([process.execPath, "--no-install", "-e", code], {
      cwd: import.meta.dir,
      env: {
        ...process.env,
        PATH: root,
        TEST_ROOT: root,
        STEADFASTPDF_VERSION: "1.2.3",
        SUMATRA_NG_VER: "",
        SENDMEAFILE_UPLOAD_KEY_XOR: "",
      },
    });
    expect(result.exitCode).toBe(0);
    expect(JSON.parse(result.stdout.toString())).toEqual([
      ["SUMATRA_VER=1.2.3", "STEADFAST_VERSION_KEY=1.2.3.1.0"],
      { STEADFAST_VERSION: "1.2.3", STEADFAST_VERSION_KEY: "1.2.3.1.0", STEADFAST_VERSION_RESOURCE: "1,2,3,65535" },
    ]);
  } finally {
    rmSync(root, { recursive: true, force: true });
  }
});
