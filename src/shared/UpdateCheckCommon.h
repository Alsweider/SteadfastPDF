/* Copyright 2026 the SumatraPDF project authors (see AUTHORS file).
   License: GPLv3 */

// --- shared by UpdateCheckCommon.cpp and each app's UpdateCheck.cpp ---

struct UpdateInfo;
extern UpdateInfo* gPendingUpdate;
static const Str kExpectedDlHost = StrL("https://github.com/Alsweider/SteadfastPDF/releases/");
bool IsTrustedUpdateDlUrl(Str dlURL);
inline bool ParseSha256Digest(Str digest, Str* hexOut) {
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
TempStr NoLinkMarkupTemp(Str s);
void BuildUpdateURL(str::Builder& url, Str baseURL);

enum class UpdateCheckChoice : u8 {
    Skip = 0,
    Check = 1
};

struct UpdateCheckFacts {
    bool inProgress = false;
    bool forcePreReleaseOnly = false;
    bool userInitiated = false;
    bool hasInternet = false;
    bool canSavePrefs = false;
    bool checkForUpdates = false;
    bool firstStart = false;
    bool isPreRelease = false;
    int secsSinceLast = 0;
};

UpdateCheckChoice DecideUpdateCheck(const UpdateCheckFacts& f);
bool ShouldCheckForUpdate(UpdateCheck updateCheckType, bool inProgress);
bool ShouldOfferProgramUpdate(Str latestVer, Str myVer, bool isStoreBuild);

enum class UpdateInfoFetch : u8 {
    Ok = 0,
    TransportError,
    BadStatus,
    UnlistedUrl,
    EmptyBody,
};

UpdateInfoFetch ClassifyUpdateInfoFetch(Str url, int error, int httpStatus, int bodyLen, const Str* allowed,
                                        int nAllowed);

TempStr InstallerUpgradeArgsTemp(bool installed, bool preRelease, Str selfPath);
void DeleteFileAfterDelay(Str path, int sleepMs);

#if !OS_WIN
// implemented by ng: base/Win.h has them on Windows
bool IsProcess64();
bool IsArmBuild();
#endif

// ng on Linux: how this build was packaged, from usr/share/sumatrapdf/package.txt
// (written by cmd/helper/ng-linux-pkg.ts). None: a build from source
enum class LinuxPkgKind : u8 {
    None = 0,
    Deb,
    Rpm,
    Arch,
    AppImage,
    Tar,
    Aur,
};

// "Kind: deb\nKey: ubuntu24.04-x86_64\n" => Deb, key "ubuntu24.04-x86_64".
// None when the kind is unknown or the key isn't [a-z0-9._-]
LinuxPkgKind ParseLinuxPackageInfo(Str d, TempStr* keyOut);
// the update info's Package-<key> url and its Package-<key>-Sha256; false
// when it has no url for key
bool FindLinuxPackage(Str updateInfo, Str key, TempStr* urlOut, TempStr* sha256Out);
// AppImage, .deb, .rpm and Arch packages install the next version themselves
bool LinuxPkgInstallsItself(LinuxPkgKind kind);

// ng: why the update couldn't be installed, in words for the dialog that
// offers the website instead (ng's UpdateCheck.cpp). Also logged.
void UpdateErrorSet(Str msg);

#if OS_LINUX
// ng: UpdateSelf_linux.cpp
LinuxPkgKind LinuxSelfPackageKind(TempStr* keyOut);
bool LinuxCanInstallUpdate(LinuxPkgKind kind);
bool LinuxCanUpdateTar();
Str LinuxStageTar(Str data, Str tag);
bool LinuxArmTarUpdate(Str stage);
void LinuxFinishTarUpdate();
TempStr LinuxUpdateDownloadPathTemp(LinuxPkgKind kind, Str url);
bool LinuxReplaceAppImage(Str newPath);
int LinuxRunPackageInstall(LinuxPkgKind kind, Str pkgPath);
bool LinuxStartRelauncher(Str exePath);
TempStr LinuxRelaunchPathTemp(LinuxPkgKind kind);
void LinuxDeleteUpdateDownload(Str path);
#endif

#if OS_DARWIN
// ng: UpdateSelf_mac.mm
TempStr MacUpdateZipPathTemp();
bool MacCanUpdateSelf();
bool MacInstallUpdateZip(Str zipPath);
#endif

struct UpdateInfo {
    // the window that asked: orig keeps its frame, ng the window
    HWND hwndParent = nullptr;
    MainWindow* win = nullptr;
    Str latestVer;
    Str versionKey; // numeric ordering key for release comparison

    Str installer64;
    Str portable64;

    Str installer32;
    Str portable32;

    Str installerArm64;
    Str portableArm64;

    Str dlURL;
    Str dlSha256; // expected SHA-256 digest of dlURL, when supplied
    Str installerPath;
    bool portableCopy = false; // never change the selected target after the offer
    Str installerSha256; // SHA-256 of the extracted Windows updater executable
    Str builtOn; // optional "yyyy-mm-dd" from the update-check file
    // optional, where the browser gets this build when we can't install it (ng)
    Str downloadPage;
    // ng on Linux: how dlURL installs (LinuxPkgKind)
    LinuxPkgKind linuxPkgKind = LinuxPkgKind::None;

    UpdateInfo() = default;
    ~UpdateInfo() {
        str::Free(latestVer);
        str::Free(versionKey);
        str::Free(installer64);
        str::Free(portable64);
        str::Free(installer32);
        str::Free(portable32);
        str::Free(installerArm64);
        str::Free(portableArm64);
        str::Free(dlURL);
        str::Free(dlSha256);
        str::Free(installerPath);
        str::Free(installerSha256);
        str::Free(builtOn);
        str::Free(downloadPage);
    }
};

UpdateInfo* ParseUpdateInfo(Str d);
UpdateInfo* ParseGitHubReleaseInfo(Str d, Str expectedAssetName = {}, bool includePrereleases = true);

#if OS_WIN
struct Archive;
struct HttpProgress;
bool VerifyUpdateBytesSha256(Str data, Str expectedDigest);
Str ExtractWindowsUpdateExe(Archive& ar, bool classic);
bool DownloadWindowsReaderUpdate(UpdateInfo* updateInfo, const Func1<HttpProgress*>& cb);
bool StartWindowsReaderUpdate(UpdateInfo* updateInfo);
#endif
