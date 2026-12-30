# Command line and LaTeX

The following examples use Windows filenames and assume the working directory contains the executable. Otherwise quote the full path to the executable. Put quotation marks around paths containing spaces.

## Open at a page or search term

```
SteadfastPDF.exe -page 12 "Field notes.pdf"
SteadfastPDF.exe -search "winding gear" "Field notes.pdf"
```

Check the result in the document. A printed page number may differ from its position in the file. The search example requires extractable text.

## Reader options

| Option | Effect |
| --- | --- |
| `-new-window` | Open in a new window. |
| `-reuse-instance` | Ask an existing instance to handle the request. |
| `-named-dest name` | Jump to a named destination in a document. |
| `-page n` | Open at the specified page number. |
| `-zoom 150` | Request a starting zoom of 150 percent. |
| `-search "word or phrase"` | Start a search in the opened document. |
| `-fullscreen` or `-presentation` | Start in full screen or presentation mode. |
| `-invert-colors` | Start with inverted colours. |
| `-appdata "folder"` | Use a separate settings directory. |
| `-restrict` | Start with restricted permissions. |
| `-print-dialog` | Open the print dialogue on Windows. |

For a repeatable reading position, try `SteadfastPDF.exe -page 3 -zoom 150 "Field notes.pdf"` with a document of at least three pages.

## Inspect and convert documents

See the [command-line reference](CLI.md) for all built-in tools, options, examples and exit codes.

Run `SteadfastPDF.exe cli --help` for the installed list of tools. The built-in help may show the inherited program name SumatraPDF. Keep using the actual filename of the executable.

```
SteadfastPDF.exe cli info "Field notes.pdf"
SteadfastPDF.exe cli toc "Field notes.pdf" --json
SteadfastPDF.exe cli pages keep "Field notes.pdf" 1-3,7 -o "Extract.pdf"
SteadfastPDF.exe cli pages order "Three pages.pdf" 3,1,2 -o "Reordered.pdf"
SteadfastPDF.exe cli merge "Cover.pdf" "Report.pdf" -o "Complete.pdf"
SteadfastPDF.exe cli images-to-pdf scan1.jpg scan2.png -o "Scans.pdf"
```

Use a distinct output path for each operation. Inspect the result with `cli info`. For more details, append `--help` to a command, for example `SteadfastPDF.exe cli render --help`.

| Task | Commands after `cli` |
| --- | --- |
| Read text and notes | `text`, `search`, `annotations`, `markdown` |
| Extract pictures or render entire pages | `images`, `render` |
| Assemble documents | `pages`, `merge`, `images-to-pdf`, `split` |
| Change file size | `compress`, `decompress` |
| Add marks | `watermark`, `number`, `annotate` |
| Protect a copy or inspect a signature | `encrypt`, `decrypt`, `sign`, `verify` |

Use `--json` for structured output. Check the exit code before continuing a batch job. Zero means success. The `verify` command checks local trust and signature integrity without checking revocation.

## Print from a script

On Windows, use `-list-printers` to check printer names. The following command sends pages to a printer immediately. Replace the sample name with the intended device.

```
SteadfastPDF.exe -print-to "Office Printer" -print-settings "1-3,5" "Report.pdf"
```

For a first trial, use the [print dialogue](Printing.md) and check the paper size and page range.

## LaTeX integration

Build the PDF with SyncTeX enabled, for example with `pdflatex -synctex=1 notes.tex`. Keep the matching SyncTeX data with the PDF. To locate line 42 in the output, run the following command from the project directory.

```
SteadfastPDF.exe -forward-search "notes.tex" 42 "notes.pdf"
```

For inverse search, configure the editor command in the reader's inverse-search settings. Use `%f` for the source path and `%l` for the line number. Quote the filename. If the highlighted line is wrong, rebuild the PDF and its SyncTeX data together.

## Windows DDE

Both Windows editions use the DDE service `STEADFAST` and topic `control`. In an editor with DDE support, send an execute request to that service. Use the same absolute filename throughout. Open the document before sending navigation requests. These examples show DDE payloads, not shell commands.

```
[Open("C:\Books\Field notes.pdf", 0, 1, 0)]
[GotoPage("C:\Books\Field notes.pdf", 12)]
[GotoNamedDest("C:\Books\Field notes.pdf", "chapter.1")]
```

The first request allows reuse of a window, asks for focus and leaves forced refresh off. The last request needs a named destination defined in the PDF. For an editor that accepts only executable arguments, use `-page` or `-forward-search` instead.

## Restricted workstations

A local administrator can limit features with `sumatrapdfrestrict.ini` next to the executable. A policy can prevent saving preferences, printing or opening external links. Check the policy before diagnosing a disabled command as an installation problem.

Use **Configure Restricted Use** on a writable installation. When a policy file exists, missing entries in its `[Policies]` section default to disabled. A value of `1` allows the named capability under this policy and `0` disables it. Keep a copy of the complete file before editing. Restart the reader to verify the effective permissions.

- `DiskAccess` and `SavePreferences` govern file operations and saved preferences. `RegistryAccess` controls Windows registry changes.
- `PrinterAccess`, `CopySelection` and `FullscreenAccess` control printing, copying and presentation features.
- `InternetAccess` and `AIChat` limit online services. Permission alone does not enable these features. [Offline mode](Privacy.md) and individual preferences still apply.
- `CrashReports` is an inherited policy name. SteadfastPDF does not automatically upload crash reports.
