/* Copyright 2022 the SumatraPDF project authors (see AUTHORS file).
   License: GPLv3 */

#include "base/Base.h"
#include "base/File.h"
#include "base/ScopedWin.h"
#include "base/Crypto.h"
#include "base/Win.h"
#include "base/CmdLineArgs.h"
#include "base/Timer.h"

#include "gui/Dpi.h"
#include "gui/UIModels.h"

#include "Translations.h"
#include "Settings.h"
#include "AppSettings.h"
#include "SumatraConfig.h"
#include "Flags.h"
#include "Version.h"
#include "AppTools.h"
#include "SumatraPDF.h"
#include "UpdateTemp.h"
#include "Installer.h"
#include "InstallerUtil.h"
#include "EmbeddedResources.h"

#include "SumatraLog.h"

#include "UpgradeThumbnailPolicy.h"

// The parts of the installer and uninstaller that orig and ng have in common:
// finding and checking the installation directory, shortcuts, and PATH management,
// killing processes that hold our files, relaunching the uninstaller from the
// temp directory. Each app draws its own installer window.

Str gFirstError;

// case-insensitive check whether dir is a ';'-delimited component of path.
// substring matching would wrongly match a longer sibling entry (e.g.
// "...\SumatraPDFViewer" contains "...\SumatraPDF"), so compare whole entries.
// case-insensitive check whether dir is a ';'-delimited component of a PATH-like string
bool IsDirInPath(Str path, Str dir) {
    StrVec parts;
    Split(&parts, path, StrL(";"));
    for (Str part : parts) {
        if (str::EqI(part, dir)) {
            return true;
        }
    }
    return false;
}

// write value as REG_EXPAND_SZ (PATH may contain %vars%) under root\keyName:valueName
bool WriteRegExpandSz(HKEY root, Str keyName, Str valueName, Str value) {
    WCHAR* keyNameW = CWStrTemp(keyName);
    WCHAR* valueNameW = CWStrTemp(valueName);
    int cch;
    WCHAR* valueW = CWStrTemp(value, cch);
    DWORD cbData = (DWORD)(cch + 1) * sizeof(WCHAR);
    HKEY hKey;
    LONG res = RegOpenKeyExW(root, keyNameW, 0, KEY_SET_VALUE, &hKey);
    if (res != ERROR_SUCCESS) {
        logf("WriteRegExpandSz: RegOpenKeyExW('%s') failed with %d\n", keyName, (int)res);
        return false;
    }
    res = RegSetValueExW(hKey, valueNameW, 0, REG_EXPAND_SZ, (const BYTE*)valueW, cbData);
    RegCloseKey(hKey);
    if (res != ERROR_SUCCESS) {
        logf("WriteRegExpandSz: RegSetValueExW failed with %d\n", (int)res);
        return false;
    }
    return true;
}

PreviousInstallationInfo::~PreviousInstallationInfo() {
    str::Free(installationDir);
}

