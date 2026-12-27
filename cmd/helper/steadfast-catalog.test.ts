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
    ["jv", /\p{Script=Javanese}/u], // Latin-script Javanese catalogue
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


test("settings recovery has complete localized instructions without upstream rebranding", async () => {
  const file = Bun.file(new URL("../../translations/catalog.txt", import.meta.url));
  const { entries } = readCatalog(await file.text());
  const keys = [
    "Settings recovery",
    "A protected settings backup was found.",
    "Restoring will close SteadfastPDF. Start it again to use the recovered settings.",
    "Decide later",
    "Discard recovery",
    "Discard the protected settings backup? This cannot be undone.",
    "Close all other SteadfastPDF instances using this settings profile and try again.",
    "The restored file could not be verified. The recovery copy was kept.",
    "The settings recovery operation failed. The recovery copy was kept.",
  ];
  const scripts = {
    am: /\p{Script=Armenian}/u,
    ku: /\p{Script=Arabic}/u,
    my: /\p{Script=Latin}/u,
    mm: /\p{Script=Myanmar}/u,
    sat: /\p{Script=Ol_Chiki}/u,
    "sp-rs": /\p{Script=Latin}/u,
    "sr-rs": /\p{Script=Cyrillic}/u,
  } as const;
  for (const key of keys) {
    for (const [locale] of gLangs) {
      if (locale === "en") continue;
      const label = `${locale}: ${key}`;
      const value = entries.get(key)?.get(locale) ?? "";
      expect(value, label).not.toBe("");
      expect(value, label).not.toContain("SumatraPDF");
      expect((value.match(/SteadfastPDF/g) ?? []).length, label).toBe((key.match(/SteadfastPDF/g) ?? []).length);
      const script = scripts[locale as keyof typeof scripts];
      if (script) expect(script.test(value.replaceAll("SteadfastPDF", "")), label).toBe(true);
    }
  }
});

test("active Sorani strings use the intended script while preserving Latin product names", async () => {
  const { extractStringsToTranslate } = await import("../trans-dl");
  const file = Bun.file(new URL("../../translations/catalog.txt", import.meta.url));
  const { entries } = readCatalog(await file.text());
  const errors: string[] = [];
  for (const key of extractStringsToTranslate()) {
    const translation = entries.get(key)?.get("ku") ?? "";
    // Both reader brand names are valid before/after BrandTr substitution.
    const normalize = (s: string) => s.replaceAll("&", "").replace(/SumatraPDF|SteadfastPDF/gi, "readerbrand");
    const source = normalize(key).toLowerCase();
    const text = normalize(translation);
    const mixed = /(?:^|\s)[a-z]\p{Script=Arabic}/iu.test(text);
    const unexpectedLatin = (text.match(/\p{Script=Latin}{2,}/gu) ?? []).some((word) => !source.includes(word.toLowerCase()));
    if (mixed || unexpectedLatin) errors.push(key);
  }
  expect(errors.length, errors.slice(0, 10).join(", ")).toBe(0);
});

test("print page positioning has complete translations", async () => {
  const { entries } = readCatalog(await Bun.file(new URL("../../translations/catalog.txt", import.meta.url)).text());
  const keys = ["Page position:", "Center", "Top center", "Top left"];
  for (const key of keys) {
    const translations = entries.get(key);
    expect(translations?.size, key).toBe(72);
    for (const locale of entries.get("Top center")!.keys()) {
      expect(translations?.get(locale), `${key}: ${locale}`).toBeTruthy();
    }
  }
  expect(keys.map((key) => entries.get(key)?.get("de"))).toEqual(["Seitenposition:", "Mittig", "Oben mittig", "Oben links"]);
});

test("attachment group count is localized in every locale", async () => {
  const { entries } = readCatalog(await Bun.file(new URL("../../translations/catalog.txt", import.meta.url)).text());
  const translations = entries.get("Attachments (%d)");
  expect(translations?.size).toBe(72);
  for (const locale of entries.get("Top center")!.keys()) {
    const value = translations?.get(locale) ?? "";
    expect(value.match(/%d/g)?.length, locale).toBe(1);
  }
  expect(translations?.get("de")).toBe("Dateianhänge (%d)");
});


test("mouse mode labels cover every offline language without losing placeholders", async () => {
  const { entries } = readCatalog(await Bun.file(new URL("../../translations/catalog.txt", import.meta.url)).text());
  const keys = ["Mo&use Mode", "Default", "Select Text", "Hand", "Marquee Zoom", "Next Mouse Mode", "Mouse Mode: %s", "Mouse mode: %s"];
  for (const key of keys) {
    const values = entries.get(key);
    expect(values?.size).toBe(72);
    for (const [locale] of gLangs.filter(([code]) => code !== "en")) {
      const value = values?.get(locale);
      expect(value?.length).toBeGreaterThan(0);
      expect((value?.match(/%s/g) ?? []).length).toBe(key.includes("%s") ? 1 : 0);
    }
  }
  expect(entries.get("Mo&use Mode")?.get("de")).toBe("Mausmodus");
  expect(entries.get("Mouse Mode: %s")?.get("cn")).toBe("鼠标模式:%s");
});


