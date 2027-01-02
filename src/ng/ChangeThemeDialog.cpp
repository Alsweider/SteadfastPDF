/* Copyright 2022 the SumatraPDF project authors (see AUTHORS file).
   License: GPLv3 */

// ng: orig's ChangeThemeDialog.cpp is a WS_POPUPWINDOW placed beside the main
// window so the page stays visible while the theme is previewed. On wasm this
// is a gpui Dialog with the same rows: the theme list
// ("Follow Windows" first), the "Document colors follow theme" label and its
// drop-down, and Cancel / Change. The 300 ms preview debounce is orig's, run
// off the shell's tick instead of a WM_TIMER.

#include "gui/GpuiBridge.h"
#include "VirtKeys.h"
#include "base/UITask.h"
#if OS_WIN
#include "base/Win.h"
#endif

#include "gui/UIModels.h"

#include "Settings.h"
#include "AppSettings.h"
#include "DocController.h"
#include "EngineBase.h"
#include "MainWindow.h"
#include "Theme.h"
#include "PdfDarkMode.h"
#include "SumatraConfig.h"
#include "SumatraPDF.h"
#include "Translations.h"
#include "gui/Dpi.h"
#include "gui/AppShell.h"
#include "gui/DialogWidgets.h"
#include "gui/ToolWindow.h"
#include "SumatraDialogs.h"
#include "shared/PdfToolsCommon.h"
#include "AppHelpersCommon.h"
#include "ChangeThemeDialogCommon.h"

#include "SumatraLog.h"

static constexpr int kThemePreviewDebounceMs = 300;
static constexpr float kThemeListMinDy = 180;
static constexpr float kThemeListMaxDy = 16 * kDlgListRowDy;

struct ChangeThemeDlg {
    MainWindow* win = nullptr;
    bool visible = false;
    bool invalidName = false;
    bool documentColorsFollowThemeOnly = false;
    ThemeEditor editor;
    DialogSelect ddColor;
    int previewMs = -1;
    int focusRequest = 0;
    DialogSelect ddFollow;
    float scrollY = 0;
    // orig's window, where the platform can have one (gui/ToolWindow.h);
    // null: a dialog in the frame
    ToolWindow* tw = nullptr;
};

static ChangeThemeDlg gChangeTheme;

static void ChangeThemeOpenToolWindow(MainWindow* win);

struct ChangeThemeView {
    static void OnEdit(ChangeThemeView*, gp::Ctx*, const gp::ClickEvent*, int64_t);
    static void OnApply(ChangeThemeView*, gp::Ctx*, const gp::ClickEvent*);
    static void OnOk(ChangeThemeView* self, gp::Ctx* cx, const gp::ClickEvent*);
    static void OnCancel(ChangeThemeView* self, gp::Ctx* cx, const gp::ClickEvent*);
    static void OnRowClick(ChangeThemeView* self, gp::Ctx* cx, const gp::ClickEvent* ev, int64_t idx);
    static void OnScroll(ChangeThemeView* self, gp::Ctx* cx, const gp::ScrollEvent* ev);
};

static gp::Entity<ChangeThemeView> gChangeThemeView;

// the dialog in the frame; a window of its own is not the frame's business
bool IsChangeThemeDialogVisible() {
    return gChangeTheme.visible && !gChangeTheme.tw;
}

// orig's layout: the themes (16 rows at most), a hairline, the drop-down's
// line, the footer
constexpr int kThemeDlgDx = 540;
constexpr int kThemeListRows = 8;
constexpr float kThemeComboDx = 250;

// the height of the list's view
static float ThemeListViewDy() {
    int n = gChangeTheme.editor.Order().Count();
    if (gChangeTheme.tw) {
        return (float)std::min(n, kThemeListRows) * kDlgListRowDy;
    }
    return DialogListViewDy(n, kDlgListRowDy, kThemeListMinDy, kThemeListMaxDy, 0);
}

// closes the window or the dialog without touching the settings
static void ChangeThemeHide() {
    gChangeTheme.visible = false;
    gChangeTheme.previewMs = -1;
    if (gChangeTheme.tw) {
        ToolWindowClose(gChangeTheme.tw);
        gChangeTheme.tw = nullptr;
    }
}

