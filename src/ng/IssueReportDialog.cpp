/* Copyright 2026 the SumatraPDF project authors (see AUTHORS file).
   License: GPLv3 */

#include "gui/GpuiBridge.h"
#include "base/File.h"
#include "gui/UIModels.h"
#include "DocController.h"
#include "EngineBase.h"
#include "MainWindow.h"
#include "Theme.h"
#include "Translations.h"
#include "gui/AppShell.h"
#include "gui/DialogWidgets.h"
#include "gui/ToolWindow.h"
#include "SumatraDialogs.h"
#include "shared/PdfToolsCommon.h"
#include "IssueReport.h"

constexpr float kIssueDialogWidth = 540;
constexpr float kIssueLineHeight = 18;

struct IssueReportDialog {
    MainWindow* win = nullptr;
    ToolWindow* tool = nullptr;
    IssueReportForm form;
    gp::InputState info;
    gp::InputState subject;
    gp::InputState body;
    Str status;
    bool wantFocus = true;

    ~IssueReportDialog() { str::Free(status); }

    void Refresh() {
        if (tool) {
            ToolWindowInvalidate(tool);
        }
        AppShellInvalidate(win);
    }
};

static IssueReportDialog* gIssueDialog;

static Str IssueDialogTitle() {
    return gIssueDialog ? gIssueDialog->form.Title() : Str{};
}

static bool IssueDialogInFrame() {
    return gIssueDialog && !gIssueDialog->tool;
}

static void CloseIssueDialog() {
    auto* dlg = gIssueDialog;
    if (!dlg) {
        return;
    }
    gIssueDialog = nullptr;
    gp::Window* host = dlg->tool ? ToolWindowGpui(dlg->tool) : dlg->win->gpuiWin;
    if (host && (host->input == &dlg->subject || host->input == &dlg->body || host->input == &dlg->info)) {
        gp::InputBlur(host->input, host->app, host);
    }
    DlgWindowClose(&dlg->tool);
    if (IsMainWindowValid(dlg->win)) {
        AppShellInvalidate(dlg->win);
    }
    delete dlg;
}

static void SubmitIssueDialog() {
    auto* dlg = gIssueDialog;
    if (!dlg) {
        return;
    }
    TempStr error = OpenIssueReportDraft(dlg->form, FromGpui(gp::InputValue(&dlg->subject)),
                                         FromGpui(gp::InputValue(&dlg->body)));
    if (len(error) == 0) {
        CloseIssueDialog();
        return;
    }
    str::ReplaceWithCopy(&dlg->status, error);
    dlg->Refresh();
}

struct IssueReportView {
    static void Submit(IssueReportView*, gp::Ctx*, const gp::ClickEvent*) { SubmitIssueDialog(); }
    static void Close(IssueReportView*, gp::Ctx*, const gp::ClickEvent*) { CloseIssueDialog(); }
};

static gp::Entity<IssueReportView> gIssueView;

gp::El* IssueReportDialogBuild(MainWindow* win, gp::Ctx* cx) {
    auto* dlg = gIssueDialog;
    if (!dlg || dlg->win != win || (dlg->tool && !DlgWindowIsHost(cx))) {
        return nullptr;
    }
    if (!gIssueView.IsValid()) {
        gIssueView = gp::EntityNewState<IssueReportView>(cx->app);
    }
    auto onClose = gp::ListenTo(gIssueView, &IssueReportView::Close);
    auto onSubmit = gp::ListenTo(gIssueView, &IssueReportView::Submit);
    auto* col = gp::Div(cx->a)->FlexCol()->W(gp::kFill);
    auto field = [&](gp::El* el) {
        col->Child(gp::Div(cx->a)->W(gp::kFill)->Shrink0()->PadX(kToolDlgPadDx)->PadY(4)->Child(el));
    };
    field(gpc::Textarea::New(cx, GStrL("issue-info"), &dlg->info)
              ->Readonly()
              ->SoftWrap(false)
              ->H(4 * kIssueLineHeight + 8)
              ->IntoEl());
    col->Child(DlgCaption(cx, dlg->form.Prompt()));
    field(DlgUnderlineInput(cx, GStrL("issue-subject"), &dlg->subject, kToolDlgTextFontPx, ThemeEdgeColor(), false,
                            false));
    field(gpc::Textarea::New(cx, GStrL("issue-description"), &dlg->body)->H(7 * kIssueLineHeight + 8)->IntoEl());

    col->Child(DlgCaption(cx, Tr("Review your report on GitHub before posting it publicly.")));
    col->Child(DlgCaption(cx, dlg->status ? dlg->status : StrL(" ")));
    col->Child(DlgFooter(cx, Tr("Create issue on GitHub"), onSubmit, onClose, nullptr, false));
    if (dlg->wantFocus) {
        gp::InputFocus(&dlg->subject, cx->app, cx->win);
        dlg->wantFocus = cx->win->input != &dlg->subject;
    }
    return DlgToolContent(cx, col, dlg->form.Title(), kIssueDialogWidth, onClose);
}

void ShowIssueReportDialog(MainWindow* win, IssueReportKind kind) {
    if (!CanReportIssue() || !IsMainWindowValidAndNotClosing(win) || !win->gpuiWin || gIssueDialog) {
        return;
    }
    auto* dlg = new IssueReportDialog();
    dlg->win = win;
    dlg->form.Init(kind);
    gp::App* app = win->gpuiWin->app;
    dlg->info.kind = gp::InputKind::Textarea;
    dlg->info.readonly = true;
    dlg->info.focus = gp::FocusHandleNew(app);
    gp::InputSetValue(&dlg->info, ToGpui(dlg->form.info));
    dlg->subject.kind = gp::InputKind::Input;
    dlg->subject.focus = gp::FocusHandleNew(app);
    dlg->body.kind = gp::InputKind::Textarea;
    dlg->body.focus = gp::FocusHandleNew(app);
    gIssueDialog = dlg;
    DialogsTrackFrameDialog(IssueDialogInFrame, [] { return gIssueDialog->win; }, CloseIssueDialog);
    DlgWindowSpec spec;
    spec.name = "issue-report";
    spec.title = IssueDialogTitle;
    spec.modal = true;
    spec.build = IssueReportDialogBuild;
    spec.close = CloseIssueDialog;
    spec.clientDx = kIssueDialogWidth;
    dlg->tool = DlgWindowOpen(spec, win);
    dlg->Refresh();
}

TempStr IssueReportDialogTestTemp(Str action, Str arg1, Str arg2, Str) {
    if (str::Eq(action, StrL("result"))) {
        return LastIssueReportUrlForTest();
    }
    auto* dlg = gIssueDialog;
    if (!dlg) {
        return {};
    }
    if (str::Eq(action, StrL("submit"))) {
        gp::InputSetValue(&dlg->subject, ToGpui(arg1));
        gp::InputSetValue(&dlg->body, ToGpui(arg2));
        SubmitIssueDialog();
    } else if (str::Eq(action, StrL("close"))) {
        CloseIssueDialog();
    } else if (str::Eq(action, StrL("state"))) {
        return dlg->form.Title();
    } else if (str::Eq(action, StrL("status"))) {
        return dlg->status;
    }
    return {};
}
