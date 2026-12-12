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

bool ParseSha256Digest(Str digest, Str* hexOut) {
    Str prefix = StrL("sha256:");
    if (str::StartsWith(digest, prefix)) {
        digest = Str(digest.s + len(prefix), len(digest) - len(prefix));
    }
    if (len(digest) != 64) {
        return false;
    }
    for (int i = 0; i < len(digest); i++) {
        if (str::HexDigitVal(digest.s[i]) < 0) {
            return false;
        }
    }
    if (hexOut) {
        *hexOut = digest;
    }
    return true;
}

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

static bool ParseUnsignedPart(Str s, int& off, unsigned int& value) {
    if (off >= len(s) || !str::IsDigit(s.s[off])) {
        return false;
    }
    // Match the canonical version format produced by steadfast-version.ts.
    if (s.s[off] == '0' && off + 1 < len(s) && str::IsDigit(s.s[off + 1])) {
        return false;
    }
    constexpr unsigned int kMaxVersionComponent = 65535;
    unsigned int n = 0;
    while (off < len(s) && str::IsDigit(s.s[off])) {
        unsigned int digit = (unsigned int)(s.s[off] - '0');
        if (n > (kMaxVersionComponent - digit) / 10) {
            return false;
        }
        n = n * 10 + digit;
        off++;
    }
    value = n;
    return true;
}

// Convert supported GitHub tags to the numeric version syntax used by
// CompareProgramVersion(). Stable releases sort after prereleases of the
// same major.minor.patch version.
static TempStr ParseReleaseTagVersionKey(Str tag, bool* isPrereleaseOut = nullptr) {
    if (len(tag) < 2 || tag.s[0] != 'v') {
        return {};
    }

    int off = 1;
    unsigned int major = 0, minor = 0, patch = 0, alpha = 0;
    if (!ParseUnsignedPart(tag, off, major) || off >= len(tag) || tag.s[off++] != '.' ||
        !ParseUnsignedPart(tag, off, minor) || off >= len(tag) || tag.s[off++] != '.' ||
        !ParseUnsignedPart(tag, off, patch)) {
        return {};
    }

    if (off == len(tag)) {
        if (isPrereleaseOut) {
            *isPrereleaseOut = false;
        }
        return fmt("%u.%u.%u.1.0", major, minor, patch);
    }

    Str suffix(tag.s + off, len(tag) - off);
    if (!str::StartsWith(suffix, StrL("-alpha."))) {
        return {};
    }
    off += (int)len(StrL("-alpha."));
    if (!ParseUnsignedPart(tag, off, alpha) || alpha == 0 || off != len(tag)) {
        return {};
    }
    if (isPrereleaseOut) {
        *isPrereleaseOut = true;
    }
    return fmt("%u.%u.%u.0.%u", major, minor, patch, alpha);
}

struct GitHubRelease {
    int releaseIndex = -1;
    int assetIndex = -1;
    bool draft = false;
    bool prerelease = false;
    Str tagName;
    Str htmlUrl;
    Str assetUrl;
    Str digest;
    Str versionKey;
    Str assetName;
    Str assetUrlCurrent;
    Str assetDigestCurrent;
};

static void ClearGitHubRelease(GitHubRelease& release) {
    str::Free(release.tagName);
    str::Free(release.htmlUrl);
    str::Free(release.assetUrl);
    str::Free(release.digest);
    str::Free(release.versionKey);
    str::Free(release.assetName);
    str::Free(release.assetUrlCurrent);
    str::Free(release.assetDigestCurrent);
    release = {};
}

static void FinalizeGitHubAsset(GitHubRelease& release, Str expectedAssetName) {
    if (len(expectedAssetName) > 0 && str::Eq(release.assetName, expectedAssetName)) {
        str::Free(release.assetUrl);
        str::Free(release.digest);
        release.assetUrl = str::Dup(release.assetUrlCurrent);
        release.digest = str::Dup(release.assetDigestCurrent);
    }
    str::Free(release.assetName);
    release.assetName = {};
    str::Free(release.assetUrlCurrent);
    release.assetUrlCurrent = {};
    str::Free(release.assetDigestCurrent);
    release.assetDigestCurrent = {};
    release.assetIndex = -1;
}

static bool IsJsonKey(StrNode* segment, Str key) {
    return str::Eq(json::PathSegKey(segment), key);
}

