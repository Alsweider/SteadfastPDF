/* Copyright 2026 the SteadfastPDF project authors.
   License: GPLv3 */

#if OS_WIN
#include <RestartManager.h>

// A command-line match is necessary, but not sufficient: the updater also
// verifies the actual system executable, user, session and process identity.
inline bool IsThumbnailCacheCommandLine(const WCHAR* commandLine) {
    if (!commandLine || !*commandLine) return false;
    int argc = 0;
    WCHAR** argv = CommandLineToArgvW(commandLine, &argc);
    if (!argv) return false;
    bool ok = argc == 2 &&
              _wcsicmp(argv[1], L"/Processid:{AB8902B4-09CA-4BB6-B78D-A8F59079A8D5}") == 0;
    LocalFree(argv);
    return ok;
}

inline bool SameUpgradeProcess(const RM_UNIQUE_PROCESS& a, const RM_UNIQUE_PROCESS& b) {
    return a.dwProcessId != 0 && a.dwProcessId == b.dwProcessId &&
           CompareFileTime(&a.ProcessStartTime, &b.ProcessStartTime) == 0;
}
#endif
