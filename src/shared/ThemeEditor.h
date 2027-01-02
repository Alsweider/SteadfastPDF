/* Copyright 2026 the SteadfastPDF project authors (see AUTHORS file).
   License: GPLv3 */

#include "ThemeList.h"

// The same editable fields and the same draft semantics in Classic and NG.
struct ThemeField {
    Str label;
    ParsedColor Theme::* member;
};

// Only the first four fields are required. The rest can be derived.
static constexpr int kThemeBaseColors = 4;
static const ThemeField kThemeFields[] = {
    {TrN("Interface text"), &Theme::textColor},
    {TrN("Area around pages"), &Theme::backgroundColor},
    {TrN("Control background"), &Theme::controlBackgroundColor},
    {TrN("Interface links"), &Theme::linkColor},
    {TrN("Active tab"), &Theme::activeTabBackgroundColor},
    {TrN("Inactive tab"), &Theme::inactiveTabBackgroundColor},
    {TrN("Disabled text"), &Theme::disabledTextColor},
    {TrN("Secondary text"), &Theme::darkerTextColor},
    {TrN("Hover background"), &Theme::hotBackgroundColor},
    {TrN("Borders"), &Theme::edgeColor},
    {TrN("Hover border"), &Theme::hotEdgeColor},
    {TrN("Disabled border"), &Theme::disabledEdgeColor},
    {TrN("Error background"), &Theme::errorBackgroundColor},
    {TrN("Notification background"), &Theme::notificationBackgroundColor},
    {TrN("Notification highlight"), &Theme::notificationHighlightColor},
    {TrN("Highlighted notification text"), &Theme::notificationHighlightTextColor},
    {TrN("Preview background"), &Theme::hoverPreviewBackgroundColor},
    {TrN("Preview border"), &Theme::hoverPreviewEdgeColor},
    {TrN("Tab bar background"), &Theme::tabBarBackgroundColor},
    {TrN("Active tab text"), &Theme::activeTabTextColor},
};

inline Str ThemeFieldLabel(const ThemeField& f) {
    return trans::GetTranslation(f.label);
}

struct ThemeDraft : NonCopyable {
    Theme value{};
    int source = -1; // index of a saved theme, or -1 for a new copy
    // Keep an independent starting palette only for rows that are edited.
    // The source of a duplicate can change or even be removed in this session.
    Str initialColors[dimof(kThemeFields)]{};
    bool initialControls = false;
    Str initialPageColors;
    Str initialPageText;
    Str initialPageBackground;
    bool hasInitialColors = false;

    explicit ThemeDraft(const Theme& theme, int index) : source(index) {
        value = theme;
        value.name = str::Dup(theme.name);
        value.pageColors = str::Dup(theme.pageColors);
        value.pageTextColor.s = str::Dup(theme.pageTextColor.s);
        value.pageBackgroundColor.s = str::Dup(theme.pageBackgroundColor.s);
        for (auto& f : kThemeFields) {
            (value.*f.member).s = str::Dup((theme.*f.member).s);
        }
    }

    void RememberColors() {
        if (hasInitialColors) {
            return;
        }
        initialControls = value.colorizeControls;
        initialPageColors = str::Dup(value.pageColors);
        initialPageText = str::Dup(value.pageTextColor.s);
        initialPageBackground = str::Dup(value.pageBackgroundColor.s);
        for (int i = 0; i < (int)dimof(kThemeFields); i++) {
            initialColors[i] = str::Dup((value.*kThemeFields[i].member).s);
        }
        hasInitialColors = true;
    }

    bool PageColorsChanged() const {
        return hasInitialColors &&
               (!str::EqI(initialPageColors, value.pageColors) || !str::EqI(initialPageText, value.pageTextColor.s) ||
                !str::EqI(initialPageBackground, value.pageBackgroundColor.s));
    }

