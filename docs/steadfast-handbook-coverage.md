# SteadfastPDF handbook coverage review

Reviewed 2026-12-30 against the [SumatraPDF documentation index](https://www.sumatrapdfreader.org/docs/SumatraPDF-documentation) and the SteadfastPDF desktop sources. This is a topic inventory. It is not a claim that every upstream procedure was read, implemented or tested. The numbers below count links in the upstream contents list in reading order on the review date, starting at Installation. They are not stable identifiers.

## Reading the inventory

A chapter name identifies where a reader can start. An index entry alone does not count as a walkthrough. “Check” means that a release, command, argument or supported platform still needs verification before a procedure should be promised. A comparable task can use a different tool in SteadfastPDF.

| Topics | Scope | Local destination and remaining work |
| --- | --- | --- |
| 1–9 | Installation, platforms, associations, formats and support | Installation, Documents, Troubleshooting. Expand Linux setup, Windows default-app steps, removal and portable cleanup. Keep release history and videos outside the offline guide. |
| 10–11 | Tabs and views | Documents, Scrolling-and-zooming. |
| 12–13 | Revision comparison and PDF text reflow | Check feature parity. Two windows, reading columns and reflowable EPUBs do not establish support for these specific PDF functions. |
| 14–18 | Navigation, thumbnails, layers, page details and finding text | Scrolling-and-zooming, Documents, Search. Expand search options and layer controls. |
| 19–23 | OCR, links, citations, favourites, comics | Search, Scrolling-and-zooming, Managing-favorites, Documents. Test OCR availability by platform. |
| 24–26 | Technical drawings, OFD and accessibility | Documents, Read-Aloud, Keyboard-shortcuts. Check keyboard-only routes, screen-reader support and platform limits separately. |
| 27–32 | Comments, forms, signing, verification, printing and temporary files | Editing-annotations, Forms, Printing, Documents. Expand certificate results, form troubleshooting and printing diagnostics. |
| 33–35 | Speech, chat and scripting | Read-Aloud, AI-Chat-with-document, Run-PDF-script. Verify live voice and audio behaviour by platform. |
| 36–39 | Palette, shortcuts and command names | Keyboard-shortcuts, Commands. The generated list contains internal commands as well. |
| 40–46 | Toolbar, colours, e-books, viewers, web services and settings | Appearance, Documents, Privacy, Settings, Sessions. Expand settings locations and editing examples per platform. |
| 47–51 | Launch options, DDE, editor integration, policies and installer flags | Automation, Installation. Document the complete supported installer switches and policy examples separately. |
| 52–53 | CLI and MCP | CLI covers the shared command table. Check for an actual packaged MCP entry point before adding an example. |
| 54–74 | Standalone tools, scripting examples and API | CLI, Run-PDF-script, ScriptMethods. Check tool packaging and dispatch per platform. The CLI help table is a different interface from the upstream stand-alone tool suite. Function lengths do not specify argument types or return values. |
| 75–85 | Page assembly and transformations | Pages, Printing. Expand the merge window, checking layout replacement, page labels and poster printing against shipped builds. |
| 86–93 | Conversion | Conversion, CLI. Check comic and text inputs, office output, structured export and grayscale options. JSON command output alone does not establish a structured document export. |
| 94–100 | Redaction, content, overlays, outlines and flattening | Forms, Editing-annotations, Conversion, Managing-favorites. Check direct page-content editing. |
| 101–106 | Text, image, font and attachment extraction, region capture and search | Search, Documents, Conversion, CLI. Check raw font extraction separately. |
| 107–113 | File size, passwords, repair, metadata and batch work | Conversion, CLI, Automation, Documents. Add recovery guidance for damaged files and a checked batch example that preserves originals. |
| 114–116 | Selected printing, slides and opening at a location | Printing, Automation. |
| 117–125 | Contributions, diagnostics, platform support and privacy | Credits, Troubleshooting, Installation, Privacy. Local diagnostics covers crash reports. Expand translation contributions, printing and update failures. Use SteadfastPDF support channels and verify any DLL-specific advice against its packaging. |

## Checks for future changes

- Verify each task in both desktop editions or mark the applicable platform. Confirm menu wording, command availability, document restrictions and defaults.
- Check command names in `cmd/gen-commands.ts` and behaviour in both main windows. For speech see `src/shared/ReadAloudSession.cpp` and the platform backends. For CLI tools see `src/shared/Cli.cpp`.
- Check a typical task from the front page, search for likely spellings and follow the result. A settings row and a command name are not a substitute for instructions.
- Keep old context links working. Test the packaged HTML, browser history and the text edition. Check the actual release package before documenting a separate executable.
