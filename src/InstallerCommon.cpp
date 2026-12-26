/* Copyright 2022 the SumatraPDF project authors (see AUTHORS file).
   License: GPLv3 */

// code used in both Installer.cpp and Uninstaller.cpp

#include "base/Base.h"
#include "base/AutoWin.h"
#include "base/File.h"
#include "base/Win.h"
#include "base/Timer.h"

#include "Translations.h"

#include "RegistryPreview.h"
#include "RegistrySearchFilter.h"

#include "Settings.h"
#include "SumatraConfig.h"
#include "Flags.h"
#include "Version.h"
#include "gui/UIModels.h"
#include "gui/Layout.h"
#include "gui/win/WinGui.h"
#include "gui/Dpi.h"
#include "gui/PlatformFont.h"
#include "gui/Gfx.h"
#include "gui/VirtCtrl.h"

#include "Installer.h"
#include "InstallerUtil.h"
#include "BridgeAnimation.h"

// set to true to enable shadow effect
constexpr bool kDrawMsgTextShadow = false;

using Gdiplus::Bitmap;
using Gdiplus::Font;
using Gdiplus::FontStyleRegular;
using Gdiplus::Graphics;
using Gdiplus::Image;
using Gdiplus::SolidBrush;
using Gdiplus::StringAlignmentCenter;
using Gdiplus::StringFormat;
using Gdiplus::StringFormatFlagsDirectionRightToLeft;
using Gdiplus::UnitPixel;

Gdiplus::Color kColorMsgWelcome(51, 65, 77);
Gdiplus::Color kColorMsgOk(42, 87, 67);
Gdiplus::Color kColorMsgInstallation(51, 65, 77);
Gdiplus::Color kColorMsgFailed(155, 54, 41);

HWND gHwndFrame = nullptr;
int gBottomPartDy = 0;
int gButtonDy = 0;

static Str gMsg;
static Gdiplus::Color gMsgColor;

void SetMsg(Str msg, Gdiplus::Color color) {
    str::ReplaceWithCopy(&gMsg, msg);
    gMsgColor = color;
}

// whether the previous installation registered the search filter / previewer
void GetPrevInstallShellExt(PreviousInstallationInfo* info) {
    info->searchFilterInstalled = IsSearchFilterInstalled();
    PreviewHandlers ours = GetOurPreviewHandlers();
    PreviewHandlers foreign = GetForeignPreviewHandlers();
    info->previewInstalled = ours.preview != 0;
    info->thumbnailsInstalled = ours.thumbnails != 0;
    info->foreignPreview = foreign.preview;
    info->foreignThumbnails = foreign.thumbnails;
    logf("GetPrevInstallShellExt: search filter: %d, preview: %d, thumbnails: %d, foreign: 0x%x 0x%x\n",
         (int)info->searchFilterInstalled, (int)info->previewInstalled, (int)info->thumbnailsInstalled, foreign.preview,
         foreign.thumbnails);
}

static TempStr GetExistingInstallationFilePathTemp(Str name) {
    TempStr dir = GetExistingInstallationDirTemp();
    if (len(dir) == 0) {
        return {};
    }
    return path::JoinTemp(dir, name);
}

TempStr GetShortcutPathTemp(int csidl) {
    TempStr dir = GetSpecialFolderTemp(csidl, false);
    if (len(dir) == 0) {
        return {};
    }
    TempStr lnkName = str::JoinTemp(StrL(kAppName), StrL(".lnk"));
    return path::JoinTemp(dir, lnkName);
}

constexpr const char* kSearchFilterDllName = "PdfFilter.dll";

void RegisterSearchFilter(bool allUsers, Str installDir) {
    TempStr dllPath = GetInstallationFilePathTemp(installDir, Str(kSearchFilterDllName));
    logf("RegisterSearchFilter() dllPath=%s\n", dllPath);
    bool ok = InstallSearchFilter(dllPath, allUsers);
    if (ok) {
        log(StrL("  did register\n"));
        return;
    }
    log(StrL("  failed to register\n"));
    NotifyFailed(Tr("Couldn't install PDF search filter"));
}

void UnRegisterSearchFilter() {
    TempStr dllPath = GetExistingInstallationFilePathTemp(Str(kSearchFilterDllName));
    logf("UnRegisterSearchFilter() dllPath=%s\n", dllPath);
    bool ok = UninstallSearchFilter();
    if (ok) {
        log(StrL("  did unregister\n"));
        return;
    }
    log(StrL("  failed to unregister\n"));
    NotifyFailed(Tr("Couldn't uninstall SteadfastPDF search filter"));
}

constexpr const char* kPreviewDllName = "PdfPreview.dll";

