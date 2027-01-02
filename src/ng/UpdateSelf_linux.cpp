/* Copyright 2026 the SteadfastPDF project authors (see AUTHORS file).
   License: GPLv3 */

// ng on Linux: installing an update. How depends on how this build was
// packaged, which usr/share/steadfastpdf/package.txt says (written by
// cmd/helper/ng-linux-pkg.ts, next to usr/bin of the running executable):
//
// - AppImage: the new one is downloaded next to $APPIMAGE and renamed over
//   it. The running one keeps its open file, so that's safe while we run.
// - .deb / .rpm / Arch: the system's package manager installs the download,
//   through pkexec, which shows the desktop's password prompt.
//
// Then a relauncher, /bin/sh in its own session as on mac, waits for us to
// exit and starts the new version. The checks of the download (a trusted url,
// its sha256 from the update info) are UpdateCheck.cpp's.

#include "base/Base.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <spawn.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/file.h>
#include "PortableTar.h"
#include <sys/wait.h>
#include <unistd.h>

#include "base/File.h"

#include "Settings.h"
#include "UpdateCheck.h"
#include "UpdateCheckCommon.h"

#include "SumatraLog.h"

extern char** environ;

static const char* kPkexec = "/usr/bin/pkexec";

// the real path of our executable: inside an AppImage, its mount
static TempStr SelfExeRealPathTemp() {
    char buf[PATH_MAX];
    if (!realpath("/proc/self/exe", buf)) {
        return {};
    }
    return str::DupTemp(Str(buf));
}

LinuxPkgKind LinuxSelfPackageKind(TempStr* keyOut) {
    *keyOut = {};
    TempStr exe = SelfExeRealPathTemp();
    if (len(exe) == 0) {
        return LinuxPkgKind::None;
    }
    // <prefix>/usr/bin/steadfastpdf => <prefix>/usr/share/steadfastpdf/package.txt
    TempStr binDir = path::GetDirTemp(exe);
    TempStr infoPath = path::JoinTemp(path::GetDirTemp(binDir), StrL("share/steadfastpdf/package.txt"));
    Str d = file::ReadFile(infoPath);
    if (len(d) == 0) {
        return LinuxPkgKind::None;
    }
    LinuxPkgKind kind = ParseLinuxPackageInfo(d, keyOut);
    str::Free(d);
    // an AppImage only replaces itself when it runs as one
    if (kind == LinuxPkgKind::AppImage && len(Str(getenv("APPIMAGE"))) == 0) {
        kind = LinuxPkgKind::Tar;
    }
    logf("LinuxSelfPackageKind: '%s': kind %d, key '%s'\n", infoPath, (int)kind, *keyOut);
    return kind;
}

static bool IsExecutable(const char* path) {
    return access(path, X_OK) == 0;
}

// what pkexec runs to install a package file; nullptr when the package
// manager isn't there
static const char* PackageManagerFor(LinuxPkgKind kind) {
    switch (kind) {
        case LinuxPkgKind::Deb:
            return "/usr/bin/apt-get";
        case LinuxPkgKind::Rpm:
            return "/usr/bin/dnf";
        case LinuxPkgKind::Arch:
            return "/usr/bin/pacman";
        default:
            return nullptr;
    }
}

bool LinuxCanInstallUpdate(LinuxPkgKind kind) {
    if (kind == LinuxPkgKind::AppImage) {
        Str appImage(getenv("APPIMAGE"));
        if (len(appImage) == 0 || !file::Exists(appImage)) {
            return false;
        }
        // written next to it, then renamed over it
        TempStr dir = path::GetDirTemp(appImage);
        return access(appImage.s, W_OK) == 0 && access(dir.s, W_OK) == 0;
    }
    const char* pm = PackageManagerFor(kind);
    return pm && IsExecutable(pm) && IsExecutable(kPkexec);
}

