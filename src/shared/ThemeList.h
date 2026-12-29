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

// Steadfast presets are appended after the classic built-ins. The command
// and settings order stays unchanged; only the two visible lists are grouped.
int ThemeSteadfastCount();

struct ThemeListOrder {
    int builtins;
    int custom;
    int steadfast;

    int GroupSize(int group) const {
        return group == 0 ? custom : group == 1 ? steadfast : builtins - steadfast;
    }

    int GroupFirst(int group) const {
        return group == 0 ? builtins + 1 : group == 1 ? builtins - steadfast + 1 : 1;
    }

    int Count() const {
        int n = 1;
        for (int group = 0; group < 3; group++) {
            int size = GroupSize(group);
            if (size) {
                n += size + 1;
            }
        }
        return n;
    }

    // Selection 0 follows the OS; the remaining selections are one-based
    // indexes into the unchanged theme table.
    int Row(int sel) const {
        if (!sel) {
            return 0;
        }
        int row = 1;
        for (int group = 0; group < 3; group++) {
            int size = GroupSize(group);
            if (!size) {
                continue;
            }
            int first = GroupFirst(group);
            if (sel >= first && sel < first + size) {
                return row + 1 + sel - first;
            }
            row += size + 1;
        }
        return -1;
    }

    // Group headings are not selections. Keyboard navigation skips them.
    int Selection(int row, int direction = 0) const {
        if (row < 0 || row >= Count()) {
            return -1;
        }
        if (!row) {
            return 0;
        }
        int firstRow = 1;
        for (int group = 0; group < 3; group++) {
            int size = GroupSize(group);
            if (!size) {
                continue;
            }
            if (row == firstRow) {
                return direction ? Selection(row + direction) : -1;
            }
            if (row <= firstRow + size) {
                return GroupFirst(group) + row - firstRow - 1;
            }
            firstRow += size + 1;
        }
        return -1;
    }

    Str Heading(int row) const {
        int firstRow = 1;
        for (int group = 0; group < 3; group++) {
            int size = GroupSize(group);
            if (!size) {
                continue;
            }
            if (row == firstRow) {
                if (group == 0) {
                    return Tr("Custom themes");
                }
                if (group == 1) {
                    return Tr("Steadfast themes");
                }
                return Tr("Classic themes");
            }
            firstRow += size + 1;
        }
        return {};
    }
};

struct ThemeMenuRow {
    Str title;
    int cmdId; // zero for a heading, or a separator if title is empty
};

void BuildThemeMenuRows(Vec<ThemeMenuRow>& rows);