void RegisterPreviewer(bool allUsers, Str installDir, const PreviewHandlers& which) {
    TempStr dllPath = GetInstallationFilePathTemp(installDir, Str(kPreviewDllName));
    logf("RegisterPreviewer() dllPath=%s\n", dllPath);
    bool ok = InstallPreviewDll(dllPath, allUsers, which);
    if (ok) {
        log(StrL("  did register\n"));
        return;
    }
    log(StrL("  failed to register\n"));
    NotifyFailed(Tr("Couldn't install PDF previewer"));
}

void UnRegisterPreviewer() {
    TempStr dllPath = GetExistingInstallationFilePathTemp(Str(kPreviewDllName));
    logf("UnRegisterPreviewer() dllPath=%s\n", dllPath);
    bool ok = UninstallPreviewDll();
    if (ok) {
        log(StrL("  did unregister\n"));
        return;
    }
    log(StrL(" failed to unregister\n"));
    NotifyFailed(Tr("Couldn't uninstall PDF previewer"));
}

bool ApplyShellOptions(Str changes) {
    constexpr Str kOptionValues = StrL("k01");
    if (len(changes) != 2 || !str::ContainsChar(kOptionValues, changes.s[0]) ||
        !str::ContainsChar(kOptionValues, changes.s[1]) || !CanConfigureFileAssociations() ||
        !IsProcessAndOsArchSame()) {
        return false;
    }
    char search = changes.s[0];
    char thumbnails = changes.s[1];
    PreviousInstallationInfo info;
    GetPreviousInstallInfo(&info);
    if (len(info.installationDir) == 0) {
        return false;
    }
    if (info.allUsers && !IsProcessRunningElevated()) {
        TempStr args = fmt("-apply-shell-options %s", changes);
        AutoCoUninitialize com;
        return RunElevatedAndWait(GetSelfExePathTemp(), args) == 0;
    }

    TempStr filter = path::JoinTemp(info.installationDir, Str(kSearchFilterDllName));
    TempStr preview = path::JoinTemp(info.installationDir, Str(kPreviewDllName));
    if ((search == '1' && !file::Exists(filter)) || (thumbnails == '1' && !file::Exists(preview))) {
        return false;
    }
    HKEY root = info.allUsers ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    bool ok = true;
    if (search == '1') {
        ok = InstallSearchFilter(filter, info.allUsers);
    } else if (search == '0') {
        ok = UninstallSearchFilter(root);
    }
    if (thumbnails == '1') {
        ok &= InstallPreviewDll(preview, info.allUsers, {0, kAllPreviewExts});
    } else if (thumbnails == '0') {
        ok &= UninstallThumbnails(root);
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return ok;
}

// Kill processes that have any of our install-dir modules loaded:
// libsumatrapdf.dll, PdfFilter.dll, PdfPreview.dll, SteadfastPDF.exe.
// dllhost/prevhost/SearchFilterHost load the shell-extension DLLs; they may
// keep PdfFilter.dll locked even after libsumatrapdf.dll was renamed aside.
// returns false if there are processes and we failed to kill them
bool KillProcessesUsingInstallationDir(Str dir) {
    logf("KillProcessesUsingInstallationDir('%s')\n", dir);
    if (len(dir) == 0) {
        return true;
    }
    TempStr libsumatrapdf = path::JoinTemp(dir, StrL("libsumatrapdf.dll"));
    TempStr libmupdfLegacy = path::JoinTemp(dir, StrL("libmupdf.dll")); // through 3.6
    TempStr filterDll = path::JoinTemp(dir, Str(kSearchFilterDllName));
    TempStr previewDll = path::JoinTemp(dir, Str(kPreviewDllName));
    TempStr exePath = path::JoinTemp(dir, Str(kExeName));

    AutoCloseHandle snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (INVALID_HANDLE_VALUE == snap) {
        return false;
    }

    bool killedAllProcesses = true;
    PROCESSENTRY32W proc{};
    proc.dwSize = sizeof(proc);
    BOOL ok = Process32First(snap, &proc);
    while (ok) {
        DWORD procID = proc.th32ProcessID;
        bool uses = IsProcessUsingFiles(procID, libsumatrapdf, libmupdfLegacy) ||
                    IsProcessUsingFiles(procID, filterDll, previewDll) || IsProcessUsingFiles(procID, exePath, {});
        if (uses) {
            TempStr s = ToUtf8Temp(proc.szExeFile);
            logf("  attempting to kill process %d '%s'\n", (int)procID, s);
            bool didKill = KillProcWithId(procID, true);
            logf("  KillProcWithId(%d) returned %d\n", (int)procID, (int)didKill);
            if (!didKill) {
                killedAllProcesses = false;
            }
        }
        proc.dwSize = sizeof(proc);
        ok = Process32Next(snap, &proc);
    }

    // Also target by module path (covers short-lived filter hosts).
    const TempStr modulePaths[] = {libsumatrapdf, libmupdfLegacy, filterDll, previewDll, exePath};
    for (TempStr mod : modulePaths) {
        if (file::Exists(mod)) {
            int n = KillProcessesWithModule(mod, true);
            if (n > 0) {
                logf("  KillProcessesWithModule('%s') killed=%d\n", mod, n);
            }
        }
    }
    return killedAllProcesses;
}

// Unregister PdfFilter/PdfPreview (so Windows Search / Explorer stop loading
// them) and kill processes still holding install-dir files. Must run before
// overwriting those DLLs — especially on elevated -run-install-now, which
// skips the GUI path's CheckInstallUninstallPossible().
// removedOut (optional): state to pass to RestoreShellExtensions if install fails.
void FreeInstallationFilesInUse(Str installDir, bool allUsers, ShellExtInstallState* removedOut) {
    logf("FreeInstallationFilesInUse('%s' allUsers=%d)\n", installDir, (int)allUsers);

    ShellExtInstallState removed{};
    removed.searchFilter = IsSearchFilterInstalled();
    PreviewHandlers ours = GetOurPreviewHandlers();
    removed.ourPreview = ours.preview;
    removed.ourThumbnails = ours.thumbnails;
    removed.allUsers = allUsers;
    if (installDir) {
        removed.installDir = str::Dup(installDir);
    }

    if (removed.searchFilter) {
        log(StrL("  unregistering search filter before file overwrite\n"));
        UninstallSearchFilter();
    }
    if (removed.ourPreview || removed.ourThumbnails) {
        log(StrL("  unregistering previewer before file overwrite\n"));
        UninstallPreviewDll();
    }

    if (installDir) {
        KillProcessesUsingInstallationDir(installDir);
    }
    TempStr existing = GetExistingInstallationDirTemp();
    if (existing && (len(installDir) == 0 || !str::EqI(existing, installDir))) {
        KillProcessesUsingInstallationDir(existing);
    }

    // Brief pause so terminated SearchFilterHost / dllhost release file handles.
    Sleep(250);

    if (removedOut) {
        str::Free(removedOut->installDir);
        *removedOut = removed;
        // ownership of installDir transferred to caller
        removed.installDir = {};
    } else {
        str::Free(removed.installDir);
    }
}

void RestoreShellExtensions(const ShellExtInstallState& state) {
    if (len(state.installDir) == 0) {
        log(StrL("RestoreShellExtensions: no installDir, skip\n"));
        return;
    }
    logf("RestoreShellExtensions: filter=%d preview=0x%x thumbnails=0x%x allUsers=%d dir='%s'\n",
         (int)state.searchFilter, state.ourPreview, state.ourThumbnails, (int)state.allUsers, state.installDir);
    if (state.searchFilter) {
        RegisterSearchFilter(state.allUsers, state.installDir);
    }
    if (state.ourPreview || state.ourThumbnails) {
        RegisterPreviewer(state.allUsers, state.installDir, {state.ourPreview, state.ourThumbnails});
    }
}

// return names of processes that are running part of the installation
// (i.e. have libsumatrapdf.dll, PdfFilter.dll, or PdfPreview.dll loaded)
void ProcessesUsingInstallation(StrVec& names) {
    log(StrL("ProcessesUsingInstallation()\n"));
    TempStr dir = GetExistingInstallationDirTemp();
    if (len(dir) == 0) {
        return;
    }
    TempStr libsumatrapdf = path::JoinTemp(dir, StrL("libsumatrapdf.dll"));
    TempStr libmupdfLegacy = path::JoinTemp(dir, StrL("libmupdf.dll")); // through 3.6
    TempStr filterDll = path::JoinTemp(dir, Str(kSearchFilterDllName));
    TempStr previewDll = path::JoinTemp(dir, Str(kPreviewDllName));
    TempStr exePath = path::JoinTemp(dir, Str(kExeName));

    AutoCloseHandle snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (INVALID_HANDLE_VALUE == snap) {
        return;
    }

    PROCESSENTRY32W proc{};
    proc.dwSize = sizeof(proc);
    BOOL ok = Process32First(snap, &proc);
    while (ok) {
        DWORD procID = proc.th32ProcessID;
        bool uses = IsProcessUsingFiles(procID, libsumatrapdf, libmupdfLegacy) ||
                    IsProcessUsingFiles(procID, filterDll, previewDll) || IsProcessUsingFiles(procID, exePath, {});
        if (uses) {
            // TODO: this kils ReadableProcName logic
            TempStr s = ToUtf8Temp(proc.szExeFile);
            TempStr name = fmt("%s (%d)", s, (int)procID);
            names.Append(name);
        }
        proc.dwSize = sizeof(proc);
        ok = Process32Next(snap, &proc);
    }
}

// clang-format on

// shows a changed message before a long operation blocks the message loop
void InstallerRepaintNow() {
    HwndRepaintNow(gHwndFrame);
}

static BridgeAnimation gInstallerBridge;

void ResetInstallerBridge() {
    gInstallerBridge.Reset();
}

void AnimStep() {
    if (gHwndFrame && gInstallerBridge.Due()) {
        InvalidateRect(gHwndFrame, nullptr, FALSE);
    }
}

static float MessagePx(int sizePt) {
    return (float)DpiGet() * (float)sizePt / 72.f;
}

static float DrawMessage(Graphics& g, Str msg, float y, float dx, Gdiplus::Color color) {
    WCHAR* s = CWStrTemp(msg);

    Font f(L"Segoe UI", MessagePx(13), FontStyleRegular, UnitPixel);
    Gdiplus::RectF maxbox(0, y, dx, 0);
    Gdiplus::RectF bbox;
    g.MeasureString(s, -1, &f, maxbox, &bbox);

    bbox.X += (dx - bbox.Width) / 2.f;
    StringFormat sft;
    sft.SetAlignment(StringAlignmentCenter);
    if (trans::IsCurrLangRtl()) {
        sft.SetFormatFlags(StringFormatFlagsDirectionRightToLeft);
    }

    if (kDrawMsgTextShadow) {
        bbox.X--;
        bbox.Y++;
        SolidBrush b(Gdiplus::Color(0xff, 0xff, 0xff));
        g.DrawString(s, -1, &f, bbox, &sft, &b);
        bbox.X++;
        bbox.Y--;
    }

    SolidBrush b(color);
    g.DrawString(s, -1, &f, bbox, &sft, &b);

    return bbox.Height;
}

static void DrawFrame2(Graphics& g, Rect r, bool skipMessage) {
    g.SetPageUnit(UnitPixel);
    Gdiplus::Color bg;
    bg.SetFromCOLORREF(kInstallerWinBgColor);
    g.Clear(bg);

    int dx = std::min(DpiScale(360), r.dx);
    int dy = dx * 4 / 9;
    int y = DpiScale(10);
    gInstallerBridge.Update(dx, false);
    auto& a = gInstallerBridge;
    if (a.pixels) {
        Bitmap bridge(a.width, a.height, a.width * 4, PixelFormat32bppPARGB, (BYTE*)a.pixels);
        g.DrawImage(&bridge, (r.dx - dx) / 2, y, dx, dy);
    }
    y += dy + DpiScale(4);
    Font version(L"Segoe UI", MessagePx(10), FontStyleRegular, UnitPixel);
    SolidBrush muted(Gdiplus::Color(90, 75, 65));
    StringFormat format;
    format.SetAlignment(StringAlignmentCenter);
    g.DrawString(L"v" CURR_VERSION_STR, -1, &version, Gdiplus::PointF(r.dx * 0.5f, (float)y), &format, &muted);

    if (skipMessage) {
        return;
    }

    float msgY = (float)(y + DpiScale(36));
    if (gMsg) {
        msgY += DrawMessage(g, gMsg, msgY, (float)r.dx, gMsgColor) + (float)DpiScale(5);
    }
    if (gMsgError) {
        DrawMessage(g, gMsgError, msgY, (float)r.dx, kColorMsgFailed);
    }
}

static void DrawFrame(HWND hwnd, HDC dc, PAINTSTRUCT* /*ps*/, bool skipMessage) {
    // TODO: cache bmp object?
    Graphics g(dc);
    Rect rc = HwndClientRect(hwnd);
    Bitmap bmp(rc.dx, rc.dy, &g);
    Graphics g2((Image*)&bmp);
    DrawFrame2(g2, rc, skipMessage);
    g.DrawImage(&bmp, 0, 0);
}

void OnPaintFrame(HWND hwnd, bool skipMessage, VirtRoot* virt) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    DrawFrame(hwnd, dc, &ps, skipMessage);
    if (virt) {
        // DrawFrame() has just painted the background for us, so the virtual
        // controls only draw themselves on top of it
        SetBkMode(dc, TRANSPARENT);
        GfxHdc gfx(dc);
        virt->Paint(&gfx, HwndClientRect(hwnd));
    }
    EndPaint(hwnd, &ps);
}

// WM_COMMAND handling shared by the installer and uninstaller windows: only Cancel, which exits
bool InstallerWmCommand(WPARAM wp, void (*onExit)()) {
    if (LOWORD(wp) != IDCANCEL) {
        return false;
    }
    onExit();
    return true;
}