// orig's PreviewDocumentColors
static void PreviewDocumentColors() {
    UpdateDocumentColors();
    MainWindow* win = gChangeTheme.win;
    if (IsMainWindowValidAndNotClosing(win)) {
        win->RedrawAll(true);
    }
}

void CloseChangeThemeDialog() {
    if (!gChangeTheme.visible) {
        return;
    }
    ChangeThemeHide();
    gChangeTheme.editor.Cancel();
    PreviewDocumentColors();
    gChangeTheme.ddFollow.Free();
    if (!gChangeTheme.documentColorsFollowThemeOnly) {
        gChangeTheme.ddColor.Free();
    }
    gChangeTheme.editor.Clear();
    AppShellInvalidate(gChangeTheme.win);
}

// orig's ApplyPreview: live-preview the list's current theme
static void ApplyPreview() {
    gChangeTheme.previewMs = -1;
    gChangeTheme.editor.Preview(gChangeTheme.documentColorsFollowThemeOnly);
    PreviewDocumentColors();
}

// orig arrows through the list without rebuilding the chrome on every item
static void SchedulePreview() {
    gChangeTheme.previewMs = kThemePreviewDebounceMs;
}

void ChangeThemePreviewTick(int ms) {
    if (!gChangeTheme.visible || gChangeTheme.previewMs < 0) {
        return;
    }
    gChangeTheme.previewMs -= ms;
    if (gChangeTheme.previewMs > 0) {
        return;
    }
    ApplyPreview();
    AppShellInvalidate(gChangeTheme.win);
}

// orig's ChangeThemeWnd::OnChange
void ChangeThemeOk() {
    if (!gChangeTheme.visible) {
        return;
    }
    ChangeThemeHide();
    gChangeTheme.editor.Commit(gChangeTheme.documentColorsFollowThemeOnly);
    ScheduleSaveSettings();
    PreviewDocumentColors();
    gChangeTheme.ddFollow.Free();
    if (!gChangeTheme.documentColorsFollowThemeOnly) {
        gChangeTheme.ddColor.Free();
    }
    gChangeTheme.editor.Clear();
    AppShellInvalidate(gChangeTheme.win);
}

// what orig's ListBox does when its selection changes
static void ScrollSelIntoView() {
    int n = gChangeTheme.editor.Order().Count();
    gChangeTheme.scrollY =
        DialogScrollToRow(gChangeTheme.scrollY, gChangeTheme.editor.SelectedRow(), n, kDlgListRowDy, ThemeListViewDy());
}

static void ThemeSelect(int row) {
    auto& editor = gChangeTheme.editor;
    int sel = editor.Order().Selection(row, row > editor.SelectedRow() ? 1 : -1);
    if (sel < 0) {
        return;
    }
    gChangeTheme.editor.request = 0;
    gChangeTheme.editor.sel = sel;
    if (gChangeTheme.ddFollow.app) {
        gChangeTheme.ddFollow.SetSel(gChangeTheme.ddFollow.app, FollowThemeToIndex(gChangeTheme.editor));
    } else {
        gChangeTheme.ddFollow.sel = FollowThemeToIndex(gChangeTheme.editor);
    }
    ScrollSelIntoView();
    SchedulePreview();
    AppShellInvalidate(gChangeTheme.win);
}

static bool ThemeMoveSelection(int dir) {
    if (!gChangeTheme.visible || gChangeTheme.documentColorsFollowThemeOnly) {
        return false;
    }
    int n = gChangeTheme.editor.Order().Count();
    int row = gChangeTheme.editor.SelectedRow();
    ThemeSelect((row + dir + n) % n);
    return true;
}

// the frame's Up / Down
bool ChangeThemeMoveSelection(int dir) {
    return !gChangeTheme.tw && ThemeMoveSelection(dir);
}

void ChangeThemeView::OnApply(ChangeThemeView*, gp::Ctx* cx, const gp::ClickEvent*) {
    auto& ed = gChangeTheme.editor;
    int field = ed.field;
    bool previewEnabled = ed.preview;
    gChangeTheme.previewMs = -1;
    ed.Commit(false);
    ScheduleSaveSettings();
    ed.Init(true);
    gChangeTheme.ddFollow.SetSel(cx->app, FollowThemeToIndex(ed));
    ed.field = field;
    ed.preview = previewEnabled;
    ed.PreviewPageColors();
    gChangeTheme.invalidName = false;
    ScrollSelIntoView();
    PreviewDocumentColors();
    gp::Notify(cx);
    AppShellInvalidate(gChangeTheme.win);
}