    void ResetPageColors() {
        if (!hasInitialColors) {
            return;
        }
        str::ReplaceWithCopy(&value.pageColors, initialPageColors);
        SetColorText(value.pageTextColor, initialPageText);
        SetColorText(value.pageBackgroundColor, initialPageBackground);
    }

    bool ColorsChanged() const {
        if (!hasInitialColors) {
            return false;
        }
        if (initialControls != value.colorizeControls || PageColorsChanged()) {
            return true;
        }
        for (int i = 0; i < (int)dimof(kThemeFields); i++) {
            if (!str::EqI(initialColors[i], (value.*kThemeFields[i].member).s)) {
                return true;
            }
        }
        return false;
    }

    void ResetColors() {
        if (!hasInitialColors) {
            return;
        }
        value.colorizeControls = initialControls;
        ResetPageColors();
        for (int i = 0; i < (int)dimof(kThemeFields); i++) {
            SetColorText(value.*kThemeFields[i].member, initialColors[i]);
        }
    }

    ~ThemeDraft() {
        for (auto color : initialColors) {
            str::Free(color);
        }
        str::Free(initialPageColors);
        str::Free(initialPageText);
        str::Free(initialPageBackground);
        str::Free(value.name);
        str::Free(value.pageColors);
        FreeColorText(value.pageTextColor);
        FreeColorText(value.pageBackgroundColor);
        for (auto& f : kThemeFields) {
            FreeColorText(value.*f.member);
        }
    }
};

struct ThemeEditor : NonCopyable {
    Vec<ThemeDraft*> items;
    int builtins = 0;
    int steadfast = 0;
    int sel = 0; // 0 follows the OS, other rows are one-based
    int field = 0;
    bool dirty = false;
    bool preview = true;
    bool previewThemePages = false;

    bool CanPreviewThemePages() const { return editThemePages && globalChoice != DocumentColorChoice::Theme; }
    DocumentColorsFollowTheme follow = DocumentColorsFollowTheme::Off;
    Str palette;
    bool paletteChanged = false;
    // The global reading dialog and the design editor share the picker but
    // edit distinct scopes. Neither preview writes to the live settings.
    bool editThemePages = false;
    DocumentColorChoice globalChoice = DocumentColorChoice::Theme;
    bool globalChoiceChanged = false;
    bool preserveImages = true;
    bool preserveImagesChanged = false;
    Color pageText = kColBlack;
    Color pageBackground = kColWhite;
    bool pageTextChanged = false;
    bool pageBackgroundChanged = false;

    ~ThemeEditor() { Clear(); }

    void Clear() {
        for (auto* item : items) {
            delete item;
        }
        VecClear(items);
        str::Free(palette);
        palette = {};
        request = 0;
    }

    void Init(bool themePages = false) {
        Clear();
        builtins = ThemeGetCount() - len(*gSettings->themes);
        steadfast = ThemeSteadfastCount();
        for (int i = 0; i < ThemeGetCount(); i++) {
            VecAppend(items, new ThemeDraft(*ThemeAt(i), i));
        }
        sel = str::EqI(gSettings->theme, StrL("System")) ? 0 : ThemeGetCurrentIndex() + 1;
        follow = DocumentColorsFollowThemeFromString(gSettings->documentColorsFollowTheme);
        editThemePages = themePages;
        globalChoice = GlobalDocumentColorChoice();
        globalChoiceChanged = false;
        preserveImages = PreserveDocumentImages();
        preserveImagesChanged = false;
        palette = str::Dup(gSettings->customColors);
        dirty = paletteChanged = false;
        pageTextChanged = pageBackgroundChanged = false;
        preview = true;
        previewThemePages = false;
        field = 0;
    }

    int Count() const { return len(items) + 1; }

    ThemeListOrder Order() const { return {builtins, len(items) - builtins, steadfast}; }

    int SelectedRow() const { return Order().Row(sel); }

