# Conversion and PDF output

Choose the command in the reader with `Ctrl + K`. Keep the original file and check the result before distributing it.

## Images and EPUB to PDF

Use **Make PDF From Images** for a set of scans. Check the order of the filenames before saving. For repeat jobs, see [images-to-pdf](CLI.md#images-to-pdf).

For an e-book, adjust the text size and margins first. Choose **Convert EPUB to PDF** and review the page breaks. The resulting PDF has fixed pages.

## PDF to images or text

To create a picture of each page, use **Convert to Images** or the [render command](CLI.md#render). To recover the pictures embedded in a PDF without the text around them, use [images](CLI.md#images). To keep only one detail, [save a selected rectangle](Search.md#save-a-page-region-as-an-image).

For text, use [text](CLI.md#text) or **Export as Markdown**. On a scan, try [OCR](Search.md#recognise-a-scanned-page) first.

## Page numbers and watermarks

Choose **Add Page Numbers To PDF** or **Add Watermark To PDF**. Test a copy with a short page range before applying the same layout to a long document. Check portrait and landscape pages. See the [number](CLI.md#number) and [watermark](CLI.md#watermark) commands for batch work.

## Flatten forms and annotations

Choose **Bake PDF File** to incorporate the visible appearance of form fields or annotations into page content. Keep a separate editable copy. Reopen the result and check filled fields and marks. To remove confidential content, use [redaction](Forms.md#redaction).

## File size and passwords

Try **Compress PDF** on a copy and compare the file sizes. A PDF containing compressed images may shrink very little. **Decompress PDF** is useful for inspection and can produce a larger file.

Use **Encrypt PDF** to protect a copy. Check that the copy opens with the intended password. See [encrypt](CLI.md#encrypt) and [decrypt](CLI.md#decrypt) for command-line options.
