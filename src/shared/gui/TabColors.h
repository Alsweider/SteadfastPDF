/* Copyright 2026 the SumatraPDF project authors (see AUTHORS file).
   License: Simplified BSD (see COPYING.BSD) */

inline Color TabTextColorForBackground(Color text, Color tabBg, Color activeText = kColorUnset) {
    if (!IsSpecialColor(activeText)) {
        return activeText;
    }
    constexpr int kMinLightnessDifference = 80;
    if (abs((int)GetLightness(text) - (int)GetLightness(tabBg)) >= kMinLightnessDifference) {
        return text;
    }
    return IsLightColor(tabBg) ? kColBlack : kColWhite;
}

// Tint the mark with the title color, including on custom-colored tabs.
constexpr int kTabIndicatorInset = 6;
constexpr int kTabIndicatorThickness = 2;

inline Color ActiveTabIndicatorColor(Color text, Color tabBg) {
    return EnsureContrastRatio(BlendOver(text, tabBg, 112), tabBg, 2.2f);
}

// A short divider between adjacent inactive tabs.
constexpr int kTabSeparatorInset = 4;

inline Color TabSeparatorColor(Color text, Color tabBg) {
    return EnsureContrastRatio(BlendOver(text, tabBg, 104), tabBg, 1.8f);
}
