/* Copyright 2022 the SumatraPDF project authors (see AUTHORS file).
   License: GPLv3 */

#include "base/Base.h"
#include "base/Win.h"
#include "gui/Dpi.h"

#include "gui/UIModels.h"
#include "gui/Layout.h"
#include "gui/win/WinGui.h"
#include "gui/PlatformFont.h"
#include "gui/Gfx.h"
#include "gui/GuiColors.h"
#include "gui/VirtCtrl.h"

#include "Settings.h"
#include "AppSettings.h"
#include "MainWindow.h"
#include "Theme.h"
#include "SumatraConfig.h"
#include "SumatraPDF.h"
#include "Translations.h"
#include "DarkMode.h"
#include "PdfDarkMode.h"
#include "SumatraDialogs.h"
#include "shared/PdfToolsCommon.h"
#include "AppHelpersCommon.h"
#include "ChangeThemeDialogCommon.h"

constexpr int kThemeDlgDx = 540;

struct ThemeListModel : ListBoxModel {
    ThemeEditor* editor = nullptr;
    int ItemsCount() override { return editor->Order().Count(); }
    Str Item(int i) override { return editor->RowTitle(i); }
};

struct ChangeThemeWnd : WindowBase {
    ~ChangeThemeWnd() override;

    MainWindow* win = nullptr;
    bool documentColorsFollowThemeOnly = false;
    VirtListBox* listBox = nullptr;
    PlatformFont* headingFont = nullptr;
    ThemeListModel* model = nullptr; // owned by listBox
    VirtText* labelDocumentColorsFollowTheme = nullptr;
    DropDown* dropDownDocumentColorsFollowTheme = nullptr;
    VirtButton* btnCancel = nullptr;
    VirtButton* btnChange = nullptr;
    ThemeEditor editor;
    DropDown* fields = nullptr;
    VirtButton* createTheme = nullptr;
    VirtText* creationHint = nullptr;
    VirtText* followHint = nullptr;
    VirtButton* pageText = nullptr;
    VirtButton* pageBackground = nullptr;
    VirtButton* resetPageColors = nullptr;
    Checkbox* preserveImages = nullptr;
    void OnPreserveImages();
    void OnPageText(VirtMouseEvent*);
    void OnPageBackground(VirtMouseEvent*);
    void OnResetPageColors(VirtMouseEvent*);
    int focusRequest = 0;
    VirtButton* duplicate = nullptr;
    VirtButton* rename = nullptr;
    VirtButton* remove = nullptr;
    VirtButton* color = nullptr;
    VirtButton* automatic = nullptr;
    Checkbox* controls = nullptr;
    Checkbox* preview = nullptr;
    Checkbox* previewThemePages = nullptr;
    VirtButton* apply = nullptr;
    void OnApply(VirtMouseEvent*);
    void DrawTheme(VirtListBox::DrawItemEvent*);
    VirtButton* reset = nullptr;
    void OnReset(VirtMouseEvent*);
    bool syncing = false;
    bool finished = false;

    void RefreshEditor();
    void RefreshList();
    void OnField();
    void OnCreateTheme(VirtMouseEvent*);
    void OnDuplicate(VirtMouseEvent*);
    void OnRename(VirtMouseEvent*);
    void OnRemove(VirtMouseEvent*);
    void OnColor(VirtMouseEvent*);
    void OnAutomatic(VirtMouseEvent*);
    void OnControls();
    void OnPreview();
    void OnPreviewThemePages();
    bool Create(MainWindow* win);
    void Recolor();

    void KeepFocus();
    int navigationDirection = 0;
    void OnListKey(VirtKeyEvent*);
    void OnSelectionChanged();
    void OnDocumentColorsFollowThemeChanged();
    void PreviewDocumentColors();
    void ApplyPreview();
    void SchedulePreview();
    void KillPreviewTimer();
    void OnTimer(WindowBase::TimerEvent*);
    void OnCancel(VirtMouseEvent* ev = nullptr);
    void OnChange(VirtMouseEvent* ev = nullptr);
};

static ChangeThemeWnd* gChangeThemeWnd = nullptr;

static constexpr UINT_PTR kThemePreviewTimerId = 1;
static constexpr UINT_PTR kThemeReturnFocusTimerId = 2;
static constexpr UINT kThemePreviewDebounceMs = 300;