    Str RowTitle(int row) const {
        auto order = Order();
        int selection = order.Selection(row);
        return selection < 0 ? order.Heading(row) : Name(selection);
    }

    Str Name(int row) const { return row == 0 ? ThemeSystemLabel() : items[row - 1]->value.name; }

    bool Custom() const { return sel > builtins && sel < Count(); }

    Theme* Selected() const {
        if (sel <= 0 || sel >= Count()) {
            return nullptr;
        }
        return &items[sel - 1]->value;
    }

    ParsedColor* ColorField() const {
        Theme* t = Selected();
        return t ? &(t->*kThemeFields[field].member) : nullptr;
    }

    static bool ValidName(Str name) {
        if (!len(name) || name.s[0] == ' ' || name.s[len(name) - 1] == ' ') {
            return false;
        }
        for (int i = 0; i < len(name); i++) {
            if ((unsigned char)name.s[i] < 32 || name.s[i] == '[' || name.s[i] == ']') {
                return false;
            }
        }
        return true;
    }

    bool NameAvailable(Str name) const {
        if (!ValidName(name) || str::EqI(name, StrL("System")) || str::EqI(name, StrL("Darker")) ||
            str::EqI(name, StrL("Dark background Bright text"))) {
            return false;
        }
        for (auto* item : items) {
            if (str::EqI(name, item->value.name)) {
                return false;
            }
        }
        return true;
    }

    Str SuggestedName() const {
        Str base = Tr("My theme");
        Str name = base;
        for (int n = 2; !NameAvailable(name); n++) {
            name = fmt("%s (%d)", base, n);
        }
        return name;
    }

    bool CreateNamed(Str name) {
        if (!NameAvailable(name)) {
            return false;
        }
        // CreateThemeCommands always puts Light first. Ignore the runtime
        // MainWindowBackground override cached on that built-in theme.
        if (builtins == 0) {
            return false;
        }
        Theme seed = items[0]->value;
        seed.name = name;
        seed.controlBackgroundColor.wasParsed = false;
        seed.colorizeControls = false;
        seed.pageColors = StrL("original");
        seed.pageTextColor = {};
        seed.pageBackgroundColor = {};
        VecAppend(items, new ThemeDraft(seed, -1));
        sel = len(items);
        dirty = true;
        return true;
    }

    void Duplicate() {
        if (!Selected()) {
            return;
        }
        auto* copy = new ThemeDraft(*Selected(), -1);
        if (!len(copy->value.pageColors)) {
            auto choiceMode = ThemePageColorChoice(Selected(), follow != DocumentColorsFollowTheme::Off);
            Str choice = choiceMode == DocumentColorChoice::Theme ? StrL("interface") : StrL("original");
            str::ReplaceWithCopy(&copy->value.pageColors, choice);
        }
        Str base = ValidName(Selected()->name) ? Selected()->name : StrL("Custom");
        for (int n = 2;; n++) {
            Str name = fmt("%s (%d)", base, n);
            if (NameAvailable(name)) {
                str::ReplaceWithCopy(&copy->value.name, name);
                break;
            }
        }
        VecAppend(items, copy);
        sel = len(items);
        dirty = true;
    }

    bool Rename(Str name) {
        if (!Custom() || !NameAvailable(name)) {
            return false;
        }
        str::ReplaceWithCopy(&Selected()->name, name);
        dirty = true;
        return true;
    }

    void Remove() {
        if (Custom()) {
            ClearThemePreview();
            delete items[sel - 1];
            VecRemoveAt(items, sel - 1);
            // After the last custom theme disappears select the first preset.
            sel = len(items) == builtins ? 1 : std::min(sel, len(items));
            dirty = true;
        }
    }

    bool CanReset() const { return Custom() && items[sel - 1]->ColorsChanged(); }

    void ResetColors() {
        if (CanReset()) {
            items[sel - 1]->ResetColors();
        }
    }

