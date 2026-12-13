[![Build](https://github.com/Alsweider/SteadfastPDF/actions/workflows/build.yml/badge.svg?branch=steadfastpdf)](https://github.com/Alsweider/SteadfastPDF/actions/workflows/build.yml)

# SteadfastPDF Reader

SteadfastPDF is an independently maintained fork of SumatraPDF, focused on improving reliability, preserving user sessions, protecting settings, and giving users greater control over the application.

It adds periodic session saving and automatic settings backups, removes promotional content, and provides its own GitHub-based update mechanism.

SteadfastPDF is licensed under the (A)GPLv3, with some code under the BSD license (see AUTHORS).

**Download:** [Latest release](https://github.com/Alsweider/SteadfastPDF/releases/latest)

<img width=auto height="150" alt="SteadfastPDF" src="https://github.com/user-attachments/assets/6e1bdcda-ac3d-4596-a026-d612ff5c42e3" />

### Windows SmartScreen notice

SteadfastPDF is currently distributed without a code-signing certificate. Windows Defender SmartScreen may therefore show a warning when launching the application. This is a standard precaution for unsigned applications and does not necessarily indicate a security issue.

Release packages can be verified using the SHA-256 checksums provided alongside the download files.

### Key Features

- **[Configurable periodic session saving](https://github.com/sumatrapdfreader/sumatrapdf/pull/6634):** Automatically saves the current session, including open documents and reading positions, at user-defined intervals. Enabled by default every 5 minutes. Configure `SaveSessionInterval` in Advanced Settings, or set it to `0` to disable periodic saving.
- **Crash resilience:** Helps preserve reading progress after an unexpected application termination by allowing the last saved session to be restored.
- **Automatic settings backups:** Creates a `.bak` backup of the previous settings file before saving changes. Enabled by default and configurable through `CreateSettingsBackup`.
- **[Removal of promotional content](https://github.com/Alsweider/SteadfastPDF/commit/80300751e4):** Removes built-in and server-supplied promotional content from the home page.
- **Tips disabled by default:** Home page tips are no longer displayed automatically. They can be re-enabled by setting `ShowTips` to `true`.

<img width="600" height="auto" alt="2026-12-04 10_03_21-Advanced Settings" src="https://github.com/user-attachments/assets/cc41016e-1cda-449a-b652-93ad121099da" />

<img width="600" height="auto" alt="2026-12-04 16_54_47-Advanced Settings" src="https://github.com/user-attachments/assets/0e27f6f8-dbfa-4972-be5a-5d1029903f89" />

### Updates and Privacy

- **GitHub-based updates:** Checks for new SteadfastPDF releases directly through GitHub.
- **Separate release channels:** Stable installations receive stable releases, while pre-release installations can also receive pre-releases.
- **SHA-256 verification:** Supports verification of downloaded release packages using SHA-256 checksums.
- **No automatic remote crash uploads:** Crash reports are not automatically uploaded to a remote service.
- **Reduced update request data:** Update checks do not transmit additional client or system identification parameters.

### Documentation and Source

- [SumatraPDF Website](https://www.sumatrapdfreader.org/free-pdf-reader)
- [User Manual](https://www.sumatrapdfreader.org/manual)
- [Developer Documentation](https://www.sumatrapdfreader.org/docs/Contribute-to-SumatraPDF)
- [Upstream Repository](https://github.com/sumatrapdfreader/sumatrapdf)
