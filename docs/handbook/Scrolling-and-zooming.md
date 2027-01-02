# Navigation and zoom

Use `N` and `P` for the next and previous pages. `Home` and `End` go to the ends of the document. Enter a page in `Ctrl + G`. After following a link, try `Alt + Left` to go back and `Alt + Right` to go forward. Set `TypePageNumber = true` in [advanced settings](Settings.md) to start typing a page number directly, then press Enter. Press Esc to cancel. Custom shortcuts on digits still take precedence. The option is off by default.

## Fit the page content

| Windows keys | What fits in the window |
| --- | --- |
| `Ctrl + 0` | Entire page |
| `Ctrl + 1` | Actual size |
| `Ctrl + 2` | Page width |
| `Ctrl + 3` | Visible content, reducing blank margins |

Hold `Ctrl` and turn the wheel for finer adjustments. `ZoomIncrement` defaults to a relative 10% step. A step up from 150% therefore gives about 165%. Set `ZoomIncrement` to `0` to follow `ZoomLevels`. Set a positive `ZoomWheelIncrement` for an independent Ctrl+wheel or right-button+wheel step. With a non-positive value, the wheel uses the zoom levels if ZoomIncrement is non-positive, or a 10% step otherwise.

## Read facing pages

Use `Ctrl + 6` for single pages, `Ctrl + 7` for facing pages or `Ctrl + 8` for book view with a separate cover. `C` toggles continuous scrolling. For a right-to-left comic, try **Toggle Manga Mode** with a two-page layout. In **View → Page Display**, choose **Step One Page** to move one page instead of two. Enable `DefaultFacingStepOne` in Advanced Settings to use that behaviour for newly opened documents; remembered documents retain their own choice.

## Browse files in the folder

Press `Ctrl + Shift + Right` or `Ctrl + Shift + Left` to open a neighbouring file. Search for **Browse Files In Folder** in the command palette to choose a file by name.

## Scroll automatically

Press `Ctrl + Shift + H` to toggle automatic scrolling. For smoother manual motion look up `SmoothScroll` in advanced settings. Middle-button autoscrolling uses the existing speed when `MiddleClickScrollAcceleration = 0` (the default). Increase it for faster movement farther from the starting point; try `2.5` for a moderate effect or `8` for a stronger effect.

## Keep your place with a reading bar

Open the command palette and select **Reading Bar**. Try **Reading Bar Invert** to change which part of the page stands out. Turn the bar off with the same command.

## Overlay a page grid

Choose **Toggle Page Grid** to compare distances or align handwritten notes. **Configure Page Grid** changes its appearance.

## Preview a citation

Try **Toggle Citation Hover Preview**, then pause over a linked reference. Unlinked printed numbers have no destination to preview. In Advanced Settings, `CitationHoverMaxWidth` and `CitationHoverMaxHeight` can limit the preview dimensions independently; 0 keeps automatic sizing.

## Hyperlinks

Use **Toggle Show Links** to locate links on a page. For a keyboard alternative, use **Follow Link With Keyboard**. To inspect an address first, right-click the link and choose **Copy Link Target** when available. External web addresses are blocked in [offline mode](Privacy.md).

## Read aloud

See [Read Aloud](Read-Aloud.md) to listen to a selection, change the voice or play a book's recorded narration.
