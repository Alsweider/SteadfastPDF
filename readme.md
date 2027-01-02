[![Build](https://github.com/Alsweider/SteadfastPDF/actions/workflows/build.yml/badge.svg?branch=steadfastpdf)](https://github.com/Alsweider/SteadfastPDF/actions/workflows/build.yml)

# SteadfastPDF Reader

<img align="right" width="100" alt="SteadfastPDF" src="https://github.com/user-attachments/assets/6e1bdcda-ac3d-4596-a026-d612ff5c42e3" />

SteadfastPDF is a PDF and e-book reader that saves the list of open documents and their reading positions at configurable intervals (five minutes by default). It is an independently maintained fork of SumatraPDF, with no advertising or automatic crash-report uploads. A protected settings backup helps restore the previous session if the settings file is damaged.

**Download:** [Latest release](https://github.com/Alsweider/SteadfastPDF/releases/latest)

<br clear="right" />

<details>
<summary>Which file should I download?</summary>

Open the [latest release](https://github.com/Alsweider/SteadfastPDF/releases/latest) and look under **Assets**. If you already use SteadfastPDF on Windows, choose the same edition or use **Help → Check for Updates** while online.

| Computer | File to look for |
| --- | --- |
| Windows 64-bit, Classic edition | `SteadfastPDF-Classic-64.zip` |
| Windows 64-bit, NG edition | `SteadfastPDF-NG-64.zip` |
| Linux, 64-bit Intel or AMD | `SteadfastPDF-NG-Linux-x64.tar.xz` |
| Mac with Apple silicon (M-series) | `SteadfastPDF-NG-macOS-arm64.zip` |
| Mac with an Intel processor | `SteadfastPDF-NG-macOS-x64.zip` |

On a Mac, open **Apple menu → About This Mac** to check which processor you have. Some releases include only one Mac build. If the file for your Mac is missing, check [earlier releases](https://github.com/Alsweider/SteadfastPDF/releases) for a matching download.

</details>

![SteadfastPDF Classic displaying The Mysterious Island by Jules Verne](docs/steadfastpdf-screenshot.png)

*EPUB: [The Mysterious Island by Jules Verne](https://www.gutenberg.org/ebooks/8993).*

### Key Features

- **[Automatic session saving](https://github.com/sumatrapdfreader/sumatrapdf/pull/6634):** Saves open documents and reading positions every five minutes by default, helping restore the session after a crash. Configurable via `SaveSessionInterval` (`0` disables it). [Implementation](https://github.com/Alsweider/SteadfastPDF/commit/53e047e7df4583ec6f0c4807e0d668250047afa8).
- **[Protected settings backups](https://github.com/Alsweider/SteadfastPDF/pull/62):** Automatically keeps a backup of the previous settings file. Empty or structurally incomplete settings cannot overwrite an intact backup. Configurable via `CreateSettingsBackup`.
- **[Settings recovery](https://github.com/Alsweider/SteadfastPDF/pull/63):** A recovery dialogue offers to restore saved settings and reading positions without manually renaming files.
- **[Atomic settings saving](https://github.com/Alsweider/SteadfastPDF/blob/v0.4.0/src/base/File.cpp#L1804-L1846):** Writes to a temporary file before replacing the original, reducing the risk of data loss if saving is interrupted. [Test results](https://github.com/Alsweider/SteadfastPDF/actions/runs/51265214981).
- **[No promotional content](https://github.com/Alsweider/SteadfastPDF/commit/80300751e4):** Removes built-in and server-supplied homepage promotions. Tips are disabled by default.
- **[Finer zoom control](https://github.com/Alsweider/SteadfastPDF/pull/60):** 10% relative steps by default, with independently configurable mouse-wheel zoom. Set `ZoomIncrement` to `0` to use the original zoom levels.
- **Interface languages work offline.** The menus and dialogues include translations for all 72 supported non-English language variants. [Translation corrections](https://github.com/Alsweider/SteadfastPDF/pull/74) improve the language and script used in the interface.
- **[Offline mode](https://github.com/Alsweider/SteadfastPDF/pull/97)** stops the reader’s own internet access after a restart. In **Settings → Settings…**, find **Advanced**, tick **Offline mode (after restart)** and restart the reader.
- **[Optional online services](https://github.com/Alsweider/SteadfastPDF/pull/91)** are controlled separately. AI features and online translation of selected text with Google or DeepL are off by default.

<details>
<summary>Advanced settings examples</summary>

<img width="600" height="auto" alt="Advanced Settings: session saving and backup" src="https://github.com/user-attachments/assets/cc41016e-1cda-449a-b652-93ad121099da" />

<img width="600" height="auto" alt="Advanced Settings" src="https://github.com/user-attachments/assets/0e27f6f8-dbfa-4972-be5a-5d1029903f89" />

</details>

### Updates and Privacy

- **[GitHub-based updates](https://github.com/Alsweider/SteadfastPDF/pull/23):** Automatic and manual checks with separate stable and pre-release channels. SHA-256 verification for supported in-app package downloads.
- **[Windows upgrades](https://github.com/Alsweider/SteadfastPDF/pull/25):** Update an existing installation directly from the extracted portable copy, preserving its settings and location. The portable executable is retained when installing.
- **[Local diagnostics](https://github.com/Alsweider/SteadfastPDF/commit/b41bd9882243308dfff015a4f560b37a1d6facc2):** No automatic crash or debug report uploads. Crash dumps and installer logs stay local.
- **[Issue reports](https://github.com/Alsweider/SteadfastPDF/pull/22):** Open a draft in SteadfastPDF's GitHub repository without uploading logs, settings or documents.
- **[Reduced data transmission](https://github.com/Alsweider/SteadfastPDF/commit/042a07f8c4dc2dfd035045257454d674df0e85e2):** Update checks send no additional client or system identification parameters.

### Offline translation catalogue

The [offline translation catalogue](translations/README.md) includes preserved upstream snapshots and separate SteadfastPDF overrides. Developers can modify or extend the catalogue and build Classic and NG without an AppTranslator account, API key or translation download at build time.

### Windows SmartScreen

Unsigned Windows builds may trigger SmartScreen warnings. Release downloads can be verified against their published SHA-256 checksums.

### Documentation and Source

[Build the desktop reader and manual from a source archive](docs/build-from-archive.md) without a Git checkout.

Press **F1** for the [SteadfastPDF manual](docs/handbook/SteadfastPDF.md) on desktop. The built-in edition includes offline search and generated command and settings indexes.

- [SteadfastPDF issues and feature requests](https://github.com/Alsweider/SteadfastPDF/issues)
- [SumatraPDF Website](https://www.sumatrapdfreader.org/free-pdf-reader)
- [SumatraPDF User Manual](https://www.sumatrapdfreader.org/manual)
- [SumatraPDF Developer Documentation](https://www.sumatrapdfreader.org/docs/Contribute-to-SumatraPDF)
- [Upstream Repository](https://github.com/sumatrapdfreader/sumatrapdf)

SteadfastPDF is licensed under the (A)GPLv3, with some code under the BSD license (see AUTHORS).