static void ConsiderGitHubRelease(const GitHubRelease& candidate, GitHubRelease& best) {
    if (candidate.draft || !static_cast<bool>(candidate.tagName) || !static_cast<bool>(candidate.htmlUrl) ||
        !str::StartsWith(candidate.htmlUrl, StrL("https://github.com/Alsweider/SteadfastPDF/releases/tag/"))) {
        return;
    }

    bool tagIsPrerelease = false;
    TempStr key = ParseReleaseTagVersionKey(candidate.tagName, &tagIsPrerelease);
    if (!static_cast<bool>(key) || candidate.prerelease != tagIsPrerelease) {
        return;
    }
    bool hasTrustedAsset = str::StartsWith(candidate.assetUrl,
                                           StrL("https://github.com/Alsweider/SteadfastPDF/releases/download/")) &&
                           str::StartsWith(candidate.digest, StrL("sha256:")) &&
                           len(candidate.digest) == (int)len(StrL("sha256:")) + 64;
    if (best.versionKey && CompareProgramVersion(key, best.versionKey) <= 0) {
        return;
    }

    ClearGitHubRelease(best);
    best.tagName = str::Dup(candidate.tagName);
    best.htmlUrl = str::Dup(candidate.htmlUrl);
    if (hasTrustedAsset) {
        best.assetUrl = str::Dup(candidate.assetUrl);
        best.digest = str::Dup(candidate.digest);
    }
    best.versionKey = str::Dup(key);
}

UpdateInfo* ParseGitHubReleaseInfo(Str data, Str expectedAssetName) {
    if (len(data) == 0) {
        return nullptr;
    }

    json::Reader reader(data);
    GitHubRelease current;
    GitHubRelease best;

    for (json::Value& value : reader) {
        StrNode* releaseSegment = json::PathNth(value.path, 0);
        int releaseIndex = json::PathSegIndex(releaseSegment);
        if (releaseIndex < 0) {
            continue;
        }

        if (current.releaseIndex != releaseIndex) {
            FinalizeGitHubAsset(current, expectedAssetName);
            ConsiderGitHubRelease(current, best);
            ClearGitHubRelease(current);
            current.releaseIndex = releaseIndex;
        }

        StrNode* field = json::PathNth(value.path, 1);
        if (IsJsonKey(field, StrL("tag_name")) && value.type == json::Type::String) {
            str::Free(current.tagName);
            current.tagName = str::Dup(value.value);
        } else if (IsJsonKey(field, StrL("html_url")) && value.type == json::Type::String) {
            str::Free(current.htmlUrl);
            current.htmlUrl = str::Dup(value.value);
        } else if (IsJsonKey(field, StrL("draft")) && value.type == json::Type::Bool) {
            current.draft = str::Eq(value.value, StrL("true"));
        } else if (IsJsonKey(field, StrL("prerelease")) && value.type == json::Type::Bool) {
            current.prerelease = str::Eq(value.value, StrL("true"));
        }

        StrNode* assetArray = json::PathNth(value.path, 2);
        StrNode* assetField = json::PathNth(value.path, 3);
        if (!IsJsonKey(field, StrL("assets")) || json::PathSegIndex(assetArray) < 0) {
            continue;
        }

        int assetIndex = json::PathSegIndex(assetArray);
        if (current.assetIndex != assetIndex) {
            FinalizeGitHubAsset(current, expectedAssetName);
            current.assetIndex = assetIndex;
        }
        if (IsJsonKey(assetField, StrL("name")) && value.type == json::Type::String) {
            str::Free(current.assetName);
            current.assetName = str::Dup(value.value);
        } else if (IsJsonKey(assetField, StrL("browser_download_url")) && value.type == json::Type::String) {
            str::Free(current.assetUrlCurrent);
            current.assetUrlCurrent = str::Dup(value.value);
        } else if (IsJsonKey(assetField, StrL("digest")) && value.type == json::Type::String) {
            str::Free(current.assetDigestCurrent);
            current.assetDigestCurrent = str::Dup(value.value);
        }
    }

    if (!reader.Ok()) {
        ClearGitHubRelease(current);
        ClearGitHubRelease(best);
        return nullptr;
    }
    FinalizeGitHubAsset(current, expectedAssetName);
    ConsiderGitHubRelease(current, best);
    ClearGitHubRelease(current);

    if (!static_cast<bool>(best.versionKey)) {
        ClearGitHubRelease(best);
        return nullptr;
    }

    auto* result = new UpdateInfo();
    result->latestVer = str::Dup(best.tagName);
    result->versionKey = str::Dup(best.versionKey);
    result->dlURL = static_cast<bool>(best.assetUrl) ? str::Dup(best.assetUrl) : Str{};
    result->dlSha256 = static_cast<bool>(best.digest) ? str::Dup(best.digest) : Str{};
    result->downloadPage = str::Dup(best.htmlUrl);
    ClearGitHubRelease(best);
    return result;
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