// This is in HKLM. Note that on 64bit windows, if installing 32bit app
// the installer has to be 32bit as well, so that it goes into proper
// place in registry (under Software\Wow6432Node\Microsoft\Windows\...
TempStr GetRegPathUninstTemp(Str appName) {
    return str::JoinTemp(StrL("Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\"), appName);
}

void NotifyFailed(Str msg) {
    if (len(gFirstError) == 0) {
        gFirstError = str::Dup(msg);
    }
    logf("NotifyFailed: %s\n", msg);
}

static Str gCachedExistingInstallationDir;

// the result is borrowed (perm-arena cache): callers must dup to persist it
TempStr GetExistingInstallationDirTemp() {
    if (gCachedExistingInstallationDir) {
        // no logging if returning cached
        return gCachedExistingInstallationDir;
    }
    log(StrL("GetExistingInstallationDir()\n"));
    TempStr regPathUninst = GetRegPathUninstTemp(StrL(kAppName));
    TempStr dir = LoggedReadRegStr2Temp(regPathUninst, StrL("InstallLocation"));
    if (len(dir) == 0) {
        return {};
    }
    if (str::EndsWithI(dir, StrL(".exe"))) {
        dir = path::GetDirTemp(dir);
    }
    if (len(dir) > 0 && dir::Exists(dir)) {
        gCachedExistingInstallationDir = str::Dup(GetPermArena(), dir);
        return gCachedExistingInstallationDir;
    }
    return {};
}

bool IsOurExeInstalled() {
    TempStr installedDir = GetExistingInstallationDirTemp();
    if (len(installedDir) == 0) {
        return false;
    }
    TempStr exeDir = GetSelfExeDirTemp();
    return str::EqI(installedDir, exeDir);
}

static bool HasRegisteredInstall(HKEY root, Str key) {
    TempStr location = ReadRegStrTemp(root, key, StrL("InstallLocation"));
    if (len(location) == 0) {
        return false;
    }
    if (!str::EndsWithI(location, StrL(".exe"))) {
        location = path::JoinTemp(location, Str(kExeName));
    }
    return file::Exists(location);
}


struct InstallIdentity {
    u16 edition = 0;
    u16 version[4] = {};
};

static bool ReadInstallIdentity(HMODULE module, InstallIdentity& identity) {
    LoadedDataResource data;
    if (!LockDataResource(241, &data, module) || data.dataSize != 14) {
        return false;
    }
    u16 words[7];
    memcpy(words, data.data, sizeof(words));
    if (words[0] != 0x5354 || words[1] != 1 || (words[2] != 1 && words[2] != 2)) {
        return false;
    }
    identity.edition = words[2];
    memcpy(identity.version, words + 3, sizeof(identity.version));
    return true;
}

static bool IsX64InstallImage(Str exe) {
    HANDLE h = CreateFileW(CWStrTemp(exe), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return false;
    }
    defer {
        CloseHandle(h);
    };
    IMAGE_DOS_HEADER dos = {};
    DWORD read = 0;
    if (!ReadFile(h, &dos, sizeof(dos), &read, nullptr) || read != sizeof(dos) ||
        dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < (LONG)sizeof(dos)) {
        return false;
    }
    LARGE_INTEGER ntOffset = {};
    ntOffset.QuadPart = dos.e_lfanew;
    DWORD signature = 0;
    IMAGE_FILE_HEADER header = {};
    return SetFilePointerEx(h, ntOffset, nullptr, FILE_BEGIN) &&
           ReadFile(h, &signature, sizeof(signature), &read, nullptr) && read == sizeof(signature) &&
           signature == IMAGE_NT_SIGNATURE && ReadFile(h, &header, sizeof(header), &read, nullptr) &&
           read == sizeof(header) && header.Machine == IMAGE_FILE_MACHINE_AMD64;
}


static InstallIdentity ReadInstalledIdentity(Str exe) {
    if (!IsX64InstallImage(exe)) {
        return {};
    }
    InstallIdentity identity;
    HMODULE module = LoadLibraryExW(CWStrTemp(exe), nullptr,
                                    LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!module) {
        return identity;
    }
    bool hasMarker = FindResourceW(module, MAKEINTRESOURCEW(241), RT_RCDATA) != nullptr;
    if (hasMarker) {
        ReadInstallIdentity(module, identity);
    }
    FreeLibrary(module);
    if (hasMarker) {
        return identity;
    }

    // Only the original Windows x64 v0.2.0 files qualify for this legacy fallback.
    // The uninstall registry key and "SteadfastPDF.exe" name are shared by both editions.
    i64 size = file::GetSize(exe);
    if (size <= 0 || size > 64 * 1024 * 1024) {
        return identity;
    }
    Str bytes = file::ReadFile(exe);
    defer {
        str::Free(bytes);
    };
    if (len(bytes) != size) {
        return identity;
    }
    u8 digest[32];
    CalcSHA2Digest(bytes, digest);
    TempStr hex = str::MemToHexTemp(Str((char*)digest, sizeof(digest)));
    if (str::EqI(hex, StrL("760a4653a9f3b9dab66452df9dffc9ac14be89f25ba9fcc5e0795f3b907fa0ba"))) {
        identity = {1, {0, 2, 0, 65535}};
    } else if (str::EqI(hex, StrL("cdd8888bbe059d5845ab5a65f98903e1760e04717e6d190705070e3cda5a9e5b"))) {
        identity = {2, {0, 2, 0, 65535}};
    }
    return identity;
}

static bool IsNewerMatchingInstall(const InstallIdentity& candidate, const InstallIdentity& installed) {
    if (candidate.edition == 0 || candidate.edition != installed.edition) {
        return false;
    }
    // The release resource uses 65535 for stable builds and the sequence number for alphas.
    for (int i = 0; i < dimofi(candidate.version); i++) {
        if (candidate.version[i] != installed.version[i]) {
            return candidate.version[i] > installed.version[i];
        }
    }
    return false;
}

// A dual registration is ambiguous. Never select one of two installations
// on behalf of the reader, or use an unregistered Program Files directory.
static TempStr UniqueUpgradeInstallDirTemp(bool* machineScope) {
    if (!IsProcess64() || IsArmBuild() || gPluginMode || gIsStoreBuild || !CanAccessDisk() ||
        !HasPermission(Perm::RegistryAccess)) {
        return {};
    }
    TempStr key = GetRegPathUninstTemp(StrL(kAppName));
    TempStr machine = ReadRegStrTemp(HKEY_LOCAL_MACHINE, key, StrL("InstallLocation"));
    TempStr user = ReadRegStrTemp(HKEY_CURRENT_USER, key, StrL("InstallLocation"));
    // The existing installer cannot safely distinguish two registry entries.
    if ((len(machine) == 0) == (len(user) == 0)) {
        return {};
    }
    TempStr dir = len(machine) > 0 ? machine : user;
    if (!path::IsAbsolute(dir)) {
        return {};
    }
    if (str::EndsWithI(dir, StrL(".exe"))) {
        if (!str::EqI(path::GetBaseNameTemp(dir), Str(kExeName))) {
            return {};
        }
        dir = path::GetDirTemp(dir);
    }
    if (!dir::Exists(dir) || !file::Exists(path::JoinTemp(dir, Str(kExeName)))) {
        return {};
    }
    if (machineScope) {
        *machineScope = len(machine) > 0;
    }
    return dir;
}

TempStr GetPortableUpgradeDirTemp(bool* machineScope) {
    bool machine = false;
    TempStr dir = UniqueUpgradeInstallDirTemp(&machine);
    if (len(dir) == 0 || !IsRunningInPortableMode()) {
        return {};
    }
    InstallIdentity candidate;
    if (len(dir) == 0 || path::IsSame(dir, GetSelfExeDirTemp()) ||
        !ReadInstallIdentity(GetModuleHandleW(nullptr), candidate) || candidate.version[3] != 65535 ||
        !IsNewerMatchingInstall(candidate, ReadInstalledIdentity(path::JoinTemp(dir, Str(kExeName))))) {
        return {};
    }
    if (machineScope) {
        *machineScope = machine;
    }
    return dir;
}

static constexpr u16 RunningUpdateEdition() {
#ifdef SUMATRA_NG
    return 2;
#else
    return 1;
#endif
}

// The distributed Windows ZIPs are unsigned. Do not silently downgrade any
// signed installation (including downstream builds) to a digest-only update.
// Inspect the PE's certificate table locally; no certificate network lookups.
static bool IsUnsignedX64UpdateImage(Str exe) {
    AutoCloseHandle h = CreateFileW(CWStrTemp(exe), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return false;
    }
    IMAGE_DOS_HEADER dos{};
    DWORD got = 0;
    if (!ReadFile(h, &dos, sizeof(dos), &got, nullptr) || got != sizeof(dos) ||
        dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < (LONG)sizeof(dos)) {
        return false;
    }
    LARGE_INTEGER nt{};
    nt.QuadPart = dos.e_lfanew;
    DWORD signature = 0;
    IMAGE_FILE_HEADER header{};
    IMAGE_OPTIONAL_HEADER64 opt{};
    if (!SetFilePointerEx(h, nt, nullptr, FILE_BEGIN) ||
        !ReadFile(h, &signature, sizeof(signature), &got, nullptr) || got != sizeof(signature) ||
        signature != IMAGE_NT_SIGNATURE || !ReadFile(h, &header, sizeof(header), &got, nullptr) ||
        got != sizeof(header) || header.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        header.SizeOfOptionalHeader < sizeof(opt) || !ReadFile(h, &opt, sizeof(opt), &got, nullptr) ||
        got != sizeof(opt) || opt.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
        opt.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_SECURITY) {
        return false;
    }
    auto& cert = opt.DataDirectory[IMAGE_DIRECTORY_ENTRY_SECURITY];
    return cert.VirtualAddress == 0 && cert.Size == 0;
}

// Only the registered, currently running edition with the default profile
// is eligible. Do not auto-relaunch an elevated reader or a store build.
TempStr GetInstalledUpdateDirTemp() {
    if (gForTesting || !CanAccessDisk() || !HasPermission(Perm::RegistryAccess) ||
        !HasPermission(Perm::SavePreferences) || IsRunningInPortableMode() || IsProcessRunningElevated()) {
        return {};
    }
    bool machine = false;
    TempStr dir = UniqueUpgradeInstallDirTemp(&machine);
    InstallIdentity installed;
    TempStr profileBase = GetSpecialFolderTemp(CSIDL_LOCAL_APPDATA, false);
    if (len(dir) == 0 || len(profileBase) == 0 || (!machine && IsPathUnderProgramFiles(dir)) ||
        !path::IsSame(GetAppDataDirTemp(), path::JoinTemp(profileBase, StrL(kAppName))) ||
        !path::IsSame(path::JoinTemp(dir, Str(kExeName)), GetSelfExePathTemp()) ||
        !ReadInstallIdentity(GetModuleHandleW(nullptr), installed) || installed.edition != RunningUpdateEdition() ||
        !IsUnsignedX64UpdateImage(GetSelfExePathTemp())) {
        return {};
    }
    return dir;
}

bool IsMatchingWindowsUpdateExe(Str exe, Str releaseTag) {
    InstallIdentity current;
    InstallIdentity candidate = ReadInstalledIdentity(exe);
    if (!ReadInstallIdentity(GetModuleHandleW(nullptr), current) || current.edition != RunningUpdateEdition() ||
        candidate.version[3] != 65535 || !IsNewerMatchingInstall(candidate, current)) {
        return false;
    }
    // GitHub tag and embedded resource must agree, not merely be newer.
    TempStr tag = fmt("v%u.%u.%u", (u32)candidate.version[0], (u32)candidate.version[1], (u32)candidate.version[2]);
    return str::Eq(tag, releaseTag) || str::Eq(Str(tag.s + 1, len(tag) - 1), releaseTag);
}

static bool InstalledReaderIsRunning(Str dir, Str name = Str(kExeName));

static bool PortableFile(Str path) {
    AutoCloseHandle fileHandle = CreateFileW(CWStrTemp(path), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE |
                                             FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    BY_HANDLE_FILE_INFORMATION info{};
    return fileHandle != INVALID_HANDLE_VALUE && GetFileInformationByHandle(fileHandle, &info) &&
           info.nNumberOfLinks == 1 && !(info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT |
                                       FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_READONLY));
}

static bool PortableLayout(Str target) {
    if (gForTesting || gIsStoreBuild || gPluginMode || IsProcessRunningElevated() || IsArmBuild() ||
        !IsProcess64() || !CanAccessDisk() || !HasPermission(Perm::RegistryAccess) ||
        !HasPermission(Perm::SavePreferences) || !path::IsAbsolute(target) || !str::EndsWithI(target, StrL(".exe")) ||
        len(target) >= MAX_PATH || !PortableFile(target) || !IsUnsignedX64UpdateImage(target)) {
        return false;
    }
    TempStr dir = path::GetDirTemp(target);
    if (IsPathUnderProgramFiles(dir) || !dir::HasWriteAccess(dir)) {
        return false;
    }
    TempStr key = GetRegPathUninstTemp(StrL(kAppName));
    for (HKEY root : {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER}) {
        TempStr installed = ReadRegStrTemp(root, key, StrL("InstallLocation"));
        if (str::EndsWithI(installed, StrL(".exe"))) {
            installed = path::GetDirTemp(installed);
        }
        if (len(installed) > 0 && path::IsSame(installed, dir)) {
            return false;
        }
    }
    // A renamed executable is fine, but never mix two readers in a single distribution.
    TempStr standard = path::JoinTemp(dir, Str(kExeName));
    if (file::Exists(standard) && !path::IsSame(target, standard)) {
        return false;
    }
#ifndef SUMATRA_NG
    const Str extras[] = {StrL("libsumatrapdf.dll"), StrL("PdfFilter.dll"), StrL("PdfPreview.dll"),
                          StrL("sumatrapdf-tool.exe")};
    for (Str name : extras) {
        TempStr other = path::JoinTemp(dir, name);
        if (!PortableFile(other) || path::IsSame(target, other) || !IsUnsignedX64UpdateImage(other)) {
            return false;
        }
    }
#endif
    return true;
}

bool CanUpdatePortableCopy() {
    InstallIdentity running;
    return IsRunningInPortableMode() && path::IsSame(GetAppDataDirTemp(), GetSelfExeDirTemp()) &&
           ReadInstallIdentity(GetModuleHandleW(nullptr), running) && running.edition == RunningUpdateEdition() &&
           running.version[3] == 65535 && PortableLayout(GetSelfExePathTemp());
}

static bool CanReplacePortable(Str target) {
    InstallIdentity candidate;
    if (!PortableLayout(target) || !ReadInstallIdentity(GetModuleHandleW(nullptr), candidate) ||
        candidate.edition != RunningUpdateEdition() || candidate.version[3] != 65535) {
        return false;
    }
    InstallIdentity old = ReadInstalledIdentity(target);
    return old.version[3] == 65535 && IsNewerMatchingInstall(candidate, old);
}

static TempStr CreateUpgradeTempFile(Str dir) {
    WCHAR path[MAX_PATH] = {};
    if (!GetTempFileNameW(CWStrTemp(dir), L"sfp", 0, path)) {
        return {};
    }
    return ToUtf8Temp(path);
}

struct UpgradeReplacement {
    Str target;
    Str staged;
    Str backup;
    bool keepBackup = false;
};

// Only the known application binaries are touched. This path does not run the
// clean-install routines that stop services, delete shortcuts or kill the reader.
enum class UpgradeReplaceResult { Complete, Failed, RollbackFailed };

// Record the first failure before rollback or cleanup can overwrite GetLastError.
// The diagnostic contains only an operation and a program file name, not a user path.
struct UpgradeFailure {
    Str operation;
    Str file;
    DWORD error = 0;
};

static UpgradeReplaceResult CommitUpgradeFiles(UpgradeReplacement* files, int count, UpgradeFailure& failure) {
    bool restoreFailed = false;
    constexpr DWORD flags = MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH;
    for (int i = 0; i < count; i++) {
        auto& f = files[i];
        if (MoveFileExW(CWStrTemp(f.staged), CWStrTemp(f.target), flags)) {
            f.staged = {};
            continue;
        }
        DWORD err = GetLastError();
        failure = {StrL("MoveFileExW"), path::GetBaseNameTemp(f.target), err};
        for (int j = i - 1; j >= 0; j--) {
            auto& prev = files[j];
            if (MoveFileExW(CWStrTemp(prev.backup), CWStrTemp(prev.target), flags)) {
                prev.backup = {};
            } else {
                // A failed rollback must never destroy the only copy of the previous file.
                prev.keepBackup = true;
                restoreFailed = true;
                logf("Upgrade rollback failed for '%s'; original preserved at '%s'\n", prev.target, prev.backup);
            }
        }
        return restoreFailed ? UpgradeReplaceResult::RollbackFailed : UpgradeReplaceResult::Failed;
    }
    return UpgradeReplaceResult::Complete;
}

static UpgradeReplaceResult ReplacePortableUpgradeFiles(Str dir, bool classic, UpgradeFailure& failure,
                                                        Str portableTarget = {}) {
    const Str classicFiles[] = {
        StrL("libsumatrapdf.dll"), StrL("PdfFilter.dll"), StrL("PdfPreview.dll"), StrL("sumatrapdf-tool.exe"),
        Str(kExeName),
    };
    const Str ngFiles[] = {Str(kExeName)};
    const Str* names = classic ? classicFiles : ngFiles;
    int count = classic ? dimofi(classicFiles) : dimofi(ngFiles);
    UpgradeReplacement files[dimofi(classicFiles)] = {};
    defer {
        for (auto& f : files) {
            if (len(f.staged) > 0) {
                file::Delete(f.staged);
            }
            if (len(f.backup) > 0 && !f.keepBackup) {
                file::Delete(f.backup);
            }
        }
    };

    for (int i = 0; i < count; i++) {
        auto& f = files[i];
        f.target = i == count - 1 && len(portableTarget) > 0 ? portableTarget : path::JoinTemp(dir, names[i]);
        DWORD attrs = GetFileAttributesW(CWStrTemp(f.target));
        if (attrs == INVALID_FILE_ATTRIBUTES) {
            failure = {StrL("GetFileAttributesW"), names[i], GetLastError()};
            return UpgradeReplaceResult::Failed;
        }
        if (attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_READONLY)) {
            failure = {StrL("ValidateFileAttributes"), names[i], 0};
            return UpgradeReplaceResult::Failed;
        }
        f.staged = CreateUpgradeTempFile(dir);
        if (len(f.staged) == 0) {
            failure = {StrL("GetTempFileNameW (stage)"), names[i], GetLastError()};
            return UpgradeReplaceResult::Failed;
        }
        f.backup = CreateUpgradeTempFile(dir);
        if (len(f.backup) == 0) {
            failure = {StrL("GetTempFileNameW (backup)"), names[i], GetLastError()};
            return UpgradeReplaceResult::Failed;
        }
        if (!CopyFileW(CWStrTemp(f.target), CWStrTemp(f.backup), FALSE)) {
            failure = {StrL("CopyFileW (backup)"), names[i], GetLastError()};
            return UpgradeReplaceResult::Failed;
        }
        if (i == count - 1) {
            // Copy the downloaded executable rather than recreating it; keep its zone information.
            if (!CopyFileW(CWStrTemp(GetSelfExePathTemp()), CWStrTemp(f.staged), FALSE)) {
                failure = {StrL("CopyFileW (stage)"), names[i], GetLastError()};
                return UpgradeReplaceResult::Failed;
            }
        } else {
            int dataSize = 0;
            u8* data = GetEmbeddedFileData(names[i], &dataSize);
            defer {
                free(data);
            };
            if (!data || dataSize <= 0) {
                failure = {StrL("GetEmbeddedFileData"), names[i], 0};
                return UpgradeReplaceResult::Failed;
            }
            SetLastError(ERROR_SUCCESS);
            if (!file::WriteFile(f.staged, Str((char*)data, dataSize))) {
                failure = {StrL("WriteFile (stage)"), names[i], GetLastError()};
                return UpgradeReplaceResult::Failed;
            }
        }
    }

    if (len(portableTarget) > 0) {
        if (!CanReplacePortable(portableTarget) || InstalledReaderIsRunning(dir, path::GetBaseNameTemp(portableTarget))) {
            failure = {StrL("RevalidatePortable"), path::GetBaseNameTemp(portableTarget), 0};
            return UpgradeReplaceResult::Failed;
        }
        return CommitUpgradeFiles(files, count, failure);
    }
    // Revalidate the registration and target edition after staging but before replacing files.
    TempStr target = GetPortableUpgradeDirTemp();
    if (len(target) == 0 || !path::IsSame(target, dir)) {
        failure = {StrL("RevalidateInstallation"), Str(kExeName), 0};
        return UpgradeReplaceResult::Failed;
    }
    if (InstalledReaderIsRunning(dir)) {
        failure = {StrL("InstalledReaderIsRunning"), Str(kExeName), 0};
        return UpgradeReplaceResult::Failed;
    }
    return CommitUpgradeFiles(files, count, failure);
}


static bool InstalledReaderIsRunning(Str dir, Str name) {
    TempStr exe = path::JoinTemp(dir, name);
    AutoCloseHandle snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return true;
    }
    PROCESSENTRY32W entry = {};
    entry.dwSize = sizeof(entry);
    if (!Process32FirstW(snapshot, &entry)) {
        return true;
    }
    do {
        if (entry.th32ProcessID == GetCurrentProcessId() || _wcsicmp(entry.szExeFile, CWStrTemp(name)) != 0) {
            continue;
        }
        AutoCloseHandle proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
        WCHAR image[32768];
        DWORD size = dimofi(image);
        if (!proc || !QueryFullProcessImageNameW(proc, 0, image, &size)) {
            return true;
        }
        if (path::IsSame(exe, ToUtf8Temp(image))) {
            return true;
        }
    } while (Process32NextW(snapshot, &entry));
    return false;
}