void ChangeThemeView::OnOk(ChangeThemeView*, gp::Ctx* cx, const gp::ClickEvent*) {
    ChangeThemeOk();
    gp::Notify(cx);
}

void ChangeThemeView::OnCancel(ChangeThemeView*, gp::Ctx* cx, const gp::ClickEvent*) {
    CloseChangeThemeDialog();
    gp::Notify(cx);
}

void ChangeThemeView::OnRowClick(ChangeThemeView*, gp::Ctx* cx, const gp::ClickEvent* ev, int64_t idx) {
    gChangeTheme.editor.request = 0;
    gChangeTheme.editor.sel = (int)idx;
    gChangeTheme.ddFollow.SetSel(cx->app, FollowThemeToIndex(gChangeTheme.editor));
    SchedulePreview();
    gp::Notify(cx);
}

void ChangeThemeView::OnScroll(ChangeThemeView*, gp::Ctx* cx, const gp::ScrollEvent* ev) {
    gChangeTheme.scrollY = ev->offsetY;
    gp::Notify(cx);
    AppShellInvalidate(gChangeTheme.win);
}

// --- a window of its own (Windows) ------------------------------------------

static Str ChangeThemeToolTitle() {
    return gChangeTheme.documentColorsFollowThemeOnly ? Tr("Document colors") : Tr("Edit themes");
}

static ThemeEditor* ActiveThemeEditor() {
    return gChangeTheme.visible ? &gChangeTheme.editor : nullptr;
}

static void ReturnToThemeEditor() {
    gChangeTheme.focusRequest = gChangeTheme.editor.request;
    uitask::Post(MkFunc0Void([] {
                     auto& dlg = gChangeTheme;
                     if (dlg.visible && dlg.focusRequest && dlg.editor.request == dlg.focusRequest) {
                         dlg.editor.request = 0;
                         if (dlg.tw) {
                             ToolWindowActivate(dlg.tw);
                         }
                     }
                 }),
                 "ReturnToThemeEditor");
}

static void OnThemeRemovalChoice(ThemeRequest* req, int choice) {
    ThemeRemovalAnswered(req, choice == MbRetOk);
}

static void ConfirmThemeRemoval(MainWindow* win, Str question, ThemeRequest* req) {
    MsgBoxLabeled(win, question, Tr("Delete theme?"), MbOkCancel | MbIconWarning, Tr("Delete theme"), Tr("Cancel"),
                  MkFunc1(OnThemeRemovalChoice, req));
}

static void FinishThemeAction(bool invalidName) {
    auto& dlg = gChangeTheme;
    dlg.invalidName = invalidName;
    auto* app = dlg.win && dlg.win->gpuiWin ? dlg.win->gpuiWin->app : nullptr;
    if (app) {
        if (!dlg.documentColorsFollowThemeOnly) {
            dlg.ddColor.SetSel(app, dlg.editor.field);
        }
        dlg.ddFollow.SetSel(app, FollowThemeToIndex(dlg.editor));
    }
    ScrollSelIntoView();
    ApplyPreview();
    AppShellInvalidate(dlg.win);
}

void ChangeThemeView::OnEdit(ChangeThemeView*, gp::Ctx* cx, const gp::ClickEvent*, int64_t action) {
    EditTheme(gChangeTheme.win, (ThemeAction)action);
    gp::Notify(cx);
}

static constexpr float kThemeHintDy = kToolDlgTextFontPx + 6;

static gp::El* ThemeHint(gp::Ctx* cx, Str text) {
    return gp::Div(cx->a)
        ->W(gp::kFill)
        ->H(kThemeHintDy)
        ->Shrink0()
        ->PadX(kToolDlgPadDx)
        ->Child(gp::TextEl(cx->a, ToGpui(text))->Font(kToolDlgTextFontPx)->Fg(ToGpui(ThemeHintColor()))->Truncate());
}

