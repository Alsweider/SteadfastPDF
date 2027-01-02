import { existsSync } from "node:fs";
import { join } from "node:path";

// Archives can be unpacked inside another checkout. Never inherit its ID.
// A linked worktree has a .git file instead of a directory.
export function buildCommit(root = join(import.meta.dir, "../..")): string {
  const metadata = join(root, ".git");
  if (!existsSync(metadata)) return "";
  const git = Bun.which("git");
  if (!git) return "";
  try {
    const result = Bun.spawnSync([git, "--git-dir", metadata, "rev-parse", "--verify", "HEAD"], {
      cwd: root,
      stdout: "pipe",
      stderr: "pipe",
    });
    const sha = result.exitCode === 0 ? result.stdout.toString().trim() : "";
    return /^[0-9a-f]{40}$/.test(sha) ? sha : "";
  } catch {
    // Metadata is optional for desktop builds. CI history queries remain strict.
    return "";
  }
}
