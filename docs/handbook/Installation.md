# Installation and updates

**On Windows**, choose Classic for the traditional Windows interface or NG for the cross-platform interface. Both desktop editions include this manual. Unpack the matching ZIP before running `SteadfastPDF.exe`. A read-only folder or a temporary extraction directory is a poor home for portable settings.

## Keep a portable copy

Extract to a permanent, writable folder. Keep the executable and its settings together when moving a portable copy. Moving the reader does not move the documents in its history. Open a file from its new location if its old path no longer works.

## Install on Windows

Use the installation command in the extracted Classic reader, or run `SteadfastPDF.exe -install` from its folder. To refresh an existing installation, use **Update Existing Installation** when offered. Check the destination before continuing. The portable copy remains in place. To change the default PDF reader, use Windows **Default apps**.

## Linux and macOS

Use the NG archive for the operating system and processor. Linux x64 builds come in a tar.xz archive. Extract the entire archive and keep its files together. For a Mac, check **About This Mac** to distinguish Apple silicon from Intel, then extract the matching application bundle.

## Check for a newer version

Use **Help → Check for Updates** while online. The reader checks SteadfastPDF releases on GitHub. Select the stable channel for regular releases. Pre-release builds can include unfinished changes. For a registered, installed Windows x64 stable build (Classic or NG), choose **Download and install update** when the reader offers a newer version. The download is checked against its published SHA-256 digest and the executable's edition and version are verified. The reader then requests a normal exit, including any prompts to save unsaved work. Confirm the installation directory, and grant administrator access if updating an all-users installation. The existing installation options, shortcuts and settings are retained; the reader reopens after a successful update. If the reader cannot close safely, the update does not replace its files. Portable builds, independently signed installations and configurations that cannot be identified safely continue to use the download page.

If an update cannot replace the executable, save work and close other reader windows. Close any file manager preview of the executable and try again. A manual update should match the existing edition, operating system and processor.
