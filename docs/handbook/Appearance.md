# Themes and toolbar

Open **Settings → Theme → Edit themes...** to choose a built-in or custom theme. The optional **Tab bar background** and **Active tab text** colours let you distinguish the strip from the selected tab. When automatic, the strip follows the control background and the active title uses a contrasting colour. Tannenwald and Aleroth retain their original strip colours. Try a change in the editor preview. Press `Esc` to cancel an unsuitable preview, especially if text and controls become difficult to distinguish.

## Create a colour scheme

- **New** starts from the standard base colours and original page colours. Give the result a distinct name.
- **Duplicate** copies the currently selected theme, including its page palette. Use it to change one colour while keeping the original.
- Editing a built-in colour creates a custom copy. **Reset colors** restores the draft colours without deleting the newly created theme. **Delete** asks for confirmation.

## Change the paper independently

In the theme editor, **Document colors in this theme** selects how that theme displays pages:

- **Original colors** keeps the document colours unchanged.
- **Interface colors** uses the interface’s text and background colours.
- **Custom page colors** uses the **Custom page text** and **Custom page background** colours saved with the theme. Choosing a custom colour also selects this mode.

For example, duplicate Aleroth, choose a pale parchment background and dark ink, and save the copy. Then select Tannenwald for its own page palette. The lower **Reset** button restores original page colours for the selected theme only. The upper **Reset colors** restores unsaved changes in that theme. These controls affect the display and never modify the document file.

## Reading colours across themes

Open **Settings → Theme → Document colors...**. Choose **Use theme's page colors** to follow each saved theme, **Always original colors** to retain the document colours regardless of theme, or **Always custom page colors** to use the same personal ink and paper in every theme. The personal colour controls use `FixedPageUI.TextColor` and `FixedPageUI.BackgroundColor`. Changing this global choice does not delete the page palettes stored in your themes. The editor indicates when a global choice overrides the selected theme. The normal **Preview** shows the colours you will see after applying the theme. If you always use original or custom colours, select **Preview theme page colors** to try the theme’s own page colours temporarily. Clear the box, apply the theme or close the editor to return to your reading colours. To use the theme’s page colours outside the editor, choose **Use theme's page colors** in **Document colors...**.

The global **Preserve image colors in dark pages where possible** option keeps suitable images from being recoloured on dark pages. Full-page scans, some artwork and documents with different rendering paths may behave differently. Compare a photograph with original colours before settling on a palette. `Shift + I` temporarily swaps the effective page colours for the current session.

Existing profiles retain their previous reading colours when upgraded. In advanced settings, `DocumentColorSource` controls the global choice, `DocumentImageColors` controls the dark-page image policy, and `Themes.PageColors`, `Themes.PageTextColor` and `Themes.PageBackgroundColor` describe each design. The old `DocumentColorsFollowTheme` setting supplies the compatibility default when a theme has no explicit page choice.

## Adjust the toolbar

Press `F8` to change toolbar visibility. Choose **Customize Toolbar** to adjust the available controls. Add **Previous Tab**, **Navigate Tabs** or **Next Tab** if you prefer buttons for switching between documents. If the menu bar is hidden, try `F9` or use the command palette with `Ctrl + K`. For reflowable books, also check **Change eBook Settings**.

## External viewers

To offer another local reader for PDFs, use **Open Advanced Settings File** and locate `ExternalViewers`. Add one inner block with a name, a command line and a file filter. This example uses a placeholder path. Substitute the path of a viewer already installed.

```
ExternalViewers [
    [
        Name = Second reader
        CommandLine = "C:\Tools\Reader.exe" "%1"
        Filter = *.pdf
    ]
]
```

Keep existing entries. The reader replaces `%1` with the document path. If the other viewer accepts a page argument, use `%p` for the current page number in its command syntax. Opening a document this way passes it to a separate program with its own network settings.
