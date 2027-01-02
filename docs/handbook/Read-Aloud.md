# Read Aloud

To hear one paragraph, select its text in the reader, press `Ctrl + K` and choose **Start Reading Selection**. To listen beyond that paragraph, clear the selection, scroll to the line where reading should begin and choose **Start Reading From Top**.

## Choose a starting point

| Command | Where reading starts |
| --- | --- |
| Toggle Read Aloud | Resumes a paused session. For a new session it reads the selected text, or starts at the top of the visible area if nothing is selected. |
| Start Reading From Top | At the first visible text. Press `Home` first to start at the beginning of the document. |
| Start Reading From Cursor Position | Right-click a word and choose this command from the Read Aloud submenu, where available. |
| Start Reading Selection | Reads just the selected text and stops at its end. |

## Pause, resume or stop

Choose **Pause Reading** to keep your place and **Continue Reading** to resume. **Toggle Read Aloud** alternates between these two actions during a session. Choose **Stop Reading** to end it before starting elsewhere.

To add a button for frequent use, open the command palette and choose **Read Aloud: Show In Toolbar**. If the toolbar itself is hidden, press `F8`.

## Voice, speed and highlighting

For text-to-speech (TTS), choose an installed voice from **Voice** in the Read Aloud menu. Try a slower speed for unfamiliar words. The reader marks the current sentence and word as it speaks.

In [Advanced settings](Settings.md), search for `ReadAloud`. An empty `ReadAloudVoiceId` selects the system default. `ReadAloudSpeed` is a multiplier from 0.5 to 3.5, with 1 for normal speed. To add the Read Aloud button, open **Customize toolbar** and move **Read Aloud** from the available buttons into the toolbar. Remove it there to hide it again. Existing toolbar selections are migrated automatically.

## Recorded EPUB narration

On Windows, an EPUB with synchronised audio can play the book's recording. Start without a selection. To use the system voice throughout, set `ReadAloudUseEpubNarration` to `false`. A text selection always uses the system voice.

## If nothing is spoken

Try selecting a single sentence. A scanned page may need [text recognition](Search.md#recognise-a-scanned-page). If copying text is prohibited, the reader may also be unable to speak it. Test another document and check the installed voices. On Linux, check that Speech Dispatcher is available.