static void ShowPortableUpgradeMsg(HWND hwnd, Str message, UINT flags) {
    MessageBoxW(hwnd, CWStrTemp(message), CWStrTemp(Tr("SteadfastPDF Update")), flags);
}

// Allow only the Windows Thumbnail Cache COM surrogate, never another
// dllhost instance, a service, an application or a process from another user.
// If the command line cannot be obtained, the ordinary manual Retry remains.
static bool UpgradeThumbnailCommandLine(HANDLE process) {
    // Match the existing Windows 10+ diagnostic query in SumatraLog.cpp,
    // but fail closed on unsupported systems, malformed data or access denial.
    using QueryProcessFn = LONG(WINAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
    auto query = reinterpret_cast<QueryProcessFn>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess"));
    if (!query) return false;
    constexpr ULONG kProcessCommandLineInformation = 60;
    ULONG needed = 0;
    query(process, kProcessCommandLineInformation, nullptr, 0, &needed);
    if (needed < sizeof(void*) * 2 || needed > 65536) return false;
    ULONG capacity = needed;
    auto* buf = (u8*)malloc(capacity);
    if (!buf) return false;
    defer { free(buf); };
    if (query(process, kProcessCommandLineInformation, buf, capacity, &needed) < 0) return false;
    struct CommandLine { USHORT length, maximumLength; PWSTR buffer; };
    if (needed < sizeof(CommandLine) || needed > capacity) return false;
    auto* line = (CommandLine*)buf;
    uintptr_t base = (uintptr_t)buf;
    uintptr_t start = (uintptr_t)line->buffer;
    if (start < base + sizeof(CommandLine) || start - base > needed ||
        line->length == 0 || line->length % sizeof(WCHAR) != 0 ||
        line->length > line->maximumLength || start % alignof(WCHAR) != 0 ||
        line->length > needed - (start - base)) return false;
    int chars = line->length / sizeof(WCHAR);
    // Reject embedded NULs so parsing cannot accept a misleading prefix.
    for (int i = 0; i < chars; i++) if (line->buffer[i] == 0) return false;
    WCHAR* copy = AllocArrayTemp<WCHAR>(chars + 1);
    memcpy(copy, line->buffer, line->length);
    copy[chars] = 0;
    return IsThumbnailCacheCommandLine(copy);
}

static bool UpgradeSameUser(HANDLE process) {
    HANDLE other = nullptr, self = nullptr;
    if (!OpenProcessToken(process, TOKEN_QUERY, &other)) return false;
    defer { CloseHandle(other); };
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &self)) return false;
    defer { CloseHandle(self); };
    alignas(TOKEN_USER) BYTE otherUser[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE]{};
    alignas(TOKEN_USER) BYTE selfUser[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE]{};
    DWORD size = 0;
    if (!GetTokenInformation(other, TokenUser, otherUser, sizeof(otherUser), &size) ||
        !GetTokenInformation(self, TokenUser, selfUser, sizeof(selfUser), &size)) return false;
    return EqualSid(((TOKEN_USER*)otherUser)->User.Sid, ((TOKEN_USER*)selfUser)->User.Sid) != FALSE;
}

static bool IsUpgradeThumbnailHelper(HANDLE process, const RM_UNIQUE_PROCESS& expected) {
    if (!process || expected.dwProcessId == 0 || expected.dwProcessId == GetCurrentProcessId()) return false;
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetProcessTimes(process, &created, &exited, &kernel, &user) ||
        CompareFileTime(&created, &expected.ProcessStartTime) != 0) return false;
    DWORD currentSession = 0, otherSession = 0;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &currentSession) ||
        !ProcessIdToSessionId(expected.dwProcessId, &otherSession) ||
        currentSession == 0 || currentSession != otherSession || !UpgradeSameUser(process)) return false;
    WCHAR image[32768]{};
    DWORD imageLen = dimofi(image);
    WCHAR system[MAX_PATH]{};
    UINT systemLen = GetSystemDirectoryW(system, dimofi(system));
    if (systemLen == 0 || systemLen >= dimof(system) ||
        !QueryFullProcessImageNameW(process, 0, image, &imageLen)) return false;
    TempStr expectedPath = path::JoinTemp(ToUtf8Temp(system), StrL("dllhost.exe"));
    if (!str::EqI(ToUtf8Temp(image), expectedPath)) return false;
    // Do not rely on a process name alone, or close a critical process.
    using CriticalFn = BOOL(WINAPI*)(HANDLE, PBOOL);
    auto critical = reinterpret_cast<CriticalFn>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "IsProcessCritical"));
    BOOL isCritical = TRUE;
    return critical && critical(process, &isCritical) && !isCritical && UpgradeThumbnailCommandLine(process);
}

// Restart Manager identifies applications with the failed file open. Offer
// explicit closure ONLY for a single verified Thumbnail Cache surrogate.
static TempStr UpgradeFileUsersTemp(Str target, RM_UNIQUE_PROCESS* thumbnail = nullptr) {
    if (thumbnail) *thumbnail = {};
    HMODULE rm = LoadLibraryExW(L"Rstrtmgr.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!rm) {
        return {};
    }
    defer {
        FreeLibrary(rm);
    };
    auto start = reinterpret_cast<decltype(&RmStartSession)>(GetProcAddress(rm, "RmStartSession"));
    auto reg = reinterpret_cast<decltype(&RmRegisterResources)>(GetProcAddress(rm, "RmRegisterResources"));
    auto get = reinterpret_cast<decltype(&RmGetList)>(GetProcAddress(rm, "RmGetList"));
    auto end = reinterpret_cast<decltype(&RmEndSession)>(GetProcAddress(rm, "RmEndSession"));
    if (!start || !reg || !get || !end) {
        return {};
    }
    DWORD session = 0;
    WCHAR key[CCH_RM_SESSION_KEY + 1] = {};
    if (start(&session, 0, key) != ERROR_SUCCESS) {
        return {};
    }
    defer {
        end(session);
    };
    LPCWSTR name = CWStrTemp(target);
    if (reg(session, 1, &name, 0, nullptr, 0, nullptr) != ERROR_SUCCESS) {
        return {};
    }
    UINT needed = 0;
    UINT count = 0;
    DWORD reasons = 0;
    if (get(session, &needed, &count, nullptr, &reasons) != ERROR_MORE_DATA || needed == 0 || needed > 64) {
        return {};
    }
    RM_PROCESS_INFO users[64] = {};
    count = dimofi(users);
    if (get(session, &needed, &count, users, &reasons) != ERROR_SUCCESS || count > dimofi(users)) {
        return {};
    }
    str::Builder result;
    for (UINT i = 0; i < count && i < 8; i++) {
        const auto& user = users[i].Process;
        if (user.dwProcessId == GetCurrentProcessId()) {
            continue;
        }
        AutoCloseHandle process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, user.dwProcessId);
        WCHAR image[32768] = {};
        DWORD size = dimofi(image);
        FILETIME created = {}, exited = {}, kernel = {}, cpu = {};
        if (!process || !GetProcessTimes(process, &created, &exited, &kernel, &cpu) ||
            CompareFileTime(&created, &user.ProcessStartTime) != 0 ||
            !QueryFullProcessImageNameW(process, 0, image, &size)) {
            continue;
        }
        if (len(result) > 0) {
            result.Append(StrL(", "));
        }
        result.Append(fmt("%s (PID %u)", path::GetBaseNameTemp(ToUtf8Temp(image)), (u32)user.dwProcessId));
    }
    if (thumbnail && count == 1 && len(result) > 0) {
        const auto& user = users[0].Process;
        AutoCloseHandle process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, user.dwProcessId);
        if (IsUpgradeThumbnailHelper(process, user)) *thumbnail = user;
    }
    return str::DupTemp(ToStr(result));
}

// After the user chooses the labelled action, query the exact failed file
// again, reopen and verify the same process identity on the terminating handle.
// A stale PID or any newly reported holder prevents termination.
static void CloseUpgradeThumbnailHelper(Str target, const RM_UNIQUE_PROCESS& expected) {
    RM_UNIQUE_PROCESS current{};
    UpgradeFileUsersTemp(target, &current);
    if (!SameUpgradeProcess(current, expected)) return;
    AutoCloseHandle process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE | SYNCHRONIZE,
                                          FALSE, expected.dwProcessId);
    if (!IsUpgradeThumbnailHelper(process, expected)) return;
    if (TerminateProcess(process, 0)) {
        WaitForSingleObject(process, 2000);
    }
}

static int OfferUpgradeThumbnailRetry(Str message) {
    TempStr detail = fmt("%s\n\n%s", message,
                         Tr("The Windows thumbnail helper is using this file. You can close it and retry. "
                            "Windows will restart it when needed."));
    TASKDIALOG_BUTTON buttons[] = {
        {100, CWStrTemp(Tr("Close thumbnail helper and retry"))},
    };
    TASKDIALOGCONFIG cfg{};
    cfg.cbSize = sizeof(cfg);
    cfg.pszWindowTitle = CWStrTemp(Tr("SteadfastPDF Update"));
    cfg.pszContent = CWStrTemp(detail);
    cfg.pszMainIcon = TD_WARNING_ICON;
    cfg.dwFlags = (TASKDIALOG_FLAGS)(TDF_ALLOW_DIALOG_CANCELLATION | (trans::IsCurrLangRtl() ? TDF_RTL_LAYOUT : 0));
    cfg.dwCommonButtons = TDCBF_RETRY_BUTTON | TDCBF_CANCEL_BUTTON;
    cfg.cButtons = dimof(buttons);
    cfg.pButtons = buttons;
    cfg.nDefaultButton = IDCANCEL;
    int result = IDCANCEL;
    if (TaskDialogIndirect(&cfg, &result, nullptr, nullptr) != S_OK) return IDCANCEL;
    return result;
}

