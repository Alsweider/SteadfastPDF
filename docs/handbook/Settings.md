# Advanced settings index

Open **Settings → Advanced Settings** and search for the setting name. To edit the underlying text file, use **Open Advanced Settings File**. Keep the enclosing brackets when editing a group. Change one value at a time so that an unexpected result is easy to reverse.

## Look up a setting

Select a row in Advanced Settings and press **Help** to open its entry in the HTML manual. In the manual, press `Ctrl + K` and search for a full path such as `FixedPageUI.PageSpacing`. Click an entry in the first column to link directly to it. In a separate browser the link can also be bookmarked.

The index combines the definitions from Classic and NG. When their defaults or descriptions differ, both are shown. A blank default can mean the reader chooses a value at runtime. A dash in place of an edition's entry means it is absent from that edition's index. Fields reserved for credentials are excluded. Values come from the program definitions and never from a reader's personal settings.

## Edit a group

The dot separates a group from a field. In the text file, locate the existing group and edit the line inside its brackets. For example, to increase only the space between rows of PDF pages, change the second number from 4 to 12 in the existing block. Keep all other lines in that block.

```
FixedPageUI [
    PageSpacing = 4 12
]
```

Switch to continuous view and look at the gap between pages. Restore `4 4` to return to the default. In a list of records such as `Shortcuts`, each bracketed record has its own fields. See [assign a shortcut](Keyboard-shortcuts.md#assign-a-shortcut) for a complete example.

## Value types

- **Bool** accepts `true` or `false`. **Int** is a whole number. **Float** accepts fractional values with a decimal point.
- **String** is text. Where only certain values are allowed, use one of the listed names. **Color** usually takes `#rrggbb`. Use an alpha channel only where supported.
- **Compact** stores several values on one line. Their order matters. Array types store a sequence of values. Groups and lists of records use brackets.
- **Managed** means a field is normally handled by a dedicated control or by the reader. Some fields keep recent activity or window positions. The index includes these for reference.

## Common changes

| Goal | Change | What to check |
| --- | --- | --- |
| Save reading positions more often | Set `SaveSessionInterval` to `1` | Range 0 to 1440 minutes. Zero stops periodic saves. See [session recovery](Sessions.md). |
| Recover unsaved PDF edits after a crash | Enable `AnnotationRecovery` and set `SaveSessionInterval` above zero | Off by default. See [PDF edit recovery](Sessions.md#recover-unsaved-pdf-edits). |
| Keep a previous settings file | Enable `CreateSettingsBackup` | See [protected copies](Sessions.md#protect-the-settings). PDF edits are saved separately. |
| Work without network services | Enable `OfflineMode` and restart | Restart after disabling it too. See [offline mode](Privacy.md). |
| Use smaller zoom steps | Set `ZoomWheelIncrement` to `2.5` | Try Ctrl + wheel. With a nonpositive value, `ZoomIncrement` determines whether the wheel uses the zoom list or a 10% step. |
| Change one theme’s page colours | **Settings → Theme → Edit themes...** | See [themes](Appearance.md#change-the-paper-independently). |
| Apply reading colours to every theme | **Settings → Theme → Document colors...** | See [reading colours](Appearance.md#reading-colours-across-themes). |

## Setting names and defaults
