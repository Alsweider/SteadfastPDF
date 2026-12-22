[![Build](https://github.com/Alsweider/SteadfastPDF/actions/workflows/build.yml/badge.svg?branch=steadfastpdf)](https://github.com/Alsweider/SteadfastPDF/actions/workflows/build.yml)

# SteadfastPDF Reader

SteadfastPDF is a lightweight, ad-free document reader with automatic session saving, settings backups and a focus on privacy and user autonomy. It is an independently maintained fork of SumatraPDF.

**Download:** [Latest release](https://github.com/Alsweider/SteadfastPDF/releases/latest)

<img width=auto height="150" alt="SteadfastPDF" src="https://github.com/user-attachments/assets/6e1bdcda-ac3d-4596-a026-d612ff5c42e3" />

![SteadfastPDF Classic displaying The Mysterious Island by Jules Verne](docs/steadfastpdf-screenshot.png)

*EPUB: [The Mysterious Island by Jules Verne](https://www.gutenberg.org/ebooks/8993).*

### Key Features

- **[Automatic session saving](https://github.com/sumatrapdfreader/sumatrapdf/pull/6634):** Saves open documents and reading positions every five minutes by default, helping restore the session after a crash. Configurable via `SaveSessionInterval` (`0` disables it).
- **Settings backups:** Automatically saves the previous settings file as `.bak`. Configurable via `CreateSettingsBackup`.
- **[No promotional content](https://github.com/Alsweider/SteadfastPDF/commit/80300751e4):** Removes built-in and server-supplied homepage promotions. Tips are disabled by default.
- **Finer zoom control:** 10% relative steps by default. Set `ZoomIncrement` to `0` to use the original zoom levels.
- **Offline translations:** Complete catalog coverage for all 72 supported non-English language variants as of v0.3.0, including corrections to inherited wrong-language and wrong-script entries.

<details>
<summary>Advanced settings examples</summary>

<img width="600" height="auto" alt="Advanced Settings: session saving and backup" src="https://github.com/user-attachments/assets/cc41016e-1cda-449a-b652-93ad121099da" />

<img width="600" height="auto" alt="Advanced Settings" src="https://github.com/user-attachments/assets/0e27f6f8-dbfa-4972-be5a-5d1029903f89" />

</details>

### Updates and Privacy

- **GitHub-based updates:** Automatic and manual checks, separate stable and pre-release channels, and SHA-256 package verification.
- **Windows upgrades:** Update an existing installation directly from the extracted portable copy, preserving its settings and location. The portable executable is retained when installing.
- **Local diagnostics:** No automatic crash or debug report uploads. Crash dumps and installer logs stay local.
- **Issue reports:** Open a draft in SteadfastPDF's GitHub repository without uploading logs, settings or documents.
- **Reduced data transmission:** Update checks send no additional client or system identification parameters.

### For Developers

The [offline translation catalog](translations/README.md) includes preserved upstream snapshots and separate SteadfastPDF overrides. Classic and NG can be built without an AppTranslator account, API key or translation download at build time.

### Windows SmartScreen

Unsigned Windows builds may trigger SmartScreen warnings. Release downloads can be verified against their published SHA-256 checksums.

### Documentation and Source

- [SteadfastPDF issues and feature requests](https://github.com/Alsweider/SteadfastPDF/issues)
- [SumatraPDF Website](https://www.sumatrapdfreader.org/free-pdf-reader)
- [SumatraPDF User Manual](https://www.sumatrapdfreader.org/manual)
- [SumatraPDF Developer Documentation](https://www.sumatrapdfreader.org/docs/Contribute-to-SumatraPDF)
- [Upstream Repository](https://github.com/sumatrapdfreader/sumatrapdf)

SteadfastPDF is licensed under the (A)GPLv3, with some code under the BSD license (see AUTHORS).
