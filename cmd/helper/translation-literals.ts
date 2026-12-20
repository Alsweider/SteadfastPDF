// Pick ordinary narrow C++ string literals from the known translation entry
// points. The catalog stores C escapes literally, so do not JSON-decode them.
// Skip comments, character constants and raw strings (tips are read separately).
const token = /\/\/[^\r\n]*|\/\*[\s\S]*?\*\/|(?:u8|u|U|L)?R"([^\s()\\]{0,16})\([\s\S]*?\)\1"|"(?:\\[^\r\n]|[^"\\\r\n])*"|'(?:\\[^\r\n]|[^'\\\r\n])*'|[0-9][0-9A-Za-z_'.]*|[A-Za-z_]\w*|\S/g;

const explicitKeys = "/* i18n-keys:";

export function extractTranslationLiterals(source: string): string[] {
  const tokens: string[] = [];
  const out: string[] = [];
  for (const t of source.replace(/\\\r?\n/g, "").match(token) ?? []) {
    if (t.startsWith(explicitKeys)) {
      // Some runtime lookups use dynamic keys, for example built-in theme names.
      out.push(...extractTranslationLiterals(t.slice(explicitKeys.length, -2)));
    }
    if (!t.startsWith("//") && !t.startsWith("/*")) tokens.push(t);
  }
  for (let i = 0; i + 2 < tokens.length; i++) {
    const fn = tokens[i];
    if ((fn !== "Tr" && fn !== "TrN" && fn !== "HostTr") || tokens[i + 1] !== "(") continue;
    if (tokens[i - 1] === "define") continue;
    let j = i + 2;
    const wrapped = fn === "HostTr" && tokens[j] === "StrL" && tokens[j + 1] === "(";
    if (wrapped) j += 2;
    let text = "";
    while (tokens[j]?.startsWith('"')) text += tokens[j++].slice(1, -1);
    if (!text) continue;
    if (wrapped && tokens[j++] !== ")") continue;
    if (tokens[j] === ")" || (fn === "HostTr" && tokens[j] === ",")) out.push(text);
  }
  return out;
}
