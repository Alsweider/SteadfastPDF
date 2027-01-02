# Documents and tabs

Press `Ctrl + O` to select a file, or drag a document onto the reader. A PDF usually has fixed pages. A reflowable book such as an EPUB may show a different amount of text on each page after a font or layout change. Comic archives such as CBZ contain page images.

## Choose the right view

- PDF, XPS and DjVu preserve a fixed page. Try fitting the width for small print.
- EPUB, MOBI and FB2 are book formats. Adjust e-book settings if the text is too small.
- For comic archives try facing pages. For illustrated technical PDFs use **Toggle Layers** to inspect optional layers where available.
- CHM help files can have their own contents and navigation. An archive of scanned pages may require [OCR](Search.md).
- On supported Windows systems, CAJ, KDH and NH documents require an optional external conversion helper. The reader asks before downloading a missing helper from SumatraPDF’s download service. An installed helper works locally without automatic update checks. See [offline mode and privacy](Privacy.md).

## Engineering drawings and OFD documents

For a technical PDF with faint lines, use **Toggle Engineering Drawing Enhancement**. In [Advanced settings](Settings.md), set `EngineeringDrawingEnhance` to `auto` for detected CAD drawings, `on` to apply the enhancement generally or `off` to disable it. Compare the same detail at two zoom levels.

Open an OFD document with `Ctrl + O`. Use **Show Signatures** to inspect signature information where available. A seal drawn on a page alone does not confirm the result of a signature check.

## Work with several files

To keep a document easy to find on Home, hover over its thumbnail and click the pin. A pinned document retains a visible badge and stays ahead of ordinary recent documents. Click the badge again to unpin it. The list view also has a pin control. Clicking the pin does not open the document.

Use `Ctrl + Tab` to switch between tabs, or `Ctrl + Page Down` and `Ctrl + Page Up` to move to a neighbouring tab. `Ctrl + W` closes a tab. `Ctrl + Shift + T` reopens a recently closed document when its history is available.

To work with several tabs together, hold `Ctrl` (`Command` on macOS) and click another document tab, or `Shift` and click to select a range from the active tab. Drag a selected tab to reorder or move the selection together. `Ctrl + W` closes the selected documents, with the usual prompts for unsaved work. Click a single tab without dragging or holding a modifier to clear the selection.

To place document tabs in a scrollable column beside the document, choose **Vertical Tabs** from the tab context menu. Drag the divider to resize it, or use the mouse wheel to scroll the column. Choose the same command again to return to horizontal tabs. The layout and column width are saved in `VerticalTabs` and `VerticalTabsWidth`; the default remains horizontal. Hover over a wide inactive tab to close it without switching documents. Narrow inactive tabs hide their close button to avoid accidental closes; `TabAlwaysShowCloseOnHover = true` enables it at any width. Set `TabActiveIndicator = true` in advanced settings for an optional thin line on the active tab.

Hover over a document tab to see its full path. The path tooltip stays outside the tab strip. Use `Ctrl + N` for a separate window. In advanced settings, `UseTabs` controls the layout inside a window. `ReuseInstance` controls whether an existing reader process handles a new request to open a file.

### Find and name open tabs

Open the command palette with `Ctrl + K` and type `@@` for a thumbnail overview of the current window's document tabs. Filter by tab name or number, then select a preview to switch to that exact tab. You can also add **Open Tabs Overview** through **Customize Toolbar** or use its button on Home while documents are open. Unloaded session tabs are not reopened just to make a preview.

Right-click a document tab and choose **Rename Tab...** to give it a label of your own. Leave the name blank to reset it. Two tabs displaying the same file can have different names; renaming does not change the document or its metadata. The restored session stores each label with its tab when session restoration is enabled. Saved named tab groups still record their file paths, not these individual labels.

Set `UseDocumentTitle = true` in [advanced settings](Settings.md) to use the document's own title if available, unless you have provided a custom name. By default, file names remain the tab labels.

## Inspect a document

Press `Ctrl + D` for properties. Check the file path before editing two copies with the same name. Use `Ctrl + S` for **Save As**. To save PDF comments, use the dedicated [annotation commands](Editing-annotations.md).

If another program replaces the file, save any edits first and use `R` to reload. For a temporary attachment, save a permanent copy before relying on [session restoration](Sessions.md).

## Thumbnails, layers and page info

Press `Ctrl + K` and choose **Toggle Thumbnails**. Select a miniature page to jump to it. When page numbers are hidden, **Toggle Page Info** shows the current position. Use **Toggle Layers** in a PDF with optional content to inspect the available layers. A scanned drawing can be a single image with no separate layers.

## E-books, comics and manga

For a reflowable book, open **Change eBook Settings**. Try a larger font before increasing zoom. The advanced settings `EBookUI.FontSize`, `EBookUI.LineSpacing` and `EBookUI.Margin` control type size, line spacing and margins. A change can move a passage to a different page.

For a comic, try [facing pages](Scrolling-and-zooming.md#read-facing-pages). Enable **Toggle Manga Mode** for a book read from right to left. Use **Toggle Facing: Step One Page** to advance one page at a time in facing view.

## Attachments and temporary files

Right-click an embedded file and choose **Save Attachment** to keep a separate copy. If the reader opened a temporary file from another application, choose **Copy Temporary File to Permanent Folder** while the document is still available. Check the saved path in **Properties** before closing the original. Reopen the permanent copy to continue reading.
