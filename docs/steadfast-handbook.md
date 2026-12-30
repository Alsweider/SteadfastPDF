# Maintaining the SteadfastPDF handbook

Desktop Classic and NG build the English manual from [the local contents page](handbook/SteadfastPDF.md). The reader renders one self-contained HTML file. If an embedded browser is unavailable, the native text viewer can display the complete handbook. The separate upstream website command remains an explicit online action. WebAssembly does not package the desktop manual.

## Edit and preview

1. Edit a Markdown chapter under `docs/handbook/`. Give it a single, plain first-level title. List a new chapter once in `SteadfastPDF.md`. The order of these links determines the sidebar, the chapter controls and the text edition. Links to subsections such as `Documents.md#attachments-and-temporary-files` provide extra entry points without adding another chapter.
2. Use relative links such as `[Backups](Sessions.md#protect-the-settings)`. Use plain second-level headings for section targets. Keep the chapter filename and anchor stable if a dialog or translated tip uses them. Map inherited names in `routes.json` to a chapter or a `Chapter--section` target.
3. Run `bun cmd/gen-docs.ts` at the repository root. Open `.work/handbook/manual.shell.html` directly in a browser. Check both this preview and `manual.txt`. A separate website, server and network connection are unnecessary.
4. Check `bun tests/issue-5875.ts --no-build` and `bun tests/ng-embedded.ts`. Build both desktop editions, start with an isolated profile, enable offline mode, restart and test F1, keyboard help, annotation search help and Ctrl+K inside the manual. Check the text fallback separately on a machine without an embedded browser.

The Classic prebuild runs the generator when Bun is on PATH. With Visual Studio alone, prepare the files once with Bun and regenerate after changes. Both desktop packers reject a missing or empty manual. Never commit generated files under `.work/`.

## Editions and release files

Set the editorial revision in `docs/handbook/edition.json` when the content changes. Use an ISO calendar date, never the build clock. Builds read the release number from the same `STEADFASTPDF_VERSION` variable as the reader. A local build without it explicitly says Development build. The Windows Classic job copies the exact staged HTML into an independent release asset. Draft preparation checks the title against the selected tag. Draft preparation checks the validated Classic job for the step named `Upload the standalone offline handbook`. Keep this name stable. Earlier jobs without the step need no manual. If the step exists, a missing, expired or mismatched manual blocks the draft.

For a new language create a sibling source directory, retain the English chapter filenames and anchor identifiers, and supply its edition file, translated chapters, navigation template and routes. Use `buildManual(directory)` to preview it. Generated labels and descriptions are currently English. Only the English edition ships. The release artefact can be served as static HTML without a separate assets directory.

Use `Settings#FixedPageUI.PageSpacing` in a reader help request and `#Settings--FixedPageUI.PageSpacing` in a standalone link. Only the dotted schema name leaves the dialog. No personal values are included. Keep `COPYING`, `COPYING.BSD` and `ext/mupdf/COPYING` in the checkout for the offline notices. Refer to the existing contributor lists with copyable repository addresses in `Credits.md`. Keep personal names, contact details and copies of those lists out of both handbook editions. Preserve original licence notices.

## Source and coverage

The [upstream topic index](https://www.sumatrapdfreader.org/docs/SumatraPDF-documentation) was used to identify common tasks. This is an independently written introduction for SteadfastPDF. The upstream website includes features from other builds and releases. Keep the English command names in sync with this tree before adding a procedure. See the [coverage review](steadfast-handbook-coverage.md) for known gaps. Check that the local search finds both “Read Aloud” and “Read-Aloud” and opens the chapter before index rows. Try Back and Forward separately from the chapter links.

| Subject | Verify against |
| --- | --- |
| Windows shortcuts, navigation and command palette | `src/shared/Accelerators.cpp`, `src/shared/KeyboardHelpCommon.h`, `cmd/gen-commands.ts` |
| Session timer, protected copies, profile names | `src/shared/AppSettings.cpp` |
| Annotation filter and PDF script parameters | `src/shared/AnnotSearch.cpp`, `src/shared/PDFScriptCommon.cpp` |
| Theme drafts, page colours and preview | `src/shared/ThemeEditor.h`, `src/shared/ChangeThemeDialogCommon.h` |
| Online services, offline mode and updates | [Network inventory](steadfast-network-inventory.md), `readme.md` |
| Desktop arguments and CLI tools | `src/shared/Flags.cpp`, `src/shared/Cli.cpp`, the built executable's `cli --help` |
| Programmatic references | `cmd/gen-commands.ts`, `cmd/gen-settings.ts`, `cmd/ng-gen-settings.ts` |
| Context help | `translations/catalog.txt` (Help links), `src/shared/AnnotFilterToolbarCommon.h`, `src/shared/PDFScript.h`, AI providers and both main windows |

The command index includes internal and platform-specific commands. The settings index traverses documented groups and records, keeps compact settings together and skips credential fields. The CLI tool reference reads the shared C++ help table. The JavaScript method index lists MuPDF registrations and declared function lengths, not complete signatures. The introductory DDE examples cover Windows only. Detailed platform walkthroughs and translations remain future work.
