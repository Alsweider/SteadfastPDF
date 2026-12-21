import { join, resolve } from "node:path";
import { ControlCommand } from "./control.ts";
import { ROOT, USE_NG, usePreparedTestExe } from "./util.ts";
import { killAndWait, launchControlled, readMenuBarTree } from "./win-automation.ts";
import type { MenuItem } from "./winapi.ts";

const normalize = (label: string) => label.split("\t")[0]!.replace(/&/g, "");
function flatten(items: MenuItem[]): string[] {
  return items.flatMap((item) => [normalize(item.text), ...flatten(item.items ?? [])]);
}
// The workflow validates the product name and pins the exact artifact run.
const exe = process.env.STEADFAST_MENU_TEST_EXE;
if (!exe) throw new Error("Missing packaged executable");
usePreparedTestExe(resolve(exe));
const { proc, client, frame } = await launchControlled(["-lang", "fr", join(ROOT, "docs", "test", "zlib.3.pdf")]);
try {
  await client.waitForRenderIdle();
  let labels: string[];
  if (USE_NG) {
    const [, raw] = await client.request(ControlCommand.TestMainMenu, []);
    labels = String(raw ?? "").split("\n").map((row) => row.split("\t")[5]).filter((s): s is string => !!s).map(normalize);
  } else {
    labels = flatten((await readMenuBarTree(frame)).flat());
  }
  const expected = ["Pleine hauteur", "Ajuster selon l’orientation", "Ajuster à la zone visible", "Affichage des pages"];
  for (const label of expected) {
    if (!labels.includes(label)) throw new Error(`Missing "${label}" in ${USE_NG ? "NG" : "Classic"}:\n${labels.join("\n")}`);
    console.log(`${USE_NG ? "NG" : "Classic"}: ${label}`);
  }
} finally {
  client.close();
  await killAndWait(proc);
}