static void BuildThemeEditor(gp::Ctx* cx, gp::El* col) {
    auto& dlg = gChangeTheme;
    auto& ed = dlg.editor;
    auto listen = [](ThemeAction action) {
        return gp::ListenTo(gChangeThemeView, &ChangeThemeView::OnEdit, (intptr_t)action);
    };
    if (dlg.ddColor.PollChanged(cx->app) && dlg.ddColor.sel >= 0 && dlg.ddColor.sel < (int)dimof(kThemeFields)) {
        ed.field = dlg.ddColor.sel;
        ed.request = 0;
    }
    auto row = [cx] {
        return gp::Div(cx->a)
            ->FlexRow()
            ->ItemsCenter()
            ->W(gp::kFill)
            ->H(kToolDlgLineDy)
            ->Shrink0()
            ->PadX(kToolDlgPadDx)
            ->Gap(4);
    };
    Theme* t = ed.Selected();
    col->Child(row()
                   ->Child(DlgGhostButton(cx, GStrL("theme-create"), Tr("New..."), listen(ThemeAction::Create)))
                   ->Child(DlgGhostButton(cx, GStrL("theme-copy"), Tr("Duplicate"), listen(ThemeAction::Duplicate), !t))
                   ->Child(DlgGhostButton(cx, GStrL("theme-rename"), Tr("Rename..."), listen(ThemeAction::Rename),
                                          !ed.Custom()))
                   ->Child(DlgGhostButton(cx, GStrL("theme-remove"), Tr("Delete theme"), listen(ThemeAction::Remove),
                                          !ed.Custom()))
                   ->Child(gp::Div(cx->a)->Flex1())
                   ->Child(DlgGhostButton(cx, GStrL("theme-reset"), Tr("Reset colors"), listen(ThemeAction::Reset),
                                          !ed.CanReset())));
    col->Child(ThemeHint(cx, dlg.invalidName ? Tr("Choose a valid, unique theme name.") : ThemeCreationHint(ed)));
    col->Child(row()
                   ->Child(dlg.ddColor.Build(cx, StrL("theme-field"), 265))
                   ->Child(DlgFilledButton(cx, GStrL("theme-color"), ed.ColorLabel(), listen(ThemeAction::Color), !t))
                   ->Child(DlgGhostButton(cx, GStrL("theme-auto"), Tr("Automatic"), listen(ThemeAction::Automatic),
                                          !t || ed.field < kThemeBaseColors || !len(ed.ColorField()->s))));
    col->Child(
        row()
            ->Child(DlgCheck(cx, StrL("theme-controls"), Tr("Color controls"), t && t->colorizeControls,
                             listen(ThemeAction::Controls), DlgCheckKind::Checkbox, !t))
            ->Child(gp::Div(cx->a)->Flex1())
            ->Child(DlgCheck(cx, StrL("theme-preview"), Tr("Preview"), ed.preview, listen(ThemeAction::Preview))));
    col->Child(DlgHairline(cx));
}