ChangeThemeWnd::~ChangeThemeWnd() {
    KillPreviewTimer();
    if (!finished) {
        editor.Cancel();
    }
}

static ThemeEditor* ActiveThemeEditor() {
    return gChangeThemeWnd && !gChangeThemeWnd->finished ? &gChangeThemeWnd->editor : nullptr;
}

// Both pickers can notify us before their deferred destruction activates
// the main frame. Wait for the message queue to drain before taking focus.
static void ReturnToThemeEditor() {
    auto* w = gChangeThemeWnd;
    if (w && !w->finished) {
        w->focusRequest = w->editor.request;
        SetTimer(w->hwnd, kThemeReturnFocusTimerId, 1, nullptr);
    }
}

static void ConfirmThemeRemoval(MainWindow*, Str question, ThemeRequest* req) {
    auto* w = gChangeThemeWnd;
    int answer = MessageBoxW(w->hwnd, CWStrTemp(question), CWStrTemp(Tr("Delete theme?")),
                             MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2);
    ThemeRemovalAnswered(req, answer == IDOK);
}

static void FinishThemeAction(bool invalidName) {
    auto* w = gChangeThemeWnd;
    if (invalidName) {
        MessageBoxW(w->hwnd, CWStrTemp(Tr("Choose a valid, unique theme name.")), CWStrTemp(Tr("Edit themes")),
                    MB_OK | MB_ICONWARNING);
        return;
    }
    w->RefreshList();
    w->ApplyPreview();
}

void ChangeThemeWnd::DrawTheme(VirtListBox::DrawItemEvent* ev) {
    int index = ev->itemIndex;
    auto order = editor.Order();
    if (index < 0 || index >= order.Count()) {
        return;
    }
    Rect rc = ev->itemRect;
    int row = order.Selection(index);
    if (row < 0) {
        ev->gfx->FillRect(rc, ev->listBox->GetColor(kColListBg));
        int pad = DpiScale(8);
        rc.x += pad;
        rc.dx -= 2 * pad;
        ev->gfx->FillRect(Rect{rc.x, rc.y, rc.dx, 1}, ThemeEdgeColor());
        u32 flags = gfxTextVCenter | gfxTextEllipsis | (IsUIRtl() ? gfxTextRight | gfxTextRtl : gfxTextLeft);
        ev->gfx->DrawText(order.Heading(index), rc, flags, headingFont, ThemeHintColor());
        return;
    }
    if (row && order.custom) {
        int indent = DpiScale(12);
        ev->gfx->FillRect(rc, ev->listBox->GetColor(kColListBg));
        rc.x += IsUIRtl() ? 0 : indent;
        rc.dx -= indent;
    }
    int side = DpiScale(12);
    int gap = DpiScale(3);
    int samplesDx = row ? kThemeBaseColors * (side + gap) : 0;
    DrawDlgListItem(ev->listBox, ev->gfx, rc, ev->selected, editor.Name(row), {}, samplesDx);
    if (row == 0) {
        return;
    }
    auto& t = editor.items[row - 1]->value;
    int x = IsUIRtl() ? rc.x + DpiScale(8) : rc.Right() - DpiScale(8) - samplesDx;
    Rect mark{x, rc.y + (rc.dy - side) / 2, side, side};
    for (int i = 0; i < kThemeBaseColors; i++) {
        Color sample = GetParsedColor(t.*kThemeFields[i].member, kColWhite);
        ev->gfx->FillRect(mark, sample);
        ev->gfx->DrawRect(mark, ThemeEdgeColor());
        mark.x += side + gap;
    }
}

void ChangeThemeWnd::OnApply(VirtMouseEvent*) {
    if (finished) {
        return;
    }
    KillPreviewTimer();
    int field = editor.field;
    bool previewEnabled = editor.preview;
    editor.Commit(false);
    ScheduleSaveSettings();
    editor.Init(!documentColorsFollowThemeOnly);
    editor.field = field;
    editor.preview = previewEnabled;
    editor.PreviewPageColors();
    RefreshList();
    UpdateTheme();
    Recolor();
    PreviewDocumentColors();
    KeepFocus();
}

