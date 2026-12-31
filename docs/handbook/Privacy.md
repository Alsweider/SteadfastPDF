# Offline mode and privacy

Open **Settings → Settings**, find **Advanced**, tick **Offline mode (after restart)** and restart the reader. To go back online, clear the same option and restart again. Other online preferences remain stored.

## What stays available

Local documents, the manual, its search, printing and installed fonts remain available subject to local permissions. Use **Additional fonts** to import supported fonts from disk when a download is unavailable. Interface translations ship with the application.

## What changes

The reader blocks its own network requests, update checks, external web links and online services. This setting does not control other programs, operating system services, network drives or printers. Close an already running external helper separately if needed.

For CAJ, KDH and NH documents, the optional conversion helper is downloaded only with consent and never downloaded in offline mode. Once installed, it is not automatically refreshed. The reader’s offline mode is not a network sandbox for the external helper.

## Search or translate the selection

Select text and open its context menu. A web search sends the selection to the chosen service. Google and DeepL translation require `EnableOnlineTranslation`. Document chat and AI translation require `EnableAI`. Both options start disabled and require an online reader.

## Saved credentials

Look for **Protect saved credentials** to manage access to stored secrets. This control is separate from the password on a PDF. Do not include passwords, API keys or personal file paths in a problem report.

## Unsaved notes on disk

[PDF edit recovery](Sessions.md#recover-unsaved-pdf-edits) is off by default. When enabled, it writes changes to the settings folder. These files can contain readable notes, selected text or images. The reader does not upload them. A portable drive or a synchronised profile can carry them to another computer. Offline mode does not stop that.

A normal save or discard removes the active checkpoint. After a crash, pending data remains available even if recovery is later switched off. Re-enable it to recover the edits. Recovered PDF copies remain until you remove them.

## Diagnostics

Open **Help → Local diagnostics**. Choose **Show Logs** for recent activity or **Show Crash Reports** after an unexpected exit. On Windows, **Show Installation Log** can help diagnose a failed installation.

Crash reports stay on the computer. On Windows, start with the readable text report beside the memory dump. The settings snapshot omits saved tabs, reading history and secret fields. Logs and memory dumps can still contain private paths, web addresses or document data. Review any excerpts before [reporting a problem](Troubleshooting.md#report-a-problem).

The separate **SumatraPDF manual on website** command opens the upstream website when permitted.
