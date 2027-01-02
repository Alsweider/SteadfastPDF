/* Copyright 2022 the SumatraPDF project authors (see AUTHORS file).
   License: Simplified BSD (see COPYING.BSD) */

constexpr const char* kSumatraWindowTitle = "SteadfastPDF";

// those are defined in SumatraConfig.cpp
// those are set based on various pre-processor defines
// but we prefer to use variables. this way ensure
// the code compiles
extern bool gIsDebugBuild;
extern bool gIsAsanBuild;
extern bool gIsPreReleaseBuild;
extern bool gIsStoreBuild;
extern bool gDisableDocumentRestrictions;
// set by -for-testing cmd-line flag, used for ad-hoc testing by humans
// or agents. Always starts a new instance, doesn't restore a session and
// doesn't save settings
extern bool gForTesting;
TempStr BuiltOnDate();
void SetSendMeAFileOverrides(Str url, Str apiKey);
Str SendMeAFileUrl();
TempStr SendMeAFileUploadKeyTemp();
extern Str currentVersion; // e.g. "0.1.0-alpha.3"
extern Str currentVersionKey; // numeric ordering key for release updates; empty for development builds
extern Str gitCommitId;

constexpr const char* kExeName = "SteadfastPDF.exe";

int GetAppIconID();
