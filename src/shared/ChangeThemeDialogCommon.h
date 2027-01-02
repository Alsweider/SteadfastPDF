/* Copyright 2026 the SumatraPDF project authors (see AUTHORS file).
   License: GPLv3 */

// --- constants shared by orig's and ng's ChangeThemeDialog.cpp ---

#include "ThemeEditor.h"

inline void ThemeFollowNames(StrVec& names, bool themePages) {
    if (themePages) {
        names.Append(Tr("Original colors"));
        names.Append(Tr("Interface colors"));
        names.Append(Tr("Custom page colors"));
    } else {
        names.Append(Tr("Always original colors"));
        names.Append(Tr("Use theme's page colors"));
        names.Append(Tr("Always custom page colors"));
    }
}

inline int FollowThemeToIndex(const ThemeEditor& editor) {
    return (int)editor.PageChoice();
}

inline void ChangeThemePageChoice(ThemeEditor& editor, int idx) {
    if (idx >= 0 && idx <= (int)DocumentColorChoice::Custom) {
        editor.SetPageChoice((DocumentColorChoice)idx);
    }
}

inline Str ThemeFollowHint(const ThemeEditor& editor) {
    if (editor.editThemePages) {
        if (!editor.Selected()) {
            return Tr("Select a theme to edit its page colors.");
        }
        if (editor.CanPreviewThemePages()) {
            return editor.globalChoice == DocumentColorChoice::Original
                       ? Tr("Document colors: Always original colors")
                       : Tr("Document colors: Always custom page colors");
        }
    }
    if (editor.PageChoice() == DocumentColorChoice::Custom) {
        return Tr("Only the displayed page colors change, not the file.");
    }
    if (editor.PageChoice() == DocumentColorChoice::Original) {
        return Tr("Original page colors. Pick a color to customise.");
    }
    return editor.editThemePages ? Tr("Pages use interface colors. Pick a color to customise.")
                                 : Tr("Pages use the theme colors. Pick a color to customise.");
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
    PreviewThemePages,
    Reset,
    PageText,
    PageBackground,
    ResetPageColors,
    PreserveImages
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
        case ThemeAction::PreviewThemePages:
            e->previewThemePages = !e->previewThemePages;
            break;
        case ThemeAction::Preview:
            e->preview = !e->preview;
            break;
        case ThemeAction::Reset:
            e->ResetColors();
            break;
        case ThemeAction::PageText:
        case ThemeAction::PageBackground:
            if (e->CanEditPageChoice() && IsMainWindowValidAndNotClosing(win)) {
                bool background = action == ThemeAction::PageBackground;
                auto* args = e->PagePicker(win, background);
                args->onClose =
                    MkFunc1(ThemeColorPicked, new ThemeRequest{e->BeginRequest(), false, background ? 1 : 0});
                ShowChangeColorsDialog(args);
            }
            return;
        case ThemeAction::ResetPageColors:
            e->ResetPageColors();
            break;
        case ThemeAction::PreserveImages:
            e->TogglePreserveImages();
            break;
    }
    FinishThemeAction();
}
