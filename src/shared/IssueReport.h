/* Copyright 2026 the SumatraPDF project authors (see AUTHORS file).
   License: GPLv3 */

struct MainWindow;

enum class IssueReportKind {
    Bug,
    Feature
};
struct IssueReportForm {
    IssueReportKind kind = IssueReportKind::Bug;
    Str info;
    ~IssueReportForm();
    void Init(IssueReportKind);
    Str Title() const;
    Str Prompt() const;
};

struct IssueReportResult {
    Str url;
    Str error;
};

bool CanReportIssue();
TempStr OpenIssueReportDraft(const IssueReportForm&, Str subject, Str body);
bool OpenIssueReportUrl(Str url);
Str LastIssueReportUrlForTest();

#if OS_WIN && !defined(SUMATRA_NG)
struct CrashFileUpload {
    Str dumpPath;
    Str crashId;
    StrVec files;
    u8 seed[16]{};

    ~CrashFileUpload();
    bool Load(Str manifest);
};

bool CanUploadCrashFiles();
TempStr StartCrashFileUpload(const CrashFileUpload&, const Vec<int>& selected,
                             const Func1<const IssueReportResult*>& done);
int RunCrashFileDialog(Str manifest);
#endif

// Implemented by each app.
void ShowIssueReportDialog(MainWindow*, IssueReportKind);
TempStr IssueReportDialogTestTemp(Str action, Str arg1, Str arg2, Str arg3);