// AppImage: a hidden file next to $APPIMAGE, so replacing it is a rename on
// the same file system. A package: in a directory only we can write to, so
// nothing can swap the file between our sha256 check and the install
TempStr LinuxUpdateDownloadPathTemp(LinuxPkgKind kind, Str url) {
    if (kind == LinuxPkgKind::AppImage) {
        Str appImage(getenv("APPIMAGE"));
        if (len(appImage) == 0) {
            return {};
        }
        TempStr tmpl = path::JoinTemp(path::GetDirTemp(appImage), StrL(".SteadfastPDF-update-XXXXXX"));
        int fd = mkstemp(tmpl.s);
        if (fd < 0) {
            logf("LinuxUpdateDownloadPathTemp: mkstemp('%s') failed\n", tmpl);
            return {};
        }
        close(fd);
        return tmpl;
    }
    Str tmpDir(getenv("TMPDIR"));
    if (len(tmpDir) == 0) {
        tmpDir = StrL("/tmp");
    }
    TempStr tmpl = path::JoinTemp(tmpDir, StrL("steadfastpdf-update-XXXXXX"));
    if (!mkdtemp(tmpl.s)) {
        logf("LinuxUpdateDownloadPathTemp: mkdtemp('%s') failed\n", tmpl);
        return {};
    }
    // the package manager wants the file's own name (and extension)
    Str name = path::GetBaseNameTemp(url);
    if (len(name) == 0 || str::StartsWith(name, StrL("."))) {
        name = StrL("update");
    }
    return path::JoinTemp(tmpl, name);
}

void LinuxDeleteUpdateDownload(Str path) {
    if (len(path) == 0) {
        return;
    }
    file::Delete(path);
    // the private directory a package was downloaded into
    TempStr dir = path::GetDirTemp(path);
    if (str::StartsWith(path::GetBaseNameTemp(dir), StrL("steadfastpdf-update-"))) {
        rmdir(dir.s);
    }
}

bool LinuxReplaceAppImage(Str newPath) {
    Str appImage(getenv("APPIMAGE"));
    if (len(appImage) == 0 || len(newPath) == 0) {
        UpdateErrorSet(StrL("Not running from an AppImage."));
        return false;
    }
    if (chmod(newPath.s, 0755) != 0) {
        UpdateErrorSet(fmt("Couldn't make '%s' executable: %s.", newPath, Str(strerror(errno))));
        return false;
    }
    if (rename(newPath.s, appImage.s) != 0) {
        UpdateErrorSet(fmt("Couldn't replace '%s': %s.", appImage, Str(strerror(errno))));
        return false;
    }
    logf("LinuxReplaceAppImage: replaced '%s'\n", appImage);
    return true;
}

