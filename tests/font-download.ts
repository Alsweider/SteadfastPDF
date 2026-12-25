// Desktop font lookup is local-only. Tangut used to trigger an automatic
// download; render it from the embedded font with an empty isolated cache.
// The EPUB fixture is also used by the independent wasm download test.

import { existsSync, mkdirSync, readdirSync, rmSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { EXE, loadPng, makeZip, runStandalone, tmpPath, type ZipEntry } from "./util.ts";

const name = "font-download";
export const kTangutFont = "NotoSerifTangut-Regular.otf";

// one paragraph of Tangut, in the default EPUB font
export function makeTangutEpub(): Buffer {
  const enc = new TextEncoder();
  const text = String.fromCodePoint(0x17000, 0x17001, 0x17002, 0x17003);
  const container =
    `<?xml version="1.0"?>\n<container version="1.0" ` +
    `xmlns="urn:oasis:names:tc:opendocument:xmlns:container"><rootfiles>` +
    `<rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/>` +
    `</rootfiles></container>`;
  const opf =
    `<?xml version="1.0" encoding="utf-8"?>\n` +
    `<package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="id">` +
    `<metadata xmlns:dc="http://purl.org/dc/elements/1.1/">` +
    `<dc:identifier id="id">tangut</dc:identifier><dc:title>tangut</dc:title><dc:language>en</dc:language>` +
    `</metadata><manifest><item id="c0" href="c0.xhtml" media-type="application/xhtml+xml"/></manifest>` +
    `<spine><itemref idref="c0"/></spine></package>`;
  const xhtml =
    `<?xml version="1.0" encoding="utf-8"?>\n<html xmlns="http://www.w3.org/1999/xhtml">` +
    `<head><title>t</title></head><body><p>${text}</p></body></html>`;
  const entries: ZipEntry[] = [
    { name: "mimetype", data: enc.encode("application/epub+zip"), store: true },
    { name: "META-INF/container.xml", data: enc.encode(container) },
    { name: "OEBPS/content.opf", data: enc.encode(opf) },
    { name: "OEBPS/c0.xhtml", data: enc.encode(xhtml) },
  ];
  return makeZip(entries);
}

export async function testit(): Promise<void> {
  const dir = tmpPath(name);
  rmSync(dir, { recursive: true, force: true });
  const cache = join(dir, "cache");
  mkdirSync(cache, { recursive: true });
  const epub = join(dir, "tangut.epub"), png = join(dir, "page.png");
  writeFileSync(epub, makeTangutEpub());
  let requests = 0;
  const server = Bun.serve({ port: 0, hostname: "127.0.0.1", fetch() { requests++; return new Response("unexpected", { status: 404 }); } });
  const env = { ...process.env, SUMATRA_FONT_URL_BASE: `http://127.0.0.1:${server.port}`, SUMATRA_FONT_CACHE: cache };
  async function run(args: string[]) {
    const p = Bun.spawn([EXE, ...args], { env, stdout: "pipe", stderr: "pipe" });
    const [out, err] = await Promise.all([new Response(p.stdout).text(), new Response(p.stderr).text()]);
    if (await p.exited) throw new Error(`${name}: process failed: ${out}\n${err}`);
    return out + err;
  }
  try {
    const out = await run(["-for-testing", "-extract-text", "1", epub]);
    const expected = Buffer.from(String.fromCodePoint(0x17000)).toString("hex").match(/../g)!.join(" ");
    if (!out.includes(expected) || !out.includes(`font '${kTangutFont}': using embedded font`)) {
      throw new Error(`${name}: expected the embedded Tangut font and actual text: ${out.slice(-2000)}`);
    }
    await run(["cli", "render", epub, "--dpi", "96", "-o", png]);
    if (!existsSync(png)) throw new Error(`${name}: no rendered page`);
    const image = loadPng(png);
    let ink = 0;
    for (let i = 0; i < image.data.length; i += image.nComp) if (image.data[i]! < 100 && image.data[i+1]! < 100 && image.data[i+2]! < 100) ink++;
    if (ink < 40) throw new Error(`${name}: rendering did not paint the glyphs (${ink})`);
    if (requests !== 0 || readdirSync(cache).length !== 0) throw new Error(`${name}: unsolicited font request or cache writes (${requests})`);
    console.log(`PASS ${name}: embedded Tangut text and rendered glyphs, zero download requests or cache writes`);
  } finally { server.stop(true); }
}

if (import.meta.main) await runStandalone(testit);
