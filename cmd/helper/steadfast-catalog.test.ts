import { expect, test } from "bun:test";
import { compileCatalog, readCatalog } from "./steadfast-catalog.mjs";

const catalog = (rows = "") => "AppTranslator: Catalog fixture\n" + "0".repeat(40) + "\n" + rows;

test("import only fills holes after historical and fork translations", () => {
  const historical = catalog(":Open\nde:Öffnen\nfr:Ouvrir\n");
  const fork = catalog(":Open\nfr:Ouvrir un fichier\n:Fork command\nde:Eigener Befehl\n");
  const importLayer = catalog(":Open\nde:Datei öffnen\nfr:Afficher\nit:Apri\n:Save\nde:Speichern\n");
  const entries = readCatalog(compileCatalog(historical, fork, importLayer).text).entries;
  expect(Object.fromEntries(entries.get("Open")!)).toEqual({ de: "Öffnen", fr: "Ouvrir un fichier", it: "Apri" });
  expect(entries.get("Save")?.get("de")).toBe("Speichern");
  expect(entries.get("Fork command")?.get("de")).toBe("Eigener Befehl");
});

test("incompatible new rows fail generation instead of being silently dropped", () => {
  for (const bad of [":Open %s\nde:Öffne %d\n", ":https://example.com/a\nde:https://example.com/b\n", ":Open\nde:\n"]) {
    expect(() => compileCatalog(catalog(), catalog(), catalog(bad))).toThrow();
  }
});

test("the packaged catalog keeps the three previously confused language variants separate", async () => {
  const file = Bun.file(new URL("../../translations/catalog.txt", import.meta.url));
  const { entries } = readCatalog(await file.text());
  // These are project identifiers. Check the effective text after applying overrides.
  const unexpected = [
    ["am", /\p{Script=Ethiopic}/u], // Armenian
    ["my", /\p{Script=Myanmar}/u], // Malay
    ["sp-rs", /\p{Script=Cyrillic}/u], // Serbian (Latin)
  ] as const;
  for (const [locale, script] of unexpected) {
    const errors: string[] = [];
    for (const [key, translations] of entries) {
      if (script.test(translations.get(locale) ?? "")) errors.push(key);
    }
    expect(errors.length, `${locale}: ${errors.slice(0, 5).join(", ")}`).toBe(0);
  }
});
