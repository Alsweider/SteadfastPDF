# Session saving and recovery

**To resume a book tomorrow**, open **Settings → Advanced Settings**, search for `RestoreSession` and enable it. Leave the book open when closing the last reader window. A tab closed separately is no longer part of the open session.

## Choose a save interval

Search for `SaveSessionInterval`. The value is in minutes. The default is `5`. A value of `1` reduces the time between saves. A value of `0` stops periodic saves. The largest supported interval is `1440` minutes.

The reader records open documents and their reading positions. After an interruption, a return to the last successfully saved page is possible. Changes made since that save can be lost. **Save PDF edits separately** with [Save Annotations](Editing-annotations.md#save-the-edited-document).

## Recover unsaved PDF edits

Enable `AnnotationRecovery` in **Advanced Settings** before editing. It is off by default. Choose a nonzero `SaveSessionInterval`. At each interval the reader can store the changes to an open PDF in the `AnnotationRecovery` folder next to the active settings file. The original stays untouched. This does not replace saving your work. A crash before the first successful checkpoint, or after a later edit, can still lose changes.

After a crash, reopen the same PDF at the same path with the same settings profile. Click **Recover PDF edits as a separate copy** or find that command in the command palette. Inspect the new `Recovered-1.pdf` (or the next free number) in the recovery folder. Use **Save As** to keep it elsewhere. Existing copies are never overwritten.

- Only one tab or reader instance can hold the checkpoint for a path. Close other copies before recovering. A pending checkpoint blocks a fresh one. Recover it before editing again.
- The original must still match byte for byte. If it changed, keep the recovery folder and locate the matching original. A damaged or mismatched checkpoint is left in place.
- Recovery is limited to local, unencrypted PDFs up to 64 MiB with an incremental update up to 16 MiB. Some changes, including applied redactions, require an ordinary save. A warning means the latest edits may have no checkpoint.
- Recovery files can contain readable notes and other PDF changes. Saving or discarding edits normally removes the active checkpoint. Disabling recovery stops new checkpoints. It does not erase pending crash data or recovered PDFs. Remove unneeded copies separately.

## Protect the settings

`CreateSettingsBackup` is enabled by default. When saving settings, SteadfastPDF can retain the previous valid settings in `SumatraPDF-settings.txt.bak`. It checks for empty or structurally damaged input before replacing a usable backup. A protected copy can also appear with the suffix `.bak.recovery`.

Use **Open Advanced Settings File** to locate the active `SumatraPDF-settings.txt`. This historical filename also occurs in SteadfastPDF. The containing folder matters when several installations or portable copies exist.

## Recover after an interruption

1. If a recovery dialogue appears, compare the available copies before choosing one. A useful older copy may contain the missing tabs.
2. Check a few documents and page positions after restoration. If a file moved, open it from its new location.
3. If manual inspection is necessary, close the reader and copy the settings file and its backup siblings to a separate folder before changing anything.

The backups contain preferences and document references. Keep separate backups of the documents themselves.
