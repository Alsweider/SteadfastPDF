/* Copyright 2022 the SumatraPDF project authors (see AUTHORS file).
   License: GPLv3 */

#include "base/Base.h"
#include <winhttp.h>
#include "base/UITask.h"
#include "base/Http.h"
#include "base/Win.h"
#include "base/File.h"
#include "base/Crypto.h"
#include "base/Archive.h"
#include "base/ScopedWin.h"
#include "base/CmdLineArgs.h"

#include "gui/Layout.h"
#include "gui/UIModels.h"
#include "gui/win/WinGui.h"
#include "gui/win/WebView.h"

#include "Settings.h"
#include "AppTools.h"
#include "AppSettings.h"
#include "Version.h"
#include "SumatraConfig.h"
#include "Translations.h"
#include "SumatraPDF.h"
#include "Flags.h"
#include "Notifications.h"
#include "MainWindow.h"
#include "HomePage.h"
#include "UpdateCheck.h"
#include "UpdateCheckCommon.h"
#include "Installer.h"
#include "InstallerUtil.h"

static Kind kNotifUpdateCheckInProgress = StrL("notifUpdateCheckInProgress").s;
static const Str kSteadfastReleaseBase = StrL("https://github.com/Alsweider/SteadfastPDF/releases/");

// GitHub's release API includes prereleases and stable releases.
static const Str updateInfoURLs[] = {
    StrL("https://api.github.com/repos/Alsweider/SteadfastPDF/releases?per_page=100"),
};
#define kWebisteDownloadPageURL "https://github.com/Alsweider/SteadfastPDF/releases/"

// clang-format on

// prevent multiple update tasks from happening simultaneously
// (this might e.g. happen if a user checks manually very quickly after startup)
static bool gUpdateCheckInProgress = false;

// when true, NotifyUserOfUpdate skips the install-confirmation dialog and just
// installs (set when the user clicks "Download and update" in the pre-release
// update notification)
static bool gUpdateAutoInstall = false;

// the bottom-left "update available" notification (with the download link)
static Kind kNotifUpdateAvailable = StrL("notifUpdateAvailable").s;

bool StartInstallerAutoUpgrade(Str updatePath) {
    // The legacy bare-executable replacement path remains portable-only.
    // Installed Classic updates use the verified package and installer upgrade helper.
    if (!IsRunningInPortableMode()) {
        logf("StartInstallerAutoUpgrade: automatic replacement is limited to portable builds\n");
        return false;
    }
    TempStr cmd = fmt(R"(-update-self-to "%s" -sleep-ms 1000 -exit-when-done)", GetSelfExePathTemp());
    logf("StartInstallerAutoUpgrade: updater cmd: '%s'\n", cmd);
    bool ok = CreateProcessHelper(updatePath, cmd);
    if (!ok) {
        logf("StartInstallerAutoUpgrade: starting the downloaded updater failed\n");
    }
    return ok;
}

// Keep the verified executable open without sharing writes or deletion until
// Windows has created the helper process. The helper revalidates the target.
static bool VerifyUpdateBytesSha256(Str data, Str expectedDigest);

