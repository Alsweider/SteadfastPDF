// Deliberately offline. Keep the two AppTranslator header lines for the runtime format.
export function readCatalog(text) {
  const lines = text.replace(/\r\n/g, "\n").split("\n");
  const header = lines.splice(0, 2);
  if (!header[0]?.startsWith("AppTranslator:") || !/^[0-9a-f]{40}$/i.test(header[1] ?? "")) {
    throw new Error("Invalid translation catalog header");
  }
  const entries = new Map();
  let current;
  for (const line of lines) {
    if (!line) continue;
    if (line.startsWith(":")) {
      const key = line.slice(1);
      if (!key || entries.has(key)) throw new Error("Empty or duplicate translation key: " + key);
      current = new Map();
      entries.set(key, current);
      continue;
    }
    const match = /^([a-z][a-z0-9-]*):(.*)$/.exec(line);
    if (!match || !current || current.has(match[1])) throw new Error("Invalid or duplicate locale row");
    current.set(match[1], match[2]);
  }
  return { header, entries };
}

function placeholders(text) {
  return [...text.matchAll(/%%|%(\d+\$)?[-+#0 ']*\d*(?:\.(?:\d+|\*))?(?:hh|ll|[hljztL])?[diuoxXfFeEgGaAcspn]/g)]
    .map((m) => m[0]).filter((s) => s !== "%%");
}

function links(text) {
  return [...text.matchAll(/https?:\/\/[^\s)>\]"\\]+/g)].map((m) => m[0]).sort();
}

function compatible(key, value) {
  return value.length > 0 &&
    JSON.stringify(placeholders(key)) === JSON.stringify(placeholders(value)) &&
    JSON.stringify(links(key)) === JSON.stringify(links(value));
}

export function compileCatalog(snapshot, overrides, additions) {
  const upstream = readCatalog(snapshot);
  const local = readCatalog(overrides);
  const entries = new Map();
  let skipped = 0;
  for (const [key, langs] of upstream.entries) {
    const accepted = new Map();
    for (const [lang, value] of langs) {
      if (compatible(key, value)) accepted.set(lang, value);
      else skipped++;
    }
    entries.set(key, accepted);
  }
  for (const [key, langs] of local.entries) {
    const target = entries.get(key) ?? new Map();
    for (const [lang, value] of langs) {
      if (!compatible(key, value)) throw new Error("Invalid placeholders or links in " + lang + " override: " + key);
      target.set(lang, value);
    }
    entries.set(key, target);
  }
  // A published upstream import fills holes only. Historical and fork entries keep priority.
  if (additions !== undefined) {
    for (const [key, langs] of readCatalog(additions).entries) {
      const target = entries.get(key) ?? new Map();
      for (const [lang, value] of langs) {
        if (!compatible(key, value)) throw new Error("Invalid placeholders or links in " + lang + " import: " + key);
        if (!target.has(lang)) target.set(lang, value);
      }
      entries.set(key, target);
    }
  }
  const lines = [...upstream.header];
  for (const key of [...entries.keys()].sort()) {
    const langs = entries.get(key);
    if (!langs.size) continue;
    lines.push(":" + key);
    for (const lang of [...langs.keys()].sort()) lines.push(lang + ":" + langs.get(lang));
  }
  return { text: lines.join("\n") + "\n", skipped };
}
