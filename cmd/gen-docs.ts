// Build a self-contained handbook. Desktop WebViews and a normal file://
// preview use exactly the same bytes. No checkout or network outside this tree.
import { existsSync, mkdirSync, readFileSync, readdirSync, renameSync, writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { steadfastVersion } from "./helper/steadfast-version";
import { commands } from "./gen-commands";
import { manualSettings } from "./gen-settings";
import { manualSettings as ngSettings } from "./ng-gen-settings";
import { genPDFScripts } from "./gen-pdf-scripts";

const markdownit = require("../ext/markdown-it.min.js");
const root = resolve(import.meta.dir, "..");
const source = join(root, "docs/handbook");
const read = (file: string) => readFileSync(file, "utf8").replaceAll("\r\n", "\n").trim();
const escape = markdownit().utils.escapeHtml;

function references() {
  const ids = [];
  for (let i = 0; i < commands.length; i += 2) {
    ids.push([commands[i]!, commands[i + 1]!]);
  }
  type Setting = ReturnType<typeof manualSettings>[number];
  const settings = new Map<string, { classic?: Setting; ng?: Setting }>();
  for (const [edition, fields] of [
    ["classic", manualSettings()],
    ["ng", ngSettings()],
  ] as const) {
    for (const field of fields) {
      const row = settings.get(field.key) ?? {};
      if (row[edition]) throw new Error("Duplicate setting " + field.key);
      row[edition] = field;
      settings.set(field.key, row);
    }
  }
  function both(a?: string, b?: string) {
    return a === b ? a! : "Classic: " + (a ?? "-") + " / NG: " + (b ?? "-");
  }
  const prefs = [...settings].map(([key, { classic, ng }]) => [
    both(classic?.setting, ng?.setting),
    both(classic?.description, ng?.description),
    key,
    both(classic?.type, ng?.type),
  ]);
  const bindings = read(join(root, "ext/mupdf/source/tools/murun.c"));
  const methods = new Map<string, string>();
  for (const m of bindings.matchAll(/jsB_propfun\(\s*J,\s*"([^"]+)",\s*\w+,\s*(\d+)\s*\)/g)) {
    methods.set(m[1]!, m[2]!);
  }
  if (!methods.has("Document.countPages")) throw new Error("MuPDF method table changed");
  return {
    Commands: ids,
    Settings: prefs,
    ScriptMethods: [...methods].sort(([a], [b]) => (a < b ? -1 : a > b ? 1 : 0)),
  };
}

// Cli.cpp uses five fields of adjacent C string literals followed by the handler.
// Reject changes to this format rather than silently dropping a tool or its flags.
function cliReference() {
  const table = read(join(root, "src/shared/Cli.cpp")).split("static const CliCmd gCmds[] = {")[1]?.split("\n};")[0];
  if (!table) throw new Error("Missing CLI table");
  const tools = table.trim().split(/\n\s*(?=\{")/);
  return tools
    .map((record) => {
      const fields: string[] = [];
      let rest = record.slice(1).trim();
      while (rest.startsWith('"')) {
        let value = "";
        while (rest.startsWith('"')) {
          const part = /^"(?:[^"\\]|\\.)*"/.exec(rest)?.[0];
          if (!part) throw new Error("Invalid CLI string");
          value += JSON.parse(part);
          rest = rest.slice(part.length).trim();
        }
        if (!rest.startsWith(",")) throw new Error("Missing CLI separator");
        fields.push(value);
        rest = rest.slice(1).trim();
      }
      if (!/^\w+\s*\},?$/.test(rest) || fields.length !== 5)
        throw new Error("Unexpected CLI record: " + rest.slice(0, 100));
      const [name, args, summary, options, examples] = fields;
      const prefix = "SteadfastPDF.exe cli ";
      const lines = [
        prefix + name + " " + args,
        options,
        examples!
          .split("\n")
          .map((x) => prefix + x)
          .join("\n"),
      ].filter(Boolean);
      return "## " + name + "\n\n" + summary + "\n\n\x60\x60\x60\n" + lines.join("\n\n") + "\n\x60\x60\x60";
    })
    .join("\n\n");
}

export function buildManual(dir = source, version = steadfastVersion()?.version) {
  const edition = JSON.parse(read(join(dir, "edition.json")));
  const { language, languageName, revised, maintainer } = edition;
  if (
    !/^[a-z]{2,3}(-[A-Za-z0-9]+)*$/.test(language) ||
    !languageName ||
    !maintainer ||
    !/^\d{4}-\d\d-\d\d$/.test(revised) ||
    new Date(revised).toISOString().slice(0, 10) !== revised
  )
    throw new Error("Invalid handbook edition");
  const label = version ? "Version " + version : "Development build";
  const revision = "Last revised " + revised;
  const byline = "Maintained by " + maintainer;
  const imprint = [label, "Classic & NG", languageName, revision, byline];
  const files = readdirSync(dir)
    .filter((f) => f.endsWith(".md"))
    .sort();
  const chapters = new Map<string, string>();
  const nav: string[] = [];
  const plain: string[] = [];
  const links: string[] = [];
  const refs = references();
  const ids = new Set<string>();
  const md = markdownit({ html: false, linkify: false });
  // Source links work both on GitHub and in the embedded single file.
  md.renderer.rules.link_open = (tokens: any[], i: number, options: unknown, _env: unknown, self: any) => {
    const target = tokens[i].attrGet("href");
    if (!/^[\w-]+\.md(#[\w-]+)?$/.test(target)) throw new Error("Non-local manual link: " + target);
    const id = target.replace(/\.md#?/, (match: string) => (match === ".md" ? "" : "--"));
    links.push(id);
    tokens[i].attrSet("href", "#" + id);
    return self.renderToken(tokens, i, options);
  };
  md.renderer.rules.image = () => {
    throw new Error("Manual images must be embedded");
  };
  const index = read(join(dir, "SteadfastPDF.md"));
  const order = ["SteadfastPDF", ...Array.from(index.matchAll(/\]\(([\w-]+)\.md\)/g), (m) => m[1]!)];
  if (new Set(order).size !== files.length || order.length !== files.length)
    throw new Error("List every chapter once in SteadfastPDF.md");
  for (const id of order) {
    let text = read(join(dir, id + ".md"));
    if (id === "CLI") text += "\n\n" + cliReference();
    const title = /^# (.+)/.exec(text)?.[1];
    if (!title) throw new Error("Missing chapter title: " + id);
    ids.add(id);
    nav.push('<a href="#' + id + '">' + escape(title) + "</a>");
    let html = md.render(text).replace(/<h2>([^<]+)<\/h2>/g, (_: string, label: string) => {
      const key =
        id +
        "--" +
        label
          .toLowerCase()
          .replace(/[^a-z0-9]+/g, "-")
          .replace(/-$/, "");
      if (ids.has(key)) throw new Error("Duplicate heading: " + key);
      ids.add(key);
      return '<h2 id="' + key + '">' + label + "</h2>";
    });
    plain.push(
      text
        .replace(/\[([^\]]+)\]\([^)]+\.md[^)]*\)/g, "$1")
        .replace(/^\x60\x60\x60\w*\n?/gm, "")
        .replaceAll("\x60", "")
        .replaceAll("**", "")
        .replace(/^# (.+)$/gm, (_, title) => title.toUpperCase())
        .replace(/^## /gm, "")
        .replace(/^\|[ |:-]+\|\n/gm, "")
        .replace(/^\| (.+) \|$/gm, "$1"),
    );
    if (id === "SteadfastPDF") {
      plain.push(imprint.join(" | "));
      html +=
        "<footer>" + imprint.map(escape).join(" &middot; ") + ' &middot; <a href="#Credits">Licences</a></footer>';
    }
    if (id === "Credits") {
      for (const [key, label, file] of [
        ["gpl", "GNU GPL v3", "COPYING"],
        ["bsd", "BSD licence", "COPYING.BSD"],
        ["agpl", "GNU AGPL v3", "ext/mupdf/COPYING"],
      ] as const) {
        const licence = read(join(root, file));
        const anchor = id + "--" + key;
        ids.add(anchor);
        html +=
          '<details id="' + anchor + '"><summary>' + label + "</summary><pre>" + escape(licence) + "</pre></details>";
        plain.push(label, licence);
      }
    }
    if (id === "Commands" || id === "Settings" || id === "ScriptMethods") {
      const headings =
        id === "Commands"
          ? ["Identifier", "English label"]
          : id === "ScriptMethods"
            ? ["Method", "Function length"]
            : ["Setting and default", "Description"];
      html += "<table><thead><tr><th>" + headings.join("</th><th>") + "</th></tr></thead><tbody>";
      for (const row of refs[id]) {
        const [key, value] = row;
        const path = id === "Settings" ? row[2] : undefined;
        const anchor = path ? "Settings--" + path : "";
        if (anchor) ids.add(anchor);
        const attr = anchor ? ' id="' + escape(anchor) + '"' : "";
        const code = "<code>" + escape(key) + "</code>";
        const link = anchor
          ? '<a href="#' + escape(anchor) + '">' + code + "</a><small>" + escape(row[3]) + "</small>"
          : code;
        html += "<tr" + attr + "><td>" + link + "</td><td>" + escape(value) + "</td></tr>";
        plain.push(key + (path ? " (" + row[3] + ")" : "") + "  " + value);
      }
      html += "</tbody></table>";
    }
    const pos = chapters.size;
    const previous = order[pos - 1];
    const next = order[pos + 1];
    const paging =
      '<div class="chapter-links" role="navigation" aria-label="Chapter order">' +
      (previous ? '<a rel="prev" href="#' + previous + '">&larr; Previous chapter</a>' : "") +
      (next ? '<a rel="next" href="#' + next + '">Next chapter &rarr;</a>' : "") +
      "</div>";
    chapters.set(id, '<article id="' + id + '">' + paging + html + "</article>");
  }
  for (const key of links) if (!ids.has(key)) throw new Error("Broken handbook link: " + key);
  const routes = JSON.parse(read(join(dir, "routes.json"))) as Record<string, string>;
  for (const key of Object.values(routes)) if (!ids.has(key)) throw new Error("Broken help route: " + key);
  const parts: Record<string, string> = {
    lang: language,
    version: escape(label),
    navigation: nav.join("\n"),
    chapters: [...chapters.values()].join("\n"),
    theme: read(join(root, "docs/theme.js")),
    routes: JSON.stringify(routes).replaceAll("<", "\\u003c"),
  };
  const html = read(join(dir, "template.html")).replace(/{{(\w+)}}/g, (_, key) => {
    if (!Object.hasOwn(parts, key)) throw new Error("Unknown placeholder " + key);
    return parts[key]!;
  });
  return { html, text: plain.join("\n\n").replaceAll("\n", "\r\n"), ids, routes };
}

export async function main() {
  const manual = buildManual();
  const dir = join(root, ".work/handbook");
  mkdirSync(dir, { recursive: true });
  for (const [name, data] of [
    ["manual.shell.html", manual.html],
    ["manual.txt", manual.text],
  ] as const) {
    const path = join(dir, name);
    if (existsSync(path) && readFileSync(path, "utf8") === data) continue;
    const tmp = path + "." + process.pid + ".tmp";
    writeFileSync(tmp, data);
    renameSync(tmp, path);
  }
  genPDFScripts();
  console.log("SteadfastPDF manual: " + join(dir, "manual.shell.html"));
}

export const genDocsForBuild = main;
if (import.meta.main) await main();
