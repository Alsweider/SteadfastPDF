import { readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { compileCatalog, readCatalog } from "./helper/steadfast-catalog.mjs";

const root = join(import.meta.dir, "..");
const read = (file: string) => readFileSync(join(root, "translations", file), "utf8").replace(/\r\n/g, "\n");
const { text, skipped } = compileCatalog(read("upstream.txt"), read("overrides.txt"), read("upstream-26076-additions.txt"));
const target = join(root, "translations", "catalog.txt");
const mode = process.argv[2] ?? "--check";
const locale = process.argv[3] ?? "de";
if (process.argv.length > 4 || (process.argv[3] !== undefined && mode !== "--audit")) {
  throw new Error("Usage: steadfast-translations.ts [--write | --check | --audit [locale] | --audit-all]");
}
if (mode === "--write") {
  writeFileSync(target, text, "utf8");
} else if (mode === "--check" || mode === "--audit" || mode === "--audit-all") {
  if (read("catalog.txt") !== text) throw new Error("Regenerate the offline catalog with bun cmd/steadfast-translations.ts --write");
} else {
  throw new Error("Usage: steadfast-translations.ts [--write | --check | --audit [locale] | --audit-all]");
}
console.log(`Offline translations verified (${skipped} incompatible/empty historical rows omitted)`);
if (mode === "--audit" || mode === "--audit-all") {
  const { extractStringsToTranslate } = await import("./trans-dl");
  const { gLangs } = await import("./regenerate-translation-languages");
  const entries = readCatalog(text).entries;
  const keys = extractStringsToTranslate();
  // English is the built-in source, not a row in the offline catalog.
  const locales = gLangs.filter(([code]) => code !== "en");
  if (mode === "--audit") {
    const language = locales.find(([code]) => code === locale);
    if (!language) throw new Error(`Unknown non-English catalog locale: ${locale}`);
    const missing = keys.filter((key) => !entries.get(key)?.has(locale));
    const label = locale === "de" ? "German" : language[1];
    console.log(`${label} source coverage: ${keys.length - missing.length}/${keys.length} extracted strings`);
    for (const key of missing) console.log(JSON.stringify(key));
  } else {
    let count = 0;
    for (const [code] of locales) {
      const covered = keys.filter((key) => entries.get(key)?.has(code)).length;
      count += covered;
      console.log(`${code}\t${covered}/${keys.length}\t${keys.length - covered} missing`);
    }
    const total = keys.length * locales.length;
    console.log(`Non-English source coverage: ${count}/${total} (${locales.length} locales)`);
  }
}
