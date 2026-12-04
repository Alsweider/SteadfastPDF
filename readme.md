[![Build](https://github.com/Alsweider/SteadfastPDF/actions/workflows/build.yml/badge.svg?branch=steadfastpdf)](https://github.com/Alsweider/SteadfastPDF/actions/workflows/build.yml)

## SteadfastPDF Reader

SteadfastPDF is an independently maintained fork of SumatraPDF, a multi-format (PDF, EPUB, MOBI, CBZ, CBR, FB2, CHM, XPS, DjVu) reader for Windows under (A)GPLv3 license, with some code under BSD license (see AUTHORS).

Download: [Latest pre-release](https://github.com/Alsweider/SteadfastPDF/releases/latest)

### Key Features

- **Configurable [periodic session saving](https://github.com/sumatrapdfreader/sumatrapdf/pull/6634):** Automatically saves the current session, including open documents and reading positions, at user-defined intervals. Enabled by default (every 5 minutes); set `SaveSessionInterval` in the advanced settings to change the interval or to `0` to disable it.
- **Crash resilience:** Helps preserve reading progress after an unexpected application termination by allowing the last saved session to be restored.

### More Information

- [Original Website](https://www.sumatrapdfreader.org/free-pdf-reader)
- [Original Manual](https://www.sumatrapdfreader.org/manual)
- [Original Developer Documentation](https://www.sumatrapdfreader.org/docs/Contribute-to-SumatraPDF)
- [Upstream Repository](https://github.com/sumatrapdfreader/sumatrapdf)
