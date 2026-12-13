[![Build](https://github.com/Alsweider/SteadfastPDF/actions/workflows/build.yml/badge.svg?branch=steadfastpdf)](https://github.com/Alsweider/SteadfastPDF/actions/workflows/build.yml)

## SteadfastPDF Reader

SteadfastPDF is an independently maintained fork of SumatraPDF, a multi-format (PDF, EPUB, MOBI, CBZ, CBR, FB2, CHM, XPS, DjVu) reader for Windows under (A)GPLv3 license, with some code under BSD license (see AUTHORS).

Download: **[Latest release](https://github.com/Alsweider/SteadfastPDF/releases/latest)**

<img width=auto height="150" alt="steadfast" src="https://github.com/user-attachments/assets/6e1bdcda-ac3d-4596-a026-d612ff5c42e3" /> 

### Key Features

- **Configurable [periodic session saving](https://github.com/sumatrapdfreader/sumatrapdf/pull/6634):** Automatically saves the current session, including open documents and reading positions, at user-defined intervals. Enabled by default (every 5 minutes); set `SaveSessionInterval` in the advanced settings to change the interval or to `0` to disable it.
- **Crash resilience:** Helps preserve reading progress after an unexpected application termination by allowing the last saved session to be restored.
- **Automatic settings backups:** Keeps a `.bak` copy of the previous settings file before saving changes. Enabled by default; configurable through `CreateSettingsBackup`.
 
<img width="600" height=auto alt="2026-12-04 10_03_21-Advanced Settings" src="https://github.com/user-attachments/assets/cc41016e-1cda-449a-b652-93ad121099da" />

<img width="600" height=auto alt="2026-12-04 16_54_47-Advanced Settings" src="https://github.com/user-attachments/assets/0e27f6f8-dbfa-4972-be5a-5d1029903f89" />


### More Information

- [Original Website](https://www.sumatrapdfreader.org/free-pdf-reader)
- [Original Manual](https://www.sumatrapdfreader.org/manual)
- [Original Developer Documentation](https://www.sumatrapdfreader.org/docs/Contribute-to-SumatraPDF)
- [Upstream Repository](https://github.com/sumatrapdfreader/sumatrapdf)