static bool StartInstalledUpdate(UpdateInfo* info) {
    TempStr dir = GetInstalledClassicUpdateDirTemp();
    if (len(dir) == 0 || !info || !file::Exists(info->installerPath)) {
        return false;
    }
    AutoCloseHandle guard = CreateFileW(CWStrTemp(info->installerPath), GENERIC_READ, FILE_SHARE_READ,
                                       nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (guard == INVALID_HANDLE_VALUE) {
        return false;
    }
    BY_HANDLE_FILE_INFORMATION attrs{};
    if (!GetFileInformationByHandle(guard, &attrs) || attrs.nNumberOfLinks != 1 ||
        (attrs.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
        attrs.nFileSizeHigh != 0 || attrs.nFileSizeLow > 128U * 1024U * 1024U) {
        return false;
    }
    Str exeBytes = file::ReadFile(info->installerPath);
    defer { str::Free(exeBytes); };
    if (!VerifyUpdateBytesSha256(exeBytes, info->installerSha256) ||
        !IsMatchingClassicUpdateExe(info->installerPath, info->latestVer)) {
        return false;
    }
    TempStr cmd = fmt("-upgrade-installed -upgrade-installed-from-reader %s -install-dir %s",
                       QuoteCmdLineArgTemp(info->installerSha256), QuoteCmdLineArgTemp(dir));
    return CreateProcessHelper(info->installerPath, cmd);
}

static void OpenUpdateReleasePage(UpdateInfo* updateInfo) {
    Str url = updateInfo ? updateInfo->downloadPage : Str{};
    if (!str::StartsWith(url, StrL("https://github.com/Alsweider/SteadfastPDF/releases/tag/"))) {
        url = StrL(kWebisteDownloadPageURL);
    }
    SumatraLaunchBrowser(url);
}

static void NotifyUserOfUpdate(UpdateInfo* updateInfo) {
    auto installerPathAuto = updateInfo->installerPath;
    // auto-install path: the user already opted in via the "Download and update"
    // link, so skip the confirmation dialog and just install (issue: pre-release
    // one-click update)
    if (gUpdateAutoInstall) {
        gUpdateAutoInstall = false;
        // persist timeOfLastUpdateCheck before a possible ExitProcess
        ScheduleSaveSettings();
        FlushScheduledSaveSettings();
        if (installerPathAuto && file::Exists(installerPathAuto) && StartInstalledUpdate(updateInfo)) {
            PostAppExit();
            return;
        }
        // A failed download or launch leaves the old reader untouched. Offer
        // the ordinary download page explicitly rather than opening it silently.
        if (installerPathAuto) {
            file::Delete(installerPathAuto);
            str::Free(updateInfo->installerPath);
            updateInfo->installerPath = {};
        }
        logf("NotifyUserOfUpdate: verified installed update could not be started\n");
    }

    auto mainInstr = Tr("New version available");
    auto ver = updateInfo->latestVer;
    auto installerPath = updateInfo->installerPath;
    bool didDownloadInstaller = file::Exists(installerPath);
    auto fmtStr = didDownloadInstaller
                      ? Tr("You have version '%s' and version '%s' is available.\nDo you want to install the new version?")
                      : Tr("You have version '%s' and version '%s' is available.");
#ifdef STEADFAST_VERSION
    TempStr currentVer = fmt("v%s", Str(QM(STEADFAST_VERSION)));
#elif defined(PRE_RELEASE_VER)
    TempStr currentVer = fmt("v%u.%u.%u-alpha.%u", CURR_VERSION_COMMA, PRE_RELEASE_VER);
#else
    TempStr currentVer = fmt("v%u.%u.%u", CURR_VERSION_COMMA);
#endif
    TempStr content = fmt(fmtStr.s, currentVer, ver);

    constexpr int kBtnIdDontInstall = 100;
    constexpr int kBtnIdInstall = 101;
    auto title = Tr("SteadfastPDF Update");
    TASKDIALOGCONFIG dialogConfig{};
    TASKDIALOG_BUTTON buttons[2];

    buttons[0].nButtonID = kBtnIdDontInstall;
    auto s = Tr("Don't install");
    buttons[0].pszButtonText = CWStrTemp(s);
    buttons[1].nButtonID = kBtnIdInstall;
    if (didDownloadInstaller) {
        s = Tr("Install and relaunch");
    } else {
        s = Tr("Open download page");
    }
    buttons[1].pszButtonText = CWStrTemp(s);

    DWORD flags =
        TDF_ALLOW_DIALOG_CANCELLATION | TDF_SIZE_TO_CONTENT | TDF_ENABLE_HYPERLINKS | TDF_POSITION_RELATIVE_TO_WINDOW;
    if (trans::IsCurrLangRtl()) {
        flags |= TDF_RTL_LAYOUT;
    }
    dialogConfig.cbSize = sizeof(TASKDIALOGCONFIG);
    dialogConfig.pszWindowTitle = CWStrTemp(title);
    dialogConfig.pszMainInstruction = CWStrTemp(mainInstr);
    dialogConfig.pszContent = CWStrTemp(content);
    dialogConfig.nDefaultButton = kBtnIdInstall;
    dialogConfig.dwFlags = (TASKDIALOG_FLAGS)flags;
    dialogConfig.cxWidth = 0;
    dialogConfig.pfCallback = nullptr;
    dialogConfig.dwCommonButtons = 0;
    dialogConfig.cButtons = dimof(buttons);
    dialogConfig.pButtons = &buttons[0];
    dialogConfig.pszMainIcon = TD_INFORMATION_ICON;
    dialogConfig.hwndParent = updateInfo->hwndParent;

    int buttonPressedId = 0;

    auto hr = TaskDialogIndirect(&dialogConfig, &buttonPressedId, nullptr, nullptr);
    ReportIf(hr == E_INVALIDARG);
    bool doInstall = (hr == S_OK) && (buttonPressedId == kBtnIdInstall);

    // persist timeOfLastUpdateCheck before a possible ExitProcess
    ScheduleSaveSettings();
    FlushScheduledSaveSettings();
    if (!doInstall) {
        file::Delete(installerPath);
        return;
    }

    // if installer not downloaded tell user to download from website
    if (!didDownloadInstaller) {
        OpenUpdateReleasePage(updateInfo);
        return;
    }

    if (StartInstalledUpdate(updateInfo)) {
        // The normal Exit path saves the session and asks about unsaved changes.
        // Never force-terminate the reader to make an update succeed.
        PostAppExit();
    } else {
        file::Delete(installerPath);
        OpenUpdateReleasePage(updateInfo);
    }
}

struct UpdateProgressData {
    HWND hwndForNotif = nullptr;
    i64 nDownloaded = 0;
};

struct DownloadUpdateAsyncData {
    HWND hwndForNotif = nullptr;
    UpdateInfo* updateInfo = nullptr;
    HttpProgress httpProgress = {};

    DownloadUpdateAsyncData() = default;
    ~DownloadUpdateAsyncData() { delete updateInfo; }
};

static void DownloadUpdateFinish(DownloadUpdateAsyncData* data) {
    auto* hwndForNotif = data->hwndForNotif;
    auto* updateInfo = data->updateInfo;
    data->updateInfo = nullptr;
    RemoveNotificationsForGroup(hwndForNotif, kNotifUpdateCheckInProgress);
    // the window that asked may have closed during the download: the dialog
    // would fail and the downloaded installer be deleted
    if (!IsWindow(updateInfo->hwndParent) && len(gWindows) > 0) {
        updateInfo->hwndParent = gWindows[0]->hwndFrame;
    }
    NotifyUserOfUpdate(updateInfo);
    delete updateInfo;
    gUpdateCheckInProgress = false;
    delete data;
}

static void UpdateDownloadProgressNotif(UpdateProgressData* data) {
    TempStr size = FormatFileSizeShortTransTemp(data->nDownloaded);
    logf("UpdateDownloadProgressNotif: %s\n", size);
    auto* wnd = GetNotificationForGroup(data->hwndForNotif, kNotifUpdateCheckInProgress);
    if (wnd) {
        TempStr msg = fmt(Tr("Downloading update: %s").s, size);
        NotificationUpdateMessage(wnd, msg, 0, true);
    } else {
        logf("UpdateDownloadProgressNotif: no wnd\n");
    }
    delete data;
}

static void UpdateProgressCb(UpdateProgressData* data, HttpProgress* progress) {
    logf("UpdateProgressCb: n: %d\n", (int)progress->nDownloaded);
    auto* fnData = new UpdateProgressData;
    fnData->hwndForNotif = data->hwndForNotif;
    fnData->nDownloaded = progress->nDownloaded;
    auto fn = MkFunc0<UpdateProgressData>(UpdateDownloadProgressNotif, fnData);
    uitask::Post(fn, nullptr);
}

static bool VerifyUpdateBytesSha256(Str data, Str expectedDigest) {
    if (!str::StartsWith(expectedDigest, StrL("sha256:")) || len(expectedDigest) != (int)len(StrL("sha256:")) + 64) {
        return false;
    }
    Str expected = Str(expectedDigest.s + len(StrL("sha256:")), 64);
    for (int i = 0; i < len(expected); i++) {
        if (str::HexDigitVal(expected.s[i]) < 0) {
            return false;
        }
    }

    if (len(data) == 0) {
        return false;
    }
    u8 digest[32]{};
    CalcSHA2Digest(data, digest);
    TempStr actual = str::MemToHexTemp(Str((char*)digest, sizeof(digest)));
    return str::EqI(actual, expected);
}

// The release ZIP is not an installer and must never be treated as an EXE.
// Only the exact five-file Classic package layout is accepted. Extract only
// the executable, whose embedded archive supplies the other installed files.
// No entry name is ever interpreted as a filesystem path.
static Str ExtractClassicUpdateExe(Archive& ar) {
    if (ar.format != Archive::Format::Zip || ar.isEncrypted) {
        return {};
    }
    const Str names[] = {StrL("SteadfastPDF/SteadfastPDF.exe"), StrL("SteadfastPDF/libsumatrapdf.dll"),
                         StrL("SteadfastPDF/PdfFilter.dll"), StrL("SteadfastPDF/PdfPreview.dll"),
                         StrL("SteadfastPDF/sumatrapdf-tool.exe")};
    bool seen[dimofi(names)]{};
    bool directory = false;
    int exeId = -1;
    i64 total = 0;
    for (auto* fi : ar.GetFileInfos()) {
        TempStr normalized = str::DupTemp(fi->name);
        for (int i = 0; i < len(normalized); i++) {
            if (normalized.s[i] == '\\') {
                normalized.s[i] = '/';
            }
        }
        if (fi->isDir) {
            if (directory || (!str::Eq(normalized, StrL("SteadfastPDF/")) && !str::Eq(normalized, StrL("SteadfastPDF"))) ||
                fi->fileSizeUncompressed != 0) {
                return {};
            }
            directory = true;
            continue;
        }
        int j = 0;
        while (j < dimofi(names) && !str::Eq(normalized, names[j])) {
            j++;
        }
        constexpr int kMaxMember = 128 * 1024 * 1024;
        if (j == dimofi(names) || seen[j] || fi->fileSizeUncompressed <= 0 ||
            fi->fileSizeUncompressed > kMaxMember) {
            return {};
        }
        total += fi->fileSizeUncompressed;
        if (total > 256LL * 1024 * 1024) {
            return {};
        }
        seen[j] = true;
        if (j == 0) {
            exeId = fi->fileId;
        }
    }
    for (bool present : seen) {
        if (!present) {
            return {};
        }
    }
    auto* entry = ar.GetFileDataById(exeId);
    if (!entry || !entry->data || entry->failed) {
        return {};
    }
    return Str(entry->data, entry->fileSizeUncompressed);
}

static bool WriteNewUpdateExe(Str path, Str data) {
    HANDLE h = CreateFileW(CWStrTemp(path), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return false;
    }
    DWORD written = 0;
    bool ok = WriteFile(h, data.s, (DWORD)len(data), &written, nullptr) && written == (DWORD)len(data);
    ok = ok && FlushFileBuffers(h);
    ok = CloseHandle(h) && ok;
    if (!ok) {
        file::Delete(path);
    }
    return ok;
}

static void DownloadUpdateAsync(DownloadUpdateAsyncData* data) {
    auto* hwndForNotif = data->hwndForNotif;
    auto* updateInfo = data->updateInfo;

    constexpr i64 kMaxUpdateDownloadSize = 256LL * 1024 * 1024;
    // GetTempFilePathTemp reserves a unique file. Download there rather than
    // naming the ZIP .exe, and verify the bytes before opening the archive.
    TempStr stub = GetTempFilePathTemp(StrL("sum"));
    TempStr updatePath = len(stub) > 0 ? str::JoinTemp(stub, StrL(".exe")) : Str{};
    UpdateProgressData pd;
    pd.hwndForNotif = hwndForNotif;
    auto cb = MkFunc1<UpdateProgressData, HttpProgress*>(UpdateProgressCb, &pd);
    bool ok = len(stub) > 0 && HttpGetToFile(updateInfo->dlURL, stub, cb, kMaxUpdateDownloadSize);
    if (ok) {
        AutoCloseHandle zipGuard = CreateFileW(CWStrTemp(stub), GENERIC_READ, FILE_SHARE_READ,
                                              nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        BY_HANDLE_FILE_INFORMATION attrs{};
        bool regular = zipGuard != INVALID_HANDLE_VALUE && GetFileInformationByHandle(zipGuard, &attrs) &&
                       attrs.nNumberOfLinks == 1 && attrs.nFileSizeHigh == 0 &&
                       attrs.nFileSizeLow <= kMaxUpdateDownloadSize &&
                       !(attrs.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
        Str bytes = regular ? file::ReadFile(stub) : Str{};
        defer { str::Free(bytes); };
        Archive ar;
        if (VerifyUpdateBytesSha256(bytes, updateInfo->dlSha256) && ar.OpenFromData(bytes, false)) {
            Str exe = ExtractClassicUpdateExe(ar);
            if (exe && WriteNewUpdateExe(updatePath, exe)) {
                if (IsMatchingClassicUpdateExe(updatePath, updateInfo->latestVer)) {
                    u8 digest[32]{};
                    CalcSHA2Digest(exe, digest);
                    updateInfo->installerSha256 =
                        str::Dup(str::JoinTemp(StrL("sha256:"), str::MemToHexTemp(Str((char*)digest, sizeof(digest)))));
                    updateInfo->installerPath = str::Dup(updatePath);
                } else {
                    file::Delete(updatePath);
                }
            }
        }
    }
    if (len(stub) > 0) {
        file::Delete(stub);
    }
    if (len(updateInfo->installerPath) == 0) {
        logf("DownloadUpdateAsync: Classic package verification or extraction failed\n");
    }

    // process the rest on ui thread to avoid threading issues
    auto fn = MkFunc0<DownloadUpdateAsyncData>(DownloadUpdateFinish, data);
    uitask::Post(fn, "TaskShowAutoUpdateDialog");
}

// Surface an available update with an explicit download action.
static void ShowUpdateAvailableNotification(MainWindow* win, UpdateInfo* updateInfo) {
    if (!win || !updateInfo) {
        return;
    }
    TempStr link = fmt("[%s](CmdInstallPrereleaseUpdate)", Tr("Update"));
    // pre-release "Latest" is a build number (e.g. 17616); show as 3.7.17616
    TempStr displayVer = updateInfo->latestVer;
    if (!str::ContainsChar(displayVer, '.')) {
        displayVer = fmt("%s.%s", StrL(CURR_VERSION_MAJOR_STRA), displayVer);
    }
    TempStr msg;
    if (updateInfo->builtOn) {
        msg = fmt(Tr("Version %s from %s available. %s").s, displayVer, updateInfo->builtOn, link);
    } else {
        msg = fmt(Tr("Version %s available. %s").s, displayVer, link);
    }
    NotificationCreateArgs args;
    args.win = win;
    args.msg = msg;
    args.warning = true; // yellowish background so it stands out
    args.groupId = kNotifUpdateAvailable;
    args.timeoutMs = 0; // persist until the user clicks the link or closes it
    args.corner = NotifCorner::BottomLeft;
    args.xMargin = 2;
    args.yMargin = 2;
    ShowNotification(args);
}

// called when the user clicks "Download and update" in the pre-release update
// notification: download the pending update and (via gUpdateAutoInstall) install
// it without the confirmation dialog
// download + install the update surfaced by the pre-release update notification
void DownloadAndInstallPendingUpdate(MainWindow* win) {
    if (!win || !gPendingUpdate) {
        return;
    }
    if (!HasPermission(Perm::InternetAccess) || !HasPermission(Perm::SavePreferences) ||
        len(GetInstalledClassicUpdateDirTemp()) == 0) {
        delete gPendingUpdate;
        gPendingUpdate = nullptr;
        RemoveNotificationsForGroup(win->hwndCanvas, kNotifUpdateAvailable);
        return;
    }
    // a check or download is running: it offers the update itself. Starting
    // a second one ran two downloads, and the first to finish installed
    // without asking
    if (gUpdateCheckInProgress) {
        return;
    }
    UpdateInfo* updateInfo = gPendingUpdate;
    gPendingUpdate = nullptr;
    gUpdateAutoInstall = true;

    HWND hwndForNotif = win->hwndCanvas;
    updateInfo->hwndParent = win->hwndFrame;
    RemoveNotificationsForGroup(hwndForNotif, kNotifUpdateAvailable);

    // progress notification updated by UpdateDownloadProgressNotif (same group)
    NotificationCreateArgs nargs;
    nargs.hwndParent = hwndForNotif;
    nargs.msg = Tr("Downloading update...");
    nargs.warning = true;
    nargs.groupId = kNotifUpdateCheckInProgress;
    nargs.timeoutMs = 0;
    nargs.corner = NotifCorner::BottomLeft;
    nargs.xMargin = 2;
    nargs.yMargin = 2;
    ShowNotification(nargs);

    gUpdateCheckInProgress = true;
    auto* fnData = new DownloadUpdateAsyncData;
    fnData->hwndForNotif = hwndForNotif;
    fnData->updateInfo = updateInfo;
    auto fn = MkFunc0<DownloadUpdateAsyncData>(DownloadUpdateAsync, fnData);
    RunAsync(fn, StrL("DownloadUpdateAsync"));
}

static TempStr CurrentUpdateVersionKeyTemp() {
#ifdef STEADFAST_VERSION
    return StrL(QM(STEADFAST_VERSION_KEY));
#elif defined(PRE_RELEASE_VER)
    return fmt("%u.%u.%u.0.%u", CURR_VERSION_COMMA, PRE_RELEASE_VER);
#else
    return fmt("%u.%u.%u.1.0", CURR_VERSION_COMMA);
#endif
}

static bool ShouldDownloadUpdate(UpdateInfo* updateInfo) {
    if (gIsDebugBuild || gIsStoreBuild || !static_cast<bool>(updateInfo->versionKey)) {
        return false;
    }
    TempStr myVersionKey = CurrentUpdateVersionKeyTemp();
    return CompareProgramVersion(updateInfo->versionKey, myVersionKey) > 0;
}

static HRESULT CALLBACK TaskDialogHyperlinkCallback(HWND /*hwnd*/, UINT msg, WPARAM /*wParam*/, LPARAM lParam,
                                                    LONG_PTR /*lpRefData*/) {
    if (msg != TDN_HYPERLINK_CLICKED) {
        return S_OK;
    }
    // our dialogs only link to our website
    TempStr url = ToUtf8Temp((WCHAR*)lParam);
    if (str::StartsWith(url, StrL("https://github.com/Alsweider/SteadfastPDF/releases/"))) {
        SumatraLaunchBrowser(url);
    }
    return S_OK;
}

constexpr int kUrlHexHead = 40;
// the update info is under 2 KB, and gets logged whole
constexpr i64 kUpdateInfoMaxBytes = 1024LL * 1024;

static TempStr HexHeadTemp(Str s, int nMax) {
    if (!s.s || len(s) <= 0) {
        return StrL("");
    }
    int n = std::min(len(s), nMax);
    return str::MemToHexTemp(Str(s.s, n));
}

static void NotifySuspiciousUpdate(HWND hwndParent, Str dlURL) {
    logf("NotifySuspiciousUpdate: suspicious download url '%s'\n", dlURL);
    logf("  urlLen=%d hostLen=%d host='%s'\n", len(dlURL), len(kSteadfastReleaseBase), kSteadfastReleaseBase);
    logf("  url hex[0..%d]=%s\n", kUrlHexHead, HexHeadTemp(dlURL, kUrlHexHead));
    logf("  host hex[0..%d]=%s\n", kUrlHexHead, HexHeadTemp(kSteadfastReleaseBase, kUrlHexHead));
    ReportIf(true);
    auto title = Tr("SteadfastPDF Update");
    auto content = fmt(R"(Suspicious update.

Download link should come from <a href="%s">%s</a> but is %s.

Visit <a href="%s">%s</a> to download the latest version.)",
                       kSteadfastReleaseBase, kSteadfastReleaseBase, NoLinkMarkupTemp(dlURL), kSteadfastReleaseBase,
                       kSteadfastReleaseBase);

    TASKDIALOGCONFIG dialogConfig{};
    DWORD flags =
        TDF_ALLOW_DIALOG_CANCELLATION | TDF_SIZE_TO_CONTENT | TDF_ENABLE_HYPERLINKS | TDF_POSITION_RELATIVE_TO_WINDOW;
    if (trans::IsCurrLangRtl()) {
        flags |= TDF_RTL_LAYOUT;
    }

    constexpr int kBtnIdVisitWebsite = 100;
    TASKDIALOG_BUTTON buttons[1];
    buttons[0].nButtonID = kBtnIdVisitWebsite;
    buttons[0].pszButtonText = CWStrTemp(Tr("Visit &Website"));

    dialogConfig.cbSize = sizeof(TASKDIALOGCONFIG);
    dialogConfig.pszWindowTitle = CWStrTemp(title);
    dialogConfig.pszContent = CWStrTemp(content);
    dialogConfig.dwFlags = (TASKDIALOG_FLAGS)flags;
    dialogConfig.dwCommonButtons = TDCBF_CLOSE_BUTTON;
    dialogConfig.cButtons = dimof(buttons);
    dialogConfig.pButtons = buttons;
    dialogConfig.nDefaultButton = kBtnIdVisitWebsite;
    dialogConfig.pszMainIcon = TD_WARNING_ICON;
    dialogConfig.hwndParent = hwndParent;
    dialogConfig.pfCallback = TaskDialogHyperlinkCallback;
    int buttonPressedId = 0;
    TaskDialogIndirect(&dialogConfig, &buttonPressedId, nullptr, nullptr);
    if (buttonPressedId == kBtnIdVisitWebsite) {
        SumatraLaunchBrowser(kSteadfastReleaseBase);
    }
}

// Shown only for a user-initiated update check that couldn't download/parse the
// update info. Tells the user and points them at the download page so they can
// update manually (e.g. if TLS validation or the network failed).
static void NotifyUpdateCheckFailed(HWND hwndParent, DWORD err) {
    logf("NotifyUpdateCheckFailed: err=%#x\n", (unsigned)err);
    auto title = Tr("SteadfastPDF Update");
    auto mainInstr = Tr("Couldn't check for updates");
    TempStr msg = fmt(Tr("Couldn't download update information (error %#x).").s, err);
    TempStr content = fmt(R"(%s

Visit <a href="%s">%s</a> to download the latest version.)",
                          msg, StrL(kWebisteDownloadPageURL), StrL(kWebisteDownloadPageURL));

    TASKDIALOGCONFIG dialogConfig{};
    DWORD flags =
        TDF_ALLOW_DIALOG_CANCELLATION | TDF_SIZE_TO_CONTENT | TDF_ENABLE_HYPERLINKS | TDF_POSITION_RELATIVE_TO_WINDOW;
    if (trans::IsCurrLangRtl()) {
        flags |= TDF_RTL_LAYOUT;
    }

    constexpr int kBtnIdVisitWebsite = 100;
    TASKDIALOG_BUTTON buttons[1];
    buttons[0].nButtonID = kBtnIdVisitWebsite;
    buttons[0].pszButtonText = CWStrTemp(Tr("Visit &Website"));

    dialogConfig.cbSize = sizeof(TASKDIALOGCONFIG);
    dialogConfig.pszWindowTitle = CWStrTemp(title);
    dialogConfig.pszMainInstruction = CWStrTemp(mainInstr);
    dialogConfig.pszContent = CWStrTemp(content);
    dialogConfig.dwFlags = (TASKDIALOG_FLAGS)flags;
    dialogConfig.dwCommonButtons = TDCBF_CLOSE_BUTTON;
    dialogConfig.cButtons = dimof(buttons);
    dialogConfig.pButtons = buttons;
    dialogConfig.nDefaultButton = kBtnIdVisitWebsite;
    dialogConfig.pszMainIcon = TD_WARNING_ICON;
    dialogConfig.hwndParent = hwndParent;
    dialogConfig.pfCallback = TaskDialogHyperlinkCallback;
    int buttonPressedId = 0;
    TaskDialogIndirect(&dialogConfig, &buttonPressedId, nullptr, nullptr);
    if (buttonPressedId == kBtnIdVisitWebsite) {
        SumatraLaunchBrowser(StrL(kWebisteDownloadPageURL));
    }
}

static DWORD MaybeStartUpdateDownload(HWND hwndParent, HttpRsp* rsp, UpdateCheck updateCheckType) {
    Str url = rsp->url;
    str::Builder* data = &rsp->data;
    UpdateInfoFetch kind = ClassifyUpdateInfoFetch(url, (int)rsp->error, (int)rsp->httpStatusCode, len(*data),
                                                   updateInfoURLs, dimof(updateInfoURLs));
    if (kind == UpdateInfoFetch::TransportError) {
        logf("ShowAutoUpdateDialog: http get of '%s' failed with %d\n", url, (int)rsp->error);
        return rsp->error;
    }
    if (kind == UpdateInfoFetch::BadStatus) {
        logf("ShowAutoUpdateDialog: http get of '%s' failed with code %d\n", url, (int)rsp->httpStatusCode);
        return ERROR_WINHTTP_INVALID_URL;
    }
    if (kind == UpdateInfoFetch::UnlistedUrl) {
        logf("ShowAutoUpdateDialog: '%s' is not a valid url\n", url);
        return ERROR_WINHTTP_INVALID_URL;
    }
    if (kind == UpdateInfoFetch::EmptyBody) {
        logf("ShowAutoUpdateDialog: empty response from url '%s'\n", url);
        return ERROR_WINHTTP_CONNECTION_ERROR;
    }

    // Automatic installation is limited to the exact registered Classic x64
    // stable edition. Portable, nonstandard and pre-release builds keep the
    // existing download-page fallback.
    Str asset = !gIsPreReleaseBuild && len(GetInstalledClassicUpdateDirTemp()) > 0
                    ? StrL("SteadfastPDF-Classic-64.zip") : Str{};
    UpdateInfo* updateInfo = ParseGitHubReleaseInfo(ToStr(*data), asset, gIsPreReleaseBuild);
    if (!updateInfo) {
        logf("ShowAutoUpdateDialog: ParseGitHubReleaseInfo() failed. URL: '%s'\nAuto update data:\n%s\n", url,
             ToStr(*data));
        return ERROR_WINHTTP_INVALID_SERVER_RESPONSE;
    }
    updateInfo->hwndParent = hwndParent;

    MainWindow* win = FindMainWindowByHwnd(hwndParent);
    if (!win) {
        // could be destroyed since we issued update check
        delete updateInfo;
        return 0;
    }
    HWND hwndForNotif = win->hwndCanvas;
    if (!ShouldDownloadUpdate(updateInfo)) {
        TempStr myVer = CurrentUpdateVersionKeyTemp();
        logf("ShowAutoUpdateDialog: myVer >= latestVer ('%s' >= '%s')\n", myVer, updateInfo->versionKey);
        /* if automated => don't notify that there is no new version */
        if (updateCheckType == UpdateCheck::UserInitiated) {
            auto* wnd = GetNotificationForGroup(hwndForNotif, kNotifUpdateCheckInProgress);
            if (wnd) {
                NotificationUpdateMessage(wnd, Tr("You have the latest version."), 5 * 1000, true);
            }
        }
        delete updateInfo;
        return 0;
    }

    Str digestHex;
    if (len(updateInfo->dlURL) == 0 || !ParseSha256Digest(updateInfo->dlSha256, &digestHex) ||
        !str::StartsWith(updateInfo->dlSha256, StrL("sha256:"))) {
        // Unsupported configurations and missing packages use the release page.
        logf("ShowAutoUpdateDialog: didn't find download url. Auto update data:\n%s\n", ToStr(*data));
        RemoveNotificationsForGroup(win, kNotifUpdateCheckInProgress);
        NotifyUserOfUpdate(updateInfo);
        delete updateInfo;
        return 0;
    }

    if (!IsTrustedUpdateDlUrl(updateInfo->dlURL)) {
        RemoveNotificationsForGroup(win, kNotifUpdateCheckInProgress);
        NotifySuspiciousUpdate(hwndParent, updateInfo->dlURL);
        delete updateInfo;
        return 0;
    }

    // An automatic check is not consent to download a full program package.
    // Present the existing explicit Update action for manual checks as well.
    RemoveNotificationsForGroup(hwndForNotif, kNotifUpdateCheckInProgress);
    delete gPendingUpdate;       // drop any update from a previous check
    gPendingUpdate = updateInfo; // take ownership (freed when installed/replaced)
    ShowUpdateAvailableNotification(win, updateInfo);
    return 0;
}

struct UpdateCheckAsyncData {
    MainWindow* win = nullptr;
    UpdateCheck updateCheckType = UpdateCheck::Automatic;
    HttpRsp* rsp = nullptr;
    UpdateCheckAsyncData() = default;
    ~UpdateCheckAsyncData() { delete rsp; }
};

static void UpdateCheckFinish(UpdateCheckAsyncData* data) {
    log(StrL("UpdateCheckFinish\n"));
    gUpdateCheckInProgress = false;

    AutoDelete delData(data);

    auto updateCheckType = data->updateCheckType;
    auto* rsp = data->rsp;
    MainWindow* win = nullptr;
    if (IsMainWindowValidAndNotClosing(data->win)) {
        win = data->win;
    } else {
        if (len(gWindows) > 0) {
            win = gWindows[0];
        }
    }
    if (!win) {
        return;
    }
    HWND hwnd = win->hwndFrame;
    DWORD err = MaybeStartUpdateDownload(hwnd, rsp, updateCheckType);
    if ((err != 0) && (updateCheckType == UpdateCheck::UserInitiated)) {
        RemoveNotificationsForGroup(win, kNotifUpdateCheckInProgress);
        // a manual check that couldn't fetch update info: tell the user and point
        // them at the website so they can update manually
        NotifyUpdateCheckFailed(hwnd, err);
    }
}

static void UpdateCheckAsync(UpdateCheckAsyncData* data) {
    Str uri = updateInfoURLs[0];
    HttpRsp* rsp = HttpGet(uri, kUpdateInfoMaxBytes);
    logf("UpdateCheckAsync: response from '%s': error=%d, status=%d, %d bytes\n", rsp->url, (int)rsp->error,
         (int)rsp->httpStatusCode, len(rsp->data));
    data->rsp = rsp;
    auto fn = MkFunc0<UpdateCheckAsyncData>(UpdateCheckFinish, data);
    uitask::Post(fn, "TaskUpdateCheckFinish");
}

// start auto-update check by downloading auto-update information from url
// on a background thread and processing the retrieved data on ui thread
// if autoCheck is true, this is a check *not* triggered by explicit action
// of the user and therefore will show less UI
void StartAsyncUpdateCheck(MainWindow* win, UpdateCheck updateCheckType) {
    // The published self-updating executable is currently Windows x64 only.
    if (!IsProcess64() || IsArmBuild()) {
        if (updateCheckType == UpdateCheck::UserInitiated) {
            SumatraLaunchBrowser(StrL(kWebisteDownloadPageURL));
        }
        return;
    }
    if (!ShouldCheckForUpdate(updateCheckType, gUpdateCheckInProgress)) {
        return;
    }

    logf("StartAsyncUpdateCheck: updateCheckType=%d\n", (int)updateCheckType);
    if (UpdateCheck::UserInitiated == updateCheckType) {
        NotificationCreateArgs args;
        args.win = win;
        args.msg = Tr("Checking for update...");
        args.warning = true;
        args.timeoutMs = 0;
        args.groupId = kNotifUpdateCheckInProgress;
        ShowNotification(args);
    }
    GetSystemTimeAsFileTime(&gSettings->timeOfLastUpdateCheck);
    gUpdateCheckInProgress = true;

    // data freed in UpdateCheckFinish()
    auto* data = new UpdateCheckAsyncData();
    data->win = win;
    data->updateCheckType = updateCheckType;
    auto fn = MkFunc0<UpdateCheckAsyncData>(UpdateCheckAsync, data);
    RunAsync(fn, StrL("UpdateCheckAsync"));
}

#if IS_DEBUG
#include "base/tests/UtAssert.h"


// A minimal stored ZIP in memory, using real local/central headers and the
// CRC32 of the one-byte payload "x". Exercise the actual archive reader,
// without network access or requiring an external archiver.
static void ClassicUpdateZipTests() {
    const char* names[] = {"SteadfastPDF/SteadfastPDF.exe", "SteadfastPDF/libsumatrapdf.dll",
                           "SteadfastPDF/PdfFilter.dll", "SteadfastPDF/PdfPreview.dll",
                           "SteadfastPDF/sumatrapdf-tool.exe"};
    auto test = [&](const char** entries, int count, bool expected) {
        str::Builder zip;
        auto word = [&](u32 value, int bytes) {
            char b[4]{};
            for (int i = 0; i < bytes; i++) {
                b[i] = (char)(value >> (i * 8));
            }
            zip.Append(Str(b, bytes));
        };
        u32 offsets[8]{};
        utassert(count <= dimofi(offsets));
        for (int i = 0; i < count; i++) {
            offsets[i] = (u32)len(zip);
            word(0x04034b50, 4);
            word(20, 2); word(0, 2); word(0, 2); word(0, 2); word(0, 2);
            word(0x8cdc1683, 4); word(1, 4); word(1, 4);
            word((u32)strlen(entries[i]), 2); word(0, 2);
            zip.Append(Str(entries[i]));
            zip.Append(StrL("x"));
        }
        u32 central = (u32)len(zip);
        for (int i = 0; i < count; i++) {
            word(0x02014b50, 4);
            word(20, 2); word(20, 2); word(0, 2); word(0, 2); word(0, 2); word(0, 2);
            word(0x8cdc1683, 4); word(1, 4); word(1, 4);
            word((u32)strlen(entries[i]), 2); word(0, 2); word(0, 2);
            word(0, 2); word(0, 2); word(0, 4); word(offsets[i], 4);
            zip.Append(Str(entries[i]));
        }
        u32 centralSize = (u32)len(zip) - central;
        word(0x06054b50, 4); word(0, 2); word(0, 2); word((u32)count, 2); word((u32)count, 2);
        word(centralSize, 4); word(central, 4); word(0, 2);
        Archive a;
        utassert(a.OpenFromData(ToStr(zip), false));
        Str result = ExtractClassicUpdateExe(a);
        utassert(expected ? str::Eq(result, StrL("x")) : len(result) == 0);
    };
    test(names, dimofi(names), true);
    test(names, dimofi(names) - 1, false);
    const char* duplicate[] = {names[0], names[1], names[2], names[3], names[4], names[0]};
    test(duplicate, dimofi(duplicate), false);
    const char* traversal[] = {names[0], names[1], names[2], names[3], names[4], "SteadfastPDF/../other.exe"};
    test(traversal, dimofi(traversal), false);
    const char* wrongEdition[] = {"SteadfastPDF/SteadfastPDF-NG.exe", names[1], names[2], names[3], names[4]};
    test(wrongEdition, dimofi(wrongEdition), false);
    utassert(VerifyUpdateBytesSha256(StrL("x"), StrL("sha256:2d711642b726b04401627ca9fbac32f5c8530fb1903cc4db02258717921a4881")));
    utassert(!VerifyUpdateBytesSha256(StrL("y"), StrL("sha256:2d711642b726b04401627ca9fbac32f5c8530fb1903cc4db02258717921a4881")));
    utassert(!VerifyUpdateBytesSha256(StrL("x"), {}));
}

void UpdateTempFileTests() {
    ClassicUpdateZipTests();
    utassert(IsUpdateTempFileName(StrL("sum17E3.tmp")));
    utassert(IsUpdateTempFileName(StrL("sum17E3.tmp.exe")));
    utassert(IsUpdateTempFileName(StrL("SUM17e3.TMP.EXE")));
    utassert(!IsUpdateTempFileName(StrL("sum17E3.tmp.exe.bak")));
    utassert(!IsUpdateTempFileName(StrL("SumatraPDF.exe")));
    utassert(!IsUpdateTempFileName(StrL("sum.tmp.exe")));
    utassert(!IsUpdateTempFileName(StrL("sum17E.tmp.exe")));
    utassert(!IsUpdateTempFileName(StrL("sumatra.tmp.exe")));

    TempStr dir = GetTempFilePathTemp(StrL("upd"));
    utassert(len(dir) > 0);
    utassert(file::Delete(dir));
    utassert(dir::Create(dir));
    defer {
        dir::RemoveAll(dir);
    };

    TempStr stub = path::JoinTemp(dir, StrL("sumABCD.tmp"));
    TempStr exe = path::JoinTemp(dir, StrL("sumABCD.tmp.exe"));
    TempStr fresh = path::JoinTemp(dir, StrL("sum1234.tmp.exe"));
    TempStr keep = path::JoinTemp(dir, StrL("keep.exe"));
    TempStr other = path::JoinTemp(dir, StrL("sumatra.tmp.exe"));
    TempStr busy = path::JoinTemp(dir, StrL("sumBEEF.tmp"));
    utassert(file::WriteFile(stub, StrL("")));
    utassert(file::WriteFile(exe, StrL("installer")));
    utassert(file::WriteFile(fresh, StrL("new")));
    utassert(file::WriteFile(keep, StrL("x")));
    utassert(file::WriteFile(other, StrL("x")));
    utassert(file::WriteFile(busy, StrL("busy")));

    DeleteStaleUpdateTemps(dir, exe, 0);
    utassert(!file::Exists(stub));
    utassert(file::Exists(exe));
    utassert(!file::Exists(fresh));
    utassert(file::Exists(keep));
    utassert(file::Exists(other));
    utassert(file::Exists(busy));

    utassert(file::WriteFile(stub, StrL("")));
    DeleteStaleUpdateTemps(dir, {}, 100000000);
    utassert(!file::Exists(stub));
    utassert(file::Exists(exe));
    utassert(file::Exists(keep));
    utassert(file::Exists(other));
    utassert(file::Exists(busy));
}
#endif
