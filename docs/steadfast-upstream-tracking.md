# Upstream integration register

Maintainer reference; not a user-facing feature comparison. This register records the disposition of upstream commits, not a measure of product quality or proof of a missing feature.

- Upstream: [`48dfc273`](https://github.com/sumatrapdfreader/sumatrapdf/commit/48dfc27301e3fb6cdd3fc485264f5ca2cb73f687) (2026-12-22).
- Fork baseline: [`3e39ab07`](https://github.com/Alsweider/SteadfastPDF/commit/3e39ab0768954393905ffcedb74edf165ce4a520).
- Common ancestor: `16952a485fb79864325066862e96df4a52642034`.
- Input: 116 upstream-only commit identities; cherry-picks and equivalent fixes may already exist under different identities.

## Workflow

1. Append new upstream commits in chronological order (`git log --reverse <last-recorded-upstream>..upstream/master`); update the upstream tip after recording the new range. Do not duplicate rows.
2. Inspect actual changes and dependencies, not only titles. Mark **ported**, **equivalent**, **excluded**, or **in progress** with a PR/commit and a reason if needed; otherwise leave **review**. Group related changes in one PR where practical.
3. Check reader regressions and affected platforms; protect atomic session/settings saving, backup recovery, branding, update endpoints, privacy and offline translations. A merged backport does not imply that every original test or platform behavior is covered; see its PR.
4. When a fixed upstream range is fully resolved, reconcile ancestry in a reviewed integration branch and test the resulting tree. Never mark unreviewed content integrated just to reduce the GitHub behind count.

## Compared commits

| Upstream commit | Summary | Disposition | Evidence / review note |
| --- | --- | --- | --- |
| [`45c2bb8a`](https://github.com/sumatrapdfreader/sumatrapdf/commit/45c2bb8ab335b9e168c0bf06a533c35da5857a04) | Fix ng Windows build: use TtsSuppressIdle from ReadAloud_win.cpp | review |  |
| [`fb019398`](https://github.com/sumatrapdfreader/sumatrapdf/commit/fb019398bb9f5b403dcd9ae611fd4dc7258c2d3f) | Create Advanced Settings editors hidden (fixes #6695) | ported | [#59](https://github.com/Alsweider/SteadfastPDF/pull/59) — original source hunks; all seven standard checks and eight targeted Classic/NG tests passed, including visibility unit regression. |
| [`91ea6f82`](https://github.com/sumatrapdfreader/sumatrapdf/commit/91ea6f8241881eb89d92589fac55b9ef9d89c5a8) | List the displays in bug report machine information | review | Review optional monitor info separately; retain the local, attachment-free report flow. |
| [`fe087cd3`](https://github.com/sumatrapdfreader/sumatrapdf/commit/fe087cd329f84ebb43fb42466156db83a4719183) | Place the Home search box after showing it (fixes #6694) | ported | [#16](https://github.com/Alsweider/SteadfastPDF/pull/16) |
| [`edde6fb8`](https://github.com/sumatrapdfreader/sumatrapdf/commit/edde6fb893a6ec12987f587117e15dc3839bf178) | Update gpui to gpui-kit-cpp-dist 7dfffab | review |  |
| [`5b057b22`](https://github.com/sumatrapdfreader/sumatrapdf/commit/5b057b225946621a0aa38d3427a921cbe148f3c5) | Stop re-sizing an ng dialog window to a size it was refused | ported | [#59](https://github.com/Alsweider/SteadfastPDF/pull/59) — original source hunks; all seven standard checks and eight targeted Classic/NG tests passed, including visibility unit regression. |
| [`550c2989`](https://github.com/sumatrapdfreader/sumatrapdf/commit/550c2989fe1cfa3fbefc2c1cacaa39781a4b68e1) | Update gpui to gpui-kit-cpp-dist 42d653e | review |  |
| [`8aaaf2c4`](https://github.com/sumatrapdfreader/sumatrapdf/commit/8aaaf2c4ab77f48129200915a30b9abcc16147f7) | Remember the main window's position on macOS and Linux (ng) | review |  |
| [`0933fb87`](https://github.com/sumatrapdfreader/sumatrapdf/commit/0933fb8738d746e52ce0cb418a18fae3ddd9e9a9) | Add MouseMode setting and CmdSetMouseMode command (fixes #6697) | review |  |
| [`a88bbc00`](https://github.com/sumatrapdfreader/sumatrapdf/commit/a88bbc00d7f447a959e165368e569cd895e9bc17) | Show whole theorem statements in link hover popups (fixes #6693) | review |  |
| [`12a025b4`](https://github.com/sumatrapdfreader/sumatrapdf/commit/12a025b4c7ca511040cb286b507463c6fb60ea29) | Don't use a startup window closed while it was being shown | ported | [#59](https://github.com/Alsweider/SteadfastPDF/pull/59) — original source hunks; all seven standard checks and eight targeted Classic/NG tests passed, including visibility unit regression. |
| [`1e154ae1`](https://github.com/sumatrapdfreader/sumatrapdf/commit/1e154ae163263749d5e64459ed61ccfff8ff5961) | Make ng follow UIFontSize and TreeFontSize (#6699) | review |  |
| [`757b229b`](https://github.com/sumatrapdfreader/sumatrapdf/commit/757b229b4985ef57b737e23a8862ec26ff56c556) | Show every wrapped ng toolbar row (#6699) | review |  |
| [`7583057a`](https://github.com/sumatrapdfreader/sumatrapdf/commit/7583057a20e9436735e0847be7f7fc032105396d) | Update gpui to gpui-kit-cpp-dist 3217a1b | review |  |
| [`516e3848`](https://github.com/sumatrapdfreader/sumatrapdf/commit/516e3848eb3bcf483650e08813de5c3580de4a3d) | Make ng menus follow UIFontSize; say what UIFontSize covers (#6699) | review |  |
| [`d70168c6`](https://github.com/sumatrapdfreader/sumatrapdf/commit/d70168c6b96751bc20e4548a9d8fbe660a9656fa) | Use Title Case in menus, dialogs and command palette (#6703) | review | Translation keys: avoid losing existing coverage; consider compatibility mappings. |
| [`739f4651`](https://github.com/sumatrapdfreader/sumatrapdf/commit/739f4651b87c576e4ecf8521f5fd08a0fffcbc23) | Scale the menu bar padding with DPI (#6704) | review |  |
| [`d42ae978`](https://github.com/sumatrapdfreader/sumatrapdf/commit/d42ae978d90f4c9633490356e030133790965178) | Fix Alt+letter on the menu bar shown with tabs (#6705) | review |  |
| [`5f8e8788`](https://github.com/sumatrapdfreader/sumatrapdf/commit/5f8e8788c43b52255607a99b65f60a061478b27b) | Open a duplicated tab next to its source (#6708) | ported | [#14](https://github.com/Alsweider/SteadfastPDF/pull/14) |
| [`be3b008a`](https://github.com/sumatrapdfreader/sumatrapdf/commit/be3b008a1c606ea7b52ba32b975df1ab04a8b12d) | Say how a bug-fix commit names its issue | review | Repository-specific contribution guidance, not a reader gap. |
| [`09aa4732`](https://github.com/sumatrapdfreader/sumatrapdf/commit/09aa4732241c31fd3c7069b5f9ffbe487cf66274) | Keep selection one line tall with a font bbox as metrics (fixed #6710) | review |  |
| [`010876a7`](https://github.com/sumatrapdfreader/sumatrapdf/commit/010876a712cd9d19b87ae6a465b0cff2419e2ba8) | Let a bound F4 run in an ng combo box (fixed #6706) | review |  |
| [`f297c3d5`](https://github.com/sumatrapdfreader/sumatrapdf/commit/f297c3d53ec8431263e3878267b8ce71f5e908ab) | Name the AppImage instance socket after $APPIMAGE (fixed #6706) | review |  |
| [`b66c32d6`](https://github.com/sumatrapdfreader/sumatrapdf/commit/b66c32d6aa06366162c8a68f8ef1920faf0b373e) | Look up named dests missing from /Dests in the name tree (fixed #6709) | ported | [#12](https://github.com/Alsweider/SteadfastPDF/pull/12) |
| [`4380b420`](https://github.com/sumatrapdfreader/sumatrapdf/commit/4380b42068e43c23854aa534c54b7d400aa33576) | Scroll a widened edit back to its start (fixed #6702) | ported | [#17](https://github.com/Alsweider/SteadfastPDF/pull/17) |
| [`30fc8ccd`](https://github.com/sumatrapdfreader/sumatrapdf/commit/30fc8ccd5f8ac75e53e248b49f9239d323f6a801) | Move a tab with unsaved annotations to another window (fixed #6711) | ported | [#15](https://github.com/Alsweider/SteadfastPDF/pull/15) |
| [`ac0feab1`](https://github.com/sumatrapdfreader/sumatrapdf/commit/ac0feab1f219b3582fe95de08686e206a18cb846) | Search PATH only for external tools (GHSA-3w4j-f76f-p29f) | ported | [#11](https://github.com/Alsweider/SteadfastPDF/pull/11) |
| [`16271532`](https://github.com/sumatrapdfreader/sumatrapdf/commit/1627153225508abbd6335d9f0d6128468df7cef8) | Stroke a line wider than its curve solid (fixed #6712) | ported | [#14](https://github.com/Alsweider/SteadfastPDF/pull/14) |
| [`002dca80`](https://github.com/sumatrapdfreader/sumatrapdf/commit/002dca8076730b603a2480a66a178a87c57bc80b) | Don't wait for the disk when saving settings (fixed #6651) | review | Evaluate watchdog responsiveness independently; retain durability-related flushes unless a safe alternative is demonstrated. |
| [`6784312b`](https://github.com/sumatrapdfreader/sumatrapdf/commit/6784312b5df812c7c182b693a58f4dc0f953c7e3) | Stop find box letters from running shortcuts in ng (fixed #6706) | review |  |
| [`7a96cf7b`](https://github.com/sumatrapdfreader/sumatrapdf/commit/7a96cf7b1e96d3f648fce252b0d087e0b1bb33ba) | Save settings in place, not by rename (fixed #6651) | review | Do not overwrite settings in place without proving recovery and backups remain at least as robust; investigate latency separately. |
| [`f7794448`](https://github.com/sumatrapdfreader/sumatrapdf/commit/f77944487ec1e974cb89acaf51aeb2f3e61b0530) | Scale all of the menu bar spacing with DPI (fixed #6704) | review |  |
| [`b47fae15`](https://github.com/sumatrapdfreader/sumatrapdf/commit/b47fae15ae2826c8259997b2120f630bd698bff0) | Show an access key for every menu bar title (fixed #6705) | review |  |
| [`79eda6d4`](https://github.com/sumatrapdfreader/sumatrapdf/commit/79eda6d436b78796c6a851c4db2cfceba2488f9f) | Translate command names when the language changes (fixed #6713) | review |  |
| [`6167e2b2`](https://github.com/sumatrapdfreader/sumatrapdf/commit/6167e2b29775c0881204b96cbedf71fde73a63da) | Fix the Toolbar setting, pick its mode in a submenu (fixed #6714) | review |  |
| [`be74d5a3`](https://github.com/sumatrapdfreader/sumatrapdf/commit/be74d5a3dbb11b927738ae3c0c4160a3229970de) | Remember printers with long names in the classic print dialog (#6718) | review |  |
| [`8e26f3b4`](https://github.com/sumatrapdfreader/sumatrapdf/commit/8e26f3b424d1d56b7fde831338de8de101e8ff16) | Scroll smoothly in step with the screen (fixed #6719) | review |  |
| [`f7c2c634`](https://github.com/sumatrapdfreader/sumatrapdf/commit/f7c2c6343f8d7483a824992a83bd252a461b3a41) | Don't link winmm from Canvas.cpp | review |  |
| [`e9a15ecb`](https://github.com/sumatrapdfreader/sumatrapdf/commit/e9a15ecbee6435f294f145903e5f3c1375c5c9db) | Scroll ng smoothly in step with the screen (#6719) | review |  |
| [`fdf0decb`](https://github.com/sumatrapdfreader/sumatrapdf/commit/fdf0decbbad14e47e3a811e7b530d7578070b9fe) | Scroll ng in step with the screen on macOS and Linux (#6719) | review |  |
| [`9211fcc0`](https://github.com/sumatrapdfreader/sumatrapdf/commit/9211fcc05f53d915aceb7e642a9f3316d5f2ad6f) | Use the system language on ng's first start (#6717) | ported | [#18](https://github.com/Alsweider/SteadfastPDF/pull/18) |
| [`c8afcbb0`](https://github.com/sumatrapdfreader/sumatrapdf/commit/c8afcbb021b9783a9bbc1bbaef8451ba7899e184) | Draw ng's AI chat, manual and Markdown without a web view | review | Review renderer dependencies and any network/AI changes separately. |
| [`447e553a`](https://github.com/sumatrapdfreader/sumatrapdf/commit/447e553a29ff6719d0eef4a9348612db086ff136) | Translate the AI chat panel's labels (#6717) | review | AI panel localization: consider offline strings and actual scope. |
| [`c64fa732`](https://github.com/sumatrapdfreader/sumatrapdf/commit/c64fa732e0f1f9335c9b21848946209063b63878) | Follow F3 shortcuts in find, keep the focus on Linux (fixed #6722) | review |  |
| [`1a3612f3`](https://github.com/sumatrapdfreader/sumatrapdf/commit/1a3612f3f432a0ddc40d5033564db96dca12f99d) | Show whole file sizes in the home page list (fixed #6723) | ported | [#21](https://github.com/Alsweider/SteadfastPDF/pull/21) |
| [`8cfa7c23`](https://github.com/sumatrapdfreader/sumatrapdf/commit/8cfa7c236e61bcab0e4c3ff5feab2bd71f66a61f) | Keep the shape of pictures in fixed-layout EPUBs (fixed #6725) | ported | [#61](https://github.com/Alsweider/SteadfastPDF/pull/61) — exact upstream production hunks; four targeted tests passed in both Classic and NG, six standard checks passed; ARM64 unavailable (runner not acquired). |
| [`f6d6c52e`](https://github.com/sumatrapdfreader/sumatrapdf/commit/f6d6c52e8f8f092d057a3e864d2068a7f4e20814) | Add a page position option for printing (#6726) | review |  |
| [`e329e85b`](https://github.com/sumatrapdfreader/sumatrapdf/commit/e329e85b333bfaa5d816cb7e4a39744f0e6bcc77) | Start Adjust PDF Pages from the rotated or mirrored view (#6721) | review |  |
| [`b122f74a`](https://github.com/sumatrapdfreader/sumatrapdf/commit/b122f74aef2ec61f5a2edddcde75bfadf654b4b6) | Draw ng's icons with their lines on whole pixels (#6728) | review |  |
| [`37a399df`](https://github.com/sumatrapdfreader/sumatrapdf/commit/37a399df02a4c0f0daec645f9f1e830bf899e0d2) | Add PageAlign to the reference settings file | review |  |
| [`85f7c3aa`](https://github.com/sumatrapdfreader/sumatrapdf/commit/85f7c3aabb18903ff14c5a9bd1ad2682759c3d96) | Keep the colors of custom toolbar icons in ng (fixed #6715) | review |  |
| [`c2002719`](https://github.com/sumatrapdfreader/sumatrapdf/commit/c2002719f42905f0716db49e33bd1f9ced48838c) | Save the toolbar mode on F8, show it and the key in the menu (#6714) | review |  |
| [`882373a5`](https://github.com/sumatrapdfreader/sumatrapdf/commit/882373a5047b9a5fa4790d6cb1c8066c32164009) | Give every menu bar title an English access key (#6705) | review |  |
| [`42fc8607`](https://github.com/sumatrapdfreader/sumatrapdf/commit/42fc8607638dc96cb5c0185752304ed203320d80) | Put the translations into release builds made by CI (#6717) | equivalent | Equivalent release behavior via [#19](https://github.com/Alsweider/SteadfastPDF/pull/19) and the committed offline catalog; omit secret-dependent download. |
| [`d4a0b586`](https://github.com/sumatrapdfreader/sumatrapdf/commit/d4a0b586977485f6e9206e7efceff44d48492ac0) | Give the keyboard back with fcitx5's XIM frontend on Linux (#6722) | review |  |
| [`20679fc7`](https://github.com/sumatrapdfreader/sumatrapdf/commit/20679fc7cd89c436062511f9a456abb999b3f075) | Move middle-click auto-scroll in step with the screen (#6719) | review |  |
| [`182505f3`](https://github.com/sumatrapdfreader/sumatrapdf/commit/182505f396c5bafcb50ded4a45f232327c675297) | Add a Cloudy Border button for revision clouds (#6701) | review |  |
| [`3b1fe3c1`](https://github.com/sumatrapdfreader/sumatrapdf/commit/3b1fe3c1f4151f4107ed38c0d6906feb477312a3) | Add an Edit menu to the menu bar for PDFs | review |  |
| [`f1aabe56`](https://github.com/sumatrapdfreader/sumatrapdf/commit/f1aabe560f4f19591ba0f93441d8cd5933f2e48b) | Open PDFs whose xref doesn't hold the catalog | ported | [#61](https://github.com/Alsweider/SteadfastPDF/pull/61) — exact upstream production hunks; four targeted tests passed in both Classic and NG, six standard checks passed; ARM64 unavailable (runner not acquired). |
| [`85804aae`](https://github.com/sumatrapdfreader/sumatrapdf/commit/85804aae5511cc761cfcb4ab2b9924adbee04705) | Let HwndSetVisible hide a window while its parent is hidden | ported | [#59](https://github.com/Alsweider/SteadfastPDF/pull/59) — original source hunks; all seven standard checks and eight targeted Classic/NG tests passed, including visibility unit regression. |
| [`423252f1`](https://github.com/sumatrapdfreader/sumatrapdf/commit/423252f1489f35ebccd570a3d74acca502584843) | Snap an ink stroke to a shape when the pen is held still | review |  |
| [`a16f36cb`](https://github.com/sumatrapdfreader/sumatrapdf/commit/a16f36cbaf27c1ca9aa9fe3ef763b7e351190106) | Don't count white or invisible paint as page content | review |  |
| [`36e65a7c`](https://github.com/sumatrapdfreader/sumatrapdf/commit/36e65a7c672d220b8c1ebc615de98891b878e153) | Add Night Light and Open Another Copy | review |  |
| [`1fc9060a`](https://github.com/sumatrapdfreader/sumatrapdf/commit/1fc9060a3411fd5f057f51fe69b96cec4e494b8b) | Show no tab tooltip after a touch tap | review |  |
| [`8ad05d86`](https://github.com/sumatrapdfreader/sumatrapdf/commit/8ad05d86af88986af331cc61fafda2205bd2a721) | Add Trim Top and Bottom and Trim Headers and Footers | review |  |
| [`554bdad0`](https://github.com/sumatrapdfreader/sumatrapdf/commit/554bdad0ee05b2693b1e59da85c3cc074b2bb044) | Add Edit Page Content mode | review |  |
| [`5791ee3f`](https://github.com/sumatrapdfreader/sumatrapdf/commit/5791ee3f8380eb621daa5e7ae24b06120e330cd1) | Add ThumbnailsType lastread: home page shows the last-read page | review |  |
| [`e440021f`](https://github.com/sumatrapdfreader/sumatrapdf/commit/e440021fb1a79f0d40d78ec3ec3009b483ab36e5) | Restore the \u escapes for Chinese text in the rtf test fixture | ported | [#38](https://github.com/Alsweider/SteadfastPDF/pull/38) |
| [`6f3e6fb2`](https://github.com/sumatrapdfreader/sumatrapdf/commit/6f3e6fb2335a2194c44876fa2577d9dc559a9dbc) | Add -from <test> to the test suites to resume a run | review |  |
| [`f820b5af`](https://github.com/sumatrapdfreader/sumatrapdf/commit/f820b5afcab2f1f6945c7f2ba10e1432fe91c075) | Let the issue-6198 test allow fields between fontStyle and font | review |  |
| [`74facb18`](https://github.com/sumatrapdfreader/sumatrapdf/commit/74facb1856ba7b053a25a7269e0e6b0de2a1d110) | Find the Favorites menu by its items in the favorites-menu test | review |  |
| [`67ef0ac0`](https://github.com/sumatrapdfreader/sumatrapdf/commit/67ef0ac0bcb36c14ec10e3d174d6304476dd613f) | Keep the edited ThumbnailsType in place in the issue-5817 test | review |  |
| [`1bb6ef3e`](https://github.com/sumatrapdfreader/sumatrapdf/commit/1bb6ef3eb5969ba2057d6b2d090e81b35217b3c6) | Expect three ThumbnailsType values in the command-palette-settings test | review |  |
| [`9a3df8af`](https://github.com/sumatrapdfreader/sumatrapdf/commit/9a3df8af731f7411ebff501425afe770f78ea9e2) | Add TestSelectTab to ng and skip issue-6694 there | review |  |
| [`753418ad`](https://github.com/sumatrapdfreader/sumatrapdf/commit/753418ad3e5561e4d4f9fba3dbcb40ca2c631f0c) | Wait for the snap in the ink-shape-snap test | review |  |
| [`a3be8b11`](https://github.com/sumatrapdfreader/sumatrapdf/commit/a3be8b11e3ebf500e8bff18742844d41f1d285c8) | Drop the comment field's focus when ng's comment editor ends | review |  |
| [`4e458f92`](https://github.com/sumatrapdfreader/sumatrapdf/commit/4e458f92e4d002f08e74285b3d5b2e71f18818b0) | Skip the restored-frame border check of issue-6259 on ng | review |  |
| [`b42cf0aa`](https://github.com/sumatrapdfreader/sumatrapdf/commit/b42cf0aab66276307d196b7a494e83808ed66e37) | Show the caret and the focus when selection-font-bbox fails | review |  |
| [`9e833dc4`](https://github.com/sumatrapdfreader/sumatrapdf/commit/9e833dc4672f9b7b69181ef684b11312ad2791d8) | Name the focused text field in ng's TestSelectTextKeyboard | review |  |
| [`510ffcdb`](https://github.com/sumatrapdfreader/sumatrapdf/commit/510ffcdb29e663ba7941d1a13581082195e0bfc6) | Update gpui to gpui-kit-cpp-dist bfa89c0 | review |  |
| [`576d183a`](https://github.com/sumatrapdfreader/sumatrapdf/commit/576d183a1c093c0da17ad1b9e217e17e54e218d4) | Give the keyboard back to the document when ng hides a sidebar panel | review |  |
| [`9429a8bd`](https://github.com/sumatrapdfreader/sumatrapdf/commit/9429a8bdf154f9ef8338f0c1bb329e352973f44d) | Give the keyboard back to the document from a hidden text field in ng | review |  |
| [`e6eec24a`](https://github.com/sumatrapdfreader/sumatrapdf/commit/e6eec24aae02b1b95e0790d0fadab67ff659dad4) | Lay out Arabic and Hebrew AI chat replies right to left (fixed #6731) | review | AI-chat RTL: separate from document/UI RTL. |
| [`442140c3`](https://github.com/sumatrapdfreader/sumatrapdf/commit/442140c333a0b4fb1c6ad39537d8e537f8605f5c) | Show an open hand where dragging pans the page (fixed #6732) | review |  |
| [`60a59017`](https://github.com/sumatrapdfreader/sumatrapdf/commit/60a59017ea670222e8e2a77e18c32e5337842f4d) | Update djvudec, heicdec and jxldec | review |  |
| [`ad83abdb`](https://github.com/sumatrapdfreader/sumatrapdf/commit/ad83abdbacbee8d5f850b900f8dcf215abb6a89c) | Speed up DjVu, HEIC and JPEG XL rendering | review |  |
| [`522ebe59`](https://github.com/sumatrapdfreader/sumatrapdf/commit/522ebe5916c531914278a3a329a59ac8bbe40105) | Fix Linux test_engines linking by moving SmartMargins into app | review |  |
| [`249ca71e`](https://github.com/sumatrapdfreader/sumatrapdf/commit/249ca71e8b07104936f9c3f8239f2316bf952660) | Let Previous Page land at the bottom (fixed #6733) | review |  |
| [`d0a9ecb2`](https://github.com/sumatrapdfreader/sumatrapdf/commit/d0a9ecb22bf07f8506108d3b9c971faf3531d6ca) | Allow opt-in HTTP for remote Custom AI servers (#6734) | review | Network/security: check opt-in behavior and default transport. |
| [`783dc46e`](https://github.com/sumatrapdfreader/sumatrapdf/commit/783dc46e424f1a0d7d91bffe6d36cf91cf735936) | Restore the menu bar when enabling tabs (fixed #6736) | ported | [#50](https://github.com/Alsweider/SteadfastPDF/pull/50) |
| [`a1a81297`](https://github.com/sumatrapdfreader/sumatrapdf/commit/a1a81297be31eada6e5244c0c27b4fda623ccb13) | Fix menu shortcut rendering and language names (fixed #6735) | review | Menu accelerator and language names; group with #6735. |
| [`e0e19835`](https://github.com/sumatrapdfreader/sumatrapdf/commit/e0e198358812394d8276a1072142616dba2c7976) | Update heicdec to adba7d0 | review |  |
| [`601e76c0`](https://github.com/sumatrapdfreader/sumatrapdf/commit/601e76c0b137a9cfb02cab9e9a89df9e03e856a4) | Keep scrolling and page turns out of Back history (fixed #6737) | ported | [#51](https://github.com/Alsweider/SteadfastPDF/pull/51) |
| [`201cc238`](https://github.com/sumatrapdfreader/sumatrapdf/commit/201cc2381b8c3c51296a7e866f8f21f65991f775) | Support dragging PDF bookmarks in the sidebar (#6738) | review |  |
| [`fc418294`](https://github.com/sumatrapdfreader/sumatrapdf/commit/fc41829429f3d7778c1b436db76cca5f8cb7610c) | Leave content edit before closing its tab | review |  |
| [`10a28b1c`](https://github.com/sumatrapdfreader/sumatrapdf/commit/10a28b1c170c66ffa3831723af65f7350a333e32) | Make translation lookups thread-safe and localize more UI text | review | Translation runtime: preserve offline catalog, audit any added keys. |
| [`27b3c996`](https://github.com/sumatrapdfreader/sumatrapdf/commit/27b3c996a9d18160276f3684961362a2360e28c7) | Render TeX math in AI chat replies with Temml | review | Review extra dependency, privacy and bundle size. |
| [`9443ef1b`](https://github.com/sumatrapdfreader/sumatrapdf/commit/9443ef1b1f9f7c7ec7f0c4205ed320dbcd8b78f4) | Generate the settings test fixture from the app defaults | review | Keep fork-specific defaults in settings fixture. |
| [`83ad31cc`](https://github.com/sumatrapdfreader/sumatrapdf/commit/83ad31cc76cc7263b034836ef8613e596504ebbf) | Lay out Arabic and Hebrew Markdown right to left in ng (fixed #6731) | review |  |
| [`84009816`](https://github.com/sumatrapdfreader/sumatrapdf/commit/84009816f83fb78a486cbd9ec535ad13bdc04192) | Fix content edit freeing the cached script fallback font | review |  |
| [`d8f7e974`](https://github.com/sumatrapdfreader/sumatrapdf/commit/d8f7e97475e0ef88ec9ce2348a850846475f228f) | Ignore project settings in Claude Chat | review |  |
| [`d3065b97`](https://github.com/sumatrapdfreader/sumatrapdf/commit/d3065b972c6665a6ecf20c136cfa7e7ebb0db3d2) | Apply the Codex sandbox on resume and default Auto Approve to off | review |  |
| [`49a269b2`](https://github.com/sumatrapdfreader/sumatrapdf/commit/49a269b22688299278f8ecdbff71afe7f48cca64) | Release the destination folder after Save As (fixed #6745) | review |  |
| [`7b3c24fc`](https://github.com/sumatrapdfreader/sumatrapdf/commit/7b3c24fc10c6bd5cf91a457638118afe1f778efd) | Stop page navigation at the document boundary (fixed #6746) | review |  |
| [`b3160616`](https://github.com/sumatrapdfreader/sumatrapdf/commit/b3160616ba61c31a18facd9d098b6d191e72cc7c) | Restore full-row bookmark hover highlighting (fixed #6748) | review |  |
| [`ac59fe32`](https://github.com/sumatrapdfreader/sumatrapdf/commit/ac59fe32b0264d99b524daca7397ee70e7cb9d26) | Fix overlay toolbar in right-to-left layouts (fixed #6749) | review | RTL overlay: group with #6749. |
| [`3b7e00a4`](https://github.com/sumatrapdfreader/sumatrapdf/commit/3b7e00a407954fbdb2d7f39ecab3ba4382a7732e) | Keep Hebrew menu parentheses with Latin text (fixed #6735) | review | Hebrew and Latin mixed-direction punctuation; group with #6735. |
| [`c549f0d6`](https://github.com/sumatrapdfreader/sumatrapdf/commit/c549f0d6c86308a258b64485f617489af9d5ea8f) | Parse ComicInfo.xml as XML (fixed #6750) | ported | [#61](https://github.com/Alsweider/SteadfastPDF/pull/61) — exact upstream production hunks; four targeted tests passed in both Classic and NG, six standard checks passed; ARM64 unavailable (runner not acquired). |
| [`5952f340`](https://github.com/sumatrapdfreader/sumatrapdf/commit/5952f340d79bce601abf683f23b1864b55b89c00) | Clamp negative print pages before conversion (fixed #6751) | ported | [#56](https://github.com/Alsweider/SteadfastPDF/pull/56) — Classic ASan print regression passed; Windows, Linux and Intel macOS checks passed, Apple Silicon not assigned a runner on PR. |
| [`3e40d557`](https://github.com/sumatrapdfreader/sumatrapdf/commit/3e40d55732dde06c68afc1263525192e1cd020f5) | Show the menu button without tabs (fixed #6752) | ported | [#57](https://github.com/Alsweider/SteadfastPDF/pull/57) — Classic ASan and NG caption tests passed; Windows, Linux and Intel macOS checks passed, Apple Silicon not assigned a runner on PR. |
| [`417bcd41`](https://github.com/sumatrapdfreader/sumatrapdf/commit/417bcd417484517c5787c5f1b92ccc90a8fafde1) | Mirror the Ng interface for RTL languages (fixed #6749) | review | RTL UI: coordinate with complete offline catalog and NG support. |
| [`c9399bf3`](https://github.com/sumatrapdfreader/sumatrapdf/commit/c9399bf38965e1ace7bc8c74b4b793e882e00a45) | Group attachments in the bookmarks sidebar (fixed #6754) | review |  |
| [`cddf24fe`](https://github.com/sumatrapdfreader/sumatrapdf/commit/cddf24fe269ebfb61f8686bb95fd4a5ad26cdb72) | Don't auto-scroll read aloud while a link is pressed | ported | PR [#64](https://github.com/Alsweider/SteadfastPDF/pull/64), `e400ce86`; Classic/NG read-aloud regressions green; exact speech/timer/link-press race not reproduced. |
| [`2e200533`](https://github.com/sumatrapdfreader/sumatrapdf/commit/2e200533229e3fc9bdf8d4c26f69d6e38149a430) | Keep the ink eraser active between drags after undo and redo | ported | PR [#64](https://github.com/Alsweider/SteadfastPDF/pull/64), `e400ce86`; extended Classic/NG ink-eraser regression green. ARM64 no runner. |
| [`732a683e`](https://github.com/sumatrapdfreader/sumatrapdf/commit/732a683e88add98417f2ed19c9d178667308463b) | Choose menu bar fonts by UI language on Windows (fixed #6735) | review | Font/language rendering; group with #6735. |
| [`48dfc273`](https://github.com/sumatrapdfreader/sumatrapdf/commit/48dfc27301e3fb6cdd3fc485264f5ca2cb73f687) | Make the mouse wheel zoom step configurable (fixed #6757) | ported | [#60](https://github.com/Alsweider/SteadfastPDF/pull/60) — independent wheel increment; fork 10% default and explicit 0 preserved; Classic and NG GUI tests passed, six standard checks green; ARM64 runner unavailable. |
