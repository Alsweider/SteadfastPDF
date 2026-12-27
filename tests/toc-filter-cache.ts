// NG's sidebar must discard all cached rows when freeing a filtered TOC tree.
// The probe observes the cache synchronously, before a fresh layout can mask
// the stale pointers. Afterwards verify the replacement rows really appear.
import { mkdirSync, rmSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { ControlCommand, type ControlClient } from "./control.ts";
import { assemblePdf, pollUntil, runStandalone, tmpPath, USE_NG } from "./util.ts";
import { killAndWait, launchControlled } from "./win-automation.ts";

function makePdf(): string {
  return assemblePdf([
    "<< /Type /Catalog /Pages 2 0 R /Outlines 5 0 R /PageMode /UseOutlines >>",
    "<< /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 >>",
    "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] >>",
    "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] >>",
    "<< /Type /Outlines /First 6 0 R /Last 8 0 R /Count 3 >>",
    "<< /Title (Alpha chapter) /Parent 5 0 R /Next 7 0 R /Dest [3 0 R /Fit] >>",
    "<< /Title (Beta chapter) /Parent 5 0 R /Prev 6 0 R /Next 8 0 R /Dest [4 0 R /Fit] >>",
    "<< /Title (Gamma chapter) /Parent 5 0 R /Prev 7 0 R /Dest [4 0 R /Fit] >>",
  ]);
}

async function probe(client: ControlClient, op: string): Promise<string> {
  const r = await client.request(ControlCommand.TestUiState, [op, 0]);
  if (r[0] !== 0) throw new Error(`toc-filter-cache: ${op}: ${r}`);
  return String(r[1]);
}

export async function testit(): Promise<void> {
  if (!USE_NG) {
    console.log("SKIP toc-filter-cache: NG sidebar only");
    return;
  }
  const dir = tmpPath("toc-filter-cache");
  rmSync(dir, { recursive: true, force: true });
  mkdirSync(dir, { recursive: true });
  const pdf = join(dir, "bookmarks.pdf");
  writeFileSync(pdf, makePdf(), "latin1");
  writeFileSync(join(dir, "SumatraPDF-settings.txt"),
    "UiLanguage = en\nShowToc = true\nShowFavorites = false\nRestoreSession = false\nCheckForUpdates = false\n");
  const { proc, client } = await launchControlled(["-appdata", dir, pdf]);
  const waitRows = async (n: number) => {
    await pollUntil(() => probe(client, "cached-toc-rows"), s => s === `cached=${n}`,
      { error: s => `toc-filter-cache: expected ${n} cached rows, got ${s}` });
    const state = await probe(client, "count");
    if (Number(/tocRows=(\d+)/.exec(state)?.[1]) !== n) throw new Error(`unexpected tree: ${state}`);
  };
  try {
    await client.waitForRenderIdle();
    await waitRows(3);
    for (let i = 0; i < 3; i++) {
      for (const [query, before, after] of [["Alpha", 3, 1], ["Beta", 1, 1], ["", 1, 3]] as const) {
        const state = await probe(client, "filter-cache:" + query);
        // Clearing the filter can legitimately reselect an item of the
        // original tree; no freed row, pending layout, or menu may remain.
        if (!state.startsWith(`before=${before} cached=0 next=0`) || !state.endsWith("menu=0") ||
            (query && !state.includes("sel=0 reveal=0"))) {
          throw new Error(`toc-filter-cache: stale state after filter '${query}': ${state}`);
        }
        await waitRows(after);
      }
    }
    console.log("PASS toc-filter-cache: cached rows released synchronously on filter changes and reset");
  } finally { client.close(); await killAndWait(proc); }
}
if (import.meta.main) await runStandalone(testit);