// the exit status of argv, or -1 when it couldn't run
static int RunAndWait(const char* const* argv) {
    pid_t pid = 0;
    if (posix_spawn(&pid, argv[0], nullptr, nullptr, (char* const*)argv, environ) != 0) {
        logf("RunAndWait: posix_spawn of '%s' failed\n", Str(argv[0]));
        return -1;
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            return -1;
        }
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

// blocks until the install is done; run it on a worker thread. 0 is success;
// pkexec answers 126 when the password prompt was dismissed and 127 when not
// authorized
int LinuxRunPackageInstall(LinuxPkgKind kind, Str pkgPath) {
    const char* pm = PackageManagerFor(kind);
    if (!pm) {
        return -1;
    }
    int res = -1;
    if (kind == LinuxPkgKind::Deb) {
        // pkexec starts with an empty environment: without a terminal debconf
        // would otherwise try to ask questions
        const char* argv[] = {kPkexec,   "/usr/bin/env", "DEBIAN_FRONTEND=noninteractive", pm, "install", "-y",
                              pkgPath.s, nullptr};
        res = RunAndWait(argv);
    } else if (kind == LinuxPkgKind::Rpm) {
        const char* argv[] = {kPkexec, pm, "install", "-y", pkgPath.s, nullptr};
        res = RunAndWait(argv);
    } else {
        const char* argv[] = {kPkexec, pm, "-U", "--noconfirm", pkgPath.s, nullptr};
        res = RunAndWait(argv);
    }
    logf("LinuxRunPackageInstall: '%s' installing '%s': %d\n", Str(pm), pkgPath, res);
    return res;
}

// what to start after the update: the replaced AppImage, or the installed
// package's executable (the same path as ours)
TempStr LinuxRelaunchPathTemp(LinuxPkgKind kind) {
    if (kind == LinuxPkgKind::AppImage) {
        return str::DupTemp(Str(getenv("APPIMAGE")));
    }
    return SelfExeRealPathTemp();
}

bool LinuxStartRelauncher(Str exePath) {
    if (len(exePath) == 0) {
        return false;
    }
    // $1 our pid, $2 what to start once we're gone. Gives up after a minute
    const char* script =
        "i=0\n"
        "while kill -0 \"$1\" 2>/dev/null; do\n"
        "  i=$((i + 1))\n"
        "  if [ \"$i\" -gt 300 ]; then exit 1; fi\n"
        "  sleep 0.2\n"
        "done\n"
        "exec \"$2\"\n";
    TempStr pid = fmt("%d", (int)getpid());
    const char* shArgv[] = {"/bin/sh", "-c", script, "sh", pid.s, exePath.s, nullptr};
    // its own session, so our exit doesn't signal it; none of our files
    posix_spawnattr_t attr;
    posix_spawn_file_actions_t fa;
    posix_spawnattr_init(&attr);
    posix_spawn_file_actions_init(&fa);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSID);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addclosefrom_np(&fa, 3);
    pid_t child = 0;
    int err = posix_spawn(&child, shArgv[0], &fa, &attr, (char* const*)shArgv, environ);
    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&attr);
    if (err != 0) {
        UpdateErrorSet(fmt("Couldn't start the helper that restarts SteadfastPDF: %s.", Str(strerror(err))));
        return false;
    }
    logf("LinuxStartRelauncher: will start '%s' after exit\n", exePath);
    return true;
}

// Only our unprivileged, unpacked x86-64 distribution is eligible. A
// package-manager install, system prefix or shared writable bin stays manual.
bool LinuxCanUpdateTar() {
#if !defined(__x86_64__)
    return false;
#else
    TempStr key;
    if (getuid() == 0 || geteuid() != getuid() || getgid() != getegid() ||
        LinuxSelfPackageKind(&key) != LinuxPkgKind::Tar || !str::Eq(key, StrL("tar-x86_64"))) {
        return false;
    }
    TempStr exe = SelfExeRealPathTemp();
    if (!str::EndsWith(exe, StrL("/usr/bin/steadfastpdf")) || str::StartsWith(exe, StrL("/usr/"))) {
        return false;
    }
    struct stat disk{}, live{};
    if (lstat(exe.s, &disk) || stat("/proc/self/exe", &live) || !S_ISREG(disk.st_mode) ||
        disk.st_uid != getuid() || disk.st_nlink != 1 || disk.st_dev != live.st_dev || disk.st_ino != live.st_ino ||
        (disk.st_mode & (S_ISUID | S_ISGID | 0022)) || access(exe.s, W_OK | X_OK)) {
        return false;
    }
    TempStr dir = path::GetDirTemp(exe);
    for (int i = 0; i < 3; i++) {
        struct stat st{};
        if (lstat(dir.s, &st) || !S_ISDIR(st.st_mode) || st.st_uid != getuid() ||
            (st.st_mode & 0022) || access(dir.s, W_OK | X_OK)) {
            return false;
        }
        dir = path::GetDirTemp(dir);
    }
    return true;
#endif
}

