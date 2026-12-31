# Troubleshooting

## The wrong page opens

Check the pathname in **Properties**. A copy in a downloads directory has its own reading history. Check `RestoreSession` and `SaveSessionInterval`, then test with a permanent, writable profile. See [session recovery](Sessions.md).

## My annotations are missing after a crash

If [PDF edit recovery](Sessions.md#recover-unsaved-pdf-edits) was enabled, reopen the unchanged original at the same path with the same settings profile. Close other instances using that file. If a recovered copy already exists, check the `AnnotationRecovery` folder next to the settings file. A settings backup alone cannot restore PDF edits.

## Text looks wrong or cannot be found

Check the same passage at a higher zoom. If text is selectable but characters are missing, try **Additional fonts**. If the page is a scan, try [OCR](Search.md#recognise-a-scanned-page). For unexpected page colours, check the global **Document colors...** choice and the selected theme’s page palette. See [reading colours](Appearance.md#reading-colours-across-themes).

## A command is missing

Open the relevant document first. Select text or a page area when required. Check the [command index](Commands.md) for its English label. A system policy, offline mode, a missing helper or a platform difference can limit availability.

## The manual appears as plain text

The embedded web view could not be used. The text window contains the same chapters and reference lists. On Windows check whether the WebView2 runtime is available. The **SumatraPDF manual on website** menu item is a separate online resource for the upstream program.

## Report a problem

Record the edition, version and operating system. Describe the shortest sequence of actions that reproduces the problem, what happened and what was expected. Try a second, non-confidential file before deciding whether the issue is document-specific. Use the SteadfastPDF issue tracker when online.
