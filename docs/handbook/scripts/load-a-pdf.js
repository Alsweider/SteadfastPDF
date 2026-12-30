// Info: Print the page count of a PDF.
// Arg: <INPUT> : PDF document
var document = Document.openDocument(scriptArgs[0]);
print(document.countPages());