    void SetColor(Str text) {
        if (!Selected() || (!len(text) && field < kThemeBaseColors) || str::EqI(ColorField()->s, text)) {
            return;
        }
        if (!Custom()) {
            Duplicate();
        }
        items[sel - 1]->RememberColors();
        SetColorText(*ColorField(), text);
        dirty = true;
    }

    void ToggleControls() {
        if (!Selected()) {
            return;
        }
        if (!Custom()) {
            Duplicate();
        }
        items[sel - 1]->RememberColors();
        Selected()->colorizeControls = !Selected()->colorizeControls;
        dirty = true;
    }

    // The automatic choice follows a renamed draft. If the preferred theme
    // was removed, show the same built-in fallback that a commit would use.
    ThemeDraft* SystemDraft(int source) const {
        for (auto* item : items) {
            if (item->source == source) {
                return item;
            }
        }
        if (source == ThemeModeIndex(true)) {
            for (int i = 0; i < builtins; i++) {
                if (str::Eq(items[i]->value.name, StrL("Dark"))) {
                    return items[i];
                }
            }
        }
        return builtins ? items[0] : nullptr;
    }

    Str SystemHint() const {
        auto* light = SystemDraft(ThemeModeIndex(false));
        auto* dark = SystemDraft(ThemeModeIndex(true));
        if (!light || !dark) {
            return ThemeSystemLabel();
        }
        return fmt(Tr("Light mode uses '%s', dark mode uses '%s'.").s, light->value.name, dark->value.name);
    }

    DocumentColorChoice PageChoice() const {
        if (editThemePages) {
            return ThemePageColorChoice(Selected(), follow != DocumentColorsFollowTheme::Off);
        }
        return globalChoice;
    }

    bool CanEditPageChoice() const { return !editThemePages || Selected(); }

    void SetPageChoice(DocumentColorChoice choice) {
        if (!CanEditPageChoice() || PageChoice() == choice) {
            return;
        }
        if (!editThemePages) {
            globalChoice = choice;
            globalChoiceChanged = true;
            return;
        }
        if (!Custom()) {
            Duplicate();
        }
        items[sel - 1]->RememberColors();
        Str name = choice == DocumentColorChoice::Original ? StrL("original")
                   : choice == DocumentColorChoice::Theme  ? StrL("interface")
                                                           : StrL("custom");
        str::ReplaceWithCopy(&Selected()->pageColors, name);
        dirty = true;
    }

    void TogglePreserveImages() {
        if (!editThemePages) {
            preserveImages = !preserveImages;
            preserveImagesChanged = true;
        }
    }

    Color SavedPageColor(bool background) const {
        return background ? GetParsedColor(gSettings->fixedPageUI.backgroundColor, kColWhite)
                          : GetParsedColor(gSettings->fixedPageUI.textColor, kColBlack);
    }

    Color PageColor(bool background) const {
        if (editThemePages) {
            Theme* t = Selected();
            if (!t) {
                return background ? kColWhite : kColBlack;
            }
            return background ? GetParsedColor(t->pageBackgroundColor, kColWhite)
                              : GetParsedColor(t->pageTextColor, kColBlack);
        }
        if (background ? pageBackgroundChanged : pageTextChanged) {
            return background ? pageBackground : pageText;
        }
        return SavedPageColor(background);
    }

    bool HasCustomPageColors() const { return PageColor(false) != kColBlack || PageColor(true) != kColWhite; }

    bool CanResetPageColors() const {
        if (editThemePages) {
            return Selected() && (PageChoice() != DocumentColorChoice::Original || HasCustomPageColors());
        }
        return HasCustomPageColors() || globalChoice != DocumentColorChoice::Theme || !preserveImages;
    }