void ChangeThemeWnd::OnCreateTheme(VirtMouseEvent*) {
    EditTheme(win, ThemeAction::Create);
}
void ChangeThemeWnd::OnDuplicate(VirtMouseEvent*) {
    EditTheme(win, ThemeAction::Duplicate);
}
void ChangeThemeWnd::OnRename(VirtMouseEvent*) {
    EditTheme(win, ThemeAction::Rename);
}
void ChangeThemeWnd::OnRemove(VirtMouseEvent*) {
    EditTheme(win, ThemeAction::Remove);
}
void ChangeThemeWnd::OnColor(VirtMouseEvent*) {
    EditTheme(win, ThemeAction::Color);
}
void ChangeThemeWnd::OnAutomatic(VirtMouseEvent*) {
    EditTheme(win, ThemeAction::Automatic);
}
void ChangeThemeWnd::OnControls() {
    EditTheme(win, ThemeAction::Controls);
}
void ChangeThemeWnd::OnPreviewThemePages() {
    EditTheme(win, ThemeAction::PreviewThemePages);
}

void ChangeThemeWnd::OnPreview() {
    EditTheme(win, ThemeAction::Preview);
}
void ChangeThemeWnd::OnReset(VirtMouseEvent*) {
    EditTheme(win, ThemeAction::Reset);
}
void ChangeThemeWnd::OnPageText(VirtMouseEvent*) {
    EditTheme(win, ThemeAction::PageText);
}
void ChangeThemeWnd::OnPageBackground(VirtMouseEvent*) {
    EditTheme(win, ThemeAction::PageBackground);
}
void ChangeThemeWnd::OnResetPageColors(VirtMouseEvent*) {
    EditTheme(win, ThemeAction::ResetPageColors);
}

void ChangeThemeWnd::OnPreserveImages() {
    if (!syncing) {
        EditTheme(win, ThemeAction::PreserveImages);
    }
}

void ChangeThemeWnd::OnField() {
    int idx = CbGetCurrentSelection(fields);
    if (!syncing && idx >= 0 && idx < (int)dimof(kThemeFields)) {
        editor.field = idx;
        editor.request = 0;
        RefreshEditor();
    }
}

void ChangeThemeWnd::RefreshList() {
    syncing = true;
    if (listBox) {
        listBox->SetModel(model);
        listBox->SetCurrentSelection(editor.SelectedRow());
        CbSetCurrentSelection(fields, editor.field);
    }
    CbSetCurrentSelection(dropDownDocumentColorsFollowTheme, FollowThemeToIndex(editor));
    dropDownDocumentColorsFollowTheme->SetIsEnabled(editor.CanEditPageChoice());
    if (preserveImages) {
        preserveImages->SetIsChecked(editor.preserveImages);
    }
    syncing = false;
}

void ChangeThemeWnd::RefreshEditor() {
    Theme* t = editor.Selected();
    color->SetText(editor.ColorLabel());
    creationHint->SetText(ThemeCreationHint(editor));
    creationHint->SetColor(kColText, ThemeHintColor());
    SetVirtButtonStyle(createTheme, DlgButtonStyle::Ghost);
    SetVirtButtonStyle(duplicate, DlgButtonStyle::Ghost);
    SetVirtButtonStyle(rename, DlgButtonStyle::Ghost);
    SetVirtButtonStyle(remove, DlgButtonStyle::Ghost);
    SetVirtButtonStyle(automatic, DlgButtonStyle::Ghost);
    SetVirtButtonStyle(color, DlgButtonStyle::Outline);
    SetVirtButtonStyle(apply, DlgButtonStyle::Outline);
    if (t && len(editor.ColorField()->s)) {
        Color sample = GetParsedColor(*editor.ColorField(), ThemeWindowControlBackgroundColor());
        color->SetColor(kColBtnBg, sample);
        color->SetColor(kColBtnBgHover, sample);
        color->SetColor(kColBtnText,
                        ContrastRatio(kColWhite, sample) > ContrastRatio(kColBlack, sample) ? kColWhite : kColBlack);
    }
    SetDlgButtonEnabled(duplicate, DlgButtonStyle::Ghost, t != nullptr);
    SetDlgButtonEnabled(rename, DlgButtonStyle::Ghost, editor.Custom());
    SetDlgButtonEnabled(remove, DlgButtonStyle::Ghost, editor.Custom());
    SetDlgButtonEnabled(color, DlgButtonStyle::Outline, t != nullptr);
    SetDlgButtonEnabled(automatic, DlgButtonStyle::Ghost,
                        t && editor.field >= kThemeBaseColors && len(editor.ColorField()->s));
    controls->SetIsChecked(t && t->colorizeControls);
    controls->SetIsEnabled(t != nullptr);
    fields->SetIsEnabled(t != nullptr);
    preview->SetIsChecked(editor.preview);
    if (previewThemePages) {
        previewThemePages->SetIsChecked(editor.previewThemePages);
        previewThemePages->SetIsEnabled(editor.preview);
    }
    SetVirtButtonStyle(reset, DlgButtonStyle::Ghost);
    SetDlgButtonEnabled(reset, DlgButtonStyle::Ghost, editor.CanReset());
    DoLayout();
    HwndInvalidate(hwnd);
}