test("toolbar mode labels cover every offline language without losing placeholders", async () => {
  const { entries } = readCatalog(await Bun.file(new URL("../../translations/catalog.txt", import.meta.url)).text());
  const keys = ["Show", "Hide", "Overlay", "&Next Mode", "Set Toolbar Mode", "Toolbar: %s"];
  for (const key of keys) {
    const values = entries.get(key);
    expect(values?.size).toBe(72);
    for (const [locale] of gLangs.filter(([code]) => code !== "en")) {
      const value = values?.get(locale);
      expect(value?.length).toBeGreaterThan(0);
      expect((value?.match(/%s/g) ?? []).length).toBe(key.includes("%s") ? 1 : 0);
    }
  }
  expect(entries.get("Toolbar: %s")?.get("de")).toBe("Werkzeugleiste: %s");
});


test("cloudy border is translated for all offline locales", async () => {
  const { entries } = readCatalog(await Bun.file(new URL("../../translations/catalog.txt", import.meta.url)).text());
  const labels = entries.get("Cloudy Border");
  expect(labels?.size).toBe(72);
  for (const [locale] of gLangs.filter(([code]) => code !== "en")) {
    expect(labels?.get(locale)?.length).toBeGreaterThan(0);
  }
  expect(labels?.get("de")).toBe("Wolkenförmiger Rand");
});


test("optional font actions are translated in all offline locales", async () => {
  const { entries } = readCatalog(await Bun.file(new URL("../../translations/catalog.txt", import.meta.url)).text());
  for (const key of ["Source Han Serif: Download...", "Source Han Serif: Install...", "Source Han Serif: Install from local file...", "Source Han Serif: Restart SteadfastPDF to use it."]) {
    const values = entries.get(key);
    expect(values?.size, key).toBe(72);
    for (const [locale] of gLangs.filter(([code]) => code !== "en")) {
      expect(values?.get(locale)?.includes("Source Han Serif"), `${key}: ${locale}`).toBe(true);
    }
  }
  expect(entries.get("Source Han Serif: Download...")?.get("de")).toBe("Source Han Serif: Herunterladen...");
  expect(entries.get("Source Han Serif: Install from local file...")?.get("de")).toBe("Source Han Serif: Aus lokaler Datei installieren...");
});

test("certificate status network consent is translated in all offline locales", async () => {
  const { entries } = readCatalog(await Bun.file(new URL("../../translations/catalog.txt", import.meta.url)).text());
  const label = "Check Certificate Status Online...";
  const consent = "Check certificate status online? The certificate authorities named in this document may receive certificate identifiers and your IP address.";
  for (const key of [label, consent]) {
    expect(entries.get(key)?.size, key).toBe(72);
  }
  for (const [locale] of gLangs.filter(([code]) => code !== "en")) {
    expect(entries.get(consent)?.get(locale)?.includes("IP"), locale).toBe(true);
  }
  expect(entries.get(label)?.get("de")).toBe("Zertifikatsstatus online prüfen...");
  expect(entries.get(consent)?.get("de")).toContain("IP-Adresse");
});

test("offline mode clearly labels the restart requirement in all offline locales", async () => {
  const { entries } = readCatalog(await Bun.file(new URL("../../translations/catalog.txt", import.meta.url)).text());
  const rows = entries.get("Offline mode (after restart)");
  for (const [locale] of gLangs) {
    if (locale === "en") continue;
    expect(rows?.get(locale), locale).toBeTruthy();
  }
  expect(rows?.get("de")).toBe("Offline-Modus (nach Neustart)");
});

test("the third-party web service connection is labelled in every language", async () => {
  const { entries } = readCatalog(await Bun.file(new URL("../../translations/catalog.txt", import.meta.url)).text());
  const connect = entries.get("Connect");
  const notice = entries.get(
    "SumatraPDF Web is provided by the SumatraPDF developer. Connecting allows file list updates until you close SteadfastPDF.",
  );
  expect(connect?.size).toBe(72);
  expect(notice?.size).toBe(72);
  expect(connect?.get("de")).toBe("Verbinden");
  for (const [locale, text] of notice ?? []) {
    expect(text, locale).toContain("SumatraPDF Web");
    // The standalone upstream reader name must survive independently of the
    // service name in the provider attribution.
    expect(text.match(/SumatraPDF/g)?.length, locale).toBe(2);
    expect(text.match(/SteadfastPDF/g)?.length, locale).toBe(1);
  }
});
