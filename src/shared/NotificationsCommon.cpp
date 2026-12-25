/* Copyright 2022 the SumatraPDF project authors (see AUTHORS file).
   License: GPLv3 */

#include "base/Base.h"
#include "base/UITask.h"

#include "gui/UIModels.h"

#include "Settings.h"
#include "DocController.h"
#include "DisplayMode.h"
#include "EngineBase.h"
#include "DisplayModel.h"
#include "MainWindow.h"
#include "AIChatTypes.h"
#include "WindowTab.h"
#include "Notifications.h"
#include "EmbeddedResources.h"
#include "Translations.h"
#include "SumatraPDF.h"
#include "SumatraConfig.h"
#include "NotificationsCommon.h"

// The progress notifications of lazy and per-chapter e-book layout, which
// orig and ng show the same way.

// returns 0% - 100%
int CalcPerc(int current, int total) {
    ReportIf(total <= 0 || current < 0);
    ReportIf(total < current);
    if (total <= 0) {
        total = 1;
    }
    int perc = limitValue((int)((i64)100 * current / total), 0, 100);
    return perc;
}

// the window half of orig's NotifyMediaBoxRelayout (DisplayModel.cpp)
void ShowLazyLayoutNotif(DisplayModel* dm, Str msg) {
    for (MainWindow* win : gWindows) {
        if (win->AsFixed() != dm) {
            continue;
        }
        NotificationCreateArgs args;
        args.win = win;
        args.groupId = kNotifLazyLayout;
        args.timeoutMs = kNotif5SecsTimeOut;
        args.corner = NotifCorner::BottomLeft;
        args.msg = msg;
        ShowNotification(args);
        return;
    }
}

// the window half of orig's ShowChapterLayoutProgress (DisplayModel.cpp)
void ShowChapterLayoutNotif(DisplayModel* dm, Str msg, bool finished) {
    MainWindow* found = nullptr;
    WindowTab* tab = nullptr;
    for (MainWindow* win : gWindows) {
        for (WindowTab* t : win->Tabs()) {
            if (t->AsFixed() == dm) {
                found = win;
                tab = t;
                break;
            }
        }
        if (found) {
            break;
        }
    }
    if (!found) {
        return;
    }
    int timeout = finished ? kNotif5SecsTimeOut : kNotifNoTimeout;
    NotificationWnd* wnd = GetNotificationForGroup(found, kNotifChapterLayout);
    if (wnd) {
        NotificationUpdateMessage(wnd, msg, timeout);
        return;
    }
    NotificationCreateArgs args;
    args.win = found;
    args.groupId = kNotifChapterLayout;
    args.timeoutMs = timeout;
    args.corner = NotifCorner::BottomLeft;
    args.msg = msg;
    args.plainText = true;
    args.tab = tab;
    ShowNotification(args);
}

void InstallLayoutNotifHooks() {
    gShowChapterLayoutNotifFn = ShowChapterLayoutNotif;
    gShowLazyLayoutNotifFn = ShowLazyLayoutNotif;
}

// in each app's SearchAndDDE.cpp; its header needs paint types this file has no use for
MainWindow* LastActiveWindow();

static Kind kNotifFontDownload = "fontDownload";

struct FontDownloadMsg {
    Str name; // owned
    i64 nDownloaded = 0;
    i64 total = 0;
    FontDownloadEvent ev = FontDownloadEvent::Progress;
};

// bottom-left progress bar while a built-in font downloads, then the result
static void ShowFontDownloadNotif(const FontDownloadMsg& m, bool repaintNow) {
    MainWindow* win = LastActiveWindow();
    if (!win) {
        return;
    }
    NotificationWnd* wnd = GetNotificationForGroup(win, kNotifFontDownload);
    NotificationCreateArgs args;
    args.win = win;
    args.groupId = kNotifFontDownload;
    args.corner = NotifCorner::BottomLeft;
    args.plainText = true;

    if (m.ev == FontDownloadEvent::Missing) {
#if !OS_WASM
        if (!HasPermission(Perm::DiskAccess)) return;
        // Static, application-authored links only. The font lookup cannot
        // open a modal dialogue or initiate a request.
        args.plainText = false;
        args.msg = HasPermission(Perm::InternetAccess)
                       ? fmt("Source Han Serif: [%s](CmdDownloadOptionalHanFont) | [%s](CmdImportOptionalHanFont)",
                             Tr("Download from website"), Tr("Install..."))
                       : fmt("Source Han Serif: [%s](CmdImportOptionalHanFont)", Tr("Install..."));
        args.timeoutMs = kNotif5SecsTimeOut;
        ShowNotification(args);
#endif
        return;
    }
    if (m.ev == FontDownloadEvent::Progress) {
        TempStr got = str::FormatSizeShortTemp(m.nDownloaded);
        TempStr msg = m.total > 0 ? fmt("Downloading font %s: %s of %s", m.name, got, str::FormatSizeShortTemp(m.total))
                                  : fmt("Downloading font %s: %s", m.name, got);
        if (!wnd) {
            args.msg = msg;
            args.timeoutMs = kNotifNoTimeout;
            wnd = ShowNotification(args);
        }
        int perc = 0;
        if (m.total >= 1024) {
            perc = CalcPerc((int)(std::min(m.nDownloaded, m.total) / 1024), (int)(m.total / 1024));
        } else if (m.total > 0) {
            perc = CalcPerc((int)std::min(m.nDownloaded, m.total), (int)m.total);
        }
        if (wnd) {
            UpdateNotificationProgress(wnd, msg, perc);
        }
    } else {
        // a fresh notification: this one has no progress bar
        RemoveNotificationsForGroup(win, kNotifFontDownload);
        bool ok = m.ev == FontDownloadEvent::Done;
        args.msg = ok ? fmt("Downloaded font %s (%s)", m.name, str::FormatSizeShortTemp(m.total))
                      : fmt("Failed to download font %s", m.name);
        args.warning = !ok;
        args.timeoutMs = ok ? kNotifDefaultTimeOut : kNotif5SecsTimeOut;
        wnd = ShowNotification(args);
    }
    if (repaintNow && wnd) {
        RepaintNotificationNow(wnd);
    }
}