static void ClearChangeThemeWnd() {
    gChangeThemeWnd = nullptr;
}

// Put the dialog beside the main window instead of on top of it, so the page
// stays visible while the theme is previewed live. Of the two sides, whichever
// has room for it wins; if both do, the roomier one. When the main window fills
// the monitor (maximized or full screen) neither side has room, so the dialog
// goes against the right edge of the work area.
static void PositionDialog(HWND hwnd, HWND hwndRelative) {
    Rect rRelative = HwndWindowRect(hwndRelative);
    Rect r = HwndWindowRect(hwnd);
    Rect work = GetWorkAreaRect(rRelative, hwndRelative);

    int gap = DpiScale(8);
    int spaceLeft = rRelative.x - work.x;
    int spaceRight = work.Right() - rRelative.Right();
    bool fitsLeft = spaceLeft >= r.dx + gap;
    bool fitsRight = spaceRight >= r.dx + gap;

    int x;
    if (fitsRight && (!fitsLeft || spaceRight >= spaceLeft)) {
        x = rRelative.Right() + gap;
    } else if (fitsLeft) {
        x = rRelative.x - gap - r.dx;
    } else {
        x = work.Right() - r.dx;
    }
    // vertically centered on the main window
    int y = rRelative.y + ((rRelative.dy - r.dy) / 2);

    r = {x, y, r.dx, r.dy};
    // last word on staying fully on screen, e.g. a main window taller than the
    // work area, or dragged partly off it
    Rect r2 = ShiftRectToWorkArea(r, hwndRelative, true);
    SetWindowPos(hwnd, nullptr, r2.x, r2.y, 0, 0, SWP_NOZORDER | SWP_NOSIZE);
}

void ChangeThemeWnd::PreviewDocumentColors() {
    UpdateDocumentColors();
    // the dialog outlives the window it was opened from
    if (IsMainWindowValidAndNotClosing(win) && win->AsFixed()) {
        MainWindowRerender(win);
    }
}

// Picking a theme refreshes the whole app: the main window's toolbar, find bar,
// menu bar and AI chat webview are rebuilt, and some of that takes the keyboard
// focus. The user is working in this dialog, so take the focus back (a focus
// that is already on one of our controls, e.g. the drop-down, stays put)
void ChangeThemeWnd::KeepFocus() {
    HwndToForeground(hwnd);
    HWND focused = ::GetFocus();
    if (focused == hwnd || ::IsChild(hwnd, focused)) {
        return;
    }
    HwndSetFocus(hwnd);
}

void ChangeThemeWnd::KillPreviewTimer() {
    if (hwnd) {
        KillTimer(hwnd, kThemePreviewTimerId);
    }
}

// Live-preview the list's current theme. Arrowing through the list would
// rebuild chrome on every item; SchedulePreview waits 300ms after the last
// change. Confirmation reads the selection even when the timer is pending.
void ChangeThemeWnd::ApplyPreview() {
    KillPreviewTimer();
    if (finished) {
        return;
    }
    editor.Preview(documentColorsFollowThemeOnly);
    UpdateTheme();
    Recolor();
    PreviewDocumentColors();
    if (!editor.request) {
        KeepFocus();
    }
}

