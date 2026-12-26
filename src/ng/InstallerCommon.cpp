/* Copyright 2022 the SumatraPDF project authors (see AUTHORS file).
   License: GPLv3 */

// code used in both Installer.cpp and Uninstaller.cpp
// The GPUI installer and uninstaller share the bridge view in Installer.cpp.

#include "base/Base.h"
#include "base/File.h"

#if OS_WIN

#include "base/ScopedWin.h"
#include "base/Win.h"
#include "base/Timer.h"

#include "Translations.h"

#include "Settings.h"
#include "SumatraConfig.h"
#include "Flags.h"
#include "Version.h"
#include "AppTools.h"

#include "Installer.h"
#include "InstallerUtil.h"

#include "SumatraLog.h"

#include <tlhelp32.h>

Color kColorMsgWelcome = MkRgb(51, 65, 77);
Color kColorMsgOk = MkRgb(42, 87, 67);
Color kColorMsgInstallation = MkRgb(51, 65, 77);
Color kColorMsgFailed = MkRgb(155, 54, 41);

Str gMsg;
Color gMsgColor = kColorMsgWelcome;

void SetMsg(Str msg, Color color) {
    str::ReplaceWithCopy(&gMsg, msg);
    gMsgColor = color;
}

// ng installs no search filter or previewer
void GetPrevInstallShellExt(PreviousInstallationInfo*) {}

TempStr GetShortcutPathTemp(int csidl) {
    TempStr dir = GetSpecialFolderTemp(csidl, false);
    if (len(dir) == 0) {
        return {};
    }
    TempStr lnkName = str::JoinTemp(StrL(kAppName), StrL(".lnk"));
    return path::JoinTemp(dir, lnkName);
}

// Kill processes that have our installed exe loaded.
// returns false if there are processes and we failed to kill them
bool KillProcessesUsingInstallationDir(Str dir) {
    logf("KillProcessesUsingInstallationDir('%s')\n", dir);
    if (len(dir) == 0) {
        return true;
    }
    TempStr exePath = path::JoinTemp(dir, Str(kExeName));

    AutoCloseHandle snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (INVALID_HANDLE_VALUE == snap) {
        return false;
    }

    bool killedAllProcesses = true;
    PROCESSENTRY32W proc{};
    proc.dwSize = sizeof(proc);
    BOOL ok = Process32FirstW(snap, &proc);
    while (ok) {
        DWORD procID = proc.th32ProcessID;
        if (IsProcessUsingFiles(procID, exePath, {})) {
            TempStr s = ToUtf8Temp(proc.szExeFile);
            logf("  attempting to kill process %d '%s'\n", (int)procID, s);
            bool didKill = KillProcWithId(procID, true);
            logf("  KillProcWithId(%d) returned %d\n", (int)procID, (int)didKill);
            if (!didKill) {
                killedAllProcesses = false;
            }
        }
        proc.dwSize = sizeof(proc);
        ok = Process32NextW(snap, &proc);
    }

    if (file::Exists(exePath)) {
        int n = KillProcessesWithModule(exePath, true);
        if (n > 0) {
            logf("  KillProcessesWithModule('%s') killed=%d\n", exePath, n);
        }
    }
    return killedAllProcesses;
}

// return names of processes that are running part of the installation
void ProcessesUsingInstallation(StrVec& names) {
    log(StrL("ProcessesUsingInstallation()\n"));
    TempStr dir = GetExistingInstallationDirTemp();
    if (len(dir) == 0) {
        return;
    }
    TempStr exePath = path::JoinTemp(dir, Str(kExeName));

    AutoCloseHandle snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (INVALID_HANDLE_VALUE == snap) {
        return;
    }

    PROCESSENTRY32W proc{};
    proc.dwSize = sizeof(proc);
    BOOL ok = Process32FirstW(snap, &proc);
    while (ok) {
        DWORD procID = proc.th32ProcessID;
        if (IsProcessUsingFiles(procID, exePath, {})) {
            TempStr s = ToUtf8Temp(proc.szExeFile);
            TempStr name = fmt("%s (%d)", s, (int)procID);
            names.Append(name);
        }
        proc.dwSize = sizeof(proc);
        ok = Process32NextW(snap, &proc);
    }
}

// ng repaints on its next frame
void InstallerRepaintNow() {}

#endif // OS_WIN
