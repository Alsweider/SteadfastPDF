# Keyboard shortcuts

Press `?` for the reader's shortcut overview. The tables here give common Windows defaults. Local bindings, keyboard layout, platform and the active control can change what a key does. Click the page to return focus from a text field.

| Action | Keys |
| --- | --- |
| Open, close, reopen | `Ctrl + O`, `Ctrl + W`, `Ctrl + Shift + T` |
| Find, next, previous | `Ctrl + F`, `F3`, `Shift + F3` |
| Go to a page, go back | `Ctrl + G`, `Alt + Left` |
| Add a favourite, show bookmarks | `Ctrl + B`, `F12` |
| Fit page, actual size, fit width | `Ctrl + 0`, `Ctrl + 1`, `Ctrl + 2` |
| Highlight, underline selected text | `A`, `U` |
| Save annotations to the existing PDF | `Ctrl + Shift + S` |
| Print, present, leave presentation | `Ctrl + P`, `F5`, `Esc` |
| Open the manual | `F1` |

## Find a command

Press `Ctrl + K` in the reader, enter part of the command name and press Enter. Some commands require an open PDF, a selection or an enabled service. The [command index](Commands.md) includes English names and identifiers.

## Assign a shortcut

Use **Open Advanced Settings File**. Find the existing `Shortcuts` list and add one inner block per shortcut. For example, the following list assigns a second key combination to fit the page width.

```
Shortcuts [
    [
        Cmd = CmdZoomFitWidth
        Key = Ctrl+Alt+W
    ]
]
```

Check for an existing assignment first. Save the settings file and test the key with a document open. If it conflicts with another command, remove just the added block.
