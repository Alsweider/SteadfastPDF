# Session saving and recovery

**To resume a book tomorrow**, open **Settings → Advanced Settings**, search for `RestoreSession` and enable it. Leave the book open when closing the last reader window. A tab closed separately is no longer part of the open session.

## Choose a save interval

Search for `SaveSessionInterval`. The value is in minutes. The default is `5`. A value of `1` reduces the time between saves. A value of `0` stops periodic saves. The largest supported interval is `1440` minutes.

The reader records open documents and their reading positions. After an interruption, a return to the last successfully saved page is possible. Changes made since that save can be lost. **Save PDF edits separately** with [Save Annotations](Editing-annotations.md#save-the-edited-document).

## Protect the settings

`CreateSettingsBackup` is enabled by default. When saving settings, SteadfastPDF can retain the previous valid settings in `SumatraPDF-settings.txt.bak`. It checks for empty or structurally damaged input before replacing a usable backup. A protected copy can also appear with the suffix `.bak.recovery`.

Use **Open Advanced Settings File** to locate the active `SumatraPDF-settings.txt`. This historical filename also occurs in SteadfastPDF. The containing folder matters when several installations or portable copies exist.

## Recover after an interruption

1. If a recovery dialogue appears, compare the available copies before choosing one. A useful older copy may contain the missing tabs.
2. Check a few documents and page positions after restoration. If a file moved, open it from its new location.
3. If manual inspection is necessary, close the reader and copy the settings file and its backup siblings to a separate folder before changing anything.

The backups contain preferences and document references. Keep separate backups of the documents themselves.
