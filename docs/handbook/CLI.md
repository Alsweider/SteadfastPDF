# Command-line reference

Use the executable for the installed edition. The examples below use the Windows name. Put each filename containing spaces in double quotes. These commands run without opening the reader window.

## Common options

Run `SteadfastPDF.exe cli --help` for the tool list or add `--help` after a tool name. Add `--json` for machine-readable output. Use `--password-env NAME` to read a document password from an environment variable. Choose a new output path and check the exit code before processing the result.

| Exit code | Meaning |
| --- | --- |
| 0 | Success |
| 1 | Command failed |
| 2 | Incorrect command line |
| 3 | Missing or unreadable document |
| 4 | Password missing or incorrect |
| 5 | Command unsupported for this document type |

For opening the reader at a given page, printing and editor integration, see [Command line and LaTeX](Automation.md).
