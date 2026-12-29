/* Copyright 2026 the SumatraPDF project authors (see AUTHORS file).
   License: GPLv3 */

// --- constants shared by orig's and ng's ChangeThemeDialog.cpp ---

inline void ThemeFollowNames(StrVec& names) {
    names.Append(Tr("Original colors"));
    names.Append(Tr("Text and page background"));
    names.Append(Tr("Recolor images too"));
}

inline int FollowThemeToIndex(DocumentColorsFollowTheme mode) {
    if (mode == DocumentColorsFollowTheme::Smart) {
        return 1;
    }
    if (mode == DocumentColorsFollowTheme::Legacy) {
        return 2;
    }
    return 0;
}

inline DocumentColorsFollowTheme FollowThemeFromIndex(int idx) {
    if (idx == 1) {
        return DocumentColorsFollowTheme::Smart;
    }
    if (idx == 2) {
        return DocumentColorsFollowTheme::Legacy;
    }
    return DocumentColorsFollowTheme::Off;
}

#include "ThemeEditor.h"

inline Str ThemeFollowHint(const ThemeEditor& editor) {
    if (editor.HasCustomPageColors()) {
        return Tr("Custom page colors in FixedPageUI take precedence.");
    }
    if (editor.follow == DocumentColorsFollowTheme::Off) {
        return Tr("The theme only changes the interface.");
    }
    if (editor.follow == DocumentColorsFollowTheme::Smart) {
        return Tr("Text and paper match the theme. Most PDF images keep their colors.");
    }
    return Tr("The theme recolors the whole page, including images.");
}

inline Color ThemeHintColor() {
    return EnsureContrastRatio(ThemeWindowDarkerTextColor(), ThemeWindowControlBackgroundColor(), 4.5f);
}

inline Str ThemeCreationHint(const ThemeEditor& editor) {
    Theme* t = editor.Selected();
    if (t && ContrastRatio(GetParsedColor(t->textColor, kColBlack),
                           GetParsedColor(t->controlBackgroundColor, kColWhite)) < 3.f) {
        return Tr("Low contrast between interface text and controls. Esc cancels the preview.");
    }
    if (editor.Custom()) {
        return Tr("Custom theme. You can rename, edit or delete it.");
    }
    if (t) {
        return Tr("Built-in theme. Editing a color automatically creates a copy.");
    }
    return editor.SystemHint();
}

// In both UIs the name and color pickers can outlive their caller.
enum class ThemeAction {
    Create,
    Duplicate,
    Rename,
    Remove,
    Color,
    Automatic,
    Controls,
    Preview,
    Reset,
    PageText,
    PageBackground,
    ResetPageColors
};
struct ThemeRequest {
    int id;
    bool create = false;
    int pageField = -1; // 0 = text, 1 = background; -1 = theme colour
};

static void FinishThemeAction(bool invalidName = false);
static ThemeEditor* ActiveThemeEditor();
static void ReturnToThemeEditor();

static void ConfirmThemeRemoval(MainWindow* win, Str question, ThemeRequest* req);

static void ThemeRemovalAnswered(ThemeRequest* req, bool confirmed) {
    auto* e = ActiveThemeEditor();
    bool valid = e && e->Accepts(req->id);
    delete req;
    if (!valid) {
        return;
    }
    if (confirmed) {
        e->Remove();
        FinishThemeAction();
    }
    ReturnToThemeEditor();
}

static void ThemeRenamed(ThemeRequest* req, Str text) {
    auto* e = ActiveThemeEditor();
    bool valid = e && e->Accepts(req->id);
    bool create = req->create;
    delete req;
    if (!valid) {
        return;
    }
    if (len(text) && (create || (e->Selected() && !str::Eq(text, e->Selected()->name)))) {
        bool ok = create ? e->CreateNamed(text) : e->Rename(text);
        FinishThemeAction(!ok);
    }
    ReturnToThemeEditor();
}

static void ThemeColorPicked(ThemeRequest* req, ChangeColorsArgs* args) {
    auto* e = ActiveThemeEditor();
    bool valid = e && e->Accepts(req->id);
    int pageField = req->pageField;
    delete req;
    if (!valid) {
        return;
    }
    if (args->didSelect) {
        if (pageField >= 0) {
            e->PickedPageColor(args, pageField == 1);
        } else {
            e->Picked(args);
        }
        FinishThemeAction();
    }
    ReturnToThemeEditor();
}

static void EditTheme(MainWindow* win, ThemeAction action) {
    auto* e = ActiveThemeEditor();
    if (!e) {
        return;
    }
    e->request = 0;
    switch (action) {
        case ThemeAction::Create:
            if (IsMainWindowValidAndNotClosing(win)) {
                ShowDocumentTextDialog(win, Tr("New theme"), Tr("Name"), e->SuggestedName(),
                                       MkFunc1(ThemeRenamed, new ThemeRequest{e->BeginRequest(), true}));
            }
            return;
        case ThemeAction::Duplicate:
            e->Duplicate();
            break;
        case ThemeAction::Rename:
            if (e->Custom() && IsMainWindowValidAndNotClosing(win)) {
                ShowDocumentTextDialog(win, Tr("Rename theme"), Tr("Name"), e->Selected()->name,
                                       MkFunc1(ThemeRenamed, new ThemeRequest{e->BeginRequest()}));
            }
            return;
        case ThemeAction::Remove:
            if (e->Custom()) {
                Str question = fmt(Tr("Delete the theme '%s'?").s, e->Selected()->name);
                ConfirmThemeRemoval(win, question, new ThemeRequest{e->BeginRequest()});
            }
            return;
        case ThemeAction::Color:
            if (e->Selected() && IsMainWindowValidAndNotClosing(win)) {
                auto* args = e->Picker(win);
                args->onClose = MkFunc1(ThemeColorPicked, new ThemeRequest{e->BeginRequest()});
                ShowChangeColorsDialog(args);
            }
            return;
        case ThemeAction::Automatic:
            e->SetColor({});
            break;
        case ThemeAction::Controls:
            e->ToggleControls();
            break;
        case ThemeAction::Preview:
            e->preview = !e->preview;
            break;
        case ThemeAction::Reset:
            e->ResetColors();
            break;
        case ThemeAction::PageText:
        case ThemeAction::PageBackground:
            if (IsMainWindowValidAndNotClosing(win)) {
                bool background = action == ThemeAction::PageBackground;
                auto* args = e->PagePicker(win, background);
                args->onClose = MkFunc1(ThemeColorPicked, new ThemeRequest{e->BeginRequest(), false, background ? 1 : 0});
                ShowChangeColorsDialog(args);
            }
            return;
        case ThemeAction::ResetPageColors:
            e->ResetPageColors();
            break;
    }
    FinishThemeAction();
}