static gp::El* ChangeThemeColumn(gp::Ctx* cx) {
    // orig's OnDocumentColorsFollowThemeChanged
    if (gChangeTheme.ddFollow.PollChanged(cx->app)) {
        gChangeTheme.editor.request = 0;
        ChangeThemePageChoice(gChangeTheme.editor, gChangeTheme.ddFollow.sel);
        FinishThemeAction();
    }
    gp::El* col = gp::Div(cx->a)->FlexCol()->W(gp::kFill);
    if (!gChangeTheme.documentColorsFollowThemeOnly) {
        gp::El* list = gp::Div(cx->a)
                           ->Id(GStrL("theme-list"))
                           ->FlexCol()
                           ->W(gp::kFill)
                           ->H(ThemeListViewDy())
                           ->Shrink0()
                           ->ScrollY(gChangeTheme.scrollY)
                           ->ScrollFromPath()
                           ->OnScroll(gp::ListenTo(gChangeThemeView, &ChangeThemeView::OnScroll));
        auto& editor = gChangeTheme.editor;
        auto order = editor.Order();
        for (int row = 0; row < order.Count(); row++) {
            int sel = order.Selection(row);
            if (sel < 0) {
                list->Child(gp::Div(cx->a)
                                ->FlexCol()
                                ->W(gp::kFill)
                                ->H(kDlgListRowDy)
                                ->Shrink0()
                                ->Child(DlgHairline(cx))
                                ->Child(gp::TextEl(cx->a, ToGpui(order.Heading(row)))
                                            ->Font(kToolDlgTextFontPx)
                                            ->Semibold()
                                            ->Fg(ToGpui(ThemeHintColor()))
                                            ->Truncate()
                                            ->PadX(8)));
                continue;
            }
            auto* entry = DlgListRow(cx, fmt("theme-row-%d", sel), editor.Name(sel), sel == editor.sel,
                                     gp::ListenTo(gChangeThemeView, &ChangeThemeView::OnRowClick, (intptr_t)sel));
            if (sel && order.custom) {
                entry->PadX(20);
            }
            list->Child(entry);
        }
        col->Child(DlgListBox(cx, list));
        col->Child(DlgHairline(cx));
        BuildThemeEditor(cx, col);
    }

    // whether the document's colors follow: the label muted, the drop-down
    Color colMuted = ThemeWindowTextDisabledColor();
    col->Child(gp::Div(cx->a)
                   ->FlexRow()
                   ->ItemsCenter()
                   ->W(gp::kFill)
                   ->H(kToolDlgLineDy)
                   ->Shrink0()
                   ->PadX(kToolDlgPadDx)
                   ->Gap(kToolDlgGapDx)
                   ->Child(gp::TextEl(cx->a, ToGpui(gChangeTheme.documentColorsFollowThemeOnly
                                                        ? Tr("Document colors for all themes")
                                                        : Tr("Document colors in this theme")))
                               ->Font(kToolDlgTextFontPx)
                               ->Fg(ToGpui(colMuted))
                               ->Truncate()
                               ->MinW(0))
                   ->Child(gp::Div(cx->a)->Flex1())
                   ->Child(gChangeTheme.ddFollow.Build(cx, StrL("theme-follow"), kThemeComboDx,
                                                       !gChangeTheme.editor.CanEditPageChoice())));
    auto listen = [](ThemeAction action) {
        return gp::ListenTo(gChangeThemeView, &ChangeThemeView::OnEdit, (intptr_t)action);
    };
    auto& ed = gChangeTheme.editor;
    col->Child(gp::Div(cx->a)
                   ->FlexRow()
                   ->ItemsCenter()
                   ->W(gp::kFill)
                   ->H(kToolDlgLineDy)
                   ->Shrink0()
                   ->PadX(kToolDlgPadDx)
                   ->Gap(4)
                   ->Child(DlgFilledButton(cx, GStrL("theme-page-text"), ed.PageColorLabel(false),
                                           listen(ThemeAction::PageText), !ed.CanEditPageChoice()))
                   ->Child(DlgFilledButton(cx, GStrL("theme-page-background"), ed.PageColorLabel(true),
                                           listen(ThemeAction::PageBackground), !ed.CanEditPageChoice()))
                   ->Child(gp::Div(cx->a)->Flex1())
                   ->Child(DlgGhostButton(cx, GStrL("theme-page-reset"), Tr("Reset"),
                                          listen(ThemeAction::ResetPageColors), !ed.CanResetPageColors())));
    col->Child(ThemeHint(cx, ThemeFollowHint(ed)));
    if (ed.CanPreviewThemePages()) {
        col->Child(
            gp::Div(cx->a)
                ->FlexRow()
                ->ItemsCenter()
                ->W(gp::kFill)
                ->H(kToolDlgLineDy)
                ->PadX(kToolDlgPadDx)
                ->Child(DlgCheck(cx, StrL("theme-preview-pages"), Tr("Preview theme page colors"), ed.previewThemePages,
                                 listen(ThemeAction::PreviewThemePages), DlgCheckKind::Checkbox, !ed.preview)));
    }
    if (gChangeTheme.documentColorsFollowThemeOnly) {
        col->Child(gp::Div(cx->a)
                       ->FlexRow()
                       ->ItemsCenter()
                       ->W(gp::kFill)
                       ->H(kToolDlgLineDy)
                       ->PadX(kToolDlgPadDx)
                       ->Child(DlgCheck(cx, StrL("theme-preserve-images"),
                                        Tr("Preserve image colors in dark pages where possible"), ed.preserveImages,
                                        listen(ThemeAction::PreserveImages))));
    }
    // Enter runs Change, so it is drawn as the default button
    auto* apply = gChangeTheme.documentColorsFollowThemeOnly
                      ? nullptr
                      : DlgGhostButton(cx, GStrL("theme-apply"), Tr("Apply"),
                                       gp::ListenTo(gChangeThemeView, &ChangeThemeView::OnApply));
    col->Child(DlgFooter(cx, Tr("OK"), gp::ListenTo(gChangeThemeView, &ChangeThemeView::OnOk),
                         gp::ListenTo(gChangeThemeView, &ChangeThemeView::OnCancel), apply));
    return col->Bg(ToGpui(ThemeWindowControlBackgroundColor()));
}

