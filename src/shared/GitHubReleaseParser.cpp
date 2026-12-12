/* Copyright 2026 the SteadfastPDF project authors.
   License: GPLv3 */

#include "base/Base.h"
#include "base/JsonParser.h"
#include "UpdateCheck.h"
#include "UpdateCheckCommon.h"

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

static void ConsiderGitHubRelease(const GitHubRelease& candidate, GitHubRelease& best, bool includePrereleases) {
    if ((candidate.prerelease && !includePrereleases) || candidate.draft || !static_cast<bool>(candidate.tagName) || !static_cast<bool>(candidate.htmlUrl) ||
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
                           ParseSha256Digest(candidate.digest, nullptr);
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

UpdateInfo* ParseGitHubReleaseInfo(Str data, Str expectedAssetName, bool includePrereleases) {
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
            ConsiderGitHubRelease(current, best, includePrereleases);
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
    ConsiderGitHubRelease(current, best, includePrereleases);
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
