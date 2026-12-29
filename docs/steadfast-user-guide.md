# SteadfastPDF user guide

This guide describes the desktop reader as of version 0.7.1, with particular attention to settings, recovery, privacy and features specific to SteadfastPDF. Menu names refer to the English interface; names differ when another interface language is selected. Classic and NG share many options, but some commands are platform- or edition-specific.

## Contents

- [Getting started](#getting-started)
- [Reading a document](#reading-a-document)
- [Reading sessions and settings](#reading-sessions-and-settings)
- [Scrolling and magnification](#scrolling-and-magnification)
- [Themes and document colours](#themes-and-document-colours)
- [Additional fonts](#additional-fonts)
- [Offline mode and online services](#offline-mode-and-online-services)
- [Saved passwords and access keys](#saved-passwords-and-access-keys)
- [SumatraPDF Web](#sumatrapdf-web)
- [Updates and installation](#updates-and-installation)
- [Troubleshooting and reporting problems](#troubleshooting-and-reporting-problems)

## Getting started

Choose the package for your operating system and processor from the [latest release](https://github.com/Alsweider/SteadfastPDF/releases/latest). Open **Assets** beneath the release description.

| Computer | Package |
| --- | --- |
| Windows x64, Classic interface | `SteadfastPDF-Classic-64.zip` |
| Windows x64, NG interface | `SteadfastPDF-NG-64.zip` |
| Linux x64, NG interface | `SteadfastPDF-NG-Linux-x64.tar.xz` |
| Intel Mac, NG interface | `SteadfastPDF-NG-macOS-x64.zip` |
| Apple Silicon Mac, NG interface | `SteadfastPDF-NG-macOS-arm64.zip` |

Classic uses the established Windows interface. NG uses a separate, cross-platform interface. Both Windows editions can read local documents and provide the features described in this guide unless stated otherwise. There is no account requirement for reading local files. There is currently no distributed browser edition.

Extract the archive before running the program. Windows packages can be used without installation. On Mac, use **Apple menu → About This Mac** if unsure which processor is installed. If a package is not yet available for a particular architecture, look for a matching download among the [previous releases](https://github.com/Alsweider/SteadfastPDF/releases).

To open a document, use **File → Open → Open…** or drag a local file into the reader. Choose **Settings → Change Language…** to set the interface language; no connection is needed to load interface translations.

The published v0.7.1 packages do not yet include a local general manual. **Help → Manual** and **Help → Keyboard Shortcuts** open the inherited online documentation if the local content is unavailable; this requires Internet access. The present guide can be saved as a local Markdown file for offline reference.

## Reading a document

### Open, navigate and find text

- Use **File → Open → Open…** for a local file. Multiple open documents can be kept in tabs; **File → New Window** creates a separate window. The appearance of the menu and toolbar can differ between Classic and NG.
- Use the mouse wheel or scroll bar to move through a document. **Go To → Next Page**, **Previous Page**, **First Page** and **Last Page** move to the respective pages. Enter a page number in the page field when available, or choose **Go To → Page…**.
- **Go To → Back** and **Forward** retrace navigation within a document, for example after following a chapter link. They are separate from next/previous page.
- Choose **Go To → Find…** or use the toolbar's search field to find a word or phrase. Enter the text and use the next and previous result controls. Searching requires searchable text; an image-only scan does not contain ordinary text. The OCR commands, when available, can help recognise such text.

### Choose a page layout and magnification

Under **View → Page Display**, choose **Single Page**, **Facing** or **Book View**. Single Page displays one page across the reading area; Facing displays pairs of pages; Book View separates the first page before displaying facing pages, as in a printed book. Toggle **Show Pages Continuously** to scroll across successive pages or groups rather than showing only one page or spread at a time.

The **Zoom** menu offers **Fit Page** for a complete page, **Fit Width** to use the available width, **Actual Size**, or **Custom Zoom…** to enter a particular magnification. Zooming changes the display, not the underlying document. **View → Rotate → Rotate Left** or **Rotate Right** turns the displayed page orientation. These viewing commands are distinct from modifying and saving the actual PDF.

### Document bookmarks and personal favourites

Open **View → Show → Bookmarks** to see a document's outline or table of contents when one is present. Select a chapter or heading to jump there. A document without an outline may have no bookmarks to display.

A personal favourite is a reference saved by the reader, independent of the document's own bookmarks. To remember a particular page, navigate there and choose **Favorites → Add to Favorites…**. Use **Favorites → Show Favorites** to revisit saved references; use **Remove from Favorites** to remove a reference, rather than deleting the document itself. The reader also remembers reading positions in its settings when the relevant session and per-document preferences are enabled. See [Reading sessions and settings](#reading-sessions-and-settings) for configuring and recovering them.

## Reading sessions and settings

SteadfastPDF periodically saves its reading session, including open documents and their positions. It does not duplicate the documents themselves.

### Change the automatic saving interval

1. Open **Settings → Advanced Settings…**.
2. Search for `SaveSessionInterval`.
3. Set the interval in minutes: the default is 5, and values from 0 to 1440 are supported. Set 0 to disable the periodic timer.
4. Choose **Save** in the editor.

Keep `RestoreSession = true` to reopen the tabs from the saved session. `RememberOpenedFiles` and `RememberStatePerDocument` control remembered files and individual reading state. The settings file is accessible through **Settings → Open Advanced Settings File**. Its technical field names remain English even when the interface is translated.

Periodic session saving is not the same as saving edits to a PDF. Save modified annotations and document contents using the appropriate document save command. A crash may lose changes made since the last successful session save, or unsaved document edits.

### Settings backups and recovery

`CreateSettingsBackup = true` (the default) keeps a backup of the preceding settings file. The settings file retains its compatible name `SumatraPDF-settings.txt`. In the active settings directory you may see:

| File | Purpose |
| --- | --- |
| `SumatraPDF-settings.txt` | Current settings and reading history |
| `SumatraPDF-settings.txt.bak` | Previous settings snapshot |
| `SumatraPDF-settings.txt.bak.recovery` | Protected recovery copy retained when usable older settings would otherwise be lost |

The reader writes new settings to a temporary file before replacing the current file. If the current settings are missing or structurally damaged, the last usable backup is protected before ordinary backup rotation can resume. It will report an unsuccessful save if necessary protection cannot be established. This reduces the risk of losing reading positions; it is not a guarantee against every type of corruption, hardware failure or complete disk loss.

If **Settings recovery** appears when starting the program:

- **Restore** closes the reader through its normal document-close process and replaces the current settings with the protected recovery copy. Start the program again afterwards. When recovery succeeds, any preceding current settings are retained as a backup if available.
- **Decide later** leaves the recovery copy available for another startup.
- **Discard recovery** requires a separate confirmation and removes the protected copy.

Close other copies of SteadfastPDF that use the same settings directory before restoring, including older versions. Do not delete the recovery copy merely because a new settings file exists. If recovery fails, the reader retains the recovery copy.

When more than one current reader instance uses the same profile, their settings writes are coordinated. Temporary contention is retried rather than normally blocking the interface. If saving still fails when quitting, the reader asks whether to quit. This coordination does not merge independently edited sessions. Keep independent backup copies of important data rather than treating the rolling backup as a history of all sessions.

## Scrolling and magnification

Open **Settings → Advanced Settings…** and search for the following settings. Save changes explicitly.

| Setting | Default | Meaning |
| --- | --- | --- |
| `SmoothScroll` | true | Smooth mouse-wheel and arrow-key scrolling. Disable for immediate movement or if animated scrolling is uncomfortable. |
| `ZoomIncrement` | 10 | Relative percentage by which an ordinary zoom step changes magnification. |
| `ZoomWheelIncrement` | 0 | Separate relative percentage for Ctrl+mouse-wheel zoom. At zero, the wheel uses 10% steps unless ordinary zoom increments are also disabled. |

For finer mouse-wheel zoom, try `ZoomWheelIncrement = 5` or `2.5`. For example, a 5% step from 100% produces 105%, then approximately 110.25%. To step through the existing list of magnifications (`ZoomLevels`) instead, set both increments to 0. Previously saved preferences are preserved during upgrades, so a profile may not have the defaults shown above.

## Themes and document colours

Choose a theme from **Settings → Theme**. In version 0.7.1 the list includes custom themes (if any), Steadfast themes and classic themes. The automatic system light/dark choice is separate.

- **Tannenwald** uses a muted fir-green reading surround (`#3c4941`) with coordinated controls and tabs.
- **Aleroth** uses a dark teal and aged-gold palette inspired by the dialogue windows of *Divine Divinity*.

To keep the document's own colours, select **Settings → Theme → Edit themes… → Document colors → Original colors**. The colours of the area around the pages, menus and controls can be changed without recolouring the pages. Changing the document colour setting is separate and can alter the presentation of text and images.

### Create a personal theme

1. Open **Settings → Theme → Edit themes…**.
2. Choose **New…** to create a theme from the standard Light palette. Alternatively, select a theme and choose **Duplicate** to use its colours as a starting point.
3. Give the new theme a unique name. Select a colour field such as **Area around pages**, then change its colour. **Automatic** is available for fields that can inherit a colour.
4. Leave **Preview** selected to see the effect before saving. There are 18 editable colour fields, plus the option to colour controls.
5. Choose **Apply** to save while keeping the editor open, or **OK** to save and close it. **Cancel** discards changes made since the last application of changes.

Use **Rename…** to rename a custom theme. **Reset colors** resets its colours without removing the custom theme or its name. **Delete theme** requires confirmation. Built-in palettes remain intact; duplicate one to make a variation. A personal theme whose name matches a newly introduced built-in theme takes precedence until the personal theme is renamed or removed.

## Additional fonts

The reader uses fonts embedded in documents, bundled fallback fonts and suitable installed fonts. It does not automatically download missing document fonts. Most required fallback fonts are already included in the desktop packages.

The large Source Han Serif collection is optional. It can improve the appearance of documents using Chinese, Japanese or Korean characters for which a suitable font is not available locally.

Open **Settings → Additional fonts…**:

- **Source Han Serif: Download…** obtains the supported font file from the SteadfastPDF repository after a confirmation showing the source and download size (approximately 25 MB).
- **Source Han Serif: Install from local file…** imports the exact supported font collection from a local `.ttc` file. No Internet connection is required. This is not a general-purpose font installer; other font files are rejected.

For installation on an offline computer, obtain [SourceHanSerif-Regular.ttc](https://raw.githubusercontent.com/Alsweider/SteadfastPDF/afb819a0ce4c9e55bd4793445bfc9957f1b67545/ext/mupdf/resources/fonts/han/SourceHanSerif-Regular.ttc) on another computer and transfer the file locally. Its expected SHA-256 is `726980979562d058e54c0de8feed0fef24b97262161d6fe9a48ed9beed5da887`. The downloaded or imported file must match that checksum. Restart the reader afterwards to refresh existing font choices. A document whose fonts are already embedded does not need this additional collection.

## Offline mode and online services

Local reading, session saving, settings, themes, and interface translations do not require online services.

### Work without the reader's Internet access

1. Open **Settings → Settings…**.
2. Under **Advanced**, tick **Offline mode (after restart)**.
3. Confirm with **OK**, close the reader and restart it.

This blocks the reader's own network requests and browser-link launches, overriding the individual online settings. Automatic and manual in-program update checks, downloading the optional font, AI and online translation actions, and the Web integration are unavailable in this mode. Existing preferences are preserved. To use them again, clear the checkbox and restart.

Offline mode is an application policy rather than an operating-system firewall. It is not a promise that every external helper, installed browser runtime or the operating system itself has no network access. Local documents should still be treated as potentially untrusted. For a strict computer-wide network prohibition, use operating-system controls or disconnect the network.

### Enable AI features and online translation

Both are disabled by default, independently of one another.

- For AI, open **Settings → Settings… → Advanced**, enable **Enable AI features**, then confirm. Open a document and choose a configured provider under **View → AI Chat**. A provider may require installation of its own tool, an account or credentials. AI selection translation is also controlled by this setting.
- For Google or DeepL translation, enable **Allow online translation (Google and DeepL)** in the same section. Select text in a document and choose the desired provider under **Selection → Translate With** (or the selection context menu).

Enabling the option does not make a provider local. A chosen service may receive selected text, prompts or document content according to the particular operation and provider configuration. Review its settings and do not send confidential material unless you intend to share it. Disabling AI or online translation stops new permitted requests of that kind; data already transmitted cannot be retrieved by the reader. Offline mode takes precedence.

Ordinary home-page tips can be enabled using `ShowTips = true` in Advanced Settings; they are off by default. AI and translation tips appear only when their relevant features are permitted. Promotional content is not included.

### Local HTML, CHM and Markdown

Local HTML and CHM documents cannot execute their own scripts. Automatic loading of remote resources in these formats and local Markdown is blocked; local text, images and styles remain available under the reader's document policies. Some interactive documents may therefore behave differently. There is currently no general or per-document switch to re-enable their scripts. This policy limits unwanted connections; it is not a complete security boundary against malicious documents.

## Saved passwords and access keys

When a PDF password or access key is remembered, supported desktop builds use the operating system's protection facilities:

| System | Storage |
| --- | --- |
| Windows | DPAPI protection for the current Windows user |
| macOS | The user's local Keychain |
| Linux | The Secret Service credential store (if available) |

New credentials are not saved as plaintext if secure storage is unavailable. The reader can report that a credential is usable for the current session only. On Windows, existing credentials are normally migrated automatically. If the reader reports unprotected legacy credentials, especially on macOS and Linux, use **Settings → Protect saved credentials…** and follow the operating-system prompts. If migration fails, heed the warning; previously stored unprotected values may still be present. Older external backups are not automatically cleaned.

A locked credential store is not silently unlocked during background document restoration. If a remembered PDF cannot be opened, unlock the operating-system store yourself or enter the document password again when prompted.

This protection is intended to keep credentials out of readable settings files and accidental copies. It does not protect against malware already running as the same user or someone controlling an unlocked computer. The rest of the settings file, including document history, is not encrypted by this mechanism.

Portable use does not mean that credentials travel with the executable. Moving a profile to a different machine or operating-system account may require entering the passwords and access keys again. A separate portable master-password vault is not included.

For further technical details and limitations, see [local credential protection](credential-storage-design.md).

## SumatraPDF Web

This optional integration connects to the service provided by the SumatraPDF developer; it is not operated by SteadfastPDF. A local reading session does not require an account or key.

1. Choose **File → Link SumatraPDF Web…**.
2. If you have an account, use **Log in…** as needed and paste the service's API key in the dialogue. Treat it as a password. If a key has already been saved, leave the field empty to use it.
3. Select **Connect** to permit access for the current reader session. Having a stored key does not by itself permit automatic requests after restarting.
4. Use the file list and explicit upload or open commands as needed. Saving a local copy does not automatically upload its edits to the service.

**Forget key** removes the locally remembered key, including managed backup copies; it does not revoke the key at the service. Revoke a suspected compromised key with its provider. If the service rejects the key or denies access, check the account and service availability; this does not prevent reading local files. Offline mode overrides the connection.

## Updates and installation

By default the reader checks for available updates. To change this preference, open **Settings → Settings…** and change **Automatically check for updates**. A manual check is available under **Help → Check for Updates** when online. Supported in-app package downloads are checked against the published SHA-256 checksum. Release packages can also be downloaded manually from the project's releases page. The program does not need an account to find updates.

On Windows, if running the portable reader, **Settings → Install…** offers installation when supported. **Settings → Update Existing Installation…** updates a detected existing installation from the portable copy. These are separate operations; do not choose a different installation directory merely to update an existing copy. Read the installer prompts and keep a backup of important settings.

If Windows reports that the executable is in use, close the reader and other applications that might be accessing it, then retry. When the installer identifies the Windows thumbnail helper as the holder of the file, it may offer to close that specific helper and retry. Windows starts the helper again when needed. Other locks must be dealt with normally; the installer does not indiscriminately terminate processes.

Windows may display a SmartScreen warning for unsigned builds. Obtain the package from the official release page and compare its SHA-256 checksum with the one published there. A matching checksum establishes that the downloaded file matches the published asset, not that every possible security risk has been eliminated.

## Troubleshooting and reporting problems

- If tabs or reading positions are missing, check the active settings profile and whether session restoration is enabled. Preserve any recovery copy before making further changes.
- If an online command is missing, check the relevant preference and whether Offline mode is active. Restart after changing Offline mode.
- If a remembered password cannot be used after moving a portable profile, enter it again under the new operating-system account.
- If text appears incorrectly, check whether fonts are embedded and whether suitable local font substitutes or the optional Source Han Serif collection are available.

Crash dumps and installer logs stay local; the reader does not automatically upload crash or diagnostic reports. **Help → Report Bug** and **Help → Request Feature** open issue-reporting facilities for SteadfastPDF. Review the report before posting; the reader does not attach your logs, settings or documents automatically. Include the program version (see **Help → About…**), edition, operating system, steps to reproduce the problem and the exact error text where possible. Do not attach confidential documents, access keys or an unreviewed settings file.

The [network inventory](steadfast-network-inventory.md) records the technical scope and remaining limits of the network safeguards. The [release history](https://github.com/Alsweider/SteadfastPDF/releases) gives version-specific changes and verification details.