static gp::El* ChangeThemeToolBuild(MainWindow*, gp::Ctx* cx) {
    if (!gChangeTheme.visible || !gChangeTheme.tw) {
        return nullptr;
    }
    if (!gChangeThemeView.IsValid()) {
        gChangeThemeView = gp::EntityNewState<ChangeThemeView>(cx->app);
    }
    return gp::Div(cx->a)->FlexCol()->W(gp::kFill)->Flex1()->MinH(0)->Child(ChangeThemeColumn(cx));
}

// orig's closeOnEsc (which cancels), Enter for the default button, and the
// list's keys
static bool ChangeThemeToolOnKey(MainWindow*, gp::Ctx*, const gp::KeyEvent* ev) {
    if (!gChangeTheme.visible) {
        return false;
    }
    if (ev->vk == VK_ESCAPE) {
        CloseChangeThemeDialog();
        return true;
    }
    if (ev->vk == VK_RETURN) {
        ChangeThemeOk();
        return true;
    }
    if (gChangeTheme.documentColorsFollowThemeOnly || ev->ctrl || ev->alt) {
        return false;
    }
    int n = gChangeTheme.editor.Order().Count();
    int page = std::max(std::min(n, kThemeListRows) - 1, 1);
    int sel = gChangeTheme.editor.SelectedRow();
    switch (ev->vk) {
        case VK_UP:
            return ThemeMoveSelection(-1);
        case VK_DOWN:
            return ThemeMoveSelection(1);
        case VK_PRIOR:
            ThemeSelect(std::max(sel - page, 0));
            return true;
        case VK_NEXT:
            ThemeSelect(std::min(sel + page, n - 1));
            return true;
        case VK_HOME:
            ThemeSelect(0);
            return true;
        case VK_END:
            ThemeSelect(n - 1);
            return true;
    }
    return false;
}

// orig's window has no owner: it stays when the main window it was opened
// from closes
static void ChangeThemeToolOnOwnerClosed(MainWindow* newOwner) {
    gChangeTheme.win = newOwner;
}

// the caption's close box cancels, as orig's OnClose
static void ChangeThemeToolOnClosed(MainWindow*) {
    gChangeTheme.tw = nullptr;
    CloseChangeThemeDialog();
}