// Called by the download worker with the very bytes whose digest matched.
// No name from the archive ever becomes an output path.
Str LinuxStageTar(Str data, Str tag) {
    if (!LinuxCanUpdateTar() || len(tag) < 2 || tag.s[0] != 'v') {
        return {};
    }
    TempStr dir = path::GetDirTemp(SelfExeRealPathTemp());
    TempStr dest = path::JoinTemp(dir, StrL(".steadfastpdf-new-XXXXXX"));
    int fd = mkostemp(dest.s, O_CLOEXEC);
    if (fd < 0) {
        return {};
    }
    FILE* out = fdopen(fd, "wb");
    bool ok = out && ExtractPortableTar(data.s, len(data), tag.s + 1, out) &&
              fflush(out) == 0 && fsync(fd) == 0;
    if (out) {
        ok = fclose(out) == 0 && ok;
    } else {
        close(fd);
    }
    if (!ok) {
        unlink(dest.s);
        return {};
    }
    return str::Dup(dest);
}

static int updateLock = -1;
static int stagedFd = -1;
static Str stagedPath;
static Str readerPath;

bool LinuxArmTarUpdate(Str stage) {
    if (updateLock >= 0 || !LinuxCanUpdateTar()) {
        return false;
    }
    TempStr exe = SelfExeRealPathTemp();
    if (!str::Eq(path::GetDirTemp(stage), path::GetDirTemp(exe)) ||
        !str::StartsWith(path::GetBaseNameTemp(stage), StrL(".steadfastpdf-new-"))) {
        return false;
    }
    int lock = open(exe.s, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    int fd = open(stage.s, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    struct stat st{}, old{};
    if (lock < 0 || fd < 0 || flock(lock, LOCK_EX | LOCK_NB) || fstat(lock, &old) || fstat(fd, &st) ||
        !S_ISREG(st.st_mode) || st.st_uid != getuid() || st.st_nlink != 1 ||
        (st.st_mode & 0777) != 0600 || fchmod(fd, old.st_mode & 0755) || !LinuxCanUpdateTar()) {
        if (lock >= 0) close(lock);
        if (fd >= 0) close(fd);
        return false;
    }
    updateLock = lock;
    stagedFd = fd;
    stagedPath = str::Dup(stage);
    readerPath = str::Dup(exe);
    return true;
}

// The instance server and all document windows are already closed. An atomic
// exchange leaves the previous executable available until spawn succeeds.
void LinuxFinishTarUpdate() {
    if (updateLock < 0) {
        return;
    }
    bool keepBackup = false;
    struct stat a{}, b{}, c{}, d{};
    if (!fstat(updateLock, &a) && !lstat(readerPath.s, &b) && !fstat(stagedFd, &c) && !lstat(stagedPath.s, &d) &&
        a.st_dev == b.st_dev && a.st_ino == b.st_ino && c.st_dev == d.st_dev && c.st_ino == d.st_ino &&
        a.st_nlink == 1 && c.st_nlink == 1 &&
        renameat2(AT_FDCWD, readerPath.s, AT_FDCWD, stagedPath.s, RENAME_EXCHANGE) == 0) {
        char* args[] = {readerPath.s, nullptr};
        pid_t child = 0;
        posix_spawn_file_actions_t actions;
        bool started = false;
        if (!posix_spawn_file_actions_init(&actions)) {
            started = !posix_spawn_file_actions_addclosefrom_np(&actions, 3) &&
                      !posix_spawn(&child, readerPath.s, &actions, nullptr, args, environ);
            posix_spawn_file_actions_destroy(&actions);
        }
        if (!started) {
            keepBackup = renameat2(AT_FDCWD, readerPath.s, AT_FDCWD, stagedPath.s, RENAME_EXCHANGE) != 0;
        }
    }
    if (!keepBackup && !lstat(stagedPath.s, &d) &&
        ((d.st_dev == c.st_dev && d.st_ino == c.st_ino) || (d.st_dev == a.st_dev && d.st_ino == a.st_ino))) {
        unlink(stagedPath.s);
    }
    close(stagedFd);
    close(updateLock);
    updateLock = stagedFd = -1;
    str::FreePtr(&stagedPath);
    str::FreePtr(&readerPath);
}
