/* Copyright 2026 the SteadfastPDF project authors.
   License: GPLv3 */

#include "base/Base.h"
#include "base/UITask.h"
#if OS_WIN
#include "base/Win.h"
#include "base/Archive.h"
#include "base/ScopedWin.h"
#include "base/CmdLineArgs.h"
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
#if OS_WIN
#include "Flags.h"
#include "Installer.h"
#include "InstallerUtil.h"
#include "UpdateTemp.h"
#endif

#if OS_WIN
bool VerifyUpdateBytesSha256(Str data, Str expectedDigest) {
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
// Only the exact published layout is accepted (five Classic files or one NG file). Extract only
// the executable, whose embedded archive supplies the other installed files.
// No entry name is ever interpreted as a filesystem path.
Str ExtractWindowsUpdateExe(Archive& ar, bool classic) {
    if (ar.format != Archive::Format::Zip || ar.isEncrypted) {
        return {};
    }
    const Str names[] = {StrL("SteadfastPDF/SteadfastPDF.exe"), StrL("SteadfastPDF/libsumatrapdf.dll"),
                         StrL("SteadfastPDF/PdfFilter.dll"), StrL("SteadfastPDF/PdfPreview.dll"),
                         StrL("SteadfastPDF/sumatrapdf-tool.exe")};
    int expectedCount = classic ? dimofi(names) : 1;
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
        while (j < expectedCount && !str::Eq(normalized, names[j])) {
            j++;
        }
        constexpr int kMaxMember = 128 * 1024 * 1024;
        if (j == expectedCount || seen[j] || fi->fileSizeUncompressed <= 0 ||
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
    for (int i = 0; i < expectedCount; i++) {
        if (!seen[i]) {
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

// Keep the verified executable open without sharing writes or deletion until
// Windows has created the helper process. The helper revalidates the target.
bool StartWindowsReaderUpdate(UpdateInfo* info) {
    if (!info || !HasPermission(Perm::InternetAccess) || !file::Exists(info->installerPath)) {
        return false;
    }
    TempStr dir = GetInstalledUpdateDirTemp();
    if (info->portableCopy ? !CanUpdatePortableCopy() : len(dir) == 0) {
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
        !IsMatchingWindowsUpdateExe(info->installerPath, info->latestVer)) {
        return false;
    }
    if (info->portableCopy) {
        TempStr args = fmt("-upgrade-portable-copy %s -upgrade-installed-from-reader %s",
                           QuoteCmdLineArgTemp(GetSelfExePathTemp()), QuoteCmdLineArgTemp(info->installerSha256));
        return CreateProcessHelper(info->installerPath, args);
    }
    TempStr cmd = fmt("-upgrade-installed -upgrade-installed-from-reader %s -install-dir %s",
                       QuoteCmdLineArgTemp(info->installerSha256), QuoteCmdLineArgTemp(dir));
    return CreateProcessHelper(info->installerPath, cmd);
}

bool DownloadWindowsReaderUpdate(UpdateInfo* updateInfo, const Func1<HttpProgress*>& cb) {
    if (!updateInfo || !HasPermission(Perm::InternetAccess) || !IsTrustedUpdateDlUrl(updateInfo->dlURL)) {
        return false;
    }
#ifdef SUMATRA_NG
    constexpr bool classic = false;
#else
    constexpr bool classic = true;
#endif
    // Reuse the existing cleanup for old, inactive update temporary files.
    DeleteStaleUpdateTemps(GetTempDirTemp(), {}, 24 * 60 * 60);

    constexpr i64 kMaxUpdateDownloadSize = 256LL * 1024 * 1024;
    // GetTempFilePathTemp reserves a unique file. Download there rather than
    // naming the ZIP .exe, and verify the bytes before opening the archive.
    TempStr stub = GetTempFilePathTemp(StrL("sum"));
    TempStr updatePath = len(stub) > 0 ? str::JoinTemp(stub, StrL(".exe")) : Str{};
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
            Str exe = ExtractWindowsUpdateExe(ar, classic);
            if (exe && WriteNewUpdateExe(updatePath, exe)) {
                if (IsMatchingWindowsUpdateExe(updatePath, updateInfo->latestVer)) {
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
        logf("DownloadWindowsReaderUpdate: package verification or extraction failed\n");
        return false;
    }
    return true;
}

#endif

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

// GitHub's release API needs no client-identifying query parameters.
void BuildUpdateURL(str::Builder& url, Str baseURL) {
    url.Reset(baseURL);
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
