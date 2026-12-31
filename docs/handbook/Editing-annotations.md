# Annotations

Select a passage in a PDF and press `A` to highlight it or `U` to underline it. Click a mark to edit it. Use **Edit Annotation Text** to add a comment where supported. With the mark selected, `Ctrl + Delete` removes it.

## Save the edited document

- To keep the original, choose **Save Annotations to a new PDF** and give the copy a distinct name.
- To update the open PDF, press `Ctrl + Shift + S`. Check the path first when several copies are open.

Reopen the saved file to verify the result. For a read-only document, save to a writable folder.

**Session saving alone does not protect unsaved annotations.** Enable [PDF edit recovery](Sessions.md#recover-unsaved-pdf-edits) before editing if you want a separate local checkpoint. After a crash, reopen the unchanged original to recover the edits as a new PDF.

## Search syntax

In the annotation list, type a word to filter the comments. Use these expressions to narrow the results.

| Filter | Result |
| --- | --- |
| `:a=Reviewer1` | Marks by Reviewer1 |
| `:a!=Reviewer1` | Marks by other authors |
| `:t=Highlight` | Highlights only |
| `:c+` | Marks with comment text |
| `:c-` | Marks without comment text |
| `:a=Reviewer1 :c+ budget` | Reviewer1's comments containing budget |

Clear the filter to see every mark again. If marks seem to have vanished from the page, check **Show Annotations** before editing the file.

## Insert an image from the clipboard

Copy an image, return to the PDF and select **Paste Image From Clipboard**. Position the image and save the annotations to a new file. An image laid over text does not remove that text. See [redaction](Forms.md#redaction).
