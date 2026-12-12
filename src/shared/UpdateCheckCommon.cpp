/* Copyright 2026 the SteadfastPDF project authors.
   License: GPLv3 */

#include "base/Base.h"
#include "base/UITask.h"
#if OS_WIN
#include "base/Win.h"
#endif
#include "base/Http.h"
#include "base/File.h"
#include "base/Crypto.h"
#include "base/JsonParser.h"
#include "base/SquareTreeParser.h"
#include "gui/UIModels.h"
#include "Settings.h"
#include "AppTools.h"
#include "AppSettings.h"
#include "Version.h"
#include "SumatraConfig.h"
#include "SumatraPDF.h"
#include "Notifications.h"
#include "MainWindow.h"
#include "HomePage.h"
#include "Translations.h"
#include "UpdateCheck.h"
#include "UpdateCheckCommon.h"

// An update surfaced by the pre-release startup notification; owned here
// until the user chooses to download and install it.
UpdateInfo* gPendingUpdate = nullptr;

bool HasPendingPreReleaseUpdate() {
    return gPendingUpdate != nullptr;
}

void DeleteFileAfterDelay(Str path, int sleepMs) {
    if (sleepMs > 0) {
        SleepInMs(sleepMs);
    }
    // The launching executable may still be mapped when the first attempt runs.
    constexpr int kRetryDelayMs = 250;
    int attempts = OS_WIN && sleepMs > 0 ? 20 : 1;
    for (int attempt = 0; attempt < attempts; attempt++) {
        if (attempt > 0) {
            SleepInMs(kRetryDelayMs);
        }
        if (file::Delete(path)) {
            logf("Deleted '%s'\n", path);
            return;
        }
    }
    logf("Failed to delete '%s'\n", path);
}

#if OS_WIN
// Portable update: copy this process onto dstPath, relaunch it, and delete us.
void UpdateSelfTo(Str dstPath, int sleepMs) {
    ReportIf(len(dstPath) == 0);
    if (!file::Exists(dstPath)) {
        logf("UpdateSelfTo: failed because destination doesn't exist\n");
        return;
    }

    logf("UpdateSelfTo: '%s', sleep for %d ms\n", dstPath, sleepMs);
    // The launcher must exit before we overwrite it.
    SleepInMs(sleepMs);

    TempStr srcPath = GetSelfExePathTemp();
    bool ok = file::OverwriteAtomicRetry(dstPath, srcPath, 20, 250);
    if (!ok) {
        logf("UpdateSelfTo: failed to overwrite '%s' with '%s'\n", dstPath, srcPath);
        return;
    }
    logf("UpdateSelfTo: copied self to '%s'\n", dstPath);

    TempStr args = fmt(R"(-sleep-ms 500 -delete-file "%s")", srcPath);
    CreateProcessHelper(dstPath, args);
}
#else
void UpdateSelfTo(Str, int) {}
#endif

bool IsTrustedUpdateDlUrl(Str dlURL) {
    return str::StartsWith(dlURL, kExpectedDlHost);
}

void BuildUpdateURL(str::Builder& url, Str baseURL, UpdateCheck updateCheckType) {
    url.Reset(baseURL);
    AppendClientInfoQuery(url);
    url.Append(StrL("&withPromo"));
    if (UpdateCheck::UserInitiated == updateCheckType) {
        url.Append(StrL("&force"));
    }
}

// Legacy Sumatra update-information format, retained for compatibility.
UpdateInfo* ParseUpdateInfo(Str data) {
    if (len(data) == 0) {
        return nullptr;
    }
    Str prefix = (data.s[0] == '[') ? StrL("[SumatraPDF]") : StrL("SumatraPDF");
    if (!str::StartsWith(data, prefix)) {
        return nullptr;
    }

    SquareTreeNode* root = ParseSquareTree(data);
    if (!root) {
        return nullptr;
    }
    AutoDelete delRoot(root);

    SquareTreeNode* node = root->GetChild(StrL("SumatraPDF"));
    if (!node) {
        return nullptr;
    }
    Str latestVer = node->GetValue(StrL("Latest"));
    if (!IsValidProgramVersion(latestVer)) {
        return nullptr;
    }

    auto* result = new UpdateInfo();
    result->latestVer = str::Dup(latestVer);
    Str onDate = node->GetValue(StrL("BuiltOn"));
    if (onDate) {
        result->builtOn = str::Dup(onDate);
    }
    result->installer64 = str::Dup(node->GetValue(StrL("Installer64")));
    result->installerArm64 = str::Dup(node->GetValue(StrL("InstallerArm64")));
    result->installer32 = str::Dup(node->GetValue(StrL("Installer32")));
    result->portable64 = str::Dup(node->GetValue(StrL("PortableExe64")));
    result->portableArm64 = str::Dup(node->GetValue(StrL("PortableExeArm64")));
    result->portable32 = str::Dup(node->GetValue(StrL("PortableExe32")));
    result->downloadPage = str::Dup(node->GetValue(StrL("DownloadPage")));

#if OS_DARWIN
    Str arch = IsArmBuild() ? StrL("Arm64") : StrL("X64");
    result->dlURL = str::Dup(node->GetValue(fmt("Zip%s", arch)));
    result->dlSha256 = str::Dup(node->GetValue(fmt("Zip%sSha256", arch)));
    Str dmg = node->GetValue(fmt("Dmg%s", arch));
    if (len(dmg) > 0) {
        str::ReplaceWithCopy(&result->downloadPage, dmg);
    }
#else
    Str dlURL;
    bool isDll = IsDllBuild();
    if (IsArmBuild()) {
        dlURL = isDll ? result->installerArm64 : result->portableArm64;
    } else if (IsProcess64()) {
        dlURL = isDll ? result->installer64 : result->portable64;
    } else {
        dlURL = isDll ? result->installer32 : result->portable32;
    }
    result->dlURL = str::Dup(dlURL);
#endif
    return result;
}

// Gathers the facts DecideUpdateCheck needs from settings and permissions.
bool ShouldCheckForUpdate(UpdateCheck updateCheckType, bool inProgress) {
    UpdateCheckFacts f;
    f.inProgress = inProgress;
#ifdef FORCE_AUTO_UPDATE
    f.forcePreReleaseOnly = true;
#endif
    f.userInitiated = updateCheckType == UpdateCheck::UserInitiated;
    f.hasInternet = HasPermission(Perm::InternetAccess);
    f.canSavePrefs = HasPermission(Perm::SavePreferences);
    f.checkForUpdates = gSettings->checkForUpdates;
    FILETIME never{};
    f.firstStart = FileTimeEq(gSettings->timeOfLastUpdateCheck, never);
    f.isPreRelease = gIsPreReleaseBuild;
    FILETIME currentTimeFt;
    GetSystemTimeAsFileTime(&currentTimeFt);
    f.secsSinceLast = FileTimeDiffInSecs(currentTimeFt, gSettings->timeOfLastUpdateCheck);
    return DecideUpdateCheck(f) == UpdateCheckChoice::Check;
}
