/* Copyright 2022 the SumatraPDF project authors (see AUTHORS file).
   License: GPLv3 */

/* enum from windowState */
enum {
    WIN_STATE_NORMAL = 1, /* use remembered position and size */
    WIN_STATE_MAXIMIZED,  /* ignore position and size, maximize the window */
    WIN_STATE_FULLSCREEN,
    WIN_STATE_MINIMIZED,
};

extern bool gDontSaveSettings;
extern bool gAppQuitting;

extern Vec<SessionData*>* gInitialSessionData;
extern int gInitialSessionDataGen;
extern void (*gRememberSessionStateFn)();

struct PlatformFont;
class EngineBase;

TempStr GetSettingsPathTemp();
TempStr GetSettingsFileNameTemp();

// Set the effective process policy once, before policy initialization or any
// reader startup network work. The preference itself is restart-only.
void InitializeOfflineModeFromPrefs();
bool LoadSettings();
enum class SettingsRecoveryResult : u8 { Ok, Busy, Unavailable, Failed, Unverified };
FILETIME SettingsRecoveryTime();
TempStr SettingsRecoveryPromptText(FILETIME time);
Str SettingsRecoveryErrorMessage(SettingsRecoveryResult result);
bool CanOfferSettingsRecovery();
SettingsRecoveryResult CheckSettingsRecoveryExclusive();
// Restore succeeds only when an exclusive profile lock is held. On success
// the caller must exit without any further settings writes.
SettingsRecoveryResult ResolveSettingsRecovery(bool restore, FILETIME expectedTime);
void OpenSettingsFile();
void ScheduleSaveSettings();
void FlushScheduledSaveSettings();
// False means that coordination or filesystem access prevented saving.
// The interactive exit path must ask before closing in that case.
bool SaveSettingsForExit();
TempStr SettingsSaveExitPromptText();
void SaveSettingsNow();
void SaveAnnotationCheckpoints();
bool SaveAnnotationCheckpoint(EngineBase* engine);
bool HasAnnotationCheckpoint(Str source);
TempStr RecoverAnnotationCopy(EngineBase* engine);
void ForceReloadSettings();
void RebuildSettingsCommands();
void ReloadDeferredSettings();
void ApplySettingsToOpenWindows();
// Thread-safe snapshots refreshed on load and on settings application.
bool SettingsAIEnabled();
int SettingsAIPolicyGeneration();
bool SettingsOnlineTranslationEnabled();
bool OptionalFeatureCommandAllowed(int cmdId);
void CleanUpSettings();
void RegisterSettingsForFileChanges();
void UnregisterSettingsForFileChanges();
int GetAppFontSize();
int GetAppFontSizeForDpi(int dpi);
PlatformFont* GetAppFont();
PlatformFont* GetAppFontForDpi(int dpi);
int GetAppMenuFontSizeForDpi(int dpi);
PlatformFont* GetAppMenuFont();
PlatformFont* GetAppMenuFontForDpi(int dpi);
PlatformFont* GetAppBiggerFont();
int GetAnnotPopupFontSize();
int GetUserUiFontSize();
int GetUserTreeFontSize();
PlatformFont* GetAnnotPopupFontForDpi(int dpi);
PlatformFont* GetAppBiggerFontForDpi(int dpi);
PlatformFont* GetAppTreeFont();
PlatformFont* GetAppTreeFontForDpi(int dpi);
PlatformFont* GetAppTreeFontEx(bool bold, bool italic);
PlatformFont* GetAppTreeFontExForDpi(int dpi, bool bold, bool italic);
PlatformFont* GetAppSidebarLabelFont();
PlatformFont* GetAppSidebarLabelFontForDpi(int dpi);
bool IsMenuFontSizeDefault();

void ParseColorList(Str, Vec<Color>& out, int maxColors);
TempStr SerializeColorList(const Vec<Color>&);

TempStr ZoomLevelStr(float zoom);
TempStr ZoomLevelStrExact(float zoom);
float ParseZoomText(Str text, const Vec<float>& levels, float fallback);
// the command for each level the zoom buttons step through, in that order
Vec<int>* GetZoomStepCmdIds();
void CollectZoomLevels(Vec<float>& out, bool forChm);

extern Settings* gSettings;

bool* FindSettingsBoolSetting(Str name);
void ToggleSettingsBool(bool*);
const char** GetSettingsEnumValues(Str path);
bool SetSettingsValueFromStr(Str path, Str value);

struct FieldInfo;

// an editable leaf of gSettings, addressed by offset: a settings reload
// re-creates gSettings, so a pointer into it would dangle
struct SettingField {
    Str path;    // dotted, e.g. "FixedPageUI.TextColor"; temp-allocated
    Str comment; // doc comment from the settings metadata
    const FieldInfo* field = nullptr;
    int offset = 0;
};
void CollectSettingFields(Vec<SettingField>& out, bool forAdvancedDialog = false);
u8* SettingFieldPtr(int offset);