static TempStr FormatUpgradeFailure(Str message, const UpgradeFailure& failure) {
    if (len(failure.operation) == 0) {
        return message;
    }
    if (failure.error == 0) {
        return fmt("%s\n\n%s: %s", message, failure.operation, failure.file);
    }
    DWORD error = failure.error;
    TempStr description = GetLastErrorStrTemp(error);
    if (str::IsNull(description)) {
        description = StrL("");
    }
    str::TrimWSInPlace(description, str::TrimOpt::Both);
    return fmt("%s\n\n%s: %s\n0x%x (%u)\n%s", message, failure.operation, failure.file, (u32)error, (u32)error,
               description);
}

// Distinct from updating a registered installation from a portable reader.
// Never elevate, register, remove the directory, or touch settings or documents.
int RunPortableCopyUpdate(Str target, Str digest) {
    trans::SetCurrentLangByCode(trans::DetectUserLang());
    TempStr src = GetSelfExePathTemp();
    TempStr dir = path::GetDirTemp(target);
    TempStr name = path::GetBaseNameTemp(target);
    TempStr helper = path::GetBaseNameTemp(src);
    if (!IsUpdateTempFileName(helper) || !path::IsSame(src, path::JoinTemp(GetTempDirTemp(), helper)) ||
        path::IsSame(dir, GetSelfExeDirTemp()) || !CanReplacePortable(target)) {
        return 1;
    }
    AutoCloseHandle guard = CreateFileW(CWStrTemp(src), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                        FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (guard == INVALID_HANDLE_VALUE || !PortableFile(src) || file::GetSize(src) > 128 * 1024 * 1024) {
        return 1;
    }
    Str bytes = file::ReadFile(src);
    defer { str::Free(bytes); };
    if (len(bytes) == 0) {
        return 1;
    }
    u8 hash[32]{};
    CalcSHA2Digest(bytes, hash);
    TempStr actual = str::JoinTemp(StrL("sha256:"), str::MemToHexTemp(Str((char*)hash, sizeof(hash))));
    if (!str::EqI(digest, actual)) {
        return 1;
    }
    for (int i = 0; i < 480 && InstalledReaderIsRunning(dir, name); i++) {
        SleepInMs(250);
    }
    if (InstalledReaderIsRunning(dir, name) || !CanReplacePortable(target)) {
        return 1;
    }
    TempStr args = fmt("-sleep-ms 500 -delete-file %s", QuoteCmdLineArgTemp(src));
    TempStr prompt = fmt("%s\n\n%s", Tr("Install and relaunch"), target);
    if (MessageBoxW(nullptr, CWStrTemp(prompt), CWStrTemp(Tr("SteadfastPDF Update")),
                    MB_OKCANCEL | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDOK) {
        if (CanReplacePortable(target) && !InstalledReaderIsRunning(dir, name)) {
            CreateProcessHelper(target, args);
        }
        return 1;
    }
    TempStr lockPath = path::JoinTemp(dir, StrL("SteadfastPDF-upgrade.lock"));
    AutoCloseHandle lock = CreateFileW(CWStrTemp(lockPath), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW,
                                       FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (lock == INVALID_HANDLE_VALUE || !CanReplacePortable(target) || InstalledReaderIsRunning(dir, name)) {
        ShowPortableUpgradeMsg(nullptr, Tr("The installation folder is not writable or another update is running."),
                               MB_OK | MB_ICONWARNING);
        return 1;
    }
    UpgradeFailure failure;
    auto result = ReplacePortableUpgradeFiles(dir, RunningUpdateEdition() == 1, failure, target);
    if (result != UpgradeReplaceResult::Complete) {
        Str detail = result == UpgradeReplaceResult::RollbackFailed
            ? Tr("The update could not be rolled back completely. Backups were kept in the installation folder.")
            : Tr("Error");
        ShowPortableUpgradeMsg(nullptr, FormatUpgradeFailure(detail, failure), MB_OK | MB_ICONWARNING);
        return 1;
    }
    return CreateProcessHelper(target, args) ? 0 : 1;
}

void LaunchPortableUpgrade(HWND hwnd) {
    TempStr dir = GetPortableUpgradeDirTemp();
    if (gForTesting || len(dir) == 0) {
        return;
    }
    TempStr args = str::JoinTemp(StrL("-upgrade-installed -install-dir "), QuoteCmdLineArgTemp(dir));
    if (!CreateProcessHelper(GetSelfExePathTemp(), args)) {
        ShowPortableUpgradeMsg(hwnd, Tr("The update could not be started."), MB_OK | MB_ICONWARNING);
    }
}

int RunPortableUpgrade(Str expectedDir, Str verifiedReaderDigest) {
    trans::SetCurrentLangByCode(trans::DetectUserLang());
    if (gForTesting || len(expectedDir) == 0) {
        return 1;
    }
    bool machine = false;
    TempStr dir = GetPortableUpgradeDirTemp(&machine);
    if (len(dir) == 0 || !path::IsSame(dir, expectedDir) || (!machine && IsPathUnderProgramFiles(dir))) {
        ShowPortableUpgradeMsg(nullptr, Tr("No matching older SteadfastPDF installation was found."), MB_OK | MB_ICONWARNING);
        return 1;
    }
    const bool fromReader = len(verifiedReaderDigest) > 0;
    const bool elevated = IsProcessRunningElevated();
    HANDLE sourceGuard = INVALID_HANDLE_VALUE;
    defer {
        if (sourceGuard != INVALID_HANDLE_VALUE) {
            CloseHandle(sourceGuard);
        }
    };
    if (fromReader) {
        // Pin the downloaded image against writing/deletion throughout the
        // update, including the UAC transition. Verify the digest again in
        // both processes; resource metadata alone is not integrity checking.
        sourceGuard = CreateFileW(CWStrTemp(GetSelfExePathTemp()), GENERIC_READ, FILE_SHARE_READ,
                                  nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        BY_HANDLE_FILE_INFORMATION attrs{};
        if (sourceGuard == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(sourceGuard, &attrs) ||
            attrs.nNumberOfLinks != 1 || attrs.nFileSizeHigh != 0 || attrs.nFileSizeLow > 128U * 1024U * 1024U ||
            (attrs.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) {
            return 1;
        }
        Str imageBytes = file::ReadFile(GetSelfExePathTemp());
        if (len(imageBytes) == 0) {
            str::Free(imageBytes);
            ShowPortableUpgradeMsg(nullptr, Tr("The update could not be started."), MB_OK | MB_ICONWARNING);
            return 1;
        }
        u8 digest[32]{};
        CalcSHA2Digest(imageBytes, digest);
        str::Free(imageBytes);
        TempStr actual = str::JoinTemp(StrL("sha256:"), str::MemToHexTemp(Str((char*)digest, sizeof(digest))));
        if (!str::EqI(actual, verifiedReaderDigest)) {
            ShowPortableUpgradeMsg(nullptr, Tr("The update could not be started."), MB_OK | MB_ICONWARNING);
            return 1;
        }
        InstallIdentity candidate;
        if (!ReadInstallIdentity(GetModuleHandleW(nullptr), candidate) || candidate.edition != RunningUpdateEdition() ||
            !IsUnsignedX64UpdateImage(path::JoinTemp(dir, Str(kExeName)))) {
            return 1;
        }
        // Per-user updates never request elevation under a different account.
        if (!machine && elevated) {
            return 1;
        }
        // The reader requests its usual Exit command, including unsaved-document
        // and settings prompts. A cancellation or another reader prevents replacement.
        if (!elevated) {
            constexpr int kWaitMs = 120000;
            for (int waited = 0; waited < kWaitMs && InstalledReaderIsRunning(dir); waited += 250) {
                SleepInMs(250);
            }
            if (InstalledReaderIsRunning(dir)) {
                ShowPortableUpgradeMsg(nullptr, Tr("Close the installed SteadfastPDF and try again."), MB_OK | MB_ICONWARNING);
                return 1;
            }
            TempStr confirm = fmt("%s\n\n%s", Tr("Install and relaunch"), dir);
            if (MessageBoxW(nullptr, CWStrTemp(confirm), CWStrTemp(Tr("SteadfastPDF Update")),
                            MB_OKCANCEL | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDOK) {
                // No replacement has begun. Reopen the same registered reader.
                bool scope = false;
                TempStr current = GetPortableUpgradeDirTemp(&scope);
                if (len(current) > 0 && scope == machine && path::IsSame(current, dir) &&
                    !InstalledReaderIsRunning(dir)) {
                    CreateProcessHelper(path::JoinTemp(dir, Str(kExeName)),
                                        fmt("-sleep-ms 500 -delete-file %s", QuoteCmdLineArgTemp(GetSelfExePathTemp())));
                }
                return 1;
            }
        }
    }
    if (machine && !elevated) {
        TempStr args = str::JoinTemp(StrL("-upgrade-installed -install-dir "), QuoteCmdLineArgTemp(dir));
        if (!fromReader) {
            return LaunchElevated(GetSelfExePathTemp(), args) ? 0 : 1;
        }
        // Keep the unelevated helper and its image lock alive during UAC.
        args = fmt("%s -upgrade-installed-from-reader %s", args, QuoteCmdLineArgTemp(verifiedReaderDigest));
        int result = RunElevatedAndWait(GetSelfExePathTemp(), args);
        if (result != 0) {
            ShowPortableUpgradeMsg(nullptr, Tr("The update could not be started."), MB_OK | MB_ICONWARNING);
            return result;
        }
        // A successful elevated helper must have installed this exact edition/version.
        InstallIdentity expected;
        InstallIdentity installed = ReadInstalledIdentity(path::JoinTemp(dir, Str(kExeName)));
        bool stillMachine = false;
        TempStr reg = UniqueUpgradeInstallDirTemp(&stillMachine);
        if (len(reg) == 0 || !stillMachine || !path::IsSame(reg, dir) ||
            !ReadInstallIdentity(GetModuleHandleW(nullptr), expected) || installed.edition != expected.edition ||
            memcmp(installed.version, expected.version, sizeof(expected.version)) != 0) {
            return 1;
        }
        // Relaunch only from the original, unelevated helper.
        return CreateProcessHelper(path::JoinTemp(dir, Str(kExeName)),
                                   fmt("-sleep-ms 500 -delete-file %s", QuoteCmdLineArgTemp(GetSelfExePathTemp()))) ? 0 : 1;
    }
    if (!fromReader) {
        TempStr prompt = fmt(Tr("Update the existing SteadfastPDF installation in:\n%s\n\nSave your work and close the installed copy before continuing.").s,
                             dir);
        if (MessageBoxW(nullptr, CWStrTemp(prompt), CWStrTemp(Tr("SteadfastPDF Update")),
                        MB_OKCANCEL | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDOK) {
            return 0;
        }
    }
    if (InstalledReaderIsRunning(dir)) {
        ShowPortableUpgradeMsg(nullptr, Tr("Close the installed SteadfastPDF and try again."), MB_OK | MB_ICONWARNING);
        return 1;
    }
    TempStr lockPath = path::JoinTemp(dir, StrL("SteadfastPDF-upgrade.lock"));
    HANDLE lock = CreateFileW(CWStrTemp(lockPath), GENERIC_READ | GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW,
                              FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (lock == INVALID_HANDLE_VALUE) {
        ShowPortableUpgradeMsg(nullptr, Tr("The installation folder is not writable or another update is running."),
                               MB_OK | MB_ICONWARNING);
        return 1;
    }
    defer {
        CloseHandle(lock);
    };
#ifdef SUMATRA_NG
    constexpr bool classic = false;
#else
    constexpr bool classic = true;
#endif
    for (;;) {
        // Retry starts from the original installation, not stale staged files.
        bool currentMachine = false;
        TempStr current = GetPortableUpgradeDirTemp(&currentMachine);
        if (len(current) == 0 || !path::IsSame(current, dir) || currentMachine != machine) {
            ShowPortableUpgradeMsg(nullptr, Tr("No matching older SteadfastPDF installation was found."),
                                   MB_OK | MB_ICONWARNING);
            return 1;
        }
        if (InstalledReaderIsRunning(dir)) {
            ShowPortableUpgradeMsg(nullptr, Tr("Close the installed SteadfastPDF and try again."), MB_OK | MB_ICONWARNING);
            return 1;
        }
        UpgradeFailure failure;
        UpgradeReplaceResult result = ReplacePortableUpgradeFiles(dir, classic, failure);
        if (result == UpgradeReplaceResult::Complete) {
            break;
        }
        if (result == UpgradeReplaceResult::RollbackFailed) {
            ShowPortableUpgradeMsg(
                nullptr,
                FormatUpgradeFailure(Tr("The update could not be rolled back completely. Backups were kept in the installation folder."),
                                     failure),
                MB_OK | MB_ICONERROR);
            return 1;
        }
        // Only a replacement failure caused by sharing/access is eligible for
        // Retry. A complete rollback and cleanup have already taken place.
        bool canRetry = str::Eq(failure.operation, StrL("MoveFileExW")) &&
                        (failure.error == ERROR_ACCESS_DENIED || failure.error == ERROR_SHARING_VIOLATION ||
                         failure.error == ERROR_LOCK_VIOLATION);
        if (!canRetry) {
            ShowPortableUpgradeMsg(nullptr, FormatUpgradeFailure(Tr("Error"), failure), MB_OK | MB_ICONWARNING);
            return 1;
        }
        TempStr message = FormatUpgradeFailure(Tr("Error"), failure);
        TempStr target = path::JoinTemp(dir, failure.file);
        RM_UNIQUE_PROCESS thumbnail{};
        TempStr users = UpgradeFileUsersTemp(target, &thumbnail);
        if (len(users) > 0) {
            // Restart Manager reports users of the file, not proof of which is
            // denying replacement. Let the user decide what to close.
            message = fmt("%s\n\n%s\n%s %s", message, Tr("The file is in use by another program"),
                          Tr("Application:"), users);
        }
        if (thumbnail.dwProcessId != 0) {
            int choice = OfferUpgradeThumbnailRetry(message);
            if (choice == 100) {
                CloseUpgradeThumbnailHelper(target, thumbnail);
            } else if (choice != IDRETRY) {
                return 1;
            }
        } else if (MessageBoxW(nullptr, CWStrTemp(message), CWStrTemp(Tr("SteadfastPDF Update")),
                               MB_RETRYCANCEL | MB_DEFBUTTON2 | MB_ICONWARNING) != IDRETRY) {
            return 1;
        }
    }
    if (fromReader) {
        // Do not open the new reader with administrative rights. In the machine
        // case the unelevated helper is waiting and will relaunch it instead.
        if (elevated) {
            return 0;
        }
        bool stillMachine = true;
        TempStr reg = UniqueUpgradeInstallDirTemp(&stillMachine);
        InstallIdentity expected;
        InstallIdentity installed = ReadInstalledIdentity(path::JoinTemp(dir, Str(kExeName)));
        if (len(reg) == 0 || stillMachine || !path::IsSame(reg, dir) ||
            !ReadInstallIdentity(GetModuleHandleW(nullptr), expected) || installed.edition != expected.edition ||
            memcmp(installed.version, expected.version, sizeof(expected.version)) != 0) {
            return 1;
        }
        return CreateProcessHelper(path::JoinTemp(dir, Str(kExeName)),
                                   fmt("-sleep-ms 500 -delete-file %s", QuoteCmdLineArgTemp(GetSelfExePathTemp()))) ? 0 : 1;
    }
    ShowPortableUpgradeMsg(nullptr, Tr("The update is installed. Restart SteadfastPDF to use it."), MB_OK | MB_ICONINFORMATION);
    return 0;
}

bool CanConvertPortable() {
    if (gPluginMode || !CanAccessDisk() || !HasPermission(Perm::RegistryAccess) || !IsRunningInPortableMode()) {
        return false;
    }
    TempStr key = GetRegPathUninstTemp(StrL(kAppName));
    return !HasRegisteredInstall(HKEY_LOCAL_MACHINE, key) && !HasRegisteredInstall(HKEY_CURRENT_USER, key);
}

bool LaunchPortableInstaller() {
    Str args = gForTesting ? StrL("-install-from-portable -for-testing") : StrL("-install-from-portable");
    return CreateProcessHelper(GetSelfExePathTemp(), args);
}

// Walk path and parents; true if any component equals dir (junction-aware via path::IsSame).
static bool IsPathUnderOrEqualDir(Str path, Str dir) {
    if (len(path) == 0 || len(dir) == 0) {
        return false;
    }
    TempStr cur = str::DupTemp(path);
    while (cur) {
        if (path::IsSame(dir, cur)) {
            return true;
        }
        TempStr parent = path::GetDirTemp(cur);
        if (len(parent) == 0 || len(parent) >= len(cur)) {
            break;
        }
        cur = parent;
    }
    return false;
}

// true if path is under Program Files / Program Files (x86)
bool IsPathUnderProgramFiles(Str path) {
    if (len(path) == 0) {
        return false;
    }
    TempStr pf = GetSpecialFolderTemp(CSIDL_PROGRAM_FILES);
    if (IsPathUnderOrEqualDir(path, pf)) {
        return true;
    }
    TempStr pfx86 = GetSpecialFolderTemp(CSIDL_PROGRAM_FILESX86);
    if (IsPathUnderOrEqualDir(path, pfx86)) {
        return true;
    }
    return false;
}

// Probe whether the current process can create a file under dir (or a parent that exists).
static bool CanWriteToDirectory(Str dir) {
    if (len(dir) == 0) {
        return false;
    }
    TempStr probeDir = str::DupTemp(dir);
    while (probeDir && !dir::Exists(probeDir)) {
        TempStr parent = path::GetDirTemp(probeDir);
        if (len(parent) == 0 || len(parent) >= len(probeDir)) {
            break;
        }
        probeDir = parent;
    }
    if (len(probeDir) == 0 || !dir::Exists(probeDir)) {
        return false;
    }
    TempStr probe = path::JoinTemp(probeDir, fmt("sumatra-write-test-%u.tmp", GetCurrentProcessId()));
    HANDLE h = CreateFileW(CWStrTemp(probe), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                           FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        logf("CanWriteToDirectory: CreateFile failed for '%s' err=%u\n", probe, GetLastError());
        return false;
    }
    CloseHandle(h);
    return true;
}

// true if install needs a UAC elevation (all-users, Program Files, or not writable)
bool InstallNeedsElevation(Str installDir, bool allUsers) {
    if (allUsers) {
        return true;
    }
    if (IsPathUnderProgramFiles(installDir)) {
        return true;
    }
    // Already admin: no further elevation needed even if write probe is odd.
    if (IsProcessRunningElevated()) {
        return false;
    }
    if (!CanWriteToDirectory(installDir)) {
        return true;
    }
    return false;
}

TempStr GetInstallationFilePathTemp(Str installDir, Str name) {
    TempStr res = path::JoinTemp(installDir, name);
    logf("GetInstallationFilePath(%s) = > %s\n", name, res);
    return res;
}

bool IsProcWithModule(DWORD processId, Str modulePath) {
    AutoCloseHandle hModSnapshot(CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, processId));
    if (!hModSnapshot.IsValid()) {
        return false;
    }

    MODULEENTRY32W me32{};
    me32.dwSize = sizeof(me32);
    BOOL ok = Module32FirstW(hModSnapshot, &me32);
    while (ok) {
        TempStr path = ToUtf8Temp(me32.szExePath);
        if (path::IsSame(modulePath, path)) {
            return true;
        }
        ok = Module32NextW(hModSnapshot, &me32);
    }
    return false;
}

// WM_COPYDATA id of a DDE command string, see SearchAndDDE.h
constexpr int kCopyDataDdeW = 0x44646557;
constexpr DWORD kQuitRequestTimeoutMs = 5 * 1000;

struct ProcWindows {
    DWORD pid = 0;
    Vec<HWND> hwnds;
    bool hasFrame = false;
};

static BOOL CALLBACK CollectProcWindows(HWND hwnd, LPARAM lp) {
    auto* pw = (ProcWindows*)lp;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != pw->pid || !IsWindowVisible(hwnd)) {
        return TRUE;
    }
    VecAppend(pw->hwnds, hwnd);
#if !defined(SUMATRA_NG)
    WCHAR cls[64]{};
    GetClassNameW(hwnd, cls, dimof(cls));
    if (wstr::Eq(WStr(cls), WStr(kFrameClassName))) {
        pw->hasFrame = true;
    }
#endif
    return TRUE;
}

// named like the installed exe or like us, or showing our frame window: a
// renamed portable copy or the static build is as much a SumatraPDF
static bool IsSumatraProcess(HANDLE hProcess, const ProcWindows& pw) {
    if (pw.hasFrame) {
        return true;
    }
    WCHAR path[MAX_PATH]{};
    DWORD n = dimof(path);
    if (!QueryFullProcessImageNameW(hProcess, 0, path, &n)) {
        return false;
    }
    TempStr name = path::GetBaseNameTemp(ToUtf8Temp(WStr(path, (int)n)));
    TempStr selfName = path::GetBaseNameTemp(GetSelfExePathTemp());
    return str::EqI(name, Str(kExeName)) || str::EqI(name, selfName);
}

// A running SteadfastPDF is asked to quit the way File > Exit does, so it saves
// its session first (issue #4291). [CmdExit] over WM_COPYDATA needs 3.6+;
// older versions get WM_CLOSE on their windows. true once it exited.
static bool QuitSumatra(HANDLE hProcess, DWORD pid) {
    ProcWindows pw;
    pw.pid = pid;
    EnumWindows(CollectProcWindows, (LPARAM)&pw);
    if (len(pw.hwnds) == 0 || !IsSumatraProcess(hProcess, pw)) {
        return false;
    }

    WStr cmd = WStrL(L"[CmdExit]");
    COPYDATASTRUCT cds{};
    cds.dwData = kCopyDataDdeW;
    cds.cbData = (DWORD)((len(cmd) + 1) * sizeof(WCHAR));
    cds.lpData = (void*)cmd.s;
    bool accepted = false;
    for (HWND hwnd : pw.hwnds) {
        DWORD_PTR res = 0;
        SendMessageTimeoutW(hwnd, WM_COPYDATA, 0, (LPARAM)&cds, SMTO_ABORTIFHUNG, kQuitRequestTimeoutMs, &res);
        if (res) {
            accepted = true;
            break;
        }
    }
    logf("QuitSumatra: pid %d, %d windows, [CmdExit] %s\n", (int)pid, len(pw.hwnds),
         accepted ? StrL("accepted") : StrL("ignored, sending WM_CLOSE"));
    if (!accepted) {
        for (HWND hwnd : pw.hwnds) {
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        }
    }
    return WaitForSingleObject(hProcess, kTenSecondsInMs) == WAIT_OBJECT_0;
}

bool KillProcWithId(DWORD processId, bool waitUntilTerminated) {
    logf("KillProcWithId(processId=%d)\n", (int)processId);
    BOOL inheritHandle = FALSE;
    DWORD dwAccess = PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_TERMINATE | SYNCHRONIZE;
    AutoCloseHandle hProcess = OpenProcess(dwAccess, inheritHandle, processId);
    if (!hProcess.IsValid()) {
        return false;
    }

    if (QuitSumatra(hProcess, processId)) {
        return true;
    }

    BOOL killed = TerminateProcess(hProcess, 0);
    if (!killed) {
        return false;
    }

    if (waitUntilTerminated) {
        WaitForSingleObject(hProcess, kTenSecondsInMs);
    }

    return true;
}

// clang-format off
static Str readableProcessNames[] = {
    Str(), Str(), // to be filled with our process
    StrL("prevhost.exe"), StrL("Windows Explorer"),
    StrL("dllhost.exe"), StrL("Windows Explorer")
};

Str ReadableProcName(Str procPath) {
    readableProcessNames[0] = Str(kExeName);
    readableProcessNames[1] = StrL(kAppName);
    TempStr procName = path::GetBaseNameTemp(procPath);
    for (size_t i = 0; i < dimof(readableProcessNames); i += 2) {
        if (str::EqI(procName, readableProcessNames[i])) {
            return readableProcessNames[i + 1];
        }
    }
    return procName;
}

PreviousInstallationInfo gPrevInstall;

Flags gCliNew;

bool HasPreviousInstall() {
    bool hasPrev = (gPrevInstall.typ != PreviousInstallationType::None);
    logf("HasPreviousInstall(): hasPrev: %d\n", hasPrev);
    return hasPrev;
}

constexpr const char* kLogFileName = "steadfastpdf-install-log.txt";

// caller has to free()
Str GetInstallerLogPath() {
    TempStr dir = GetTempDirTemp();
    if (len(dir) == 0) {
        return str::Dup(Str(kLogFileName));
    }
    return path::Join(dir, Str(kLogFileName));
}

void ClearReadOnly(Str path) {
    DWORD attrs = file::GetAttributes(path);
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY)) {
        logf("  clearing READONLY on '%s'\n", path);
        file::SetAttributes(path, attrs & ~FILE_ATTRIBUTE_READONLY);
    }
}

bool IsDiskFullError(DWORD err) {
    return err == ERROR_DISK_FULL || err == ERROR_HANDLE_DISK_FULL;
}

void CopySettingsFile(Flags* cli) {
    log(StrL("CopySettingsFile()\n"));
    // Settings moved from %APPDATA% to %LOCALAPPDATA% in 3.2; copy from the old location on upgrade.

    // seen a crash when running elevated
    TempStr srcDir = cli->installFromPortable ? GetSelfExeDirTemp() : GetSpecialFolderTemp(CSIDL_APPDATA, false);
    if (len(srcDir) == 0) {
        return;
    }
    TempStr dstDir = GetSpecialFolderTemp(CSIDL_LOCAL_APPDATA, false);
    if (len(dstDir) == 0) {
        return;
    }

    if (!cli->installFromPortable) {
        srcDir = path::JoinTemp(srcDir, StrL(kAppName));
    }
    dstDir = path::JoinTemp(dstDir, StrL(kAppName));
    TempStr prefsFileName = GetSettingsFileNameTemp();
    TempStr srcPath = path::JoinTemp(srcDir, prefsFileName);
    TempStr dstPath = path::JoinTemp(dstDir, prefsFileName);
    if (cli->installFromPortable && (!file::Exists(srcPath) || !dir::CreateAll(dstDir))) {
        return;
    }

    // don't over-write
    bool failIfExists = true;
    // don't care if it fails or not
    file::Copy(dstPath, srcPath, failIfExists);
    logf("  copied '%s' to '%s'\n", srcPath, dstPath);
}

static bool CreateAppShortcut(int csidl, Str installedExePath) {
    TempStr shortcutPath = GetShortcutPathTemp(csidl);
    if (len(shortcutPath) == 0) {
        log(StrL("CreateAppShortcut() failed\n"));
        return false;
    }
    logf("CreateAppShortcut(csidl=%d), path=%s\n", csidl, shortcutPath);
    return CreateShortcut(shortcutPath, installedExePath);
}

// https://docs.microsoft.com/en-us/windows/win32/shell/csidl
// CSIDL_COMMON_DESKTOPDIRECTORY - files and folders on desktop for all users. C:\Documents and Settings\All
// Users\Desktop
// CSIDL_COMMON_PROGRAMS - Programs item in Start menu for all users, C:\Documents and Settings\All Users\Start
// Menu\Programs
// CSIDL_DESKTOP - virtual folder, desktop for current user
// CSIDL_PROGRAMS - Programs item in Start menu for current user. Settings\username\Start Menu\Programs
static int shortcutDirs[] = {CSIDL_COMMON_DESKTOPDIRECTORY, CSIDL_COMMON_PROGRAMS, CSIDL_DESKTOP, CSIDL_PROGRAMS};

void CreateAppShortcuts(bool forAllUsers, bool withDesktop, Str installedExePath) {
    logf("CreateAppShortcuts(forAllUsers=%d, withDesktop=%d)\n", (int)forAllUsers, (int)withDesktop);
    size_t start = forAllUsers ? 0 : 2;
    size_t end = forAllUsers ? 2 : dimof(shortcutDirs);
    for (size_t i = start; i < end; i++) {
        int csidl = shortcutDirs[i];
        bool isDesktop = csidl == CSIDL_COMMON_DESKTOPDIRECTORY || csidl == CSIDL_DESKTOP;
        if (isDesktop && !withDesktop) {
            continue;
        }
        CreateAppShortcut(csidl, installedExePath);
    }
}

static void RemoveShortcutFile(int csidl) {
    TempStr path = GetShortcutPathTemp(csidl);
    if (len(path) == 0 || !file::Exists(path)) {
        return;
    }
    file::Delete(path);
    logf("RemoveShortcutFile: deleted '%s'\n", path);
}

// those are shortcuts created by versions before 3.4
static int shortcutDirsPre34[] = {CSIDL_COMMON_PROGRAMS, CSIDL_PROGRAMS, CSIDL_DESKTOP};

// those are shortcuts created by versions 3.4 through 3.6
static int shortcutDirs34To36[] = {CSIDL_COMMON_DESKTOPDIRECTORY, CSIDL_COMMON_STARTMENU, CSIDL_DESKTOP,
                                   CSIDL_STARTMENU};

// Installer.cpp
void RemoveAppShortcuts() {
    for (int csidl : shortcutDirs) {
        RemoveShortcutFile(csidl);
    }
    for (int csidl : shortcutDirsPre34) {
        RemoveShortcutFile(csidl);
    }
    for (int csidl : shortcutDirs34To36) {
        RemoveShortcutFile(csidl);
    }
}

Str GetEnvRegKey(bool allUsers) {
    if (allUsers) {
        return StrL(R"(SYSTEM\CurrentControlSet\Control\Session Manager\Environment)");
    }
    return StrL("Environment");
}

void AddInstallDirToPath(bool allUsers, Str installDir) {
    HKEY root = allUsers ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    Str keyName = GetEnvRegKey(allUsers);
    TempStr currPath = ReadRegStrTemp(root, keyName, StrL("Path"));
    // check if installDir is already in PATH (case-insensitive)
    if (currPath && IsDirInPath(currPath, installDir)) {
        logf("AddInstallDirToPath: '%s' already in PATH\n", installDir);
        return;
    }
    str::Builder newPath;
    if (len(currPath) > 0) {
        newPath.Append(currPath);
        if (newPath.LastChar() != ';') {
            newPath.Append(StrL(";"));
        }
    }
    newPath.Append(installDir);

    if (!WriteRegExpandSz(root, keyName, StrL("Path"), ToStr(newPath))) {
        return;
    }
    logf("AddInstallDirToPath: added '%s' to PATH\n", installDir);
    // notify other processes that environment has changed
    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, (LPARAM)L"Environment", SMTO_ABORTIFHUNG, 5000, nullptr);
}

// in pre-release the window is wider to accommodate bigger version number
// TODO: instead of changing size of the window, change how we draw version number
int GetInstallerWinDx() {
    if (gIsPreReleaseBuild) {
        return 492;
    }
    return 420;
}

TempStr GetInstalledExePathTemp(Flags* cli) {
    TempStr dir = cli->installDir;
    return path::JoinTemp(dir, Str(kExeName));
}

void StartSumatra() {
    TempStr exePath = GetInstalledExePathTemp(&gCliNew);
    RunNonElevated(exePath);
}

TempStr GetDefaultInstallationDirTemp(bool forAllUsers, bool ignorePrev) {
    logf("GetDefaultInstallationDir(forAllUsers=%d, ignorePrev=%d)\n", (int)forAllUsers, (int)ignorePrev);

    Str dirPrevInstall = gPrevInstall.installationDir;

    if (dirPrevInstall && !ignorePrev) {
        logf("  using %s from previous install\n", dirPrevInstall);
        return dirPrevInstall;
    }

    if (forAllUsers) {
        TempStr dirAll = GetSpecialFolderTemp(CSIDL_PROGRAM_FILES, false);
        TempStr dir = path::JoinTemp(dirAll, StrL(kAppName));
        logf("  using '%s' from GetSpecialFolderTemp(CSIDL_PROGRAM_FILES)\n", dir);
        return dir;
    }

    // %APPLOCALDATA%\SteadfastPDF
    TempStr dirUser = GetSpecialFolderTemp(CSIDL_LOCAL_APPDATA, false);
    TempStr dir = path::JoinTemp(dirUser, StrL(kAppName));
    logf("  using '%s' from GetSpecialFolderTemp(CSIDL_LOCAL_APPDATA)\n", dir);
    return dir;
}

// The directory to show after "Install for all users" was toggled: only the
// default of the previous state is swapped for the default of the new one,
// a directory the user typed stays (issue #4291)
TempStr InstallDirForAllUsersTemp(Str current, bool forAllUsers) {
    TempStr prevDefault = GetDefaultInstallationDirTemp(!forAllUsers, true);
    if (len(current) > 0 && !str::EqI(current, prevDefault)) {
        return str::DupTemp(current);
    }
    return GetDefaultInstallationDirTemp(forAllUsers, true);
}

static TempStr GetUninstallerPathInTemp() {
    WCHAR tempDir[MAX_PATH + 14]{};
    DWORD res = ::GetTempPathW(dimof(tempDir), tempDir);
    ReportIf(res == 0 || res >= dimof(tempDir));
    TempStr dirA = ToUtf8Temp(tempDir);
    return path::JoinTemp(dirA, StrL("Sumatra-Uninstaller.exe"));
}

// %SystemRoot%\Temp, used instead of the per-user temp directory for the
// elevated copy. A file an elevated process creates there is owned by
// Administrators, so a non-elevated process running as the same user can't
// swap it for something else before we launch it.
static TempStr GetUninstallerPathInSystemTemp() {
    WCHAR winDir[MAX_PATH]{};
    UINT n = GetWindowsDirectoryW(winDir, dimof(winDir));
    if (n == 0 || n >= dimof(winDir)) {
        return {};
    }
    TempStr dir = path::JoinTemp(ToUtf8Temp(winDir), StrL("Temp"));
    return path::JoinTemp(dir, StrL("Sumatra-Uninstaller.exe"));
}

// to be able to delete installation directory we must copy
// ourselves to temp directory and re-launch
void RelaunchMaybeElevatedFromTempDirectory(Flags* cli) {
    log(StrL("RelaunchMaybeElevatedFromTempDirectory()\n"));
    if (gIsDebugBuild) {
        // for easier debugging, debug build doesn't need
        // to be copied / re-launched
        return;
    }

    TempStr ownPath = GetSelfExePathTemp();
    // TODO: should extract cmd-line from GetCommandLineW() by skipping the first
    // item, which is path to the executable
    str::Builder cmdLine;
    cmdLine.Append(StrL("-uninstall"));
    if (cli->silent) {
        cmdLine.Append(StrL(" -silent"));
    }
    if (cli->log) {
        cmdLine.Append(StrL(" -log"));
    }
    if (cli->allUsers) {
        cmdLine.Append(StrL(" -all-users"));
    }
    Str cl = ToStr(cmdLine);

    if (cli->allUsers) {
        if (!IsProcessRunningElevated()) {
            // Elevate the installed executable directly. Copying it to a
            // user-writable temporary path before elevation would let another
            // process replace it between the copy and ShellExecute.
            logf("LaunchElevated('%s', '%s')\n", ownPath, cl);
            bool okElev = LaunchElevated(ownPath, cl);
            if (!okElev) {
                logf("LaunchElevated() failed to launch '%s' '%s'\n", ownPath, cl);
                LogLastError();
            } else {
                logf("LaunchElevated() launched '%s' '%s' ok!\n", ownPath, cl);
            }
            ::ExitProcess(0);
        }

        // Elevated, but still running out of the directory we're about to
        // delete. Windows keeps a running image's file open, so dir::RemoveAll()
        // fails on our own exe and leaves the whole installation directory
        // behind (issue #5904). Re-launch from somewhere else first.
        //
        // Not the per-user temp directory: a copy there can be swapped for
        // something else before it runs, which is the elevation hole that
        // launching the installed exe directly closed. Use %SystemRoot%\Temp,
        // where a non-elevated process can create a file but cannot list the
        // directory or delete what's in it.
        //
        // "Can create" is enough for an attacker to plant a file at our path
        // ahead of time and keep write access to it through CREATOR OWNER, so
        // getting the directory right isn't sufficient on its own:
        //  - delete anything already there (we're elevated, they can't)
        //  - copy with dontOverwrite, so we only continue if we created it
        //  - hold it open denying writers while we launch it
        TempStr sysTempPath = GetUninstallerPathInSystemTemp();
        if (str::IsEmptyOrWhiteSpace(sysTempPath) || str::EqI(sysTempPath, ownPath)) {
            log(StrL("  already running from the system temp dir (or couldn't find it)\n"));
            return;
        }
        file::Delete(sysTempPath);
        logf("  copying uninstaller '%s' to '%s'\n", ownPath, sysTempPath);
        if (!file::Copy(sysTempPath, ownPath, true)) {
            // best effort: uninstalling from the install dir still removes the
            // registry entries and most files, it just can't remove the folder
            logf("  failed to copy uninstaller to '%s', uninstalling in place\n", sysTempPath);
            return;
        }
        // deny writers for as long as the path is a launch target
        HANDLE hLock = CreateFileW(CWStrTemp(sysTempPath), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                   FILE_ATTRIBUTE_NORMAL, nullptr);
        logf("LaunchProcessWithCmdLine('%s' '%s')\n", sysTempPath, cl);
        HANDLE hElev = LaunchProcessWithCmdLine(sysTempPath, cl);
        if (hLock != INVALID_HANDLE_VALUE) {
            CloseHandle(hLock);
        }
        if (!hElev) {
            logf("LaunchProcessWithCmdLine() failed to launch '%s' '%s'\n", sysTempPath, cl);
            LogLastError();
            // the copy never ran, so keep going here rather than doing nothing
            return;
        }
        logf("LaunchProcessWithCmdLine() launched '%s' '%s' ok!\n", sysTempPath, cl);
        ::ExitProcess(0);
    }

    TempStr installerTempPath = GetUninstallerPathInTemp();
    if (str::EqI(installerTempPath, ownPath)) {
        log(StrL("  already running from temp dir\n"));
        return;
    }
    logf("  copying installer '%s' to '%s'\n", ownPath, installerTempPath);
    bool ok = file::Copy(installerTempPath, ownPath, false);
    if (!ok) {
        logf("  failed to copy installer\n");
        return;
    }
    logf("LaunchProcessWithCmdLine('%s' '%s')\n", installerTempPath, cl);
    HANDLE h = LaunchProcessWithCmdLine(installerTempPath, cl);
    if (!h) {
        logf("LaunchProcessWithCmdLine() failed to launch '%s' '%s'\n", installerTempPath, cl);
        LogLastError();
    } else {
        logf("LaunchProcessWithCmdLine() launched '%s' '%s' ok!\n", installerTempPath, cl);
    }
    ::ExitProcess(0);
}

static TempStr GetSystem32PathTemp(Str exeName) {
    WCHAR sysDir[MAX_PATH]{};
    UINT n = GetSystemDirectoryW(sysDir, dimof(sysDir));
    if (n == 0 || n >= dimof(sysDir)) {
        return {};
    }
    return path::JoinTemp(ToUtf8Temp(sysDir), exeName);
}

// A process can't delete its own executable: Windows keeps the image file open
// for as long as it runs, and even a POSIX-semantics unlink
// (FileDispositionInfoEx) is refused with ERROR_ACCESS_DENIED. Something else
// has to do it once we've exited.
//
// That something used to be a batch file written to the per-user temp directory
// and run with cmd.exe. When the uninstaller is elevated that's an escalation:
// a non-elevated process can rewrite the script between our write and cmd.exe
// reading it, and its contents then run as admin. 699acf313 closed that by
// scheduling the delete for the next reboot instead, which is safe but means
// the uninstaller is still sitting there afterwards.
//
// Put the commands on cmd.exe's command line instead. There's no intermediate
// file for anyone to tamper with, cmd.exe comes from System32 by absolute path
// so PATH can't redirect it, and the file goes away seconds after we exit
// rather than at the next boot. Same code path elevated or not.
void InitSelfDelete() {
    log(StrL("InitSelfDelete()\n"));
    TempStr exePath = GetSelfExePathTemp();
    TempStr cmdExe = GetSystem32PathTemp(StrL("cmd.exe"));
    if (str::IsEmptyOrWhiteSpace(cmdExe)) {
        log(StrL("InitSelfDelete(): couldn't find cmd.exe\n"));
        return;
    }
    // ping, not timeout: timeout.exe exits immediately with "Input redirection
    // is not supported" whenever stdin isn't a console, which is exactly what a
    // child of a windowless process gets - the del then ran while we were still
    // running and failed. 3 pings to loopback is ~2s, enough for us to exit.
    TempStr cmdLine = fmt("\"%s\" /C ping -n 3 127.0.0.1 >nul & del \"%s\"", cmdExe, exePath);
    logf("InitSelfDelete(): '%s'\n", cmdLine);
    HANDLE h = LaunchProcessInDir(cmdLine, {}, CREATE_NO_WINDOW);
    if (!h) {
        logf("InitSelfDelete(): failed to launch, scheduling delete for next reboot\n");
        LogLastError();
        MoveFileExW(CWStrTemp(exePath), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
        return;
    }
    CloseHandle(h);
}

void RemoveInstallDirFromPath(bool allUsers, Str installDir) {
    HKEY root = allUsers ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    Str keyName = GetEnvRegKey(allUsers);
    TempStr currPath = ReadRegStrTemp(root, keyName, StrL("Path"));
    if (len(currPath) == 0) {
        return;
    }
    if (!IsDirInPath(currPath, installDir)) {
        logf("RemoveInstallDirFromPath: '%s' not found in PATH\n", installDir);
        return;
    }

    str::Builder newPath;
    StrVec parts;
    Split(&parts, currPath, StrL(";"));
    for (Str entry : parts) {
        // skip empty entries and the one matching installDir (case-insensitive)
        if (len(entry) == 0 || str::EqI(entry, installDir)) {
            continue;
        }
        if (len(newPath) > 0) {
            newPath.Append(StrL(";"));
        }
        newPath.Append(entry);
    }

    if (!WriteRegExpandSz(root, keyName, StrL("Path"), ToStr(newPath))) {
        return;
    }
    logf("RemoveInstallDirFromPath: removed '%s' from PATH\n", installDir);
    // notify other processes that environment has changed
    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, (LPARAM)L"Environment", SMTO_ABORTIFHUNG, 5000, nullptr);
}

TempStr GetInstalledExePathTemp() {
    TempStr dir = gCli->installDir;
    return path::JoinTemp(dir, Str(kExeName));
}

// Copy the running installer to installDir\SteadfastPDF.exe. Retries and uses
// temp+rename like WriteInstallerFileRobust: a single CopyFileW often fails
// with ACCESS_DENIED (AV / Controlled Folder Access) or a sharing race after
// TerminateProcess of the previous instance.
bool CopySelfToDir(Str destDir) {
    logf("CopySelfToDir(%s)\n", destDir);
    TempStr exePath = GetSelfExePathTemp();
    TempStr dstPath = path::JoinTemp(destDir, Str(kExeName));
    TempStr tmpPath = str::JoinTemp(dstPath, StrL(".tmp"));
    DWORD lastErr = 0;

    auto tryDirectCopy = [&]() -> bool {
        ClearReadOnly(dstPath);
        BOOL ok = CopyFileW(CWStrTemp(exePath), CWStrTemp(dstPath), FALSE);
        if (!ok) {
            lastErr = GetLastError();
            logf("  CopyFileW('%s' -> '%s') failed lastError=%u\n", exePath, dstPath, lastErr);
            LogLastError(lastErr);
            return false;
        }
        return true;
    };

    auto tryTempCopyRename = [&]() -> bool {
        ClearReadOnly(tmpPath);
        file::Delete(tmpPath);
        BOOL ok = CopyFileW(CWStrTemp(exePath), CWStrTemp(tmpPath), FALSE);
        if (!ok) {
            lastErr = GetLastError();
            logf("  CopyFileW('%s' -> '%s') failed lastError=%u\n", exePath, tmpPath, lastErr);
            LogLastError(lastErr);
            return false;
        }
        ClearReadOnly(dstPath);
        if (!MoveFileExW(CWStrTemp(tmpPath), CWStrTemp(dstPath), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            lastErr = GetLastError();
            logf("  MoveFileExW('%s' -> '%s') failed lastError=%u\n", tmpPath, dstPath, lastErr);
            LogLastError(lastErr);
            file::Delete(tmpPath);
            return false;
        }
        return true;
    };

    for (int attempt = 1; attempt <= 4; attempt++) {
        logf("  attempt %d/4\n", attempt);
        if (tryDirectCopy() || tryTempCopyRename()) {
            // strip zone identifier (if exists) to avoid windows
            // complaining when launching the file
            // https://github.com/sumatrapdfreader/sumatrapdf/issues/1782
            file::DeleteZoneIdentifier(dstPath);
            logf("  copied '%s' to '%s'\n", exePath, dstPath);
            return true;
        }
        int killed = KillProcessesWithModule(dstPath, true);
        logf("  KillProcessesWithModule('%s') killed=%d\n", dstPath, killed);
        if (file::Exists(dstPath)) {
            ClearReadOnly(dstPath);
            bool delOk = file::Delete(dstPath);
            logf("  Delete('%s') => %d\n", dstPath, (int)delOk);
            if (!delOk) {
                LogLastError();
            }
        }
        file::Delete(tmpPath);
        if (attempt < 4) {
            DWORD sleepMs = 300u * (DWORD)attempt;
            logf("  sleep %u ms before retry\n", sleepMs);
            Sleep(sleepMs);
        }
    }

    logf("  failed to copy '%s' to '%s' lastError=%u\n", exePath, dstPath, lastErr);
    if (lastErr == ERROR_ACCESS_DENIED) {
        NotifyFailed(
            Tr("Couldn't copy SteadfastPDF.exe to the installation directory (access denied). "
               "Temporarily disable antivirus or Controlled Folder Access for this folder, "
               "run the installer as administrator, or choose a different install folder. "
               "See https://github.com/Alsweider/SteadfastPDF"));
    } else if (lastErr == ERROR_SHARING_VIOLATION || lastErr == ERROR_LOCK_VIOLATION) {
        NotifyFailed(
            Tr("Couldn't copy SteadfastPDF.exe to the installation directory (file in use). "
               "Close all SteadfastPDF windows and Explorer PDF previews, then try again. "
               "See https://github.com/Alsweider/SteadfastPDF"));
    } else if (IsDiskFullError(lastErr)) {
        NotifyFailed(
            Tr("Not enough free disk space to copy SteadfastPDF.exe to the installation directory.\n\n"
               "Free up space on this drive and try again."));
    } else {
        NotifyFailed(Tr("Couldn't copy SteadfastPDF.exe to the installation directory"));
    }
    return false;
}

bool IsProcessUsingFiles(DWORD procId, Str file1, Str file2) {
    // Note: don't know why procId 0 shows up as using our files
    if (procId == 0 || procId == GetCurrentProcessId()) {
        return false;
    }
    if (len(file1) == 0 && len(file2) == 0) {
        return false;
    }
    AutoCloseHandle snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, procId);
    if (snap == INVALID_HANDLE_VALUE) {
        return false;
    }

    MODULEENTRY32W mod{};
    mod.dwSize = sizeof(mod);
    BOOL cont = Module32FirstW(snap, &mod);
    while (cont) {
        WCHAR* exePathW = mod.szExePath;
        TempStr exePath = ToUtf8Temp(exePathW);
        if (file1 && path::IsSame(file1, exePath)) {
            return true;
        }
        if (file2 && path::IsSame(file2, exePath)) {
            return true;
        }
        cont = Module32NextW(snap, &mod);
    }
    return false;
}

// returns number of killed processes that have a module (exe or dll) with a given
// modulePath
// returns -1 on error, 0 if no matching processes
int KillProcessesWithModule(Str modulePath, bool waitUntilTerminated) {
    logf("KillProcessesWithModule: '%s'\n", modulePath);
    AutoCloseHandle hProcSnapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (INVALID_HANDLE_VALUE == hProcSnapshot) {
        return -1;
    }

    PROCESSENTRY32W pe32;
    pe32.dwSize = sizeof(pe32);
    if (!Process32FirstW(hProcSnapshot, &pe32)) {
        return -1;
    }

    DWORD currPid = GetCurrentProcessId();
    int killCount = 0;
    do {
        if (pe32.th32ProcessID == currPid) {
            continue;
        }
        if (KillProcWithIdAndModule(pe32.th32ProcessID, modulePath, waitUntilTerminated)) {
            logf("  killed process with id %d\n", (int)pe32.th32ProcessID);
            killCount++;
        }
    } while (Process32NextW(hProcSnapshot, &pe32));

    if (killCount > 0) {
        UpdateWindow(FindWindowW(L"Shell_TrayWnd", nullptr));
        UpdateWindow(GetDesktopWindow());
    }
    return killCount;
}

bool KillProcessesUsingInstallation() {
    TempStr dir = GetExistingInstallationDirTemp();
    return KillProcessesUsingInstallationDir(dir);
}

Str gDefaultMsg; // Note: translation, not freeing

static StrVec gProcessesToClose;

void GetPreviousInstallInfo(PreviousInstallationInfo* info) {
    info->installationDir = str::Dup(GetExistingInstallationDirTemp());
    if (len(info->installationDir) == 0) {
        info->typ = PreviousInstallationType::None;
        log(StrL("GetPreviousInstallInfo: not installed\n"));
        return;
    }
    GetPrevInstallShellExt(info);
    TempStr regPathUninst = GetRegPathUninstTemp(StrL(kAppName));
    TempStr dirLM = LoggedReadRegStrTemp(HKEY_LOCAL_MACHINE, regPathUninst, StrL("InstallLocation"));
    TempStr dirCU = LoggedReadRegStrTemp(HKEY_CURRENT_USER, regPathUninst, StrL("InstallLocation"));
    if (dirLM && dirCU) {
        info->typ = PreviousInstallationType::Both;
        info->allUsers = true;
    } else if (dirLM) {
        info->typ = PreviousInstallationType::Machine;
        info->allUsers = true;
    } else {
        info->typ = PreviousInstallationType::User;
        info->allUsers = false;
    }
    // HKCU-only uninstall key can still point at Program Files (broken / partial state).
    // Treat as machine-style so upgrades elevate and write HKLM correctly.
    if (!info->allUsers && IsPathUnderProgramFiles(info->installationDir)) {
        logf("GetPreviousInstallInfo: dir under Program Files with only HKCU key; forcing allUsers\n");
        info->allUsers = true;
    }
    DWORD desktopShortcut = 1;
    HKEY hkey = dirLM ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    if (ReadRegDWORD(hkey, regPathUninst, StrL(kRegDesktopShortcut), desktopShortcut)) {
        info->desktopShortcut = desktopShortcut != 0;
    }
    logf("GetPreviousInstallInfo: desktop shortcut: %d\n", (int)info->desktopShortcut);
    logf("GetPreviousInstallInfo: dir '%s', typ: %d, needsElevation: %d\n", info->installationDir, (int)info->typ,
         (int)info->allUsers);
}

static void SetCloseProcessMsg() {
    int n = len(gProcessesToClose);
    Str procNames = ReadableProcName(gProcessesToClose[0]);
    for (int i = 1; i < n; i++) {
        Str name = ReadableProcName(gProcessesToClose[i]);
        if (i < n - 1) {
            procNames = str::JoinTemp(procNames, StrL(", "), name);
        } else {
            procNames = str::JoinTemp(procNames, StrL(" and "), name);
        }
    }
    TempStr s = fmt(Tr("Close %s to continue.").s, procNames);
    SetMsg(s, kColorMsgFailed);
}

void SetDefaultMsg() {
    SetMsg(gDefaultMsg, kColorMsgWelcome);
}

bool CheckInstallUninstallPossible(bool silent) {
    logf("CheckInstallUninstallPossible(silent=%d)\n", silent);
    KillProcessesUsingInstallation();

    // now determine which processes are using installation files
    // and ask user to close them.
    // shouldn't be necessary given KillProcessesUsingInstallation(), we
    // do it just in case
    gProcessesToClose.Reset();
    ProcessesUsingInstallation(gProcessesToClose);

    bool possible = len(gProcessesToClose) == 0;
    if (possible) {
        SetDefaultMsg();
    } else {
        SetCloseProcessMsg();
        if (!silent) {
            MessageBeep(MB_ICONEXCLAMATION);
        }
    }
    InstallerRepaintNow();
    return possible;
}

// Returns the exit code to leave with: a silent install is scripted, so wait
// for the elevated install and pass on how it went (#6562)
int RestartElevatedForAllUsers(Flags* cli) {
    TempStr exePath = GetSelfExePathTemp();
    TempStr cmdLine = StrL("-run-install-now");
    bool allUsersChecked = InstallerAllUsersChecked();
    bool allUsers = cli->allUsers || allUsersChecked;
    logf("RestartElevatedForAllUsers: cli->allUsers: %d, allUsersChecked: %d, allUsers: %d\n", (int)cli->allUsers,
         (int)allUsersChecked, (int)allUsers);
    if (allUsers) {
        cmdLine = str::JoinTemp(cmdLine, StrL(" -all-users"));
    }
    cmdLine = str::JoinTemp(cmdLine, InstallerShellExtArgsTemp(cli));
    if (cli->noDesktopShortcut) {
        cmdLine = str::JoinTemp(cmdLine, StrL(" -no-desktop-shortcut"));
    }
    if (cli->silent) {
        cmdLine = str::JoinTemp(cmdLine, StrL(" -silent"));
    }
    if (cli->fastInstall) {
        cmdLine = str::JoinTemp(cmdLine, StrL(" -fast-install"));
    }
    if (cli->installFromPortable) {
        cmdLine = str::JoinTemp(cmdLine, StrL(" -install-from-portable"));
    }
    if (cli->log) {
        cmdLine = str::JoinTemp(cmdLine, StrL(" -log"));
    }
    Str dir = cli->installDir;
    // a dir ending in \ must not escape the closing quote
    cmdLine = str::JoinTemp(cmdLine, StrL(" -install-dir "), QuoteCmdLineArgTemp(dir));
    if (cli->silent) {
        // it has finished when we exit, so ours to delete if it's a temp copy
        return RunElevatedAndWait(exePath, cmdLine);
    }
    logf("LaunchElevated('%s', '%s')\n", exePath, cmdLine);
    bool ok = LaunchElevated(exePath, cmdLine);
    if (!ok) {
        logf("LaunchElevated('%s', '%s') failed!\n", exePath, cmdLine);
        LogLastError();
        return 1;
    }
    logf("LaunchElevated() ok!\n");
    KeepTempInstaller();
    return 0;
}

void RemoveInstalledFiles() {
    // can't use GetExistingInstallationDir() anymore because we
    // delete registry entries
    Str dir = gCli->installDir;
    if (len(dir) == 0) {
        log(StrL("RemoveInstalledFiles(): dir is empty\n"));
        return;
    }
    bool ok = dir::RemoveAll(dir);
    logf("RemoveInstalledFiles(): removed dir '%s', ok = %d\n", dir, (int)ok);
}

Str gMsgError;
Flags* gCli = nullptr;

// Kill a process with given <processId> if it has a module (dll or exe) <modulePath>.
// If <waitUntilTerminated> is true, will wait until process is fully killed.
// Returns TRUE if killed a process
bool KillProcWithIdAndModule(DWORD processId, Str modulePath, bool waitUntilTerminated) {
    if (!IsProcWithModule(processId, modulePath)) {
        return false;
    }
    logf("KillProcWithIdAndModule() processId=%d, modulePath=%s\n", processId, modulePath);
    return KillProcWithId(processId, waitUntilTerminated);
}