// UpdateTheme() recolors the native controls; the drawn ones follow here
void ChangeThemeWnd::Recolor() {
    SetColors(ThemeWindowTextColor(), ThemeWindowControlBackgroundColor());
    if (listBox) {
        SetDlgListColors(listBox);
        RefreshEditor();
    }
    followHint->SetText(ThemeFollowHint(editor));
    followHint->SetColor(kColText, ThemeHintColor());
    for (bool background : {false, true}) {
        auto* button = background ? pageBackground : pageText;
        Color sample = editor.PageColor(background);
        button->SetText(editor.PageColorLabel(background));
        SetVirtButtonStyle(button, DlgButtonStyle::Outline);
        SetDlgButtonEnabled(button, DlgButtonStyle::Outline, editor.CanEditPageChoice());
        if (!editor.CanEditPageChoice()) {
            continue;
        }
        button->SetColor(kColBtnBg, sample);
        button->SetColor(kColBtnBgHover, sample);
        button->SetColor(kColBtnText,
                         ContrastRatio(kColWhite, sample) > ContrastRatio(kColBlack, sample) ? kColWhite : kColBlack);
    }
    SetVirtButtonStyle(resetPageColors, DlgButtonStyle::Ghost);
    SetDlgButtonEnabled(resetPageColors, DlgButtonStyle::Ghost, editor.CanResetPageColors());
    labelDocumentColorsFollowTheme->SetColor(kColText, ThemeHintColor());
    dropDownDocumentColorsFollowTheme->SetIsEnabled(editor.CanEditPageChoice());
    SetVirtButtonStyle(btnCancel, DlgButtonStyle::Outline);
    SetVirtButtonStyle(btnChange, DlgButtonStyle::Filled);
    DoLayout();
    HwndInvalidate(hwnd);
}

void ChangeThemeWnd::SchedulePreview() {
    if (!hwnd) {
        return;
    }
    KillTimer(hwnd, kThemePreviewTimerId);
    SetTimer(hwnd, kThemePreviewTimerId, kThemePreviewDebounceMs, nullptr);
}

void ChangeThemeWnd::OnTimer(WindowBase::TimerEvent* ev) {
    if (ev->timerId == kThemeReturnFocusTimerId) {
        KillTimer(hwnd, kThemeReturnFocusTimerId);
        // The accepted edit may itself have selected a newly created row.
        if (!finished && focusRequest && editor.request == focusRequest) {
            editor.request = 0;
            HWND active = GetForegroundWindow();
            if (!active || GetWindowThreadProcessId(active, nullptr) == GetCurrentThreadId()) {
                BringWindowToTop(hwnd);
                KeepFocus();
            }
        }
        return;
    }
    if (ev->timerId != kThemePreviewTimerId) {
        return;
    }
    ApplyPreview();
}

void ChangeThemeWnd::OnListKey(VirtKeyEvent* ev) {
    navigationDirection = (ev->vkey == VK_UP || ev->vkey == VK_PRIOR) ? -1 : 1;
    listBox->OnKeyDown(ev);
    navigationDirection = 0;
}

void ChangeThemeWnd::OnSelectionChanged() {
    if (syncing || finished || listBox->GetCurrentSelection() < 0) {
        return;
    }
    int row = listBox->GetCurrentSelection();
    auto order = editor.Order();
    int selection = order.Selection(row, navigationDirection);
    if (selection < 0) {
        // Clicking a heading should not move the selection or scroll the list.
        int scroll = listBox->scrollY;
        listBox->SetCurrentSelection(editor.SelectedRow());
        listBox->ScrollTo(scroll);
        return;
    }
    editor.sel = selection;
    if (editor.SelectedRow() != row) {
        listBox->SetCurrentSelection(editor.SelectedRow());
    }
    editor.request = 0;
    syncing = true;
    CbSetCurrentSelection(dropDownDocumentColorsFollowTheme, FollowThemeToIndex(editor));
    dropDownDocumentColorsFollowTheme->SetIsEnabled(editor.CanEditPageChoice());
    syncing = false;
    RefreshEditor();
    SchedulePreview();
}

void ChangeThemeWnd::OnDocumentColorsFollowThemeChanged() {
    int idx = CbGetCurrentSelection(dropDownDocumentColorsFollowTheme);
    if (syncing || finished || idx < 0) {
        return;
    }
    editor.request = 0;
    ChangeThemePageChoice(editor, idx);
    RefreshList();
    ApplyPreview();
}

void ChangeThemeWnd::OnCancel(VirtMouseEvent*) {
    if (finished) {
        return;
    }
    finished = true;
    KillPreviewTimer();
    editor.Cancel();
    PreviewDocumentColors();
    ScheduleDelete();
}

void ChangeThemeWnd::OnChange(VirtMouseEvent*) {
    if (finished) {
        return;
    }
    finished = true;
    KillPreviewTimer();
    editor.Commit(documentColorsFollowThemeOnly);
    ScheduleSaveSettings();
    PreviewDocumentColors();
    ScheduleDelete();
}