    void SetPageColor(bool background, Color color) {
        if (IsSpecialColor(color)) {
            return;
        }
        // Paper and ink are RGB colours, not translucent annotations.
        color = MkRgb(GetRed(color), GetGreen(color), GetBlue(color));
        if (editThemePages) {
            if (!Selected() || (color == PageColor(background) && PageChoice() == DocumentColorChoice::Custom)) {
                return;
            }
            SetPageChoice(DocumentColorChoice::Custom);
            if (!Custom()) {
                Duplicate();
            }
            items[sel - 1]->RememberColors();
            SetColorText(background ? Selected()->pageBackgroundColor : Selected()->pageTextColor,
                         SerializeColorTemp(color));
            dirty = true;
            return;
        }
        globalChoice = DocumentColorChoice::Custom;
        globalChoiceChanged = true;
        if (background) {
            pageBackground = color;
            pageBackgroundChanged = color != SavedPageColor(true);
        } else {
            pageText = color;
            pageTextChanged = color != SavedPageColor(false);
        }
    }

    void ResetPageColors() {
        if (editThemePages) {
            if (!CanResetPageColors()) {
                return;
            }
            SetPageChoice(DocumentColorChoice::Original);
            if (!Custom()) {
                Duplicate();
            }
            items[sel - 1]->RememberColors();
            SetColorText(Selected()->pageTextColor, {});
            SetColorText(Selected()->pageBackgroundColor, {});
            dirty = true;
            return;
        }
        // Reset only personal reading preferences, never any saved design.
        pageText = kColBlack;
        pageBackground = kColWhite;
        pageTextChanged = pageText != SavedPageColor(false);
        pageBackgroundChanged = pageBackground != SavedPageColor(true);
        globalChoice = DocumentColorChoice::Theme;
        globalChoiceChanged = true;
        preserveImages = true;
        preserveImagesChanged = true;
    }

    Str PageColorLabel(bool background) const {
        return fmt("%s: %s", background ? Tr("Custom page background") : Tr("Custom page text"),
                   SerializeColorTemp(PageColor(background)));
    }

    void PreviewPageColors() {
        if (preview) {
            SetDialogDocumentColorsPreview(follow);
            SetThemePageColorsPreview(pageText, pageBackground, pageTextChanged, pageBackgroundChanged);
            SetDocumentColorChoicesPreview(globalChoiceChanged ? (int)globalChoice : -1,
                                           preserveImagesChanged ? (int)preserveImages : -1,
                                           CanPreviewThemePages() && previewThemePages);
        } else {
            ClearDialogDocumentColorsPreview();
            ClearThemePageColorsPreview();
            ClearDocumentColorChoicesPreview();
        }
    }

    void Preview(bool followOnly) {
        if (!preview) {
            Cancel();
            return;
        }
        PreviewPageColors();
        if (!followOnly) {
            int idx = sel - 1;
            Theme* t = Selected();
            if (!sel) {
                if (auto* draft = SystemDraft(ThemeSystemIndex())) {
                    idx = draft->source;
                    t = &draft->value;
                }
            }
            if (t) {
                PreviewTheme(t, idx);
            } else {
                ClearThemePreview();
            }
        }
    }

    void Cancel() {
        ClearDialogDocumentColorsPreview();
        ClearThemePageColorsPreview();
        ClearDocumentColorChoicesPreview();
        ClearThemePreview();
    }
    // Never let a late callback from a modeless picker edit another row
    // or a newly opened editor.
    int request = 0;
    int requestSel = 0;
    int requestField = 0;

    int BeginRequest() {
        static int next = 0;
        requestSel = sel;
        requestField = field;
        return request = ++next;
    }

    bool Accepts(int id) const { return request == id && requestSel == sel && requestField == field; }

    ChangeColorsArgs* Picker(MainWindow* win) {
        auto* args = new ChangeColorsArgs();
        args->win = win;
        args->title = Tr("Edit color");
        args->color = GetParsedColor(*ColorField(), GetParsedColor(Selected()->controlBackgroundColor, kColWhite));
        ParseColorList(palette, args->colors, 13);
        return args;
    }

