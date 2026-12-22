import { expect, test } from "bun:test";
import { gLangs } from "../regenerate-translation-languages";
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

test("translated installer help and login instructions preserve their actionable text", async () => {
  const file = Bun.file(new URL("../../translations/catalog.txt", import.meta.url));
  const { entries } = readCatalog(await file.text());
  const required = [
    '\\"antigravity auth login\\"',
    '\\"claude auth login\\"',
    "Method = POST-VIA-BROWSER",
    '<a href=\\"%s\\">',
  ];
  for (const token of required) {
    const matches = [...entries].filter(([key]) => key.includes(token));
    expect(matches.length, token).toBeGreaterThan(0);
    for (const [key, translations] of matches) {
      for (const [locale, text] of translations) {
        const label = `${locale}: ${key.slice(0, 60)}`;
        expect(text, label).toContain(token);
        if (token.startsWith("<a ")) {
          expect(text, label).toMatch(/<a href=\\"%s\\">[^<>]+<\/a>/);
          expect(text.split("\\n").length, label).toBe(key.split("\\n").length);
        }
      }
    }
  }
});

test("translated controls keep file names, service names and help targets usable", async () => {
  const file = Bun.file(new URL("../../translations/catalog.txt", import.meta.url));
  const { entries } = readCatalog(await file.text());
  // Match the service name without picking up the historical "SumatraPDF Website" label.
  const literals = /sumatrapdfrestrict\.ini|TESSDATA_PREFIX|SumatraPDF Web\b|\]\(Help\/LaTeX-integration\)|<N>/;
  const checked = new Set<string>();
  for (const [key, translations] of entries) {
    const token = key.match(literals)?.[0];
    if (!token) continue;
    checked.add(token);
    for (const [locale] of gLangs) {
      if (locale === "en") continue;
      const text = translations.get(locale) ?? "";
      expect(text, `${locale}: ${key}`).toContain(token);
    }
  }
  expect(checked.size).toBe(5);
});

test("language and page dialog titles do not display menu mnemonics or ellipses", async () => {
  const file = Bun.file(new URL("../../translations/catalog.txt", import.meta.url));
  const { entries } = readCatalog(await file.text());
  for (const key of ["Change Language", "Go to page"]) {
    for (const [locale] of gLangs) {
      if (locale === "en") continue;
      const title = entries.get(key)?.get(locale) ?? "";
      expect(title, `${locale}: ${key}`).not.toBe("");
      expect(title, `${locale}: ${key}`).not.toMatch(/[&…]|\.\.\./);
    }
  }
});