static void ShowPostedFontDownloadNotif(FontDownloadMsg* m) {
    ShowFontDownloadNotif(*m, false);
    str::Free(m->name);
    delete m;
}

// Fonts download on whatever thread mupdf asks for them. Elsewhere the update is
// posted to the UI thread. On the UI thread it can't be: the queue doesn't run
// until the download returns, so the notification is painted right away instead.
static void OnFontDownloadProgress(Str name, i64 nDownloaded, i64 total, FontDownloadEvent ev) {
    FontDownloadMsg m;
    m.name = name;
    m.nDownloaded = nDownloaded;
    m.total = total;
    m.ev = ev;
    if (ev != FontDownloadEvent::Missing && uitask::IsMainUIThread()) {
        ShowFontDownloadNotif(m, true);
        return;
    }
    auto* posted = new FontDownloadMsg(m);
    posted->name = str::Dup(name);
    uitask::Post(MkFunc0(ShowPostedFontDownloadNotif, posted), "FontDownloadNotif");
}

void InstallFontDownloadNotifHook() {
    SetFontDownloadProgressFn(OnFontDownloadProgress);
}

#if !OS_WASM
struct HanFontAction {
    MainWindow* win = nullptr;
    Str localPath; // owned; empty only after the download has been confirmed
    bool ok = false;
};
static bool gHanFontActionRunning = false; // UI thread

static void HanFontActionDone(HanFontAction* action) {
    gHanFontActionRunning = false;
    MainWindow* win = IsMainWindowValidAndNotClosing(action->win) ? action->win : LastActiveWindow();
    if (win) {
        RemoveNotificationsForGroup(win, kNotifFontDownload);
        NotificationCreateArgs args;
        args.win = win;
        args.corner = NotifCorner::BottomLeft;
        args.groupId = kNotifFontDownload;
        args.plainText = true;
        args.warning = !action->ok;
        args.msg = action->ok ? Tr("Source Han Serif: Restart SteadfastPDF to use it.")
                              : fmt("Source Han Serif: %s", Tr("Installation failed!"));
        args.timeoutMs = kNotifNoTimeout;
        ShowNotification(args);
    }
    str::Free(action->localPath);
    delete action;
}

static void HanFontActionThread(HanFontAction* action) {
    bool download = len(action->localPath) == 0;
    // Gate the action again immediately before opening a file or connecting.
    if (HasPermission(Perm::DiskAccess) && (!download || HasPermission(Perm::InternetAccess))) {
        if (download) {
            Str url = OptionalHanFontUrl();
            // Loopback only in the explicit test mode, never a production
            // override of the pinned, integrity-checked repository URL.
            if (gForTesting) {
                TempStr testBase = GetEnvVariableTemp(StrL("SUMATRA_FONT_URL_BASE"));
                Str port = testBase;
                if (str::TrimPrefix(port, StrL("http://127.0.0.1:")) && len(port) > 0 && len(port) <= 5) {
                    int n = 0;
                    for (int i = 0; i < len(port); i++) {
                        if (port.s[i] < '0' || port.s[i] > '9') { n = -1; break; }
                        n = n * 10 + (port.s[i] - '0');
                    }
                    if (n > 0 && n <= 65535) url = str::JoinTemp(testBase, StrL("/SourceHanSerif-Regular.ttc"));
                }
            }
            action->ok = DownloadOptionalHanFont(url);
        } else {
            action->ok = ImportOptionalHanFont(action->localPath);
        }
    }
    uitask::Post(MkFunc0<HanFontAction>(HanFontActionDone, action), "HanFontActionDone");
}

void StartOptionalHanFontAction(MainWindow* win, Str localPath) {
    if (gHanFontActionRunning || !IsMainWindowValidAndNotClosing(win) || !HasPermission(Perm::DiskAccess) ||
        (len(localPath) == 0 && !HasPermission(Perm::InternetAccess))) return;
    auto* a = new HanFontAction{win, str::Dup(localPath)};
    gHanFontActionRunning = true;
    RunAsync(MkFunc0<HanFontAction>(HanFontActionThread, a), StrL("HanFontAction"));
}
#endif

// Notifications are drawn over the document and stay for a couple of seconds.
// A test that reads pixels has to wait them out (which is most of the runtime
// of e.g. tests/issue-1195.ts), so -dbg-control can switch them off.
bool gNotificationsEnabled = true;

// notification groups both apps use
Kind kNotifZoomOrView = "zoomOrView";
Kind kNotifCursorPos = "cursorPosHelper";
Kind kNotifActionResponse = "responseToAction";
Kind kNotifPageInfo = "pageInfoHelper";
// can have multiple of those
Kind kNotifAdHoc = "notifAdHoc";
// debug-only: continuous layout re-done because newly visible pages got measured
Kind kNotifLazyLayout = "notifLazyLayout";
// debug-only: background chapter layout of an ebook
Kind kNotifChapterLayout = "chapterLayout";