// orig's PositionDialog: beside the main window, so the theme being previewed
// stays visible: on whichever side has room (the roomier one if both do), at
// the right edge of the work area if neither does; vertically centered on it
static void ChangeThemeOpenToolWindow(MainWindow* win) {
    if (gChangeTheme.tw || !ToolWindowsAvailable()) {
        return;
    }
    // orig: WS_POPUPWINDOW | WS_CAPTION, no owner
    ToolWindowDesc desc;
    desc.name = "changetheme";
    desc.title = ChangeThemeToolTitle;
    desc.frame = ToolWinFrame::Caption;
    desc.owner = ToolWinOwner::TopLevel;
    desc.build = ChangeThemeToolBuild;
    desc.onKey = ChangeThemeToolOnKey;
    desc.onClosed = ChangeThemeToolOnClosed;
    desc.onOwnerClosed = ChangeThemeToolOnOwnerClosed;
    // the drop-down's line and the footer, the list over them
    int n = gChangeTheme.editor.Order().Count();
    float clientDy = kThemeHintDy + 2 * kToolDlgLineDy + 2 * kToolDlgFootPadDy + kDlgBtnDy;
    if (gChangeTheme.documentColorsFollowThemeOnly) {
        clientDy += kToolDlgLineDy;
    } else {
        if (gChangeTheme.editor.CanPreviewThemePages()) {
            clientDy += kToolDlgLineDy;
        }
        clientDy += kThemeHintDy + 3 * kToolDlgLineDy + (float)std::min(n, kThemeListRows) * kDlgListRowDy +
                    2 * kToolDlgFilesPadDy + 1;
    }
    Size size = ToolWindowOuterSize(desc, win, Size(kThemeDlgDx, (int)(clientDy + 0.5f)));

    Rect rRelative = AppShellWindowScreenRect(win);
    Rect work = AppShellWorkArea(win);
    int gap = MulDiv(8, std::max(AppShellWindowDpi(win), 96), 96);
    int spaceLeft = rRelative.x - work.x;
    int spaceRight = work.Right() - rRelative.Right();
    bool fitsLeft = spaceLeft >= size.dx + gap;
    bool fitsRight = spaceRight >= size.dx + gap;
    int x;
    if (fitsRight && (!fitsLeft || spaceRight >= spaceLeft)) {
        x = rRelative.Right() + gap;
    } else if (fitsLeft) {
        x = rRelative.x - gap - size.dx;
    } else {
        x = work.Right() - size.dx;
    }
    // vertically centered on the main window
    int y = rRelative.y + ((rRelative.dy - size.dy) / 2);
    Rect r = AppShellShiftToWorkArea({x, y, size.dx, size.dy}, win, true);
    gChangeTheme.tw = ToolWindowOpen(desc, win, r);
}

void ShowThemeDialog(MainWindow* win, bool documentColorsFollowThemeOnly) {
    if (!HasPermission(Perm::SavePreferences) || !IsMainWindowValidAndNotClosing(win)) {
        return;
    }
    if (gChangeTheme.visible) {
        // orig: HwndSetFocus() on the one that is open
        ToolWindowActivate(gChangeTheme.tw);
        return;
    }
    gChangeTheme.win = win;
    gChangeTheme.documentColorsFollowThemeOnly = documentColorsFollowThemeOnly;
    gChangeTheme.invalidName = false;
    gChangeTheme.editor.Init(!gChangeTheme.documentColorsFollowThemeOnly);
    if (!documentColorsFollowThemeOnly) {
        StrVec fields;
        for (auto& f : kThemeFields) {
            fields.Append(ThemeFieldLabel(f));
        }
        gChangeTheme.ddColor.Init(win->gpuiWin ? win->gpuiWin->app : nullptr);
        gChangeTheme.ddColor.SetItems(fields, 0);
    }
    gChangeTheme.scrollY = 0;
    ScrollSelIntoView();
    StrVec modes;
    ThemeFollowNames(modes, gChangeTheme.editor.editThemePages);
    gChangeTheme.ddFollow.Init(win->gpuiWin ? win->gpuiWin->app : nullptr);
    gChangeTheme.ddFollow.SetItems(modes, FollowThemeToIndex(gChangeTheme.editor));
    gChangeTheme.previewMs = -1;
    gChangeTheme.visible = true;
    DialogsTrackFrameDialog(IsChangeThemeDialogVisible, [] { return gChangeTheme.win; }, CloseChangeThemeDialog);
    ChangeThemeOpenToolWindow(win);
    if (!documentColorsFollowThemeOnly) {
        gChangeTheme.editor.PreviewPageColors();
        PreviewDocumentColors();
    }
    ScrollSelIntoView();
    AppShellInvalidate(win);
}

gp::El* ChangeThemeDialogBuild(MainWindow* win, gp::Ctx* cx) {
    if (!gChangeTheme.visible || gChangeTheme.tw || gChangeTheme.win != win) {
        return nullptr;
    }
    if (!gChangeThemeView.IsValid()) {
        gChangeThemeView = gp::EntityNewState<ChangeThemeView>(cx->app);
    }
    DlgSetDefault(cx, gp::ListenTo(gChangeThemeView, &ChangeThemeView::OnOk));
    return DlgFrameCard(cx, ChangeThemeColumn(cx), ChangeThemeToolTitle(), kThemeDlgDx,
                        gp::ListenTo(gChangeThemeView, &ChangeThemeView::OnCancel));
}
