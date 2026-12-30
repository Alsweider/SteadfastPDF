# Run a PDF script

Open a PDF, then choose **Run PDF Script** from the command palette. Select an example or enter a script. Check the input, output and any extra arguments before running it.

## Test the script engine

```js
print("SteadfastPDF");
```

Run the example and look for the word **SteadfastPDF** in the output. It does not write a PDF. If no output appears, check the reported error before trying a script that changes files.

## Supply arguments

An example can declare a label with `// Info:` and input fields with `// Arg:` comments. The dialogue expands the chosen values before starting the script. Use a fresh output filename for any operation that writes a document. Inspect the result in a new tab before replacing the original.

Scripts can read and write files. Review their contents and use copies of valuable documents.

## Count pages in the open PDF

Choose the bundled page counter. The complete script is shown below. The result should match the total in the reader, even if the printed page labels use Roman numerals.

```js
// Info: Print the page count of a PDF.
// Arg: <INPUT> : PDF document
var document = Document.openDocument(scriptArgs[0]);
print(document.countPages());
```

The command runs in a child process. The result of `print` appears in the dialogue. If the file cannot be opened, verify the input path and save pending document changes before running the script again.

## Set argument defaults

Each `// Arg:` line adds a field in order, starting at `scriptArgs[0]`. Separate the default and label with a space, a colon and a space. This example only prints the proposed names.

```js
// Info: Check proposed paths
// Arg: <INPUT> : Source
// Arg: <OUTPUT> : Destination
// Arg: <DIR>/<BASE>-notes.txt : Notes
print(scriptArgs[0]);
print(scriptArgs[1]);
print(scriptArgs[2]);
```

For `Book.pdf` the first available output suggestion is `Book.1.pdf`, followed by `Book.2.pdf` if the former exists. `<DIR>` is the input directory and `<BASE>` is the filename without its extension. Argument defaults can be edited before execution. The script must explicitly write any output file.

## Use the document object

The script engine uses MuJS. Use `var` declarations and ordinary functions. The embedded engine supplies document objects directly. To inspect the first page, first check that the document has pages. The script page index starts at zero.

```js
// Arg: <INPUT> : Source
var doc = Document.openDocument(scriptArgs[0]);
if (doc.countPages() > 0) {
    var page = doc.loadPage(0);
    print(page.getBounds());
}
```

See the [JavaScript method index](ScriptMethods.md) for the available object names and methods.
