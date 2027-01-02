# Search, OCR and selection

Press `Ctrl + F`, enter a distinctive word and press Enter. `F3` advances to the next occurrence and `Shift + F3` goes back. To find another occurrence of selected text, press `Ctrl + F3`.

## Search within one document

Use the buttons in the Find bar to match case, match whole words or enable **Use Wildcards** in fixed-page documents. With wildcards enabled, `?` matches one character and `*` matches a sequence of characters within a word; prefix either with a backslash to find it literally. Wildcards are off by default.

Choose **Open in a window** to show the floating results list, or **Dock to sidebar** to place results beside the document. Use **Open in a window** from the sidebar to return to a separate window. Enter a page range in the results window to limit the search. Each open tab remembers its own search, current match and layout while the program is running, including when moved to another window. The last layout choice is the default for new searches.

Search history is held in memory only. By default recent searches are shared between tabs; set `FindHistoryPerTab = true` in [advanced settings](Settings.md) for a separate list of recent searches in each tab. Search terms are not written to the settings file.

## Search several saved PDFs

Press `Ctrl + Shift + F` or choose **Find in Files...**. Enter the text, choose a local folder (optionally include subfolders) or select **Open tabs only**, then press **Search**. Enable **Regular expression** only if you want to use a pattern instead of ordinary text. Results are grouped by file; click a result to go to its page and match. Select **Stop** to interrupt the search.

The search examines saved PDF contents locally, not unsaved editing work. It skips encrypted PDFs, documents that disallow text copying, inaccessible files, known network drives and cloud placeholders. In a recursive Windows search it does not follow directory junctions or other reparse directories. It does not send search terms or excerpts to an online service. A scanned PDF without searchable text may need OCR first.

## Recognise a scanned page

Try to select a word. If the entire page is an image, ordinary search may have no text to work with.

1. Open the command palette and choose **Choose OCR Language**. Match the language of the printed page.
2. Run **Recognize Text on This Page**. For several pages, use **Recognize Text on Pages**. If a component is missing, consult **OCR Language Setup**.
3. Inspect **View OCR Results**. Check names and numbers against the scan. Use **Redo OCR on This Page** after correcting a language choice.

For a longer scan, try **Search Scanned Pages**. To keep the recognised text in a new file, choose **Save as Searchable PDF** where available. Reopen the copy and search for a word on a later page.

## Copy text

Drag across a passage and press `Ctrl + C`. For keyboard selection, try `F7`. To export a longer passage, look for **Extract Text From Document**. Text order can differ from the printed order in multi-column layouts.

## Save a page region as an image

Hold `Ctrl` and drag a rectangle around the desired region. Adjust its boundaries, then choose **Save As Image** for the selection. To print it directly, use **Print Selection**.
