// Issue #5875: Documentation Ctrl+K search returned many false positives.
// Root cause: parseAllDocs used markers[i+1].index but only stored `start`, so
// every document's content extended to the end of all-docs.md.

import { buildManual } from "../cmd/gen-docs";
import { readFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { EXE, ROOT, runStandalone } from "./util.ts";

// runStandalone later redirects EXE to a private copy without the staging directory.
const buildDirectory = dirname(EXE);

function extractFn(src: string, name: string): string {
  const re = new RegExp(`function ${name}\\([^{]*\\)\\s*\\{`);
  const m = re.exec(src);
  if (!m) {
    throw new Error(`issue-5875: ${name} not found in gen_docs.fulltext_search.js`);
  }
  let i = m.index + m[0].length;
  let depth = 1;
  while (i < src.length && depth > 0) {
    const c = src[i++];
    if (c === "{") depth++;
    else if (c === "}") depth--;
  }
  return src.slice(m.index, i);
}

type DocFile = { file: string; title: string; lines: string[] };
type SearchHit = { file: string; title: string; text: string };

function loadSearchFns(): {
  parseAllDocs: (text: string) => DocFile[];
  searchAllDocs: (files: DocFile[], query: string) => SearchHit[];
  assembleAllDocs: (names: string[], pages: string[]) => string;
} {
  const src = readFileSync(join(ROOT, "docs", "gen_docs.fulltext_search.js"), "utf-8");
  const parseSrc = extractFn(src, "parseAllDocs");
  const lineMatchesSrc = extractFn(src, "lineMatchesAll");
  const searchSrc = extractFn(src, "searchAllDocs");
  const assembleSrc = extractFn(src, "assembleAllDocs");
  const svgRe = /const kSvgFenceRe = (.*);/.exec(src);
  if (!svgRe) {
    throw new Error("issue-5875: kSvgFenceRe not found in gen_docs.fulltext_search.js");
  }
  // searchAllDocs closes over kMaxResults and lineMatchesAll, assembleAllDocs over kSvgFenceRe
  const factory = new Function(
    `${lineMatchesSrc}\nconst kMaxResults = 32;\nconst kSvgFenceRe = ${svgRe[1]};\n` +
      `${parseSrc}\n${searchSrc}\n${assembleSrc}\nreturn { parseAllDocs, searchAllDocs, assembleAllDocs };`,
  );
  return factory();
}

export async function testit(): Promise<void> {
  const { parseAllDocs, searchAllDocs, assembleAllDocs } = loadSearchFns();

  // Synthetic: only Commands.md and Late.md mention both "show" and "links".
  // With the old bug, Early.md's content included later files and matched too.
  const corpus = [
    "::Early.md",
    "# Early Doc",
    "unique early content only",
    "",
    "::Commands.md",
    "# Commands",
    'CmdToggleLinks,,Toggle Show Links,"Toggle drawing blue rectangle around links"',
    "",
    "::Late.md",
    "# Late Doc",
    "See show links in the settings.",
    "",
  ].join("\n");

  const files = parseAllDocs(corpus);
  if (files.length !== 3) {
    throw new Error(`expected 3 docs, got ${files.length}`);
  }
  const early = files.find((f) => f.file === "Early.md");
  if (!early) {
    throw new Error("Early.md missing");
  }
  const earlyText = early.lines.join("\n");
  if (earlyText.includes("Show Links") || earlyText.includes("show links")) {
    throw new Error("Early.md content must not include later docs (parseAllDocs end-bound bug)");
  }
  if (!earlyText.includes("unique early content only")) {
    throw new Error("Early.md missing its own content");
  }

  const hits = searchAllDocs(files, "show links");
  const hitFiles = hits.map((h) => h.file);
  if (hitFiles.includes("Early.md")) {
    throw new Error(`false positive Early.md in results: ${hitFiles.join(", ")}`);
  }
  if (!hitFiles.includes("Commands.md")) {
    throw new Error(`expected Commands.md in results, got: ${hitFiles.join(", ")}`);
  }
  if (!hitFiles.includes("Late.md")) {
    throw new Error(`expected Late.md in results, got: ${hitFiles.join(", ")}`);
  }

  // The desktop handbook is a single document. Validate the real search
  // corpus, including generated rows and the destinations of tip links.
  const { html, text, ids, routes } = buildManual();
  if (/(\bsrc\s*=|href="(?!#)|\bfetch\(|\bXMLHttpRequest\b)/i.test(html)) {
    throw new Error("handbook requires a non-local resource");
  }
  for (const word of ["CmdToggleLinks", "SaveSessionInterval", "ZoomWheelIncrement", "CreateSettingsBackup"]) {
    if (!text.includes(word) || !html.includes(word)) throw new Error("missing manual entry: " + word);
  }
  if (process.argv.includes("--verify-embedded")) {
    const dir = buildDirectory;
    for (const [file, contents] of [
      ["manual.shell.html", html],
      ["manual.txt", text],
    ] as const) {
      if (readFileSync(join(dir, "embedded", file), "utf8") !== contents)
        throw new Error("Staged handbook differs from the generated edition: " + file);
    }
    const archive = readFileSync(join(dir, "embedded.lzsa"));
    if (!archive.length || !readFileSync(EXE).includes(archive))
      throw new Error("Reader does not contain the staged resource archive");
  }
  const normalise = new Function(extractFn(html, "normalise") + "; return normalise;")() as (s: string) => string;
  for (const query of ["Read-Aloud", "READ ALOUD", "Read‑Aloud", "Read – Aloud"]) {
    if (normalise(query) !== "read aloud") throw new Error("Unsearchable heading: " + query);
  }
  if (!normalise("SteadfastPDF.exe -print-to").includes(normalise("-print-to")))
    throw new Error("Lost command-line option in handbook search");
  for (const chapter of ["Read-Aloud", "Conversion"]) {
    if (!ids.has(chapter) || !html.includes('href="#' + chapter + '"')) throw new Error("Missing chapter: " + chapter);
  }
  if (!ids.has("Scrolling-and-zooming--read-aloud") || !text.includes("Start Reading Selection"))
    throw new Error("Missing Read Aloud instructions or legacy anchor");
  const tagged = buildManual(undefined, "1.2.3-alpha.4");
  if (!tagged.html.includes("Version 1.2.3-alpha.4</title>") || !tagged.text.includes("Version 1.2.3-alpha.4 |"))
    throw new Error("Missing handbook release version");
  if (!/Last revised \d{4}-\d\d-\d\d/.test(text) || !text.includes("Maintained by Alsweider"))
    throw new Error("Missing handbook imprint");
  for (const path of [
    "FixedPageUI.PageSpacing",
    "Themes.TextColor",
    "Themes.PageColors",
    "Themes.PageTextColor",
    "Themes.PageBackgroundColor",
    "DocumentColorSource",
    "DocumentImageColors",
    "RestoreSession",
    "AnnotationRecovery",
    "OfflineMode",
    "Shortcuts.Cmd",
  ]) {
    if (!ids.has("Settings--" + path) || !text.includes(path)) throw new Error("Missing setting link: " + path);
  }
  if (ids.has("Settings--CustomAI.ApiKey") || ids.has("Settings--OnlineApiKey")) throw new Error("Credential field");
  // Keep the source lists separate from both distributed editions. Check against
  // the current lists without storing individual names in the test itself.
  for (const file of ["AUTHORS", "docs/TRANSLATORS", "ext/mupdf/CONTRIBUTORS"]) {
    const url = "https://github.com/Alsweider/SteadfastPDF/blob/steadfastpdf/" + file;
    if (!text.includes(url) || !html.includes(url)) throw new Error("Missing attribution reference: " + file);
    const list = readFileSync(join(ROOT, file), "utf8").replaceAll("\r\n", "\n").trim();
    if (list && text.replaceAll("\r\n", "\n").includes(list)) throw new Error("Embedded contributor list: " + file);
  }
  if (!ids.has("Credits--authors") || /[\w.+-]+@[\w.-]+\.[a-z]{2,}/i.test(html + "\n" + text))
    throw new Error("Check credits heading and personal contact details");
  for (const path of ["COPYING", "COPYING.BSD", "ext/mupdf/COPYING"]) {
    const notice = readFileSync(join(ROOT, path), "utf8").replaceAll("\r\n", "\n").trim();
    if (!text.replaceAll("\r\n", "\n").includes(notice)) throw new Error("Incomplete licence: " + path);
  }
  for (const key of ["CLI--pages", "CLI--render", "CLI--info", "Credits--agpl", "Credits--bsd"]) {
    if (!ids.has(key)) throw new Error("Missing reference: " + key);
  }
  const catalog = readFileSync(join(ROOT, "translations/catalog.txt"), "utf8");
  const targets = new Set([
    "SteadfastPDF",
    "Settings#FixedPageUI.PageSpacing",
    "Configure-for-restricted-use",
    "Keyboard-shortcuts",
    "Run-PDF-script",
    "Editing-annotations#search-syntax",
    "AI-chat",
    "AI-Chat-with-document#openai-codex",
    "AI-Chat-with-document#claude-code",
    "AI-Chat-with-document#grok-build",
    "AI-Chat-with-document#antigravity",
    "LaTeX-integration",
  ]);
  for (const m of catalog.matchAll(/\(Help\/([\w#-]+)\)/g)) targets.add(m[1]!);
  for (const target of targets) {
    const [page, anchor] = target.split("#");
    const id = (routes[page!] ?? page!) + (anchor ? "--" + anchor : "");
    if (!ids.has(id)) throw new Error("broken context help: " + target);
  }
  const rows = html.match(/<tr>.*?<\/tr>/g) ?? [];
  const matches = rows.filter((row) => /show links/i.test(row));
  if (matches.length !== 1 || !matches[0]?.includes("CmdToggleLinks")) throw new Error("unexpected Show Links results");
}

if (import.meta.main) {
  // pure JS unit test; no app build needed
  if (!process.argv.includes("--no-build")) {
    process.argv.push("--no-build");
  }
  await runStandalone(testit);
}