FileState* NewFileState(Str);
void DeleteFileState(FileState*);

// a document's per-file ebook settings are read on the thread that loads it,
// so a load that doesn't run on the UI thread needs its own copy (#4600).
// both are null-safe
FileEBookUI* NewFileEBookUI();
FileEBookUI* CopyFileEBookUI(const FileEBookUI*);
void DeleteFileEBookUI(FileEBookUI*);

Favorite* NewFavorite(Str pageNo, Str name = {}, Str pageLabel = {});
Favorite* NewFavorite(int pageNo, Str name = {}, Str pageLabel = {});
void DeleteFavorite(Favorite* fav);

// Credentials loaded from settings may be opaque native-store envelopes.
// A caller explicitly using a credential gets an owned plaintext copy (or
// an empty result if it cannot be opened); wipe and free with FreeSecret().
// Never pass an opaque envelope to a document or remote service.
Str ReadSettingsCredential(Str fieldName, Str value, Str endpoint = {});
// PDF opening can occur on the UI thread, including automatic session loads.
// A native lookup must neither prompt nor block the caller indefinitely.
Str ReadPdfSettingsCredential(Str fieldName, Str value, int* remainingMs);
bool SealSettingsCredential(Str fieldName, Str value, Str endpoint, Str* sealed, bool reuse = true);
bool RemoveSettingsCredential(Str fieldName, Str sealed, Str endpoint = {});
// UI-thread entry for remembered PDF keys. Only protected references are
// assigned to file history. A slow native store is used on a worker.
void RecordPdfDecryptionKey(FileState* state, Str value);
void CancelPdfCredentialWork(Str path = {});
// Remove the Web key from all managed snapshots before updating live state.
// True means no saved settings snapshot can restore it. POSIX vault item
// cleanup is performed separately on a worker.
bool ForgetOnlineSettingsCredential();
// Atomically commit a verified replacement to the primary snapshot last,
// after removing the old key from both managed backups.
bool ReplaceOnlineSettingsCredential(Str replacement, Str origin, bool* writeAttempted = nullptr);
bool PromoteOnlineSettingsCredential(Str legacy, Str replacement, Str origin, bool* writeAttempted = nullptr);
bool CanProtectSavedCredentials();
void StartProtectSavedCredentials();
// Prepare a complete snapshot without changing live window/session state.
// No output on failure. May call native vaults; use a worker on POSIX.
enum class SecretRewriteResult;
SecretRewriteResult ProtectSettingsSnapshot(Str data, Str* result);
Settings* NewSettings(Str);
enum class SerializeOpt;
Str SerializeSettings(Settings* prefs, Str prevData, SerializeOpt opt, bool* hasUnclosedBlock = nullptr);
Str SerializeCrashReportSettings(const Settings* settings);
void DeleteSettings(Settings*);

SessionData* NewSessionData();
TabState* NewTabState(FileState*);
void DeleteTabState(TabState*);
TabState* CloneTabState(const TabState*);
void FreeSessionData(SessionData*);
void FreeSessionDataVec(Vec<SessionData*>*);
// A color setting's parse, done on first use and cached in the setting itself.
// The Theme*Color() accessors call these on every paint, so the already-parsed
// case has to be a load and a branch, not a call into another translation unit.
inline ParsedColor* GetParsedColor(ParsedColor& parsed) {
    if (!parsed.wasParsed) {
        ParseColor(parsed);
    }
    return &parsed;
}

inline Color GetParsedColor(ParsedColor& parsed, Color def) {
    if (!parsed.wasParsed) {
        ParseColor(parsed);
    }
    return parsed.parsedOk ? parsed.col : def;
}

void SetFileStatePath(FileState* fs, Str path);
void SetFileStatePath(FileState* fs, WStr path);

Themes* ParseThemes(Str);
void FreeParsedThemes(Themes*);

#define GetPrefsColor(name) GetParsedColor(name)
ParsedColor& CanvasBgColSetting(EngineBase* engine);

// the Manage Stamps dialog edits a copy of Settings > Stamps; both apps
// draw it, these are its lists and edits
struct ManageStampsItem {
    Str text;  // as in the settings: \n (backslash n) starts a new line
    Str color; // e.g. "#d40000", empty for the default
    Str key;   // keyboard shortcut, kept as is
};

struct ManageStampsModel {
    Vec<ManageStampsItem> items;
    int sel = -1;
    ~ManageStampsModel();
};

void ManageStampsInit(ManageStampsModel*);
bool ManageStampsAdd(ManageStampsModel*, Str text, Str color);
bool ManageStampsUpdate(ManageStampsModel*, Str text, Str color);
void ManageStampsRemove(ManageStampsModel*);
bool ManageStampsCanMove(ManageStampsModel*, int dir);
void ManageStampsMove(ManageStampsModel*, int dir);
void ManageStampsApply(ManageStampsModel*);
TempStr ManageStampsStateTemp(ManageStampsModel*);
