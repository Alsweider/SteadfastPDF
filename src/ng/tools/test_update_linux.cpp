/* Copyright 2027 the SteadfastPDF project authors. License: GPLv3 */

// Linked only into test_util. The Python driver runs a disposable copy
// from the package layout, never the build tree or an installed reader.
#include "base/Base.h"
#include "base/File.h"
#include "Settings.h"
#include "UpdateCheck.h"
#include "UpdateCheckCommon.h"

#include <sys/stat.h>
#include <unistd.h>

// UpdateCheck.cpp normally reports these errors in the reader UI.
void UpdateErrorSet(Str msg) {
    fprintf(stderr, "%.*s\n", (int)len(msg), msg.s);
}

int TestLinuxTarUpdate(Str mode, Str packagePath, Str tag) {
    if (str::Eq(mode, StrL("shared"))) {
        return LinuxCanUpdateTar() ? 1 : 0;
    }
    Str data = file::ReadFile(packagePath);
    defer { str::Free(data); };
    Str stage = LinuxStageTar(data, tag);
    defer { str::Free(stage); };
    if (len(stage) == 0) {
        fprintf(stderr, "Could not stage the packaged reader\n");
        return 1;
    }
    if (str::Eq(mode, StrL("cancel"))) {
        return unlink(stage.s) == 0 ? 0 : 1;
    }
    if (str::Eq(mode, StrL("locked"))) {
        return !LinuxArmTarUpdate(stage) && unlink(stage.s) == 0 ? 0 : 1;
    }
    bool rollback = str::Eq(mode, StrL("rollback"));
    if ((!rollback && !str::Eq(mode, StrL("apply"))) || !LinuxArmTarUpdate(stage)) {
        return 1;
    }
    // Force EACCES from the real posix_spawn after the atomic exchange.
    if (rollback && chmod(stage.s, 0600) != 0) {
        return 1;
    }
    LinuxFinishTarUpdate();
    return 0;
}
