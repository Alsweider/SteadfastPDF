/* Copyright 2026 the SteadfastPDF project authors (see AUTHORS file).
   License: GPLv3 */

inline Str ThemeSystemLabel() {
#if OS_WIN
    return Tr("Follow Windows");
#else
    return Tr("Match the system light or dark mode");
#endif
}

int ThemeModeIndex(bool dark);

// Keep the settings and command order (built-ins first) independent of the
// visible order. Selection 0 follows the OS, positive selections are one-based.
struct ThemeListOrder {
    int builtins;
    int custom;

    int Count() const { return 1 + builtins + custom + (custom ? 2 : 0); }

    int Row(int sel) const {
        if (!custom || !sel) {
            return sel;
        }
        return sel > builtins ? sel - builtins + 1 : sel + custom + 2;
    }

    // Group headings are not selections. Keyboard navigation skips them.
    int Selection(int row, int direction = 0) const {
        if (row < 0 || row >= Count()) {
            return -1;
        }
        if (!custom || !row) {
            return row;
        }
        if (row == 1 || row == custom + 2) {
            return direction ? Selection(row + direction) : -1;
        }
        return row <= custom + 1 ? row - 1 + builtins : row - custom - 2;
    }

    Str Heading(int row) const { return row == 1 ? Tr("Custom themes") : Tr("Built-in themes"); }
};

struct ThemeMenuRow {
    Str title;
    int cmdId; // zero for a heading, or a separator if title is empty
};

void BuildThemeMenuRows(Vec<ThemeMenuRow>& rows);
