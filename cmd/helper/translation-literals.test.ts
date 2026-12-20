import { expect, test } from "bun:test";
import { extractTranslationLiterals } from "./translation-literals";

test("joins C++ string pieces across whitespace and comments, retaining escapes", () => {
  const source = String.raw`
    Tr(
      "Install the update?\n"
      /* second line */ "Version: \"%s\""
    );
    TrN("One "
        "menu item");
    HostTr(StrL("Current " "file"), state);
    HostTr("Ready");
  `;
  expect(extractTranslationLiterals(source)).toEqual([
    String.raw`Install the update?\nVersion: \"%s\"`,
    "One menu item",
    "Current file",
    "Ready",
  ]);
});

test("does not mistake comments, code samples or computed values for UI text", () => {
  const source = String.raw`
    // Tr("comment")
    /* TrN("comment") */
    const char* doc = R"sample(Tr("example"))sample";
    const char* code = "Tr(\"example\")";
    #define Tr(v) Translate(v)
    dynamicTr("unrelated");
    Tr("prefix " + dynamicValue);
    TrN("");
    Tr("Actual text");
  `;
  expect(extractTranslationLiterals(source)).toEqual(["Actual text"]);
});

test("keeps explicitly marked dynamic keys and handles C++ digit separators", () => {
  expect(extractTranslationLiterals(`
    /* i18n-keys:
      TrN("Charcoal")
    */
    if (limit == 1'000) Tr("Limit");
  `)).toEqual(["Charcoal", "Limit"]);
});
