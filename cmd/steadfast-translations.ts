import { readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { compileCatalog, readCatalog } from "./helper/steadfast-catalog.mjs";

const root = join(import.meta.dir, "..");
const read = (file: string) => readFileSync(join(root, "translations", file), "utf8").replace(/\r\n/g, "\n");
const { text, skipped } = compileCatalog(read("upstream.txt"), read("overrides.txt"), read("upstream-26076-additions.txt"));
const target = join(root, "translations", "catalog.txt");
const mode = process.argv[2] ?? "--check";
if (mode === "--write") {
  writeFileSync(target, text, "utf8");
} else if (mode === "--check" || mode === "--audit") {
  if (read("catalog.txt") !== text) throw new Error("Regenerate the offline catalog with bun cmd/steadfast-translations.ts --write");
} else {
  throw new Error("Expected --check, --write or --audit");
}
console.log(`Offline translations verified (${skipped} incompatible/empty historical rows omitted)`);
if (mode === "--audit") {
  const { extractStringsToTranslate } = await import("./trans-dl");
  const entries = readCatalog(text).entries;
  const keys = extractStringsToTranslate();
  const missing = keys.filter((key) => !entries.get(key)?.has("de"));
  console.log(`German source coverage: ${keys.length - missing.length}/${keys.length} extracted strings`);
  for (const key of missing) console.log(JSON.stringify(key));
}