static void OnClose(WindowBase::CloseEvent* /*ev*/) {
    if (gChangeThemeWnd) {
        gChangeThemeWnd->OnCancel();
    }
}

static void OnDestroy(WindowBase::DestroyEvent* /*ev*/) {
    if (gChangeThemeWnd) {
        gChangeThemeWnd->ScheduleDelete();
    }
}

bool ChangeThemeWnd::Create(MainWindow* mainWin) {
    win = mainWin;
    editor.Init(!documentColorsFollowThemeOnly);

    PlatformFont* fontText = DlgUiFont(kToolDlgTextFontPx);
    SetFont(fontText);
    bool isRtl = IsUIRtl();
    {
        CreateCustomArgs args;
        args.title = documentColorsFollowThemeOnly ? Tr("Document colors") : Tr("Edit themes");
        args.visible = false;
        args.style = WS_POPUPWINDOW | WS_CAPTION;
        args.font = fontText;
        args.isRtl = isRtl;
        args.bgColor = ThemeWindowControlBackgroundColor();
        CreateCustom(args);
    }
    if (!hwnd) {
        return false;
    }
    onTimer = MkMethod1<ChangeThemeWnd, WindowBase::TimerEvent*, &ChangeThemeWnd::OnTimer>(this);

    auto* vbox = new VBox();
    vbox->alignCross = CrossAxisAlign::Stretch;

    if (!documentColorsFollowThemeOnly) {
        headingFont = GetUserGuiFontEx(StrL("Segoe UI"), DpiScale(kToolDlgTextFontPx), true, false);
        listBox = NewDlgList(GetDpi(), fontText);
        listBox->idealSizeLines = 8;
        listBox->onKeyDown = MkMethod1<ChangeThemeWnd, VirtKeyEvent*, &ChangeThemeWnd::OnListKey>(this);
        listBox->onDrawItem = MkMethod1<ChangeThemeWnd, VirtListBox::DrawItemEvent*, &ChangeThemeWnd::DrawTheme>(this);
        model = new ThemeListModel();
        model->editor = &editor;
        listBox->onSelectionChanged = MkMethod0<ChangeThemeWnd, &ChangeThemeWnd::OnSelectionChanged>(this);
        syncing = true;
        listBox->SetModel(model);
        listBox->SetCurrentSelection(editor.SelectedRow());
        syncing = false;
        vbox->AddChild(NewDlgListBox(listBox));
        vbox->AddChild(new VirtLine());
        createTheme = NewDlgButton(hwnd, Tr("New..."), fontText, DlgButtonStyle::Ghost, false);
        createTheme->onClick = MkMethod1<ChangeThemeWnd, VirtMouseEvent*, &ChangeThemeWnd::OnCreateTheme>(this);
        duplicate = NewDlgButton(hwnd, Tr("Duplicate"), fontText, DlgButtonStyle::Ghost, false);
        duplicate->onClick = MkMethod1<ChangeThemeWnd, VirtMouseEvent*, &ChangeThemeWnd::OnDuplicate>(this);
        rename = NewDlgButton(hwnd, Tr("Rename..."), fontText, DlgButtonStyle::Ghost, false);
        rename->onClick = MkMethod1<ChangeThemeWnd, VirtMouseEvent*, &ChangeThemeWnd::OnRename>(this);
        remove = NewDlgButton(hwnd, Tr("Delete theme"), fontText, DlgButtonStyle::Ghost, false);
        remove->onClick = MkMethod1<ChangeThemeWnd, VirtMouseEvent*, &ChangeThemeWnd::OnRemove>(this);
        color = NewDlgButton(hwnd, Tr("Edit color"), fontText, DlgButtonStyle::Ghost, false);
        color->onClick = MkMethod1<ChangeThemeWnd, VirtMouseEvent*, &ChangeThemeWnd::OnColor>(this);
        automatic = NewDlgButton(hwnd, Tr("Automatic"), fontText, DlgButtonStyle::Ghost, false);
        automatic->onClick = MkMethod1<ChangeThemeWnd, VirtMouseEvent*, &ChangeThemeWnd::OnAutomatic>(this);
        controls = NewDlgCheckbox(hwnd, Tr("Color controls"), fontText, false);
        controls->onStateChanged = MkMethod0<ChangeThemeWnd, &ChangeThemeWnd::OnControls>(this);
        preview = NewDlgCheckbox(hwnd, Tr("Preview"), fontText, true);
        preview->onStateChanged = MkMethod0<ChangeThemeWnd, &ChangeThemeWnd::OnPreview>(this);
        reset = NewDlgButton(hwnd, Tr("Reset colors"), fontText, DlgButtonStyle::Ghost, false);
        reset->onClick = MkMethod1<ChangeThemeWnd, VirtMouseEvent*, &ChangeThemeWnd::OnReset>(this);
        HBox* actions = NewDlgFieldRow();
        actions->AddChild(createTheme);
        actions->AddChild(duplicate);
        actions->AddChild(rename);
        actions->AddChild(remove);
        actions->AddChild(new Spacer(0, 0), 1);
        actions->AddChild(reset);
        vbox->AddChild(NewDlgSection(actions));
        creationHint = NewDlgLabel(ThemeCreationHint(editor), fontText, ThemeHintColor(), kToolDlgTextFontPx + 6);
        vbox->AddChild(new Padding(creationHint, DpiScaledInsets(0, kToolDlgPadDx)));

        DropDown::CreateArgs args;
        args.parent = hwnd;
        args.font = fontText;
        args.isRtl = isRtl;
        fields = new DropDown();
        fields->Create(args);
        StrVec names;
        for (auto& f : kThemeFields) {
            names.Append(ThemeFieldLabel(f));
        }
        fields->SetItems(names);
        CbSetCurrentSelection(fields, 0);
        fields->onSelectionChanged = MkMethod0<ChangeThemeWnd, &ChangeThemeWnd::OnField>(this);
        HBox* colors = NewDlgFieldRow();
        colors->AddChild(fields, 1);
        colors->AddChild(color);
        colors->AddChild(automatic);
        vbox->AddChild(NewDlgSection(colors));
        HBox* toggles = NewDlgFieldRow();
        toggles->AddChild(controls);
        toggles->AddChild(new Spacer(0, 0), 1);
        toggles->AddChild(preview);
        vbox->AddChild(NewDlgSection(toggles));
        vbox->AddChild(new VirtLine());
    }

    // whether the document's colors follow: the label muted, the drop-down
    {
        HBox* row = NewDlgRow();
        Str scope =
            documentColorsFollowThemeOnly ? Tr("Document colors for all themes") : Tr("Document colors in this theme");
        labelDocumentColorsFollowTheme = NewDlgLabel(scope, fontText, ThemeHintColor(), kToolDlgLineDy);
        row->AddChild(labelDocumentColorsFollowTheme);
        row->AddChild(new Spacer(0, 0), 1);

        DropDown::CreateArgs args;
        args.parent = hwnd;
        args.font = fontText;
        args.isRtl = isRtl;
        auto* c = new DropDown();
        c->Create(args);
        StrVec modes;
        ThemeFollowNames(modes, editor.editThemePages);
        c->idealDx = DpiScale(250);
        c->SetItems(modes);
        c->onSelectionChanged = MkMethod0<ChangeThemeWnd, &ChangeThemeWnd::OnDocumentColorsFollowThemeChanged>(this);
        c->onCloseUp = MkMethod0<ChangeThemeWnd, &ChangeThemeWnd::KeepFocus>(this);
        dropDownDocumentColorsFollowTheme = c;
        syncing = true;
        CbSetCurrentSelection(c, FollowThemeToIndex(editor));
        syncing = false;
        row->AddChild(c);
        vbox->AddChild(new Padding(row, DpiScaledInsets(0, kToolDlgPadDx)));
        HBox* pageColors = NewDlgFieldRow();
        pageText = NewDlgButton(hwnd, editor.PageColorLabel(false), fontText, DlgButtonStyle::Outline, false);
        pageText->onClick = MkMethod1<ChangeThemeWnd, VirtMouseEvent*, &ChangeThemeWnd::OnPageText>(this);
        pageBackground = NewDlgButton(hwnd, editor.PageColorLabel(true), fontText, DlgButtonStyle::Outline, false);
        pageBackground->onClick = MkMethod1<ChangeThemeWnd, VirtMouseEvent*, &ChangeThemeWnd::OnPageBackground>(this);
        resetPageColors = NewDlgButton(hwnd, Tr("Reset"), fontText, DlgButtonStyle::Ghost, false);
        resetPageColors->onClick = MkMethod1<ChangeThemeWnd, VirtMouseEvent*, &ChangeThemeWnd::OnResetPageColors>(this);
        pageColors->AddChild(pageText, 1);
        pageColors->AddChild(pageBackground, 1);
        pageColors->AddChild(resetPageColors);
        vbox->AddChild(NewDlgSection(pageColors));
        followHint = NewDlgLabel(ThemeFollowHint(editor), fontText, ThemeHintColor(), kToolDlgTextFontPx + 6);
        vbox->AddChild(new Padding(followHint, DpiScaledInsets(0, kToolDlgPadDx)));
        if (editor.CanPreviewThemePages()) {
            previewThemePages = NewDlgCheckbox(hwnd, Tr("Preview theme page colors"), fontText, false);
            previewThemePages->onStateChanged = MkMethod0<ChangeThemeWnd, &ChangeThemeWnd::OnPreviewThemePages>(this);
            HBox* pages = NewDlgFieldRow();
            pages->AddChild(previewThemePages);
            vbox->AddChild(NewDlgSection(pages));
        }
        if (documentColorsFollowThemeOnly) {
            preserveImages = NewDlgCheckbox(hwnd, Tr("Preserve image colors in dark pages where possible"), fontText,
                                            editor.preserveImages);
            preserveImages->onStateChanged = MkMethod0<ChangeThemeWnd, &ChangeThemeWnd::OnPreserveImages>(this);
            HBox* images = NewDlgFieldRow();
            images->AddChild(preserveImages);
            vbox->AddChild(NewDlgSection(images));
        }
    }

    btnCancel = NewDlgButton(hwnd, Tr("Cancel"), fontText, DlgButtonStyle::Outline, false);
    btnCancel->onClick = MkMethod1<ChangeThemeWnd, VirtMouseEvent*, &ChangeThemeWnd::OnCancel>(this);
    // Enter runs this one (WindowBase::ActivateOnEnter), so draw it as the
    // default button to say so
    btnChange = NewDlgButton(hwnd, Tr("OK"), fontText, DlgButtonStyle::Filled, true);
    btnChange->onClick = MkMethod1<ChangeThemeWnd, VirtMouseEvent*, &ChangeThemeWnd::OnChange>(this);
    if (listBox) {
        apply = NewDlgButton(hwnd, Tr("Apply"), fontText, DlgButtonStyle::Outline, false);
        apply->onClick = MkMethod1<ChangeThemeWnd, VirtMouseEvent*, &ChangeThemeWnd::OnApply>(this);
    }
    vbox->AddChild(NewDlgFooter(btnCancel, btnChange, apply));
    layout = vbox;

    int dx = DpiScale(kThemeDlgDx);
    LayoutAndSizeToContent(layout, dx, 0, hwnd);
    // pick up the virtual controls so we paint them and they get their input
    DoLayout();
    PositionDialog(hwnd, win->hwndFrame);
    UpdateTheme();
    Recolor();

    SetIsVisible(true);
    if (documentColorsFollowThemeOnly) {
        HwndSetFocus(dropDownDocumentColorsFollowTheme->hwnd);
    } else {
        SetFocusTo(listBox);
    }
    return true;
}

void ShowThemeDialog(MainWindow* win, bool documentColorsFollowThemeOnly) {
    if (!HasPermission(Perm::SavePreferences)) {
        return;
    }
    if (gChangeThemeWnd) {
        HwndSetFocus(gChangeThemeWnd->hwnd);
        return;
    }
    auto* wnd = new ChangeThemeWnd();
    wnd->documentColorsFollowThemeOnly = documentColorsFollowThemeOnly;
    wnd->closeOnEsc = true;
    wnd->onBeforeDelete = MkFunc0Void(ClearChangeThemeWnd);
    wnd->onClose = MkFunc1Void<WindowBase::CloseEvent*>(OnClose);
    wnd->onDestroy = MkFunc1Void<WindowBase::DestroyEvent*>(OnDestroy);
    wnd->SetFont(GetAppFont());
    bool ok = wnd->Create(win);
    if (!ok) {
        delete wnd;
        return;
    }
    gChangeThemeWnd = wnd;
    if (!documentColorsFollowThemeOnly) {
        wnd->editor.PreviewPageColors();
        wnd->PreviewDocumentColors();
    }
}