    ChangeColorsArgs* PagePicker(MainWindow* win, bool background) {
        auto* args = new ChangeColorsArgs();
        args->win = win;
        args->title = background ? Tr("Custom page background") : Tr("Custom page text");
        args->color = PageColor(background);
        ParseColorList(palette, args->colors, 13);
        return args;
    }

    void PickedPageColor(ChangeColorsArgs* args, bool background) {
        SetPageColor(background, args->color);
        if (args->colorsChanged) {
            str::ReplaceWithCopy(&palette, SerializeColorList(args->colors));
            paletteChanged = true;
        }
    }

    void Picked(ChangeColorsArgs* args) {
        if (args->color != kColorUnset) {
            SetColor(SerializeColorTemp(args->color));
        } else if (field >= kThemeBaseColors) {
            SetColor({});
        }
        if (args->colorsChanged) {
            str::ReplaceWithCopy(&palette, SerializeColorList(args->colors));
            paletteChanged = dirty = true;
        }
    }

    Str ColorLabel() const {
        auto* color = ColorField();
        if (!color) {
            return StrL("-");
        }
        return len(color->s) ? color->s : Tr("Pick color...");
    }

    void RemapPreference(Str& pref) {
        for (int i = builtins; i < ThemeGetCount(); i++) {
            if (str::EqI(ThemeAt(i)->name, pref)) {
                for (auto* item : items) {
                    if (item->source == i) {
                        str::ReplaceWithCopy(&pref, item->value.name);
                        return;
                    }
                }
                str::Free(pref);
                pref = {};
                return;
            }
        }
    }

    void Commit(bool followOnly) {
        ClearDialogDocumentColorsPreview();
        ClearThemePageColorsPreview();
        ClearDocumentColorChoicesPreview();
        SetDocumentColorsFollowTheme(follow);
        if (globalChoiceChanged) {
            Str source = globalChoice == DocumentColorChoice::Original ? StrL("original")
                         : globalChoice == DocumentColorChoice::Custom ? StrL("custom")
                                                                       : StrL("theme");
            str::ReplaceWithCopy(&gSettings->documentColorSource, source);
        }
        if (preserveImagesChanged) {
            str::ReplaceWithCopy(&gSettings->documentImageColors, preserveImages ? StrL("preserve") : StrL("recolor"));
            SetPreservePdfImagesInDarkMode(preserveImages);
        }
        if (pageTextChanged) {
            SetColorText(gSettings->fixedPageUI.textColor, SerializeColorTemp(pageText));
        }
        if (pageBackgroundChanged) {
            SetColorText(gSettings->fixedPageUI.backgroundColor, SerializeColorTemp(pageBackground));
        }
        if (paletteChanged) {
            str::ReplaceWithCopy(&gSettings->customColors, palette);
        }
        if (!followOnly && dirty) {
            ClearThemePreview();
            RemapPreference(gSettings->lastLightTheme);
            RemapPreference(gSettings->lastDarkTheme);
            str::ReplaceWithCopy(&gSettings->theme, sel ? Name(sel) : StrL("System"));
            auto* old = AllocStruct<Themes>();
            old->themes = gSettings->themes;
            gSettings->themes = new Vec<Theme*>();
            for (int i = builtins; i < len(items); i++) {
                ThemeDraft copy(items[i]->value, -1);
                Theme* t = AllocStruct<Theme>();
                *t = copy.value;
                copy.value = {};
                VecAppend(*gSettings->themes, t);
            }
            // Refresh the command table, menu and theme pointers before releasing
            // any custom theme the old table might still reference.
            RebuildSettingsCommands();
            SetCurrentThemeFromSettings();
            SumatraUpdateTheme();
            FreeParsedThemes(old);
            return;
        }
        if (!followOnly) {
            SetTheme(sel ? Name(sel) : StrL("System"));
        }
    }
};
